package mcstage.bridge;

import org.lwjgl.opengl.GL;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardWatchEventKinds;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.TimeUnit;

import static org.lwjgl.opengl.GL32C.*;
import static org.lwjgl.opengl.EXTMemoryObject.*;
import static org.lwjgl.opengl.EXTMemoryObjectWin32.*;
import static org.lwjgl.opengl.EXTSemaphore.*;
import static org.lwjgl.opengl.EXTSemaphoreWin32.*;

/** Windows-only, one-off exclusive slot owned by the D3D12 receiver. */
final class SteveInterop {
    private static final String TOKEN=System.getProperty("mcstage.sharedToken", "");
    private static final boolean LIVE=Boolean.getBoolean("mcstage.liveStage");
    private static final LiveSlot[] SLOTS={new LiveSlot(),new LiveSlot(),new LiveSlot(),new LiveSlot(),new LiveSlot(),new LiveSlot()};
    private static final int[] NO_BUFFERS={};
    private static int nextSlot;
    private static final int[] FORMATS={GL_RGBA8,GL_RGBA16F,GL_R32F};
    private static final int[] GENERAL={GL_LAYOUT_GENERAL_EXT,GL_LAYOUT_GENERAL_EXT,GL_LAYOUT_GENERAL_EXT};
    private static final ArrayBlockingQueue<ViewFrameContract.Id> ack=new ArrayBlockingQueue<>(1);
    private static volatile Offer ready;
    private static boolean imported;
    private SteveInterop() {}

    static boolean requested() {return !TOKEN.isEmpty();}
    static boolean live() {return LIVE && requested();}
    static String token() {return TOKEN;}
    private static final class LiveSlot {
        volatile Offer offer;
        volatile long released; // worker confirms PBZ actually retired the textures
        volatile ViewFrameContract.Id id; // write id then submit odd to the worker
        volatile long submitted;
        long published; // worker only
        Textures textures; // render thread only
    }
    static void start() {
        if(!requested() || !Boolean.getBoolean("mcstage.surfaceProbe")) return;
        if(!TOKEN.matches("[a-f0-9]{32}")){BridgeMod.LOG.warn("[MCStageSurface] malformed shared slot token");return;}
        if(LIVE && !TOKEN.endsWith("0"))return;
        var t=new Thread(LIVE?SteveInterop::serveLive:SteveInterop::serve,"MCStageSurface-Handshake");
        t.setDaemon(true);t.start();
    }

    record Offer(int width,int height,long[] handles,long fence,LiveSlot slot) {
        boolean matches(ViewFrameContract.Id id) {return width==id.width() && height==id.height();}
        boolean streaming(){return slot!=null;}
        Textures borrow(){
            if(slot==null){var t=new Textures();try{t.importSlot(this);return t;}catch(RuntimeException|LinkageError e){t.delete();throw e;}}
            if(slot.textures==null){var t=new Textures();try{t.importSlot(this);slot.textures=t;}catch(RuntimeException|LinkageError e){t.delete();throw e;}}
            slot.textures.acquire(slot.submitted==0?0:slot.submitted+1);
            return slot.textures;
        }
    }
    private static Offer readOffer(Path offer,String token,LiveSlot slot) throws IOException {
        byte[] bytes;
        try(var in=Files.newInputStream(offer)){bytes=in.readNBytes(361);}
        if(bytes.length==0 || bytes.length>360)return null;
        var words=new String(bytes,StandardCharsets.US_ASCII).trim().split(" ");
        if(words.length!=9 || !words[0].equals("MCSS1") || !words[1].equals(token)
                || number(words[2])!=ProcessHandle.current().pid()) return null;
        for(int i=3;i<9;i++) if(number(words[i])<=0) return null;
        int w=Math.toIntExact(number(words[3])),h=Math.toIntExact(number(words[4]));
        if(w>3840 || h>2160 || w<=0 || h<=0) return null;
        return new Offer(w,h,new long[]{number(words[5]),number(words[6]),number(words[7])},number(words[8]),slot);
    }
    private static void serveLive(){
        String local=System.getenv("LOCALAPPDATA");
        if(local==null||local.isBlank())return;
        var dir=Path.of(local,"MCStageBridge");
        var root=TOKEN.substring(0,31);
        try {
            Files.createDirectories(dir);
            while(!Thread.currentThread().isInterrupted()){
                boolean connected=false;
                for(int i=0;i<SLOTS.length;i++){
                    var s=SLOTS[i];var nonce=root+i;
                    var path=dir.resolve("surface-"+nonce);
                    if(s.offer==null){
                        var offer=Path.of(path+".offer");
                        if(!Files.isRegularFile(offer))continue;
                        s.offer=readOffer(offer,nonce,s);
                        if(s.offer==null)continue;
                        BridgeMod.LOG.info("[MCStageLive] negotiated slot {} {}x{}",i,s.offer.width,s.offer.height);
                    }
                    connected=true;
                    long signal=s.submitted;
                    if(signal!=s.published){
                        var shot=s.id; // cannot change until this very odd value receives a free notification
                        if(shot==null || !s.offer.matches(shot))throw new IllegalStateException("invalid retained surface ID");
                        var tmp=Path.of(path+".ack.tmp");var ackPath=Path.of(path+".ack");
                        try {
                            Files.write(tmp,ViewFrameContract.encode(ViewFrameContract.rendered(shot,signal,signal)));
                            Files.move(tmp,ackPath,StandardCopyOption.ATOMIC_MOVE,StandardCopyOption.REPLACE_EXISTING);
                            s.published=signal;
                        } catch (java.nio.file.AccessDeniedException race) {
                            // PBZ may momentarily hold the previous ack open; retry next tick.
                            try { Files.deleteIfExists(tmp); } catch (IOException ignored) {}
                        }
                    }
                    if(signal!=0 && s.released!=signal+1){
                        var free=Path.of(path+".free");
                        try(var in=Files.newInputStream(free)){
                            var a=in.readNBytes(19);
                            if(a.length<=18 && number(new String(a,StandardCharsets.US_ASCII))==signal+1)s.released=signal+1;
                        }catch(java.nio.file.NoSuchFileException | java.nio.file.AccessDeniedException | IllegalArgumentException ignored){}
                    }
                }
                LiveControl.publishSteve(dir);
                if(connected)LiveControl.refresh(dir.resolve("surface-"+TOKEN+".input"));
                // No filesystem operations in a Forge render callback.
                Thread.sleep(connected?4:125);
            }
        }catch(InterruptedException e){Thread.currentThread().interrupt();}
        catch(IOException|RuntimeException e){BridgeMod.LOG.warn("[MCStageLive] streaming control closed: {}",e.toString());}
        finally {for(var s:SLOTS)s.offer=null;}
    }
    private static void serve() {
        String local=System.getenv("LOCALAPPDATA");
        if(local==null || local.isBlank()) return;
        var dir=Path.of(local,"MCStageBridge");
        var offer=dir.resolve("surface-"+TOKEN+".offer");
        var result=dir.resolve("surface-"+TOKEN+".ack");
        var temp=dir.resolve("surface-"+TOKEN+".tmp");
        try {
            Files.createDirectories(dir);
            try (var watch=dir.getFileSystem().newWatchService()) {
                dir.register(watch, StandardWatchEventKinds.ENTRY_CREATE, StandardWatchEventKinds.ENTRY_MODIFY);
                long until=System.nanoTime()+TimeUnit.SECONDS.toNanos(75);
                while(!Files.isRegularFile(offer)) {
                    long left=until-System.nanoTime();
                    if(left<=0) return;
                    var key=watch.poll(left,TimeUnit.NANOSECONDS);
                    if(key==null) return;
                    key.pollEvents();
                    if(!key.reset()) return;
                }
                if(Files.exists(result) || Files.exists(temp)) return;
                var next=readOffer(offer,TOKEN,null);
                if(next==null)return;
                ready=next;
                BridgeMod.LOG.info("[MCStageSurface] one-shot D3D12 slot negotiated {}x{}",next.width,next.height);
                var id=ack.poll(90,TimeUnit.SECONDS);
                if(id!=null && next.matches(id)) {
                    var data=ViewFrameContract.encode(ViewFrameContract.rendered(id,1,1));
                    Files.write(temp,data,java.nio.file.StandardOpenOption.CREATE_NEW,java.nio.file.StandardOpenOption.WRITE);
                    try {Files.move(temp,result,StandardCopyOption.ATOMIC_MOVE);}
                    finally {Files.deleteIfExists(temp);}
                }
            }
        } catch(InterruptedException ex) {Thread.currentThread().interrupt();}
        catch(IOException | RuntimeException ex) {BridgeMod.LOG.warn("[MCStageSurface] shared control channel closed: {}",ex.getClass().getSimpleName());}
        finally {ready=null;}
    }

    private static long number(String word) {
        if(!word.matches("[0-9]{1,18}")) throw new IllegalArgumentException("invalid slot field");
        return Long.parseLong(word);
    }
    static Offer forCamera(ViewFrameContract.Id id) {
        if(live()){
            for(int j=0;j<SLOTS.length;j++){
                int i=(nextSlot+j)%SLOTS.length;
                var s=SLOTS[i];var o=s.offer;var prior=s.submitted;
                if(o!=null && o.matches(id) && (prior==0||s.released==prior+1)){
                    nextSlot=(i+1)%SLOTS.length;return o;
                }
            }
            return null;
        }
        var o=ready;
        return !imported && o!=null && o.matches(id) ? o : null;
    }
    static final class Textures {
        final int[] ids=new int[3],memory=new int[3];
        private int semaphore;
        private long waited;
        private final long[] target={0};
        void importSlot(Offer o) {
            if(!o.streaming()){
                if(imported) throw new IllegalStateException("slot reuse is prohibited");
                imported=true;
            }
            var cap=GL.getCapabilities();
            if(!cap.GL_EXT_memory_object_win32 || !cap.GL_EXT_semaphore_win32)
                throw new IllegalStateException("GL external Win32 support unavailable");
            // The isolated, short-lived JVM owns the four duplicated NT handles until it exits.
            for(int i=0;i<ids.length;++i) {
                memory[i]=glCreateMemoryObjectsEXT();
                if(memory[i]==0) throw new IllegalStateException("cannot allocate GL memory object");
                glMemoryObjectParameteriEXT(memory[i],GL_DEDICATED_MEMORY_OBJECT_EXT,GL_TRUE);
                glImportMemoryWin32HandleEXT(memory[i],0,GL_HANDLE_TYPE_D3D12_RESOURCE_EXT,o.handles[i]);
                ids[i]=glGenTextures();glBindTexture(GL_TEXTURE_2D,ids[i]);
                glTexStorageMem2DEXT(GL_TEXTURE_2D,1,FORMATS[i],o.width,o.height,memory[i],0);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            }
            semaphore=glGenSemaphoresEXT();
            if(semaphore==0) throw new IllegalStateException("cannot allocate GL semaphore");
            glImportSemaphoreWin32HandleEXT(semaphore,GL_HANDLE_TYPE_D3D12_FENCE_EXT,o.fence);
        }
        void acquire(long even){
            if(even<=waited)return;
            target[0]=even;
            glSemaphoreParameterui64vEXT(semaphore,GL_D3D12_FENCE_VALUE_EXT,target);
            glWaitSemaphoreEXT(semaphore,NO_BUFFERS,ids,GENERAL);
            waited=even;
        }
        void signal(ViewFrameContract.Id id,Offer offer) {
            var slot=offer.slot;
            long odd=slot==null||slot.submitted==0?1:slot.submitted+2;
            target[0]=odd;
            glSemaphoreParameterui64vEXT(semaphore,GL_D3D12_FENCE_VALUE_EXT,target);
            glSignalSemaphoreEXT(semaphore,NO_BUFFERS,ids,GENERAL);
            glFlush();
            if(slot!=null){slot.id=id;slot.submitted=odd;}
            else if(!ack.offer(id))throw new IllegalStateException("one-shot ACK already queued");
        }
        void delete() {
            if(semaphore!=0) glDeleteSemaphoresEXT(semaphore);
            for(int i=0;i<ids.length;++i) {
                if(ids[i]!=0) glDeleteTextures(ids[i]);
                if(memory[i]!=0) glDeleteMemoryObjectsEXT(memory[i]);
            }
        }
    }
}
