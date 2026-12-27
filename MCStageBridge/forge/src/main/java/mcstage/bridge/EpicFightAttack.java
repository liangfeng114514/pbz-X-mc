package mcstage.bridge;

import net.minecraft.client.Minecraft;
import net.minecraftforge.fml.ModList;

import java.lang.reflect.Field;
import java.lang.reflect.Method;

/** Submit the same Basic Attack request used by Epic Fight after it consumes a local attack key. */
final class EpicFightAttack {
    private final Field controlEngine;
    private final Method getInstance, getPlayerPatch, isEpicFightMode, enterFight, leaveFight;
    private final Method getEntityState, isAttacking, canPlay, getSkill, sendCastRequest, isExecutable;
    private final Object basicAttack;
    private boolean activeAttack;
    private long sequence;
    private int observeTicks;
    private Object modeOwner, lastPatch;

    static EpicFightAttack open() throws ReflectiveOperationException {
        if (!ModList.get().isLoaded("epicfight")) return null;
        return new EpicFightAttack();
    }
    private EpicFightAttack() throws ReflectiveOperationException {
        var engine = Class.forName("yesman.epicfight.client.ClientEngine");
        getInstance = engine.getMethod("getInstance");
        getPlayerPatch = engine.getMethod("getPlayerPatch");
        controlEngine = engine.getField("controlEngine");
        var patch = getPlayerPatch.getReturnType();
        isEpicFightMode = patch.getMethod("isEpicFightMode");
        enterFight = patch.getMethod("toEpicFightMode", boolean.class);
        leaveFight = patch.getMethod("toVanillaMode", boolean.class);
        canPlay = patch.getMethod("canPlayAttackAnimation");
        getEntityState = patch.getMethod("getEntityState");
        isAttacking = getEntityState.getReturnType().getMethod("attacking");
        var slots = Class.forName("yesman.epicfight.skill.SkillSlots");
        basicAttack = slots.getField("BASIC_ATTACK").get(null);
        getSkill = patch.getMethod("getSkill",Class.forName("yesman.epicfight.skill.SkillSlot"));
        sendCastRequest = getSkill.getReturnType().getMethod("sendCastRequest",patch,controlEngine.getType());
        isExecutable = sendCastRequest.getReturnType().getMethod("isExecutable");
    }
    private boolean attacking(Object p) throws ReflectiveOperationException {
        Object state = getEntityState.invoke(p);
        return state != null && (boolean) isAttacking.invoke(state);
    }
    void click(Minecraft mc,long edge) throws ReflectiveOperationException {
        Object client = getInstance.invoke(null);
        Object p = client == null ? null : getPlayerPatch.invoke(client);
        if (p == null || mc.player == null || mc.player.isSpectator() || !mc.player.isAlive()) return;
        final boolean inFight = (boolean) isEpicFightMode.invoke(p);
        if (!inFight) {
            enterFight.invoke(p, true);
            if (!(boolean) isEpicFightMode.invoke(p)) return;
            modeOwner = p;
        }
        if (!(boolean) canPlay.invoke(p)) {
            BridgeMod.LOG.info("[MCStageLive] Epic Fight attack refused by native input rules edge={}",edge);
            return;
        }
        Object controls = controlEngine.get(client), skill = getSkill.invoke(p,basicAttack);
        if (controls == null || skill == null) return;
        activeAttack = attacking(p);
        var result = sendCastRequest.invoke(skill,p,controls);
        final boolean accepted = result != null && (boolean) isExecutable.invoke(result);
        if (accepted) {
            // Same successful-request reset as ControlEngine.maybeAttack. No retry or custom animation.
            mc.player.resetAttackStrengthTicker();
            lastPatch = p;
            sequence = edge;
            observeTicks = 16;
        }
        BridgeMod.LOG.info("[MCStageLive] Epic Fight Basic Attack request edge={} accepted={} switchedMode={}",edge,accepted,!inFight);
    }
    void report() throws ReflectiveOperationException {
        if (lastPatch == null || observeTicks <= 0) return;
        --observeTicks;
        boolean now = attacking(lastPatch);
        if (now && !activeAttack) {
            BridgeMod.LOG.info("[MCStageLive] Steve attack animation active after edge {}",sequence);
            observeTicks = 0;
        }
        activeAttack = now;
    }
    void end() throws ReflectiveOperationException {
        Object owned = modeOwner;
        modeOwner = lastPatch = null;
        activeAttack = false;
        observeTicks = 0;
        if (owned == null) return;
        Object client = getInstance.invoke(null);
        if (client != null && owned == getPlayerPatch.invoke(client) && (boolean) isEpicFightMode.invoke(owned)) {
            leaveFight.invoke(owned, true);
            BridgeMod.LOG.info("[MCStageLive] restored Epic Fight player mode");
        }
    }
}
