#if defined(MCSTAGE_VIEW_CONTRACT_TEST)
#include "StageCameraPacket.hpp"
namespace {
using namespace stage::view;
constexpr Id id{0x0102030405060708ULL,7,3,1024,576};
constexpr Matrix gl{{{1.125,0,.125,0},{0,2,-.25,0},{0,0,-1.125,-.5},{0,0,-1,0}}};
constexpr StageCamera c{id,{1.25,72.,-4.5},{45.f,-22.5f,4.f},gl};
constexpr auto packet=encodeCamera(c);
static_assert(packet);
constexpr uint32_t word(const CameraWire& b,size_t at) {
    return uint32_t(b[at]) | uint32_t(b[at+1])<<8 | uint32_t(b[at+2])<<16 | uint32_t(b[at+3])<<24;
}
static_assert(word(*packet,0)==magic && word(*packet,56)==cameraMagic && word(*packet,60)==0);
static_assert(word(*packet,88)==std::bit_cast<uint32_t>(45.f) && word(*packet,100)==0);
static_assert(word(*packet,104+4*8)==std::bit_cast<uint32_t>(.125f));
static_assert(word(*packet,104+4*9)==std::bit_cast<uint32_t>(-.25f));
static_assert(word(*packet,104+4*11)==std::bit_cast<uint32_t>(-1.f));
static_assert(word(*packet,104+4*14)==std::bit_cast<uint32_t>(-.5f));
constexpr bool rejects() {
    auto bad=c;bad.eyeBlocks[0]=std::numeric_limits<double>::quiet_NaN();if(encodeCamera(bad))return false;
    bad=c;bad.request.view=0;if(encodeCamera(bad))return false;
    bad=c;bad.anglesDegrees[1]=90.1f;if(encodeCamera(bad))return false;
    bad=c;bad.clip[3][2]=1;return !encodeCamera(bad);
}
static_assert(rejects());
} // namespace
#endif
