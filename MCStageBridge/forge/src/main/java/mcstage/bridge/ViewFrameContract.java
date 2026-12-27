package mcstage.bridge;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Optional;

/** Control-plane metadata; a caller may publish rendered only after using the latched view. */
final class ViewFrameContract {
    static final int SIZE = 56;
    private static final int MAGIC = 0x3143534d;
    private static final short VERSION = 1;
    static final short REQUEST = 1;
    static final short RENDERED = 2;

    record Id(long session, long view, long surface, int width, int height) {
        boolean valid() {
            return session > 0 && view > 0 && surface > 0 && width > 0 && width <= 16384
                    && height > 0 && height <= 16384;
        }
    }

    record Packet(short kind, Id id, long frame, long ready) {
        boolean valid() {
            return id != null && id.valid() && ((kind == REQUEST && frame == 0 && ready == 0)
                    || (kind == RENDERED && frame > 0 && ready > 0));
        }
    }

    static Packet request(Id id) { return new Packet(REQUEST, id, 0, 0); }

    static Packet rendered(Id snapshotUsed, long frame, long ready) {
        return new Packet(RENDERED, snapshotUsed, frame, ready);
    }

    static byte[] encode(Packet packet) {
        if (!packet.valid()) throw new IllegalArgumentException("Invalid view frame packet");
        final Id id = packet.id();
        return ByteBuffer.allocate(SIZE).order(ByteOrder.LITTLE_ENDIAN)
                .putInt(MAGIC).putShort(VERSION).putShort(packet.kind())
                .putLong(id.session()).putLong(id.view()).putLong(id.surface())
                .putInt(id.width()).putInt(id.height()).putLong(packet.frame()).putLong(packet.ready())
                .array();
    }

    static Optional<Packet> decode(byte[] snapshot) {
        if (snapshot == null || snapshot.length != SIZE) return Optional.empty();
        final ByteBuffer b = ByteBuffer.wrap(snapshot).order(ByteOrder.LITTLE_ENDIAN);
        if (b.getInt() != MAGIC || b.getShort() != VERSION) return Optional.empty();
        final short kind = b.getShort();
        final Id id = new Id(b.getLong(), b.getLong(), b.getLong(), b.getInt(), b.getInt());
        final Packet p = new Packet(kind, id, b.getLong(), b.getLong());
        return p.valid() ? Optional.of(p) : Optional.empty();
    }

    private ViewFrameContract() { }
}
