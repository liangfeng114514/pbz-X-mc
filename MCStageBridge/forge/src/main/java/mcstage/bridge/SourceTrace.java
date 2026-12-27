package mcstage.bridge;

import com.mojang.blaze3d.vertex.VertexBuffer;
import net.minecraft.client.Minecraft;
import net.minecraft.client.renderer.ShaderInstance;
import net.minecraftforge.client.event.RenderPlayerEvent;
import net.minecraftforge.common.MinecraftForge;

import java.util.LinkedHashMap;
import java.util.Map;

/** Bounded diagnostics only. A missing draw here is not proof that a mod did not render. */
public final class SourceTrace {
    private static final boolean OPT_IN = Boolean.getBoolean("mcstage.sourceTrace");
    private static final int MAX_SIGNATURES = 48;
    private static final Map<String,Integer> calls = new LinkedHashMap<>();
    private static final GlDrawState gl = new GlDrawState();
    private static final Map<String,String> firstCaller = new LinkedHashMap<>();
    private static boolean pending, active;
    private static int playerPhase; // 0 before Pre, 1 between observed Pre/Post, 2 after Post or cancelled
    private static int localPlayerPre, localPlayerCancelled, localPlayerPost, overflow;

    private SourceTrace() {}

    static void register() {
        if (!OPT_IN) return;
        MinecraftForge.EVENT_BUS.addListener(net.minecraftforge.eventbus.api.EventPriority.LOWEST, true,
                RenderPlayerEvent.Pre.class, SourceTrace::pre);
        MinecraftForge.EVENT_BUS.addListener(SourceTrace::post);
    }

    static void request() {
        if (OPT_IN) {
            pending = true;
            BridgeMod.LOG.info("[MCStageSource] one third-person world frame requested");
        }
    }

    static void begin() {
        if (!pending || Minecraft.getInstance().options.getCameraType().isFirstPerson()) return;
        pending = false;
        active = true;
        calls.clear();
        firstCaller.clear();
        gl.reset();
        playerPhase = localPlayerPre = localPlayerCancelled = localPlayerPost = overflow = 0;
    }

    static void finish() {
        if (!active) return;
        active = false;
        BridgeMod.LOG.info("[MCStageSource] signatures={} overflow={} selfPre={} selfCancelled={} selfPost={}",
                calls.size(), overflow, localPlayerPre, localPlayerCancelled, localPlayerPost);
        BridgeMod.LOG.info("[MCStageSource] GL samples={} skipped={} errors={} scope=afterSky..afterLevel",
                gl.sampled, gl.skipped, gl.errors);
        calls.forEach((signature, n) -> BridgeMod.LOG.info("[MCStageSource] {} calls={} firstCaller={}",
                signature, n, firstCaller.getOrDefault(signature, "n/a")));
        calls.clear();
        firstCaller.clear();
    }

    static void abort() { pending = false; active = false; calls.clear(); firstCaller.clear(); gl.reset(); }

    private static void pre(RenderPlayerEvent.Pre event) {
        if (active && event.getEntity() == Minecraft.getInstance().player) {
            ++localPlayerPre;
            playerPhase = event.isCanceled() ? 2 : 1;
            if (event.isCanceled()) ++localPlayerCancelled;
        }
    }

    private static void post(RenderPlayerEvent.Post event) {
        if (active && event.getEntity() == Minecraft.getInstance().player) {
            ++localPlayerPost;
            playerPhase = 2;
        }
    }

    public static void vertexDraw(VertexBuffer buffer, ShaderInstance shader) {
        if (!active || shader == null) return;
        var format = buffer.getFormat();
        if (format == null) return;
        var sig = "shader=" + shader.getName() + " stride=" + format.getVertexSize() + " attrs=" + format.getElementAttributeNames();
        record(sig, false);
    }

    public static void indexedDraw(int mode, int count, int type) {
        if (!active || count <= 0) return;
        var sig = gl.sample(mode, count, type, playerPhase);
        if (sig != null) record(sig, true);
    }

    private static void record(String sig, boolean withCaller) {
        var prior = calls.get(sig);
        if (prior != null) calls.put(sig, prior + 1);
        else if (calls.size() < MAX_SIGNATURES) {
            calls.put(sig, 1);
            if (withCaller) firstCaller.put(sig, GlDrawState.caller());
        } else ++overflow;
    }
}
