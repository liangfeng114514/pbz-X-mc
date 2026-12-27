#ifdef MCSTAGE_VIEW_CONTRACT_TEST
#include "StageCalibration.hpp"
namespace {
using namespace stage::view;
constexpr AnchorPair calibration{{1e9,2e9,3000},{4,72,-20},{1,0,0},{0,0,1},100};
constexpr OpticalPose pose{{1e9+200,2e9+100,3150},{0,1,0},{0,0,1},{1,0,0}};
constexpr auto mc=calibratePose(calibration,pose);
static_assert(mc && mc->eyeBlocks==Vector3{3,73.5,-18});
static_assert(mc->right==Vector3{-1,0,0}&&mc->up==Vector3{0,1,0}&&mc->forward==Vector3{0,0,1});
constexpr AnchorPair turned{{1e9,2e9,3000},{-4,72,20},{0,1,0},{-1,0,0},50};
constexpr auto shifted=calibratePose(turned,pose);
static_assert(shifted && shifted->eyeBlocks==Vector3{-6,75,24});
static_assert(shifted->right==Vector3{-1,0,0} && shifted->forward==Vector3{0,0,1});
constexpr auto failsSafely() {
    auto a=calibration;a.cmPerBlock=0;if(calibratePose(a,pose))return false;
    a=calibration;a.mcForward={0,1,0};if(calibratePose(a,pose))return false;
    auto p=pose;p.right={0,-1,0};if(calibratePose(calibration,p))return false;
    p=pose;p.eyeCm[0]=std::numeric_limits<double>::quiet_NaN();return !calibratePose(calibration,p);
}
static_assert(failsSafely());
} // namespace
#endif
