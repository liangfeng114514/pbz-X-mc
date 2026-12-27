#pragma once
#include "StageIpc.hpp"
#include "StagePawnPose.hpp"
#include "CameraMailbox.hpp"
#include <Windows.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <locale>
#include <optional>
#include <sstream>
#include <string>

// Ring-style second arm: Minecraft's isolated player (Steve) reports its real
// ground/foot displacement for the current F6 session; PBZ moves the foreground
// player pawn by the same displacement so camera, world and model stay together.
namespace stage::live {
struct SteveMotion {
    uint64_t session{};
    uint64_t stampMs{};
    Vector3 offset{}; // Minecraft blocks, feet offset from the isolated MC anchor
};

inline std::optional<SteveMotion> readSteveMotion(){
    const auto path=stage::localFile(L"steve.v1.mcb");
    if(path.empty())return {};
    HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE)return {};
    char buf[192]{};DWORD n{};
    const bool ok=ReadFile(h,buf,sizeof(buf)-1,&n,nullptr)&&n>0&&n<sizeof(buf)-1;
    CloseHandle(h);
    if(!ok)return {};
    buf[n]='\0';
    std::istringstream in{std::string(buf,n)};in.imbue(std::locale::classic());
    std::string magic;SteveMotion m{};
    if(!(in>>magic)||magic!="MCS1")return {};
    if(!(in>>m.session>>m.stampMs>>m.offset[0]>>m.offset[1]>>m.offset[2]))return {};
    std::string extra;if(in>>extra)return {};
    if(!m.session||!m.stampMs)return {};
    if(!view::bounded3(m.offset,2048.))return {};
    return m;
}

inline std::optional<view::AnchorPair> readSteveAnchor(){
    const auto path=stage::localFile(L"camera-anchor.v1.txt");
    if(path.empty())return {};
    std::ifstream in(std::filesystem::path(path),std::ios::binary);
    if(!in)return {};
    std::array<char,513> text{};in.read(text.data(),text.size());
    const auto n=in.gcount();
    if(!in.eof()||in.bad()||n<=0||n>512)return {};
    return view::readCameraAnchors({text.data(),static_cast<size_t>(n)});
}
}
