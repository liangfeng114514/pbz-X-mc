package mcstage.bridge;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.nio.file.StandardWatchEventKinds;
import java.util.Arrays;

/** One Windows-user-local mailbox. Device I/O lives off the render and client threads. */
final class CameraInbox {
    static final String FILE = "camera.v1.mcb";
    static final int MAGIC = 0x31424d43;
    static final int PREFIX = 16;
    static final int SIZE = PREFIX + StageCameraPacket.SIZE;
    static final long TTL_MS = 120;
    private static final long RETIRED_AGE_MS = TTL_MS * 2;
    private static final int MAX_RETIRED = 16;
    private final long[] retired = new long[MAX_RETIRED];
    private final long[] deadlines = new long[MAX_RETIRED];
    private long session;

    record Incoming(StageCameraPacket packet, long ageMs) { }
    interface Sink {
        void connect(long session);
        void offer(StageCameraPacket packet, long sampleNs);
        void invalidate();
    }

    static Incoming decode(byte[] bytes, long wallMs) {
        if (bytes == null || bytes.length != SIZE) return null;
        var header = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
        if (header.getInt() != MAGIC || header.getInt() != 0) return null;
        long stamp = header.getLong();
        if (stamp <= 0 || stamp > wallMs || wallMs - stamp >= TTL_MS) return null;
        var packet = StageCameraPacket.decode(Arrays.copyOfRange(bytes,PREFIX,SIZE)).orElse(null);
        return packet == null ? null : new Incoming(packet,wallMs-stamp);
    }

    void accept(Incoming incoming, long nowNs, Sink sink) {
        if (incoming == null) return;
        long id = incoming.packet.id.session();
        if (id != session) {
            int slot = -1;
            for (int i = 0; i < retired.length; ++i) {
                if (retired[i] == 0 || deadlines[i] - nowNs <= 0) { if (slot < 0) slot = i; }
                else if (retired[i] == id) return; // Do not accept a stale writer after a newer session.
            }
            if (session != 0) {
                if (slot < 0) return; // Bad stream; fail closed, don't evict a live tombstone.
                retired[slot] = session;
                deadlines[slot] = nowNs + RETIRED_AGE_MS * 1_000_000L;
            }
            session = id;
            sink.connect(id);
        }
        // Don't grant a new TTL when a worker was delayed or reads the same file twice.
        sink.offer(incoming.packet, nowNs - (incoming.ageMs + 1) * 1_000_000L);
    }

    private static byte[] readWire(Path path) throws IOException {
        var buffer = ByteBuffer.allocate(SIZE+1);
        try (var file = FileChannel.open(path, StandardOpenOption.READ)) {
            if (file.size() != SIZE) return null;
            while (buffer.hasRemaining() && file.read(buffer) > 0) { }
        }
        return buffer.position() == SIZE ? Arrays.copyOf(buffer.array(),SIZE) : null;
    }

    static void watch(Path dir, Sink sink, Runnable listening) throws IOException, InterruptedException {
        Files.createDirectories(dir);
        try (var watcher = dir.getFileSystem().newWatchService()) {
            var file = dir.resolve(FILE);
            dir.register(watcher,StandardWatchEventKinds.ENTRY_CREATE,StandardWatchEventKinds.ENTRY_MODIFY,
                         StandardWatchEventKinds.ENTRY_DELETE);
            var inbox = new CameraInbox();
            if (listening != null) listening.run();
            // No initial read: a previous instance's file is not a connection.
            while (!Thread.currentThread().isInterrupted()) {
                var key = watcher.take();
                boolean check = false;
                for (var event : key.pollEvents()) {
                    if (event.kind() == StandardWatchEventKinds.OVERFLOW || file.getFileName().equals(event.context())) check = true;
                }
                if (check) {
                    byte[] raw;
                    try { raw = readWire(file); }
                    catch (IOException ignored) { raw = null; } // Rename/delete races must not touch renderer state.
                    var sampleNs = System.nanoTime();
                    var incoming = decode(raw,System.currentTimeMillis());
                    if (incoming != null) inbox.accept(incoming,sampleNs,sink);
                    else sink.invalidate(); // Missing, damaged, stale or unreadable: don't use a pending sample.
                }
                if (!key.reset()) break;
            }
        } finally { sink.connect(0); }
    }

    CameraInbox() { }
}
