package mcstage.bridge;

import com.mojang.blaze3d.platform.InputConstants;
import net.minecraft.client.KeyMapping;
import net.minecraft.client.Minecraft;
import net.minecraft.client.MouseHandler;
import net.minecraftforge.client.event.ClientPlayerNetworkEvent;
import net.minecraftforge.common.MinecraftForge;
import net.minecraftforge.event.TickEvent;
import net.minecraftforge.fml.util.ObfuscationReflectionHelper;
import org.lwjgl.glfw.GLFW;

import java.io.IOException;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;

/** Only authenticated local scene input; use the installed game's own key mappings. */
final class LiveControl {
    private static final long AGE=120;
    private static volatile Input latest;
    private long session, attacks;
    private int active;
    private Method mouse;
    private boolean pressed, disabled, attackDisabled, checkedCombat;
    private EpicFightAttack combat;

    record Input(long session, long stamp, int buttons, long attacks, float yaw, float facing) {
        static Input parse(byte[] raw){
            var words=new String(raw,StandardCharsets.US_ASCII).split(" ",-1);
            if(words.length!=7||!words[0].equals("MCI2"))return null;
            try {
                var s=Long.parseLong(words[1]);var t=Long.parseLong(words[2]);
                var b=Integer.parseInt(words[3]);var a=Long.parseLong(words[4]);var y=Float.parseFloat(words[5]);var f=Float.parseFloat(words[6]);
                if(s<=0||t<=0||(b&~63)!=0||a<0||a>0xffffffffL||!Float.isFinite(y)||Math.abs(y)>180||!Float.isFinite(f)||Math.abs(f)>180)return null;
                return new Input(s,t,b,a,y,f);
            } catch(NumberFormatException e){return null;}
        }
        boolean valid(long s,long now) {return session==s&&stamp<=now&&now-stamp<AGE;}
    }

    static void register(){
        var v=new LiveControl();
        MinecraftForge.EVENT_BUS.addListener(v::tick);
        MinecraftForge.EVENT_BUS.addListener(v::stop);
    }
    static void refresh(Path p){
        try(var in=Files.newInputStream(p)){var b=in.readNBytes(121);latest=b.length>120?null:Input.parse(b);}
        catch(IOException|RuntimeException e){latest=null;}
    }
    // Ring-style second arm: Steve's measured displacement (including attack root
    // motion) goes back to the PBZ side for the current camera session.
    private static long lastSteveWrite;
    static void publishSteve(Path dir){
        var s=WorldCameraStage.steveOffset();
        if(s==null)return;
        long now=System.nanoTime();
        if(lastSteveWrite!=0&&now-lastSteveWrite<8_000_000L)return;
        lastSteveWrite=now;
        var target=dir.resolve("steve.v1.mcb");var tmp=dir.resolve("steve.v1.mcb.tmp");
        try{
            Files.writeString(tmp,"MCS1 "+s.session()+" "+s.stampMs()+" "+s.x()+" "+s.y()+" "+s.z(),StandardCharsets.US_ASCII);
            Files.move(tmp,target,StandardCopyOption.ATOMIC_MOVE,StandardCopyOption.REPLACE_EXISTING);
        }catch(IOException|RuntimeException ignored){}
    }
    private void stop(ClientPlayerNetworkEvent.LoggingOut e){clear(Minecraft.getInstance());endCombat();session=0;}
    private void mouse(Minecraft mc,int action) throws ReflectiveOperationException {
        if(mouse==null)mouse=ObfuscationReflectionHelper.findMethod(MouseHandler.class,"m_91530_",long.class,int.class,int.class,int.class);
        mouse.invoke(mc.mouseHandler,mc.getWindow().getWindow(),GLFW.GLFW_MOUSE_BUTTON_LEFT,action,0);
    }
    private void move(Minecraft mc,int value,boolean apply){
        if(active==0&&value==0)return;
        var o=mc.options;
        KeyMapping[] keys={o.keyUp,o.keyLeft,o.keyDown,o.keyRight,o.keyJump,o.keySprint};
        for(int i=0;i<keys.length;i++){
            int m=1<<i;
            if((active&m)!=0||(value&m)!=0)keys[i].setDown(apply&&(value&m)!=0);
        }
        active=value;
    }
    private void clear(Minecraft mc){
        move(mc,0,false);
        if(pressed){pressed=false;KeyMapping.set(InputConstants.Type.MOUSE.getOrCreate(GLFW.GLFW_MOUSE_BUTTON_LEFT),false);}
    }
    private void endCombat(){
        if(combat!=null)try{combat.end();}catch(ReflectiveOperationException|RuntimeException ex){failCombat(ex);}
    }
    private void failCombat(Throwable ex){
        attackDisabled=true;combat=null;
        BridgeMod.LOG.warn("[MCStageLive] Epic Fight input stopped",ex);
    }
    private void combatClick(Minecraft mc,long edge) throws ReflectiveOperationException {
        if(attackDisabled)return;
        if(!checkedCombat){
            checkedCombat=true;
            try{combat=EpicFightAttack.open();}catch(ReflectiveOperationException|RuntimeException|LinkageError ex){failCombat(ex);return;}
        }
        if(combat!=null){
            try{combat.click(mc,edge);}catch(ReflectiveOperationException|RuntimeException ex){endCombat();if(!attackDisabled)failCombat(ex);}
        }else{
            pressed=true;mouse(mc,GLFW.GLFW_PRESS);
            BridgeMod.LOG.info("[MCStageLive] native attack edge {}",edge);
        }
    }
    private void tick(TickEvent.ClientTickEvent e){
        if(disabled)return;
        if(e.phase==TickEvent.Phase.END){
            if(session!=0&&combat!=null)try{combat.report();}catch(ReflectiveOperationException|RuntimeException ex){endCombat();if(!attackDisabled)failCombat(ex);}
            return;
        }
        var mc=Minecraft.getInstance();
        long nowNs=System.nanoTime();
        long expected=WorldCameraStage.inputSession(nowNs);
        var next=latest;
        if(expected==0||mc.isWindowActive()||!WorldCameraStage.isStudio(mc)){
            clear(mc);endCombat();session=0;return;
        }
        if(next==null||!next.valid(expected,System.currentTimeMillis())){clear(mc);session=0;return;}
        boolean changed=session!=expected;
        if(changed){clear(mc);session=expected;attacks=next.attacks();}
        try {
            if(pressed){pressed=false;mouse(mc,GLFW.GLFW_RELEASE);}
            // PBZ camera is the movement basis; the native client owns travel and attack timing.
            mc.player.setYRot((next.buttons()&15)!=0?next.yaw():next.facing());
            if(active!=next.buttons())BridgeMod.LOG.info("[MCStageLive] native controls buttons={} ground={} position={}",next.buttons(),mc.player.onGround(),mc.player.position());
            move(mc,next.buttons(),true);
            if(!changed&&next.attacks()>attacks){
                attacks=next.attacks(); // A delayed burst is not replayed as multiple attacks.
                combatClick(mc,attacks);
            }
        }catch(ReflectiveOperationException|RuntimeException ex){clear(mc);endCombat();disabled=true;BridgeMod.LOG.warn("[MCStageLive] input stopped",ex);}
    }
}
