// Test-only native scene preview. Included after PbzSceneBoundary and StageSceneOps.
namespace scenepreview {
using namespace stage::surface;
static constexpr auto colorState=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
static constexpr UINT maxOriginal=128,extraPresents=720;
static constexpr uint64_t maxPreviewMs=8000;
struct GateStats {
    uint64_t shape{},state{},camera{},depth{},queue{},age{},passed{},noSource{},staleSource{},pose{};
};
inline GateStats& gateStats(){static GateStats s{};return s;}
inline void reset(){gateStats()=GateStats{};}
bool gate(const boundary::Batch& b,const viewtrace::CameraBatch& camera,
          uintptr_t queue,bool competing,uint64_t now,
          const stage::view::MatchedStageView*& selectedView,uint64_t& selectedStamp){
    auto& stats=gateStats();
    const auto& t=boundary::t();
    if(competing||b.bad||b.laterWork||b.color!=1||b.tail.index!=b.firstColor||b.tail.index==UINT_MAX){
        ++stats.shape;return false;
    }
    if(b.tail.p0!=224||(b.tail.p1!=16&&b.tail.p1!=192)||!b.tail.z||b.tail.z!=t.layout.z||
       b.tail.abcd!=t.layout.abcd||b.frame!=t.frame||b.rev!=t.rev){
        ++stats.state;return false;
    }
    if(t.blocked||t.crossing||t.conflict||!t.sawLayout){++stats.state;return false;}
    if(t.stateQueue!=queue){++stats.queue;return false;}
    // Either depth was submitted by an earlier Execute call, or this same batch
    // contains the ordered depth transition before the single color tail.
    const bool separate=t.submittedDepth==1&&!b.depth&&!t.submittedColor&&t.z==b.tail.z&&t.depthQueue==queue;
    const bool combined=t.submittedDepth==0&&!t.submittedColor&&b.depth==1&&b.z==t.layout.z&&b.firstDepth<b.firstColor;
    if(!separate&&!combined){++stats.depth;return false;}
    if(camera.conflict){++stats.camera;return false;}
    const bool prior=t.completedCamera&&t.view&&t.viewStamp;
    const bool current=camera.view&&camera.stamp;
    if(!prior&&!current){++stats.camera;return false;}
    if(prior&&current&&!viewtrace::sameCamera(*camera.view,*t.view)){++stats.camera;return false;}
    if(!current&&t.cameraQueue!=queue){++stats.queue;return false;}
    if(current&&(!prior||camera.stamp>=t.viewStamp)){
        selectedView=&*camera.view;selectedStamp=camera.stamp;
    }else{
        selectedView=&*t.view;selectedStamp=t.viewStamp;
    }
    if(!selectedStamp||now<selectedStamp||now-selectedStamp>=stage::view::maxCameraAgeMs){
        ++stats.age;return false;
    }
    ++stats.passed;
    return true;
}
LateTargets liveTargets(const boundary::Tail& t){
    LateTargets a;for(size_t i=0;i<a.abc.size();++i)a.abc[i]=reinterpret_cast<ID3D12Resource*>(t.abcd[i]);
    a.z=reinterpret_cast<ID3D12Resource*>(t.z);a.zPlane=static_cast<D3D12_RESOURCE_STATES>(t.p0);
    a.stencilPlane=static_cast<D3D12_RESOURCE_STATES>(t.p1);a.colorState=colorState;
    a.velocity=reinterpret_cast<ID3D12Resource*>(t.velocity);
    a.velocityState=static_cast<D3D12_RESOURCE_STATES>(t.velocityState);
    const auto& b=boundary::t();
    if(t.water&&t.water!=t.z&&b.frame-b.waterWitness<=4&&(!b.waterQueue||b.waterQueue==b.stateQueue)){
        a.water=reinterpret_cast<ID3D12Resource*>(t.water);
        a.waterDepth=static_cast<D3D12_RESOURCE_STATES>(t.waterDepth);
        a.waterStencil=static_cast<D3D12_RESOURCE_STATES>(t.waterStencil);
    }
    return a;
}
#if defined(MCSTAGE_FRAME_TRACE)
namespace fa=stage::frameaudit;
fa::Outcome edgeReason(const GateStats& before,const GateStats& after){
    if(after.shape!=before.shape)return fa::Outcome::shape;
    if(after.state!=before.state)return fa::Outcome::state;
    if(after.camera!=before.camera)return fa::Outcome::camera;
    if(after.depth!=before.depth)return fa::Outcome::depth;
    if(after.queue!=before.queue)return fa::Outcome::queue;
    return fa::Outcome::viewAge;
}
#define MCSTAGE_FRAME_NOTE(...) do{if(diag.enabled){__VA_ARGS__;}}while(false)
#define MCSTAGE_FRAME_CAUSE(value) MCSTAGE_FRAME_NOTE(diag.a.outcome=fa::Outcome::value)
#else
#define MCSTAGE_FRAME_NOTE(...) do{}while(false)
#define MCSTAGE_FRAME_CAUSE(value) do{}while(false)
#endif
void report(Trace& x){
    if(!x.preview)return;
    x.preview->collect();const auto all=x.preview->counts();const auto prev=x.previewAtArm;
    RC::Output::send<Log::Normal>(STR("[MCStageDraw] readyColor={} rejectedEdge={} rejectedView={} rejectedTargets={} unavailableList={} submitted={} resolved={} visible={} maxSamples={} signalError={} queryError={}\n"),
        x.previewReady,x.previewEdges,x.previewOptical,x.previewTargets,x.previewLists,
        all.submitted-prev.submitted,all.resolved-prev.resolved,all.positive-prev.positive,all.maxSamples,all.failedSignal-prev.failedSignal,all.readError-prev.readError);
    RC::Output::send<Log::Normal>(STR("[MCStageWater] depthDraws={}\n"),all.water-prev.water);
    RC::Output::send<Log::Normal>(STR("[MCStageDraw] projected={} projectedVisible={}\n"),all.projected-prev.projected,all.projectedVisible-prev.projectedVisible);
    const auto& s=gateStats();
    RC::Output::send<Log::Normal>(STR("[MCStageDraw] edgeReasons shape={} state={} camera={} depth={} queue={} age={} passed={} noSource={} staleSource={} pose={}\n"),
        s.shape,s.state,s.camera,s.depth,s.queue,s.age,s.passed,s.noSource,s.staleSource,s.pose);
}
// Caller holds the diagnostics mutex. Do not split one original Execute call into
// multiple batches: that could change driver scheduling and state promotion/decay.
bool submit(Trace& x,ID3D12CommandQueue* q,UINT n,ID3D12CommandList* const* lists,
            const boundary::Batch& edges,const viewtrace::CameraBatch& camera,bool competing){
    if(!x.preview||!edges.color||GetForegroundWindow()!=x.previewWindow||!x.previewStart)return false;
#if defined(MCSTAGE_FRAME_TRACE)
    fa::Note diag{x.frame,fa::trace().recording(x.frame),{}};
    GateStats before;
    MCSTAGE_FRAME_NOTE(diag.a.at=stage::view::cameraUnixMs();
        diag.a.velocityState=edges.tail.velocityState;diag.a.zState=edges.tail.p0;diag.a.stencilState=edges.tail.p1);
#endif
    const auto src=inbox().current();if(!src){MCSTAGE_FRAME_CAUSE(noSource);++gateStats().noSource;return false;}
    const auto now=stage::view::cameraUnixMs();
    MCSTAGE_FRAME_NOTE(const auto& id=src->source.request;
        diag.a.at=now;diag.a.session=id.session;diag.a.view=id.view;diag.a.surface=id.surface;
        diag.a.requestAt=src->stamp;diag.a.acceptedAt=src->auditAcceptedAt;
        diag.a.sourceSlot=src->auditSlot;diag.a.fence=src->value;diag.a.poseEpoch=src->poseIdentity.epoch);
    if(src->stamp<x.previewStart||now<src->stamp){MCSTAGE_FRAME_CAUSE(sourceClock);return false;}
#if defined(MCSTAGE_LIVE)
    if(src->streaming){if(!stage::live::fresh(now,src->stamp)){MCSTAGE_FRAME_CAUSE(staleSource);++gateStats().staleSource;return false;}}
    else
#endif
    if(now-x.previewStart>=maxPreviewMs){MCSTAGE_FRAME_CAUSE(previewExpired);return false;}
    ++x.previewReady;
    const auto qid=reinterpret_cast<uintptr_t>(q);
    const stage::view::MatchedStageView* liveView=nullptr;
    uint64_t liveStamp=0;
    if(n>maxOriginal){MCSTAGE_FRAME_CAUSE(batchLimit);++x.previewEdges;return false;}
    if(edges.tail.index>=n){MCSTAGE_FRAME_CAUSE(tailIndex);++x.previewEdges;return false;}
    if(x.missed.load(std::memory_order_relaxed)){MCSTAGE_FRAME_CAUSE(missed);++x.previewEdges;return false;}
    MCSTAGE_FRAME_NOTE(before=gateStats());
    if(!gate(edges,camera,qid,competing,now,liveView,liveStamp)){
        MCSTAGE_FRAME_NOTE(diag.a.outcome=edgeReason(before,gateStats()));
        ++x.previewEdges;return false;
    }
    const auto& view=*liveView;
    MCSTAGE_FRAME_NOTE(const auto& r=view.render.rect;
        diag.a.liveViewAt=liveStamp;
        diag.a.x=r.x;diag.a.y=r.y;diag.a.w=r.width;diag.a.h=r.height;
        diag.a.backW=r.textureWidth;diag.a.backH=r.textureHeight;
        diag.a.forwardDot=dot3(src->sampled.optical.forward,view.optical.forward);
        const auto shift=sub3(src->sampled.optical.eyeCm,view.optical.eyeCm);
        diag.a.cameraShift=std::sqrt(dot3(shift,shift));
        const auto fov=[](double scale){return scale>0.?2.*std::atan(1./scale)*180./std::numbers::pi:-1.;};
        diag.a.fovSource=fov(src->source.clip[0][0]);
        diag.a.fovLive=fov(view.render.stableViewToClip[0][0]));
    Vector3 delta{};
#if defined(MCSTAGE_LIVE)
    if(src->streaming){
        const auto pose=stage::live::currentPose(now);
        MCSTAGE_FRAME_NOTE(if(pose){diag.a.currentPoseEpoch=pose->identity.epoch;diag.a.poseMatch=pose->identity==src->poseIdentity;});
        if(!pose||pose->identity!=src->poseIdentity){
            MCSTAGE_FRAME_NOTE(diag.a.outcome=pose?fa::Outcome::poseMismatch:fa::Outcome::noPose);
            ++gateStats().pose;return false;
        }
        delta=sub3(pose->feet,src->anchor.pbzFeetCm);
        MCSTAGE_FRAME_NOTE(diag.a.feetShift=std::sqrt(dot3(delta,delta)));
        if(!bounded3(delta,160)){MCSTAGE_FRAME_CAUSE(feetDelta);++x.previewOptical;return false;}
    }
#endif
    if(!rasterParams(view,src->sampled,src->source,src->anchor)
#if defined(MCSTAGE_LIVE)
       &&(!src->streaming||!motionParams(view,src->sampled,src->source,src->anchor,delta))
#endif
    ){MCSTAGE_FRAME_CAUSE(optical);++x.previewOptical;return false;}
    const auto targets=liveTargets(edges.tail);
    if(!SceneDraw::compatibleTargets(targets,view.render.rect)){
        MCSTAGE_FRAME_NOTE(diag.a.outcome=!targets.velocity?fa::Outcome::velocityMissing:
            static_cast<UINT>(targets.velocityState)==UINT_MAX?fa::Outcome::velocityUnknown:fa::Outcome::targets);
        static std::atomic<unsigned> rejDiag{0};
        if(rejDiag.fetch_add(1,std::memory_order_relaxed)<30)
            RC::Output::send<Log::Normal>(STR("[MCStageDiag] TARGET_REJECT vel={} vstate={} zstate={} st={} cs={} water={} waterState={} rect={}x{}\n"),
                reinterpret_cast<uintptr_t>(targets.velocity),static_cast<UINT>(targets.velocityState),
                static_cast<UINT>(targets.zPlane),static_cast<UINT>(targets.stencilPlane),static_cast<UINT>(targets.colorState),
                reinterpret_cast<uintptr_t>(targets.water),static_cast<UINT>(targets.waterDepth),
                view.render.rect.textureWidth,view.render.rect.textureHeight);
        ++x.previewTargets;return false;
    }
    {
        static std::atomic<unsigned> okDiag{0};
        if(okDiag.fetch_add(1,std::memory_order_relaxed)<8)
            RC::Output::send<Log::Normal>(STR("[MCStageDiag] TARGET_OK vel={} vstate={} water={} waterState={}\n"),
                reinterpret_cast<uintptr_t>(targets.velocity),static_cast<UINT>(targets.velocityState),
                reinterpret_cast<uintptr_t>(targets.water),static_cast<UINT>(targets.waterDepth));
    }
    sceneops::OwnGuard own;
    auto* injected=x.preview->prepare(q,targets,view,src,delta,x.frame);
    if(!injected){MCSTAGE_FRAME_CAUSE(prepare);++x.previewLists;return false;}
    std::array<ID3D12CommandList*,maxOriginal+1> toSend{};
    const UINT at=edges.tail.index+1;
    std::copy_n(lists,at,toSend.begin());toSend[at]=injected;
    std::copy_n(lists+at,n-at,toSend.begin()+at+1);
    // The resource barriers in our list restore both depth/stencil states and
    // all color states before the engine's following consumers.
    x.execute.old(q,n+1,toSend.data());
    x.preview->submitted(q,injected);
    MCSTAGE_FRAME_CAUSE(submitted);
    x.previewPending.store(x.preview->pending(),std::memory_order_relaxed);
    if(!x.previewExtended){
        x.previewExtended=true;x.deadline=(std::max)(x.deadline,x.frame+extraPresents);
        const auto& id=src->source.request;
        RC::Output::send<Log::Normal>(STR("[MCStageDraw] submitted private scene list session={} view={} surface={} {}x{} stabilized-equal-view depth={} stencil={}\n"),
            id.session,id.view,id.surface,id.width,id.height,edges.tail.p0,edges.tail.p1);
    }
    return true;
}
#undef MCSTAGE_FRAME_CAUSE
#undef MCSTAGE_FRAME_NOTE
} // namespace scenepreview
