#pragma once
#include <array>
#include <cstdint>

namespace stage::live {
// All times are monotonic. A source reports each press once. A short
// cross-source correlation window reconciles parallel Win32 input paths.
struct ClickQueue {
    enum Source { Raw, Legacy, Held };
    struct Edge { uint64_t at{}; unsigned sources{}; };
    static constexpr uint64_t ageMs=200, duplicateMs=35;
    std::array<Edge,16> queue{}, recent{};
    unsigned size{}, next{}, total{}, forwarded{};
    std::array<unsigned,3> bySource{};
    bool held{}, ready{}, covered{};
    uint64_t heldAt{};

    constexpr void clear(){size=next=0;recent={};held=ready=covered=false;heldAt=0;}
    constexpr void press(Source source,uint64_t now){
        const unsigned bit=1u<<source;
        ++bySource[source];
        for(unsigned i=1;i<=recent.size();++i){
            auto& e=recent[(next+recent.size()-i)%recent.size()];
            if(!e.sources||now<e.at||now-e.at>duplicateMs)break;
            if(!(e.sources&bit)){e.sources|=bit;return;}
            // A later press already reported by this source is not a duplicate
            // of an older edge with a missing source.
            break;
        }
        const Edge event{now,bit};
        recent[next]=event;next=(next+1)%recent.size();++total;
        if(size<queue.size())queue[size++]=event;
    }
    constexpr unsigned sample(bool live,bool permit,bool down,uint64_t now){
        if(!live){clear();return 0;}
        if(!down){ready=true;covered=false;heldAt=0;}
        else if(ready){
            if(!held){
                heldAt=now;
                const auto& e=recent[(next+recent.size()-1)%recent.size()];
                covered=e.sources&&now>=e.at&&now-e.at<=duplicateMs;
            }
            if(!covered&&now>=heldAt&&now-heldAt>=duplicateMs){
                const auto& e=recent[(next+recent.size()-1)%recent.size()];
                if(!e.sources||e.at<heldAt)press(Held,now);
                covered=true;
            }
        }
        held=down;
        unsigned n=0,remaining=0;
        for(unsigned i=0;i<size;++i)if(now>=queue[i].at&&now-queue[i].at<ageMs){
            if(permit)++n;
            else queue[remaining++]=queue[i];
        }
        size=remaining;forwarded+=n;return n;
    }
};
}
