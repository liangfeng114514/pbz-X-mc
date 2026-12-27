#include "StageVisibility.hpp"
using namespace stage::live;
namespace {
constexpr PoseIdentity first{1,1}, respawn{1,2}, rearmed{2,1};
constexpr auto visible=VisibilityProof{}.accept(first,first,1000,true);
static_assert(visible.visible(first,1000)&&visible.visible(first,2999));
static_assert(!visible.visible(first,999)&&!visible.visible(first,3000));
static_assert(!visible.visible(respawn,1000)&&!visible.visible(rearmed,1000)&&!visible.visible({},1000));
static_assert(visible.accept(first,first,1150,false).stamp==1000);
static_assert(visible.accept(first,first,900,true).stamp==1000);
static_assert(visible.accept(respawn,first,1150,true).stamp==1000);
static_assert(visible.accept(respawn,respawn,1150,true).visible(respawn,1150));
static_assert(!poseSessionValid(0,0)&&!poseSessionValid(1,1)&&poseSessionValid(2,1));
constexpr bool attackFixture(){
    AttackLatch a;
    a.sample(true,false); a.sample(true,true); // do not send button held when arming or resuming
    if(a.count)return false;
    a.sample(false,true); a.sample(true,true); a.sample(true,true);
    if(a.count!=1)return false;
    a.sample(false,false); a.sample(true,false); a.sample(true,true); // do not replay blocked click
    if(a.count!=1)return false;
    a.sample(false,true); a.sample(true,true);
    return a.count==2;
}
static_assert(attackFixture());
}
