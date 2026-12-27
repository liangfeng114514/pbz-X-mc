#ifdef MCSTAGE_VIEW_CONTRACT_TEST
#include "CameraMailbox.hpp"
namespace {
using namespace stage::view;
constexpr auto sampleWire=[](){CameraWire out{};out[0]=1;out[167]=0xfe;return out;}();
constexpr auto packed=mailboxMessage(0x1122334455667788ULL,sampleWire);
static_assert(packed[0]=='C' && packed[1]=='M' && packed[2]=='B' && packed[3]=='1');
static_assert(packed[4]==0 && packed[7]==0 && packed[8]==0x88 && packed[15]==0x11);
static_assert(packed[16]==1 && packed[183]==0xfe);
}
#endif
