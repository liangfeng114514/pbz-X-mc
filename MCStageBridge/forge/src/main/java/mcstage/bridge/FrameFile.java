package mcstage.bridge;

import org.lwjgl.opengl.GL11;

import java.io.IOException;
import java.lang.invoke.MethodHandles;
import java.lang.invoke.VarHandle;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.MappedByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.channels.FileLock;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;

final class FrameFile implements AutoCloseable {
    static final int WIDTH = 640, HEIGHT = 360, HEADER = 64, STRIDE = WIDTH * 4;
    static final int MAGIC = 0x4253434d; // MCSB, little endian
    static final int BYTES = STRIDE * HEIGHT;
    private static final int SEQ = 24;
    private static final VarHandle QWORD = MethodHandles.byteBufferViewVarHandle(long[].class, ByteOrder.LITTLE_ENDIAN);
    private final FileChannel channel;
    private final FileLock writer;
    private final MappedByteBuffer map;
    private final ByteBuffer pixels;
    private long committed;

    private FrameFile(FileChannel channel, FileLock writer, MappedByteBuffer map) {
        this.channel = channel;
        this.writer = writer;
        this.map = map;
        // Fill staging first, then publish; the graphics readback never holds the shared frame busy.
        this.pixels = ByteBuffer.allocateDirect(BYTES);
        map.order(ByteOrder.LITTLE_ENDIAN);
        long initial = (long)QWORD.getVolatile(map, SEQ);
        committed = (initial & ~1L) + 2L;
        QWORD.setVolatile(map, SEQ, committed + 1L);
        map.putInt(0, MAGIC).putInt(4, 1).putInt(8, WIDTH).putInt(12, HEIGHT).putInt(16, STRIDE).putInt(20, 1);
        map.putInt(32, 0); // valid bit; disable until first fully written frame
        VarHandle.fullFence();
        QWORD.setRelease(map, SEQ, committed += 2L);
    }

    static FrameFile open(Path file) throws IOException {
        Files.createDirectories(file.getParent());
        var lockPath = file.resolveSibling("frame.writer");
        var lockChannel = FileChannel.open(lockPath, StandardOpenOption.CREATE, StandardOpenOption.WRITE);
        FileLock writer = null;
        try {
            writer = lockChannel.tryLock();
            if (writer == null) throw new IOException("Another MC live-stage exporter already owns the frame file");
            try (var fileChannel = FileChannel.open(file, StandardOpenOption.CREATE, StandardOpenOption.READ, StandardOpenOption.WRITE)) {
                var map = fileChannel.map(FileChannel.MapMode.READ_WRITE, 0, HEADER + BYTES);
                return new FrameFile(lockChannel, writer, map);
            }
        } catch (IOException | RuntimeException e) {
            if (writer != null) writer.close();
            lockChannel.close();
            throw e;
        }
    }

    void capture() {
        pixels.clear();
        GL11.glReadPixels(0, 0, WIDTH, HEIGHT, GL11.GL_RGBA, GL11.GL_UNSIGNED_BYTE, pixels);
        QWORD.setVolatile(map, SEQ, committed + 1L);
        VarHandle.fullFence();
        map.put(HEADER, pixels, 0, BYTES);
        map.putInt(32, 1);
        QWORD.setRelease(map, SEQ, committed += 2L);
    }

    @Override public void close() throws IOException {
        QWORD.setVolatile(map, SEQ, committed + 1L);
        VarHandle.fullFence();
        map.putInt(32, 0);
        QWORD.setRelease(map, SEQ, committed += 2L);
        try { writer.close(); } finally { channel.close(); }
    }
}
