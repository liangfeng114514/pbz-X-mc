#pragma once
#include "CameraMailbox.hpp"
#include <optional>
#include <utility>

namespace stage::view {
// Single latest input, with an ordered withdrawal independent of the queued sample.
// The caller holds its short queue mutex, never while performing file I/O.
template<class T> class InputPublication {
    uint64_t session{}, revision{};
    std::optional<T> pending;
public:
    constexpr void select(uint64_t next){
        if(next==session)return;
        session=next;++revision;pending.reset();
    }
    constexpr void retract(uint64_t expected){
        if(!expected||expected!=session)return;
        ++revision;pending.reset();
    }
    constexpr bool offer(T next){
        if(!session||next.session!=session)return false;
        pending=std::move(next);return true;
    }
    constexpr bool work(uint64_t observed) const{return observed!=revision||pending.has_value();}
    constexpr uint64_t version() const{return revision;}
    constexpr auto take(){return std::exchange(pending,std::nullopt);}
    constexpr bool current(uint64_t expected,uint64_t observed,uint64_t stamp,uint64_t now) const{
        return expected&&session==expected&&revision==observed&&stamp&&now>=stamp&&now-stamp<maxCameraAgeMs;
    }
};
}
