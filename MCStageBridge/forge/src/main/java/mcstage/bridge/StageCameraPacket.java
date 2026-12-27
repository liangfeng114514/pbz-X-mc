package mcstage.bridge;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;
import java.util.Optional;

/** Immutable decode of a calibrated camera request. Decoding alone never changes a Camera. */
final class StageCameraPacket {
    private static final int MAGIC = 0x3156434d;
    static final int SIZE = 168;
    final ViewFrameContract.Id id;
    final double x, y, z;
    final float yaw, pitch, roll;
    private final float[] clipColumnMajor;

    private StageCameraPacket(ViewFrameContract.Id id, double x, double y, double z,
                              float yaw, float pitch, float roll, float[] clip) {
        this.id = id;
        this.x = x; this.y = y; this.z = z;
        this.yaw = yaw; this.pitch = pitch; this.roll = roll;
        this.clipColumnMajor = clip;
    }

    float[] copyClip() { return clipColumnMajor.clone(); }

    static Optional<StageCameraPacket> decode(byte[] data) {
        if (data == null || data.length != SIZE) return Optional.empty();
        // The input is a completed packet snapshot, not an aliased live mmap region.
        var request = ViewFrameContract.decode(Arrays.copyOf(data, ViewFrameContract.SIZE));
        if (request.isEmpty() || request.get().kind() != ViewFrameContract.REQUEST) return Optional.empty();
        var b = ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN);
        if (b.getInt(56) != MAGIC || b.getInt(60) != 0 || b.getInt(100) != 0) return Optional.empty();
        double x = b.getDouble(64), y = b.getDouble(72), z = b.getDouble(80);
        float yaw = b.getFloat(88), pitch = b.getFloat(92), roll = b.getFloat(96);
        if (!bounded(x,30_000_000) || !bounded(y,30_000_000) || !bounded(z,30_000_000)
                || !bounded(yaw,180) || !bounded(pitch,90) || !bounded(roll,180)) return Optional.empty();
        var clip = new float[16];
        for (int i = 0; i < 16; i++) {
            clip[i] = b.getFloat(104+i*4);
            if (!bounded(clip[i],10_000)) return Optional.empty();
        }
        if (clip[0] <= 0 || clip[5] <= 0 || clip[3] != 0 || clip[7] != 0 || clip[11] != -1 || clip[15] != 0
                || clip[2] != 0 || clip[6] != 0 || clip[12] != 0 || clip[13] != 0) return Optional.empty();
        final double determinant = (double)clip[0]*clip[5] - (double)clip[4]*clip[1];
        if (determinant <= 1e-8 || clip[10] >= -1 || clip[14] >= 0) return Optional.empty();
        final double nearPlane = clip[14]/((double)clip[10]-1), farPlane = clip[14]/((double)clip[10]+1);
        if (nearPlane < .001 || nearPlane >= farPlane || farPlane > 4096) return Optional.empty();
        return Optional.of(new StageCameraPacket(request.get().id(), x, y, z, yaw, pitch, roll, clip));
    }

    private static boolean bounded(double value, double limit) {
        return Double.isFinite(value) && Math.abs(value) <= limit;
    }
}
