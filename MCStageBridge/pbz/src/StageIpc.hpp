#pragma once
#include <Windows.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <cstring>
#include <memory>
#include <string>

namespace stage::view {
inline uint64_t cameraUnixMs(){
    FILETIME ft{};GetSystemTimeAsFileTime(&ft);
    return ((uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime)/10000-11644473600000ULL;
}
}

namespace stage {
constexpr unsigned width=640, height=360, stride=width*4, header=64, bytes=stride*height;
constexpr uint32_t frameMagic=0x4253434d, commandMagic=0x3142434d;
inline std::wstring localFile(const wchar_t* suffix) {
    wchar_t buf[32768];
    const DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",buf,static_cast<DWORD>(std::size(buf)));
    if (!n || n>=std::size(buf)) return {};
    return std::wstring(buf,n)+L"\\MCStageBridge\\"+suffix;
}

// Shared local Windows file; Java publishes an odd counter while writing, then an even
// counter with release ordering. On Win64 the aligned 64-bit volatile load is atomic.
class FrameSource {
public:
    std::unique_ptr<std::byte[]> pixels;
    uint64_t sequence{};
    uint64_t lastValidTime{};
    bool changed{};
    bool current{};
    ~FrameSource() { close(); }
    void close() {
        if (view) UnmapViewOfFile(view);
        if (mapping) CloseHandle(mapping);
        if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
        view=nullptr; mapping=nullptr; file=INVALID_HANDLE_VALUE;
        current=false; changed=false; sequence=0; lastValidTime=0;
    }
    void update(uint64_t now) {
        changed=false;
        if (!view && now>=nextTry) {
            nextTry=now+800;
            open();
        }
        if (!view) return;
        const auto a=readCounter();
        if (a && !(a&1) && a!=sequence) {
            const auto valid=read32(32);
            const bool compatible=read32(0)==frameMagic && read32(4)==1 && read32(8)==width &&
                read32(12)==height && read32(16)==stride && read32(20)==1;
            if (!compatible || valid!=1) {
                MemoryBarrier();
                if (readCounter()==a) {sequence=a;current=false;}
                return;
            }
            if (!scratch) scratch=std::make_unique_for_overwrite<std::byte[]>(bytes);
            std::memcpy(scratch.get(), view+header, bytes);
            MemoryBarrier();
            if (a==readCounter()) {
                scratch.swap(pixels); sequence=a; lastValidTime=now;
                changed=true;
                // Fail closed rather than painting a full opaque Minecraft rectangle.
                // Stage v1 requires transparent background samples at four corners.
                const auto alpha=[&](unsigned x,unsigned y){return std::to_integer<unsigned>(pixels[y*stride+x*4+3]);};
                current=alpha(1,1)<=24 && alpha(width-2,1)<=24 &&
                    alpha(1,height-2)<=24 && alpha(width-2,height-2)<=24;
            }
        }
        // Do not leave stale Steve on screen if the client pauses or exits abruptly.
        if (now-lastValidTime>350) current=false;
    }
    bool seenFrame() const { return lastValidTime!=0; }
private:
    const std::byte* view{};
    HANDLE file=INVALID_HANDLE_VALUE;
    HANDLE mapping{};
    uint64_t nextTry{};
    std::unique_ptr<std::byte[]> scratch;
    uint64_t readCounter() const {
        const auto n=*reinterpret_cast<volatile const uint64_t*>(view+24);
        MemoryBarrier();
        return n;
    }
    uint32_t read32(size_t at) const { uint32_t v{}; std::memcpy(&v,view+at,sizeof(v)); return v; }
    void open() {
        const auto p=localFile(L"frame.mcb");
        if (p.empty()) return;
        file=CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                         nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (file==INVALID_HANDLE_VALUE) return;
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file,&size) || size.QuadPart!=header+bytes) { close(); return; }
        mapping=CreateFileMappingW(file,nullptr,PAGE_READONLY,0,0,nullptr);
        if (mapping) view=static_cast<const std::byte*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,header+bytes));
        if (!view) close();
    }
};

// A fixed-format one-shot mailbox, not keyboard input to arbitrary windows.
// An atomic rename + age check prevents replay after a paused or restarted client.
inline bool requestAttack(uint32_t seq) {
    auto dst=localFile(L"attack.mcb");
    if (dst.empty()) return false;
    auto tmp=dst+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    const uint64_t stamp=((uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime)/10000-11644473600000ULL;
    std::array<std::byte,20> data{};
    constexpr uint32_t action=1;
    std::memcpy(data.data(),&commandMagic,4); std::memcpy(data.data()+4,&seq,4);
    std::memcpy(data.data()+8,&action,4); std::memcpy(data.data()+12,&stamp,8);
    HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (h==INVALID_HANDLE_VALUE) return false;
    DWORD n{};
    const bool wrote=WriteFile(h,data.data(),static_cast<DWORD>(data.size()),&n,nullptr) && n==data.size();
    CloseHandle(h);
    const bool moved=wrote && MoveFileExW(tmp.c_str(),dst.c_str(),MOVEFILE_REPLACE_EXISTING);
    if (!moved) DeleteFileW(tmp.c_str());
    return moved;
}
}
