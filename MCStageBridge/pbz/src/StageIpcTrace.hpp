#pragma once
#include <Windows.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <ostream>

// Optional timing only. Each worker has a separate single-producer lane.
// No I/O or waits when recording; only the stop-time reader merges lanes.
namespace stage::ipctrace {
enum class Phase : unsigned {
    dequeue, anchorBegin, anchorEnd, anchorMissing, sampleAge, poseGuard,
    cameraInvalid, encodeFailed, tempOpenBegin, tempOpenEnd, tempWriteBegin,
    tempWriteEnd, replaceBegin, replaceEnd, cleanupBegin, cleanupEnd,
    inputBegin, inputEnd, inboxBegin, inboxEnd, exception
};
inline constexpr const char* name(Phase p){
    constexpr const char* names[]{"dequeue","anchor_begin","anchor_end","anchor_missing","sample_age","pose_guard",
        "camera_invalid","encode_failed","temp_open_begin","temp_open_end","temp_write_begin","temp_write_end",
        "replace_begin","replace_end","cleanup_begin","cleanup_end","input_begin","input_end","inbox_begin","inbox_end","exception"};
    return names[static_cast<unsigned>(p)];
}
inline uint64_t utcUs(){
    FILETIME ft{};GetSystemTimePreciseAsFileTime(&ft);
    return (((uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime)-116444736000000000ULL)/10;
}
struct Event {
    uint64_t utc{}, sample{}, view{};
    Phase phase{};
    int value{};
};
class Trace {
    template<size_t N> struct Lane {
        std::array<Event,N> events;
        std::atomic<size_t> used{};
        void add(Event row){
            const auto n=used.load(std::memory_order_relaxed);
            if(n<N){events[n]=row;used.store(n+1,std::memory_order_release);}
        }
        size_t snapshot() const{return used.load(std::memory_order_acquire);}
    };
    static constexpr size_t cameraCapacity=32768,inputCapacity=8192;
    Lane<cameraCapacity> camera;
    Lane<inputCapacity> input;
public:
    struct Snapshot {
        size_t camera,input;
        size_t count() const{return camera+input;}
        bool full() const{return camera==cameraCapacity||input==inputCapacity;}
    };
    const uint64_t capture;
    explicit Trace(uint64_t started):capture(started){}
    Trace(const Trace&)=delete;
    Trace& operator=(const Trace&)=delete;
    void add(Event row){
        if(row.phase==Phase::inputBegin||row.phase==Phase::inputEnd)input.add(row);
        else camera.add(row);
    }
    Snapshot snapshot() const{return {camera.snapshot(),input.snapshot()};}
    void write(std::ostream& out,Snapshot end) const {
        out<<"capture_ms,utc_us,sample_ms,view,phase,value\n";
        for(size_t c=0,i=0;c<end.camera||i<end.input;){
            const bool fromCamera=i==end.input||(c<end.camera&&camera.events[c].utc<=input.events[i].utc);
            const auto& e=fromCamera?camera.events[c++]:input.events[i++];
            out<<capture<<','<<e.utc<<','<<e.sample<<','<<e.view<<','<<name(e.phase)<<','<<e.value<<'\n';
        }
    }
};
inline auto& active(){static std::atomic<std::shared_ptr<Trace>> value;return value;}
inline void arm(uint64_t capture){
    try{active().store(std::make_shared<Trace>(capture),std::memory_order_release);}catch(...){}
}
inline auto ticket(){return active().load(std::memory_order_acquire);}
inline auto stop(){return active().exchange({},std::memory_order_acq_rel);}
struct Sample {
    Trace* trace{};
    uint64_t stamp{}, view{};
    void note(Phase p,int value=0) const {if(trace)trace->add({utcUs(),stamp,view,p,value});}
};
}
