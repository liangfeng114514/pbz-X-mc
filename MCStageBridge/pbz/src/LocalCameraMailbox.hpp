#pragma once
#include "StageIpc.hpp"
#include "CameraMailbox.hpp"
#if defined(MCSTAGE_IPC_TRACE)
#include "StageIpcTrace.hpp"
#endif
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
#include "PbzSurfaceInbox.hpp"
#endif
#include <DynamicOutput/DynamicOutput.hpp>
#if defined(MCSTAGE_LIVE)
#include "StagePawnPose.hpp"
#include "StageLocalInputPublisher.hpp"
#include "StageMouseInput.hpp"
#endif
#include <bcrypt.h>
#include <condition_variable>
#include <fstream>
#include <filesystem>
#include <mutex>
#include <thread>
#pragma comment(lib,"bcrypt.lib")

namespace stage::view {
class LocalCameraMailbox {
    std::mutex mutex;
    std::condition_variable ready;
    std::thread worker;
    bool stopped=false;
#if defined(MCSTAGE_CAMERA_STREAM)
    bool withdraw=false;
#endif
    struct Sample { MatchedStageView view; uint64_t stamp,session;
#if defined(MCSTAGE_LIVE)
        unsigned buttons{},attacks{};std::shared_ptr<const stage::live::PawnPose> pose;
#endif
#if defined(MCSTAGE_IPC_TRACE)
        std::shared_ptr<stage::ipctrace::Trace> timing;
#endif
    };
    std::optional<Sample> newest;
    uint64_t renderSession{};
    HANDLE owner=INVALID_HANDLE_VALUE;
    std::wstring path,temp,calibration;
#if defined(MCSTAGE_LIVE)
    unsigned buttons{}, attackCount{};
    std::wstring inputPath; // Camera-worker owned; never used as mutable input-worker state.
    LocalInputPublisher inputPublisher;
    static bool held(int key){return (GetAsyncKeyState(key)&0x8000)!=0;}
    std::wstring findInputPath(){
        const auto cfg=stage::localFile((L"surface-host-"+std::to_wstring(GetCurrentProcessId())+L".txt").c_str());
        std::ifstream in(std::filesystem::path(cfg),std::ios::binary);
        std::array<char,39> b{};in.read(b.data(),b.size());
        if(in.gcount()!=38||!in.eof()||in.bad())return {};
        std::string_view s(b.data(),38);
        if(!s.starts_with("MCSP2 ")||s.back()!='0')return {};
        for(char c:s.substr(6))if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return {};
        const auto name=L"surface-"+std::wstring(s.begin()+6,s.end())+L".input";
        return stage::localFile(name.c_str());
    }
#endif

    bool write(const MailboxWire& data
#if defined(MCSTAGE_IPC_TRACE)
        ,const stage::ipctrace::Sample& timing
#endif
    ){
#if defined(MCSTAGE_IPC_TRACE)
        using stage::ipctrace::Phase;
        timing.note(Phase::tempOpenBegin);
#endif
        HANDLE h=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
#if defined(MCSTAGE_IPC_TRACE)
        timing.note(Phase::tempOpenEnd,h!=INVALID_HANDLE_VALUE);
#endif
        if(h==INVALID_HANDLE_VALUE)return false;
        DWORD n{};
#if defined(MCSTAGE_IPC_TRACE)
        timing.note(Phase::tempWriteBegin);
#endif
        const bool ok=WriteFile(h,data.data(),static_cast<DWORD>(data.size()),&n,nullptr)&&n==data.size();
        CloseHandle(h);
#if defined(MCSTAGE_IPC_TRACE)
        timing.note(Phase::tempWriteEnd,ok);
#endif
        if(ok){
#if defined(MCSTAGE_IPC_TRACE)
            timing.note(Phase::replaceBegin);
#endif
            const bool replaced=MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)!=0;
#if defined(MCSTAGE_IPC_TRACE)
            timing.note(Phase::replaceEnd,replaced);
#endif
            if(replaced)return true;
        }
#if defined(MCSTAGE_IPC_TRACE)
        timing.note(Phase::cleanupBegin);
#endif
        DeleteFileW(temp.c_str());
#if defined(MCSTAGE_IPC_TRACE)
        timing.note(Phase::cleanupEnd);
#endif
        return false;
    }
    std::optional<AnchorPair> loadAnchor(){
        std::ifstream in(std::filesystem::path(calibration),std::ios::binary);
        if(!in)return {};
        std::array<char,513> text{};in.read(text.data(),text.size());
        const auto n=in.gcount();
        if(!in.eof()||in.bad()||n<=0||n>512)return {};
        return readCameraAnchors({text.data(),static_cast<size_t>(n)});
    }
    void run(){
        uint64_t session=0;
#if defined(MCSTAGE_LIVE)
        float facingDeg{};
        bool facingValid{};
#endif
        std::optional<AnchorPair> anchor;
        CameraSequencer sequence;
        for(;;){
            std::optional<Sample> sample;
            {
                std::unique_lock lock(mutex);
                ready.wait(lock,[&]{return stopped||newest.has_value()
#if defined(MCSTAGE_CAMERA_STREAM)
                    ||withdraw
#endif
                    ;});
                if(stopped)return;
#if defined(MCSTAGE_CAMERA_STREAM)
                // The single worker orders mailbox withdrawal after earlier writes
                // and before any queued sample from a freshly armed session.
                if(withdraw){
                    withdraw=false;lock.unlock();
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
                    stage::surface::inbox().reset();
#endif
#if defined(MCSTAGE_LIVE)
                    inputPath.clear();
#endif
                    DeleteFileW(path.c_str());continue;
                }
#endif
                sample=newest;newest.reset();
            }
#if defined(MCSTAGE_IPC_TRACE)
            using stage::ipctrace::Phase;
            stage::ipctrace::Sample timing{sample->timing.get(),sample->stamp};
            timing.note(Phase::dequeue);
#endif
            try {
                if(sample->session!=session){
                    session=sample->session;sequence.start(session);anchor.reset();
#if defined(MCSTAGE_LIVE)
                    facingValid=false;
#endif
#if defined(MCSTAGE_IPC_TRACE)
                    timing.note(Phase::anchorBegin);
#endif
                    anchor=loadAnchor();
#if defined(MCSTAGE_LIVE)
                    inputPath=findInputPath();
#endif
                    RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageCamera] Anchor available={} for session {}\n"),bool(anchor),session);
#if defined(MCSTAGE_IPC_TRACE)
                    timing.note(Phase::anchorEnd,bool(anchor));
#endif
                }
                const auto now=cameraUnixMs();
                if(!anchor||now<sample->stamp||now-sample->stamp>=maxCameraAgeMs){
#if defined(MCSTAGE_IPC_TRACE)
                    timing.note(anchor?Phase::sampleAge:Phase::anchorMissing,now<sample->stamp);
#endif
                    continue;
                }
                auto use=*anchor;
#if defined(MCSTAGE_LIVE)
                if(!inputPath.empty()){
                    if(!sample->pose||sample->pose->identity!=stage::live::activeIdentity()||
                       !stage::live::focused()||!stage::live::fresh(now,sample->pose->stamp)){
#if defined(MCSTAGE_IPC_TRACE)
                        timing.note(Phase::poseGuard,bool(sample->pose));
#endif
                        inputPublisher.retract(sample->session);continue;
                    }
                    use.pbzFeetCm=sample->pose->feet;
                }
#endif
                const auto packet=sequence.make(sample->view,use);
                if(!packet){
#if defined(MCSTAGE_IPC_TRACE)
                    timing.note(Phase::cameraInvalid);
#endif
                    continue;
                }
                const auto data=encodeCamera(*packet);
#if defined(MCSTAGE_IPC_TRACE)
                timing.view=packet->request.view;
                if(!data)timing.note(Phase::encodeFailed);
#endif
                if(data&&write(mailboxMessage(sample->stamp,*data)
#if defined(MCSTAGE_IPC_TRACE)
                    ,timing
#endif
                )) {
                    const auto& id=packet->request;
#if defined(MCSTAGE_LIVE)
                    if(!inputPath.empty()&&sample->pose&&sample->pose->identity==stage::live::activeIdentity()&&stage::live::focused()){
                        const auto heading=pbzDirectionToMc(use,sample->pose->facing);
                        if(!facingValid){
                            facingDeg=float(std::atan2(-heading[0],heading[2])*180/std::numbers::pi);
                            facingValid=true;
                        }
                        // The foreground pawn is position-driven while live and its own rotation is
                        // frozen, so carry the live heading instead of the stale pre-F6 forward
                        // vector: follow the camera yaw while moving, hold the last heading when idle.
                        if((sample->buttons&15)!=0)facingDeg=packet->anglesDegrees[0];
                        try{
                            inputPublisher.offer({inputPath,sample->session,sample->stamp,sample->pose->stamp,
                                sample->pose->identity,sample->buttons,sample->attacks,packet->anglesDegrees[0],facingDeg
#if defined(MCSTAGE_IPC_TRACE)
                                ,sample->timing,id.view
#endif
                            });
                        }catch(...){} // Input handoff must not suppress the receipt scan.
                        if(id.view==1||id.view%120==0)
                            RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageCamera] input heading session={} view={} cameraYaw={:.2f} facing={:.2f} buttons={}\n"),
                                sample->session,id.view,packet->anglesDegrees[0],facingDeg,sample->buttons);
                    }
                    if(id.view==1||id.view%120==0)
#endif
                    RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageCamera] Published session={} view={} surface={} {}x{}\n"),
                         id.session,id.view,id.surface,id.width,id.height);
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
#if defined(MCSTAGE_IPC_TRACE)
                    timing.note(Phase::inboxBegin);
#endif
                    stage::surface::inbox().sent(*packet,sample->view,use,sample->stamp,cameraUnixMs()
#if defined(MCSTAGE_LIVE)
                        ,sample->pose?sample->pose->identity:stage::live::PoseIdentity{}
#endif
                    );
#if defined(MCSTAGE_IPC_TRACE)
                    timing.note(Phase::inboxEnd);
#endif
#endif
                }
            }catch(...){
#if defined(MCSTAGE_IPC_TRACE)
                timing.note(Phase::exception);
#endif
                anchor.reset();
            }
        }
    }
public:
    ~LocalCameraMailbox(){stop();}
    bool initialize(){
        try{
            calibration=stage::localFile(L"camera-anchor.v1.txt");
            path=stage::localFile(L"camera.v1.mcb");
            if(calibration.empty()||path.empty())return false;
            temp=path+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
            const auto lock=stage::localFile(L"camera.v1.lock");
            owner=CreateFileW(lock.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(owner==INVALID_HANDLE_VALUE)return false;
#if defined(MCSTAGE_LIVE)
            inputPublisher.start();
#endif
            worker=std::thread([this]{run();});return true;
        }catch(...){stop();return false;}
    }
    bool arm(){
        renderSession=0;
#if defined(MCSTAGE_LIVE)
        buttons=attackCount=0;
        stage::live::liveSession.store(0,std::memory_order_release);
        inputPublisher.select(0);
#endif
        if(BCryptGenRandom(nullptr,reinterpret_cast<PUCHAR>(&renderSession),sizeof(renderSession),BCRYPT_USE_SYSTEM_PREFERRED_RNG)!=0){renderSession=0;return false;}
        renderSession&=0x7fffffffffffffffULL;
#if defined(MCSTAGE_LIVE)
        inputPublisher.select(renderSession);
        stage::live::liveSession.store(renderSession,std::memory_order_release);
#endif
        return renderSession!=0;
    }
#if defined(MCSTAGE_LIVE)
    // Mouse edges come from the PBZ input readers; held state is a bounded backup.
    void sampleInput(bool confirmed){
        if(!renderSession)return;
        const bool alive=stage::live::focused()&&bool(stage::live::currentPose(cameraUnixMs()));
        const bool permitted=confirmed&&alive;
        stage::live::MouseCapture::instance().take(permitted,alive,held(VK_LBUTTON),attackCount);
        buttons=permitted?((held('W')?1:0)|(held('A')?2:0)|(held('S')?4:0)|(held('D')?8:0)|
            (held(VK_SPACE)?16:0)|((held(VK_LSHIFT)||held(VK_LCONTROL))?32:0)):0;
    }
#endif
    bool offer(const MatchedStageView& v,uint64_t stamp){
        const auto now=cameraUnixMs();
        if(!renderSession||!stamp||now<stamp||now-stamp>=maxCameraAgeMs)return false;
        std::unique_lock lock(mutex,std::try_to_lock);
        if(!lock||stopped)return false;
        newest=Sample{v,stamp,renderSession
#if defined(MCSTAGE_LIVE)
            ,buttons,attackCount,stage::live::currentPose(now)
#endif
#if defined(MCSTAGE_IPC_TRACE)
            ,stage::ipctrace::ticket()
#endif
        };ready.notify_one();
        return true;
    }
#if defined(MCSTAGE_CAMERA_STREAM)
    void disarm(){
        renderSession=0;
#if defined(MCSTAGE_LIVE)
        stage::live::liveSession.store(0,std::memory_order_release);
#endif
#if defined(MCSTAGE_LIVE)
        inputPublisher.select(0);
#endif
        {std::lock_guard lock(mutex);newest.reset();withdraw=true;}
        ready.notify_one();
    }
#endif
    void stop(){
        {std::lock_guard lock(mutex);stopped=true;newest.reset();}
#if defined(MCSTAGE_LIVE)
        stage::live::liveSession.store(0,std::memory_order_release);
#endif
#if defined(MCSTAGE_LIVE)
        inputPublisher.select(0);
#endif
        ready.notify_one();if(worker.joinable())worker.join();
#if defined(MCSTAGE_HOST_SURFACE_IMPORT)
        stage::surface::inbox().reset();
#endif
#if defined(MCSTAGE_LIVE)
        inputPublisher.stop();
#endif
        if(owner!=INVALID_HANDLE_VALUE){DeleteFileW(path.c_str());CloseHandle(owner);owner=INVALID_HANDLE_VALUE;}
        renderSession=0;
    }
};
} // namespace stage::view
