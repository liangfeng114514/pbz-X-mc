#include "StageFrameTraceBuild.hpp"
#if !defined(MCSTAGE_PBZ_EARLY_RD)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <Mod/CppUserModBase.hpp>
#include <DynamicOutput/DynamicOutput.hpp>
#include <atomic>
#include <mutex>
#include <cstdint>
#include "StageIpc.hpp"
#if defined(MCSTAGE_FRAME_TRACE) && (!defined(MCSTAGE_SCENE_PREVIEW) || !defined(MCSTAGE_LIVE))
#error MCSTAGE_FRAME_TRACE requires the existing live scene preview
#endif
#include "Compositor.hpp"
#if defined(MCSTAGE_HOST_SURFACE_IMPORT) && !defined(MCSTAGE_CAMERA_STREAM)
#error MCSTAGE_HOST_SURFACE_IMPORT requires the stream diagnostic
#endif
#if defined(MCSTAGE_CAMERA_STREAM) && !defined(MCSTAGE_HOST_CAMERA_MAILBOX)
#error MCSTAGE_CAMERA_STREAM requires the camera mailbox build
#endif
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
#if !defined(MCSTAGE_GBUFFER_TRACE) || !defined(MCSTAGE_HOST_VIEW_TRACE)
#error MCSTAGE_HOST_CAMERA_MAILBOX requires both read-only trace switches
#endif
#include "LocalCameraMailbox.hpp"
#if defined(MCSTAGE_SCENE_PREVIEW)
#if !defined(MCSTAGE_HOST_SURFACE_IMPORT) || !defined(MCSTAGE_SCENE_WRITE_CANDIDATE)
#error MCSTAGE_SCENE_PREVIEW requires a live boundary and surface inbox
#endif
#include "StageSurfaceDraw.hpp"
#if defined(MCSTAGE_FRAMEGEN_AUDIT)
#include "StagePresentAudit.hpp"
#endif
#if defined(MCSTAGE_LIVE)
#include "StagePoseTick.hpp"
#endif
#endif
#endif

#if defined(MCSTAGE_GBUFFER_TRACE)
#include <array>
#include <climits>
#include <unordered_map>
#include <unordered_set>
#include "StageSceneOpList.hpp"
namespace stage_trace_slots { unsigned rtv(); unsigned dsv(); unsigned bind(); unsigned pass(); unsigned barrier(); unsigned reset(); unsigned endpass(); unsigned execute(); unsigned signal(); unsigned wait(); }
#if defined(MCSTAGE_HOST_VIEW_TRACE)
#include "ValidatedViewUniform.hpp"
namespace stage_trace_slots { unsigned committedResource(); unsigned viewport(); unsigned graphicsCBV(); }
#endif
#endif

#pragma comment(lib, "user32.lib")

// Initial host-side proof: do not change actors, settings or resources. Use only a
// DXGI swap chain captured at creation with its explicitly supplied D3D12 queue.
namespace {
using Microsoft::WRL::ComPtr;
using Log = RC::LogLevel::LogLevel;
using Create = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
using CreateHwnd = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
using Present = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1 = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using Resize = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using Resize1 = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*);

template<class Fn> struct Tap {
    void** location{};
    Fn old{};
    Fn detour{};
    bool install(void** table, unsigned slot, Fn hook) {
        auto** loc = &table[slot];
        if (location) return location == loc;
        DWORD protect{};
        if (!VirtualProtect(loc, sizeof(void*), PAGE_READWRITE, &protect)) return false;
        void* before = *loc;
        old = reinterpret_cast<Fn>(before);
        detour = hook;
        bool replaced = old && old != hook &&
            InterlockedCompareExchangePointer(reinterpret_cast<PVOID volatile*>(loc), reinterpret_cast<PVOID>(hook), before) == before;
        DWORD ignored{};
        VirtualProtect(loc, sizeof(void*), protect, &ignored);
        if (replaced) location = loc;
        return replaced;
    }
    void restore() {
        if (!location) return;
        DWORD protect{};
        if (VirtualProtect(location, sizeof(void*), PAGE_READWRITE, &protect)) {
            InterlockedCompareExchangePointer(reinterpret_cast<PVOID volatile*>(location), reinterpret_cast<PVOID>(old), reinterpret_cast<PVOID>(detour));
            DWORD ignored{};
            VirtualProtect(location, sizeof(void*), protect, &ignored);
        }
        // Keep originals valid for callers that entered just before detachment.
    }
};

#if defined(MCSTAGE_GBUFFER_TRACE)
#if defined(MCSTAGE_HOST_VIEW_TRACE)
#include "ViewTrace.inl"
#endif
#include "GBufferTrace.inl"
#endif

struct Host {
    Tap<Create> factory;
    Tap<CreateHwnd> factoryHwnd;
    Tap<Present> present;
    Tap<Present1> present1;
    Tap<Resize> resize;
    Tap<Resize1> resize1;
    std::atomic<bool> active{false};
    std::mutex lock;
    IDXGISwapChain* chain{}; // DXGI owns the chain. Never keep a COM reference to it.
    HWND hwnd{};
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12DescriptorHeap> heap;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12Resource> inFlight;
#if defined(MCSTAGE_FRAMEGEN_AUDIT)
    stage::surface::PresentAudit outputAudit;
#endif
    UINT64 submitted{};
    stage::FrameSource frames;
    stage::GpuStage compositor;
    bool enabled{};
    bool probe{};
    bool focused{};
    bool reportedBackgroundDraw{};
    bool p7{},p8{},p9{};
    uint32_t inputSeq{static_cast<uint32_t>(GetTickCount64())};
    bool reported{};
    bool stageReported{};
    bool stageFailed{};
    bool opaqueReported{};
    bool failed{};

    bool resources() {
        if (list && allocator && heap && fence) return true;
        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        desc.NumDescriptors = 1;
        return SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(device.ReleaseAndGetAddressOf()))) &&
            SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(allocator.ReleaseAndGetAddressOf()))) &&
            SUCCEEDED(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(heap.ReleaseAndGetAddressOf()))) &&
            SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(fence.ReleaseAndGetAddressOf()))) &&
            SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(list.ReleaseAndGetAddressOf()))) &&
            SUCCEEDED(list->Close());
    }
    void retire(bool wait) {
        if (!inFlight || !fence) return;
        if (wait && fence->GetCompletedValue() < submitted) {
            HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (ev) {
                if (SUCCEEDED(fence->SetEventOnCompletion(submitted, ev))) WaitForSingleObject(ev, 1000);
                CloseHandle(ev);
            }
        }
        if (fence->GetCompletedValue() >= submitted) inFlight.Reset();
    }
    void draw(IDXGISwapChain* sc, UINT flags) {
        if (!active.load(std::memory_order_relaxed) || (flags & DXGI_PRESENT_TEST)) return;
        std::unique_lock guard(lock, std::try_to_lock);
        if (!guard || sc != chain || !queue || failed) return;
#if defined(MCSTAGE_GBUFFER_TRACE)
#if defined(MCSTAGE_FRAMEGEN_AUDIT)
        UINT auditType=0,auditEpoch=0;
#if defined(MCSTAGE_FRAME_TRACE)
        gbtrace::onPresent(hwnd,&auditType,&auditEpoch,sc);
#else
        gbtrace::onPresent(hwnd,&auditType,&auditEpoch);
#endif
        gbtrace::sceneops::OwnGuard own;
        outputAudit.sample(sc,queue.Get(),auditEpoch,auditType);
#elif defined(MCSTAGE_FRAME_TRACE)
        gbtrace::onPresent(hwnd,nullptr,nullptr,sc);
#else
        gbtrace::onPresent(hwnd);
#endif
#if defined(MCSTAGE_HOST_VIEW_TRACE)
        return; // Diagnostic-only build: disable F7/F8 and all bridge input.
#endif
#endif
        // Focus gates keyboard polling, not a visible window's live composition.
        const bool foreground = GetForegroundWindow() == hwnd;
        if (!foreground) {
            focused = false;
            if (!enabled || IsIconic(hwnd)) return;
        }
        const bool k7=foreground && (GetAsyncKeyState(VK_F7)&0x8000)!=0,
                   k8=foreground && (GetAsyncKeyState(VK_F8)&0x8000)!=0,
                   k9=foreground && (GetAsyncKeyState(VK_F9)&0x8000)!=0;
        if (focused && k7 && !p7) { probe=!probe; RC::Output::send<Log::Normal>(STR("[MCStageBridge] F7 probe {}\n"),probe?STR("ON"):STR("OFF")); }
        if (focused && k8 && !p8) {
            enabled=!enabled;
            reportedBackgroundDraw=false;
            if (!enabled) frames.close();
            RC::Output::send<Log::Normal>(STR("[MCStageBridge] F8 live stage {}\n"),enabled?STR("ON"):STR("OFF"));
        }
        if (enabled) {
            frames.update(GetTickCount64());
            if (frames.changed && !frames.current && !opaqueReported) {
                opaqueReported=true;
                RC::Output::send<Log::Warning>(STR("[MCStageBridge] rejected MC frame: background alpha not transparent\n"));
            }
            if (focused && k9 && !p9 && frames.current && GetForegroundWindow() == hwnd) {
                if (stage::requestAttack(++inputSeq)) RC::Output::send<Log::Normal>(STR("[MCStageBridge] sent native MC attack request {}\n"),inputSeq);
                else RC::Output::send<Log::Warning>(STR("[MCStageBridge] could not write the local attack request\n"));
            }
        }
        // A held key on the first present after refocus is latched, not fired.
        focused=foreground; p7=k7; p8=k8; p9=k9;
        retire(false);
        const bool live=enabled && frames.current && !stageFailed;
        const bool showProbe=foreground && probe;
        if ((!showProbe && !live) || inFlight) return;
        if (!resources()) { failed = true; RC::Output::send<Log::Error>(STR("[MCStageBridge] cannot initialize D3D12 probe resources\n")); return; }
        ComPtr<IDXGISwapChain3> sc3;
        ComPtr<ID3D12Resource> back;
        if (FAILED(sc->QueryInterface(IID_PPV_ARGS(sc3.GetAddressOf()))) ||
            FAILED(sc->GetBuffer(sc3->GetCurrentBackBufferIndex(), IID_PPV_ARGS(back.GetAddressOf())))) return;
        const auto d = back->GetDesc();
        if (d.Width < 320 || d.Height < 180 || d.SampleDesc.Count != 1 ||
            (d.Format != DXGI_FORMAT_B8G8R8A8_UNORM && d.Format != DXGI_FORMAT_R8G8B8A8_UNORM &&
             d.Format != DXGI_FORMAT_R10G10B10A2_UNORM && d.Format != DXGI_FORMAT_R16G16B16A16_FLOAT)) return;
        if (live && !compositor.initialize(device.Get(),d.Format)) {
            stageFailed=true;
            RC::Output::send<Log::Error>(STR("[MCStageBridge] frame compositor could not initialize\n"));
            if (!showProbe) return;
        }
        if (FAILED(allocator->Reset()) || FAILED(list->Reset(allocator.Get(), nullptr))) { failed = true; return; }
        const auto rtv = heap->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(back.Get(), nullptr, rtv);
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = back.Get();
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        list->ResourceBarrier(1, &b);
        constexpr D3D12_RECT lhs{40, 40, 130, 100};
        constexpr D3D12_RECT rhs{130, 40, 220, 100};
        constexpr float mint[]{0.06f, 0.78f, 0.54f, 1.f}, violet[]{0.65f, 0.15f, 0.80f, 1.f};
        const bool drewLive=live && !stageFailed;
        if (drewLive) compositor.draw(list.Get(),rtv,static_cast<unsigned>(d.Width),d.Height,frames.pixels.get(),frames.sequence);
        if (showProbe) {
            list->ClearRenderTargetView(rtv, mint, 1, &lhs);
            list->ClearRenderTargetView(rtv, violet, 1, &rhs);
        }
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        list->ResourceBarrier(1, &b);
        if (FAILED(list->Close())) { failed = true; return; }
        ID3D12CommandList* cmds[] = {list.Get()};
        queue->ExecuteCommandLists(1, cmds);
        inFlight = std::move(back);
        if (FAILED(queue->Signal(fence.Get(), ++submitted))) { failed = true; return; }
        if (drewLive && !foreground && !reportedBackgroundDraw) {
            reportedBackgroundDraw = true;
            RC::Output::send<Log::Normal>(STR("[MCStageBridge] live MC frame submitted while PBZ is unfocused\n"));
        }
        if (!reported) {
            reported = true;
            RC::Output::send<Log::Normal>(STR("[MCStageBridge] in-game back buffer was drawn on the captured D3D12 queue ({} x {})\n"), d.Width, d.Height);
        }
    }
};

// Keep hook storage alive to process exit. Native render probes are restart-only.
Host& host() { static auto* instance = new Host; return *instance; }
thread_local bool insidePresent = false;
struct OuterPresent {
    bool outer = !insidePresent;
    OuterPresent() { if (outer) insidePresent = true; }
    ~OuterPresent() { if (outer) insidePresent = false; }
};
HRESULT STDMETHODCALLTYPE present(IDXGISwapChain* sc, UINT sync, UINT flags) {
    OuterPresent scope;
    if (scope.outer) host().draw(sc, flags);
    return host().present.old(sc, sync, flags);
}
HRESULT STDMETHODCALLTYPE present1(IDXGISwapChain1* sc, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
    OuterPresent scope;
    if (scope.outer && (!p || (!p->DirtyRectsCount && !p->pScrollRect))) host().draw(sc, flags);
    return host().present1.old(sc, sync, flags, p);
}
HRESULT STDMETHODCALLTYPE resize(IDXGISwapChain* sc, UINT n, UINT w, UINT h, DXGI_FORMAT fmt, UINT f) {
    { std::lock_guard guard(host().lock); if (sc == host().chain) {
#if defined(MCSTAGE_CAMERA_STREAM)
        gbtrace::resized();
#endif
#if defined(MCSTAGE_FRAMEGEN_AUDIT)
        host().outputAudit.collect(true);
#endif
        host().retire(true);
    } }
    return host().resize.old(sc, n, w, h, fmt, f);
}
HRESULT STDMETHODCALLTYPE resize1(IDXGISwapChain3* sc, UINT n, UINT w, UINT h, DXGI_FORMAT fmt, UINT f, const UINT* mask, IUnknown* const* queues) {
    { std::lock_guard guard(host().lock); if (sc == host().chain) {
#if defined(MCSTAGE_CAMERA_STREAM)
        gbtrace::resized();
#endif
#if defined(MCSTAGE_FRAMEGEN_AUDIT)
        host().outputAudit.collect(true);
#endif
        host().retire(true);
        // ResizeBuffers1 can supply a different queue per buffer. Do not guess its ownership.
        if (queues) { host().enabled = false; host().failed = true; }
    } }
    return host().resize1.old(sc, n, w, h, fmt, f, mask, queues);
}
void discover(IDXGISwapChain* swap, IUnknown* supplied, HWND window) {
    if (!swap || !supplied || !window || !host().active.load(std::memory_order_acquire)) return;
    DWORD process{};
    RECT r{};
    GetWindowThreadProcessId(window, &process);
    if (process != GetCurrentProcessId() || !GetClientRect(window, &r) || r.right < 320 || r.bottom < 180) return;
    ComPtr<ID3D12CommandQueue> q;
    ComPtr<IDXGISwapChain3> s3;
    if (FAILED(supplied->QueryInterface(IID_PPV_ARGS(q.GetAddressOf()))) || q->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT ||
        FAILED(swap->QueryInterface(IID_PPV_ARGS(s3.GetAddressOf())))) return;
    auto& x = host();
    std::lock_guard guard(x.lock);
    if (x.chain) return;
    // The numbered slots are the documented DXGI inheritance order from dxgi.h, dxgi1_2.h and dxgi1_4.h.
    auto** t = *reinterpret_cast<void***>(s3.Get());
    if (!x.resize.install(t, 13, resize) || !x.resize1.install(t, 39, resize1) ||
        !x.present.install(t, 8, present) || !x.present1.install(t, 22, present1)) {
        RC::Output::send<Log::Warning>(STR("[MCStageBridge] could not attach to game swap chain\n")); return;
    }
    x.chain = s3.Get();
    x.hwnd = window;
    x.queue = std::move(q);
#if defined(MCSTAGE_GBUFFER_TRACE)
    gbtrace::attach(x.queue.Get());
#endif
#if defined(MCSTAGE_HOST_VIEW_TRACE)
    RC::Output::send<Log::Normal>(STR("[MCStageBridge] captured explicit D3D12 direct queue; F6 read-only view and queue trace\n"));
#else
    RC::Output::send<Log::Normal>(STR("[MCStageBridge] captured explicit D3D12 direct queue; F7 probe, F8 stage, F9 attack while PBZ is foreground\n"));
#endif
}
HRESULT STDMETHODCALLTYPE create(IDXGIFactory* f, IUnknown* q, DXGI_SWAP_CHAIN_DESC* d, IDXGISwapChain** s) {
    const auto hr = host().factory.old(f, q, d, s);
    if (SUCCEEDED(hr) && s && d) discover(*s, q, d->OutputWindow);
    return hr;
}
HRESULT STDMETHODCALLTYPE createHwnd(IDXGIFactory2* f, IUnknown* q, HWND hwnd, const DXGI_SWAP_CHAIN_DESC1* d, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs, IDXGIOutput* out, IDXGISwapChain1** s) {
    const auto hr = host().factoryHwnd.old(f, q, hwnd, d, fs, out, s);
    if (SUCCEEDED(hr) && s) discover(*s, q, hwnd);
    return hr;
}
void enableProbe() {
    auto& x = host();
    if (x.active.load(std::memory_order_acquire)) return;
    const HMODULE dxgi = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    using MakeFactory = HRESULT(WINAPI*)(UINT, REFIID, void**);
    const auto make = dxgi ? reinterpret_cast<MakeFactory>(GetProcAddress(dxgi, "CreateDXGIFactory2")) : nullptr;
    ComPtr<IDXGIFactory2> f;
    if (!make || FAILED(make(0, IID_PPV_ARGS(f.GetAddressOf())))) {
        RC::Output::send<Log::Warning>(STR("[MCStageBridge] DXGI factory unavailable\n")); return;
    }
    HMODULE keep{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&enableProbe), &keep)) return;
    auto** vt = *reinterpret_cast<void***>(f.Get());
    x.active.store(true, std::memory_order_release);
    const bool oldPath = x.factory.install(vt, 10, create);
    const bool hwndPath = x.factoryHwnd.install(vt, 15, createHwnd);
    RC::Output::send<Log::Normal>(STR("[MCStageBridge] DXGI creation taps: legacy={}, hwnd={}; waiting for PBZ swap chain\n"), oldPath, hwndPath);
}

class MCStageBridge final : public RC::CppUserModBase {
#if defined(MCSTAGE_LIVE)
    static inline std::remove_cv_t<decltype(RC::Unreal::Hook::ERROR_ID)> tickId=RC::Unreal::Hook::ERROR_ID;
    static inline std::atomic<DWORD> poseThread{};
    static stage::live::PoseTick& poseState(){static auto* state=new stage::live::PoseTick;return *state;}
#endif
public:
    MCStageBridge() {
        ModName = STR("MCStageBridge");
#if defined(MCSTAGE_HOST_VIEW_TRACE)
#if defined(MCSTAGE_IPC_TRACE) && defined(MCSTAGE_LIVE)
        ModVersion = STR("0.0.48-input-io-isolation-trace");
#elif defined(MCSTAGE_FRAME_TRACE)
        ModVersion = STR("0.0.46-frame-trace");
#elif defined(MCSTAGE_LIVE)
        ModVersion = STR("0.0.48-input-io-isolation");
#elif defined(MCSTAGE_HOST_SURFACE_IMPORT)
        ModVersion = STR("0.0.20-native-steve-preview");
#elif defined(MCSTAGE_CAMERA_STREAM)
        ModVersion = STR("0.0.15-camera-coverage-diagnostic");
#elif defined(MCSTAGE_HOST_CAMERA_MAILBOX)
        ModVersion = STR("0.0.13-scene-queue-camera-diagnostic");
#else
        ModVersion = STR("0.0.11-host-view-trace");
#endif
#elif defined(MCSTAGE_GBUFFER_TRACE)
        ModVersion = STR("0.0.8-gbuffer-queue-spans");
#else
        ModVersion = STR("0.0.3-alpha");
#endif
        ModDescription = STR("Minecraft live stage compositor prototype");
        ModAuthors = STR("ModCraft");
        // Not an Unreal hook: capture DXGI creation before the renderer starts.
#if defined(MCSTAGE_HOST_CAMERA_MAILBOX)
        viewtrace::initializeMailbox();
#endif
        enableProbe();
    }
#if defined(MCSTAGE_LIVE)
    void on_unreal_init() override {
        // enableProbe pins this image before setting active. The hook owns no Mod instance
        // and must remain available for one last game-thread restore on off-thread teardown.
        if(!host().active.load(std::memory_order_acquire)||tickId!=RC::Unreal::Hook::ERROR_ID)return;
        tickId=RC::Unreal::Hook::RegisterGameViewportClientTickPostCallback([](auto&, auto* viewport, float){
            if(!poseThread.load(std::memory_order_relaxed))poseThread.store(GetCurrentThreadId(),std::memory_order_relaxed);
            auto* context=host().active.load(std::memory_order_acquire)?reinterpret_cast<stage::live::PoseTick::Obj*>(viewport):nullptr;
            poseState().sample(context);
        },{});
    }
#endif
    ~MCStageBridge() override {
        auto& x = host();
        x.active.store(false, std::memory_order_release);
#if defined(MCSTAGE_LIVE)
        stage::live::requestPose(false);
        if(poseThread.load(std::memory_order_relaxed)==GetCurrentThreadId())poseState().clearSample();
#endif
        std::lock_guard guard(x.lock);
        x.factory.restore(); x.factoryHwnd.restore();
        x.present.restore(); x.present1.restore();
        x.resize.restore(); x.resize1.restore();
#if defined(MCSTAGE_GBUFFER_TRACE)
        gbtrace::detach();
#endif
#if defined(MCSTAGE_FRAMEGEN_AUDIT)
        x.outputAudit.collect(true);
#endif
        x.retire(true);
    }
};
}
extern "C" __declspec(dllexport) RC::CppUserModBase* start_mod() { return new MCStageBridge; }
extern "C" __declspec(dllexport) void uninstall_mod(RC::CppUserModBase* m) { delete m; }
#endif // !MCSTAGE_PBZ_EARLY_RD
