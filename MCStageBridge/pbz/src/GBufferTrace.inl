// Included after Probe.cpp's Tap declaration. No target/resource writes: only a bounded metadata trace.
namespace gbtrace {
#if defined(MCSTAGE_SCENE_PREVIEW)
namespace sceneops {extern thread_local bool own;}
#endif
using ViewR=void(STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Resource*,const D3D12_RENDER_TARGET_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
using ViewD=void(STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Resource*,const D3D12_DEPTH_STENCIL_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
using Bind=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,BOOL,const D3D12_CPU_DESCRIPTOR_HANDLE*);
using Pass=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList4*,UINT,const D3D12_RENDER_PASS_RENDER_TARGET_DESC*,const D3D12_RENDER_PASS_DEPTH_STENCIL_DESC*,D3D12_RENDER_PASS_FLAGS);
using Barrier=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,const D3D12_RESOURCE_BARRIER*);
using Execute=void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*,UINT,ID3D12CommandList* const*);
using Reset=HRESULT(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12CommandAllocator*,ID3D12PipelineState*);
using EndPass=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList4*);
using Sync=HRESULT(STDMETHODCALLTYPE*)(ID3D12CommandQueue*,ID3D12Fence*,UINT64);
struct View {
    uintptr_t resource{};
    UINT width{}, height{}, samples{}, format{}, depthFlags{};
    wchar_t name[56]{};
    UINT resourceFormat{}, resourceFlags{}, mips{}, arraySize{}, mipSlice{}, planeSlice{};
};
struct Row {
    std::array<SIZE_T, 9> handles{}; // eight color targets and one depth target
    std::array<View, 9> views{};
    uintptr_t list{};
    UINT n{}, path{}, frame{}, hits{}, epoch{}, recordOrder{};
};
struct StateRow {
    uintptr_t resource{}, list{};
    UINT before{}, after{}, frame{}, epoch{}, recordOrder{}, subresource{}, barrierFlags{};
    UINT group{}, index{}, count{}, listType{};
};
struct Queued { uintptr_t list{}, queue{}; UINT frame{}, epoch{}, batch{}, index{}, queueType{}; bool presentQueue{}; };
struct SyncEvent { uintptr_t queue{}, fence{}; UINT frame{}, batch{}, kind{}, queueType{}; UINT64 value{}; HRESULT result{E_PENDING}; };
// CPU intervals only: an overlapping same-queue pair has no inferred order.
struct QueueSpan { uintptr_t queue{}; UINT frame{}, batch{}, type{}, kind{}, begin{}, end{}, count{}, competing{}; bool present{}; };
struct SpanToken { UINT capture{}, batch{}; size_t slot{SIZE_MAX}; uintptr_t queue{}; };
struct Trace {
    Tap<ViewR> rtv;
    Tap<ViewD> dsv;
    Tap<Bind> bind;
    Tap<Pass> pass;
    Tap<Barrier> barrier;
    Tap<Execute> execute;
    Tap<Reset> reset;
    Tap<EndPass> endPass;
    Tap<Sync> signal, wait;
#if defined(MCSTAGE_SCENE_PREVIEW)
    std::unique_ptr<stage::surface::SceneDraw> preview;
    stage::surface::SceneDraw::Counts previewAtArm;
    std::atomic<bool> previewPending{};
    uint64_t previewStart{},previewReady{},previewEdges{},previewOptical{},previewTargets{},previewLists{};
    HWND previewWindow{};
    UINT armFrame{};
    uint64_t armClock{},lastScenePresent{};
    UINT displayPresents{},extraDisplayPresents{};
#if defined(MCSTAGE_FRAMEGEN_AUDIT)
    UINT auditEpoch{};
    bool auditOn{};
#endif
    bool previewExtended{};
#endif
    std::atomic<bool> armed{false};
    std::mutex m;
    ID3D12Device* device{};
    ID3D12CommandQueue* queue{};
    std::atomic<unsigned> inSubmit{0};
    std::atomic<bool> overlap{false};
    std::atomic<size_t> missed{0};
    UINT stride{}, frame{}, deadline{};
    bool installed{}, key{}, fg{}, edgeUncertain{};
    std::unordered_map<SIZE_T,View> views;
    std::unordered_set<uintptr_t> observed;
    std::array<Row,256> rows{};
    std::array<StateRow,4096> transitions{};
    std::array<Queued,2048> submitted{};
    std::array<SyncEvent,2048> sync{};
    std::array<QueueSpan,4096> spans{};
    std::unordered_map<uintptr_t,UINT> submitDepth;
    std::unordered_map<uintptr_t,UINT> epoch;
    std::unordered_set<uintptr_t> probableScene;
    size_t used{}, states{}, submittedCount{}, syncCount{}, spanCount{};
    size_t overflow{}, transitionOverflow{}, submitOverflow{}, syncOverflow{}, spanOverflow{};
    UINT order{}, batch{}, callOrder{}, captureNumber{};
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
    UINT cameraDirectPending{}; // under m; excludes fences and async compute/copy calls
#endif
};
Trace& trace() { static auto* s=new Trace; return *s; }
#if defined(MCSTAGE_CAMERA_STREAM)
inline std::array<uintptr_t,16> diagRg16Resources{};
inline unsigned diagRg16Count{};
inline unsigned diagVelBinds{};
inline std::array<uintptr_t,64> diagBigRes{};
inline std::array<UINT,64> diagBigFmt{};
inline std::array<UINT,64> diagBigRFmt{};
inline unsigned diagBigCount{};
inline unsigned diagBindRows{};
#endif
// Standard D3D debug object name private-data key (Unicode).
constexpr GUID debugNameW{0x4cca5fd8,0x921f,0x42c8,{0x85,0x66,0x70,0xca,0xf2,0xa9,0xb7,0x41}};
void recordView(ID3D12Device* d,ID3D12Resource* r,SIZE_T handle,DXGI_FORMAT format,UINT flags,UINT mip,UINT plane) {
    auto& x=trace();
#if defined(MCSTAGE_SCENE_PREVIEW)
    if(sceneops::own)return;
#endif
    if(d!=x.device || !handle) return;
    // View replacement invalidates the older descriptor even when the new resource is null.
    // Limit memory in long sessions; the trace reports if a descriptor was unresolved.
    if(!r) {std::lock_guard guard(x.m);x.views.erase(handle);return;}
    const auto desc=r->GetDesc();
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width<128 || desc.Height<128 || desc.Width>UINT_MAX) {
        std::lock_guard guard(x.m);x.views.erase(handle);return;
    }
    View v{reinterpret_cast<uintptr_t>(r),static_cast<UINT>(desc.Width),desc.Height,desc.SampleDesc.Count,
           static_cast<UINT>(format==DXGI_FORMAT_UNKNOWN ? desc.Format : format),flags,{}};
    v.resourceFormat=static_cast<UINT>(desc.Format); v.resourceFlags=static_cast<UINT>(desc.Flags);
    v.mips=desc.MipLevels;v.arraySize=desc.DepthOrArraySize;v.mipSlice=mip;v.planeSlice=plane;
    UINT bytes=sizeof(v.name);
    if(FAILED(r->GetPrivateData(debugNameW,&bytes,v.name))) v.name[0]=0;
    v.name[std::size(v.name)-1]=0;
    std::lock_guard guard(x.m);
    if(x.views.size()>=32768) x.views.clear();
    x.views.insert_or_assign(handle,v);
    if(desc.Width>=640 && desc.Height>=360 && desc.Width>desc.Height*1.1) {
        if(x.probableScene.size()>=32768)x.probableScene.clear();
        x.probableScene.insert(v.resource);
    }
#if defined(MCSTAGE_CAMERA_STREAM)
    if(desc.Format==DXGI_FORMAT_R16G16_FLOAT||v.resourceFormat==DXGI_FORMAT_R16G16_FLOAT||v.format==DXGI_FORMAT_R16G16_FLOAT){
        bool seen=false;
        for(unsigned i=0;i<diagRg16Count;++i)if(diagRg16Resources[i]==v.resource){seen=true;break;}
        if(!seen&&diagRg16Count<diagRg16Resources.size()){
            diagRg16Resources[diagRg16Count++]=v.resource;
            RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageDiag] RG16F res={} fmt={} rfmt={} {}x{}\n"),
                v.resource,v.format,v.resourceFormat,v.width,v.height);
        }
    }
    if(v.width==2560&&v.height==1440&&desc.SampleDesc.Count==1){
        bool seen=false;
        for(unsigned i=0;i<diagBigCount;++i)if(diagBigRes[i]==v.resource&&diagBigFmt[i]==v.format&&diagBigRFmt[i]==v.resourceFormat){seen=true;break;}
        if(!seen&&diagBigCount<diagBigRes.size()){
            diagBigRes[diagBigCount]=v.resource;diagBigFmt[diagBigCount]=v.format;diagBigRFmt[diagBigCount]=v.resourceFormat;++diagBigCount;
            RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageDiag] BIGVIEW res={} fmt={} rfmt={} flags={} mip={}\n"),
                v.resource,v.format,v.resourceFormat,v.resourceFlags,v.mips);
        }
    }
#endif
}
void STDMETHODCALLTYPE newRtv(ID3D12Device* d,ID3D12Resource* r,const D3D12_RENDER_TARGET_VIEW_DESC* desc,D3D12_CPU_DESCRIPTOR_HANDLE h) {
    auto& x=trace(); x.rtv.old(d,r,desc,h);
    try {
        const bool t=desc&&desc->ViewDimension==D3D12_RTV_DIMENSION_TEXTURE2D;
        recordView(d,r,h.ptr,desc?desc->Format:DXGI_FORMAT_UNKNOWN,0,t?desc->Texture2D.MipSlice:0,t?desc->Texture2D.PlaneSlice:0);
    } catch(...) { x.missed.fetch_add(1,std::memory_order_relaxed); }
}
void STDMETHODCALLTYPE newDsv(ID3D12Device* d,ID3D12Resource* r,const D3D12_DEPTH_STENCIL_VIEW_DESC* desc,D3D12_CPU_DESCRIPTOR_HANDLE h) {
    auto& x=trace(); x.dsv.old(d,r,desc,h);
    try {
        const bool t=desc&&desc->ViewDimension==D3D12_DSV_DIMENSION_TEXTURE2D;
        // A DSV addresses both plane aspects through the access flags rather than selecting one.
        recordView(d,r,h.ptr,desc?desc->Format:DXGI_FORMAT_UNKNOWN,desc?static_cast<UINT>(desc->Flags):0,t?desc->Texture2D.MipSlice:0,UINT_MAX);
    } catch(...) { x.missed.fetch_add(1,std::memory_order_relaxed); }
}
uintptr_t identity(IUnknown* p) {
    if(!p)return 0;
    Microsoft::WRL::ComPtr<IUnknown> stable;
    if(SUCCEEDED(p->QueryInterface(IID_PPV_ARGS(stable.GetAddressOf()))))return reinterpret_cast<uintptr_t>(stable.Get());
    return reinterpret_cast<uintptr_t>(p);
}
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
#include "PbzSceneBoundary.inl"
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
#include "StageSceneOps.inl"
#if defined(MCSTAGE_SCENE_PREVIEW)
#include "StageSceneSubmit.inl"
#endif
#endif
#endif
#if defined(MCSTAGE_HOST_VIEW_TRACE)
void markViewTargets(ID3D12GraphicsCommandList* c,const Row& row){
    const auto& z=row.views[8];
    constexpr std::array<DXGI_FORMAT,5> expected{DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R10G10B10A2_UNORM,
        DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM};
    if(row.n!=expected.size()||!z.resource||z.format!=DXGI_FORMAT_D32_FLOAT_S8X24_UINT||z.samples!=1||
       !(z.depthFlags&D3D12_DSV_FLAG_READ_ONLY_DEPTH))return;
    for(size_t i=0;i<expected.size();++i){
        const auto& v=row.views[i];
        // The first color target is only a G-buffer signature, not a sampled input:
        // low graphics settings may use R11G11B10_FLOAT instead of RGBA16F.
        const bool formatOk=i==0?(v.format==expected[0]||v.format==DXGI_FORMAT_R11G11B10_FLOAT):v.format==expected[i];
        if(!v.resource||v.resource==z.resource||!formatOk||v.width!=z.width||v.height!=z.height||v.samples!=1||v.mipSlice!=0||v.planeSlice!=0)
            return;
        for(size_t j=0;j<i;++j)if(row.views[j].resource==v.resource)return;
    }
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
    boundary::layout(row,trace().frame);
#endif
    viewtrace::target(c,z.width,z.height);
}
#endif
void record(ID3D12GraphicsCommandList* c,UINT n,const std::array<SIZE_T,9>& keys,UINT path) {
#if !defined(MCSTAGE_CAMERA_STREAM)
    const auto list=identity(c);
#endif
    auto& x=trace(); std::lock_guard lock(x.m); // Only called while F6 is armed.
    if(!x.armed.load(std::memory_order_relaxed))return;
#if defined(MCSTAGE_CAMERA_STREAM)
    Row row{};row.n=n;
    for(size_t i=0;i<keys.size();++i){
        const auto it=x.views.find(keys[i]);if(it!=x.views.end())row.views[i]=it->second;
    }
    if(diagBindRows<160){
        const auto& v0=row.views[0];const auto& z=row.views[8];
        if((v0.width==2560&&v0.height==1440)||(z.width==2560&&z.height==1440)){
            ++diagBindRows;
            RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageDiag] BIND row={} n={} f0={} f1={} f2={} f3={} f4={} f5={} r0={} zf={} zr={} z{}x{}\n"),
                diagBindRows,n,row.views[0].format,row.views[1].format,row.views[2].format,row.views[3].format,
                row.views[4].format,row.views[5].format,row.views[0].resource,row.views[8].format,row.views[8].resource,
                row.views[8].width,row.views[8].height);
        }
    }
    if(diagVelBinds<80){
        bool vel=false;UINT vi=0;
        for(UINT i=0;i<9;++i){
            if(!row.views[i].resource)continue;
            if(row.views[i].format==DXGI_FORMAT_R16G16_FLOAT||row.views[i].resourceFormat==DXGI_FORMAT_R16G16_FLOAT){vel=true;vi=i;break;}
            for(unsigned k=0;k<diagRg16Count;++k)if(diagRg16Resources[k]==row.views[i].resource){vel=true;vi=i;break;}
            if(vel)break;
        }
        if(vel){
            ++diagVelBinds;
            RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageDiag] VELBIND row={} i={} n={} res={} fmt={} rf={} {}x{} zfmt={} zres={} z{}x{}\n"),
                diagVelBinds,vi,n,row.views[vi].resource,row.views[vi].format,row.views[vi].resourceFormat,
                row.views[vi].width,row.views[vi].height,row.views[8].format,row.views[8].resource,
                row.views[8].width,row.views[8].height);
        }
    }
    if(n==1&&row.views[0].resource&&row.views[8].resource&&
       row.views[0].width==row.views[8].width&&row.views[0].height==row.views[8].height&&
       (row.views[0].format==DXGI_FORMAT_R16G16B16A16_UNORM||row.views[0].resourceFormat==DXGI_FORMAT_R16G16B16A16_UNORM)&&
       row.views[8].format==DXGI_FORMAT_D32_FLOAT_S8X24_UINT&&row.views[0].width>=1280){
        auto& b=boundary::t();
        if(b.frame==x.frame&&b.velocity!=row.views[0].resource){
            b.velocity=row.views[0].resource;
            b.velocityState=UINT_MAX;
            static std::atomic<unsigned> velSetDiag{0};
            if(velSetDiag.fetch_add(1,std::memory_order_relaxed)<8)
                RC::Output::send<Log::Normal>(STR("[MCStageDiag] VELSET frame={} res={}\n"),x.frame,row.views[0].resource);
        }
    }
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    if(n==6)boundary::witnessWater(row);
    if(n==0)boundary::bindWater(row,reinterpret_cast<uintptr_t>(c));
#endif
    if(n!=5)return; // The caller already invalidated the preceding target bind.
    markViewTargets(c,row);
#else
    if(path!=2 && n<3) { // Limit depth-only/single-color traffic; do not use this filter to infer pass identity.
        auto it=x.views.find(keys[8]);
        if(it==x.views.end()||!x.probableScene.contains(it->second.resource))return;
    }
    const auto epoch=x.epoch.contains(list)?x.epoch.at(list):0;
    if(x.used && x.rows[x.used-1].frame==x.frame && x.rows[x.used-1].handles==keys &&
       x.rows[x.used-1].path==path && x.rows[x.used-1].list==list && x.rows[x.used-1].epoch==epoch &&
       x.rows[x.used-1].recordOrder==x.order) {
        ++x.rows[x.used-1].hits;
#if defined(MCSTAGE_HOST_VIEW_TRACE)
        markViewTargets(c,x.rows[x.used-1]);
#endif
        return;
    }
    if(x.used==x.rows.size()){++x.overflow;return;}
    auto& row=x.rows[x.used++]; row={};row.n=n;row.path=path;row.frame=x.frame;row.hits=1;row.handles=keys;
    row.list=list;row.epoch=epoch;row.recordOrder=++x.order;
    for(size_t i=0;i<keys.size();++i){
        const auto it=x.views.find(keys[i]);
        if(it!=x.views.end()) {row.views[i]=it->second; if(it->second.resource) x.observed.insert(it->second.resource);}
    }
#if defined(MCSTAGE_HOST_VIEW_TRACE)
    markViewTargets(c,row);
#endif
#endif
}
void STDMETHODCALLTYPE om(ID3D12GraphicsCommandList* c,UINT n,const D3D12_CPU_DESCRIPTOR_HANDLE* h,BOOL span,const D3D12_CPU_DESCRIPTOR_HANDLE* depth) {
    auto& x=trace();
#if defined(MCSTAGE_SCENE_PREVIEW)
    if(sceneops::own){x.bind.old(c,n,h,span,depth);return;}
#endif
#if defined(MCSTAGE_HOST_VIEW_TRACE)
    if(x.armed.load(std::memory_order_relaxed))viewtrace::target(c,0,0);
#endif
    if(x.armed.load(std::memory_order_relaxed)&&n<=8&&(!n||h)&&depth&&depth->ptr&&c->GetType()==D3D12_COMMAND_LIST_TYPE_DIRECT) {
        try {std::array<SIZE_T,9> keys{};for(UINT i=0;i<n;++i)keys[i]=span?h->ptr+static_cast<SIZE_T>(i)*x.stride:h[i].ptr;keys[8]=depth->ptr;record(c,n,keys,0);}catch(...){ x.missed.fetch_add(1,std::memory_order_relaxed); }
    }
    x.bind.old(c,n,h,span,depth);
}
void STDMETHODCALLTYPE renderPass(ID3D12GraphicsCommandList4* c,UINT n,const D3D12_RENDER_PASS_RENDER_TARGET_DESC* h,const D3D12_RENDER_PASS_DEPTH_STENCIL_DESC* depth,D3D12_RENDER_PASS_FLAGS f) {
    auto& x=trace();
#if defined(MCSTAGE_SCENE_PREVIEW)
    if(sceneops::own){x.pass.old(c,n,h,depth,f);return;}
#endif
#if defined(MCSTAGE_HOST_SURFACE_IMPORT) && defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    sceneops::work(c);
#endif
#if defined(MCSTAGE_HOST_VIEW_TRACE)
    if(x.armed.load(std::memory_order_relaxed))viewtrace::target(c,0,0);
#endif
    if(x.armed.load(std::memory_order_relaxed)&&n<=8&&(!n||h)&&depth&&depth->cpuDescriptor.ptr&&c->GetType()==D3D12_COMMAND_LIST_TYPE_DIRECT) {
        try {std::array<SIZE_T,9> keys{};for(UINT i=0;i<n;++i)keys[i]=h[i].cpuDescriptor.ptr;keys[8]=depth->cpuDescriptor.ptr;record(c,n,keys,1);}catch(...){ x.missed.fetch_add(1,std::memory_order_relaxed); }
    }
    x.pass.old(c,n,h,depth,f);
}
bool trackLegacyList(D3D12_COMMAND_LIST_TYPE type) noexcept {
    return type==D3D12_COMMAND_LIST_TYPE_DIRECT || type==D3D12_COMMAND_LIST_TYPE_COMPUTE || type==D3D12_COMMAND_LIST_TYPE_COPY;
}
void STDMETHODCALLTYPE resourceBarrier(ID3D12GraphicsCommandList* c,UINT n,const D3D12_RESOURCE_BARRIER* barriers) {
    auto& x=trace();
#if defined(MCSTAGE_SCENE_PREVIEW)
    if(sceneops::own){x.barrier.old(c,n,barriers);return;}
#endif
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    if(x.armed.load(std::memory_order_relaxed)&&barriers&&trackLegacyList(c->GetType())){
#else
    if(x.armed.load(std::memory_order_relaxed)&&barriers&&c->GetType()==D3D12_COMMAND_LIST_TYPE_DIRECT){
#endif
        try {
            std::lock_guard lock(x.m);
            if(x.armed.load(std::memory_order_relaxed))boundary::barrier(reinterpret_cast<uintptr_t>(c),n,barriers,x.frame);
        }catch(...){x.missed.fetch_add(1,std::memory_order_relaxed);}
    }
#else
    if(x.armed.load(std::memory_order_relaxed)&&barriers) {
        try {
            const auto type=c->GetType();
            if(trackLegacyList(type)) {
                const auto list=identity(c);
                std::lock_guard lock(x.m);
                if(x.armed.load(std::memory_order_relaxed)) {
                    const auto epoch=x.epoch.contains(list)?x.epoch.at(list):0;
                    const UINT group=x.order+1;
                    for(UINT i=0;i<n;++i){
                        const auto& b=barriers[i]; if(b.Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)continue;
                        const auto p=reinterpret_cast<uintptr_t>(b.Transition.pResource);
                        if(!x.observed.contains(p)&&!x.probableScene.contains(p))continue;
                        if(x.states>=x.transitions.size()){++x.transitionOverflow;break;}
                        x.transitions[x.states++]={p,list,static_cast<UINT>(b.Transition.StateBefore),static_cast<UINT>(b.Transition.StateAfter),x.frame,epoch,++x.order,b.Transition.Subresource,static_cast<UINT>(b.Flags),group,i,n,static_cast<UINT>(type)};
                    }
                }
            }
        } catch(...) { x.missed.fetch_add(1,std::memory_order_relaxed); }
    }
#endif
    x.barrier.old(c,n,barriers);
}
HRESULT STDMETHODCALLTYPE resetList(ID3D12GraphicsCommandList* c,ID3D12CommandAllocator* a,ID3D12PipelineState* p) {
    auto& x=trace();
#if defined(MCSTAGE_SCENE_PREVIEW)
    if(sceneops::own){return x.reset.old(c,a,p);}
#endif
    const auto hr=x.reset.old(c,a,p);
#if defined(MCSTAGE_HOST_VIEW_TRACE)
    if(SUCCEEDED(hr))viewtrace::reset(c);
#endif
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
    if(SUCCEEDED(hr)&&x.armed.load(std::memory_order_relaxed)){
        std::lock_guard lock(x.m);boundary::resetList(reinterpret_cast<uintptr_t>(c));
    }
#elif !defined(MCSTAGE_CAMERA_STREAM)
    if(SUCCEEDED(hr)&&x.armed.load(std::memory_order_relaxed)&&trackLegacyList(c->GetType())) {
        try {const auto list=identity(c); std::lock_guard lock(x.m);if(x.armed.load(std::memory_order_relaxed))++x.epoch[list];}catch(...){x.missed.fetch_add(1,std::memory_order_relaxed);}
    }
#endif
    return hr;
}
void STDMETHODCALLTYPE endRenderPass(ID3D12GraphicsCommandList4* c) {
    auto& x=trace();
#if defined(MCSTAGE_SCENE_PREVIEW)
    if(sceneops::own){x.endPass.old(c);return;}
#endif
#if defined(MCSTAGE_HOST_SURFACE_IMPORT) && defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    sceneops::work(c);
#endif
    if(x.armed.load(std::memory_order_relaxed)&&c->GetType()==D3D12_COMMAND_LIST_TYPE_DIRECT) {
#if defined(MCSTAGE_HOST_VIEW_TRACE)
        viewtrace::target(c,0,0);
#endif
#if !defined(MCSTAGE_CAMERA_STREAM)
        try{record(c,0,{},2);}catch(...){}
#endif
    }
    x.endPass.old(c);
}
// Helpers are called under the trace mutex, never around a driver call.
SpanToken beginQueueCall(Trace& x,uintptr_t id,UINT type,UINT kind,UINT count,bool present) {
    const UINT competing=x.submitDepth[id]++;
    if(competing)x.overlap.store(true,std::memory_order_relaxed);
    SpanToken token{x.captureNumber,++x.batch,SIZE_MAX,id};
    if(x.spanCount==x.spans.size()) { ++x.spanOverflow; return token; }
    token.slot=x.spanCount++;
    x.spans[token.slot]={id,x.frame,token.batch,type,kind,++x.callOrder,0,count,competing,present};
    return token;
}
void endQueueCall(Trace& x,const SpanToken& token) {
    if(!token.capture || token.capture!=x.captureNumber)return;
    if(x.armed.load(std::memory_order_relaxed)&&token.slot<x.spans.size())x.spans[token.slot].end=++x.callOrder;
    const auto i=x.submitDepth.find(token.queue);
    if(i!=x.submitDepth.end()&&i->second)--i->second;
}
void STDMETHODCALLTYPE executeLists(ID3D12CommandQueue* q,UINT n,ID3D12CommandList* const* lists) {
    auto& x=trace();
#if defined(MCSTAGE_SCENE_PREVIEW)
    if(sceneops::own){x.execute.old(q,n,lists);return;}
#endif
    if((n&&!lists)||!x.armed.load(std::memory_order_relaxed)){x.execute.old(q,n,lists);return;}
#if defined(MCSTAGE_CAMERA_STREAM)
#if defined(MCSTAGE_HOST_SURFACE_IMPORT) && defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    const auto type=q->GetDesc().Type;
    if(!n||!trackLegacyList(type)){x.execute.old(q,n,lists);return;}
#else
    if(!n||q->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT){x.execute.old(q,n,lists);return;}
#endif
    viewtrace::CameraBatch batch;
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
    boundary::Batch edges;
    bool competing=false;
#endif
    bool tracked=false;
#if defined(MCSTAGE_SCENE_PREVIEW)
    bool alreadySent=false;
#endif
    {
        std::lock_guard lock(x.m);
        tracked=x.armed.load(std::memory_order_relaxed);
        if(tracked){
            ++x.cameraDirectPending;
#if defined(MCSTAGE_HOST_SURFACE_IMPORT) && defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
            if(type==D3D12_COMMAND_LIST_TYPE_DIRECT)
#endif
            batch=viewtrace::snapshot(lists,n);
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
            edges=boundary::snapshot(n,lists);competing=x.cameraDirectPending>1;
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
            boundary::consumed(n,lists);
#endif
#if defined(MCSTAGE_SCENE_PREVIEW)
            if(type==D3D12_COMMAND_LIST_TYPE_DIRECT){
                alreadySent=scenepreview::submit(x,q,n,lists,edges,batch,competing);
                if(alreadySent){
                    --x.cameraDirectPending;
                    const auto id=reinterpret_cast<uintptr_t>(q);
                    viewtrace::completed(id,batch);boundary::submitted(id,edges,batch,false);
                }
            }
#endif
#endif
        }
    }
#if defined(MCSTAGE_SCENE_PREVIEW)
    if(alreadySent)return;
#endif
    x.execute.old(q,n,lists);
    if(tracked){
        std::lock_guard lock(x.m);
        --x.cameraDirectPending;
        viewtrace::completed(reinterpret_cast<uintptr_t>(q),batch);
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
        if(x.armed.load(std::memory_order_relaxed))boundary::submitted(reinterpret_cast<uintptr_t>(q),edges,batch,competing||x.cameraDirectPending!=0);
#endif
    }
#else
    const auto id=identity(q); const auto type=static_cast<UINT>(q->GetDesc().Type);
    x.inSubmit.fetch_add(1,std::memory_order_relaxed);
    SpanToken token;
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
    bool cameraDirect=false;
#endif
    try {
        std::lock_guard lock(x.m);
        if(x.armed.load(std::memory_order_relaxed)) {
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
            cameraDirect=type==D3D12_COMMAND_LIST_TYPE_DIRECT;
            if(cameraDirect)++x.cameraDirectPending;
#endif
            token=beginQueueCall(x,id,type,0,n,q==x.queue);
            for(UINT i=0;i<n;++i){
                if(x.submittedCount==x.submitted.size()){++x.submitOverflow;break;}
                const auto list=identity(lists[i]);
                const auto epoch=x.epoch.contains(list)?x.epoch.at(list):0;
                x.submitted[x.submittedCount++]={list,id,x.frame,epoch,token.batch,i,type,q==x.queue};
            }
        }
    }catch(...){x.missed.fetch_add(1,std::memory_order_relaxed);}
    x.execute.old(q,n,lists);
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
    if(token.capture||cameraDirect){
#else
    if(token.capture){
#endif
        std::lock_guard lock(x.m);
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
        if(cameraDirect){
            --x.cameraDirectPending;
            if(token.capture==x.captureNumber&&token.slot<x.spanCount&&x.spans[token.slot].frame==x.frame&&
               x.armed.load(std::memory_order_relaxed))viewtrace::submittedLists(id,lists,n);
        }
#endif
        endQueueCall(x,token);
    }
    x.inSubmit.fetch_sub(1,std::memory_order_release);
#endif
}
HRESULT recordSync(Sync original,ID3D12CommandQueue* q,ID3D12Fence* f,UINT64 value,UINT kind) {
    auto& x=trace();
    if(!x.armed.load(std::memory_order_relaxed)||!f)return original(q,f,value);
    const auto id=identity(q), fid=identity(f);
    const auto type=static_cast<UINT>(q->GetDesc().Type);
    SpanToken token;
    size_t slot=x.sync.size();
    x.inSubmit.fetch_add(1,std::memory_order_relaxed);
    try {
        std::lock_guard lock(x.m);
        if(x.armed.load(std::memory_order_relaxed)) {
            token=beginQueueCall(x,id,type,kind+1,0,q==x.queue);
            if(x.syncCount==x.sync.size())++x.syncOverflow;
            else {slot=x.syncCount++;x.sync[slot]={id,fid,x.frame,token.batch,kind,type,value,E_PENDING};}
        }
    }catch(...){x.missed.fetch_add(1,std::memory_order_relaxed);}
    const auto hr=original(q,f,value);
    if(token.capture){
        std::lock_guard lock(x.m);
        if(x.captureNumber==token.capture&&x.armed.load(std::memory_order_relaxed)&&slot<x.sync.size())x.sync[slot].result=hr;
        endQueueCall(x,token);
    }
    x.inSubmit.fetch_sub(1,std::memory_order_release);
    return hr;
}
HRESULT STDMETHODCALLTYPE signalFence(ID3D12CommandQueue* q,ID3D12Fence* f,UINT64 value) {return recordSync(trace().signal.old,q,f,value,0);}
HRESULT STDMETHODCALLTYPE waitFence(ID3D12CommandQueue* q,ID3D12Fence* f,UINT64 value) {return recordSync(trace().wait.old,q,f,value,1);}
void attach(ID3D12CommandQueue* queue) {
    auto& x=trace(); if(!queue||x.device)return;
    ComPtr<ID3D12Device> device; ComPtr<ID3D12CommandAllocator> a; ComPtr<ID3D12GraphicsCommandList> g;
    if(FAILED(queue->GetDevice(IID_PPV_ARGS(device.GetAddressOf())))||FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(a.GetAddressOf())))||
       FAILED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,a.Get(),nullptr,IID_PPV_ARGS(g.GetAddressOf())))||FAILED(g->Close())) {
        RC::Output::send<Log::Warning>(STR("[MCStageTrace] could not create diagnostic list\n")); return;
    }
    auto** dv=*reinterpret_cast<void***>(device.Get()); auto** cv=*reinterpret_cast<void***>(g.Get());
    ComPtr<ID3D12GraphicsCommandList4> g4; const bool has4=SUCCEEDED(g.As(&g4));
    x.device=device.Get(); x.queue=queue; x.stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    const bool r=x.rtv.install(dv,stage_trace_slots::rtv(),newRtv);
    const bool d=x.dsv.install(dv,stage_trace_slots::dsv(),newDsv);
    const bool o=x.bind.install(cv,stage_trace_slots::bind(),om);
    const bool p=has4&&x.pass.install(*reinterpret_cast<void***>(g4.Get()),stage_trace_slots::pass(),renderPass);
#if !defined(MCSTAGE_CAMERA_STREAM) || defined(MCSTAGE_HOST_SURFACE_IMPORT)
    const bool b=x.barrier.install(cv,stage_trace_slots::barrier(),resourceBarrier);
#endif
    const bool z=x.reset.install(cv,stage_trace_slots::reset(),resetList);
    const bool e=has4&&x.endPass.install(*reinterpret_cast<void***>(g4.Get()),stage_trace_slots::endpass(),endRenderPass);
    auto** qv=*reinterpret_cast<void***>(queue);
    const bool q=x.execute.install(qv,stage_trace_slots::execute(),executeLists);
#if !defined(MCSTAGE_CAMERA_STREAM)
    const bool sg=x.signal.install(qv,stage_trace_slots::signal(),signalFence);
    const bool wt=x.wait.install(qv,stage_trace_slots::wait(),waitFence);
#endif
    x.installed=r&&d&&(o||p)&&x.stride&&q&&z;
#if defined(MCSTAGE_HOST_SURFACE_IMPORT) && defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    const bool tails=sceneops::attach(g.Get());
    x.installed=x.installed&&tails&&b&&(!has4||(p&&e));
    RC::Output::send<Log::Normal>(STR("[MCStageScene] tail operation taps={} (read-only)\n"),tails);
#endif
#if defined(MCSTAGE_CAMERA_STREAM)
    // An unobserved EndRenderPass could otherwise leave a previous target live.
    x.installed=x.installed&&(!p||e);
#endif
#if defined(MCSTAGE_HOST_VIEW_TRACE)
    if(x.installed)viewtrace::attach(device.Get(),g.Get());
#if defined(MCSTAGE_SCENE_PREVIEW)
    if(x.installed){
        sceneops::OwnGuard own;
        auto preview=std::make_unique<stage::surface::SceneDraw>();
        if(preview->initialize(device.Get()))x.preview=std::move(preview);
        RC::Output::send<Log::Normal>(STR("[MCStageDraw] native scene preview initialized={} (F6 and validated local slot required)\n"),bool(x.preview));
    }
#endif
#endif
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
    RC::Output::send<Log::Normal>(STR("[MCStageBoundary] diagnostic barrier hook={} (no writes)\n"),b);
#endif
#if defined(MCSTAGE_CAMERA_STREAM)
    RC::Output::send<Log::Normal>(STR("[MCStageTrace] camera stream installed={} RTV={} DSV={} OM={} pass={} reset={} endPass={} queue={}; no barriers or fences traced\n"),
        x.installed,r,d,o,p,z,e,q);
#else
    RC::Output::send<Log::Normal>(STR("[MCStageTrace] RTV={} DSV={} OM={} pass={} legacyBarrier={} reset={} endPass={} signal={} wait={} queue={}; F6 samples 8 presents\n"),r,d,o,p,b,z,e,sg,wt,q);
#endif
}
#if defined(MCSTAGE_CAMERA_STREAM)
#if defined(MCSTAGE_LIVE)
constexpr UINT streamPresents=0x7fffffffU; // Practical unbounded live session; ends on F6/focus/resize.
#else
constexpr UINT streamPresents=240;
#endif
#if defined(MCSTAGE_FRAME_TRACE)
uint64_t preciseAuditMs(){
    FILETIME ft{};GetSystemTimePreciseAsFileTime(&ft);
    return ((uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime)/10000-11644473600000ULL;
}
void flushFrameAudit(){
    auto& audit=stage::frameaudit::trace();
    if(!audit.active())return;
    const auto epoch=audit.token();audit.disarm();
    try{
        const auto suffix=L"FrameAudit-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(epoch)+L".csv";
        const auto name=stage::localFile(suffix.c_str());
        if(!name.empty()){
            const std::filesystem::path file{name};
            std::error_code ec;
            std::filesystem::create_directories(file.parent_path(),ec);
            // Stop-event only. Never create/write a file or wait for a fence per frame.
            std::ofstream out(file,std::ios::binary|std::ios::out|std::ios::noreplace);
            if(out){
                out.imbue(std::locale::classic());
                audit.write(out);out.close();
                if(out){
                    RC::Output::send<Log::Normal>(STR("[MCStageFrameTrace] saved {} pulses={} capacityReached={}\n"),suffix,audit.count(),audit.capReached());
                    return;
                }
            }
        }
    }catch(...){}
    RC::Output::send<Log::Warning>(STR("[MCStageFrameTrace] could not save CSV\n"));
}
#endif
#if defined(MCSTAGE_IPC_TRACE)
void flushIpcAudit(){
    auto audit=stage::ipctrace::stop();
    if(!audit)return;
    try{
        const auto suffix=L"IpcAudit-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(audit->capture)+L".csv";
        const auto name=stage::localFile(suffix.c_str());
        if(!name.empty()){
            const auto n=audit->snapshot();
            std::ofstream out(std::filesystem::path(name),std::ios::binary|std::ios::out|std::ios::noreplace);
            if(out){
                out.imbue(std::locale::classic());audit->write(out,n);out.close();
                if(out){
                    RC::Output::send<Log::Normal>(STR("[MCStageIpcTrace] saved {} events={} capacityReached={}\n"),suffix,n.count(),n.full());
                    return;
                }
            }
        }
    }catch(...){}
    RC::Output::send<Log::Warning>(STR("[MCStageIpcTrace] could not save CSV\n"));
}
#endif
// Caller holds the trace lock and is on an actual render/resize event.
void endStream(Trace& x,const wchar_t* why){
    if(!x.armed.exchange(false,std::memory_order_acq_rel))return;
#if defined(MCSTAGE_LIVE)
    stage::live::MouseCapture::instance().stop();
    stage::live::requestPose(false);
#endif
    viewtrace::report();
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
    boundary::report();
#endif
#if defined(MCSTAGE_SCENE_PREVIEW)
    scenepreview::report(x);
#if defined(MCSTAGE_FRAME_TRACE)
    flushFrameAudit();
#if defined(MCSTAGE_IPC_TRACE)
    flushIpcAudit();
#endif
#endif
    const auto count=x.frame-x.armFrame;
    const auto elapsed=GetTickCount64()-x.armClock;
    RC::Output::send<Log::Normal>(STR("[MCStageFrameGen] trackedSceneIntervals={} presentPulses={} displayOnlyPulses={} elapsedMs={}\n"),
        count,x.displayPresents,x.extraDisplayPresents,elapsed);
    x.previewWindow=nullptr;x.previewStart=0;
#else
    const auto count=x.frame-(x.deadline-streamPresents);
#endif
    RC::Output::send<Log::Normal>(STR("[MCStageCamera] stream ended reason={} presents={}\n"),why,count);
}
void resized(){
    auto& x=trace();std::lock_guard l(x.m);endStream(x,L"resize");
}
#endif
void onPresent(HWND hwnd,[[maybe_unused]] UINT* auditType=nullptr,[[maybe_unused]] UINT* auditEpoch=nullptr
#if defined(MCSTAGE_FRAME_TRACE)
    ,IDXGISwapChain* auditSwap=nullptr
#endif
) {
    auto& x=trace(); if(!x.installed)return;
    const bool foreground=GetForegroundWindow()==hwnd;
    const bool f6=foreground&&(GetAsyncKeyState(VK_F6)&0x8000)!=0;
    const bool edge=foreground&&x.fg&&f6&&!x.key;
    x.fg=foreground;x.key=f6;
#if defined(MCSTAGE_SCENE_PREVIEW)
    if(!edge&&!x.armed.load(std::memory_order_relaxed)&&!x.previewPending.load(std::memory_order_relaxed))return;
#else
    if(!edge&&!x.armed.load(std::memory_order_relaxed))return;
#endif
    std::unique_lock guard(x.m);
#if defined(MCSTAGE_SCENE_PREVIEW)
    if(x.preview&&x.previewPending.load(std::memory_order_relaxed)){
        x.preview->collect();x.previewPending.store(x.preview->pending(),std::memory_order_relaxed);
    }
#endif
#if defined(MCSTAGE_CAMERA_STREAM)
    if(x.armed.load(std::memory_order_relaxed)){
        if(edge){endStream(x,L"F6");return;}
#if defined(MCSTAGE_LIVE)
        if(stage::live::poseRevoked()){endStream(x,L"local-player-unavailable");return;}
#endif
#if defined(MCSTAGE_LIVE) && defined(MCSTAGE_SCENE_PREVIEW)
        ++x.displayPresents;
        const auto now=GetTickCount64();
        const auto& scene=boundary::t();
        // A proxy-swapchain presentation can contain a generated image without
        // a scene submit at all. Do not advance camera history or release held
        // controls on that pulse. Ambiguous scene work still uses the safety gate.
        const bool work=scene.submittedColor||scene.submittedDepth||scene.completedCamera;
        if(work)x.lastScenePresent=now;
#if defined(MCSTAGE_FRAMEGEN_AUDIT)
        if(x.auditOn&&auditEpoch&&auditType&&foreground){
            *auditEpoch=x.auditEpoch;
            if(scene.submittedColor&&x.previewReady)*auditType=1;
        }
#endif
        if(!work&&foreground&&stage::live::nativeFrameGen2x.load(std::memory_order_acquire)&&
            !x.cameraDirectPending&&!x.missed.load(std::memory_order_relaxed)&&x.lastScenePresent&&now-x.lastScenePresent<150){
            ++x.extraDisplayPresents;
#if defined(MCSTAGE_FRAME_TRACE)
            auto& audit=stage::frameaudit::trace();
            if(audit.recording(x.frame))audit.present(x.frame,stage::frameaudit::Pulse::displayOnlyCandidate,preciseAuditMs(),true,false,
                scene.submittedColor,scene.submittedDepth,scene.completedCamera);
#endif
#if defined(MCSTAGE_FRAMEGEN_AUDIT)
            if(x.auditOn&&auditType&&auditEpoch)*auditType=2;
#endif
            return;
        }
#if defined(MCSTAGE_FRAME_TRACE)
        auto& audit=stage::frameaudit::trace();
        if(audit.recording(x.frame))audit.present(x.frame,work?stage::frameaudit::Pulse::sceneWork:stage::frameaudit::Pulse::uncertain,
            preciseAuditMs(),stage::live::nativeFrameGen2x.load(std::memory_order_acquire),
            !foreground||x.cameraDirectPending||x.missed.load(std::memory_order_relaxed)||scene.crossing||scene.conflict,
            scene.submittedColor,scene.submittedDepth,scene.completedCamera);
#endif
#endif
        ++x.frame;
        const auto missed=x.missed.exchange(0,std::memory_order_relaxed);
        viewtrace::publishPresent(!x.cameraDirectPending&&!missed);
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
        boundary::present(x.frame,x.cameraDirectPending!=0||missed!=0);
#endif
#if defined(MCSTAGE_SCENE_PREVIEW)
#if !defined(MCSTAGE_LIVE)
        const auto now=stage::view::cameraUnixMs();
        if(x.previewExtended&&(now<x.previewStart||now-x.previewStart>=scenepreview::maxPreviewMs)){endStream(x,L"preview-limit");return;}
#endif
#endif
        if(x.frame==x.deadline){endStream(x,L"limit");return;}
        viewtrace::advance(x.frame);
    } else if(edge) {
        x.missed.store(0,std::memory_order_relaxed);
        x.deadline=x.frame+streamPresents;
#if defined(MCSTAGE_SCENE_PREVIEW)
        x.armFrame=x.frame;x.previewWindow=hwnd;x.previewStart=stage::view::cameraUnixMs();x.previewExtended=false;
        x.armClock=GetTickCount64();x.lastScenePresent=0;x.displayPresents=x.extraDisplayPresents=0;
#if defined(MCSTAGE_FRAMEGEN_AUDIT)
        x.auditOn=(GetAsyncKeyState(VK_F5)&0x8000)!=0;++x.auditEpoch;
#endif
#if defined(MCSTAGE_FRAME_TRACE)
        if((GetAsyncKeyState(VK_F5)&0x8000)!=0){
            DXGI_SWAP_CHAIN_DESC desc{};
            const bool ok=auditSwap&&SUCCEEDED(auditSwap->GetDesc(&desc));
            const auto started=preciseAuditMs();
            stage::frameaudit::trace().begin(x.frame,started,ok?desc.BufferDesc.Width:0,ok?desc.BufferDesc.Height:0);
#if defined(MCSTAGE_IPC_TRACE)
            stage::ipctrace::arm(started);
#endif
            RC::Output::send<Log::Normal>(STR("[MCStageFrameTrace] armed captureMs={} frame={}\n"),started,x.frame);
        }
#endif
        x.previewReady=x.previewEdges=x.previewOptical=x.previewTargets=x.previewLists=0;
        scenepreview::reset();
        if(x.preview)x.previewAtArm=x.preview->counts();
#endif
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
        boundary::arm(x.frame);
#endif
        viewtrace::arm(x.frame);
#if defined(MCSTAGE_LIVE)
        stage::live::requestPose(true,reinterpret_cast<uintptr_t>(hwnd));
        stage::live::MouseCapture::instance().arm(hwnd);
#endif
        x.armed.store(true,std::memory_order_release);
        RC::Output::send<Log::Normal>(STR("[MCStageCamera] stream armed; up to {} Presents (F6, focus loss or resize ends it)\n"),streamPresents);
    }
#else
    ++x.frame;
    if(edge&&!x.armed.load(std::memory_order_relaxed)) {
        x.used=x.states=x.submittedCount=x.syncCount=x.spanCount=0;
        x.overflow=x.transitionOverflow=x.submitOverflow=x.syncOverflow=x.spanOverflow=0;
        x.observed.clear();x.epoch.clear();x.submitDepth.clear();x.order=x.batch=x.callOrder=0;x.missed.store(0,std::memory_order_relaxed);
        x.edgeUncertain=x.inSubmit.load(std::memory_order_relaxed)!=0;
        x.overlap.store(x.edgeUncertain,std::memory_order_relaxed);
        ++x.captureNumber;x.deadline=x.frame+8;
#if defined(MCSTAGE_HOST_VIEW_TRACE)
        viewtrace::arm(x.frame);
#endif
        x.armed.store(true,std::memory_order_release);
        RC::Output::send<Log::Normal>(STR("[MCStageTrace] armed; known descriptors={}\n"),x.views.size()); return;
    }
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
    // Camera identity needs completed scene-list submission, not ordering every
    // fence and unrelated queue call. Keep global overlap in the GPU trace.
    viewtrace::publishPresent(foreground&&!x.cameraDirectPending&&!x.missed.load(std::memory_order_relaxed)&&
        !x.overflow&&!x.spanOverflow&&!x.submitOverflow);
#endif
    if(x.frame<x.deadline){
#if defined(MCSTAGE_HOST_VIEW_TRACE)
        viewtrace::advance(x.frame);
#endif
        return;
    }
    x.armed.store(false,std::memory_order_release);
    const auto pending=x.inSubmit.load(std::memory_order_acquire);
    const auto missed=x.missed.load(std::memory_order_relaxed);
    const auto overlap=x.overlap.load(std::memory_order_relaxed);
    guard.unlock(); // Recording is disarmed; do not block render threads while printing the snapshot.
#if defined(MCSTAGE_HOST_VIEW_TRACE)
    viewtrace::report();
#endif
    RC::Output::send<Log::Normal>(STR("[MCStageTrace] rows={} overflow={} transitions={} transitionOverflow={} submittedLists={} submitOverflow={} sync={} syncOverflow={} missed={} queueOverlap={} pending={} spans={} spanOverflow={} trackedAtStart={}\n"),x.used,x.overflow,x.states,x.transitionOverflow,x.submittedCount,x.submitOverflow,x.syncCount,x.syncOverflow,missed,overlap,pending,x.spanCount,x.spanOverflow,x.edgeUncertain);
    for(size_t i=0;i<x.used;++i){
        const auto& row=x.rows[i];const auto& ds=row.views[8];
        RC::Output::send<Log::Normal>(STR("[MCStageTrace] row={} frame={} path={} colors={} calls={} depth={} fmt={} flags={} {}x{} samples={} name='{}' list={} epoch={} rec={} rawFmt={} resourceFlags={} mips={} arraySize={} mip={}\n"),i,row.frame,row.path,row.n,row.hits,ds.resource,ds.format,ds.depthFlags,ds.width,ds.height,ds.samples,ds.name,row.list,row.epoch,row.recordOrder,ds.resourceFormat,ds.resourceFlags,ds.mips,ds.arraySize,ds.mipSlice);
        for(UINT j=0;j<row.n;++j){const auto& v=row.views[j];RC::Output::send<Log::Normal>(STR("[MCStageTrace] RTV slot={} res={} fmt={} {}x{} samples={} name='{}' rawFmt={} resourceFlags={} mips={} arraySize={} mip={} plane={}\n"),j,v.resource,v.format,v.width,v.height,v.samples,v.name,v.resourceFormat,v.resourceFlags,v.mips,v.arraySize,v.mipSlice,v.planeSlice);}
    }
    for(size_t i=0;i<x.states;++i){const auto& b=x.transitions[i];RC::Output::send<Log::Normal>(STR("[MCStageTrace] transition res={} {}->{} at recordFrame={} list={} epoch={} rec={} sub={} split={} group={} index={} count={} listType={}\n"),b.resource,b.before,b.after,b.frame,b.list,b.epoch,b.recordOrder,b.subresource,b.barrierFlags,b.group,b.index,b.count,b.listType);}
    for(size_t i=0;i<x.submittedCount;++i){const auto& q=x.submitted[i];RC::Output::send<Log::Normal>(STR("[MCStageTrace] submit batch={} index={} frame={} list={} epoch={} queue={} type={} present={}\n"),q.batch,q.index,q.frame,q.list,q.epoch,q.queue,q.queueType,q.presentQueue);}
    for(size_t i=0;i<x.syncCount;++i){const auto& q=x.sync[i];RC::Output::send<Log::Normal>(STR("[MCStageTrace] sync batch={} frame={} queue={} type={} kind={} fence={} value={} hr={}\n"),q.batch,q.frame,q.queue,q.queueType,q.kind,q.fence,q.value,static_cast<long>(q.result));}
    for(size_t i=0;i<x.spanCount;++i){const auto& s=x.spans[i];RC::Output::send<Log::Normal>(STR("[MCStageTrace] span batch={} frame={} queue={} type={} kind={} begin={} end={} count={} competing={} present={}\n"),s.batch,s.frame,s.queue,s.type,s.kind,s.begin,s.end,s.count,s.competing,s.present);}
#endif
}
void detach() {
    auto& x=trace();x.armed.store(false,std::memory_order_release);
#if defined(MCSTAGE_LIVE)
    stage::live::MouseCapture::instance().stop();
#endif
#if defined(MCSTAGE_HOST_SURFACE_IMPORT) && defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    sceneops::detach();
#endif
    x.rtv.restore();x.dsv.restore();x.bind.restore();x.pass.restore();x.barrier.restore();x.execute.restore();x.reset.restore();x.endPass.restore();x.signal.restore();x.wait.restore();
#if defined(MCSTAGE_HOST_VIEW_TRACE)
    viewtrace::detach();
#endif
}
} // namespace gbtrace
