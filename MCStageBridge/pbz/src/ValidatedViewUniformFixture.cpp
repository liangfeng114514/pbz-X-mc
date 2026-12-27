#if defined(MCSTAGE_VIEW_CONTRACT_TEST)
#include "ValidatedOpticalPose.hpp"

namespace {
using namespace stage::view;
using Bytes=std::array<std::byte,provenViewSize>;
constexpr void put(Bytes& b,size_t at,float f) {
    const auto x=std::bit_cast<uint32_t>(f);
    for(size_t i=0;i<4;++i)b[at+i]=std::byte((x>>(i*8))&255);
}
constexpr void mat(Bytes& b,size_t at,const Matrix& m) {
    for(size_t i=0;i<4;++i)for(size_t j=0;j<4;++j)put(b,at+4*(i*4+j),static_cast<float>(m[j][i]));
}
constexpr void size(Bytes& b,size_t at,uint32_t w,uint32_t h) {
    put(b,at,float(w));put(b,at+4,float(h));put(b,at+8,1.f/w);put(b,at+12,1.f/h);
}
constexpr Bytes testView() {
    Bytes b{};
    constexpr Matrix eye{{{1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,1}}};
    constexpr Matrix lens{{{1.125,0,.001,0},{0,2,-.002,0},{0,0,0,10},{0,0,1,0}}};
    constexpr Matrix stable{{{1.125,0,0,0},{0,2,0,0},{0,0,0,10},{0,0,1,0}}};
    constexpr Matrix inverse{{{1/1.125,0,0,-.001/1.125},{0,.5,0,.001},{0,0,0,1},{0,0,.1,0}}};
    mat(b,0,lens);mat(b,192,eye);mat(b,256,eye);mat(b,448,lens);mat(b,512,stable);
    mat(b,576,inverse);mat(b,640,inverse);
    size(b,2384,682,384);size(b,2432,1024,1024);
    return b;
}
constexpr RenderRect sample{0,0,682,384,1024,1024};
constexpr Bytes valid=testView();
constexpr auto parsed=validateViewUniform(valid,sample);
static_assert(parsed && parsed->jitteredViewToClip[0][2] != 0 && parsed->stableViewToClip[0][2] == 0);
static_assert(!validateViewUniform(valid,{0,0,1024,1024,1024,1024}));
static_assert(!validateViewUniform(valid,{0,0,683,384,1024,1024}));
static_assert(!validateViewUniform(valid,{0,0,682,384,2048,1024}));
static_assert(!validateViewUniform(valid,{345,0,682,384,1024,1024}));
static_assert(!validateViewUniform(std::span<const std::byte>{valid}.first(6095),sample));
constexpr bool rejectPoison() {
    auto b=valid;put(b,576,std::numeric_limits<float>::quiet_NaN());
    if(validateViewUniform(b,sample))return false;
    b=valid;put(b,640,20.f);
    return !validateViewUniform(b,sample);
}
static_assert(rejectPoison());
constexpr void xyz(Bytes& b,size_t at,Vector3 v) {
    for(size_t i=0;i<3;++i)put(b,at+4*i,float(v[i]));
}
constexpr Bytes anchoredView() {
    auto b=valid;
    auto v=parsed->translatedWorldToView, iv=parsed->viewToTranslatedWorld;
    v[0][3]=-.25;iv[0][3]=.25;
    mat(b,192,v);mat(b,256,iv);mat(b,384,parsed->viewToTranslatedWorld);
    mat(b,0,multiply(parsed->jitteredViewToClip,v));
    mat(b,640,multiply(iv,rowToColumn(valid,576)));
    xyz(b,1152,{16777216,80,-27});xyz(b,1280,{.25,0,0});
    xyz(b,1312,{16777216,80,-27});xyz(b,1328,{.5,0,0});
    xyz(b,1344,{-16777216,-80,27});xyz(b,1360,{-.25,0,0});
    xyz(b,1200,{1,0,0});xyz(b,1184,{0,1,0});xyz(b,1168,{0,0,1});
    return b;
}
constexpr Bytes anchored=anchoredView();
constexpr auto stageView=validateStageView(anchored,sample);
static_assert(stageView && stageView->optical.eyeCm==Vector3{16777216.5,80,-27});
static_assert(stageView->preViewTranslationCm==Vector3{-16777216.25,-80,27});
static_assert(stageView->optical.forward==Vector3{0,0,1});
constexpr bool rejectBadPose() {
    auto b=anchored;put(b,1280,0.f);if(validateStageView(b,sample))return false;
    b=anchored;put(b,1200,-1.f);if(validateStageView(b,sample))return false;
    b=anchored;put(b,432,1.f);if(validateStageView(b,sample))return false;
    b=anchored;put(b,1360,std::numeric_limits<float>::quiet_NaN());return !validateStageView(b,sample);
}
static_assert(rejectBadPose());
} // namespace
#endif
