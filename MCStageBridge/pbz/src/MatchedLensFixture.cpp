#if defined(MCSTAGE_VIEW_CONTRACT_TEST)
#include "MatchedLens.hpp"

namespace {
using namespace stage::view;
using Point = std::array<double,4>;
constexpr Matrix camera{{{1.1,.02,.13,0},{-.03,1.8,-.25,0},{0,0,0,5},{0,0,1,0}}};
constexpr Point multiply(const Matrix& m, Point p) {
    Point out{};
    for (size_t y=0;y!=4;++y)
        for (size_t x=0;x!=4;++x) out[y]+=m[y][x]*p[x];
    return out;
}
constexpr bool close(double a, double b) { return absValue(a-b) < 1e-12; }
constexpr bool roundTrip() {
    const auto source = matchedGlLens(camera,.10,120.).value();
    for (double x : {-0.2,0.,.3}) for (double y : {-.2,0.,.2}) for (double d : {.1,1.,4.,120.}) {
        const auto gl=multiply(source,{x,y,-d,1});
        const auto pbz=multiply(camera,{x*50,y*50,d*50,1});
        if (!close(gl[0]/gl[3],pbz[0]/pbz[3]) || !close(gl[1]/gl[3],pbz[1]/pbz[3])) return false;
    }
    const auto near=multiply(source,{0,0,-.1,1}), far=multiply(source,{0,0,-120,1});
    return close(near[2]/near[3],-1) && close(far[2]/far[3],1) &&
           multiply(camera,{0,0,5,1})[2] / 5 > multiply(camera,{0,0,500,1})[2] / 500;
}
constexpr bool guardTest() {
    auto m=camera; m[3]={0,0,0,1}; // ortho
    if (matchedGlLens(m,.1,100.)) return false;
    m=camera; m[2][0]=.1; // oblique clip plane
    if (matchedGlLens(m,.1,100.)) return false;
    m=camera; m[2][2]=1; m[2][3]=-5; // non-reversed
    if (matchedGlLens(m,.1,100.)) return false;
    m=camera; m[0][1]=std::numeric_limits<double>::quiet_NaN();
    return !matchedGlLens(m,.1,100.) && !matchedGlLens(camera,0.,100.) && !matchedGlLens(camera,10.,9.);
}
static_assert(roundTrip());
static_assert(guardTest());
} // namespace
#endif
