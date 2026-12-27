#pragma once

// Compile-only diagnostic switch. A bounded, asynchronous comparison of the
// exact source textures and depth plane used by one real draw. No host writes.
namespace stage::surface {
struct DepthAudit {
    static constexpr size_t size=4;
    ComPtr<ID3D12Resource> data;
    std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT,size> layout{};
    std::array<UINT,size> stride{};
    RasterParams params{};
    Id id{};
    bool active{},projected{};
    UINT frame{};
    UINT64 bytes{};

    bool prepare(ID3D12Device* device,const Surface& source,const LateTargets& target,
                 const RasterParams& p,bool moving,UINT sequence){
        active=false;
        const std::array desc{source.textures[0]->GetDesc(),source.textures[2]->GetDesc(),target.z->GetDesc(),target.z->GetDesc()};
        UINT64 end=0;
        for(size_t i=0;i<size;++i){
            const auto base=(end+511)&~UINT64{511};
            UINT64 row=0,total=0;UINT rows=0;
            device->GetCopyableFootprints(&desc[i],0,1,base,&layout[i],&rows,&row,&total);
            if(!total||!desc[i].Width||rows!=desc[i].Height||row%desc[i].Width)return false;
            stride[i]=static_cast<UINT>(row/desc[i].Width);
            if((i<2&&stride[i]!=4)||(i>=2&&stride[i]!=4&&stride[i]!=8))return false;
            end=layout[i].Offset+UINT64(layout[i].Footprint.RowPitch)*rows;
        }
        if(!end||end>128u*1024u*1024u)return false;
        if(!data||bytes<end){
            D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
            heap.CreationNodeMask=heap.VisibleNodeMask=1;
            D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            d.Width=end;d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_COPY_DEST,
                 nullptr,IID_PPV_ARGS(data.ReleaseAndGetAddressOf()))))return false;
            bytes=end;
        }
        params=p;id=source.source.request;projected=moving;frame=sequence;active=true;
        return true;
    }
    void copy(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
              D3D12_RESOURCE_STATES from,size_t slot) const {
        if(!active)return;
        D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={resource,0,from,D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=data.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint=layout[slot];
        D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=resource;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
        list->ResourceBarrier(1,&b);
    }
    void report(uint64_t query){
        if(!active)return;
        active=false;
        D3D12_RANGE read{0,static_cast<SIZE_T>(bytes)};void* raw{};
        if(FAILED(data->Map(0,&read,&raw))||!raw)return;
        const auto at=[&](size_t i,int x,int y)->const unsigned char*{
            const auto& l=layout[i];
            if(x<0||y<0||static_cast<UINT>(x)>=l.Footprint.Width||static_cast<UINT>(y)>=l.Footprint.Height)return nullptr;
            return static_cast<const unsigned char*>(raw)+l.Offset+UINT64(y)*l.Footprint.RowPitch+UINT64(x)*stride[i];
        };
        const auto value=[&](size_t i,int x,int y){
            float v{};if(const auto* b=at(i,x,y))std::memcpy(&v,b,sizeof(v));return v;
        };
        const int left=static_cast<int>(params.rect[0]),top=static_cast<int>(params.rect[1]);
        const int w=static_cast<int>(params.rect[2]),h=static_cast<int>(params.rect[3]);
        if(w>0&&h>0){
            for(int band=0;band<4;++band){
                UINT covered{},behind{},changed{},match{};
                int lx=w,ly=h,hx=-1,hy=-1;
                for(int y=h*band/4;y<h*(band+1)/4;y+=4)for(int x=0;x<w;x+=4){
                    const int sx=projected?x:static_cast<int>(float(x)+.5f-params.jitter[0]);
                    const int sy=h-1-(projected?y:static_cast<int>(float(y)+.5f-params.jitter[1]));
                    const auto* rgba=at(0,sx,sy);const float z=value(1,sx,sy);
                    const auto before=value(2,left+x,top+y),after=value(3,left+x,top+y);
                    if(std::abs(after-before)>1e-6f)++changed;
                    if(!rgba||rgba[3]<23||!(z>0&&z<1))continue;
                    ++covered;lx=(std::min)(lx,x);ly=(std::min)(ly,y);hx=(std::max)(hx,x);hy=(std::max)(hy,y);
                    if(projected)continue;
                    const auto& d=params.depth;
                    const auto dz=reverseZ(z,d[0],d[1],d[2],d[3]);
                    if(!(dz>0&&dz<1))continue;
                    if(dz+1e-6<before)++behind;
                    if(std::abs(dz-after)<1e-6)++match;
                }
                RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageDepthAudit] frame={} view={} surface={} projected={} band={} src={} blocked={} zChanged={} zMatch={} bounds={},{}--{},{} query={}\n"),
                    frame,id.view,id.surface,projected,band,covered,behind,changed,match,lx,ly,hx,hy,query);
            }
        }
        const D3D12_RANGE written{0,0};data->Unmap(0,&written);
    }
};
}
