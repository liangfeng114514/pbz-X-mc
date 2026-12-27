#pragma once
#include <array>
#include <cstdint>
#include <optional>

namespace stage::live {
constexpr unsigned count=6;
constexpr uint64_t maxReady=(uint64_t{1}<<52)-1;
constexpr uint64_t viewAgeMs=500;
// Each OS object has an independent, alternating timeline. Odd: GL complete.
// Even: D3D12 has no remaining references that could submit or read this image.
constexpr bool offered(uint64_t expectedEven,uint64_t message) {
    return expectedEven<maxReady && !(expectedEven&1) && message==expectedEven+1;
}
constexpr bool completed(uint64_t value,uint64_t message){
    return (message&1) && message<=maxReady && value==message;
}
constexpr bool returnable(uint64_t value,uint64_t message,bool readerAlive){
    return !readerAlive && completed(value,message);
}
constexpr bool fresh(uint64_t now,uint64_t when){return when&&now>=when&&now-when<viewAgeMs;}
}
