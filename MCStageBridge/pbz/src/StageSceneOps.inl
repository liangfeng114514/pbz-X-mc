// Included inside gbtrace after boundary and before OM/Begin/End hooks.
// These taps observe a possible tail boundary without touching the game's state.
namespace sceneops {
inline thread_local bool own=false;
struct OwnGuard {bool prior=own;OwnGuard(){own=true;}~OwnGuard(){own=prior;}};
void work(ID3D12GraphicsCommandList* c) noexcept {
    auto& x=trace();
    if(own||!x.armed.load(std::memory_order_relaxed)||!boundary::hasColorTail.load(std::memory_order_relaxed))return;
    std::lock_guard g(x.m);
    if(x.armed.load(std::memory_order_relaxed))boundary::afterGpu(reinterpret_cast<uintptr_t>(c));
}
void hazard(ID3D12GraphicsCommandList* c) noexcept {
    work(c);
    auto& x=trace();if(own||!x.armed.load(std::memory_order_relaxed))return;
    std::lock_guard g(x.m);if(x.armed.load(std::memory_order_relaxed))boundary::unsafeBarrier();
}
template<auto Member,bool IsHazard=false> struct TapOp;
template<class C,class... A,void(STDMETHODCALLTYPE C::*Member)(A...),bool IsHazard>
struct TapOp<Member,IsHazard> {
    using Fn=void(STDMETHODCALLTYPE*)(C*,A...);
    static inline Tap<Fn> tap;
    static void STDMETHODCALLTYPE hook(C* object,A... arg){
        if constexpr(IsHazard)hazard(object);else work(object);
        tap.old(object,arg...);
    }
    static bool install(void** vt,unsigned slot){return tap.install(vt,slot,hook);}
    static void restore(){tap.restore();}
};
using Base=ID3D12GraphicsCommandList;
using V1=ID3D12GraphicsCommandList1;
using V2=ID3D12GraphicsCommandList2;
using V4=ID3D12GraphicsCommandList4;
using V6=ID3D12GraphicsCommandList6;
using V7=ID3D12GraphicsCommandList7;
static bool attach(ID3D12GraphicsCommandList* raw){
    ComPtr<Base> BasePtr(raw);
    ComPtr<V1> V1Ptr;ComPtr<V2> V2Ptr;ComPtr<V4> V4Ptr;ComPtr<V6> V6Ptr;ComPtr<V7> V7Ptr;
    BasePtr.As(&V1Ptr);BasePtr.As(&V2Ptr);BasePtr.As(&V4Ptr);BasePtr.As(&V6Ptr);BasePtr.As(&V7Ptr);
    bool full=true;
#define STAGE_OP_ATTACH(cls,slot,m,unsafe) \
    if(cls##Ptr)full=TapOp<&cls::m,unsafe>::install(*reinterpret_cast<void***>(cls##Ptr.Get()),::stage_scene_slots::slot())&&full;
    PBZ_STAGE_OPS(STAGE_OP_ATTACH)
#undef STAGE_OP_ATTACH
    return full;
}
static void detach(){
#define STAGE_OP_DETACH(cls,slot,m,unsafe) TapOp<&cls::m,unsafe>::restore();
    PBZ_STAGE_OPS(STAGE_OP_DETACH)
#undef STAGE_OP_DETACH
}
} // namespace sceneops
