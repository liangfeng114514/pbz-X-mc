#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <limits>
#include <ostream>

// CPU observations only. Every method is called under the existing render trace
// lock. No new D3D work, waits, file operations or allocations in the capture path.
namespace stage::frameaudit {
enum class Outcome : unsigned {
    none, noSource, sourceClock, staleSource, previewExpired, batchLimit, tailIndex,
    missed, shape, state, camera, depth, queue, viewAge, noPose, poseMismatch,
    feetDelta, optical, velocityMissing, velocityUnknown, targets, prepare, submitted
};
inline constexpr const char* name(Outcome o){
    constexpr const char* names[]{"no_candidate","no_source","source_clock","stale_source","preview_expired","batch_limit","tail_index",
        "unsafe_trace","edge_shape","edge_state","edge_camera","edge_depth","edge_queue","edge_view_age","no_pose","pose_mismatch",
        "feet_delta","optical","velocity_missing","velocity_unknown","targets","prepare_failed","submitted"};
    return names[static_cast<unsigned>(o)];
}
enum class Pulse { sceneWork, displayOnlyCandidate, uncertain, unpresented };
inline constexpr const char* name(Pulse p){
    constexpr const char* names[]{"scene_work","display_only_candidate","uncertain","unpresented"};
    return names[static_cast<unsigned>(p)];
}
constexpr unsigned unknownState=(std::numeric_limits<unsigned>::max)();
struct Attempt {
    Outcome outcome{};
    uint64_t at{}, session{}, view{}, surface{}, requestAt{}, acceptedAt{}, fence{}, poseEpoch{}, liveViewAt{};
    uint64_t currentPoseEpoch{};
    int poseMatch{-1}, sourceSlot{-1};
    int x{},y{},w{},h{},backW{},backH{};
    double forwardDot{2}, cameraShift{-1}, feetShift{-1}, fovSource{-1}, fovLive{-1};
    unsigned velocityState{unknownState}, zState{unknownState}, stencilState{unknownState};
};
#if defined(MCSTAGE_IPC_TRACE)
enum class MailboxOffer : unsigned { none, queued, ambiguous, budget, uncertain, unsafe, noCandidate, rejected };
inline constexpr const char* name(MailboxOffer offer){
    constexpr const char* names[]{"", "queued", "ambiguous", "budget", "uncertain", "unsafe", "no_candidate", "offer_rejected"};
    return names[static_cast<unsigned>(offer)];
}
#endif
struct Frame {
    Attempt last;
#if defined(MCSTAGE_IPC_TRACE)
    MailboxOffer offer{};
    uint64_t offeredStamp{};
#endif
    unsigned tries{}, draws{}, resolved{}, readErrors{}, signalErrors{}, projected{}, water{};
    uint64_t samples{};
    bool hasPulse{};
};
struct Present {
    unsigned number{}, frame{};
    uint64_t at{};
    Pulse kind{};
    bool hasFrame{}, fg2x{}, unsafe{}, camera{};
    unsigned color{}, depth{};
};
class Trace {
    static constexpr size_t capacity=4096;
    std::array<Frame,capacity> frames{};
    std::array<Present,capacity> presents{};
    uint64_t epoch{};
    unsigned base{}, pulses{}, lastWork{}, maxFrame{}, outputW{}, outputH{};
    bool active_{}, hasWork{}, hasFrames{};
    constexpr Frame* find(unsigned frame){
        if(!active_||frame-base>=frames.size())return nullptr;
        if(!hasFrames||frame-base>maxFrame)maxFrame=frame-base;
        hasFrames=true;
        return &frames[frame-base];
    }
    void row(std::ostream& o,const Present& p,const Frame& f) const {
        const auto& a=f.last;
        o << epoch << ',' << p.number << ',' << name(p.kind) << ',';
        if(p.hasFrame)o << p.frame;
        o << ',' << p.at << ',' << p.fg2x << ',' << p.unsafe << ',' << p.color << ',' << p.depth << ',' << p.camera
          << ',' << outputW << ',' << outputH << ',' << f.tries << ',' << name(a.outcome) << ',' << f.draws
          << ',' << f.resolved << ',' << f.readErrors << ',' << f.signalErrors << ',';
        if(f.resolved)o << f.samples;
        o << ',' << f.projected << ',' << f.water << ',' << a.at << ',' << a.session << ',' << a.view << ',' << a.surface
          << ',' << a.requestAt << ',' << a.acceptedAt << ',' << a.sourceSlot << ',' << a.fence << ',' << a.poseEpoch
          << ',' << a.currentPoseEpoch << ',' << a.poseMatch << ',' << a.liveViewAt
          << ',' << a.x << ',' << a.y << ',' << a.w << ',' << a.h << ',' << a.backW << ',' << a.backH
          << ',' << a.forwardDot << ',' << a.cameraShift << ',' << a.feetShift << ',' << a.fovSource << ',' << a.fovLive
          << ',' << a.velocityState << ',' << a.zState << ',' << a.stencilState;
#if defined(MCSTAGE_IPC_TRACE)
        if(p.kind!=Pulse::displayOnlyCandidate)o<<','<<name(f.offer)<<','<<f.offeredStamp;
        else o<<",,";
#endif
        o << '\n';
    }
public:
    constexpr bool active() const {return active_;}
    constexpr uint64_t token() const {return active_?epoch:0;}
    constexpr bool recording(unsigned frame) const {return active_&&!capReached()&&frame-base<frames.size();}
    constexpr void begin(unsigned frame,uint64_t started,unsigned width,unsigned height){
        frames.fill({}); base=frame; epoch=started; pulses=lastWork=maxFrame=0;
        outputW=width; outputH=height; hasWork=hasFrames=false; active_=true;
    }
    constexpr void attempt(unsigned frame,const Attempt& a){
        if(!recording(frame))return;
        if(auto* f=find(frame)){
            ++f->tries;
            // Once drawn, a later failed candidate must not erase the submitted source metadata.
            if(!f->draws||a.outcome==Outcome::submitted)f->last=a;
            if(a.outcome==Outcome::submitted)++f->draws;
        }
    }
#if defined(MCSTAGE_IPC_TRACE)
    constexpr void cameraOffer(unsigned frame,MailboxOffer state,uint64_t stamp){
        if(!recording(frame))return;
        if(auto* f=find(frame)){f->offer=state;f->offeredStamp=stamp;}
    }
#endif
    constexpr void gpu(uint64_t token,unsigned frame,bool resolved,bool signalFailed,uint64_t n,bool reprojected,bool drewWater){
        if(!token||token!=this->token())return;
        if(auto* f=find(frame)){
            if(signalFailed)++f->signalErrors;
            else if(!resolved)++f->readErrors;
            else{++f->resolved; f->samples+=n;}
            f->projected+=reprojected; f->water+=drewWater;
        }
    }
    constexpr void present(unsigned frame,Pulse kind,uint64_t at,bool fg2x,bool unsafe,unsigned color,unsigned depth,bool camera){
        if(!active_||pulses>=presents.size())return;
        const bool extra=kind==Pulse::displayOnlyCandidate;
        if(!extra){
            if(auto* f=find(frame))f->hasPulse=true;
            if(kind==Pulse::sceneWork){lastWork=frame;hasWork=true;}
        }
        const bool linked=!extra||hasWork;
        const unsigned scene=extra?lastWork:frame;
        presents[pulses]={pulses+1,scene,at,kind,linked,fg2x,unsafe,camera,color,depth};
        ++pulses;
    }
    constexpr const Frame* scene(unsigned frame) const {
        return frame-base<frames.size()&&(frames[frame-base].tries||frames[frame-base].hasPulse)?&frames[frame-base]:nullptr;
    }
    constexpr const Present* pulse(unsigned index) const {return index<pulses?&presents[index]:nullptr;}
    constexpr unsigned count() const {return pulses;}
    constexpr bool capReached() const {return pulses==presents.size();}
    constexpr void disarm(){active_=false;}
    void write(std::ostream& o) const {
        o << "capture_ms,pulse,pulse_kind,scene_frame,present_ms,fg2x,unsafe,color,depth,camera,output_w,output_h,attempts,outcome,draws,resolved,read_errors,signal_errors,samples,projected_retired,water_retired,attempt_ms,session,view,surface,request_ms,accepted_ms,source_slot,odd_fence,source_pose_epoch,current_pose_epoch,pose_match,live_view_ms,rect_x,rect_y,rect_w,rect_h,backing_w,backing_h,forward_dot,camera_shift_cm,feet_shift_cm,source_hfov,live_hfov,velocity_state,z_state,stencil_state";
#if defined(MCSTAGE_IPC_TRACE)
        o << ",mailbox_offer,mailbox_sample_ms";
#endif
        o << '\n';
        const Frame empty{};
        for(unsigned i=0;i<pulses;++i){
            const auto& p=presents[i];
            const auto gap=p.frame-base;
            // Extra pulses are only associated with the preceding scene-work pulse,
            // not a claim that they show that exact frame or were displayed.
            row(o,p,p.hasFrame&&gap<frames.size()?frames[gap]:empty);
        }
        if(hasFrames)for(unsigned i=0;i<=maxFrame;++i){
            if(!frames[i].hasPulse&&frames[i].tries)
                row(o,Present{0,base+i,0,Pulse::unpresented,true},frames[i]);
        }
    }
};
// Clear separation from the game state; the only consumers are the renderer's
// existing scene / Present hooks while their mutex is held.
inline Trace& trace(){static Trace t;return t;}
struct Note {
    unsigned frame{};
    bool enabled{};
    Attempt a;
    ~Note(){if(enabled)trace().attempt(frame,a);}
};
}
