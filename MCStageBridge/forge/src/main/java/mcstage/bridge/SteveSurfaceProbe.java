package mcstage.bridge;

import com.mojang.blaze3d.systems.RenderSystem;
import net.minecraft.client.Minecraft;
import net.minecraft.world.entity.Entity;
import org.joml.Matrix3f;
import org.joml.Matrix4f;
import org.lwjgl.system.MemoryStack;

import java.util.Set;
import static org.lwjgl.opengl.GL32C.*;

/** One private, camera-bound surface check. No image export, shared GPU ack or PBZ writes. */
public final class SteveSurfaceProbe {
    private static final boolean ON=Boolean.getBoolean("mcstage.enabled") && Boolean.getBoolean("mcstage.cameraStage")
            && Boolean.getBoolean("mcstage.surfaceProbe") && !WorldSurfaceCapture.ON;
    private static final int MAX_FRAMES=96, MAX_PIXELS=3840*2160, MAX_VERTICES=262144;
    static final String[] ATTRS={"Position","Color","UV0","Normal"};
    // Epic's compute output stores Color as vec4 float, unlike vanilla's packed UNORM color.
    private static final int[] COMPONENTS={3,4,2,3}, TYPES={GL_FLOAT,GL_FLOAT,GL_FLOAT,GL_BYTE};
    private static final Set<String> SHADERS=Set.of("rendertype_entity_cutout", "rendertype_entity_cutout_no_cull",
            "rendertype_entity_cutout_no_cull_z_offset", "rendertype_entity_translucent", "rendertype_entity_translucent_cull");

    // Render thread only. The camera stage gates local/third-person/no menu, plus the latched ID.
    private static boolean localEntity, done;
    private static int attempts, localScopes, calls, opaqueCalls, skinCalls, polls;
    private static SteveSurfaceOutput frame, pending;
    private static String decline="no matching draw", shaderName="none", bodyDecline="none";
    private SteveSurfaceProbe() {}

    public static boolean enterEntity(Entity entity) {
        boolean previous=localEntity;
        if (ON && !done && pending==null && frame==null && WorldCameraStage.surfaceCamera()!=null) {
            var mc=Minecraft.getInstance();
            localEntity=entity==mc.player && !mc.options.getCameraType().isFirstPerson();
            if (localEntity) ++localScopes;
        } else localEntity=false;
        return previous;
    }
    public static void restoreEntity(boolean previous) { localEntity=previous; }

    public static void observeDraw(int mode,int first,int count) {
        if (!ON || !localEntity || done || pending!=null || frame!=null) return;
        var id=WorldCameraStage.surfaceCamera();
        if (id==null || mode!=GL_TRIANGLES || first!=0 || count<3 || count>MAX_VERTICES || count%3!=0) return;
        ++calls;
        int verifiedSkinBefore=skinCalls;
        try {
            frame=sample(id,count);
            if (frame==null && verifiedSkinBefore!=skinCalls) bodyDecline=decline;
        } catch (RuntimeException | LinkageError ex) { disable(ex); }
    }
    private static void disable(Throwable ex) {
        done=true;
        BridgeMod.LOG.warn("[MCStageSurface] source surface not verified: {}",ex.toString());
    }

    private static SteveSurfaceOutput sample(ViewFrameContract.Id id,int count) {
        var mc=Minecraft.getInstance();var shader=RenderSystem.getShader();
        shaderName=shader==null ? "none" : shader.getName();
        if (!SHADERS.contains(shaderName)) return reject("unsupported entity shader");
        if (glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING)!=mc.getMainRenderTarget().frameBufferId
                || !glIsEnabled(GL_DEPTH_TEST) || !glGetBoolean(GL_DEPTH_WRITEMASK)
                || glGetInteger(GL_DEPTH_FUNC)!=GL_LEQUAL || glIsEnabled(GL_SCISSOR_TEST)
                || glIsEnabled(GL_STENCIL_TEST) || glIsEnabled(GL_RASTERIZER_DISCARD)
                || glIsEnabled(GL_COLOR_LOGIC_OP) || glIsEnabled(GL_POLYGON_OFFSET_FILL)) return reject("render target or depth state");
        ++opaqueCalls;
        var skin=mc.getTextureManager().getTexture(mc.player.getSkinTextureLocation(),null);
        int source=glGetInteger(GL_CURRENT_PROGRAM);
        if (skin==null || source==0 || source!=shader.getId()) return reject("skin cache or source program");
        int sampler=glGetUniformLocation(source,"Sampler0");
        if (sampler<0) return reject("missing source skin sampler");
        int unit=glGetUniformi(source,sampler);
        if (unit<0 || unit>=glGetInteger(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS)) return reject("sampler unit");
        int priorUnit=glGetInteger(GL_ACTIVE_TEXTURE), texFormat;
        try {
            glActiveTexture(GL_TEXTURE0+unit);
            if (glGetInteger(GL_TEXTURE_BINDING_2D)!=skin.getId()) return reject("not the local player's bound skin");
            texFormat=glGetTexLevelParameteri(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT);
        } finally { glActiveTexture(priorUnit); }
        boolean srgb=texFormat==GL_SRGB8_ALPHA8 || texFormat==GL_SRGB8;
        if (!srgb && texFormat!=GL_RGBA8 && texFormat!=GL_RGBA && texFormat!=GL_RGB8 && texFormat!=GL_RGB)
            return reject("unverified skin texture format");
        ++skinCalls;
        if (!id.valid() || (long)id.width()*id.height()>MAX_PIXELS || glGetInteger(GL_MAX_DRAW_BUFFERS)<3
                || glGetInteger(GL_VERTEX_ARRAY_BINDING)==0 || glGetInteger(GL_PIXEL_UNPACK_BUFFER_BINDING)!=0)
            return reject("attachment size or array state");
        int[] loc=new int[4];
        for(int i=0;i<loc.length;i++) {
            int at=loc[i]=glGetAttribLocation(source,ATTRS[i]);
            if(at<0 || glGetVertexAttribi(at,GL_VERTEX_ATTRIB_ARRAY_ENABLED)==0
                    || glGetVertexAttribi(at,GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING)==0
                    || glGetVertexAttribi(at,GL_VERTEX_ATTRIB_ARRAY_SIZE)!=COMPONENTS[i]
                    || glGetVertexAttribi(at,GL_VERTEX_ATTRIB_ARRAY_TYPE)!=TYPES[i]
                    || glGetVertexAttribi(at,GL_VERTEX_ATTRIB_ARRAY_INTEGER)!=0
                    || (i==3 && glGetVertexAttribi(at,GL_VERTEX_ATTRIB_ARRAY_NORMALIZED)==0))
                return reject("unexpected attribute format: "+ATTRS[i]);
        }
        try (var stack=MemoryStack.stackPush()) {
            var vp=stack.mallocInt(4);glGetIntegerv(GL_VIEWPORT,vp);
            if(vp.get(0)!=0 || vp.get(1)!=0 || vp.get(2)!=id.width() || vp.get(3)!=id.height()) return reject("viewport mismatch");
            var ranges=stack.mallocFloat(2);glGetFloatv(GL_DEPTH_RANGE,ranges);
            if(ranges.get(0)!=0 || ranges.get(1)!=1) return reject("depth range");
            var mask=stack.malloc(4);
            for(int i=0;i<3;i++) {
                glGetBooleani_v(GL_COLOR_WRITEMASK,i,mask);
                if(mask.get(0)==0 || mask.get(1)==0 || mask.get(2)==0 || mask.get(3)==0) return reject("non-default color mask");
            }
            int m=glGetUniformLocation(source,"ModelViewMat"),p=glGetUniformLocation(source,"ProjMat"),c=glGetUniformLocation(source,"ColorModulator");
            if(m<0 || p<0 || c<0) return reject("mandatory source uniforms missing");
            var uniform=stack.mallocFloat(16);
            glGetUniformfv(source,m,uniform);var model=new Matrix4f().set(uniform);
            glGetUniformfv(source,p,uniform);var proj=new Matrix4f().set(uniform);
            if(!model.isFinite() || !WorldCameraStage.surfaceProjection(proj)) return reject("actual shader projection or model view");
            var mv=new Matrix3f(model);var inverseView=new Matrix3f(RenderSystem.getInverseViewRotationMatrix());
            if (!mv.isFinite() || !inverseView.isFinite() || Math.abs(mv.determinant())<1e-5f
                    || Math.abs(inverseView.determinant()-1f)>.002f) return reject("unverified normal basis");
            var normals=inverseView.mul(mv.invert().transpose());
            glGetUniformfv(source,c,uniform);
            for(int i=0;i<4;i++) if(!Float.isFinite(uniform.get(i)) || uniform.get(i)<0 || uniform.get(i)>1) return reject("tint range");
            var offer=SteveInterop.forCamera(id);
            if(SteveInterop.requested() && offer==null) return reject("no one-shot shared surface for camera size");
            return SteveSurfaceOutput.replay(id,count,loc,unit,!srgb,source,proj.mul(model),normals,uniform,stack,shaderName,offer);
        }
    }

    static void worldFinished(ViewFrameContract.Id used) {
        if(!ON || done) return;
        if (frame!=null) {
            var s=frame;frame=null;
            if(used==null || !used.equals(s.id)) {s.delete();return;}
            try {
                if(s.signalShared()){s.delete();done=!SteveInterop.live();return;}
                s.fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
                if(s.fence==0) throw new IllegalStateException("could not fence source surface");
                glFlush();pending=s;polls=0;
            } catch (RuntimeException | LinkageError ex) {s.delete();disable(ex);}
        } else if(!SteveInterop.live() && used!=null && ++attempts==MAX_FRAMES) {
            done=true;
            BridgeMod.LOG.warn("[MCStageSurface] no verified output in {} camera frames: scopes={} arrayCalls={} opaque={} skin={} bodyDecline={} lastShader={} last={}",
                    attempts,localScopes,calls,opaqueCalls,skinCalls,bodyDecline,shaderName,decline);
        }
    }
    static void nextFrame(int w,int h) {
        if(!ON || pending==null) return;
        var s=pending;
        try {
            if(w!=s.id.width() || h!=s.id.height()) throw new IllegalStateException("surface size changed");
            int status=glClientWaitSync(s.fence,0,0);
            if(status==GL_TIMEOUT_EXPIRED && ++polls<30) return;
            if(status!=GL_CONDITION_SATISFIED && status!=GL_ALREADY_SIGNALED) throw new IllegalStateException("fence not ready");
            s.checkPixels();done=true;
        } catch(RuntimeException | LinkageError ex) {disable(ex);}
        finally {if(done){pending=null;s.delete();}}
    }
    static void endFrame() {if(ON && frame!=null) {frame.delete();frame=null;}}
    static void worldLost() {endFrame();if(ON && pending!=null) {pending.delete();pending=null;}}
    private static SteveSurfaceOutput reject(String why) {decline=why;return null;}
}
