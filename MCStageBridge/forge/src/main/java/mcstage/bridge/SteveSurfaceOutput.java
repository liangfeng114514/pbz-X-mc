package mcstage.bridge;

import org.joml.Matrix3f;
import org.joml.Matrix4f;
import org.lwjgl.system.MemoryStack;
import org.lwjgl.system.MemoryUtil;

import java.nio.FloatBuffer;
import static org.lwjgl.opengl.GL32C.*;

/** Private framebuffer used only by the one-frame local probe. */
final class SteveSurfaceOutput {
    private static final int[] COLORS={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2};
    private static final String VS="""
        #version 150
        in vec3 Position;
        in vec4 Color;
        in vec2 UV0;
        in vec3 Normal;
        uniform mat4 MVP;
        uniform mat3 NormalToWorld;
        out vec4 tint;
        out vec2 uv;
        out vec3 normalWorld;
        void main() {
            gl_Position=MVP*vec4(Position,1.0);
            tint=Color; uv=UV0; normalWorld=NormalToWorld*Normal;
        }
        """;
    private static final String FS="""
        #version 150
        uniform sampler2D Skin;
        uniform int DecodeSrgb;
        uniform vec4 ColorFactor;
        in vec4 tint;
        in vec2 uv;
        in vec3 normalWorld;
        out vec4 outAlbedo;
        out vec4 outNormal;
        out float outDepth;
        vec3 srgb(vec3 c) {
            return mix(c/12.92, pow((c+0.055)/1.055,vec3(2.4)),step(vec3(0.04045),c));
        }
        void main() {
            vec4 skin=texture(Skin,uv);
            float a=skin.a*tint.a*ColorFactor.a;
            float n2=dot(normalWorld,normalWorld);
            if (!(a>=0.1) || !(n2>1e-8) || !(n2<1e8)) discard;
            vec3 base=DecodeSrgb!=0 ? srgb(skin.rgb) : skin.rgb;
            outAlbedo=vec4(clamp(base*tint.rgb*ColorFactor.rgb,0.0,1.0),a);
            outNormal=vec4(normalWorld*inversesqrt(n2),1.0);
            outDepth=gl_FragCoord.z;
        }
        """;
    final ViewFrameContract.Id id;
    private final int vertices;
    private final String shader;
    private final int[] tex=new int[4];
    private int fbo;
    long fence;
    private SteveInterop.Textures shared;
    private SteveInterop.Offer source;
    private static int cachedProgram;
    private static int[] cachedAttributes;
    private SteveSurfaceOutput(ViewFrameContract.Id id,int vertices,String shader) {
        this.id=id;this.vertices=vertices;this.shader=shader;
    }

    static SteveSurfaceOutput replay(ViewFrameContract.Id id,int count,int[] loc,int unit,boolean decode,int src,
            Matrix4f mvp,Matrix3f normals,FloatBuffer tint,MemoryStack stack,String shader,SteveInterop.Offer offer) {
        int before=glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING), oldTex=glGetInteger(GL_TEXTURE_BINDING_2D);
        boolean[] blend={glIsEnabledi(GL_BLEND,0),glIsEnabledi(GL_BLEND,1),glIsEnabledi(GL_BLEND,2)};
        var s=new SteveSurfaceOutput(id,count,shader);
        int program=0;
        boolean handedOff=false;
        try {
            s.allocate(offer);
            glBindTexture(GL_TEXTURE_2D,oldTex);
            program=offer!=null&&offer.streaming()?persistentProgram(loc):program(loc);
            glUseProgram(program);
            glUniform1i(glGetUniformLocation(program,"Skin"),unit);
            glUniform1i(glGetUniformLocation(program,"DecodeSrgb"),decode?1:0);
            glUniform4f(glGetUniformLocation(program,"ColorFactor"),tint.get(0),tint.get(1),tint.get(2),tint.get(3));
            glUniformMatrix4fv(glGetUniformLocation(program,"MVP"),false,mvp.get(stack.mallocFloat(16)));
            glUniformMatrix3fv(glGetUniformLocation(program,"NormalToWorld"),false,normals.get(stack.mallocFloat(9)));
            for(int i=0;i<3;i++) glDisablei(GL_BLEND,i);
            var zero=stack.floats(0,0,0,0);
            for(int i=0;i<3;i++) glClearBufferfv(GL_COLOR,i,zero);
            glClearBufferfv(GL_DEPTH,0,stack.floats(1));
            glDrawArrays(GL_TRIANGLES,0,count);
            handedOff=true;
            return s;
        } finally {
            glUseProgram(src);
            if(program!=0 && program!=cachedProgram) glDeleteProgram(program);
            for(int i=0;i<3;i++) if(blend[i]) glEnablei(GL_BLEND,i); else glDisablei(GL_BLEND,i);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER,before);
            glBindTexture(GL_TEXTURE_2D,oldTex);
            if(!handedOff) s.delete();
        }
    }
    private static int persistentProgram(int[] loc){
        if(cachedProgram!=0 && java.util.Arrays.equals(cachedAttributes,loc))return cachedProgram;
        int next=program(loc);
        if(cachedProgram!=0)glDeleteProgram(cachedProgram);
        cachedAttributes=loc.clone();return cachedProgram=next;
    }
    private static int program(int[] loc) {
        int vert=0,frag=0,p=0;
        boolean keep=false;
        try {
            vert=compile(GL_VERTEX_SHADER,VS);frag=compile(GL_FRAGMENT_SHADER,FS);
            p=glCreateProgram();glAttachShader(p,vert);glAttachShader(p,frag);
            for(int i=0;i<loc.length;i++) glBindAttribLocation(p,loc[i],SteveSurfaceProbe.ATTRS[i]);
            glBindFragDataLocation(p,0,"outAlbedo");glBindFragDataLocation(p,1,"outNormal");glBindFragDataLocation(p,2,"outDepth");
            glLinkProgram(p);
            if(glGetProgrami(p,GL_LINK_STATUS)!=GL_TRUE) throw new IllegalStateException(glGetProgramInfoLog(p));
            keep=true;return p;
        } finally {
            if(vert!=0) glDeleteShader(vert);
            if(frag!=0) glDeleteShader(frag);
            if(p!=0 && !keep) glDeleteProgram(p);
        }
    }
    private static int compile(int kind,String src) {
        int s=glCreateShader(kind);glShaderSource(s,src);glCompileShader(s);
        if(glGetShaderi(s,GL_COMPILE_STATUS)==GL_TRUE) return s;
        String err=glGetShaderInfoLog(s);glDeleteShader(s);throw new IllegalStateException(err);
    }
    private void allocate(SteveInterop.Offer offer) {
        fbo=glGenFramebuffers();
        if(fbo==0) throw new IllegalStateException("cannot allocate private FBO");
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo);
        int[] formats={GL_RGBA8,GL_RGBA16F,GL_R32F,GL_DEPTH_COMPONENT32F};
        int[] layout={GL_RGBA,GL_RGBA,GL_RED,GL_DEPTH_COMPONENT};
        int[] slots={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2,GL_DEPTH_ATTACHMENT};
        if(offer!=null) {
            source=offer;
            shared=offer.borrow();
            for(int i=0;i<3;i++) glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,slots[i],GL_TEXTURE_2D,shared.ids[i],0);
        }
        for(int i=shared==null?0:3;i<4;i++) {
            tex[i]=glGenTextures();
            if(tex[i]==0) throw new IllegalStateException("cannot allocate private texture");
            glBindTexture(GL_TEXTURE_2D,tex[i]);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexImage2D(GL_TEXTURE_2D,0,formats[i],id.width(),id.height(),0,layout[i],GL_FLOAT,0L);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,slots[i],GL_TEXTURE_2D,tex[i],0);
        }
        glDrawBuffers(COLORS);
        if(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)
            throw new IllegalStateException("private GL surface framebuffer incomplete");
    }
    boolean signalShared() {
        if(shared==null) return false;
        shared.signal(id,source);
        if(!source.streaming() || id.view()%120==1)BridgeMod.LOG.info("[MCStageSurface] GL signaled three shared textures session={} view={} surface={} {}x{}",id.session(),id.view(),id.surface(),id.width(),id.height());
        return true;
    }
    void delete() {
        if(fence!=0) glDeleteSync(fence);
        if(fbo!=0) glDeleteFramebuffers(fbo);
        for(int n:tex) if(n!=0) glDeleteTextures(n);
        if(shared!=null && !source.streaming()) shared.delete();
    }
    void checkPixels() {
        int w=id.width(),h=id.height(),pixels=w*h;
        if(glGetInteger(GL_PIXEL_PACK_BUFFER_BINDING)!=0 || glGetInteger(GL_PACK_ROW_LENGTH)!=0
                || glGetInteger(GL_PACK_SKIP_ROWS)!=0 || glGetInteger(GL_PACK_SKIP_PIXELS)!=0
                || glGetInteger(GL_PACK_ALIGNMENT)>4 || glGetBoolean(GL_PACK_SWAP_BYTES))
            throw new IllegalStateException("unsupported readback packing");
        int old=glGetInteger(GL_READ_FRAMEBUFFER_BINDING);
        var rgba=MemoryUtil.memAlloc(pixels*4);
        FloatBuffer floats=null;
        try {
            floats=MemoryUtil.memAllocFloat(pixels*4);
            glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);
            glReadBuffer(GL_COLOR_ATTACHMENT0);glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
            glReadBuffer(GL_COLOR_ATTACHMENT1);glReadPixels(0,0,w,h,GL_RGBA,GL_FLOAT,floats);
            int covered=0,bad=0,minX=w,minY=h,maxX=-1,maxY=-1;
            float min=1,max=0,minNx=1,maxNx=-1,minNy=1,maxNy=-1,minNz=1,maxNz=-1;
            int minColor=255,maxColor=0;
            for(int i=0;i<pixels;i++) {
                int k=i*4;if(rgba.get(k+3)==0) {if(floats.get(k+3)!=0) ++bad;continue;}
                ++covered;
                int x=i%w,y=h-1-i/w;
                minX=Math.min(minX,x);maxX=Math.max(maxX,x);minY=Math.min(minY,y);maxY=Math.max(maxY,y);
                for(int j=0;j<3;j++){int a=Byte.toUnsignedInt(rgba.get(k+j));minColor=Math.min(minColor,a);maxColor=Math.max(maxColor,a);}
                float nx=floats.get(k),ny=floats.get(k+1),nz=floats.get(k+2),n2=nx*nx+ny*ny+nz*nz;
                if(!(n2>.98f && n2<1.02f) || floats.get(k+3)!=1) ++bad;
                minNx=Math.min(minNx,nx);maxNx=Math.max(maxNx,nx);minNy=Math.min(minNy,ny);maxNy=Math.max(maxNy,ny);minNz=Math.min(minNz,nz);maxNz=Math.max(maxNz,nz);
            }
            glReadBuffer(GL_COLOR_ATTACHMENT2);floats.limit(pixels);glReadPixels(0,0,w,h,GL_RED,GL_FLOAT,floats);
            for(int i=0;i<pixels;i++) {
                float z=floats.get(i);
                if(rgba.get(i*4+3)!=0) {if(!(z>0 && z<1))++bad;min=Math.min(min,z);max=Math.max(max,z);} else if(z!=0) ++bad;
            }
            if(covered<30 || covered>pixels*3/4 || bad!=0 || !(max>min) || maxColor-minColor<10
                    || Math.max(maxNx-minNx,Math.max(maxNy-minNy,maxNz-minNz))<.1f)
                throw new IllegalStateException("coverage="+covered+" bad="+bad+" depth="+min+".."+max+" shader="+shader);
            BridgeMod.LOG.info("[MCStageSurface] Steve GPU-local verified session={} view={} surface={} {}x{} shader={} vertices={} coverage={} bounds={},{},{},{} depth={}..{} (not shared)",
                    id.session(),id.view(),id.surface(),w,h,shader,vertices,covered,minX,minY,maxX,maxY,min,max);
        } finally {
            glBindFramebuffer(GL_READ_FRAMEBUFFER,old);
            MemoryUtil.memFree(rgba);if(floats!=null) MemoryUtil.memFree(floats);
        }
    }
}
