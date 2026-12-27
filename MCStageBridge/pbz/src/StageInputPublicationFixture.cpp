#include "StageInputPublication.hpp"

namespace {
struct Sample {uint64_t session,stamp;unsigned attacks;};
constexpr bool inputPublicationFixture(){
    stage::view::InputPublication<Sample> lane;
    if(lane.offer({41,1000,3}))return false;
    lane.select(41);
    if(!lane.offer({41,1000,3}))return false;
    const auto first=lane.take();const auto blocked=lane.version();
    if(!first||!lane.current(41,blocked,first->stamp,1119)||lane.current(41,blocked,first->stamp,1120))return false;
    // While the I/O thread is stuck, offers replace the pending snapshot; they
    // cannot resurrect a withdrawn session or replay an older attack counter.
    if(!lane.offer({41,1020,4})||!lane.offer({41,1040,7})||!lane.work(blocked))return false;
    const auto last=lane.take();
    if(!last||last->stamp!=1040||last->attacks!=7)return false;
    lane.retract(41);
    if(!lane.work(blocked)||lane.current(41,blocked,1040,1060))return false;
    const auto withdrawn=lane.version();
    if(!lane.offer({41,1060,7})||!lane.offer({41,1080,8}))return false;
    lane.select(0);lane.select(42);lane.retract(41);
    if(lane.take()||lane.offer({41,1090,8})||lane.current(41,withdrawn,1060,1090))return false;
    const auto reopened=lane.version();
    if(!lane.offer({42,1100,0})||lane.current(42,reopened,1100,1099)||!lane.current(42,reopened,1100,1119))return false;
    return lane.take()->attacks==0;
}
static_assert(inputPublicationFixture());
}
