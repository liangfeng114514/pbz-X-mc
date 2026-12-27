package mcstage.bridge;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.Arrays;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

/** Real OS WatchService and ATOMIC_MOVE, with a separate, deterministic lease clock test. */
public final class CameraInboxTest {
    private static int checks;
    private static void check(boolean ok,String name){ if (!ok) throw new AssertionError(name); ++checks; }
    private static byte[] message(long session,long seq,long gen,int w,int h,long now){
        var id = new ViewFrameContract.Id(session,seq,gen,w,h);
        var out = ByteBuffer.allocate(CameraInbox.SIZE).order(ByteOrder.LITTLE_ENDIAN);
        out.putInt(CameraInbox.MAGIC).putInt(0).putLong(now);
        out.put(ViewFrameContract.encode(ViewFrameContract.request(id))).putInt(0x3156434d).putInt(0);
        out.putDouble(1).putDouble(2).putDouble(3).putFloat(17).putFloat(-9).putFloat(3).putInt(0);
        for (float f : new float[]{2,0,0,0, 0,3,0,0, .01f,0,-1.002f,-1, 0,0,-.2f,0}) out.putFloat(f);
        return out.array();
    }
    private static final class Endpoint implements CameraInbox.Sink {
        final CameraLease lease = new CameraLease(CameraInbox.TTL_MS*1_000_000);
        final LinkedBlockingQueue<Long> events = new LinkedBlockingQueue<>();
        @Override public void connect(long id) { lease.connection(id); }
        @Override public void offer(StageCameraPacket packet,long ns){ if(lease.offer(packet,ns)) events.add(packet.id.view()); }
        @Override public void invalidate(){ lease.discard(); events.add(-1L); }
    }
    private static void atomic(Path dir,byte[] data) throws Exception {
        var tmp=dir.resolve("writer.tmp");
        Files.write(tmp,data);
        Files.move(tmp,dir.resolve(CameraInbox.FILE),StandardCopyOption.ATOMIC_MOVE,StandardCopyOption.REPLACE_EXISTING);
    }
    private static void protocol(){
        long wall=4000, n=1_000_000_000L;
        var rx=new CameraInbox();var end=new Endpoint();
        var a=message(31,9,1,640,360,wall-54);
        var p=CameraInbox.decode(a,wall);
        check(p!=null && p.ageMs()==54,"wire and age");
        check(CameraInbox.decode(a,wall+66)==null,"expired");
        check(CameraInbox.decode(a,wall-55)==null,"future timestamp");
        check(CameraInbox.decode(Arrays.copyOf(a,a.length-1),wall)==null,"torn publish");
        var bad=a.clone();bad[4]=1;check(CameraInbox.decode(bad,wall)==null,"reserved header");
        rx.accept(p,n,end);
        rx.accept(p,n+50_000_000,end);
        check(end.events.size()==1,"duplicate not renewed");
        check(end.lease.beginFrame(640,360,n+66_000_000)==null,"lease uses original send deadline");
        rx.accept(CameraInbox.decode(message(31,10,1,640,360,wall),wall),n,end);
        var f=end.lease.beginFrame(640,360,n);
        check(f!=null && f.id.view()==10,"latched render");
        rx.accept(CameraInbox.decode(message(31,11,2,800,450,wall),wall),n,end);
        check(end.lease.activeFrame()==f && !end.lease.stillPublishable(f),"resize revokes old return but not in-flight pose");
        end.lease.endFrame();
        check(end.lease.beginFrame(640,360,n)==null,"different current size");
        rx.accept(CameraInbox.decode(message(39,1,1,800,450,wall),wall),n,end);
        rx.accept(CameraInbox.decode(message(31,12,2,800,450,wall),wall),n,end);
        f=end.lease.beginFrame(800,450,n);
        check(f!=null&&f.id.session()==39,"retired writer cannot take over");
        end.invalidate();
        check(f==end.lease.activeFrame()&&!end.lease.stillPublishable(f),"invalidation preserves pose but forbids return");
        end.lease.endFrame();
        check(end.lease.beginFrame(800,450,n)==null,"no stale render after invalidation");
    }
    private static long next(Endpoint ep) throws Exception {
        Long v=ep.events.poll(3,TimeUnit.SECONDS);
        if (v==null) throw new AssertionError("timed out waiting for WatchService");
        return v;
    }
    private static void watch() throws Exception {
        var dir=Files.createTempDirectory("mcstage-watch-test-");
        var listening=new CountDownLatch(1);var ep=new Endpoint();var error=new AtomicReference<Throwable>();
        atomic(dir,message(5,1,1,640,360,System.currentTimeMillis()));
        var watcher=new Thread(()->{
            try {CameraInbox.watch(dir,ep,listening::countDown);}
            catch(InterruptedException expected){Thread.currentThread().interrupt();}
            catch(Exception e){error.set(e);}
        });
        watcher.start();
        try {
            check(listening.await(3,TimeUnit.SECONDS),"watch registered");
            check(ep.events.poll(150,TimeUnit.MILLISECONDS)==null,"old disk snapshot not consumed");
            atomic(dir,message(9,2,1,640,360,System.currentTimeMillis()));
            check(next(ep)==2,"Windows accepts complete atomic replacement");
            atomic(dir,message(9,3,2,800,450,System.currentTimeMillis()));
            check(next(ep)==3,"second replacement after reading file");
            Files.delete(dir.resolve(CameraInbox.FILE));
            check(next(ep)==-1,"delete revokes pending lease");
            check(ep.lease.beginFrame(800,450,System.nanoTime())==null,"no draw off deleted mailbox");
        } finally {
            watcher.interrupt();watcher.join(3000);
            Files.deleteIfExists(dir.resolve(CameraInbox.FILE));Files.deleteIfExists(dir.resolve("writer.tmp"));
            Files.delete(dir);
        }
        check(!watcher.isAlive()&&error.get()==null,"watch shuts down cleanly");
    }
    public static void main(String[] args) throws Exception {
        protocol();watch();System.out.println("CameraInbox: "+checks+" checks passed");
    }
}
