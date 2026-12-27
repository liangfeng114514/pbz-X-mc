package mcstage.bridge;

import com.mojang.blaze3d.pipeline.RenderTarget;
import com.mojang.blaze3d.systems.RenderSystem;
import net.minecraft.client.Minecraft;
import net.minecraftforge.client.event.RenderLevelStageEvent;
import net.minecraftforge.common.MinecraftForge;
import net.minecraftforge.eventbus.api.EventPriority;
import org.joml.Matrix3f;
import org.joml.Matrix4f;
import org.lwjgl.system.MemoryStack;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.HashSet;
import static org.lwjgl.opengl.GL33C.*;

/** Captures the actual isolated level render, before hand/GUI drawing. Render thread only. */
final class WorldSurfaceCapture {
    static final boolean ON=SteveInterop.live() && Boolean.getBoolean("mcstage.surfaceProbe") &&
            !"skin".equals(System.getProperty("mcstage.surfaceMode"));
    private static final int[] OUTPUT={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2};
    private static final String VERTEX="""
            #version 150
            void main() {
                vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));
                gl_Position=vec4(p*2.0-1.0,0.0,1.0);
            }
            """;
    private static final int[] MUTE={GL_DEPTH_TEST,GL_CULL_FACE,GL_STENCIL_TEST,GL_COLOR_LOGIC_OP,
            GL_RASTERIZER_DISCARD,GL_POLYGON_OFFSET_FILL};
    private record Source(ViewFrameContract.Id id,RenderTarget target,int fbo,int color,int depth,
                          Matrix4f inverseProjection,Matrix3f inverseView) {
        boolean same(RenderTarget t){
            return target==t && fbo==t.frameBufferId && color==t.getColorTextureId() && depth==t.getDepthTextureId() &&
                    t.width==id.width()&&t.height==id.height()&&t.viewWidth==id.width()&&t.viewHeight==id.height();
        }
    }
    private static Source staged;
    private static int fbo,vao,program, imageSize, viewProjection, worldRotation, decodeColor;
    private static long failedSession,loggedSession;
    private static int normalFrames;
    private static final HashSet<String> deferredReasons=new HashSet<>();
    private WorldSurfaceCapture() {}

    private static void note(long session,String reason){
        if(!deferredReasons.add(session+"|"+reason))return;
        BridgeMod.LOG.info("[MCStageWorld] capture deferred session={} reason={}",session,reason);
    }

    static void register(){
        if(ON)MinecraftForge.EVENT_BUS.addListener(EventPriority.HIGHEST,WorldSurfaceCapture::afterSky);
    }
    private static boolean saneViewport(ViewFrameContract.Id id,MemoryStack stack){
        var viewport=stack.mallocInt(4);glGetIntegerv(GL_VIEWPORT,viewport);
        return viewport.get(0)==0&&viewport.get(1)==0&&viewport.get(2)==id.width()&&viewport.get(3)==id.height();
    }
    private static boolean fullColorMask(int count,MemoryStack stack){
        var mask=stack.malloc(4);
        for(int i=0;i<count;++i){
            glGetBooleani_v(GL_COLOR_WRITEMASK,i,mask);
            for(int c=0;c<4;++c)if(mask.get(c)==0)return false;
        }
        return true;
    }
    private static void afterSky(RenderLevelStageEvent event){
        if(event.getStage()!=RenderLevelStageEvent.Stage.AFTER_SKY)return;
        staged=null;
        var id=WorldCameraStage.surfaceCamera();
        if(id==null){note(0L,"surface="+WorldCameraStage.surfaceState());return;}
        if(id.session()==failedSession)return;
        if(!WorldCameraStage.surfaceProjection(event.getProjectionMatrix())){note(id.session(),"sky-projection-mismatch");return;}
        var mc=Minecraft.getInstance();
        if(mc.options.getCameraType().isFirstPerson()){note(id.session(),"first-person");return;}
        var target=mc.getMainRenderTarget();
        var source=new Source(id,target,target.frameBufferId,target.getColorTextureId(),target.getDepthTextureId(),
                new Matrix4f(event.getProjectionMatrix()).invert(),new Matrix3f(RenderSystem.getInverseViewRotationMatrix()));
        if(!source.same(target)){note(id.session(),"render-target-mismatch");return;}
        if(!target.useDepth||source.fbo()<=0||source.color()<=0||source.depth()<=0){note(id.session(),"render-target-incomplete");return;}
        if(!source.inverseProjection().isFinite()||!source.inverseView().isFinite()||
                Math.abs(source.inverseView().determinant()-1f)>.002f){note(id.session(),"camera-matrix-invalid");return;}
        try(var stack=MemoryStack.stackPush()){
            if(glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING)!=source.fbo()){note(id.session(),"draw-fbo-mismatch");return;}
            if(glGetInteger(GL_DRAW_BUFFER0)!=GL_COLOR_ATTACHMENT0){note(id.session(),"draw-buffer0-mismatch");return;}
            if(glIsEnabled(GL_SCISSOR_TEST)){note(id.session(),"scissor-enabled");return;}
            if(!saneViewport(id,stack)){note(id.session(),"viewport-mismatch");return;}
            if(!fullColorMask(1,stack)){note(id.session(),"color-mask-disabled");return;}
            // The sky is not part of the transparent experiment. Do not touch depth, physics, or the save.
            glClearBufferfv(GL_COLOR,0,stack.floats(0f,0f,0f,0f));
            staged=source;
        }catch(RuntimeException | LinkageError ex){fail(id,ex);}
    }
    static void discard(){staged=null;}

    static void finished(ViewFrameContract.Id used){
        var source=staged;staged=null;
        if(used==null){if(source!=null)note(source.id().session(),"world-draw-not-verified");return;}
        if(source==null){note(used.session(),"no-world-sky-stage");return;}
        if(!used.equals(source.id())||used.session()==failedSession||
                !source.same(Minecraft.getInstance().getMainRenderTarget())){note(used.session(),"world-target-changed");return;}
        var offer=SteveInterop.forCamera(used);
        if(offer==null){note(used.session(),"no-shared-slot-ready");return;}
        if(!offer.streaming()){note(used.session(),"slot-not-streaming");return;}
        try(var stack=MemoryStack.stackPush()){
            if(glIsEnabled(GL_SCISSOR_TEST)){note(used.session(),"scissor-at-end");return;}
            if(!saneViewport(used,stack)){note(used.session(),"viewport-at-end");return;}
            if(!fullColorMask(3,stack)){note(used.session(),"color-mask-at-end");return;}
            if(glGetInteger(GL_MAX_DRAW_BUFFERS)<3){note(used.session(),"draw-buffers-under-3");return;}
            // Use GPU-only reads; the original framebuffer is never bound as draw target while sampling it.
            if(resolve(source,offer,stack)){
                if(loggedSession!=used.session()){loggedSession=used.session();normalFrames=0;}
                if(++normalFrames==1||normalFrames%120==0)
                    BridgeMod.LOG.info("[MCStageWorld] shared level color/depth session={} view={} frames={} (not PBZ visibility)",
                            used.session(),used.view(),normalFrames);
            }
        }catch(RuntimeException | LinkageError ex){fail(used,ex);}
    }
    private static boolean resolve(Source source,SteveInterop.Offer offer,MemoryStack stack){
        int savedDraw=glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING),savedVAO=glGetInteger(GL_VERTEX_ARRAY_BINDING),
                savedProgram=glGetInteger(GL_CURRENT_PROGRAM),active=glGetInteger(GL_ACTIVE_TEXTURE);
        int savedPolygon=glGetInteger(GL_POLYGON_MODE);
        boolean fillPolygon=savedPolygon!=GL_FILL;
        if(fillPolygon)note(source.id().session(),"polygon-mode-overridden=0x"+Integer.toHexString(savedPolygon));
        int[] savedTexture=new int[2],sampler=new int[2];
        boolean[] caps=new boolean[MUTE.length],blend=new boolean[3];
        for(int i=0;i<2;++i){glActiveTexture(GL_TEXTURE0+i);savedTexture[i]=glGetInteger(GL_TEXTURE_BINDING_2D);sampler[i]=glGetInteger(GL_SAMPLER_BINDING);}
        for(int i=0;i<caps.length;++i)caps[i]=glIsEnabled(MUTE[i]);
        for(int i=0;i<blend.length;++i)blend[i]=glIsEnabledi(GL_BLEND,i);
        SteveInterop.Textures shared;
        try {
            glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,source.color());glBindSampler(0,0);
            int format=glGetTexLevelParameteri(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT);
            boolean srgb=format==GL_SRGB8_ALPHA8||format==GL_SRGB8;
            if(!srgb&&format!=GL_RGBA8&&format!=GL_RGBA){note(source.id().session(),"color-format=0x"+Integer.toHexString(format));return false;}
            if(!textureSize(source.id())){note(source.id().session(),"color-size-mismatch");return false;}
            glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,source.depth());glBindSampler(1,0);
            int depthFormat=glGetTexLevelParameteri(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT);
            if(!textureSize(source.id())){note(source.id().session(),"depth-size-mismatch");return false;}
            if(glGetTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE)!=GL_NONE){note(source.id().session(),"depth-compare-enabled");return false;}
            if(depthFormat!=GL_DEPTH_COMPONENT24&&depthFormat!=GL_DEPTH_COMPONENT32F&&depthFormat!=GL_DEPTH_COMPONENT&&
                    depthFormat!=GL_DEPTH24_STENCIL8&&depthFormat!=GL_DEPTH32F_STENCIL8){note(source.id().session(),"depth-format=0x"+Integer.toHexString(depthFormat));return false;}
            initialize();
            shared=offer.borrow();
            // The first borrow imports textures on the active GL unit; rebind the sampled depth.
            glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,source.depth());
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo);
            for(int i=0;i<OUTPUT.length;++i)glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,OUTPUT[i],GL_TEXTURE_2D,shared.ids[i],0);
            glDrawBuffers(OUTPUT);
            if(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)
                throw new IllegalStateException("world output attachments incomplete");
            for(int state:MUTE)glDisable(state);
            for(int i=0;i<3;++i)glDisablei(GL_BLEND,i);
            if(fillPolygon)glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
            glBindVertexArray(vao);glUseProgram(program);
            glUniform2i(imageSize,source.id().width(),source.id().height());
            glUniform1i(decodeColor,srgb?0:1);
            glUniformMatrix4fv(viewProjection,false,source.inverseProjection().get(stack.mallocFloat(16)));
            glUniformMatrix3fv(worldRotation,false,source.inverseView().get(stack.mallocFloat(9)));
            glDrawArrays(GL_TRIANGLES,0,3); // Fragment shader writes every pixel, including invalid/background zeroes.
        }finally {
            if(fbo!=0&&glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING)==fbo)
                for(int out:OUTPUT)glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,out,GL_TEXTURE_2D,0,0);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER,savedDraw);glBindVertexArray(savedVAO);glUseProgram(savedProgram);
            if(fillPolygon)glPolygonMode(GL_FRONT_AND_BACK,savedPolygon);
            for(int i=0;i<2;++i){glActiveTexture(GL_TEXTURE0+i);glBindTexture(GL_TEXTURE_2D,savedTexture[i]);glBindSampler(i,sampler[i]);}
            glActiveTexture(active);
            for(int i=0;i<caps.length;++i)if(caps[i])glEnable(MUTE[i]);else glDisable(MUTE[i]);
            for(int i=0;i<blend.length;++i)if(blend[i])glEnablei(GL_BLEND,i);else glDisablei(GL_BLEND,i);
        }
        shared.signal(source.id(),offer);
        return true;
    }
    private static boolean textureSize(ViewFrameContract.Id id){
        return glGetTexLevelParameteri(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH)==id.width()&&
               glGetTexLevelParameteri(GL_TEXTURE_2D,0,GL_TEXTURE_HEIGHT)==id.height();
    }
    private static void initialize(){
        if(program!=0)return;
        int v=0,f=0,p=0;
        try {
            String fragment;
            try(var in=WorldSurfaceCapture.class.getResourceAsStream("/mcstage-world-surface.fsh")){
                if(in==null)throw new IllegalStateException("world surface shader missing");
                fragment=new String(in.readAllBytes(),StandardCharsets.UTF_8);
            }catch(IOException ex){throw new IllegalStateException("world surface shader unreadable",ex);}
            v=compile(GL_VERTEX_SHADER,VERTEX);f=compile(GL_FRAGMENT_SHADER,fragment);
            p=glCreateProgram();glAttachShader(p,v);glAttachShader(p,f);
            glBindFragDataLocation(p,0,"Albedo");glBindFragDataLocation(p,1,"Normal");glBindFragDataLocation(p,2,"Depth");
            glLinkProgram(p);
            if(glGetProgrami(p,GL_LINK_STATUS)!=GL_TRUE)throw new IllegalStateException(glGetProgramInfoLog(p));
            if(vao==0)vao=glGenVertexArrays();if(fbo==0)fbo=glGenFramebuffers();
            if(vao==0||fbo==0)throw new IllegalStateException("world surface GL objects unavailable");
            glUseProgram(p);
            glUniform1i(uniform(p,"WorldColor"),0);glUniform1i(uniform(p,"WorldDepth"),1);
            imageSize=uniform(p,"ImageSize");viewProjection=uniform(p,"InverseProjection");
            worldRotation=uniform(p,"InverseView");decodeColor=uniform(p,"DecodeColor");
            program=p;p=0;
        }finally {if(v!=0)glDeleteShader(v);if(f!=0)glDeleteShader(f);if(p!=0)glDeleteProgram(p);}
    }
    private static int uniform(int p,String name){
        int u=glGetUniformLocation(p,name);if(u<0)throw new IllegalStateException("world uniform missing: "+name);return u;
    }
    private static int compile(int kind,String shader){
        int s=glCreateShader(kind);glShaderSource(s,shader);glCompileShader(s);
        if(glGetShaderi(s,GL_COMPILE_STATUS)==GL_TRUE)return s;
        String err=glGetShaderInfoLog(s);glDeleteShader(s);throw new IllegalStateException(err);
    }
    private static void fail(ViewFrameContract.Id id,Throwable ex){
        staged=null;failedSession=id.session();
        BridgeMod.LOG.warn("[MCStageWorld] world capture stopped for this session: {}",ex.toString());
    }
}
