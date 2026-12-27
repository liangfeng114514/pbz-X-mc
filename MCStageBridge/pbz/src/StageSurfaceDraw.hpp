#pragma once
#include "PbzSurfaceInbox.hpp"
#include "StageSurfaceRaster.hpp"
#include "StageSurfacePassHlsl.hpp"
#if defined(MCSTAGE_LIVE)
#include "StageMotionRaster.hpp"
#include "StagePawnPose.hpp"
#endif
#include <d3dcompiler.h>
#include <cfloat>
#include <cstring>
#if defined(MCSTAGE_FRAME_TRACE)
#include "StageFrameTrace.hpp"
#endif

namespace stage::surface {
// Never inferred from a debug name or from a saved frame. The caller supplies
// a live, complete same-queue witness and owns original list ordering.
struct LateTargets {
    std::array<ID3D12Resource*,3> abc{};
    ID3D12Resource* z{};
    ID3D12Resource* velocity{};
    D3D12_RESOURCE_STATES zPlane{},stencilPlane{};
    D3D12_RESOURCE_STATES colorState{};
    D3D12_RESOURCE_STATES velocityState{};
    ID3D12Resource* water{};
    D3D12_RESOURCE_STATES waterDepth{},waterStencil{};
};

#if defined(MCSTAGE_DEPTH_AUDIT)
} // namespace stage::surface
#include "StageDepthAudit.hpp"
namespace stage::surface {
#endif
class SceneDraw {
    static constexpr std::array<DXGI_FORMAT,3> rtvFormat{DXGI_FORMAT_R10G10B10A2_UNORM,DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB};
    static constexpr auto velocityFormat=DXGI_FORMAT_R16G16B16A16_UNORM;
    static constexpr auto dsvFormat=DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    static constexpr auto allShaders=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    static constexpr auto depthRead=D3D12_RESOURCE_STATE_DEPTH_READ|allShaders;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pso,waterPso;
#if defined(MCSTAGE_LIVE)
    ComPtr<ID3D12PipelineState> moving;
    struct PriorDraw {MatchedStageView view;Vector3 feet;stage::live::PoseIdentity pose;UINT frame;};
    std::optional<PriorDraw> previous;
#endif
    ComPtr<ID3D12Fence> retired;
    uint64_t fenceValue{};
public:
    struct Counts {uint64_t submitted{},resolved{},positive{},maxSamples{},failedSignal{},readError{},water{},projected{},projectedVisible{};};
private:
    Counts counts_{};
    struct Slot {
        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12GraphicsCommandList> list;
        ComPtr<ID3D12DescriptorHeap> srv,rtv,dsv;
        ComPtr<ID3D12QueryHeap> visibility;
        ComPtr<ID3D12Resource> readback, coverage;
        UINT coverageWidth{},coverageHeight{};
        stage::surface::Id id{};
#if defined(MCSTAGE_LIVE)
        std::optional<PriorDraw> prior;
#endif
#if defined(MCSTAGE_DEPTH_AUDIT)
        DepthAudit audit;
#endif
        std::array<ComPtr<ID3D12Resource>,6> resources;
        std::shared_ptr<const Surface> source;
        uint64_t ticket{};
#if defined(MCSTAGE_FRAME_TRACE)
        uint64_t auditToken{};
        UINT auditFrame{};
#endif
        bool leased{},water{},projected{};
    };
    std::array<Slot,4> slots{};
    ComPtr<ID3D12CommandQueue> pinnedQueue;

    static D3D12_RESOURCE_BARRIER transition(ID3D12Resource* r,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to,
        UINT sub=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES){
        D3D12_RESOURCE_BARRIER a{};a.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        a.Transition={r,sub,from,to};return a;
    }
    static bool texture(const D3D12_RESOURCE_DESC& d,UINT w,UINT h,bool depth){
        return d.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D&&d.Width==w&&d.Height==h&&d.MipLevels==1&&
            d.DepthOrArraySize==1&&d.SampleDesc.Count==1&&d.SampleDesc.Quality==0 &&
            (d.Flags&(depth?D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL:D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))!=0;
    }
    static bool targetsMatch(const LateTargets& in,const RenderRect& rect){
        if(!in.z||!in.velocity||static_cast<UINT>(in.velocityState)==UINT_MAX||in.colorState!=allShaders||in.zPlane!=depthRead||
           (in.stencilPlane!=D3D12_RESOURCE_STATE_DEPTH_WRITE&&in.stencilPlane!=allShaders))return false;
        const auto z=in.z->GetDesc();
        if(!texture(z,rect.textureWidth,rect.textureHeight,true)||z.Format!=DXGI_FORMAT_R32G8X24_TYPELESS)return false;
        for(size_t i=0;i<3;++i){
            auto* r=in.abc[i];if(!r||r==in.z||r==in.velocity)return false;
            for(size_t j=0;j<i;++j)if(r==in.abc[j])return false;
            const auto v=r->GetDesc();
            if(!texture(v,rect.textureWidth,rect.textureHeight,false)||
               !(i==0?v.Format==rtvFormat[i]:v.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS))return false;
        }
        const auto vd=in.velocity->GetDesc();
        if(!texture(vd,rect.textureWidth,rect.textureHeight,false)||vd.Format!=velocityFormat)return false;
        return true;
    }
    static bool waterMatch(const LateTargets& t,const RenderRect& r){
        if(!t.water||t.water==t.z||t.water==t.velocity)return false;
        for(const auto* c:t.abc)if(t.water==c)return false;
        const auto valid=[](D3D12_RESOURCE_STATES s){
            return s==D3D12_RESOURCE_STATE_DEPTH_WRITE||(s&&(s&~depthRead)==0);
        };
        if(!valid(t.waterDepth)||!valid(t.waterStencil))return false;
        const auto d=t.water->GetDesc();
        return d.Format==DXGI_FORMAT_R32G8X24_TYPELESS&&texture(d,r.textureWidth,r.textureHeight,true);
    }
    bool makeCoverage(Slot& s,UINT w,UINT h){
        if(s.coverage&&s.coverageWidth==w&&s.coverageHeight==h)return true;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask=heap.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=w;desc.Height=h;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE zero{};zero.Format=desc.Format;
        if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,
                   &zero,IID_PPV_ARGS(s.coverage.ReleaseAndGetAddressOf()))))return false;
        s.coverageWidth=w;s.coverageHeight=h;return true;
    }
    bool makeSlot(Slot& s){
        const auto heap=[&](D3D12_DESCRIPTOR_HEAP_TYPE type,UINT n,D3D12_DESCRIPTOR_HEAP_FLAGS flags,ComPtr<ID3D12DescriptorHeap>& out){
            D3D12_DESCRIPTOR_HEAP_DESC h{type,n,flags,0};
            return SUCCEEDED(device->CreateDescriptorHeap(&h,IID_PPV_ARGS(out.ReleaseAndGetAddressOf())));
        };
        const D3D12_QUERY_HEAP_DESC query{D3D12_QUERY_HEAP_TYPE_OCCLUSION,1,0};
        D3D12_HEAP_PROPERTIES cpu{};cpu.Type=D3D12_HEAP_TYPE_READBACK;cpu.CreationNodeMask=cpu.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width=sizeof(uint64_t);buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;
        buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        return SUCCEEDED(device->CreateQueryHeap(&query,IID_PPV_ARGS(s.visibility.GetAddressOf())))&&
            SUCCEEDED(device->CreateCommittedResource(&cpu,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,
                IID_PPV_ARGS(s.readback.GetAddressOf())))&&
            heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,5,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,s.srv)&&
            heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV,5,D3D12_DESCRIPTOR_HEAP_FLAG_NONE,s.rtv)&&
            heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV,2,D3D12_DESCRIPTOR_HEAP_FLAG_NONE,s.dsv)&&
            SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(s.allocator.ReleaseAndGetAddressOf())))&&
            SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,s.allocator.Get(),pso.Get(),IID_PPV_ARGS(s.list.ReleaseAndGetAddressOf())))&&
            SUCCEEDED(s.list->Close());
    }
public:
    bool initialize(ID3D12Device* d) {
        if(!d||device)return false;
        device=d;
        const auto driver=GetModuleHandleW(L"d3d12.dll");
        const auto compiler=LoadLibraryExW(L"d3dcompiler_47.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        const auto serialize=driver?reinterpret_cast<decltype(&D3D12SerializeRootSignature)>(GetProcAddress(driver,"D3D12SerializeRootSignature")):nullptr;
        const auto compile=compiler?reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(compiler,"D3DCompile")):nullptr;
        if(!serialize||!compile)return false;
        // D3DCompiler-owned blobs remain in scope through PSO creation.
        // Like the original compositor, keep the system DLL resident for process life.
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,5,0,0,0};
        D3D12_ROOT_PARAMETER args[2]{};
        args[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        args[0].DescriptorTable={1,&range};args[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        args[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        args[1].Constants={0,0,56};args[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
#if defined(MCSTAGE_LIVE)
        args[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        args[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
#endif
        D3D12_ROOT_SIGNATURE_DESC sig{2,args,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> sigBytes,vs,ps,errors;
        const auto pass=[&](const char* name,const char* model,ComPtr<ID3DBlob>& code){
            const auto hr=compile(passHlsl,sizeof(passHlsl)-1,"MCStageSurface",nullptr,nullptr,name,model,0,0,
                code.GetAddressOf(),errors.ReleaseAndGetAddressOf());
            if(FAILED(hr)){
                const auto* msg=errors?static_cast<const char*>(errors->GetBufferPointer()):"HLSL compiler returned no text";
                const auto n=errors?(std::min)(errors->GetBufferSize(),size_t{800}):strlen(msg);
                std::wstring w(msg,msg+n);
                const std::wstring entry(name,name+strlen(name));
                RC::Output::send<RC::LogLevel::Warning>(STR("[MCStageDraw] shader {} rejected hr={} {}\n"),entry,static_cast<long>(hr),w);
            }
            return SUCCEEDED(hr);
        };
        if(FAILED(serialize(&sig,D3D_ROOT_SIGNATURE_VERSION_1,sigBytes.GetAddressOf(),errors.ReleaseAndGetAddressOf()))||
           FAILED(d->CreateRootSignature(0,sigBytes->GetBufferPointer(),sigBytes->GetBufferSize(),IID_PPV_ARGS(root.GetAddressOf())))||
           !pass("VS","vs_5_0",vs)||!pass("PS","ps_5_0",ps))return false;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC a{};
        a.pRootSignature=root.Get();a.VS={vs->GetBufferPointer(),vs->GetBufferSize()};a.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        for(auto& rt:a.BlendState.RenderTarget){
            rt.SrcBlend=D3D12_BLEND_ONE;rt.DestBlend=D3D12_BLEND_ZERO;rt.BlendOp=D3D12_BLEND_OP_ADD;
            rt.SrcBlendAlpha=D3D12_BLEND_ONE;rt.DestBlendAlpha=D3D12_BLEND_ZERO;rt.BlendOpAlpha=D3D12_BLEND_OP_ADD;
            rt.LogicOp=D3D12_LOGIC_OP_NOOP;rt.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        }
        a.SampleMask=UINT_MAX;
        a.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;a.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        a.RasterizerState.DepthClipEnable=TRUE;
        a.DepthStencilState.DepthEnable=TRUE;a.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
        a.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        a.DepthStencilState.FrontFace=a.DepthStencilState.BackFace={D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_COMPARISON_FUNC_ALWAYS};
        a.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        a.NumRenderTargets=5;for(size_t i=0;i<3;++i)a.RTVFormats[i]=rtvFormat[i];a.RTVFormats[3]=velocityFormat;a.RTVFormats[4]=DXGI_FORMAT_R8_UNORM;
        a.DSVFormat=dsvFormat;a.SampleDesc.Count=1;
        if(FAILED(d->CreateGraphicsPipelineState(&a,IID_PPV_ARGS(pso.GetAddressOf())))||
           FAILED(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(retired.GetAddressOf()))))return false;
        auto b=a;
        b.NumRenderTargets=0;for(auto& f:b.RTVFormats)f=DXGI_FORMAT_UNKNOWN;
        ComPtr<ID3DBlob> depthPS;
        if(!pass("PSDepth","ps_5_0",depthPS))return false;
        b.PS={depthPS->GetBufferPointer(),depthPS->GetBufferSize()};
        if(FAILED(d->CreateGraphicsPipelineState(&b,IID_PPV_ARGS(waterPso.GetAddressOf()))))return false;
#if defined(MCSTAGE_LIVE)
        ComPtr<ID3DBlob> v,g,p;
        if(!pass("VSProject","vs_5_0",v)||!pass("GSProject","gs_5_0",g)||!pass("PSProject","ps_5_0",p))return false;
        a.VS={v->GetBufferPointer(),v->GetBufferSize()};a.GS={g->GetBufferPointer(),g->GetBufferSize()};
        a.PS={p->GetBufferPointer(),p->GetBufferSize()};a.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
        if(FAILED(d->CreateGraphicsPipelineState(&a,IID_PPV_ARGS(moving.GetAddressOf()))))return false;
#endif
        for(auto& s:slots)if(!makeSlot(s))return false;
        return true;
    }

    const Counts& counts() const {return counts_;}
    static bool compatibleTargets(const LateTargets& target,const RenderRect& rect){return targetsMatch(target,rect);}
    bool pending() const {
        for(const auto& s:slots)if(s.ticket)return true;
        return false;
    }
    // Called under the submit gate or on a genuine Present. Map only the private
    // readback whose retirement value the GPU actually completed.
    void collect(){
        if(!retired)return;
        const auto done=retired->GetCompletedValue();if(done==UINT64_MAX)return;
        for(auto& s:slots)if(s.ticket&&done>=s.ticket){
            D3D12_RANGE read{0,sizeof(uint64_t)};void* data{};
            if(SUCCEEDED(s.readback->Map(0,&read,&data))&&data){
                uint64_t value{};std::memcpy(&value,data,sizeof(value));
                const D3D12_RANGE noWrite{0,0};s.readback->Unmap(0,&noWrite);
                ++counts_.resolved;
#if defined(MCSTAGE_FRAME_TRACE)
                stage::frameaudit::trace().gpu(s.auditToken,s.auditFrame,true,false,value,s.projected,s.water);
#endif
#if defined(MCSTAGE_DEPTH_AUDIT)
                s.audit.report(value);
#endif
#if defined(MCSTAGE_LIVE)
                if(s.source&&s.source->streaming)stage::live::drewPawn(s.source->poseIdentity,s.source->stamp,value!=0);
#endif
                if(value){
                    if(s.projected)++counts_.projectedVisible;
                    if(!counts_.positive)RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageDraw] GPU visibility session={} view={} surface={} samples={}\n"),s.id.session,s.id.view,s.id.surface,value);
                    ++counts_.positive;counts_.maxSamples=(std::max)(counts_.maxSamples,value);
                }
            }else{
                ++counts_.readError;
#if defined(MCSTAGE_FRAME_TRACE)
                stage::frameaudit::trace().gpu(s.auditToken,s.auditFrame,false,false,0,s.projected,s.water);
#endif
            }
            s.resources={};s.source.reset();s.ticket=0;
        }
    }
    // Call under the verified scene submit gate; no wait and no state changes to the original lists.
    ID3D12CommandList* prepare(ID3D12CommandQueue* q,const LateTargets& target,const MatchedStageView& live,
        std::shared_ptr<const Surface> src,[[maybe_unused]] Vector3 feetDelta={},[[maybe_unused]] UINT frame=0){
        if(!q||!src||!retired||(pinnedQueue&&pinnedQueue.Get()!=q)||src->fence->GetCompletedValue()!=src->value||
           !targetsMatch(target,live.render.rect))return nullptr;
        const bool drawWater=waterMatch(target,live.render.rect)&&
            !(target.z->GetDesc().Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
        auto params=rasterParams(live,src->sampled,src->source,src->anchor);
        auto* selected=pso.Get();
#if defined(MCSTAGE_LIVE)
        std::optional<MotionParams> motion;
        if(src->streaming&&!equal3(feetDelta,{},.01))params.reset();
        if(!params&&src->streaming){motion=motionParams(live,src->sampled,src->source,src->anchor,feetDelta);selected=moving.Get();}
        if(!params&&!motion)return nullptr;
        MotionParams constants{};
        if(motion)constants=*motion;
        else {
            constants.base=*params;
            if(const auto clip=motionParams(live,src->sampled,src->source,src->anchor,feetDelta))
                constants.clipRows=clip->clipRows;
        }
        const auto feet=add3(src->anchor.pbzFeetCm,feetDelta);
        if(src->streaming&&previous&&previous->pose==src->poseIdentity&&frame!=previous->frame&&frame-previous->frame<=2){
            const auto step=sub3(previous->feet,feet);
            if(bounded3(step,60))if(const auto old=motionParams(previous->view,src->sampled,src->source,src->anchor,
                                                              add3(feetDelta,step),false))
                attachPrevious(constants,live,*old);
        }
#else
        if(!params)return nullptr;
#endif
        if(!selected)return nullptr;
        if(retired->GetCompletedValue()==UINT64_MAX)return nullptr;
        collect();
        Slot* slot=nullptr;
        for(auto& s:slots)if(!s.leased&&!s.ticket&&s.allocator&&s.list){slot=&s;break;}
        if(!slot)return nullptr;
        auto& s=*slot;
        const auto& r=live.render.rect;
        if(!makeCoverage(s,r.textureWidth,r.textureHeight))return nullptr;
        s.projected=false;
#if defined(MCSTAGE_LIVE)
        s.projected=motion.has_value();
#endif
        if(FAILED(s.allocator->Reset())||FAILED(s.list->Reset(s.allocator.Get(),selected)))return nullptr;
        for(size_t i=0;i<3;++i)s.resources[i]=target.abc[i];s.resources[3]=target.z;s.resources[4]=target.velocity;s.resources[5]=drawWater?target.water:nullptr;s.water=drawWater;
        s.id=src->source.request;
#if defined(MCSTAGE_FRAME_TRACE)
        const auto& audit=stage::frameaudit::trace();
        s.auditToken=audit.recording(frame)?audit.token():0;s.auditFrame=frame;
#endif
#if defined(MCSTAGE_LIVE)
        s.prior.reset();if(src->streaming)s.prior=PriorDraw{live,feet,src->poseIdentity,frame};
#endif
        s.source=std::move(src);
        auto srv=s.srv->GetCPUDescriptorHandleForHeapStart(),rtv=s.rtv->GetCPUDescriptorHandleForHeapStart();
        const auto dsv=s.dsv->GetCPUDescriptorHandleForHeapStart();
        const auto rtvStart=rtv;
        std::array<D3D12_RESOURCE_BARRIER,9> barriers{};
        UINT barrierCount=8;
#if defined(MCSTAGE_LIVE)
        const auto sourceState=motion?allShaders:D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
#else
        constexpr auto sourceState=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
#endif
        for(size_t i=0;i<3;++i){
            D3D12_SHADER_RESOURCE_VIEW_DESC a{};a.Format=formats[i];a.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
            a.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;a.Texture2D.MipLevels=1;
            device->CreateShaderResourceView(s.source->textures[i].Get(),&a,srv);
            srv.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            D3D12_RENDER_TARGET_VIEW_DESC b{};b.Format=rtvFormat[i];b.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
            device->CreateRenderTargetView(target.abc[i],&b,rtv);
            rtv.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            barriers[i]=transition(target.abc[i],target.colorState,D3D12_RESOURCE_STATE_RENDER_TARGET);
            barriers[i+3]=transition(s.source->textures[i].Get(),D3D12_RESOURCE_STATE_COMMON,sourceState);
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC depthInput{};depthInput.Format=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
        depthInput.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        depthInput.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;depthInput.Texture2D.MipLevels=1;
        device->CreateShaderResourceView(drawWater?target.z:nullptr,&depthInput,srv);
        srv.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        depthInput.Format=DXGI_FORMAT_R8_UNORM;device->CreateShaderResourceView(s.coverage.Get(),&depthInput,srv);
        D3D12_RENDER_TARGET_VIEW_DESC vr{};vr.Format=velocityFormat;vr.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
        device->CreateRenderTargetView(target.velocity,&vr,rtv);
        rtv.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        vr.Format=DXGI_FORMAT_R8_UNORM;device->CreateRenderTargetView(s.coverage.Get(),&vr,rtv);
        if(target.velocityState!=D3D12_RESOURCE_STATE_RENDER_TARGET)
            barriers[barrierCount++]=transition(target.velocity,target.velocityState,D3D12_RESOURCE_STATE_RENDER_TARGET);
        D3D12_DEPTH_STENCIL_VIEW_DESC z{};z.Format=dsvFormat;z.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;z.Flags=D3D12_DSV_FLAG_READ_ONLY_STENCIL;
        device->CreateDepthStencilView(target.z,&z,dsv);
        barriers[6]=transition(target.z,target.zPlane,D3D12_RESOURCE_STATE_DEPTH_WRITE,0);
        barriers[7]=transition(target.z,target.stencilPlane,D3D12_RESOURCE_STATE_DEPTH_READ,1);
        auto* list=s.list.Get();
#if defined(MCSTAGE_DEPTH_AUDIT) && defined(MCSTAGE_LIVE)
        const auto capture=counts_.submitted%48==24&&counts_.submitted<24+12*48;
        s.audit.active=false;
        if(capture&&s.audit.prepare(device.Get(),*s.source,target,motion?motion->base:*params,
                                    motion.has_value(),static_cast<UINT>(counts_.submitted))){
            s.audit.copy(list,s.source->textures[0].Get(),D3D12_RESOURCE_STATE_COMMON,0);
            s.audit.copy(list,s.source->textures[2].Get(),D3D12_RESOURCE_STATE_COMMON,1);
            s.audit.copy(list,target.z,target.zPlane,2);
        }
#endif
        list->ResourceBarrier(barrierCount,barriers.data());
        ID3D12DescriptorHeap* table[]={s.srv.Get()};list->SetDescriptorHeaps(1,table);
        list->SetGraphicsRootSignature(root.Get());list->SetGraphicsRootDescriptorTable(0,s.srv->GetGPUDescriptorHandleForHeapStart());
#if defined(MCSTAGE_LIVE)
        list->SetGraphicsRoot32BitConstants(1,sizeof(constants)/sizeof(uint32_t),&constants,0);
#else
        std::array<uint32_t,56> constants{};
        std::memcpy(constants.data(),&*params,sizeof(*params));
        list->SetGraphicsRoot32BitConstants(1,static_cast<UINT>(constants.size()),constants.data(),0);
#endif
        const D3D12_VIEWPORT vp{float(r.x),float(r.y),float(r.width),float(r.height),0,1};
        const D3D12_RECT clip{LONG(r.x),LONG(r.y),LONG(r.x+r.width),LONG(r.y+r.height)};
        list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&clip);
        if(drawWater){constexpr float zero[4]{};list->ClearRenderTargetView(rtv,zero,0,nullptr);}
        list->OMSetRenderTargets(5,&rtvStart,TRUE,&dsv);
#if defined(MCSTAGE_LIVE)
        list->IASetPrimitiveTopology(motion?D3D_PRIMITIVE_TOPOLOGY_POINTLIST:D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
#else
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
#endif
        list->BeginQuery(s.visibility.Get(),D3D12_QUERY_TYPE_OCCLUSION,0);
#if defined(MCSTAGE_LIVE)
        list->DrawInstanced(motion?((r.width+3)/4)*((r.height+1)/2):3,1,0,0);
#else
        list->DrawInstanced(3,1,0,0);
#endif
        list->EndQuery(s.visibility.Get(),D3D12_QUERY_TYPE_OCCLUSION,0);
        list->ResolveQueryData(s.visibility.Get(),D3D12_QUERY_TYPE_OCCLUSION,0,1,s.readback.Get(),0);
        if(drawWater){
            D3D12_CPU_DESCRIPTOR_HANDLE alt{dsv.ptr+device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV)};
            device->CreateDepthStencilView(target.water,&z,alt);
            std::array<D3D12_RESOURCE_BARRIER,4> waterBarriers{};UINT count=0;
            waterBarriers[count++]=transition(target.z,D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,0);
            waterBarriers[count++]=transition(s.coverage.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            if(target.waterDepth!=D3D12_RESOURCE_STATE_DEPTH_WRITE)
                waterBarriers[count++]=transition(target.water,target.waterDepth,D3D12_RESOURCE_STATE_DEPTH_WRITE,0);
            if(target.waterStencil!=D3D12_RESOURCE_STATE_DEPTH_READ)
                waterBarriers[count++]=transition(target.water,target.waterStencil,D3D12_RESOURCE_STATE_DEPTH_READ,1);
            if(count)list->ResourceBarrier(count,waterBarriers.data());
            list->OMSetRenderTargets(0,nullptr,FALSE,&alt);
            list->SetPipelineState(waterPso.Get());
            list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            list->DrawInstanced(3,1,0,0);
            for(UINT i=0;i<count;++i)std::swap(waterBarriers[i].Transition.StateBefore,waterBarriers[i].Transition.StateAfter);
            if(count)list->ResourceBarrier(count,waterBarriers.data());
        }
        for(UINT i=0;i<barrierCount;++i)std::swap(barriers[i].Transition.StateBefore,barriers[i].Transition.StateAfter);
        list->ResourceBarrier(barrierCount,barriers.data());
#if defined(MCSTAGE_DEPTH_AUDIT)
        s.audit.copy(list,target.z,target.zPlane,3);
#endif
        if(FAILED(list->Close())){s.resources={};s.source.reset();s.list.Reset();return nullptr;}
        s.leased=true;pinnedQueue=q;return list;
    }
    void submitted(ID3D12CommandQueue* q,ID3D12CommandList* list){
        if(q!=pinnedQueue.Get()||!list)return;
        for(auto& s:slots)if(s.leased&&static_cast<ID3D12CommandList*>(s.list.Get())==list){
            ++counts_.submitted;if(s.water)++counts_.water;if(s.projected)++counts_.projected;
#if defined(MCSTAGE_LIVE)
            previous=s.prior;
#endif
            const auto f=++fenceValue;
            if(SUCCEEDED(q->Signal(retired.Get(),f))){s.ticket=f;s.leased=false;}
            else{
                ++counts_.failedSignal;
#if defined(MCSTAGE_FRAME_TRACE)
                stage::frameaudit::trace().gpu(s.auditToken,s.auditFrame,false,true,0,false,false);
#endif
            }
            return; // A failed Signal keeps the slot pinned; never reuse it speculatively.
        }
    }
};
} // namespace stage::surface
