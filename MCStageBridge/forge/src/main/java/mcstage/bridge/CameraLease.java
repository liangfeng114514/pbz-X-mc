package mcstage.bridge;

/** Single endpoint's guard; no wall clock, I/O, Minecraft hooks, or GPU ownership. */
final class CameraLease {
    private final long maxAgeNs;
    private long session;
    private long lastView;
    private long lastSurface;
    private int width, height;
    private long receivedNs;
    private StageCameraPacket pending;
    private StageCameraPacket active;
    private boolean renderedCandidate;

    CameraLease(long maxAgeNs) {
        if (maxAgeNs <= 0) throw new IllegalArgumentException("Invalid TTL");
        this.maxAgeNs = maxAgeNs;
    }

    // Transport calls this only on a freshly authenticated local-session transition.
    synchronized void connection(long newSession) {
        if (newSession < 0) throw new IllegalArgumentException("Invalid session");
        if (session == newSession) return;
        session = newSession;
        lastView = lastSurface = 0;
        width = height = 0;
        pending = null;
        receivedNs=0;
        renderedCandidate = false; // finish in-flight camera coherently, but cannot publish it
    }

    synchronized boolean offer(StageCameraPacket packet, long nowNs) {
        if (packet == null || session == 0) return false;
        var id = packet.id;
        if (id.session() != session || id.view() <= lastView || id.surface() < lastSurface
                || (id.surface() == lastSurface && (id.width() != width || id.height() != height))) return false;
        if (active != null && id.surface() != active.id.surface()) renderedCandidate = false;
        lastView = id.view(); lastSurface = id.surface();
        width = id.width(); height = id.height();
        receivedNs = nowNs;
        pending = packet;
        return true;
    }

    // Exactly one latch at renderLevel start. Repeated presentation of an immutable
    // transport message cannot refresh its lease or alter this active render frame.
    synchronized StageCameraPacket beginFrame(int renderWidth, int renderHeight, long nowNs) {
        if (active != null) return null; // a second begin must not alter an executing frame
        var prev = pending;
        pending = null;
        long ageNs = nowNs - receivedNs;
        if (prev == null || ageNs < 0 || ageNs > maxAgeNs
                || prev.id.width() != renderWidth || prev.id.height() != renderHeight) return null;
        active = prev;
        renderedCandidate = true;
        return prev;
    }

    synchronized StageCameraPacket activeFrame() { return active; }

    // Not an acknowledgement: the render caller must separately verify the
    // actual applied camera, completed drawing, and submitted GPU buffer lease.
    synchronized boolean stillPublishable(StageCameraPacket used) {
        return active != null && active == used && renderedCandidate && active.id.session() == session;
    }

    synchronized long inputSession(long now){
        return receivedNs!=0&&now>=receivedNs&&now-receivedNs<maxAgeNs ? session : 0;
    }

    synchronized void endFrame() { active = null; renderedCandidate = false; }

    synchronized void discard() { pending = null; receivedNs=0; renderedCandidate = false; }
}
