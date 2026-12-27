#pragma once
#include <cstdint>

namespace stage::live {
struct PoseIdentity {
    uint64_t epoch{}, pawn{};
    constexpr bool valid() const {return epoch&&pawn;}
    constexpr bool operator==(const PoseIdentity&) const = default;
};
constexpr bool poseSessionValid(uint64_t epoch,uint64_t revoked) {return epoch&&epoch!=revoked;}
constexpr uint64_t visibilityLeaseMs=2000;
struct AttackLatch {
    unsigned count{};
    bool down{},armed{};
    constexpr void sample(bool mouse,bool permitted){
        if(!permitted)armed=false;
        else if(!mouse)armed=true;
        else if(armed&&!down)++count;
        down=mouse;
    }
};
struct VisibilityProof {
    PoseIdentity identity{};
    uint64_t stamp{};
    constexpr bool visible(PoseIdentity current,uint64_t now) const {
        return current.valid()&&identity==current&&stamp&&now>=stamp&&now-stamp<visibilityLeaseMs;
    }
    // Only positive occlusion queries renew the lease, never an older surface.
    constexpr VisibilityProof accept(PoseIdentity current,PoseIdentity reported,uint64_t when,bool pixels) const {
        if(!pixels||!when||!current.valid()||reported!=current)return *this;
        if(identity==reported&&when<=stamp)return *this;
        return {reported,when};
    }
};
}
