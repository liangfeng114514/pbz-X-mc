#pragma once
#include <Windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include "StageIpc.hpp"

namespace stage {
using Microsoft::WRL::ComPtr;
class GpuStage {
public:
    bool initialize(ID3D12Device* dev, DXGI_FORMAT dest) {
        if (pipeline && format==dest) return true;
        if (!texture && !createTexture(dev)) return false;
        // Compiler blobs use this DLL's vtables. Keep the module loaded for their lifetime.
        static const HMODULE c=LoadLibraryExW(L"d3dcompiler_47.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        const HMODULE d=GetModuleHandleW(L"d3d12.dll");
        const auto compile=c?reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(c,"D3DCompile")):nullptr;
        const auto serialize=d?reinterpret_cast<decltype(&D3D12SerializeRootSignature)>(GetProcAddress(d,"D3D12SerializeRootSignature")):nullptr;
        if (!compile || !serialize) return false;
        static constexpr char hlsl[]=R"(
Texture2D<float4> frame : register(t0);
SamplerState sampleFrame : register(s0);
struct VOut {float4 pos : SV_Position; float2 uv : TEXCOORD0;};
VOut vs(uint v : SV_VertexID) {
    float2 p=float2((v<<1)&2,v&2);
    VOut o; o.pos=float4(p*float2(2,-2)+float2(-1,1),0,1);
    o.uv=float2(p.x,1-p.y); // OpenGL readback starts at the bottom edge.
    return o;
}
float4 ps(VOut i) : SV_Target { return frame.Sample(sampleFrame,i.uv); }
)";
        ComPtr<ID3DBlob> vs,ps,blob;
        auto vsHr=compile(hlsl,sizeof(hlsl)-1,"MCStageBridge",nullptr,nullptr,"vs","vs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,vs.GetAddressOf(),nullptr);
        auto psHr=compile(hlsl,sizeof(hlsl)-1,"MCStageBridge",nullptr,nullptr,"ps","ps_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,ps.GetAddressOf(),nullptr);
        if (FAILED(vsHr)||FAILED(psHr)) return false;
        D3D12_DESCRIPTOR_RANGE range{};
        range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV; range.NumDescriptors=1;
        range.OffsetInDescriptorsFromTableStart=D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
        D3D12_ROOT_PARAMETER srv{};
        srv.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        srv.DescriptorTable={1,&range}; srv.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC samp{};
        samp.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        samp.AddressU=samp.AddressV=samp.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samp.MaxAnisotropy=1; samp.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        samp.BorderColor=D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
        samp.MaxLOD=D3D12_FLOAT32_MAX; samp.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC sig{1,&srv,1,&samp,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        if (FAILED(serialize(&sig,D3D_ROOT_SIGNATURE_VERSION_1,blob.GetAddressOf(),nullptr)) ||
            FAILED(dev->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(root.ReleaseAndGetAddressOf())))) return false;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};
        p.pRootSignature=root.Get();
        p.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; p.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        p.SampleMask=~0u;
        p.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        p.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        p.RasterizerState.DepthClipEnable=TRUE;
        p.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
        p.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        p.DepthStencilState.StencilReadMask=D3D12_DEFAULT_STENCIL_READ_MASK;
        p.DepthStencilState.StencilWriteMask=D3D12_DEFAULT_STENCIL_WRITE_MASK;
        const D3D12_DEPTH_STENCILOP_DESC stencil{D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_COMPARISON_FUNC_ALWAYS};
        p.DepthStencilState.FrontFace=p.DepthStencilState.BackFace=stencil;
        auto& blend=p.BlendState.RenderTarget[0];
        blend.BlendEnable=TRUE;
        blend.SrcBlend=D3D12_BLEND_ONE; blend.DestBlend=D3D12_BLEND_INV_SRC_ALPHA; blend.BlendOp=D3D12_BLEND_OP_ADD;
        blend.SrcBlendAlpha=D3D12_BLEND_ONE; blend.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA; blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        blend.LogicOp=D3D12_LOGIC_OP_NOOP;
        blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_RED|D3D12_COLOR_WRITE_ENABLE_GREEN|D3D12_COLOR_WRITE_ENABLE_BLUE;
        p.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        p.NumRenderTargets=1; p.RTVFormats[0]=dest; p.SampleDesc={1,0};
        if (FAILED(dev->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(pipeline.ReleaseAndGetAddressOf())))) return false;
        format=dest;
        return true;
    }

    // Caller only calls with a retired fence, so this upload heap and descriptors are no longer in use.
    void draw(ID3D12GraphicsCommandList* cmd, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
              unsigned dstW, unsigned dstH, const std::byte* source, uint64_t seq) {
        if (uploadedSeq!=seq || !uploadedValid) {
            for(unsigned y=0;y<height;++y) std::memcpy(mapped+foot.Offset+size_t(y)*foot.Footprint.RowPitch,source+size_t(y)*stride,stride);
            auto b=barrier(texture.Get(),uploadedValid?D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_DEST);
            if (uploadedValid) cmd->ResourceBarrier(1,&b);
            D3D12_TEXTURE_COPY_LOCATION target{};
            target.pResource=texture.Get(); target.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            D3D12_TEXTURE_COPY_LOCATION from{};
            from.pResource=upload.Get(); from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; from.PlacedFootprint=foot;
            cmd->CopyTextureRegion(&target,0,0,0,&from,nullptr);
            b=barrier(texture.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            cmd->ResourceBarrier(1,&b);
            uploadedSeq=seq; uploadedValid=true;
        }
        const float scale=std::min(float(dstW)/width,float(dstH)/height);
        const float w=width*scale,h=height*scale;
        const D3D12_VIEWPORT viewport{(dstW-w)*0.5f,(dstH-h)*0.5f,w,h,0.f,1.f};
        const D3D12_RECT scissor{0,0,LONG(dstW),LONG(dstH)};
        cmd->SetPipelineState(pipeline.Get());
        cmd->SetGraphicsRootSignature(root.Get());
        ID3D12DescriptorHeap* heaps[]{srvHeap.Get()};
        cmd->SetDescriptorHeaps(1,heaps);
        cmd->SetGraphicsRootDescriptorTable(0,srvHeap->GetGPUDescriptorHandleForHeapStart());
        cmd->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        cmd->RSSetViewports(1,&viewport); cmd->RSSetScissorRects(1,&scissor);
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmd->DrawInstanced(3,1,0,0);
    }
private:
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pipeline;
    ComPtr<ID3D12Resource> texture,upload;
    ComPtr<ID3D12DescriptorHeap> srvHeap;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT foot{};
    std::byte* mapped{};
    uint64_t uploadedSeq{};
    bool uploadedValid{};
    static D3D12_RESOURCE_BARRIER barrier(ID3D12Resource* resource,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to) {
        D3D12_RESOURCE_BARRIER b{};
        b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
        return b;
    }
    bool createTexture(ID3D12Device* dev) {
        D3D12_HEAP_PROPERTIES mem{};
        mem.Type=D3D12_HEAP_TYPE_DEFAULT; mem.CreationNodeMask=mem.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC td{};
        td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; td.Width=width; td.Height=height;
        td.DepthOrArraySize=td.MipLevels=1; td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc={1,0}; td.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
        if(FAILED(dev->CreateCommittedResource(&mem,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(texture.ReleaseAndGetAddressOf())))) return false;
        UINT64 total{};
        dev->GetCopyableFootprints(&td,0,1,0,&foot,nullptr,nullptr,&total);
        mem.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC buf{};
        buf.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buf.Width=total; buf.Height=1;
        buf.DepthOrArraySize=buf.MipLevels=1; buf.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; buf.SampleDesc={1,0};
        if(FAILED(dev->CreateCommittedResource(&mem,D3D12_HEAP_FLAG_NONE,&buf,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(upload.ReleaseAndGetAddressOf())))) return false;
        D3D12_RANGE noRead{0,0};
        if(FAILED(upload->Map(0,&noRead,reinterpret_cast<void**>(&mapped)))) return false;
        D3D12_DESCRIPTOR_HEAP_DESC h{};
        h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; h.NumDescriptors=1; h.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if(FAILED(dev->CreateDescriptorHeap(&h,IID_PPV_ARGS(srvHeap.ReleaseAndGetAddressOf())))) return false;
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format=td.Format; view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Texture2D.MipLevels=1;
        dev->CreateShaderResourceView(texture.Get(),&view,srvHeap->GetCPUDescriptorHandleForHeapStart());
        return true;
    }
};
}
