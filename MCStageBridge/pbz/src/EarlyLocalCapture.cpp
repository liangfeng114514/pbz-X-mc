#if defined(MCSTAGE_PBZ_EARLY_RD)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <bcrypt.h>
#include <Mod/CppUserModBase.hpp>
#include <DynamicOutput/DynamicOutput.hpp>
#include <array>
#include <cstdint>
#include <string>

#pragma comment(lib, "bcrypt.lib")

namespace {
// This diagnostic never installs our DXGI/renderer hooks. It only enables the
// pinned portable RenderDoc in the actual PBZ executable before D3D12 DLLs load.
template<size_t N>
consteval std::array<unsigned char,32> parseSha(const char (&hex)[N]) {
    static_assert(N==65);
    auto digit=[](char c) {
        if(c>='0'&&c<='9') return c-'0';
        if(c>='A'&&c<='F') return c-'A'+10;
        throw "invalid SHA-256 text";
    };
    std::array<unsigned char,32> out{};
    for(size_t i=0;i<out.size();++i) out[i]=static_cast<unsigned char>(digit(hex[i*2])*16+digit(hex[i*2+1]));
    return out;
}
constexpr auto portableSha=parseSha("A81E3F5FDA89039886F34ED6D34B6718A399CB230204D43011D90687C4DA4726");
constexpr int rdApiVersion = 10700;
constexpr int hookIntoChildren = 7;
// RenderDoc v1.47 application API, prefix through GetCaptureFilePathTemplate.
// ABI: renderdoc/api/app/renderdoc_app.h, RENDERDOC_API_1_7_0, Win64 cdecl.
struct RdApiPrefix {
    void (__cdecl *getVersion)(int*,int*,int*);
    int (__cdecl *setOptionU32)(int,uint32_t);
    int (__cdecl *setOptionF32)(int,float);
    uint32_t (__cdecl *getOptionU32)(int);
    float (__cdecl *getOptionF32)(int);
    void (__cdecl *setFocusKeys)(const int*,int);
    void (__cdecl *setCaptureKeys)(const int*,int);
    uint32_t (__cdecl *getOverlay)();
    void (__cdecl *maskOverlay)(uint32_t,uint32_t);
    void (__cdecl *removeHooks)();
    void (__cdecl *unloadCrashHandler)();
    void (__cdecl *setTemplate)(const char*);
    const char* (__cdecl *getTemplate)();
};
using GetRdApi = int (__cdecl *)(int,void**);
using Level = RC::LogLevel::LogLevel;
void status(const wchar_t* s) { RC::Output::send<Level::Normal>(STR("[MCStageEarlyRD] {}\n"),s); }
struct File {
    HANDLE handle{INVALID_HANDLE_VALUE};
    ~File() { if(handle!=INVALID_HANDLE_VALUE) CloseHandle(handle); }
    explicit operator bool() const { return handle != INVALID_HANDLE_VALUE; }
};
std::wstring modulePath(HMODULE h) {
    std::wstring s(32768,L'\0');
    const auto n = GetModuleFileNameW(h,s.data(),static_cast<DWORD>(s.size()));
    if(!n || n>=s.size()) return {};
    s.resize(n);
    return s;
}
std::wstring parent(const std::wstring& p) {
    const auto n=p.find_last_of(L'\\'); return n==std::wstring::npos ? std::wstring{} : p.substr(0,n);
}
bool endsWith(const std::wstring& s,const wchar_t* suffix) {
    const size_t n=wcslen(suffix);
    return s.size()>=n && _wcsicmp(s.c_str()+s.size()-n,suffix)==0;
}
bool d3d12Early() {
    return !GetModuleHandleW(L"d3d12.dll") && !GetModuleHandleW(L"D3D12Core.dll") &&
           !GetModuleHandleW(L"renderdoc.dll");
}
std::wstring readConsent(const std::wstring& name) {
    File f{CreateFileW(name.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)};
    LARGE_INTEGER size{};
    if(!f || !GetFileSizeEx(f.handle,&size) || size.QuadPart<12 || size.QuadPart>4096) return {};
    std::string path(static_cast<size_t>(size.QuadPart),'\0');
    DWORD n{};
    if(!ReadFile(f.handle,path.data(),static_cast<DWORD>(path.size()),&n,nullptr) || n!=path.size()) return {};
    while(!path.empty() && (path.back()=='\n'||path.back()=='\r')) path.pop_back();
    if(path.find_first_of("\r\n\t")!=std::string::npos || path.find('\0')!=std::string::npos) return {};
    const int w=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path.data(),static_cast<int>(path.size()),nullptr,0);
    if(w<12) return {};
    std::wstring out(w,L'\0');
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path.data(),static_cast<int>(path.size()),out.data(),w)!=w) return {};
    const wchar_t drive=out[0];
    if(!((drive>=L'A'&&drive<=L'Z')||(drive>=L'a'&&drive<=L'z'))||out[1]!=L':'||out[2]!=L'\\'||
       out.find(L':',2)!=std::wstring::npos||out.find(L'/')!=std::wstring::npos||out.find(L"\\..\\")!=std::wstring::npos||
       !endsWith(out,L"\\MCStageRenderDoc147\\capture_only\\renderdoc.dll")) return {};
    return out;
}
std::string utf8(const std::wstring& in) {
    const int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,in.data(),static_cast<int>(in.size()),nullptr,0,nullptr,nullptr);
    if(!n) return {};
    std::string out(n,'\0');
    if(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,in.data(),static_cast<int>(in.size()),out.data(),n,nullptr,nullptr)!=n) return {};
    return out;
}
bool emptyCaptureDir(const std::wstring& dir) {
    const DWORD attrs=GetFileAttributesW(dir.c_str());
    if(attrs==INVALID_FILE_ATTRIBUTES || !(attrs&FILE_ATTRIBUTE_DIRECTORY)||(attrs&FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    WIN32_FIND_DATAW found{};
    const auto list=FindFirstFileW((dir+L"\\*.rdc").c_str(),&found);
    if(list!=INVALID_HANDLE_VALUE){FindClose(list);return false;}
    return GetLastError()==ERROR_FILE_NOT_FOUND;
}
bool verifyPortable(HANDLE verified) {
    LARGE_INTEGER bytes{};
    if(!GetFileSizeEx(verified,&bytes) || bytes.QuadPart<1024*1024 || bytes.QuadPart>96*1024*1024) return false;
    BCRYPT_ALG_HANDLE alg{}; BCRYPT_HASH_HANDLE hash{};
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) return false;
    bool ok=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)>=0;
    std::array<unsigned char, 64*1024> scratch;
    LONGLONG total=0;
    while(ok && total<bytes.QuadPart) {
        DWORD n{};
        ok=ReadFile(verified,scratch.data(),static_cast<DWORD>(scratch.size()),&n,nullptr)&&n&&
           BCryptHashData(hash,scratch.data(),n,0)>=0;
        total+=n;
    }
    std::array<unsigned char,32> got{};
    ok=ok&&total==bytes.QuadPart&&BCryptFinishHash(hash,got.data(),static_cast<ULONG>(got.size()),0)>=0&&got==portableSha;
    if(hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg,0);
    return ok;
}
void setup() {
    if(!endsWith(modulePath(nullptr),L"\\platform\\steam\\PBZ.exe")) return;
    HMODULE self{};
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&setup),&self)) return;
    const auto mod=parent(parent(modulePath(self)));
    if(mod.empty()||!endsWith(mod,L"\\MCStageBridge")) return;
    const auto opt=mod+L"\\early-renderdoc-010-once.txt";
    const auto dll=readConsent(opt);
    if(dll.empty()) {status(L"no valid one-run opt-in; disabled");return;}
    const auto dir=parent(parent(dll))+L"\\pbz_capture";
    if(!emptyCaptureDir(dir)) {status(L"capture directory missing or already contains a capture; disabled");return;}
    const auto dest=utf8(dir+L"\\PBZEarly");
    if(dest.empty()||!MoveFileExW(opt.c_str(),(opt+L".used").c_str(),MOVEFILE_WRITE_THROUGH)) {
        status(L"could not claim one-run opt-in; disabled");return;
    }
    if(!d3d12Early()) {status(L"D3D12 or RenderDoc already loaded at mod startup; skipped");return;}
    // Hold the verified image open without sharing write/delete through LoadLibraryEx.
    File readable{CreateFileW(dll.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)};
    if(!readable||!verifyPortable(readable.handle)){status(L"portable DLL integrity check failed; skipped");return;}
    if(!d3d12Early()){status(L"D3D12 or RenderDoc loaded during verification; skipped");return;}
    const HMODULE r=LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!r){status(L"portable DLL load failed; skipped");return;}
    // Keep the library loaded until process exit; the DLL owns its graphics instrumentation.
    const auto get=reinterpret_cast<GetRdApi>(GetProcAddress(r,"RENDERDOC_GetAPI"));
    void* api{};
    if(!get||get(rdApiVersion,&api)!=1||!api){status(L"RenderDoc API unavailable; do not trigger");return;}
    const auto& rd=*static_cast<RdApiPrefix*>(api);
    if(!rd.setFocusKeys||!rd.setCaptureKeys||!rd.unloadCrashHandler||!rd.setTemplate||!rd.getTemplate||!rd.maskOverlay||!rd.setOptionU32) {
        status(L"RenderDoc API incomplete; do not trigger");return;
    }
    rd.setFocusKeys(nullptr,0);
    rd.setCaptureKeys(nullptr,0);
    rd.maskOverlay(0,0);
    rd.unloadCrashHandler();
    if(rd.setOptionU32(hookIntoChildren,0)!=1){status(L"could not disable child hooks; do not trigger");return;}
    rd.setTemplate(dest.c_str());
    const char* applied=rd.getTemplate();
    auto normalized=[](std::string path){for(char& c:path) if(c=='/')c='\\';return path;};
    if(!applied||normalized(dest)!=normalized(applied)){status(L"capture path template mismatch; do not trigger");return;}
    status(L"ready for one PID-verified local capture; no hotkeys or child hooks");
}
class CaptureOnly final : public RC::CppUserModBase {
public:
    CaptureOnly() {
        ModName=STR("MCStageBridge");
        ModVersion=STR("0.0.10-early-rd-once");
        ModDescription=STR("One local PBZ graphics capture diagnostic, no bridge writes");
        ModAuthors=STR("ModCraft");
        try {setup();} catch(...) {status(L"diagnostic initialization failed; do not trigger");}
    }
};
}
extern "C" __declspec(dllexport) RC::CppUserModBase* start_mod() { return new CaptureOnly{}; }
extern "C" __declspec(dllexport) void uninstall_mod(RC::CppUserModBase* p) { delete p; }
#endif
