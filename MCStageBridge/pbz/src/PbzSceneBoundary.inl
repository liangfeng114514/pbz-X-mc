// Included within gbtrace after device hooks. CPU evidence only. No scene writes.
namespace boundary {
using R=uintptr_t;
using Four=std::array<R,4>;
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
struct DepthDelta {R z{};UINT sub{},before{},after{};};
struct Planes {R z{};UINT depth{UINT_MAX},stencil{UINT_MAX};};
struct ExitRecord {
    Four keys{};
    UINT frame{};
    bool dirty{}, ambiguous{};
};
inline std::atomic<bool> hasColorTail{false};
struct Tail {UINT index{UINT_MAX},p0{UINT_MAX},p1{UINT_MAX}; R z{}; Four abcd{}; R velocity{}; UINT velocityState{UINT_MAX}; R water{}; UINT waterDepth{UINT_MAX},waterStencil{UINT_MAX};};
#endif
struct Targets {
    Four abcd{};
    R z{},scene{};
    UINT w{},h{};
    constexpr bool operator==(const Targets&) const = default;
};
struct ListEvidence { UINT frame{}, rev{}, relevantBefore{}, depth{}, color{}, bad{}; R z{};
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    std::array<DepthDelta,12> steps{};
    size_t used{};
    std::array<DepthDelta,12> vsteps{};
    size_t vused{};
    bool vunknown{};
    std::array<DepthDelta,18> waterSteps{};
    size_t waterUsed{};
    bool waterUnknown{};
    bool afterColor{};
#endif
};
struct Batch { UINT frame{}, rev{}, depth{}, color{}, suffix{}, bad{}, firstDepth{UINT_MAX},firstColor{UINT_MAX}; R z{};
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    std::array<Planes,4> planes{};
    UINT velocityState{UINT_MAX};
    Planes water;
    Tail tail;
    size_t touched{};
    bool laterWork{};
#endif
};
struct Trace {
    Targets layout;
    UINT frame{},rev{},submittedDepth{},submittedColor{},depthPresents{},colorPresents{},suffixPresents{},both{},ordered{},ambiguous{},outside{},overflow{};
    bool sawLayout{},conflict{},completedCamera{},crossing{};
    R depthQueue{},colorQueue{},cameraQueue{},z{};
    R velocity{};
    UINT velocityState{UINT_MAX};
    struct SeenZ{R id{};UINT frame{};};
    std::array<SeenZ,4> known{};
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    std::array<Planes,4> planes{};
    Planes water;
    UINT waterWitness{},waterChanges{};
    std::unordered_map<R,ExitRecord> pendingExits;
    R waterQueue{},stateQueue{};
    UINT cleanTail{},dirtyTail{},unknownState{},unsafe{},noDepth{},noStencil{},wrongState{},stateMismatch{},crossQueue{},knownOnSceneQueue{};
    std::array<std::pair<UINT,UINT>,6> sampledPlanes{};
    size_t sampleCount{};
    bool blocked{};
    std::optional<stage::view::MatchedStageView> view;
    uint64_t viewStamp{};
#endif
    std::unordered_map<R,ListEvidence> byList;
};
Trace& t(){static auto* x=new Trace{};return *x;}
void arm(UINT frame){auto& x=t();x=Trace{};x.frame=frame;
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    hasColorTail.store(false,std::memory_order_relaxed);
#endif
}
void layout(const Row& row,UINT frame){
    auto& x=t();if(x.frame!=frame)return;
    Targets g{{row.views[1].resource,row.views[2].resource,row.views[3].resource,row.views[4].resource},row.views[8].resource,row.views[0].resource,row.views[8].width,row.views[8].height};
    if(x.sawLayout&&x.layout!=g){x.conflict=true;return;}
    if(x.layout!=g){x.layout=g;++x.rev;}
    auto old=std::find_if(x.known.begin(),x.known.end(),[&](const auto& a){return a.id==g.z;});
    if(old==x.known.end())old=std::min_element(x.known.begin(),x.known.end(),[](const auto& a,const auto& b){return a.frame<b.frame;});
    *old={g.z,frame};
    x.sawLayout=true;
}
void resetList(R list){
    auto& x=t();x.byList.erase(list);
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    x.pendingExits.erase(list);
#endif
}
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
void afterGpu(R list){
    auto& x=t();auto a=x.byList.find(list);
    if(a!=x.byList.end()&&a->second.frame==x.frame&&a->second.color)a->second.afterColor=true;
    if(auto e=x.pendingExits.find(list);e!=x.pendingExits.end())e->second.dirty=true;
}
void recordExit(R list,UINT n,const D3D12_RESOURCE_BARRIER* barriers,UINT frame){
    // Match only an exact four-MRT exit; IDs are qualified against the main
    // bind later on actual submit, never guessed from worker recording order.
    const auto exit=[](const D3D12_RESOURCE_BARRIER& b){
        return b.Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION&&b.Flags==D3D12_RESOURCE_BARRIER_FLAG_NONE&&
            b.Transition.Subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES&&b.Transition.pResource&&
            b.Transition.StateBefore==D3D12_RESOURCE_STATE_RENDER_TARGET&&b.Transition.StateAfter==
               (D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    };
    auto& x=t();
    for(UINT i=0;i+3<n;++i){
        if(!exit(barriers[i])||!exit(barriers[i+1])||!exit(barriers[i+2])||!exit(barriers[i+3]))continue;
        if((i&&exit(barriers[i-1]))||(i+4<n&&exit(barriers[i+4])))continue;
        Four r{};bool unique=true;
        for(size_t k=0;k<4;++k){r[k]=reinterpret_cast<R>(barriers[i+k].Transition.pResource);
            for(size_t p=0;p<k;++p)if(r[k]==r[p])unique=false;}
        if(!unique)continue;
        if(!x.pendingExits.contains(list)&&x.pendingExits.size()>=192)continue;
        auto& e=x.pendingExits[list];
        if(e.keys[0]&&e.keys!=r)e.ambiguous=true;
        e.keys=r;e.frame=frame;e.dirty=false;
        hasColorTail.store(true,std::memory_order_relaxed);
        i+=3;
    }
}
void consumed(UINT n,ID3D12CommandList* const* lists){
    auto& x=t();
    if(x.pendingExits.empty())return;
    for(UINT i=0;i<n;++i)x.pendingExits.erase(reinterpret_cast<R>(lists[i]));
}
void unsafeBarrier(){t().blocked=true;}
// Identity is proven by the wet base pass reusing the opaque color, material
// targets and velocity, but binding a distinct, equally sized depth attachment.
void witnessWater(const Row& row){
    auto& x=t();const auto& z=row.views[8];
    if(!x.sawLayout||row.n!=6||!z.resource||z.resource==x.layout.z||z.width!=x.layout.w||z.height!=x.layout.h||
       z.format!=DXGI_FORMAT_D32_FLOAT_S8X24_UINT||z.resourceFormat!=DXGI_FORMAT_R32G8X24_TYPELESS||z.samples!=1||
       z.mips!=1||z.arraySize!=1||row.views[0].resource!=x.layout.scene||row.views[1].resource!=x.layout.abcd[0]||
       row.views[2].resource!=x.layout.abcd[1]||row.views[3].resource!=x.layout.abcd[2]||!x.velocity||
       row.views[4].resource!=x.velocity||row.views[4].format!=DXGI_FORMAT_R16G16B16A16_UNORM||
       row.views[5].format!=DXGI_FORMAT_R11G11B10_FLOAT||row.views[5].width!=z.width||row.views[5].height!=z.height)return;
    if(x.water.z!=z.resource){x.water=Planes{z.resource};x.waterQueue=0;++x.waterChanges;}
    x.waterWitness=x.frame;
}
void bindWater(const Row& row,R list){
    auto& x=t();const auto& z=row.views[8];
    if(!x.water.z||x.water.z!=z.resource||row.n||z.depthFlags||x.frame-x.waterWitness>8)return;
    if(!x.byList.contains(list)&&x.byList.size()>=384)return;
    auto& l=x.byList[list];if(l.frame!=x.frame)l=ListEvidence{x.frame,x.rev};
    if(l.waterUsed==l.waterSteps.size())l.waterUnknown=true;
    else l.waterSteps[l.waterUsed++]={z.resource,UINT_MAX,UINT_MAX,D3D12_RESOURCE_STATE_DEPTH_WRITE};
}
void applyWater(Planes& state,const DepthDelta& d){
    if(!state.z||state.z!=d.z)return;
    auto apply=[&](UINT& value){value=(value==UINT_MAX||d.before==UINT_MAX||d.before==value)?d.after:UINT_MAX;};
    if(d.sub==UINT_MAX||d.sub==0)apply(state.depth);
    if(d.sub==UINT_MAX||d.sub==1)apply(state.stencil);
}
void apply(std::array<Planes,4>& states,const DepthDelta& s,UINT& bad){
    auto entry=std::find_if(states.begin(),states.end(),[&](const auto& p){return p.z==s.z;});
    if(entry==states.end())entry=std::find_if(states.begin(),states.end(),[](const auto& p){return !p.z;});
    if(entry!=states.end()){
        auto& v=*entry;v.z=s.z;
        auto applyPlane=[&](UINT& value){if(value!=UINT_MAX&&value!=s.before)++bad;value=s.after;};
        if(s.sub==0||s.sub==UINT_MAX)applyPlane(v.depth);
        if(s.sub==1||s.sub==UINT_MAX)applyPlane(v.stencil);
        if(s.sub>1&&s.sub!=UINT_MAX)++bad;
        return;
    }
    ++bad;
}
#endif
void barrier(R list,UINT n,const D3D12_RESOURCE_BARRIER* barriers,UINT frame){
    auto& x=t();if(!n||n>512||!barriers)return;
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    std::array<DepthDelta,12> vsteps{};
    size_t vcount=0;
    bool vbad=false;
    if(x.frame==frame&&x.velocity){
        for(UINT i=0;i<n;++i){
            const auto& b=barriers[i];
            if(b.Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION&&reinterpret_cast<R>(b.Transition.pResource)==x.velocity){
                const auto& v=b.Transition;
                if(b.Flags==D3D12_RESOURCE_BARRIER_FLAG_NONE&&(v.Subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES||v.Subresource==0)&&vcount<vsteps.size())
                    vsteps[vcount++]={x.velocity,v.Subresource,static_cast<UINT>(v.StateBefore),static_cast<UINT>(v.StateAfter)};
                else vbad=true;
            }else if(b.Type==D3D12_RESOURCE_BARRIER_TYPE_ALIASING&&
                (reinterpret_cast<R>(b.Aliasing.pResourceBefore)==x.velocity||reinterpret_cast<R>(b.Aliasing.pResourceAfter)==x.velocity)){
                x.velocity=0;x.velocityState=UINT_MAX;
            }
        }
    }
    if(vcount||vbad){
        if(!x.byList.contains(list)&&x.byList.size()>=384){++x.overflow;x.conflict=true;}
        else {
            auto& a=x.byList[list];
            if(a.frame!=frame)a=ListEvidence{frame,x.rev};
            if(vbad||vcount>a.vsteps.size()-a.vused)a.vunknown=true;
            else for(size_t i=0;i<vcount;++i)a.vsteps[a.vused++]=vsteps[i];
        }
    }
#endif
    if(x.frame!=frame)return;
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    if(x.water.z&&frame-x.waterWitness<=8){
        for(UINT i=0;i<n;++i){
            const auto& b=barriers[i];
            if(b.Type==D3D12_RESOURCE_BARRIER_TYPE_ALIASING&&
               (reinterpret_cast<R>(b.Aliasing.pResourceBefore)==x.water.z||reinterpret_cast<R>(b.Aliasing.pResourceAfter)==x.water.z)){
                x.water={};x.waterQueue=0;break;
            }
            if(b.Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION||reinterpret_cast<R>(b.Transition.pResource)!=x.water.z)continue;
            if(!x.byList.contains(list)&&x.byList.size()>=384)continue;
            auto& l=x.byList[list];if(l.frame!=frame)l=ListEvidence{frame,x.rev};
            const auto& d=b.Transition;
            if(b.Flags!=D3D12_RESOURCE_BARRIER_FLAG_NONE||l.waterUsed==l.waterSteps.size()||(d.Subresource!=UINT_MAX&&d.Subresource>1)){
                l.waterUnknown=true;continue;
            }
            l.waterSteps[l.waterUsed++]={x.water.z,d.Subresource,static_cast<UINT>(d.StateBefore),static_cast<UINT>(d.StateAfter)};
        }
    }
#endif
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    if(hasColorTail.load(std::memory_order_relaxed))afterGpu(list);
    if(n>=4)recordExit(list,n,barriers,frame);
#endif
    if(!x.layout.z)return;
    unsigned first[4]{},last[4]{},hits[4]{}; UINT z=0,seen=0,bad=0;
    R zId{};
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    std::array<DepthDelta,12> steps{};
    size_t stepCount=0;
#endif
    const auto known=[&](R id){return id&&std::any_of(x.known.begin(),x.known.end(),[&](const auto& a){return a.id==id&&frame-a.frame<=8;});};
    for(UINT i=0;i<n;++i){
        const auto& b=barriers[i];
        if(b.Type==D3D12_RESOURCE_BARRIER_TYPE_ALIASING){
            if(!b.Aliasing.pResourceBefore||!b.Aliasing.pResourceAfter)continue;
            auto a=reinterpret_cast<R>(b.Aliasing.pResourceBefore),c=reinterpret_cast<R>(b.Aliasing.pResourceAfter);
            for(auto r:x.layout.abcd)if(a==r||c==r)++bad;
            if(known(a)||known(c))++bad;
            continue;
        }
        if(b.Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)continue;
        const auto& v=b.Transition;const auto target=reinterpret_cast<R>(v.pResource);
        if(known(target)){
            ++seen;
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
            if(stepCount==steps.size()||b.Flags!=D3D12_RESOURCE_BARRIER_FLAG_NONE)++bad;
            else steps[stepCount++]={target,v.Subresource,static_cast<UINT>(v.StateBefore),static_cast<UINT>(v.StateAfter)};
#endif
            if(b.Flags==D3D12_RESOURCE_BARRIER_FLAG_NONE&&v.Subresource==0&&v.StateBefore==D3D12_RESOURCE_STATE_DEPTH_WRITE&&v.StateAfter==D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE){if(zId&&zId!=target)++bad;zId=target;++z;}
            else if(b.Flags!=D3D12_RESOURCE_BARRIER_FLAG_NONE)++bad;
            continue;
        }
        for(size_t j=0;j<x.layout.abcd.size();++j){
            if(target!=x.layout.abcd[j])continue;
            ++seen;++hits[j];
            if(b.Flags==D3D12_RESOURCE_BARRIER_FLAG_NONE && v.Subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES){
                if(v.StateBefore==D3D12_RESOURCE_STATE_UNORDERED_ACCESS&&v.StateAfter==D3D12_RESOURCE_STATE_RENDER_TARGET) first[j]=i+1;
                if(v.StateBefore==D3D12_RESOURCE_STATE_RENDER_TARGET&&v.StateAfter==(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)) last[j]=i+1;
            }else if(b.Flags!=D3D12_RESOURCE_BARRIER_FLAG_NONE)++bad;
        }
    }
    if(!seen&&!bad)return;
    bool color=!bad;
    for(size_t j=0;j<4;++j)color=color&&hits[j]==2&&first[j]&&last[j]>first[j]&&(j==0||(first[j]==first[j-1]+1&&last[j]==last[j-1]+1));
    if(color&&last[0]<=first[3])color=false;
    if(!x.byList.contains(list)&&x.byList.size()>=384){++x.overflow;x.conflict=true;return;}
    auto& a=x.byList[list];
    if(a.frame!=frame)a=ListEvidence{frame,x.rev};
    if(color){if(a.rev!=x.rev){a.rev=x.rev;a.color=0;}++a.color;}
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    if(color)hasColorTail.store(true,std::memory_order_relaxed);
    if(stepCount>a.steps.size()-a.used)++bad;
    else for(size_t i=0;i<stepCount;++i)a.steps[a.used++]=steps[i];
#endif
    if(z){if(a.z&&a.z!=zId)++bad;a.z=zId;a.depth+=z;}
    a.bad+=bad;
    a.relevantBefore+=seen;
}
Batch snapshot(UINT n,ID3D12CommandList* const* lists){
    auto& x=t();Batch out{x.frame,x.rev};
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    out.planes=x.planes;
    UINT velState=x.velocityState;
    out.water=x.water;
    bool strict=false;
    for(UINT j=0;j<n;++j){
        const auto it=x.byList.find(reinterpret_cast<R>(lists[j]));
        if(it!=x.byList.end()&&it->second.frame==x.frame&&it->second.rev==x.rev&&it->second.color){strict=true;break;}
    }
#endif
    const ListEvidence empty{};
    for(UINT i=0;i<n;++i){
        const auto id=reinterpret_cast<R>(lists[i]);
        const auto hit=x.byList.find(id);
        const auto& a=hit!=x.byList.end()&&hit->second.frame==x.frame?hit->second:empty;
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
        const auto e=x.pendingExits.find(id);
        const bool terminal=!strict&&x.sawLayout&&!x.submittedColor&&e!=x.pendingExits.end()&&
            x.frame-e->second.frame<=1&&!e->second.ambiguous&&!e->second.dirty&&e->second.keys==x.layout.abcd;
#else
        const bool terminal=false;
#endif
        if(a.depth){if(out.z&&out.z!=a.z)++out.bad;out.z=a.z;out.depth+=a.depth;out.firstDepth=(std::min)(out.firstDepth,i);}
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
        for(size_t j=0;j<a.used;++j)apply(out.planes,a.steps[j],out.bad);
        out.touched+=a.used;
        if(a.waterUnknown)out.water.depth=out.water.stencil=UINT_MAX;
        else for(size_t j=0;j<a.waterUsed;++j)applyWater(out.water,a.waterSteps[j]);
        if(a.vunknown)velState=UINT_MAX;
        else for(size_t j=0;j<a.vused;++j){
            const auto& s=a.vsteps[j];
            if(velState==UINT_MAX||s.before==velState)velState=s.after;
            else velState=UINT_MAX;
        }
#endif
        const bool exact=a.color&&a.rev==x.rev;
        if(exact||terminal){
            out.color+=exact?a.color:1;out.suffix+=terminal;out.firstColor=(std::min)(out.firstColor,i);
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
            out.laterWork|=exact&&a.afterColor;
            if((terminal||a.color==1)&&i==out.firstColor){
                for(const auto& p:out.planes)if(p.z==x.layout.z)out.tail={i,p.depth,p.stencil,p.z,x.layout.abcd,x.velocity,velState,out.water.z,out.water.depth,out.water.stencil};
            }
#endif
        }
        out.bad+=a.bad;
    }
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    out.velocityState=velState;
#endif
    return out;
}
void submitted(R queue,const Batch& s,const viewtrace::CameraBatch& camera,bool competing){
    auto& x=t();
    if(s.frame!=x.frame){if(s.depth||s.color)++x.outside;return;}
    const auto countColor=s.rev==x.rev?s.color:0;
    if(countColor==1&&s.suffix==1)++x.suffixPresents;
    if(competing&&(s.depth||s.color))x.crossing=true;
    if(s.bad)x.conflict=true;
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    if(s.bad&&s.touched){++x.stateMismatch;x.blocked=true;}
    x.velocityState=(competing||s.bad)?UINT_MAX:s.velocityState;
    if(s.water.z&&s.water.z==x.water.z){
        if(competing||s.bad||(x.waterQueue&&x.waterQueue!=queue&&
           (x.water.depth!=s.water.depth||x.water.stencil!=s.water.stencil)))x.water.depth=x.water.stencil=UINT_MAX;
        else if(x.water.depth!=s.water.depth||x.water.stencil!=s.water.stencil){x.water=s.water;x.waterQueue=queue;}
    }
#endif
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    if(s.touched){
        if(x.stateQueue&&x.stateQueue!=queue){++x.crossQueue;x.blocked=true;}
        if(x.stateQueue==queue||!x.stateQueue){x.planes=s.planes;x.stateQueue=queue;}
    }
    if(countColor){
        const auto [p0,p1]=std::pair{s.tail.p0,s.tail.p1};
        const auto pair=std::pair{p0,p1};
        const auto history=x.sampledPlanes.begin()+x.sampleCount;
        if(x.sampleCount<x.sampledPlanes.size()&&std::find(x.sampledPlanes.begin(),history,pair)==history)x.sampledPlanes[x.sampleCount++]=pair;
        if(s.laterWork)++x.dirtyTail;
        else if(s.tail.index==UINT_MAX||p0==UINT_MAX||p1==UINT_MAX){
            ++x.unknownState;x.noDepth+=p0==UINT_MAX;x.noStencil+=p1==UINT_MAX;
        }else if(p0!=224||(p1!=16&&p1!=192))++x.wrongState;
        else {
            ++x.cleanTail;
            if(!x.blocked&&!x.conflict&&!competing&&x.stateQueue==queue&&
                x.depthQueue==queue&&x.cameraQueue==queue&&x.z==s.tail.z)++x.knownOnSceneQueue;
        }
    }
#endif
    if(s.depth){if((x.depthQueue&&x.depthQueue!=queue)||(x.z&&x.z!=s.z))x.conflict=true;x.depthQueue=queue;x.z=s.z;x.submittedDepth+=s.depth;}
    if(countColor){if(x.colorQueue&&x.colorQueue!=queue)x.conflict=true;x.colorQueue=queue;x.submittedColor+=countColor;}
    if(camera.view&&!camera.conflict){if(x.cameraQueue&&x.cameraQueue!=queue)x.conflict=true;x.cameraQueue=queue;x.completedCamera=true;
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
        if(x.view&&!viewtrace::sameCamera(*x.view,*camera.view))x.conflict=true;
        x.view=camera.view;x.viewStamp=camera.stamp;
#endif
    }
    if(x.submittedDepth==1&&x.submittedColor==countColor&&countColor==1&&x.z==x.layout.z && (!s.depth || s.firstDepth<s.firstColor)) ++x.ordered;
}
void present(UINT nextFrame,bool inFlight){
    auto& x=t();
    x.depthPresents+=x.submittedDepth==1;
    x.colorPresents+=x.submittedColor==1;
    if(x.crossing||x.conflict||inFlight)++x.ambiguous;
    else if(x.sawLayout&&x.completedCamera&&x.z==x.layout.z&&x.submittedDepth==1&&x.submittedColor==1&&x.depthQueue==x.colorQueue&&x.depthQueue==x.cameraQueue)++x.both;
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    // The D3D12 explicit state does not expire when DXGI presents. Throw away
    // the anchor when chronology is uncertain, or when its known resource leaves the ring.
    if(x.blocked)++x.unsafe;
    if(x.crossing||x.conflict||inFlight){x.water.depth=x.water.stencil=UINT_MAX;x.waterQueue=0;}
    if(!x.submittedColor&&x.completedCamera&&x.sawLayout){
        static unsigned notes=0;
        if(notes++<16)RC::Output::send<Log::Normal>(STR("[MCStageScene] noColor frame={} depth={} pendingExits={} conflict={} blocked={}\n"),
            x.frame,x.submittedDepth,x.pendingExits.size(),x.conflict,x.blocked);
    }
    std::erase_if(x.pendingExits,[&](const auto& p){return nextFrame-p.second.frame>1;});
    if(nextFrame-x.waterWitness>8){x.water={};x.waterQueue=0;}
    if(x.blocked||x.conflict||x.crossing||inFlight){x.planes={};x.stateQueue=0;}
    else for(auto& p:x.planes)if(p.z&&!std::any_of(x.known.begin(),x.known.end(),[&](const auto& k){return k.id==p.z&&nextFrame-k.frame<=8;}))p={};
#endif
    x.frame=nextFrame;x.sawLayout=x.conflict=x.completedCamera=x.crossing=false;
    x.submittedDepth=x.submittedColor=0;x.depthQueue=x.colorQueue=x.cameraQueue=x.z=0;
    x.byList.clear();
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    x.blocked=false;x.view.reset();x.viewStamp=0;hasColorTail.store(!x.pendingExits.empty(),std::memory_order_relaxed);
#endif
}
void report(){
    const auto& x=t();
    RC::Output::send<Log::Normal>(STR("[MCStageBoundary] dimensions={}x{} depthTransition={} colorGroup={} suffixGroup={} bothSameDirectWithView={} orderedCpu={} ambiguous={} outside={} overflow={} (evidence only)\n"),
        x.layout.w,x.layout.h,x.depthPresents,x.colorPresents,x.suffixPresents,x.both,x.ordered,x.ambiguous,x.outside,x.overflow);
#if defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
    RC::Output::send<Log::Normal>(STR("[MCStageScene] cleanTail={} dirtyTail={} unknownPlanes={} noDepth={} noStencil={} wrongPlanes={} stateMismatch={} crossQueue={} unsafePresent={} knownOnSceneQueue={}\n"),
        x.cleanTail,x.dirtyTail,x.unknownState,x.noDepth,x.noStencil,x.wrongState,x.stateMismatch,x.crossQueue,x.unsafe,x.knownOnSceneQueue);
    RC::Output::send<Log::Normal>(STR("[MCStageWater] witnesses={} recent={} depth={} stencil={}\n"),x.waterChanges,x.waterWitness,x.water.depth,x.water.stencil);
    for(size_t i=0;i<x.sampleCount;++i){const auto [z,s]=x.sampledPlanes[i];
        RC::Output::send<Log::Normal>(STR("[MCStageScene] late sampled planes depth={} stencil={} (4294967295 means unknown)\n"),z,s);}
#endif
}
} // namespace boundary
