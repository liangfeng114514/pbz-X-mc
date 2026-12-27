package mcstage.bridge;

import com.mojang.blaze3d.systems.RenderSystem;
import mcstage.bridge.mixin.CameraPositionInvoker;
import net.minecraft.client.Camera;
import net.minecraft.client.CameraType;
import net.minecraft.client.Minecraft;
import net.minecraft.client.renderer.GameRenderer;
import net.minecraft.world.phys.Vec3;
import net.minecraft.world.level.Level;
import net.minecraft.world.level.storage.LevelResource;
import java.io.IOException;
import java.nio.file.Path;
import net.minecraftforge.client.event.ViewportEvent;
import org.joml.Matrix3f;
import org.joml.Matrix4f;

/** Applies one immutable, negotiated input to the isolated world render only. */
public final class WorldCameraStage {
    private static final CameraLease LEASE = new CameraLease(120_000_000L);
    private static final ThreadLocal<Frame> ACTIVE = new ThreadLocal<>();
    private static final boolean ENABLED = Boolean.getBoolean("mcstage.enabled") && Boolean.getBoolean("mcstage.cameraStage");
    private static final String ISOLATED_FOLDER = "MCStage_Studio";
    private static final String ISOLATED_LEVEL = "MCStage 透明测试场";
    private static Vec3 studioOrigin;
    private static boolean reportAnchor = true; // Render thread; one sample per uninterrupted visit.
    private static boolean cameraAdjusted;
    private static volatile SteveOffset steve;
    record SteveOffset(long session,long stampMs,double x,double y,double z) {}
    static SteveOffset steveOffset(){return steve;}

    static void startInbox() {
        if (!ENABLED) return;
        SteveInterop.start();
        WorldSurfaceCapture.register();
        BridgeMod.LOG.info("[MCStageWorld] enabled={} live={} surfaceProbe={} mode={}",
                WorldSurfaceCapture.ON,SteveInterop.live(),Boolean.getBoolean("mcstage.surfaceProbe"),
                System.getProperty("mcstage.surfaceMode","default"));
        if(SteveInterop.live())LiveControl.register();
        String dir = System.getenv("LOCALAPPDATA");
        if (dir == null || dir.isBlank()) return;
        var worker = new Thread(() -> {
            try {
                CameraInbox.watch(Path.of(dir,"MCStageBridge"),new CameraInbox.Sink() {
                    @Override public void connect(long session) { LEASE.connection(session); }
                    @Override public void offer(StageCameraPacket packet,long sampleNs) { LEASE.offer(packet,sampleNs); }
                    @Override public void invalidate() { LEASE.discard(); }
                },() -> BridgeMod.LOG.info("[MCStageCamera] Listening for local cameras; only MCStage_Studio, no input or RGBA"));
            } catch (InterruptedException ex) { Thread.currentThread().interrupt(); }
              catch (IOException | RuntimeException ex) { BridgeMod.LOG.warn("[MCStageCamera] Camera mailbox offline",ex); }
        },"MCStageCamera-Inbox");
        worker.setDaemon(true);
        worker.start();
    }

    private static final class Frame {
        final StageCameraPacket request;
        final Matrix4f clip;
        final Vec3 appliedEye;
        Matrix4f vanillaProjection;
        Matrix3f vanillaInverseView;
        Camera camera;
        Vec3 oldEye;
        float oldYaw, oldPitch;
        boolean drawClipMatches, actualDraw;
        Frame(StageCameraPacket request, Vec3 offset) {
            this.request = request;
            appliedEye = offset.add(request.x,request.y,request.z);
            clip = new Matrix4f().set(request.copyClip());
        }
    }

    static long inputSession(long now){return LEASE.inputSession(now);}
    static boolean isStudio(Minecraft mc){
        var server=mc.getSingleplayerServer();
        return server!=null && mc.hasSingleplayerServer() && mc.screen==null && !mc.isPaused() && mc.player!=null &&
                mc.level!=null && Level.OVERWORLD.equals(mc.level.dimension()) &&
                ISOLATED_LEVEL.equals(server.getWorldData().getLevelName()) &&
                server.getWorldPath(LevelResource.ROOT).toAbsolutePath().normalize().equals(
                   mc.gameDirectory.toPath().resolve("saves").resolve(ISOLATED_FOLDER).toAbsolutePath().normalize());
    }
    public static void begin(GameRenderer renderer,float partialTicks) {
        if (ACTIVE.get() != null) end(renderer); // discard leaked state if a previous frame aborted
        if (!ENABLED) return;
        var mc = Minecraft.getInstance();
        if (!isStudio(mc)) {
            LEASE.discard();
            SteveSurfaceProbe.worldLost();
            WorldSurfaceCapture.discard();
            reportAnchor = true;studioOrigin=null;steve=null;
            return;
        }
        if(SteveInterop.live()&&WorldSurfaceCapture.ON){
            // The isolated test client must keep rendering while PBZ is focused for F6.
            if(mc.options.pauseOnLostFocus)mc.options.pauseOnLostFocus=false;
            if(mc.options.getCameraType().isFirstPerson()){
                mc.options.setCameraType(CameraType.THIRD_PERSON_BACK);
                if(!cameraAdjusted){cameraAdjusted=true;BridgeMod.LOG.info("[MCStageWorld] isolated camera set to third-person for world capture");}
            }
        }
        var target = mc.getMainRenderTarget();
        SteveSurfaceProbe.nextFrame(target.viewWidth,target.viewHeight);
        if (reportAnchor && mc.player.onGround() && !mc.player.isPassenger() &&
                mc.player.getDeltaMovement().horizontalDistanceSqr() < 1e-8 && !mc.player.isSwimming()) {
            reportAnchor = false;
            var feet = mc.player.position();
            studioOrigin=feet;
            BridgeMod.LOG.info("[MCStageCamera] MC_ANCHOR x={} y={} z={} yaw={} target={}x{}",
                    feet.x,feet.y,feet.z,mc.player.getYRot(),target.viewWidth,target.viewHeight);
        }
        var packet = LEASE.beginFrame(target.viewWidth,target.viewHeight,System.nanoTime());
        if (packet!=null){
            Vec3 offset=Vec3.ZERO;
            if(SteveInterop.live()){
                if(studioOrigin==null||!Float.isFinite(partialTicks))return;
                offset=mc.player.getPosition(partialTicks).subtract(studioOrigin);
                if(offset.lengthSqr()>10_000) return; // stay inside the reserved isolated stage
            }
            ACTIVE.set(new Frame(packet,offset));
            steve=SteveInterop.live()?new SteveOffset(packet.id.session(),System.currentTimeMillis(),offset.x,offset.y,offset.z):null;
        }
    }

    public static void installProjection(Matrix4f projection) {
        var f = ACTIVE.get();
        if (f == null || f.vanillaProjection != null) return;
        f.vanillaProjection = new Matrix4f(projection);
        f.vanillaInverseView = new Matrix3f(RenderSystem.getInverseViewRotationMatrix());
        projection.set(f.clip); // same object that renderLevel forwards to LevelRenderer
    }

    public static Matrix4f cullingProjection(GameRenderer renderer, double vanillaFov) {
        var f = ACTIVE.get();
        if (f != null && f.vanillaProjection != null) return new Matrix4f(f.clip);
        return renderer.getProjectionMatrix(vanillaFov);
    }

    public static ViewportEvent.ComputeCameraAngles installPose(Camera cam, ViewportEvent.ComputeCameraAngles angles) {
        var f = ACTIVE.get();
        if (f == null || f.vanillaProjection == null || !(cam instanceof CameraPositionInvoker p)) return angles;
        f.camera=cam;
        f.oldEye=cam.getPosition();
        f.oldYaw=angles.getYaw(); f.oldPitch=angles.getPitch();
        p.mcstage$setPosition(f.appliedEye.x,f.appliedEye.y,f.appliedEye.z);
        angles.setYaw(f.request.yaw); angles.setPitch(f.request.pitch); angles.setRoll(f.request.roll);
        return angles;
    }

    public static Matrix4f checkDrawProjection(Matrix4f projection) {
        var f = ACTIVE.get();
        if (f != null) f.drawClipMatches = f.clip.equals(projection,1e-5f);
        return projection; // Confirmation only, never repair a different downstream projection.
    }

    // The caller is after LevelRenderer.renderLevel. This is intentionally NOT a
    // GPU acknowledgement; attachment publication must later supply its own fence.
    public static void worldFinished() {
        var f = ACTIVE.get();
        if (f == null || f.camera == null || !LEASE.stillPublishable(f.request)) {
            SteveSurfaceProbe.worldFinished(null);WorldSurfaceCapture.discard();return;
        }
        var p = f.camera.getPosition();
        f.actualDraw = f.drawClipMatches && p.equals(f.appliedEye) &&
                Math.abs(f.camera.getYRot()-f.request.yaw)<.001f && Math.abs(f.camera.getXRot()-f.request.pitch)<.001f;
        var used = candidateUsedByWorld();
        if(WorldSurfaceCapture.ON)WorldSurfaceCapture.finished(used);
        else SteveSurfaceProbe.worldFinished(used);
        if (used != null && (!SteveInterop.live() || used.view()%120==1)) BridgeMod.LOG.info("[MCStageCamera] Draw verified session={} view={} surface={} {}x{} (not GPU-ready)",
                used.session(),used.view(),used.surface(),used.width(),used.height());
    }

    static ViewFrameContract.Id surfaceCamera() {
        var f=ACTIVE.get();
        return f!=null && f.camera!=null && f.drawClipMatches && LEASE.stillPublishable(f.request) ? f.request.id : null;
    }

    static String surfaceState() {
        var f=ACTIVE.get();
        if(f==null)return "no-active-frame";
        if(f.camera==null)return "no-camera-pose";
        if(!f.drawClipMatches)return "draw-projection-mismatch";
        if(!LEASE.stillPublishable(f.request))return "lease-not-publishable";
        return "ready";
    }

    static boolean surfaceProjection(Matrix4f projection) {
        var f=ACTIVE.get();
        return f!=null && projection.isFinite() && f.clip.equals(projection,1e-5f);
    }

    static ViewFrameContract.Id candidateUsedByWorld() {
        var f=ACTIVE.get();
        return f != null && f.actualDraw && LEASE.stillPublishable(f.request) ? f.request.id : null;
    }

    public static void end(GameRenderer renderer) {
        SteveSurfaceProbe.endFrame();
        WorldSurfaceCapture.discard();
        var f = ACTIVE.get();
        if (f == null) return;
        ACTIVE.remove();
        LEASE.endFrame();
        if (f.camera instanceof CameraPositionInvoker p) {
            p.mcstage$setPosition(f.oldEye.x,f.oldEye.y,f.oldEye.z);
            f.camera.setAnglesInternal(f.oldYaw,f.oldPitch);
        }
        if (f.vanillaProjection != null) {
            renderer.resetProjectionMatrix(f.vanillaProjection);
            RenderSystem.setInverseViewRotationMatrix(f.vanillaInverseView);
        }
    }
    private WorldCameraStage() {}
}
