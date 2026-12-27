#pragma once
#include "ValidatedOpticalPose.hpp"

namespace stage::surface {
using namespace stage::view;
struct RasterParams {
    std::array<float,4> rect{};      // screen origin and active size, not backing texture size
    std::array<float,4> depth{};     // source GL A, B*cmPerBlock, destination reversed-Z A, B
    std::array<float,4> jitter{};    // destination shift expressed as pixels from stable source
    std::array<float,4> normalRows[3]{};
};
static_assert(sizeof(RasterParams)==96);

constexpr double reverseZ(double glRaw,double a,double scaledB,double pa,double pb){
    const auto denom=2.*glRaw-1.+a;
    return denom<0.&&scaledB<0.?pa+pb*(denom/scaledB):-1.;
}
constexpr bool opticalMatch(const OpticalPose& current,const OpticalPose& source) {
    // Only a stationary equivalent-view preview, not arbitrary motion or a guessed reprojection.
    return equal3(current.eyeCm,source.eyeCm,.01)&&equal3(current.right,source.right,1e-5)&&
        equal3(current.up,source.up,1e-5)&&equal3(current.forward,source.forward,1e-5);
}
constexpr std::optional<RasterParams> rasterParams(const MatchedStageView& live,const MatchedStageView& captured,
    const StageCamera& source,const AnchorPair& a){
    const auto lr=live.render.rect,cr=captured.render.rect;
    const auto& stable=live.render.stableViewToClip;
    const auto& jittered=live.render.jitteredViewToClip;
    if(!validCamera(source)||!validAnchor(a)||!validRect(lr)||lr.x!=cr.x||lr.y!=cr.y||lr.width!=cr.width||lr.height!=cr.height||
       lr.textureWidth!=cr.textureWidth||lr.textureHeight!=cr.textureHeight||source.request.width!=lr.width||source.request.height!=lr.height||
       !opticalMatch(live.optical,captured.optical)||!similar(stable,captured.render.stableViewToClip,1e-6))return {};
    Matrix projected=jittered;projected[0][2]=stable[0][2];projected[1][2]=stable[1][2];
    if(!similar(projected,stable,1e-6))return {};
    const auto dx=(jittered[0][2]+source.clip[0][2])*double(lr.width)*.5;
    const auto dy=(jittered[1][2]+source.clip[1][2])*double(lr.height)*-.5;
    if(absValue(dx)>1.5||absValue(dy)>1.5||stable[2][3]<=0)return {};
    RasterParams out;
    out.rect={float(lr.x),float(lr.y),float(lr.width),float(lr.height)};
    out.depth={float(source.clip[2][2]),float(source.clip[2][3]*a.cmPerBlock),float(stable[2][2]),float(stable[2][3])};
    out.jitter={float(dx),float(dy),0,0};
    const Vector3 pbzRight{-a.pbzForward[1],a.pbzForward[0],0};
    const Vector3 mcRight{-a.mcForward[2],0,a.mcForward[0]};
    for(size_t j=0;j<3;++j)for(size_t i=0;i<3;++i)
        out.normalRows[j][i]=float(a.pbzForward[j]*a.mcForward[i]+pbzRight[j]*mcRight[i]+(j==2&&i==1));
    return out;
}
static_assert(absValue(reverseZ(0,-1.01,-20.1,0,10)-1.)<1e-8);
static_assert(absValue(reverseZ(.5,-1.01,-20.1,0,10)-.502487562189)<1e-8);
static_assert(reverseZ(1,0,-20,0,10)<0);
} // namespace stage::surface
