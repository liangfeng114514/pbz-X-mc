#pragma once
#include "ViewFrameContract.hpp"
#include "MatchedLens.hpp"
#include <bit>
#include <cstdint>

namespace stage::view {
// Camera geometry is expressed in MC coordinates after explicit anchor calibration.
// Only its applied request ID can be returned by a source-rendered acknowledgement.
// No timing information is inferred from these bytes. A live session and expiry
// guard belong to the transport; a static file is not a live connection.
constexpr size_t cameraSize=168;
constexpr uint32_t cameraMagic=0x3156434d; // MCV1
using CameraWire=std::array<uint8_t,cameraSize>;
struct StageCamera {
    Id request;
    std::array<double,3> eyeBlocks;
    std::array<float,3> anglesDegrees; // Forge yaw, pitch, roll
    Matrix clip; // OpenGL, column-vector mathematical form
};
constexpr bool validCamera(const StageCamera& c){
    if(!valid(c.request))return false;
    for(auto x:c.eyeBlocks)if(!finiteValue(x)||absValue(x)>30'000'000.)return false;
    for(auto a:c.anglesDegrees)if(!finiteValue(a)||absValue(a)>180)return false;
    if(absValue(c.anglesDegrees[1])>90)return false;
    // Validate after narrowing to the actual wire representation.
    for(const auto& row:c.clip)for(auto v:row)if(!finiteValue(v)||absValue(v)>10000.)return false;
    const auto& m=c.clip;
    if(static_cast<float>(m[0][0])<=0||static_cast<float>(m[1][1])<=0||m[0][3]!=0||m[1][3]!=0||m[2][0]!=0||m[2][1]!=0||
       m[3][0]!=0||m[3][1]!=0||m[3][2]!=-1||m[3][3]!=0)return false;
    const auto a=static_cast<float>(m[2][2]), b=static_cast<float>(m[2][3]);
    if(a>=-1||b>=0)return false;
    const double nearPlane=double(b)/(double(a)-1),farPlane=double(b)/(double(a)+1);
    const double determinant=double(float(m[0][0]))*float(m[1][1])-double(float(m[0][1]))*float(m[1][0]);
    return nearPlane>=.001&&nearPlane<farPlane&&farPlane<=4096.&&determinant>1e-8;
}
constexpr std::optional<CameraWire> encodeCamera(const StageCamera& c){
    if(!validCamera(c))return {};
    const auto request=encode({Kind::request,c.request,0,0});
    if(!request)return {};
    CameraWire data{};for(size_t i=0;i<wireSize;++i)data[i]=(*request)[i];
    auto wr=[&](size_t at,size_t n,uint64_t value){for(size_t i=0;i<n;++i){data[at+i]=uint8_t(value);value>>=8;}};
    wr(56,4,cameraMagic); // 60..63 reserved zero
    for(size_t i=0;i<3;++i)wr(64+8*i,8,std::bit_cast<uint64_t>(c.eyeBlocks[i]));
    for(size_t i=0;i<3;++i)wr(88+4*i,4,std::bit_cast<uint32_t>(c.anglesDegrees[i]));
    // 100..103 reserved zero. Wire stores columns, matching JOML's direct buffer layout.
    for(size_t col=0;col<4;++col)for(size_t row=0;row<4;++row)
        wr(104+4*(4*col+row),4,std::bit_cast<uint32_t>(static_cast<float>(c.clip[row][col])));
    return data;
}
} // namespace stage::view
