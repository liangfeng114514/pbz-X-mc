package mcstage.bridge;

import com.mojang.blaze3d.pipeline.RenderTarget;
import com.mojang.blaze3d.pipeline.TextureTarget;
import com.mojang.blaze3d.platform.InputConstants;
import net.minecraft.client.KeyMapping;
import net.minecraft.client.Minecraft;
import net.minecraft.client.MouseHandler;
import net.minecraftforge.client.event.ClientPlayerNetworkEvent;
import net.minecraftforge.client.event.InputEvent;
import net.minecraftforge.client.event.RenderLevelStageEvent;
import net.minecraftforge.common.MinecraftForge;
import net.minecraftforge.event.TickEvent;
import net.minecraftforge.eventbus.api.EventPriority;
import net.minecraftforge.fml.util.ObfuscationReflectionHelper;
import org.lwjgl.glfw.GLFW;
import org.lwjgl.opengl.GL11;
import org.lwjgl.opengl.GL15;
import org.lwjgl.opengl.GL21;
import org.lwjgl.opengl.GL30;
import org.lwjgl.system.MemoryStack;

import java.io.IOException;
import java.lang.reflect.Method;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;
import java.nio.file.FileSystems;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.nio.file.StandardWatchEventKinds;
import java.nio.file.WatchService;

final class ClientStage {
    static final int INPUT_MAGIC = 0x3142434d;  // bytes M C B 1
    static final int ATTACK = 1;
    static final long MIN_FRAME_NANOS = 66_666_667L; // readback prototype, at most 15 fps
    private final ByteBuffer packet = ByteBuffer.allocate(21).order(ByteOrder.LITTLE_ENDIAN);
    private Method onMousePress;
    private WatchService input;
    private Path command;
    private FrameFile frames;
    private TextureTarget small;
    private long lastFrame;
    private int lastPressSeq;
    private boolean havePressSeq;
    private boolean held;
    private long lastAttackTick;
    private long tick;
    private boolean sceneCleared;

    static void register() {
        var client = new ClientStage();
        var bus = MinecraftForge.EVENT_BUS;
        bus.addListener(client::onKey);
        bus.addListener(client::onTick);
        bus.addListener(EventPriority.HIGHEST, client::clearSky);
        bus.addListener(EventPriority.LOWEST, client::onFrame);
        bus.addListener(client::onExit);
        SourceTrace.register();
        BridgeMod.LOG.info("[MCStageBridge] Client opt-in; in a single-player test world press F10 to arm/disarm");
    }

    private static boolean inWorld(Minecraft mc) {
        return mc.hasSingleplayerServer() && mc.level != null && mc.player != null && mc.screen == null && !mc.isPaused();
    }

    private void onKey(InputEvent.Key ev) {
        if (ev.getKey() != GLFW.GLFW_KEY_F10 || ev.getAction() != GLFW.GLFW_PRESS) return;
        var mc = Minecraft.getInstance();
        if (frames != null) { stop(mc); return; }
        if (!inWorld(mc)) return;
        String dir = System.getenv("LOCALAPPDATA");
        if (dir == null || dir.isBlank()) { BridgeMod.LOG.error("[MCStageBridge] LOCALAPPDATA unavailable"); return; }
        try {
            // Forge translates the 1.20.1 SRG method ID to the build/runtime namespace.
            onMousePress = ObfuscationReflectionHelper.findMethod(MouseHandler.class, "m_91530_",
                    long.class, int.class, int.class, int.class);
            Path stageDir = Path.of(dir, "MCStageBridge");
            frames = FrameFile.open(stageDir.resolve("frame.mcb"));
            command = stageDir.resolve("attack.mcb");
            input = FileSystems.getDefault().newWatchService();
            stageDir.register(input, StandardWatchEventKinds.ENTRY_CREATE, StandardWatchEventKinds.ENTRY_MODIFY);
            lastFrame = 0L;
            havePressSeq = false;
            BridgeMod.LOG.info("[MCStageBridge] Local stage armed; do not use this on the original world");
            SourceTrace.request();
        } catch (Exception e) {
            BridgeMod.LOG.error("[MCStageBridge] Could not arm input/capture", e);
            stop(mc);
        }
    }

    private void onExit(ClientPlayerNetworkEvent.LoggingOut ev) { stop(Minecraft.getInstance()); }

    private void stop(Minecraft mc) {
        try { release(mc); } catch (ReflectiveOperationException e) { clearMouse(); }
        if (input != null) {
            try { input.close(); } catch (IOException e) { BridgeMod.LOG.warn("[MCStageBridge] Input close", e); }
        }
        input = null;
        if (frames != null) {
            try { frames.close(); } catch (IOException e) { BridgeMod.LOG.warn("[MCStageBridge] Frame close", e); }
        }
        frames = null;
        if (small != null) { small.destroyBuffers(); small = null; }
        sceneCleared = false;
        SourceTrace.abort();
        havePressSeq = false;
    }

    private void mouse(Minecraft mc, int action) throws ReflectiveOperationException {
        onMousePress.invoke(mc.mouseHandler, mc.getWindow().getWindow(), GLFW.GLFW_MOUSE_BUTTON_LEFT, action, 0);
    }

    private void clearMouse() {
        held = false;
        KeyMapping.set(InputConstants.Type.MOUSE.getOrCreate(GLFW.GLFW_MOUSE_BUTTON_LEFT), false);
    }

    private void release(Minecraft mc) throws ReflectiveOperationException {
        if (!held) return;
        held = false;
        if (inWorld(mc)) mouse(mc, GLFW.GLFW_RELEASE);
        else clearMouse(); // Never synthesize a menu click on disconnect or pause.
    }

    private void onTick(TickEvent.ClientTickEvent ev) {
        if (ev.phase != TickEvent.Phase.START || input == null) return;
        tick++;
        var mc = Minecraft.getInstance();
        try {
            release(mc); // The native press is held for exactly one client tick.
            boolean allowed = inWorld(mc) && !mc.isWindowActive();
            boolean arrived = false;
            // Ignore the high-rate frame channel: only a new command filename is actionable.
            for (int n = 0; n < 8; ++n) {
                var key = input.poll();
                if (key == null) break;
                for (var event : key.pollEvents()) {
                    if (command.getFileName().equals(event.context())) arrived = true;
                }
                if (!key.reset()) { stop(mc); return; }
            }
            if (!arrived || !allowed || (lastAttackTick > 0 && tick - lastAttackTick < 2L)) return;
            packet.clear();
            try (var channel = FileChannel.open(command, StandardOpenOption.READ)) {
                if (channel.size() != 20) return;
                while (packet.hasRemaining() && channel.read(packet) > 0) { }
            } catch (java.nio.file.NoSuchFileException ex) { return; }
            packet.flip();
            if (packet.remaining() != 20 || packet.getInt() != INPUT_MAGIC) return;
            int seq = packet.getInt();
            int action = packet.getInt();
            long sent = packet.getLong();
            long now = System.currentTimeMillis();
            if (action != ATTACK || sent < now - 300L || sent > now + 100L || (havePressSeq && seq == lastPressSeq)) return;
            havePressSeq = true;
            lastPressSeq = seq;
            held = true;
            mouse(mc, GLFW.GLFW_PRESS);
            lastAttackTick = tick;
            BridgeMod.LOG.info("[MCStageBridge] Native left-press sequence {}", Integer.toUnsignedString(seq));
        } catch (IOException | ReflectiveOperationException ex) {
            BridgeMod.LOG.error("[MCStageBridge] Input disabled after failure", ex);
            stop(mc);
        }
    }

    private void clearSky(RenderLevelStageEvent ev) {
        if (ev.getStage() != RenderLevelStageEvent.Stage.AFTER_SKY) return;
        sceneCleared = false;
        if (frames == null || !inWorld(Minecraft.getInstance())) return;
        // Removes only the rendered sky; the test world must have no renderable terrain.
        // Keep alpha from the real rendering path; don't infer an RGB chroma key.
        try (MemoryStack stack = MemoryStack.stackPush()) {
            var rgba = stack.mallocFloat(4);
            GL11.glGetFloatv(GL11.GL_COLOR_CLEAR_VALUE, rgba);
            GL11.glClearColor(0f, 0f, 0f, 0f);
            GL11.glClear(GL11.GL_COLOR_BUFFER_BIT);
            GL11.glClearColor(rgba.get(0), rgba.get(1), rgba.get(2), rgba.get(3));
            sceneCleared = true;
            SourceTrace.begin();
        }
    }

    private void onFrame(RenderLevelStageEvent ev) {
        if (ev.getStage() != RenderLevelStageEvent.Stage.AFTER_LEVEL || frames == null) return;
        SourceTrace.finish();
        var mc = Minecraft.getInstance();
        if (!sceneCleared || !inWorld(mc)) return;
        sceneCleared = false;
        long now = System.nanoTime();
        if (lastFrame != 0 && now - lastFrame < MIN_FRAME_NANOS) return;
        lastFrame = now;
        int origRead = GL11.glGetInteger(GL30.GL_READ_FRAMEBUFFER_BINDING);
        int origDraw = GL11.glGetInteger(GL30.GL_DRAW_FRAMEBUFFER_BINDING);
        int origPack = GL11.glGetInteger(GL21.GL_PIXEL_PACK_BUFFER_BINDING);
        int align = GL11.glGetInteger(GL11.GL_PACK_ALIGNMENT);
        int row = GL11.glGetInteger(GL11.GL_PACK_ROW_LENGTH);
        int skipX = GL11.glGetInteger(GL11.GL_PACK_SKIP_PIXELS);
        int skipY = GL11.glGetInteger(GL11.GL_PACK_SKIP_ROWS);
        try {
            RenderTarget source = mc.getMainRenderTarget();
            if (source.viewWidth <= 0 || source.viewHeight <= 0) return;
            if (small == null) small = new TextureTarget(FrameFile.WIDTH, FrameFile.HEIGHT, false, Minecraft.ON_OSX);
            GL30.glBindFramebuffer(GL30.GL_READ_FRAMEBUFFER, source.frameBufferId);
            GL30.glBindFramebuffer(GL30.GL_DRAW_FRAMEBUFFER, small.frameBufferId);
            GL30.glBlitFramebuffer(0, 0, source.viewWidth, source.viewHeight,
                    0, 0, FrameFile.WIDTH, FrameFile.HEIGHT, GL11.GL_COLOR_BUFFER_BIT, GL11.GL_LINEAR);
            GL30.glBindFramebuffer(GL30.GL_READ_FRAMEBUFFER, small.frameBufferId);
            GL15.glBindBuffer(GL21.GL_PIXEL_PACK_BUFFER, 0);
            GL11.glPixelStorei(GL11.GL_PACK_ALIGNMENT, 4);
            GL11.glPixelStorei(GL11.GL_PACK_ROW_LENGTH, 0);
            GL11.glPixelStorei(GL11.GL_PACK_SKIP_PIXELS, 0);
            GL11.glPixelStorei(GL11.GL_PACK_SKIP_ROWS, 0);
            frames.capture();
        } finally {
            GL15.glBindBuffer(GL21.GL_PIXEL_PACK_BUFFER, origPack);
            GL11.glPixelStorei(GL11.GL_PACK_ALIGNMENT, align);
            GL11.glPixelStorei(GL11.GL_PACK_ROW_LENGTH, row);
            GL11.glPixelStorei(GL11.GL_PACK_SKIP_PIXELS, skipX);
            GL11.glPixelStorei(GL11.GL_PACK_SKIP_ROWS, skipY);
            GL30.glBindFramebuffer(GL30.GL_READ_FRAMEBUFFER, origRead);
            GL30.glBindFramebuffer(GL30.GL_DRAW_FRAMEBUFFER, origDraw);
        }
    }
}
