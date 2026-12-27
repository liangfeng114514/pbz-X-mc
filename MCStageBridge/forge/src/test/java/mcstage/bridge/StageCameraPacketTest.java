package mcstage.bridge;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;

/** Standalone golden contract and turn/resize/late-frame regression. */
public final class StageCameraPacketTest {
    private static int checks;
    private static void test(boolean ok, String name) { checks++; if (!ok) throw new AssertionError(name); }
    private static byte[] data(long session, long view, long surface, int w, int h, float yaw) {
        var id = new ViewFrameContract.Id(session,view,surface,w,h);
        byte[] bytes = Arrays.copyOf(ViewFrameContract.encode(ViewFrameContract.request(id)),StageCameraPacket.SIZE);
        var b = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
        b.putInt(56,0x3156434d);
        b.putDouble(64,1.25).putDouble(72,72).putDouble(80,-4.5);
        b.putFloat(88,yaw).putFloat(92,-22.5f).putFloat(96,4f);
        float[] joml={1.125f,0,0,0, 0,2,0,0, .125f,-.25f,-1.125f,-1, 0,0,-.5f,0};
        for (int i=0;i<joml.length;i++) b.putFloat(104+4*i,joml[i]);
        return bytes;
    }
    private static StageCameraPacket pkt(long s,long v,long g,int w,int h,float yaw) {
        return StageCameraPacket.decode(data(s,v,g,w,h,yaw)).orElseThrow();
    }
    public static void main(String[] args) {
        long s=0x0102030405060708L;
        var a=pkt(s,7,3,1024,576,45);
        test(a.x==1.25 && a.y==72 && a.z==-4.5 && a.pitch==-22.5f && a.roll==4f,"camera pose layout");
        var m=a.copyClip(); test(m[8]==.125f && m[9]==-.25f && m[11]==-1 && m[14]==-.5f,"JOML column payload");
        m[11]=6;test(a.copyClip()[11]==-1,"immutable matrix");
        var raw=data(s,7,3,1024,576,45); test(StageCameraPacket.decode(Arrays.copyOf(raw,167)).isEmpty(),"truncated");
        raw[60]=1; test(StageCameraPacket.decode(raw).isEmpty(),"reserved byte");
        raw=data(s,7,3,1024,576,Float.NaN);test(StageCameraPacket.decode(raw).isEmpty(),"invalid angle");
        raw=data(s,7,3,1024,576,45);ByteBuffer.wrap(raw).order(ByteOrder.LITTLE_ENDIAN).putFloat(104+44,1);
        test(StageCameraPacket.decode(raw).isEmpty(),"D3D handedness cannot pass as GL");
        var latch=new CameraLease(80);
        test(!latch.offer(a,100),"not negotiated");latch.connection(s);
        test(latch.offer(a,100),"offer"); test(latch.beginFrame(1024,576,110)==a,"latch exact request");
        var b=pkt(s,8,3,1024,576,95);
        test(latch.offer(b,115),"new camera during drawing");test(latch.activeFrame()==a,"whole frame retains old camera");
        latch.endFrame();test(latch.activeFrame()==null,"clear after execution");
        test(latch.beginFrame(1024,576,121)==b,"next frame latches actual new camera");latch.endFrame();
        test(!latch.offer(b,126),"duplicate not refreshed");test(latch.beginFrame(1024,576,126)==null,"no stale image if host paused");
        var wrongSize=pkt(s,9,3,1280,720,100);
        test(!latch.offer(wrongSize,130),"resize requires generation");
        var resized=pkt(s,9,4,1280,720,100);test(latch.offer(resized,132),"resize new generation");
        test(latch.beginFrame(1024,576,135)==null,"old stage buffer cannot consume resizes");
        var expired=pkt(s,10,4,1280,720,100);test(latch.offer(expired,140),"queue to source");
        test(latch.beginFrame(1280,720,221)==null,"expired before render rejected");
        latch.connection(s+1);test(!latch.offer(expired,223),"previous connection rejected");
        var restarted=pkt(s+1,1,1,1024,576,45);test(latch.offer(restarted,230),"new session even if view numbers restart");
        test(latch.beginFrame(1024,576,231)==restarted,"new session projection");
        test(latch.stillPublishable(restarted),"current active candidate");
        latch.connection(0);
        test(latch.activeFrame()==restarted,"disconnect preserves coherent in-flight view");
        test(!latch.stillPublishable(restarted),"disconnected frame cannot publish");
        latch.endFrame();test(latch.activeFrame()==null,"drop render state at end");
        System.out.println("StageCameraPacket: "+checks+" Java checks passed");
    }
}
