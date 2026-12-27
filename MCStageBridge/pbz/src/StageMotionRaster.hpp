#pragma once
#include "StageSurfaceRaster.hpp"

namespace stage::surface {
struct MotionParams {
    RasterParams base;
    std::array<std::array<float,4>,4> clipRows{};
    std::array<std::array<float,4>,3> previous{}; // unjittered X, Y, W of the prior drawn PBZ view
    std::array<float,4> velocity{}; // current NDC jitter x/y, previous valid, reserved
};
static_assert(sizeof(MotionParams)==224 && sizeof(MotionParams)/sizeof(uint32_t)+1<=64);

// Convert (source ndcX*centimetres, source ndcY*centimetres, positive camera
// depth in centimetres, 1) to homogeneous live PBZ clip. Compute translation
// in double, subtracting absolute eyes before converting to float.
constexpr std::optional<MotionParams> motionParams(const MatchedStageView& live,const MatchedStageView& shot,
    const StageCamera& src,const AnchorPair& a,Vector3 feetDelta={},bool jittered=true){
    const auto lr=live.render.rect, sr=shot.render.rect;
    const auto& lp=jittered?live.render.jitteredViewToClip:live.render.stableViewToClip;
    if(!validRect(lr)||!validRect(sr)||lr.width!=sr.width||lr.height!=sr.height||
       lr.textureWidth!=sr.textureWidth||lr.textureHeight!=sr.textureHeight)return {};
    const auto base=rasterParams(shot,shot,src,a);if(!base)return {};
    const auto& from=shot.optical;const auto& to=live.optical;
    if(!viewBasis(from.right,from.up,from.forward,1)||!viewBasis(to.right,to.up,to.forward,1)||
       dot3(from.forward,to.forward)<.92)return {};
    const auto shift=add3(sub3(from.eyeCm,to.eyeCm),feetDelta);
    if(!bounded3(shift,240)||dot3(shift,shift)>240.*240.)return {};
    const auto& p=src.clip;
    const double det=p[0][0]*p[1][1]-p[0][1]*p[1][0];
    if(det<=1e-9||!finiteValue(det))return {};
    const auto x=add3(scale3(from.right,p[1][1]/det),scale3(from.up,-p[1][0]/det));
    const auto y=add3(scale3(from.right,-p[0][1]/det),scale3(from.up,p[0][0]/det));
    const auto z=add3(from.forward,add3(scale3(x,p[0][2]),scale3(y,p[1][2])));
    const Vector3 dirs[3]{to.right,to.up,to.forward}, basis[4]{x,y,z,shift};
    MotionParams result{};result.base=*base;
    result.base.rect={float(lr.x),float(lr.y),float(lr.width),float(lr.height)};
    for(size_t row=0;row<4;++row)for(size_t col=0;col<4;++col){
        double n=col==3?lp[row][3]:0;
        for(size_t j=0;j<3;++j)n+=lp[row][j]*dot3(dirs[j],basis[col]);
        if(!finiteValue(n)||absValue(n)>1e5)return {};
        result.clipRows[row][col]=float(n);
    }
    return result;
}
constexpr void attachPrevious(MotionParams& out,const MatchedStageView& live,const MotionParams& prev){
    out.previous={prev.clipRows[0],prev.clipRows[1],prev.clipRows[3]};
    const auto& j=live.render.jitteredViewToClip;const auto& a=live.render.stableViewToClip;
    out.velocity={float(j[0][2]-a[0][2]),float(j[1][2]-a[1][2]),1,0};
}
}
