#pragma once
#include "CameraMailbox.hpp"
#include "StageIpc.hpp"
#if defined(MCSTAGE_LIVE)
#include "StageLiveProtocol.hpp"
#include "StageVisibility.hpp"
#endif
#include <DynamicOutput/DynamicOutput.hpp>
#include <d3d12.h>
#include <wrl/client.h>
#include <atomic>
#include <fstream>
#include <filesystem>
#include <memory>

namespace stage::surface {
using namespace stage::view;
using Microsoft::WRL::ComPtr;
constexpr std::array<DXGI_FORMAT,3> formats{DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R32_FLOAT};
struct Surface {
    StageCamera source;
    MatchedStageView sampled;
    AnchorPair anchor;
    uint64_t stamp{};
    std::array<ComPtr<ID3D12Resource>,3> textures;
    ComPtr<ID3D12Fence> fence;
    uint64_t value{1};
    bool streaming{};
#if defined(MCSTAGE_LIVE)
    live::PoseIdentity poseIdentity{};
#endif
#if defined(MCSTAGE_FRAME_TRACE)
    int auditSlot{-1};
    uint64_t auditAcceptedAt{};
#endif
};

class Inbox {
    struct Sent { StageCamera source; MatchedStageView sampled; AnchorPair anchor;uint64_t stamp{};
#if defined(MCSTAGE_LIVE)
        live::PoseIdentity poseIdentity{};
#endif
    };
    // The worker is the sole writer; snapshots are immutable before going to the render side.
    std::atomic<ID3D12Device*> device{nullptr};
    std::atomic<std::shared_ptr<const Surface>> ready;
    std::array<Sent,32> recent{};
    size_t next{};
    uint64_t session{};
    bool probed{},accepted{};
    std::wstring prefix,ack;
    std::optional<Packet> input;
    std::array<ComPtr<ID3D12Resource>,3> textures;
    ComPtr<ID3D12Fence> fence;

#if defined(MCSTAGE_LIVE)
    struct SharedSlot {
        std::wstring prefix,ack,free;
        std::array<ComPtr<ID3D12Resource>,3> textures;
        ComPtr<ID3D12Fence> fence;
        std::weak_ptr<const Surface> inFlight;
        uint64_t lastEven{},pendingOdd{},advertised{};
    };
    std::array<SharedSlot,live::count> slots;
    std::wstring slotNonce;
    bool stream{};
    uint64_t newestView{},acceptedFrames{};
#endif
    template<class T> bool open(const std::wstring& name,ComPtr<T>& result) {
        auto* d=device.load(std::memory_order_acquire);if(!d)return false;
        HANDLE handle{};
        if(FAILED(d->OpenSharedHandleByName(name.c_str(),GENERIC_ALL,&handle)))return false;
        const auto hr=d->OpenSharedHandle(handle,IID_PPV_ARGS(result.ReleaseAndGetAddressOf()));
        CloseHandle(handle);
        return SUCCEEDED(hr);
    }
    static std::string bytes(const std::wstring& path,size_t bound){
        std::ifstream file{std::filesystem::path(path),std::ios::binary};
        if(!file)return {};
        std::string out(bound+1,'\0');file.read(out.data(),static_cast<std::streamsize>(out.size()));
        const auto n=file.gcount();if(file.bad()||!file.eof()||n<=0||static_cast<size_t>(n)>bound)return {};
        out.resize(static_cast<size_t>(n));return out;
    }
    static bool token(std::string_view s) {
        if(s.size()!=32)return false;
        for(char c:s)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;
        return true;
    }
    static bool compatible(ID3D12Resource* r,DXGI_FORMAT fmt,Id id){
        if(!r)return false;
        const auto d=r->GetDesc();
        return d.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D&&d.Width==id.width&&d.Height==id.height&&
            d.DepthOrArraySize==1&&d.MipLevels==1&&d.Format==fmt&&d.SampleDesc.Count==1&&d.SampleDesc.Quality==0&&
            (d.Flags&D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS)&&(d.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)&&
            !(d.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
    }

#if defined(MCSTAGE_LIVE)
    static std::optional<Packet> packet(const std::wstring& path){
        const auto raw=bytes(path,wireSize);
        if(raw.size()!=wireSize)return {};
        Wire encoded{};for(size_t i=0;i<wireSize;++i)encoded[i]=static_cast<uint8_t>(raw[i]);
        return decode(encoded);
    }
    static bool advertise(const std::wstring& path,uint64_t n){
        const auto tmp=path+L".tmp";
        const auto data=std::to_string(n);
        HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE)return false;
        DWORD got{};const auto ok=WriteFile(h,data.data(),static_cast<DWORD>(data.size()),&got,nullptr)&&got==data.size();
        CloseHandle(h);
        if(ok&&MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING))return true;
        DeleteFileW(tmp.c_str());return false;
    }
    void streamSent(uint64_t now){
        const auto last=current();
        if(last&&!live::fresh(now,last->stamp))ready.store({},std::memory_order_release);
        // `last` keeps the removed ready image alive for this call only; scan returns it on a later camera event.
        for(auto& slot:slots){
            if(slot.pendingOdd){
                if(!live::returnable(slot.fence->GetCompletedValue(),slot.pendingOdd,!slot.inFlight.expired()))continue;
                if(FAILED(slot.fence->Signal(slot.pendingOdd+1)))continue;
                slot.lastEven=slot.pendingOdd+1;slot.pendingOdd=0;slot.inFlight.reset();
            }
            if(slot.lastEven!=slot.advertised){
                if(!advertise(slot.free,slot.lastEven))continue;
                slot.advertised=slot.lastEven;
            }
            const auto p=packet(slot.ack);
            if(!p||p->kind!=Kind::rendered||p->frame!=p->ready||p->id.width>3840||p->id.height>2160||
                 !live::offered(slot.lastEven,p->ready))continue;
            if(!slot.fence&&!open(slot.prefix+L"F",slot.fence))continue;
            if(!live::completed(slot.fence->GetCompletedValue(),p->ready))continue;
            // If the view aged out before the renderer received it, retire without reading the textures.
            slot.pendingOdd=p->ready;
            if(p->id.session!=session||p->id.view<=newestView)continue;
            const Sent* s=nullptr;
            for(const auto& v:recent)if(v.source.request==p->id&&live::fresh(now,v.stamp)){s=&v;break;}
            if(!s)continue;
            bool ok=true;
            for(size_t i=0;i<slot.textures.size();++i){
                if(!slot.textures[i]&&!open(slot.prefix+std::to_wstring(i),slot.textures[i])){ok=false;break;}
                if(!compatible(slot.textures[i].Get(),formats[i],p->id)){ok=false;break;}
            }
            if(!ok)continue;
            auto out=std::make_shared<Surface>(Surface{s->source,s->sampled,s->anchor,s->stamp,slot.textures,slot.fence,p->ready,true,s->poseIdentity});
#if defined(MCSTAGE_FRAME_TRACE)
            out->auditSlot=static_cast<int>(&slot-slots.data());
            out->auditAcceptedAt=now;
#endif
            slot.inFlight=out;newestView=p->id.view;
            ready.store(std::move(out),std::memory_order_release);
            if(++acceptedFrames==1||acceptedFrames%120==0)
                RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageLive] shared surfaces accepted={} view={} fence={}\n"),acceptedFrames,newestView,p->ready);
        }
    }
#endif
public:
    void attach(ID3D12Device* d) {device.store(d,std::memory_order_release);}
    void reset(){
        ready.store({},std::memory_order_release);recent={};next=0;session=0;probed=accepted=false;input.reset();
        for(auto& t:textures)t.Reset();fence.Reset();prefix.clear();ack.clear();
#if defined(MCSTAGE_LIVE)
        // Keep the imported shared slots and their alternating fence/ACK timeline across
        // F6 sessions of the same host token. Re-zeroing lastEven/pendingOdd made every
        // re-armed session reject the still-monotonic Java side (offered(expected,message)).
        for(auto& slot:slots)slot.inFlight.reset();
        stream=false;newestView=acceptedFrames=0;
#endif
    }
    std::shared_ptr<const Surface> current() const {return ready.load(std::memory_order_acquire);}
    void sent(const StageCamera& camera,const MatchedStageView& sampled,const AnchorPair& a,uint64_t stamp,uint64_t now
#if defined(MCSTAGE_LIVE)
        ,live::PoseIdentity poseIdentity
#endif
        ) {
        if(camera.request.session!=session){reset();session=camera.request.session;}
        if(accepted)return;
        if(!probed){
            probed=true;
            const auto config=stage::localFile((L"surface-host-"+std::to_wstring(GetCurrentProcessId())+L".txt").c_str());
            const auto s=bytes(config,38);
            if(s.size()!=38||!token(std::string_view(s).substr(6)))return;
#if defined(MCSTAGE_LIVE)
            if(s.starts_with("MCSP2 ")&&s.back()=='0'){
                std::wstring original(s.begin()+6,s.end());
                if(original!=slotNonce){
                    slots={};
                    slotNonce=original;
                }
                stream=true;
                std::wstring nonce=original;
                for(unsigned i=0;i<slots.size();++i){
                    nonce.back()=wchar_t(L'0'+i);
                    const auto suffix=L"surface-"+nonce;
                    slots[i].prefix=L"Local\\MCStageSteve-"+nonce+L"-";
                    slots[i].ack=stage::localFile((suffix+L".ack").c_str());
                    slots[i].free=stage::localFile((suffix+L".free").c_str());
                }
            }
#endif
            if(!s.starts_with("MCSP1 ")
#if defined(MCSTAGE_LIVE)
                &&!stream
#endif
              )return;
            const std::wstring nonce(s.begin()+6,s.end());
            prefix=L"Local\\MCStageSteve-"+nonce+L"-";
            ack=stage::localFile((L"surface-"+nonce+L".ack").c_str());
        }
        if(prefix.empty()||ack.empty())return;
        recent[next++%recent.size()]={camera,sampled,a,stamp
#if defined(MCSTAGE_LIVE)
            ,poseIdentity
#endif
        };
#if defined(MCSTAGE_LIVE)
        if(stream){streamSent(now);return;}
#endif
        if(!input){
            const auto raw=bytes(ack,wireSize);
            if(raw.size()!=wireSize)return;
            Wire encoded{};for(size_t i=0;i<wireSize;++i)encoded[i]=static_cast<uint8_t>(raw[i]);
            const auto got=decode(encoded);
            if(!got||got->kind!=Kind::rendered||got->id.session!=session||got->frame!=1||got->ready!=1||
                got->id.width>3840||got->id.height>2160){accepted=true;return;}
            input=got;
        }
        if(!fence&& !open(prefix+L"F",fence))return;
        auto value=fence->GetCompletedValue();
        if(value==0)return;
        if(value!=1){accepted=true;return;}
        for(size_t i=0;i<textures.size();++i){
            if(!textures[i]&&!open(prefix+std::to_wstring(i),textures[i]))return;
            if(!compatible(textures[i].Get(),formats[i],input->id)){accepted=true;return;}
        }
        for(const auto& s:recent){
            if(s.source.request!=input->id||now<s.stamp||now-s.stamp>=maxCameraAgeMs)continue;
            // Consume the exact published camera snapshot, not the newest camera in the inbox.
            auto out=std::make_shared<Surface>(Surface{s.source,s.sampled,s.anchor,s.stamp,textures,fence});
            ready.store(out,std::memory_order_release);accepted=true;
            const auto& id=input->id;
            RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageSurface] PBZ D3D12 validated three shared textures session={} view={} surface={} {}x{} fence=1 (read-only)\n"),
                id.session,id.view,id.surface,id.width,id.height);
            return;
        }
    }
};
inline Inbox& inbox(){static auto* s=new Inbox;return *s;}
} // namespace stage::surface
