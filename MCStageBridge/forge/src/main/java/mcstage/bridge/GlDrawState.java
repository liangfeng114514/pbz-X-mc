package mcstage.bridge;

import org.lwjgl.opengl.GL11;
import org.lwjgl.opengl.GL20;
import org.lwjgl.opengl.GL30;
import org.lwjgl.system.MemoryStack;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** One-frame glGet-only diagnostic. Outside this scope no GL query is issued. */
final class GlDrawState {
    private static final int MAX_DRAWS = 160, MAX_LAYOUTS = 24, MAX_ATTRS = 16, MAX_UNIFORMS = 64;
    private static final StackWalker CALLERS = StackWalker.getInstance();
    private final Map<Integer,Program> programs = new HashMap<>();
    private final Map<Long,String> layouts = new HashMap<>();
    int sampled, skipped, errors;

    private record Attribute(int location, String name) {}
    private record Program(List<Attribute> attrs, String uniforms) {}

    void reset() {
        sampled = skipped = errors = 0;
        programs.clear();
        layouts.clear();
    }

    String sample(int mode, int count, int indexType, int playerPhase) {
        if (errors != 0 || sampled >= MAX_DRAWS) { ++skipped; return null; }
        ++sampled;
        try {
            int program = GL11.glGetInteger(GL20.GL_CURRENT_PROGRAM);
            int vao = GL11.glGetInteger(GL30.GL_VERTEX_ARRAY_BINDING);
            int fbo = GL11.glGetInteger(GL30.GL_DRAW_FRAMEBUFFER_BINDING);
            boolean blend = GL11.glIsEnabled(GL11.GL_BLEND);
            boolean depthTest = GL11.glIsEnabled(GL11.GL_DEPTH_TEST);
            boolean depthMask = GL11.glGetBoolean(GL11.GL_DEPTH_WRITEMASK);
            String layout = describeLayout(program, vao);
            return "indexedGL mode=" + mode + " count=" + count + " indexType=" + indexType + " program=" + program
                    + " vao=" + vao + " fbo=" + fbo + " blend=" + blend + " depthTest=" + depthTest
                    + " depthMask=" + depthMask + " playerPhase=" + playerPhase + " " + layout;
        } catch (RuntimeException | LinkageError e) {
            ++errors;
            BridgeMod.LOG.warn("[MCStageSource] OpenGL draw inspection stopped for this frame: {}", e.toString());
            return null;
        }
    }

    private String describeLayout(int program, int vao) {
        if (program == 0) return "noProgram";
        long key = (Integer.toUnsignedLong(program) << 32) | Integer.toUnsignedLong(vao);
        var old = layouts.get(key);
        if (old != null) return old;
        if (layouts.size() >= MAX_LAYOUTS) return "layoutLimit";
        var p = programs.computeIfAbsent(program, GlDrawState::describeProgram);
        var attrs = new ArrayList<String>();
        for (var a : p.attrs()) {
            String state = vao == 0 ? "noVAO" : (GL20.glGetVertexAttribi(a.location(), GL20.GL_VERTEX_ATTRIB_ARRAY_ENABLED) != 0
                    ? "on/stride" + GL20.glGetVertexAttribi(a.location(), GL20.GL_VERTEX_ATTRIB_ARRAY_STRIDE)
                    + "/type" + GL20.glGetVertexAttribi(a.location(), GL20.GL_VERTEX_ATTRIB_ARRAY_TYPE)
                    : "off");
            attrs.add(a.name() + ":" + state);
        }
        String text = "firstLayout=" + attrs + " " + p.uniforms();
        layouts.put(key, text);
        return text;
    }

    private static Program describeProgram(int program) {
        var attrs = new ArrayList<Attribute>();
        var markers = new ArrayList<String>();
        int attribCount = GL20.glGetProgrami(program, GL20.GL_ACTIVE_ATTRIBUTES);
        int uniformCount = GL20.glGetProgrami(program, GL20.GL_ACTIVE_UNIFORMS);
        int attrLen = Math.max(1, Math.min(256, GL20.glGetProgrami(program, GL20.GL_ACTIVE_ATTRIBUTE_MAX_LENGTH)));
        int uniformLen = Math.max(1, Math.min(256, GL20.glGetProgrami(program, GL20.GL_ACTIVE_UNIFORM_MAX_LENGTH)));
        try (var st = MemoryStack.stackPush()) {
            var size = st.mallocInt(1);
            var type = st.mallocInt(1);
            for (int i = 0; i < Math.min(attribCount, MAX_ATTRS); ++i) {
                String name = GL20.glGetActiveAttrib(program, i, attrLen, size, type);
                int loc = GL20.glGetAttribLocation(program, name);
                if (loc >= 0) attrs.add(new Attribute(loc, name));
            }
            for (int i = 0; i < Math.min(uniformCount, MAX_UNIFORMS); ++i) {
                String name = GL20.glGetActiveUniform(program, i, uniformLen, size, type);
                if (type.get(0) == GL20.GL_SAMPLER_2D || name.contains("Mat") || name.contains("Normal")) markers.add(name);
            }
        }
        return new Program(attrs, "activeAttrs=" + attribCount + " uniformCount=" + uniformCount + " sampledUniforms=" + markers);
    }

    static String caller() {
        return CALLERS.walk(s -> s.filter(f -> {
            String c = f.getClassName();
            return !c.startsWith("mcstage.bridge.") && !c.startsWith("com.mojang.blaze3d.");
        }).limit(5).map(f -> f.getClassName() + "#" + f.getMethodName())
                .reduce((a, b) -> a + ">" + b).orElse("unknown"));
    }
}
