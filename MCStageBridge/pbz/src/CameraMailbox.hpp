#pragma once
#include "ValidatedOpticalPose.hpp"
#include <string_view>
#include <sstream>
#include <locale>

namespace stage::view {
constexpr size_t mailboxPrefix=16;
constexpr uint32_t mailboxMagic=0x31424d43; // CMB1
constexpr uint64_t maxCameraAgeMs=120;
using MailboxWire=std::array<uint8_t,mailboxPrefix+cameraSize>;
static_assert(mailboxPrefix+cameraSize==184);
constexpr MailboxWire mailboxMessage(uint64_t unixMs,const CameraWire& packet){
    MailboxWire bytes{};
    for(size_t i=0;i<4;++i)bytes[i]=uint8_t(mailboxMagic>>(8*i));
    for(size_t i=0;i<8;++i)bytes[8+i]=uint8_t(unixMs>>(8*i));
    for(size_t i=0;i<packet.size();++i)bytes[mailboxPrefix+i]=packet[i];
    return bytes;
}

// A one-shot stationary anchor for the diagnostics, not a default player/world pose.
inline std::optional<AnchorPair> readCameraAnchors(std::string_view contents){
    std::istringstream in{std::string(contents)}; in.imbue(std::locale::classic());
    std::string version;AnchorPair a{};
    if(!(in>>version)||version!="MCStageAnchor1")return {};
    for(auto& x:a.pbzFeetCm)if(!(in>>x))return {};
    for(auto& x:a.mcFeetBlocks)if(!(in>>x))return {};
    if(!(in>>a.pbzForward[0]>>a.pbzForward[1]>>a.mcForward[0]>>a.mcForward[2]>>a.cmPerBlock))return {};
    std::string extra;
    return !in.bad()&&!(in>>extra)&&in.eof()&&validAnchor(a)?std::optional{a}:std::nullopt;
}

// Per diagnostic session, view IDs are monotonic. Resize includes a moving rect
// or backing change even if the active width and height happen to stay the same.
class CameraSequencer {
    uint64_t session{},nextView{},surface{};
    RenderRect last{};
public:
    void start(uint64_t id){session=id;nextView=surface=0;last={};}
    std::optional<StageCamera> make(const MatchedStageView& v,const AnchorPair& a){
        const auto rect=v.render.rect;
        constexpr uint64_t serialMax=0x7fffffffffffffffULL;
        if(!validRect(rect)||!validAnchor(a)||!session||nextView>=serialMax||surface>=serialMax)return {};
        const bool newRect=rect.x!=last.x||rect.y!=last.y||rect.width!=last.width||rect.height!=last.height||
            rect.textureWidth!=last.textureWidth||rect.textureHeight!=last.textureHeight;
        const auto gen=surface+uint64_t(newRect);
        const auto& projection=v.render.stableViewToClip;
        const double denominator=1.-projection[2][2];
        const double nearBlocks=projection[2][3]/denominator/a.cmPerBlock;
        const auto result=makeStageCamera({session,nextView+1,gen,rect.width,rect.height},a,v.optical,projection,nearBlocks,128.);
        if(result){++nextView;surface=gen;last=rect;}
        return result;
    }
};
} // namespace stage::view
