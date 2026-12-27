#pragma once
#include "StageCalibration.hpp"
#include "StageVisibility.hpp"
#include <atomic>
#include <memory>
#include <Windows.h>

namespace stage::live {
using view::Vector3;
struct PawnPose {Vector3 feet{},facing{};uint64_t stamp{};PoseIdentity identity{};};
inline std::atomic_bool poseWanted{}, nativeFrameGen2x{};
inline std::atomic<uintptr_t> poseWindow{};
inline std::atomic<uint64_t> liveSession{}; // F6 render session id shared with the Minecraft side
inline std::atomic_bool blockOwnInput{}; // foreground pawn owns no own combat/locomotion input during a live session
inline std::atomic<uint64_t> poseEpoch{},revokedPoseEpoch{},pawnLineage{1};
inline std::atomic<std::shared_ptr<const PawnPose>> pawnPose;
inline std::atomic<std::shared_ptr<const VisibilityProof>> drawProof;
inline void requestPose(bool on,uintptr_t window=0){
    poseWanted.store(false,std::memory_order_release);
    nativeFrameGen2x.store(false,std::memory_order_release);
    pawnPose.store({},std::memory_order_release);
    poseEpoch.fetch_add(1,std::memory_order_acq_rel);
    poseWindow.store(on?window:0,std::memory_order_release);
    if(on&&window)poseWanted.store(true,std::memory_order_release);
}
inline PoseIdentity activeIdentity(){
    if(!poseWanted.load(std::memory_order_acquire))return {};
    const auto epoch=poseEpoch.load(std::memory_order_acquire);
    if(!poseSessionValid(epoch,revokedPoseEpoch.load(std::memory_order_acquire)))return {};
    return {epoch,pawnLineage.load(std::memory_order_acquire)};
}
inline bool poseRevoked(){
    const auto epoch=poseEpoch.load(std::memory_order_acquire);
    return epoch&&epoch==revokedPoseEpoch.load(std::memory_order_acquire);
}
inline bool focused(){
    const auto window=poseWindow.load(std::memory_order_acquire);
    return window&&window==reinterpret_cast<uintptr_t>(GetForegroundWindow());
}
// Only the trace-lock owner publishes proof, from a retired GPU readback.
inline void drewPawn(PoseIdentity identity,uint64_t stamp,bool anyPixels){
    if(!anyPixels)return;
    const auto current=activeIdentity();
    if(!current.valid()||current!=identity)return;
    const auto old=drawProof.load(std::memory_order_acquire);
    const auto next=(old?*old:VisibilityProof{}).accept(current,identity,stamp,true);
    if(next.stamp&&(!old||next.identity!=old->identity||next.stamp!=old->stamp))
        drawProof.store(std::make_shared<VisibilityProof>(next),std::memory_order_release);
}
inline bool hasDrawnPawn(PoseIdentity identity,uint64_t now){
    const auto proof=drawProof.load(std::memory_order_acquire);
    return proof&&proof->visible(identity,now);
}
inline std::shared_ptr<const PawnPose> currentPose(uint64_t now){
    auto p=pawnPose.load(std::memory_order_acquire);
    if(!p||p->identity!=activeIdentity()||now<p->stamp||now-p->stamp>=500)return {};
    return p;
}
}
