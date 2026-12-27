#pragma once

// Optional F5+F6 local audit. Read a small rectangle of the *physical* guest
// swap-chain backbuffer on the queue supplied to its creation. Includes the
// display-only pulses observed under PBZ's confirmed native DLSSG mode.
namespace stage::surface {
class PresentAudit {
    using MicrosoftCom=Microsoft::WRL::ComPtr<ID3D12Resource>;
    static constexpr UINT x=730,y=505,w=360,h=260,pitch=1536;
    MicrosoftCom buffer, pending;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    UINT64 ticket{};
    UINT kind{},newEpoch{},nextReal{},nextExtra{};
    DXGI_FORMAT fmt{};
    bool invalid{};
    bool initialize(ID3D12CommandQueue* queue){
        if(buffer&&list&&fence&&allocator)return true;
        ComPtr<ID3D12Device> device;
        if(FAILED(queue->GetDevice(IID_PPV_ARGS(device.GetAddressOf()))))return false;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;heap.CreationNodeMask=heap.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=pitch*h;
        d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        return SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_COPY_DEST,
                     nullptr,IID_PPV_ARGS(buffer.ReleaseAndGetAddressOf())))&&
            SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(allocator.ReleaseAndGetAddressOf())))&&
            SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(list.ReleaseAndGetAddressOf())))&&
            SUCCEEDED(list->Close())&&SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(fence.ReleaseAndGetAddressOf())));
    }
public:
    void collect(bool wait=false){
        if(!pending||!fence||invalid)return;
        if(wait&&fence->GetCompletedValue()<ticket){
            const auto event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
            if(event){if(SUCCEEDED(fence->SetEventOnCompletion(ticket,event)))WaitForSingleObject(event,800);CloseHandle(event);}
        }
        const auto done=fence->GetCompletedValue();
        if(done<ticket)return;
        if(done==UINT64_MAX){invalid=true;pending.Reset();return;}
        D3D12_RANGE read{0,pitch*h};void* data{};
        if(SUCCEEDED(buffer->Map(0,&read,&data))&&data){
            UINT warm=0;const auto raw=static_cast<const unsigned char*>(data);
            for(UINT j=0;j<h;j+=4)for(UINT i=0;i<w;i+=4){
                const auto* p=raw+size_t(j)*pitch+size_t(i)*4;
                int r=p[0],g=p[1],b=p[2];
                if(fmt==DXGI_FORMAT_B8G8R8A8_UNORM)std::swap(r,b);
                if(fmt==DXGI_FORMAT_R10G10B10A2_UNORM){uint32_t packed;std::memcpy(&packed,p,4);r=(packed&1023)/4;g=((packed>>10)&1023)/4;b=((packed>>20)&1023)/4;}
                warm+=r>85&&r>g+26&&g>b+10;
            }
            const D3D12_RANGE written{0,0};buffer->Unmap(0,&written);
            RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageFrameGen] swapchainSample kind={} warmHead={} format={}\n"),kind,warm,static_cast<UINT>(fmt));
        }
        pending.Reset();
    }
    void sample(IDXGISwapChain* swap,ID3D12CommandQueue* queue,UINT epoch,UINT type){
        collect();
        if(!type||!epoch||invalid)return;
        if(newEpoch!=epoch){newEpoch=epoch;nextReal=nextExtra=0;}
        auto& number=type==2?nextExtra:nextReal;
        const auto packet=++number;
        if(packet<25||packet>=25+40*14||(packet-25)%40||pending)return;
        if(!queue||queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT||!initialize(queue))return;
        ComPtr<IDXGISwapChain3> sc;MicrosoftCom back;
        if(FAILED(swap->QueryInterface(IID_PPV_ARGS(sc.GetAddressOf())))||
           FAILED(swap->GetBuffer(sc->GetCurrentBackBufferIndex(),IID_PPV_ARGS(back.GetAddressOf()))))return;
        const auto d=back->GetDesc();
        if(d.Width!=2560||d.Height!=1440||d.SampleDesc.Count!=1||
          (d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM&&d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM&&d.Format!=DXGI_FORMAT_R10G10B10A2_UNORM))return;
        if(FAILED(allocator->Reset())||FAILED(list->Reset(allocator.Get(),nullptr))){invalid=true;return;}
        D3D12_RESOURCE_BARRIER transition{};transition.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        transition.Transition={back.Get(),0,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1,&transition);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=buffer.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint.Footprint={d.Format,w,h,1,pitch};
        D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=back.Get();src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        const D3D12_BOX box{x,y,0,x+w,y+h,1};list->CopyTextureRegion(&dst,0,0,0,&src,&box);
        std::swap(transition.Transition.StateBefore,transition.Transition.StateAfter);list->ResourceBarrier(1,&transition);
        if(FAILED(list->Close())){invalid=true;return;}
        ID3D12CommandList* cmds[]{list.Get()};queue->ExecuteCommandLists(1,cmds);
        pending=std::move(back);kind=type;fmt=d.Format;
        if(FAILED(queue->Signal(fence.Get(),++ticket))){invalid=true;pending.Reset();}
    }
};
}
