#pragma once
#include "StageCameraPacket.hpp"
#include <cmath>
#include <numbers>

namespace stage::view {
using Vector3=std::array<double,3>;
struct AnchorPair {
    Vector3 pbzFeetCm, mcFeetBlocks;
    Vector3 pbzForward, mcForward; // explicit calibrated horizontal headings, unit vectors
    double cmPerBlock;
};
struct OpticalPose {
    Vector3 eyeCm;
    Vector3 right,up,forward; // PBZ view +X,+Y,+Z expressed in PBZ world axes
};
struct LocalStagePose {
    Vector3 eyeBlocks;
    Vector3 right,up,forward; // MC world axes, varying by the calibrated heading
};
constexpr Vector3 add3(Vector3 a,Vector3 b) { return {a[0]+b[0],a[1]+b[1],a[2]+b[2]}; }
constexpr Vector3 sub3(Vector3 a,Vector3 b) { return {a[0]-b[0],a[1]-b[1],a[2]-b[2]}; }
constexpr Vector3 scale3(Vector3 v,double s) { return {s*v[0],s*v[1],s*v[2]}; }
constexpr double dot3(Vector3 a,Vector3 b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
constexpr Vector3 cross3(Vector3 a,Vector3 b) {
    return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
}
constexpr bool bounded3(Vector3 a,double max) {
    for(auto x:a)if(!finiteValue(x)||absValue(x)>max)return false;
    return true;
}
constexpr bool unit3(Vector3 x) { return bounded3(x,1.0001)&&absValue(dot3(x,x)-1)<1e-4; }
constexpr bool viewBasis(Vector3 r,Vector3 u,Vector3 f,double handedness) {
    return unit3(r)&&unit3(u)&&unit3(f)&&absValue(dot3(r,u))<1e-4&&absValue(dot3(r,f))<1e-4&&
           absValue(dot3(u,f))<1e-4&&absValue(dot3(cross3(r,u),f)-handedness)<1e-4;
}
constexpr bool validAnchor(const AnchorPair& a) {
    return bounded3(a.pbzFeetCm,1e12)&&bounded3(a.mcFeetBlocks,30'000'000.)&&
           unit3(a.pbzForward)&&a.pbzForward[2]==0&&unit3(a.mcForward)&&a.mcForward[1]==0&&
           finiteValue(a.cmPerBlock)&&a.cmPerBlock>=.01&&a.cmPerBlock<=1e6;
}
// Call on an already validated anchor. UE Z-up with X-forward/Y-right maps to
// MC Y-up, where a yaw=0 player looks along +Z and camera-right is -X.
// The determinant is negative, as required for UE +Z versus GL -Z view depth.
constexpr Vector3 pbzDirectionToMc(const AnchorPair& a, Vector3 v) {
    const Vector3 pbzRight{-a.pbzForward[1],a.pbzForward[0],0};
    const Vector3 mcRight{-a.mcForward[2],0,a.mcForward[0]};
    auto flat=add3(scale3(a.mcForward,dot3(v,a.pbzForward)),scale3(mcRight,dot3(v,pbzRight)));
    return add3(flat,{0,v[2],0});
}
// Inverse of pbzDirectionToMc on an already validated anchor: Minecraft blocks
// (Y up) back into PBZ centimetres (Z up).
constexpr Vector3 mcDirectionToPbz(const AnchorPair& a, Vector3 v) {
    const Vector3 pbzRight{-a.pbzForward[1],a.pbzForward[0],0};
    const Vector3 mcRight{-a.mcForward[2],0,a.mcForward[0]};
    const auto along=dot3(v,a.mcForward),side=dot3(v,mcRight);
    return add3(add3(scale3(a.pbzForward,along),scale3(pbzRight,side)),{0,0,v[1]});
}
constexpr std::optional<LocalStagePose> calibratePose(const AnchorPair& a,const OpticalPose& p) {
    if(!validAnchor(a)||!bounded3(p.eyeCm,1e12)||!viewBasis(p.right,p.up,p.forward,1))return {};
    const auto eyeBlocks=add3(a.mcFeetBlocks,scale3(pbzDirectionToMc(a,sub3(p.eyeCm,a.pbzFeetCm)),1/a.cmPerBlock));
    LocalStagePose out{eyeBlocks,pbzDirectionToMc(a,p.right),pbzDirectionToMc(a,p.up),pbzDirectionToMc(a,p.forward)};
    if(!bounded3(eyeBlocks,30'000'000.)||!viewBasis(out.right,out.up,out.forward,-1))return {};
    return out;
}
inline std::optional<std::array<float,3>> forgeAngles(const LocalStagePose& v) {
    if(!viewBasis(v.right,v.up,v.forward,-1))return {};
    const auto& f=v.forward;
    const double horizontal=std::hypot(f[0],f[2]);
    // At a pole Forge yaw/roll are not independent. Do not invent one or use stale axes.
    if(horizontal<1e-5)return {};
    const double yaw=std::atan2(-f[0],f[2]);
    const double pitch=std::atan2(-f[1],horizontal);
    const double sy=std::sin(yaw),cy=std::cos(yaw),sp=std::sin(pitch),cp=std::cos(pitch);
    const Vector3 noRollRight{-cy,0,-sy};
    const Vector3 noRollUp{-sp*sy,cp,sp*cy};
    const double c=dot3(v.right,noRollRight),s=-dot3(v.right,noRollUp);
    const double roll=std::atan2(s,c);
    constexpr double degrees=180/std::numbers::pi;
    return std::array{float(yaw*degrees),float(pitch*degrees),float(roll*degrees)};
}
// This accepts explicit calibration data only. The game-facing publisher must
// first prove the absolute origin, active GPU view event and current anchor IDs.
inline std::optional<StageCamera> makeStageCamera(Id id,const AnchorPair& a,const OpticalPose& p,
    const Matrix& pbzOpticalProjection,double nearBlocks,double farBlocks) {
    const auto pose=calibratePose(a,p);
    const auto clip=matchedGlLens(pbzOpticalProjection,nearBlocks,farBlocks);
    if(!pose||!clip)return {};
    const auto angles=forgeAngles(*pose);
    if(!angles)return {};
    StageCamera result{id,pose->eyeBlocks,*angles,*clip};
    return validCamera(result)?std::optional{result}:std::nullopt;
}
} // namespace stage::view
