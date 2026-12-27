#pragma once
#include "ValidatedViewUniform.hpp"
#include "StageCalibration.hpp"

namespace stage::view {
struct MatchedStageView {
    ViewUniform render;
    OpticalPose optical;
    Vector3 preViewTranslationCm;
};
constexpr Vector3 value3(std::span<const std::byte> b,size_t at) {
    return {f32(b,at),f32(b,at+4),f32(b,at+8)};
}
constexpr Vector3 axis3(const Matrix& m,size_t row) {
    return {m[row][0],m[row][1],m[row][2]};
}
constexpr Vector3 position3(const Matrix& m) { return {m[0][3],m[1][3],m[2][3]}; }
constexpr bool equal3(Vector3 a,Vector3 b,double eps) {
    for(size_t i=0;i<3;++i)if(!finiteValue(a[i])||!finiteValue(b[i])||absValue(a[i]-b[i])>eps)return false;
    return true;
}

// Requires one coherent main-render CBV snapshot and its actual raster viewport.
// Field offsets refer to the validated layout, not to a GPU address or event ID.
// Keep this independent of the existing F6 orientation-only diagnostic.
constexpr std::optional<MatchedStageView> validateStageView(std::span<const std::byte> b,const RenderRect& rect) {
    const auto render=validateViewUniform(b,rect);
    if(!render)return {};
    // Promote each high/low component before adding; no loss of sub-float parts.
    constexpr double coordBound=1e12;
    for(size_t at:{1152,1280,1296,1312,1328,1344,1360})if(!bounded3(value3(b,at),coordBound))return {};
    const auto eye=add3(value3(b,1152),value3(b,1280));
    const auto pre=add3(value3(b,1344),value3(b,1360));
    const auto translatedEye=value3(b,1296);
    const auto absoluteViewOrigin=add3(value3(b,1312),value3(b,1328));
    const auto translatedViewOrigin=position3(render->viewToTranslatedWorld);
    constexpr double metricEps=.1; // cm, conservative relative to the validated main view
    if(!bounded3(eye,coordBound)||!bounded3(pre,coordBound)||!bounded3(absoluteViewOrigin,coordBound)||
       !equal3(add3(eye,pre),translatedEye,metricEps)||
       !equal3(position3(rowToColumn(b,384)),translatedEye,metricEps)||
       !equal3(add3(absoluteViewOrigin,pre),translatedViewOrigin,metricEps))return {};
    const auto& v=render->translatedWorldToView;
    const auto r=axis3(v,0),u=axis3(v,1),f=axis3(v,2);
    if(!viewBasis(r,u,f,1)||!equal3(r,value3(b,1200),1e-4)||!equal3(u,value3(b,1184),1e-4)||!equal3(f,value3(b,1168),1e-4))return {};
    // Use the optical (effective render view) eye, not the base camera rig's eye
    // or the rounded absolute view-origin field. This matches the raster matrix.
    const OpticalPose optical{sub3(translatedViewOrigin,pre),r,u,f};
    if(!bounded3(optical.eyeCm,coordBound))return {};
    return MatchedStageView{*render,optical,pre};
}
} // namespace stage::view
