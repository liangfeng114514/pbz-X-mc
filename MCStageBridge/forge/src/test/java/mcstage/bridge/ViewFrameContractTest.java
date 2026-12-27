package mcstage.bridge;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;
import java.util.HexFormat;

/** Standalone JDK 17 fixture, no Minecraft process, assets, or test dependencies. */
public final class ViewFrameContractTest {
    private static int checks;
    private static void require(boolean condition, String label) {
        checks++;
        if (!condition) throw new AssertionError(label);
    }

    public static void main(String[] args) {
        var id = new ViewFrameContract.Id(0x0102030405060708L, 9, 3, 1024, 576);
        var request = ViewFrameContract.request(id);
        var reply = ViewFrameContract.rendered(id, 111, 0x1020304050607080L);
        byte[] expected = HexFormat.of().parseHex(
                "4d53433101000200080706050403020109000000000000000300000000000000"
                + "00040000400200006f000000000000008070605040302010");
        require(Arrays.equals(ViewFrameContract.encode(reply), expected), "canonical wire bytes");
        require(ViewFrameContract.decode(expected).orElseThrow().equals(reply), "decode PBZ bytes");
        require(ViewFrameContract.decode(ViewFrameContract.encode(request)).orElseThrow().equals(request), "request round trip");
        require(ViewFrameContract.decode(Arrays.copyOf(expected, 55)).isEmpty(), "truncated");
        require(ViewFrameContract.decode(Arrays.copyOf(expected, 57)).isEmpty(), "extra bytes");
        require(ViewFrameContract.decode(null).isEmpty(), "null");
        for (int part : new int[] {0, 4, 6}) {
            byte[] b = expected.clone();
            b[part] = 0;
            require(ViewFrameContract.decode(b).isEmpty(), "bad header at " + part);
        }
        for (int offset : new int[] {8, 16, 24, 40, 48}) {
            byte[] b = expected.clone();
            ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN).putLong(offset, -1);
            require(ViewFrameContract.decode(b).isEmpty(), "bad identity or sequence at " + offset);
        }
        for (int offset : new int[] {32, 36}) {
            byte[] b = expected.clone();
            ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN).putInt(offset, 16385);
            require(ViewFrameContract.decode(b).isEmpty(), "unsupported size at " + offset);
        }
        byte[] requestWithFence = ViewFrameContract.encode(request);
        requestWithFence[48] = 1;
        require(ViewFrameContract.decode(requestWithFence).isEmpty(), "request unexpectedly has a fence");
        try {
            ViewFrameContract.encode(ViewFrameContract.rendered(id, 1, 0));
            throw new AssertionError("zero fence encoded");
        } catch (IllegalArgumentException expectedFailure) {
            require(true, "zero fence refused");
        }
        System.out.println("ViewFrameContract: " + checks + " Java checks passed");
    }
}
