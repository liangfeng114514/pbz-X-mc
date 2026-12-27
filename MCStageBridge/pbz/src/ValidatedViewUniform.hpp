#pragma once
#include "MatchedLens.hpp"
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

namespace stage::view {
// The CPU producer must independently have associated these bytes with the main
// pass CBV and its viewport in the *same* recording. This validator never scans
// arbitrary buffers for possible matrices and is not proof of that association.
struct RenderRect {
    uint32_t x{}, y{}, width{}, height{}, textureWidth{}, textureHeight{};
};
struct ViewUniform {
    // All matrices use column vectors (already transposed from UE's row vectors).
    Matrix translatedWorldToClip;
    Matrix translatedWorldToView;
    Matrix viewToTranslatedWorld;
    Matrix jitteredViewToClip;
    Matrix stableViewToClip;
    RenderRect rect;
};
constexpr size_t provenViewSize=6096;
constexpr bool validRect(const RenderRect& r) {
    return r.width && r.height && r.textureWidth<=16384 && r.textureHeight<=16384 &&
           r.width<=r.textureWidth && r.height<=r.textureHeight &&
           r.x<=r.textureWidth-r.width && r.y<=r.textureHeight-r.height;
}
constexpr auto f32(std::span<const std::byte> mem,size_t start) {
    uint32_t bits=0;
    for(size_t i=0;i<4;++i)bits|=std::to_integer<uint32_t>(mem[start+i])<<(8*i);
    return static_cast<double>(std::bit_cast<float>(bits));
}
constexpr Matrix rowToColumn(std::span<const std::byte> b,size_t offset) {
    Matrix m{};
    for(size_t i=0;i<4;++i)for(size_t j=0;j<4;++j)m[j][i]=f32(b,offset+4*(i*4+j));
    return m;
}
constexpr Matrix multiply(const Matrix& a,const Matrix& b) {
    Matrix m{};
    for(size_t i=0;i<4;++i)for(size_t j=0;j<4;++j)for(size_t k=0;k<4;++k)m[i][j]+=a[i][k]*b[k][j];
    return m;
}
constexpr bool similar(const Matrix& m,const Matrix& other,double tolerance) {
    for(size_t i=0;i<4;++i)for(size_t j=0;j<4;++j) {
        if(!finiteValue(m[i][j]) || !finiteValue(other[i][j]) || absValue(m[i][j]-other[i][j])>tolerance)return false;
    }
    return true;
}
constexpr bool verifiedSize(std::span<const std::byte> b,size_t offset,uint32_t w,uint32_t h) {
    return f32(b,offset)==w && f32(b,offset+4)==h &&
           absValue(f32(b,offset+8)-1./w)<=1e-8 && absValue(f32(b,offset+12)-1./h)<=1e-8;
}
constexpr std::optional<ViewUniform> validateViewUniform(std::span<const std::byte> b,const RenderRect& r) {
    if(b.size()!=provenViewSize || !validRect(r) ||
       !verifiedSize(b,2384,r.width,r.height) || !verifiedSize(b,2432,r.textureWidth,r.textureHeight))return {};
    const auto worldClip=rowToColumn(b,0);
    const auto worldView=rowToColumn(b,192);
    const auto viewWorld=rowToColumn(b,256);
    const auto projection=rowToColumn(b,448);
    const auto unjittered=rowToColumn(b,512);
    const auto clipView=rowToColumn(b,576);
    const auto clipWorld=rowToColumn(b,640);
    // Validate every numeric input before using it. In particular, never run
    // an inverse check on an upload buffer containing uninitialized NaN data.
    for(const Matrix* m:{&worldClip,&worldView,&viewWorld,&projection,&unjittered,&clipView,&clipWorld})
        for(const auto& row:*m)for(double value:row)if(!finiteValue(value))return {};
    constexpr Matrix identity{{{1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,1}}};
    if(!similar(multiply(worldView,viewWorld),identity,5e-4) ||
       !similar(multiply(projection,clipView),identity,5e-4) ||
       !similar(multiply(worldClip,clipWorld),identity,5e-4) ||
       !similar(multiply(projection,worldView),worldClip,5e-4) ||
       !matchedGlLens(projection,.1,128.) || !matchedGlLens(unjittered,.1,128.))return {};
    if(absValue(projection[0][0]/projection[1][1] - double(r.height)/r.width)>.005)return {};
    // Projection separation is intentional: canonical camera plus actual jitter
    // for a consumer that composites into the real scene grid.
    Matrix stableWithCurrentOffset=unjittered;
    stableWithCurrentOffset[0][2]=projection[0][2];stableWithCurrentOffset[1][2]=projection[1][2];
    if(!similar(projection,stableWithCurrentOffset,5e-5))return {};
    return ViewUniform{worldClip,worldView,viewWorld,projection,unjittered,r};
}
} // namespace stage::view
