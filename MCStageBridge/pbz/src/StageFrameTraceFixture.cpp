// Build-time assertions for the key transition: real draw -> display-only ->
// delayed GPU retirement, then a missed real draw and a new diagnostic capture.
#if defined(MCSTAGE_FRAME_TRACE)
#include "StageFrameTrace.hpp"
namespace stage::frameaudit {
consteval bool frameAndPulsePairing(){
    Trace t;
    t.begin(90,5000,2560,1440);
    Attempt source;
    source.outcome=Outcome::submitted;source.view=17;
    t.attempt(90,source);
    source.outcome=Outcome::velocityUnknown;source.view=18;
    t.attempt(90,source); // cannot overwrite the submitted source
    t.present(90,Pulse::sceneWork,5001,true,false,1,1,true);
    t.present(91,Pulse::displayOnlyCandidate,5002,true,false,0,0,false);
    t.gpu(5000,90,true,false,0,true,false); // zero samples with a completed query
    t.attempt(91,source); // a scene with a usable source but no draw
    t.present(91,Pulse::sceneWork,5003,true,false,1,1,true);
    if(t.pulse(0)->frame!=90||t.pulse(1)->frame!=90||t.pulse(2)->frame!=91)return false;
    if(t.scene(90)->last.view!=17||t.scene(90)->draws!=1||t.scene(90)->tries!=2||
       t.scene(90)->resolved!=1||t.scene(90)->samples||t.scene(90)->projected!=1)return false;
    if(t.scene(91)->draws||t.scene(91)->resolved||t.scene(91)->last.outcome!=Outcome::velocityUnknown)return false;
    t.disarm();t.gpu(5000,91,true,false,100,true,true);
    if(t.scene(91)->resolved)return false;
    t.begin(91,5100,1920,1080);
    source.outcome=Outcome::submitted;
    t.attempt(91,source);
    t.gpu(5000,91,true,false,100,true,true); // old capture, same scene frame
    t.gpu(5100,91,false,true,0,false,false);
    return t.scene(91)->resolved==0&&t.scene(91)->signalErrors==1&&t.count()==0;
}
static_assert(frameAndPulsePairing());
consteval bool boundedPulseRecording(){
    Trace t;
    t.begin(0,1,2560,1440);
    for(unsigned i=0;i<4100;++i)t.present(i,Pulse::uncertain,2+i,false,true,0,0,false);
    return t.capReached()&&t.count()==4096&&!t.recording(0)&&!t.pulse(4096)&&!t.scene(4096);
}
static_assert(boundedPulseRecording());
#if defined(MCSTAGE_IPC_TRACE)
consteval bool cameraOfferBelongsToScene(){
    Trace t;
    t.begin(90,5000,2560,1440);
    // The scene Present note is captured before publishPresent() queues its camera.
    t.present(90,Pulse::sceneWork,5003,true,false,1,1,true);
    t.cameraOffer(90,MailboxOffer::queued,4999);
    t.present(91,Pulse::displayOnlyCandidate,5005,true,false,0,0,false);
    t.present(91,Pulse::sceneWork,5009,true,false,1,1,true);
    t.cameraOffer(91,MailboxOffer::budget,5008);
    t.cameraOffer(89,MailboxOffer::queued,4990); // wrong capture bounds
    if(t.scene(89)||t.pulse(1)->frame!=90||t.scene(90)->offer!=MailboxOffer::queued||
       t.scene(90)->offeredStamp!=4999||t.scene(91)->offer!=MailboxOffer::budget)return false;
    t.disarm();t.cameraOffer(91,MailboxOffer::unsafe,0);
    if(t.scene(91)->offer!=MailboxOffer::budget)return false;
    t.begin(91,5010,2560,1440);
    t.present(91,Pulse::sceneWork,5011,true,false,1,1,true);
    return t.scene(91)->offer==MailboxOffer::none&&!t.scene(91)->offeredStamp;
}
static_assert(cameraOfferBelongsToScene());
#endif
}
#endif
