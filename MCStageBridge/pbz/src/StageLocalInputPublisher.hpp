#pragma once
#include "StageInputPublication.hpp"
#include "StageIpc.hpp"
#include "StageLiveProtocol.hpp"
#include "StagePawnPose.hpp"
#include <condition_variable>
#include <locale>
#include <mutex>
#include <sstream>
#include <thread>
#if defined(MCSTAGE_IPC_TRACE)
#include "StageIpcTrace.hpp"
#endif

namespace stage::view {
class LocalInputPublisher {
public:
    struct Frame {
        std::wstring path;
        uint64_t session{},stamp{},poseStamp{};
        live::PoseIdentity identity;
        unsigned buttons{},attacks{};
        float yaw{},facing{};
#if defined(MCSTAGE_IPC_TRACE)
        std::shared_ptr<stage::ipctrace::Trace> trace;
        uint64_t view{};
#endif
    };
private:
    std::mutex mutex;
    std::condition_variable ready;
    std::thread worker;
    InputPublication<Frame> queue;
    bool stopping{};

    bool eligible(const Frame& f,uint64_t revision){
        if(!f.identity.valid()||f.identity!=live::activeIdentity()||!live::focused())return false;
        const auto now=cameraUnixMs();
        if(!live::fresh(now,f.poseStamp))return false;
        std::lock_guard lock(mutex);
        return !stopping&&queue.current(f.session,revision,f.stamp,now);
    }
    // Only this worker writes or deletes .input / .input.tmp. A stalled old
    // write cannot overwrite a newer write; recheck validity before and after
    // the atomic rename, without blocking either of the producer threads.
    bool publish(Frame& f,uint64_t revision,std::wstring& visible){
        if(!eligible(f,revision))return false;
        std::ostringstream row;row.imbue(std::locale::classic());
        row<<"MCI2 "<<f.session<<' '<<f.stamp<<' '<<f.buttons<<' '<<f.attacks<<' '<<f.yaw<<' '<<f.facing;
        const auto data=row.str();const auto tmp=f.path+L".tmp";
        HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE)return false;
        DWORD n{};const bool ok=WriteFile(h,data.data(),static_cast<DWORD>(data.size()),&n,nullptr)&&n==data.size();
        CloseHandle(h);
        if(!ok||!eligible(f,revision)||!MoveFileExW(tmp.c_str(),f.path.c_str(),MOVEFILE_REPLACE_EXISTING)){
            DeleteFileW(tmp.c_str());return false;
        }
        visible.swap(f.path);
        if(eligible(f,revision))return true;
        DeleteFileW(visible.c_str());return false;
    }
    void run(){
        uint64_t observed{};
        std::wstring visible;
        for(;;){
            std::optional<Frame> frame;
            bool remove=false;
            {
                std::unique_lock lock(mutex);
                ready.wait(lock,[&]{return stopping||queue.work(observed);});
                if(stopping)break;
                remove=observed!=queue.version();observed=queue.version();
                frame=queue.take();
            }
            if(remove&&!visible.empty()){
                DeleteFileW(visible.c_str());visible.clear();
            }
            if(!frame)continue;
#if defined(MCSTAGE_IPC_TRACE)
            using stage::ipctrace::Phase;
            const stage::ipctrace::Sample timing{frame->trace.get(),frame->stamp,frame->view};
            timing.note(Phase::inputBegin);
#endif
            bool ok=false;
            try{ok=publish(*frame,observed,visible);}catch(...){}
#if defined(MCSTAGE_IPC_TRACE)
            timing.note(Phase::inputEnd,ok);
#endif
        }
        if(!visible.empty())DeleteFileW(visible.c_str());
    }
public:
    ~LocalInputPublisher(){stop();}
    void start(){worker=std::thread([this]{run();});}
    void select(uint64_t session){
        {std::lock_guard lock(mutex);queue.select(session);}
        ready.notify_one();
    }
    void retract(uint64_t session){
        {std::lock_guard lock(mutex);queue.retract(session);}
        ready.notify_one();
    }
    void offer(Frame frame){
        {std::lock_guard lock(mutex);if(stopping||!queue.offer(std::move(frame)))return;}
        ready.notify_one();
    }
    void stop(){
        {std::lock_guard lock(mutex);stopping=true;queue.select(0);}
        ready.notify_one();if(worker.joinable())worker.join();
    }
};
}
