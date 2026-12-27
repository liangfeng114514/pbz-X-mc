// Included within Probe.cpp's anonymous namespace, after Tap. This is an
// observation-only: no game-buffer writes or GPU waits. Camera IPC is opt-in.
namespace viewtrace {
using CreateBuffer=HRESULT(STDMETHODCALLTYPE*)(ID3D12Device*,const D3D12_HEAP_PROPERTIES*,D3D12_HEAP_FLAGS,
    const D3D12_RESOURCE_DESC*,D3D12_RESOURCE_STATES,const D3D12_CLEAR_VALUE*,REFIID,void**);
using Viewport=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,const D3D12_VIEWPORT*);
using GraphicsCBV=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,D3D12_GPU_VIRTUAL_ADDRESS);
using stage::view::RenderRect;
using stage::view::ViewUniform;
constexpr UINT64 uploadBytes=4ULL<<20; // current game capture's backing allocation, not CBV size
#if defined(MCSTAGE_CAMERA_STREAM)
constexpr UINT maxAttempts=128; // per Present, only on the matching scene bind
constexpr size_t listAttempts=96;
constexpr size_t uploadLimit=128;
constexpr size_t listLimit=256;
#else
constexpr UINT maxAttempts=30;
constexpr size_t listAttempts=24;
constexpr size_t uploadLimit=8;
constexpr size_t listLimit=128;
#endif
struct Upload { ComPtr<ID3D12Resource> ptr; UINT64 first{}, size{}; };
struct List {
    D3D12_VIEWPORT vp{};
    bool hasViewport{}, mainTargets{};
    UINT width{},height{};
    std::array<D3D12_GPU_VIRTUAL_ADDRESS,listAttempts> ignored{};
    UINT ignoredCount{};
#if defined(MCSTAGE_CAMERA_STREAM)
    UINT ignoredFrame{};
    uint64_t generation{};
#endif
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
    std::optional<stage::view::MatchedStageView> camera;
    UINT cameraFrame{};
    uint64_t cameraStamp{};
    bool cameraConflict{};
#endif
};
struct Sample {UINT frame{},root{};RenderRect rect{};UINT64 orientationHash{};};
struct Trace {
    Tap<CreateBuffer> create;
    Tap<Viewport> viewport;
    Tap<GraphicsCBV> cbv;
    std::atomic<bool> enabled{false},armed{false};
    std::atomic<ID3D12Device*> device{nullptr};
    std::mutex lock;
    std::array<Upload,uploadLimit> uploads{};
    std::unordered_map<ID3D12GraphicsCommandList*,List> lists;
    std::array<Sample,8> samples{};
    size_t used{},count{};
    UINT64 uploadOverflow{};
    UINT frame{},attempts{},unmapped{},invalid{},unstable{},mapErrors{},epoch{};
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
    stage::view::LocalCameraMailbox mailbox;
    bool mailboxReady{}, publishing{}, ambiguous{};
    std::optional<stage::view::MatchedStageView> submitted;
    UINT queued{},skipped{};
#if defined(MCSTAGE_CAMERA_STREAM)
    UINT frameAttempts{},budgetFrames{},listDrops{},frameDrops{},budgetWithCandidate{},maxFrameAttempts{};
    UINT noSubmitted{},unsafePresents{},offerDrops{};
    bool frameUncertain{},budgetHit{};
    uint64_t nextList{};
#endif
    uint64_t submittedStamp{};
    uintptr_t sceneQueue{};
    UINT submittedCandidates{}, conflictFrames{}, unprovedFrames{};
#endif
};
Trace& tr(){static auto* t=new Trace{};return *t;}
HRESULT STDMETHODCALLTYPE created(ID3D12Device* d,const D3D12_HEAP_PROPERTIES* heap,D3D12_HEAP_FLAGS flags,
    const D3D12_RESOURCE_DESC* desc,D3D12_RESOURCE_STATES init,const D3D12_CLEAR_VALUE* cv,REFIID riid,void** out){
    auto& x=tr();const HRESULT hr=x.create.old(d,heap,flags,desc,init,cv,riid,out);
    // Keep a bounded strong reference, never recover a resource from an
    // arbitrary VA or race a borrowed pointer against the game's last Release.
    if(FAILED(hr)||!out||!*out||!heap||!desc||!x.enabled.load(std::memory_order_relaxed)||
       d!=x.device.load(std::memory_order_relaxed)||heap->Type!=D3D12_HEAP_TYPE_UPLOAD||
       desc->Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER||desc->Width!=uploadBytes)return hr;
    ComPtr<ID3D12Resource> r;
    if(FAILED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(r.GetAddressOf()))))return hr;
    const UINT64 first=r->GetGPUVirtualAddress();if(!first)return hr;
    std::lock_guard l(x.lock);
    if(!x.enabled.load(std::memory_order_relaxed))return hr;
    for(size_t i=0;i<x.count;++i)if(x.uploads[i].ptr.Get()==r.Get())return hr;
    if(x.count==x.uploads.size()){++x.uploadOverflow;return hr;}
    x.uploads[x.count++]={std::move(r),first,desc->Width};return hr;
}
void reset(ID3D12GraphicsCommandList* c){
    auto& x=tr();if(!x.armed.load(std::memory_order_relaxed))return;
    std::lock_guard l(x.lock);x.lists.erase(c);
}
auto newList(Trace& x,ID3D12GraphicsCommandList* c){
    if(x.lists.size()>=listLimit){
#if defined(MCSTAGE_CAMERA_STREAM)
        ++x.listDrops;x.frameUncertain=true;
#endif
        return x.lists.end();
    }
    auto it=x.lists.emplace(c,List{}).first;
#if defined(MCSTAGE_CAMERA_STREAM)
    it->second.generation=++x.nextList;
#endif
    return it;
}
void target(ID3D12GraphicsCommandList* c,UINT width,UINT height){
    auto& x=tr();if(!x.armed.load(std::memory_order_relaxed))return;
    std::lock_guard l(x.lock);
    if(!x.armed.load(std::memory_order_relaxed))return;
    auto it=x.lists.find(c);
    if(!width||!height){if(it!=x.lists.end())it->second.mainTargets=false;return;}
    if(it==x.lists.end()&&(it=newList(x,c))==x.lists.end())return;
    it->second.mainTargets=true;it->second.width=width;it->second.height=height;
}
void STDMETHODCALLTYPE vp(ID3D12GraphicsCommandList* c,UINT count,const D3D12_VIEWPORT* v){
    auto& x=tr();x.viewport.old(c,count,v);
    if(!x.armed.load(std::memory_order_relaxed))return;
    try{
        std::lock_guard l(x.lock);
        if(!x.armed.load(std::memory_order_relaxed))return;
        auto it=x.lists.find(c);
        if(it==x.lists.end()&&(it=newList(x,c))==x.lists.end())return;
        it->second.hasViewport=count==1&&v;
        if(it->second.hasViewport)it->second.vp=v[0];
    }catch(...){
#if defined(MCSTAGE_CAMERA_STREAM)
        std::lock_guard l(x.lock);x.frameUncertain=true;
#endif
    }
}
std::optional<RenderRect> getRect(const List& l){
    if(!l.mainTargets||!l.hasViewport||l.vp.MinDepth!=0.f||l.vp.MaxDepth!=1.f)return {};
    for(float x:{l.vp.TopLeftX,l.vp.TopLeftY,l.vp.Width,l.vp.Height})
        if(!(x>=0&&x<=16384&&x==static_cast<UINT>(x)))return {};
    RenderRect r{static_cast<UINT>(l.vp.TopLeftX),static_cast<UINT>(l.vp.TopLeftY),static_cast<UINT>(l.vp.Width),
        static_cast<UINT>(l.vp.Height),l.width,l.height};
    if(!stage::view::validRect(r))return {};
    return r;
}
UINT64 orientation(const ViewUniform& v){
    // Report a fingerprint (no raw camera coordinates) to compare two poses.
    UINT64 h=0xcbf29ce484222325ULL;
    for(size_t i=0;i<3;++i)for(size_t j=0;j<3;++j){
        h^=std::bit_cast<uint32_t>(static_cast<float>(v.translatedWorldToView[i][j]));h*=0x100000001b3ULL;
    }
    return h;
}
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
void initializeMailbox(){
    auto& x=tr();x.mailboxReady=x.mailbox.initialize();
    RC::Output::send<Log::Normal>(STR("[MCStageCamera] F6 mailbox ready={} (requires one writer; anchor loaded on the mailbox worker)\n"),x.mailboxReady);
}
bool sameCamera(const stage::view::MatchedStageView& a,const stage::view::MatchedStageView& b){
    using namespace stage::view;
    const auto& ra=a.render.rect;const auto& rb=b.render.rect;
    return ra.x==rb.x&&ra.y==rb.y&&ra.width==rb.width&&ra.height==rb.height&&
        ra.textureWidth==rb.textureWidth&&ra.textureHeight==rb.textureHeight&&
        equal3(a.optical.eyeCm,b.optical.eyeCm,.001)&&
        similar(a.render.translatedWorldToView,b.render.translatedWorldToView,1e-5)&&
        similar(a.render.jitteredViewToClip,b.render.jitteredViewToClip,1e-6)&&
        similar(a.render.stableViewToClip,b.render.stableViewToClip,1e-6);
}
// The scene direct queue can be different from DXGI's Present queue. Prove
// provenance from the actual list submission; queue identities are never fixed.
// This is a CPU camera sample, not evidence of fence ordering or GPU readiness.
#if defined(MCSTAGE_CAMERA_STREAM)
struct CameraBatch {
    UINT frame{},epoch{},count{};
    bool conflict{};
    uint64_t stamp{};
    std::optional<stage::view::MatchedStageView> view;
};
CameraBatch snapshot(ID3D12CommandList* const* lists,UINT n){
    auto& x=tr();std::lock_guard l(x.lock);
    CameraBatch result;
    if(!x.publishing||!x.armed.load(std::memory_order_relaxed))return result;
    result.frame=x.frame;result.epoch=x.epoch;
    for(UINT i=0;i<n;++i){
        // D3D12 graphics lists inherit ID3D12CommandList, with one COM base.
        // Never invoke methods through the lookup key (the map owns metadata only).
        const auto it=x.lists.find(reinterpret_cast<ID3D12GraphicsCommandList*>(lists[i]));
        if(it==x.lists.end())continue;
        const auto& v=it->second;
        if(v.cameraFrame!=x.frame||!v.camera)continue;
        ++result.count;
        if(v.cameraConflict||(result.view&&!sameCamera(*result.view,*v.camera)))result.conflict=true;
        result.stamp=result.view?(std::min)(result.stamp,v.cameraStamp):v.cameraStamp;
        result.view=v.camera;
    }
    return result;
}
void completed(uintptr_t queue,const CameraBatch& b){
    auto& x=tr();std::lock_guard l(x.lock);
    if(!x.publishing||!x.armed.load(std::memory_order_relaxed)||b.epoch!=x.epoch||!b.view)return;
    if(b.frame!=x.frame){x.frameUncertain=true;return;}
    x.submittedCandidates+=b.count;
    if(!x.sceneQueue)x.sceneQueue=queue;
    if(!queue||queue!=x.sceneQueue||b.conflict||(x.submitted&&!sameCamera(*x.submitted,*b.view)))x.ambiguous=true;
    else {
        x.submittedStamp=x.submitted?(std::min)(x.submittedStamp,b.stamp):b.stamp;
        x.submitted=b.view;
    }
}
#else
void submittedLists(uintptr_t queue,ID3D12CommandList* const* lists,UINT n){
    auto& x=tr();std::lock_guard l(x.lock);
    if(!x.publishing||!x.armed.load(std::memory_order_relaxed))return;
    for(UINT i=0;i<n;++i){
        const auto it=std::find_if(x.lists.begin(),x.lists.end(),[&](const auto& e){
            return static_cast<ID3D12CommandList*>(e.first)==lists[i];
        });
        if(it==x.lists.end())continue;
        const auto& v=it->second;
        if(v.cameraFrame!=x.frame||!v.camera)continue;
        ++x.submittedCandidates;
        if(!x.sceneQueue)x.sceneQueue=queue;
        if(!queue||queue!=x.sceneQueue||v.cameraConflict||(x.submitted&&!sameCamera(*x.submitted,*v.camera)))x.ambiguous=true;
        else {
            x.submittedStamp=x.submitted?(std::min)(x.submittedStamp,v.cameraStamp):v.cameraStamp;
            x.submitted=v.camera;
        }
    }
}
#endif // stream or short diagnostic
#endif
void sample(ID3D12GraphicsCommandList* c,UINT root,D3D12_GPU_VIRTUAL_ADDRESS va){
    if(!va||va%D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT)return;
    auto& x=tr();ComPtr<ID3D12Resource> mapped;SIZE_T offset=0;RenderRect rect{};UINT gen=0,frame=0;
#if defined(MCSTAGE_CAMERA_STREAM)
    uint64_t listGeneration=0;
#endif
    {
#if defined(MCSTAGE_CAMERA_STREAM)
        // This mutex protects only bounded metadata, not driver or disk calls.
        std::unique_lock l(x.lock);
#else
        std::unique_lock l(x.lock,std::try_to_lock);
#endif
        if(!l||!x.armed.load(std::memory_order_relaxed))return;
#if !defined(MCSTAGE_CAMERA_STREAM)
        if(x.attempts>=maxAttempts)return;
#endif
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
        if(!x.publishing)
#endif
        if((x.used&&x.samples[x.used-1].frame==x.frame)||x.used>=x.samples.size())return;
        auto it=x.lists.find(c);if(it==x.lists.end())return;
        auto r=getRect(it->second);if(!r)return;rect=*r;
        auto& cmd=it->second;
#if defined(MCSTAGE_CAMERA_STREAM)
        if(cmd.ignoredFrame!=x.frame){cmd.ignoredFrame=x.frame;cmd.ignoredCount=0;}
#endif
        for(UINT i=0;i<cmd.ignoredCount;++i)if(cmd.ignored[i]==va)return;
#if defined(MCSTAGE_CAMERA_STREAM)
        if(cmd.ignoredCount==cmd.ignored.size()||x.frameAttempts==maxAttempts){x.budgetHit=true;return;}
        ++x.frameAttempts;listGeneration=cmd.generation;
#else
        if(cmd.ignoredCount==cmd.ignored.size())return;
#endif
        cmd.ignored[cmd.ignoredCount++]=va;
        ++x.attempts;gen=x.epoch;frame=x.frame;
        for(size_t i=0;i<x.count;++i){
            const auto& u=x.uploads[i];
            if(va>=u.first && va-u.first<=u.size-stage::view::provenViewSize){
                mapped=u.ptr;offset=static_cast<SIZE_T>(va-u.first);break;
            }
        }
        if(!mapped){++x.unmapped;return;}
    }
    // This is an upload allocation created by the game's own device. Read a
    // bounded byte range on the command-list recording thread, after the bind;
    // never write, wait for a fence, look up arbitrary VAs, or alter the CBV.
    void* data=nullptr;
    const D3D12_RANGE consumed{offset,offset+stage::view::provenViewSize};
    const bool ok=SUCCEEDED(mapped->Map(0,&consumed,&data));
    std::array<std::byte,stage::view::provenViewSize> a,b;
    if(ok){
        if(data){
            const auto* bytes=static_cast<const std::byte*>(data)+offset;
            std::memcpy(a.data(),bytes,a.size());
            MemoryBarrier();
            std::memcpy(b.data(),bytes,b.size());
        }
        const D3D12_RANGE written{0,0};mapped->Unmap(0,&written);
    }
    const bool stable=ok&&data&&a==b;
    const auto decoded=stable ? stage::view::validateViewUniform(a,rect) : std::nullopt;
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
    const auto optical=decoded?stage::view::validateStageView(a,rect):std::nullopt;
    const auto stamp=optical?stage::view::cameraUnixMs():0;
#endif
    std::lock_guard l(x.lock);
    if(gen!=x.epoch||!x.armed.load(std::memory_order_relaxed))return;
    if(!ok||!data){++x.mapErrors;return;}
    if(!stable){++x.unstable;return;}
    if(!decoded){++x.invalid;return;}
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
    if(optical&&x.publishing&&frame==x.frame){
        const auto it=x.lists.find(c);
        if(it!=x.lists.end()
#if defined(MCSTAGE_CAMERA_STREAM)
            &&it->second.generation==listGeneration
#endif
        ){
            auto& v=it->second;
            if(v.cameraFrame!=frame){v.cameraFrame=frame;v.camera=optical;v.cameraStamp=stamp;v.cameraConflict=false;}
            else if(v.camera&&!sameCamera(*v.camera,*optical))v.cameraConflict=true;
        }
    }
#endif
    if(frame==x.frame&&x.used<x.samples.size()&&(!x.used||x.samples[x.used-1].frame!=frame))
        x.samples[x.used++]={frame,root,rect,orientation(*decoded)};
}
void STDMETHODCALLTYPE rootView(ID3D12GraphicsCommandList* c,UINT root,D3D12_GPU_VIRTUAL_ADDRESS va){
    auto& x=tr();x.cbv.old(c,root,va);
    if(x.armed.load(std::memory_order_relaxed)){
        try{sample(c,root,va);}catch(...){
#if defined(MCSTAGE_CAMERA_STREAM)
            std::lock_guard l(x.lock);x.frameUncertain=true;
#endif
        }
    }
}
void attach(ID3D12Device* device,ID3D12GraphicsCommandList* list){
    auto& x=tr();if(!device||!list||x.device.load(std::memory_order_relaxed))return;
    x.device.store(device,std::memory_order_release);
    auto** dv=*reinterpret_cast<void***>(device);auto** cv=*reinterpret_cast<void***>(list);
    const bool create=x.create.install(dv,stage_trace_slots::committedResource(),created);
    const bool v=x.viewport.install(cv,stage_trace_slots::viewport(),vp);
    const bool c=x.cbv.install(cv,stage_trace_slots::graphicsCBV(),rootView);
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
    if(create&&v&&c)stage::surface::inbox().attach(device);
#endif
    x.enabled.store(create&&v&&c,std::memory_order_release);
    RC::Output::send<Log::Normal>(STR("[MCStageView] upload={} viewport={} graphicsCBV={}; F6 bounded observation\n"),create,v,c);
}
void arm(UINT frame){
    auto& x=tr();if(!x.enabled.load(std::memory_order_acquire))return;
    std::lock_guard l(x.lock);
    ++x.epoch;x.frame=frame;x.lists.clear();x.used=x.attempts=x.unmapped=x.invalid=x.unstable=x.mapErrors=0;
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
    x.queued=x.skipped=x.submittedCandidates=x.conflictFrames=x.unprovedFrames=0;
#if defined(MCSTAGE_CAMERA_STREAM)
    x.frameAttempts=x.budgetFrames=x.listDrops=x.frameDrops=x.budgetWithCandidate=x.maxFrameAttempts=0;
    x.noSubmitted=x.unsafePresents=x.offerDrops=0;x.frameUncertain=x.budgetHit=false;
#endif
    x.sceneQueue=0;x.submitted.reset();x.ambiguous=false;
    x.publishing=x.mailboxReady&&x.mailbox.arm();
#endif
    x.armed.store(true,std::memory_order_release);
}
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
void publishPresent(bool safe){
    auto& x=tr();std::lock_guard l(x.lock);
    if(x.publishing){
#if defined(MCSTAGE_CAMERA_STREAM)
        if(x.budgetHit){++x.budgetFrames;if(x.submitted)++x.budgetWithCandidate;}
        if(x.frameUncertain)++x.frameDrops;
        if(!x.submitted)++x.noSubmitted;
        if(!safe)++x.unsafePresents;
        x.maxFrameAttempts=(std::max)(x.maxFrameAttempts,x.frameAttempts);
        safe=safe&&!x.budgetHit&&!x.frameUncertain;
#endif
        const bool proved=safe&&!x.ambiguous&&x.submitted;
#if defined(MCSTAGE_LIVE)
        x.mailbox.sampleInput(proved);
#endif
        const bool offered=proved&&x.mailbox.offer(*x.submitted,x.submittedStamp);
#if defined(MCSTAGE_IPC_TRACE)
        using Offer=stage::frameaudit::MailboxOffer;
        const auto decision=offered?Offer::queued:x.ambiguous?Offer::ambiguous:x.budgetHit?Offer::budget:
            x.frameUncertain?Offer::uncertain:!safe?Offer::unsafe:!x.submitted?Offer::noCandidate:Offer::rejected;
        stage::frameaudit::trace().cameraOffer(x.frame,decision,x.submitted?x.submittedStamp:0);
#endif
        if(offered)++x.queued;
        else {
            ++x.skipped;
            if(x.ambiguous)++x.conflictFrames;
            else if(!safe||!x.submitted)++x.unprovedFrames;
#if defined(MCSTAGE_CAMERA_STREAM)
            else ++x.offerDrops;
#endif
        }
    }
    x.submitted.reset();x.ambiguous=false;
}
#endif
void advance(UINT frame){
    auto& x=tr();if(!x.armed.load(std::memory_order_relaxed))return;
    std::lock_guard l(x.lock);x.frame=frame;
#if defined(MCSTAGE_CAMERA_STREAM)
    x.frameAttempts=0;x.budgetHit=x.frameUncertain=false;
#endif
}
void report(){
    auto& x=tr();if(!x.armed.exchange(false,std::memory_order_acq_rel))return;
    std::lock_guard l(x.lock);
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
    RC::Output::send<Log::Normal>(STR("[MCStageCamera] publishing={} queued={} skipped={} sceneCandidates={} conflicts={} unproved={} (not GPU acknowledgements)\n"),
        x.publishing,x.queued,x.skipped,x.submittedCandidates,x.conflictFrames,x.unprovedFrames);
    x.publishing=false;
#if defined(MCSTAGE_CAMERA_STREAM)
    x.mailbox.disarm();
    RC::Output::send<Log::Normal>(STR("[MCStageCamera] stream budgetFrames={} listDrops={} uncertainFrames={} (no GPU writes)\n"),
        x.budgetFrames,x.listDrops,x.frameDrops);
    RC::Output::send<Log::Normal>(STR("[MCStageCamera] stream evidence noSubmitted={} unsafePresents={} budgetWithCandidate={} maxFrameAttempts={} offerDrops={}\n"),
        x.noSubmitted,x.unsafePresents,x.budgetWithCandidate,x.maxFrameAttempts,x.offerDrops);
#endif
#endif
    RC::Output::send<Log::Normal>(STR("[MCStageView] uploads={} uploadOverflow={} attempts={} unmapped={} invalid={} unstable={} mapErrors={} samples={}\n"),
        x.count,x.uploadOverflow,x.attempts,x.unmapped,x.invalid,x.unstable,x.mapErrors,x.used);
    for(size_t i=0;i<x.used;++i){
        const auto& q=x.samples[i]; const auto& r=q.rect;
        RC::Output::send<Log::Normal>(STR("[MCStageView] frame={} root={} rect={},{} {}x{} backing={}x{} orientation={}\n"),
            q.frame,q.root,r.x,r.y,r.width,r.height,r.textureWidth,r.textureHeight,q.orientationHash);
    }
}
void detach(){
    auto& x=tr();x.armed.store(false,std::memory_order_release);x.enabled.store(false,std::memory_order_release);
    x.create.restore();x.viewport.restore();x.cbv.restore();
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
    x.mailbox.stop();
#endif
    std::array<Upload,uploadLimit> retired;
    {std::lock_guard l(x.lock);retired.swap(x.uploads);x.count=0;x.lists.clear();}
}
} // namespace viewtrace
