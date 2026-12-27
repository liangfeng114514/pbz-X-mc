#pragma once
#include <Unreal/Hooks/Hooks.hpp>
#include <Unreal/UObjectGlobals.hpp>
#include <Unreal/CoreUObject/UObject/Class.hpp>
#include "StagePawnPose.hpp"
#include "StageSteveMotion.hpp"
#if __has_include(<Unreal/WeakObjectPtr.hpp>)
#include <Unreal/WeakObjectPtr.hpp>
#endif
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace stage::live {
// Called only on engine game tick, opted in by F6. All UObjects stay on that
// thread; only immutable numeric feet/facing cross to the render worker.
struct PoseTick {
    using Obj=RC::Unreal::UObject;
    using Fn=RC::Unreal::UFunction;
    using Class=RC::Unreal::UClass;
    Obj* statics{},*system{};
    Class* capsuleClass{},*playerClass{};
    Fn *controller{},*standalone{},*pause{},*pawn{},*ignored{},*loc{},*forward{},*component{},*half{};
    uint64_t nextInit{};
    bool reported{};
    using Weak=RC::Unreal::FWeakObjectPtr;
    Class* meshClass{};
    Fn *meshList{},*visible{},*setVisible{},*owner{},*currentWeapons{},*actorHidden{};
    Class* weaponClass{},*charMoveClass{};
    Fn *weaponHidden{},*attachedActors{},*animRootMotion{},*disableMovement{},*stopMovement{};
    // PBZ's own cutscene weapon hide: BP_PBZSequenceFunctionLibrary.HiddenWeapon/ShowWeapon(Pawn, WorldContext)
    Obj* weaponLib{};
    Fn *weaponHideAll{},*weaponShowAll{};
    bool weaponAllHidden{},weaponScanDone{},weaponDiagLogged{};
    int32_t weaponScanTotal{},weaponScanNear{};
    std::vector<Weak> hidden,hiddenWeapons,hiddenWeaponMeshes;
    Weak hiddenPawn,sampledPawn,suppressedPawn;
    bool hadPawn{};
    uint64_t sampledEpoch{};
    uint64_t nextScan{};
    bool renderedHidden{},weaponsReported{},fgTimingReported{},ownSuppressed{},ownReported{};
    uint64_t stageStart{};
    // Steve-driven foreground pawn: K2_SetActorLocation parameter buffer built
    // from the reflected UFunction offsets (FHitResult size stays engine-owned).
    Fn* setLocation{};
    std::array<uint8_t,512> motionBuf{};
    uint64_t motionSession{},motionStamp{},motionLogAt{};
    bool motionHave{},motionAnchorOk{},motionReported{};
    view::AnchorPair motionAnchor{};
    Vector3 motionBase{},motionDelta{};
    void reportFrameTiming(){
        auto* lib=find(L"/Script/StreamlineDLSSGBlueprint.Default__StreamlineLibraryDLSSG");
        auto* mode=function(L"/Script/StreamlineDLSSGBlueprint.StreamlineLibraryDLSSG:GetDLSSGMode");
        auto* timing=function(L"/Script/StreamlineDLSSGBlueprint.StreamlineLibraryDLSSG:GetDLSSGFrameTiming");
        if(!lib||!mode||!timing)return;
        uint8_t m=0;struct Timing {float hz;int32_t frames;};Timing t{};
        lib->ProcessEvent(mode,&m);lib->ProcessEvent(timing,&t);
        // PBZ's Streamline Blueprint enum: Off=0, On2X=17. Do not assume
        // that the PBZ menu's generic 2x value proves NVIDIA is active.
        nativeFrameGen2x.store(m==17,std::memory_order_release);
        RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageFrameGen] nativeDLSSG mode={} displayHz={} framesPresented={}\n"),static_cast<unsigned>(m),t.hz,t.frames);
    }
    bool canShow(Obj* c){bool b{};c->ProcessEvent(visible,&b);return b;}
    void show(Obj* c,bool enabled){struct {bool on,children;} p{enabled,false};c->ProcessEvent(setVisible,&p);}
    void hideActor(Obj* a,bool hiddenNow){struct {bool hidden;} p{hiddenNow};a->ProcessEvent(actorHidden,&p);}
    void restore(){
        const auto changed=!hidden.empty();
        Obj* p=hiddenPawn.Get();
        if(p)for(auto& handle:hidden)if(auto* c=handle.Get()){
            Obj* owns{};c->ProcessEvent(owner,&owns);
            if(owns==p&&!canShow(c))show(c,true);
        }
        const auto weaponsChanged=!hiddenWeapons.empty()||!hiddenWeaponMeshes.empty()||weaponAllHidden;
        if(weaponAllHidden){
            callWeaponLibrary(p,weaponShowAll);
            weaponAllHidden=false;
        }
        for(auto& handle:hiddenWeaponMeshes)if(auto* c=handle.Get())if(!canShow(c))show(c,true);
        for(auto& handle:hiddenWeapons)if(auto* a=handle.Get()){
            hideActor(a,false);
            if(weaponHidden){bool hide=false;a->ProcessEvent(weaponHidden,&hide);}
        }
        hidden.clear();hiddenWeapons.clear();hiddenWeaponMeshes.clear();hiddenPawn=Weak{};nextScan=0;renderedHidden=false;weaponsReported=false;
        weaponScanDone=false;weaponScanTotal=0;weaponScanNear=0;
        if(changed)RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageLive] restored local pawn mesh visibility\n"));
        if(weaponsChanged)RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageLive] restored local pawn weapon visibility\n"));
    }
    void clearSample(bool revoke=false){
        motionSession=0;motionHave=false;motionAnchorOk=false;
        blockOwnInput.store(false,std::memory_order_release);
        releaseOwnControl();
        if(hadPawn){
            if(revoke)revokedPoseEpoch.store(sampledEpoch,std::memory_order_release);
            pawnLineage.fetch_add(1,std::memory_order_acq_rel);
            pawnPose.store({},std::memory_order_release);
            sampledPawn=Weak{};hadPawn=false;
        }
        restore();
    }
    // Blueprint function frames carry every BP local as an out parameter
    // (FRuntimeWeaponSingleData alone is 0x120 bytes), so the frame buffer is
    // sized well beyond the reflected struct and zero-initialised each call.
    void callWeaponLibrary(Obj* p,Fn* fn){
        if(!p||!fn||!weaponLib)return;
        std::array<uint8_t,1024> frame{};
        std::memcpy(frame.data(),&p,sizeof(p));
        std::memcpy(frame.data()+sizeof(void*),&p,sizeof(p));
        weaponLib->ProcessEvent(fn,frame.data());
        if(fn==weaponHideAll&&!weaponDiagLogged){
            weaponDiagLogged=true;
            auto i32=[&](size_t o){int32_t v{};std::memcpy(&v,frame.data()+o,4);return v;};
            auto ptr=[&](size_t o){Obj* v{};std::memcpy(&v,frame.data()+o,sizeof(v));return v;};
            RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageLive] HiddenWeapon frame cast={} ok={} comp={} tag=({},{}) actors={} scabbards={} idx={} lenA={} lenB={} nameLen={} concatLen={}\n"),
                static_cast<unsigned>(frame[24]),static_cast<unsigned>(frame[25]),ptr(32)!=nullptr,
                i32(56),i32(60),i32(88),i32(104),i32(352),i32(368),i32(416),i32(392),i32(408));
        }
    }
    void hideWeaponMeshes(Obj* w){
        struct Meshes {Class* type;RC::Unreal::TArray<Obj*> list;};
        Meshes meshes{meshClass,{}};w->ProcessEvent(meshList,&meshes);
        if(meshes.list.Num()>32)return;
        for(int32_t i=0;i<meshes.list.Num();++i)if(auto* c=meshes.list[i]){
            Obj* owns{};c->ProcessEvent(owner,&owns);
            if(owns!=w||!canShow(c))continue;
            bool known=false;
            for(auto& h:hiddenWeaponMeshes)if(h.Get()==c){known=true;break;}
            if(!known)hiddenWeaponMeshes.emplace_back(c);
            show(c,false);
        }
    }
    void hideWeaponActor(Obj* w){
        if(!w)return;
        bool known=false;
        for(auto& h:hiddenWeapons)if(h.Get()==w){known=true;break;}
        if(!known)hiddenWeapons.emplace_back(w);
        // Game-side weapon hide plus actor flag and the weapon's own mesh components.
        hideActor(w,true);
        if(weaponHidden){bool hide=true;w->ProcessEvent(weaponHidden,&hide);}
        hideWeaponMeshes(w);
    }
    void releaseOwnControl(){
        if(!ownSuppressed)return;
        ownSuppressed=false;ownReported=false;
        Obj* p=suppressedPawn.Get();
        suppressedPawn=Weak{};
        if(!p)return;
        if(animRootMotion){float scale=1.0f;p->ProcessEvent(animRootMotion,&scale);}
        if(disableMovement){bool disable=false;p->ProcessEvent(disableMovement,&disable);}
        RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageLive] restored local pawn control\n"));
    }
    void suppressOwnControl(Obj* p,bool on){
        if(!on){releaseOwnControl();return;}
        if(!ownSuppressed||suppressedPawn.Get()!=p){
            releaseOwnControl();suppressedPawn=Weak{p};ownSuppressed=true;ownReported=false;
        }
        if(animRootMotion){float scale=0.0f;p->ProcessEvent(animRootMotion,&scale);}
        if(disableMovement){bool disable=true;p->ProcessEvent(disableMovement,&disable);}
        if(stopMovement&&charMoveClass){
            struct Move {Class* cls;Obj* out;};
            Move move{charMoveClass,nullptr};p->ProcessEvent(component,&move);
            if(move.out){uint8_t dummy[16]{};move.out->ProcessEvent(stopMovement,dummy);}
        }
        if(!ownReported){
            ownReported=true;
            RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageLive] froze local pawn: rootMotionScale={} disableMovement={} stopMovement={} hiddenWeapon={} bpWeaponHide={}\n"),
                animRootMotion!=nullptr,disableMovement!=nullptr,stopMovement!=nullptr,weaponHidden!=nullptr,weaponLib!=nullptr&&weaponHideAll!=nullptr&&weaponShowAll!=nullptr);
        }
    }
    void syncVisibility(Obj* p,PoseIdentity identity,uint64_t now){
        if(!hasDrawnPawn(identity,now)){if(renderedHidden)restore();return;}
        if(hiddenPawn.Get()!=p){restore();hiddenPawn=Weak{p};}
        if(now<nextScan)return;
        nextScan=now+250;
        struct Meshes {Class* type;RC::Unreal::TArray<Obj*> list;};
        Meshes meshes{meshClass,{}};p->ProcessEvent(meshList,&meshes);
        if(meshes.list.Num()>64)return;
        for(int32_t i=0;i<meshes.list.Num();++i)if(auto* c=meshes.list[i]){
            Obj* owns{};c->ProcessEvent(owner,&owns);
            if(owns!=p||!canShow(c))continue;
            bool known=false;
            for(auto& h:hidden)if(h.Get()==c){known=true;break;}
            if(!known)hidden.emplace_back(c);
            // Re-apply in case a later animation or gameplay update re-enabled it.
            // Non-recursive, and never touches collision, animation or bHiddenInGame.
            show(c,false);
        }
        struct Weapons {RC::Unreal::TArray<Obj*> list;};
        Weapons weapons{{}};p->ProcessEvent(currentWeapons,&weapons);
        if(weapons.list.Num()<=16)for(int32_t i=0;i<weapons.list.Num();++i)if(auto* w=weapons.list[i])hideWeaponActor(w);
        if(attachedActors&&weaponClass){
            struct Attached {RC::Unreal::TArray<Obj*> list;bool reset,recursive;};
            Attached attached{{},true,true};p->ProcessEvent(attachedActors,&attached);
            if(attached.list.Num()<=32)for(int32_t i=0;i<attached.list.Num();++i)if(auto* a=attached.list[i])
                if(a->IsA(weaponClass))hideWeaponActor(a);
        }
        if(!weaponScanDone){
            weaponScanDone=true;
            // PBZ's own cutscene path: HiddenWeapon hides every equipped weapon slot
            // through CharacterWeaponsComponent.
            if(weaponLib&&weaponHideAll){
                callWeaponLibrary(p,weaponHideAll);
                weaponAllHidden=true;
            }
            // World weapon actors: FindAllOf matches PBZWeapon by IsA (Blueprint
            // subclasses included) but walks the whole object array, so it runs
            // once per hidden episode; only weapons near the pawn are hidden.
            std::vector<Obj*> candidates{};
            RC::Unreal::UObjectGlobals::FindAllOf(STR("PBZWeapon"),candidates);
            weaponScanTotal=static_cast<int32_t>(candidates.size());
            Vector3 center{};p->ProcessEvent(loc,&center);
            for(auto* a:candidates){
                if(!a||(weaponClass&&!a->IsA(weaponClass)))continue;
                Vector3 at{};a->ProcessEvent(loc,&at);
                const auto dx=at[0]-center[0],dy=at[1]-center[1],dz=at[2]-center[2];
                if(!(dx*dx+dy*dy+dz*dz<250000.0))continue;
                ++weaponScanNear;hideWeaponActor(a);
            }
        }
        if(!renderedHidden&&!hidden.empty()){
            renderedHidden=true;
            RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageLive] hid local pawn meshes={} after Steve depth confirmation\n"),hidden.size());
        }
        if(!weaponsReported){
            weaponsReported=true;
            RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageLive] hid local pawn weapons={} currentWeapons={} bpWeaponAll={} bpLib={} scan={}/{}\n"),
                hiddenWeapons.size(),weapons.list.Num(),weaponAllHidden,weaponLib!=nullptr&&weaponHideAll!=nullptr&&weaponShowAll!=nullptr,weaponScanNear,weaponScanTotal);
        }
    }
    static Obj* find(const wchar_t* name){return RC::Unreal::UObjectGlobals::StaticFindObject<Obj*>(nullptr,nullptr,name);}
    static Fn* function(const wchar_t* path){return reinterpret_cast<Fn*>(find(path));}
    bool init(uint64_t now){
        if(statics&&system&&capsuleClass&&playerClass&&controller&&standalone&&pause&&pawn&&ignored&&loc&&forward&&component&&half&&meshClass&&meshList&&visible&&setVisible&&owner&&currentWeapons&&actorHidden)return true;
        if(now<nextInit)return false;
        nextInit=now+1000;
        statics=find(L"/Script/Engine.Default__GameplayStatics");
        capsuleClass=reinterpret_cast<Class*>(find(L"/Script/Engine.CapsuleComponent"));
        playerClass=reinterpret_cast<Class*>(find(L"/Script/ProjectPBZ.PBZCharacter_Player"));
        controller=function(L"/Script/Engine.GameplayStatics:GetPlayerController");
        system=find(L"/Script/Engine.Default__KismetSystemLibrary");
        standalone=function(L"/Script/Engine.KismetSystemLibrary:IsStandalone");
        pause=function(L"/Script/Engine.GameplayStatics:IsGamePaused");
        pawn=function(L"/Script/Engine.Controller:K2_GetPawn");
        ignored=function(L"/Script/Engine.Controller:IsMoveInputIgnored");
        loc=function(L"/Script/Engine.Actor:K2_GetActorLocation");
        forward=function(L"/Script/Engine.Actor:GetActorForwardVector");
        component=function(L"/Script/Engine.Actor:GetComponentByClass");
        half=function(L"/Script/Engine.CapsuleComponent:GetScaledCapsuleHalfHeight");
        meshClass=reinterpret_cast<Class*>(find(L"/Script/Engine.MeshComponent"));
        meshList=function(L"/Script/Engine.Actor:K2_GetComponentsByClass");
        visible=function(L"/Script/Engine.SceneComponent:IsVisible");
        setVisible=function(L"/Script/Engine.SceneComponent:SetVisibility");
        owner=function(L"/Script/Engine.ActorComponent:GetOwner");
        currentWeapons=function(L"/Script/ProjectPBZ.PBZCharacter:GetCurrentWeapons");
        actorHidden=function(L"/Script/Engine.Actor:SetActorHiddenInGame");
        setLocation=function(L"/Script/Engine.Actor:K2_SetActorLocation");
        weaponClass=reinterpret_cast<Class*>(find(L"/Script/ProjectPBZ.PBZWeapon"));
        charMoveClass=reinterpret_cast<Class*>(find(L"/Script/Engine.CharacterMovementComponent"));
        weaponHidden=function(L"/Script/ProjectPBZ.PBZWeapon:HiddenWeapon");
        weaponLib=find(L"/HuaShira/Animation/Seqs/BP_PBZSequenceFunctionLibrary.Default__BP_PBZSequenceFunctionLibrary_C");
        weaponHideAll=function(L"/HuaShira/Animation/Seqs/BP_PBZSequenceFunctionLibrary.BP_PBZSequenceFunctionLibrary_C:HiddenWeapon");
        weaponShowAll=function(L"/HuaShira/Animation/Seqs/BP_PBZSequenceFunctionLibrary.BP_PBZSequenceFunctionLibrary_C:ShowWeapon");
        attachedActors=function(L"/Script/Engine.Actor:GetAttachedActors");
        animRootMotion=function(L"/Script/ProjectPBZ.PBZCharacter:SetAnimRootMotionScale");
        disableMovement=function(L"/Script/ProjectPBZ.PBZCharacter:SetDisableMovement");
        stopMovement=function(L"/Script/Engine.MovementComponent:StopMovementImmediately");
        return statics&&system&&capsuleClass&&playerClass&&controller&&standalone&&pause&&pawn&&ignored&&loc&&forward&&component&&half&&meshClass&&meshList&&visible&&setVisible&&owner&&currentWeapons&&actorHidden;
    }
    // K2_SetActorLocation(FVector NewLocation, bool bSweep, FHitResult& SweepHitResult, bool bTeleport):
    // NewLocation is the first reflected parameter (offset 0, doubles); all remaining
    // parameters stay zero (no sweep, no teleport, hit result filled by the engine).
    void moveActor(Obj* p,const Vector3& center){
        std::memset(motionBuf.data(),0,motionBuf.size());
        std::memcpy(motionBuf.data(),center.data(),sizeof(double)*3);
        p->ProcessEvent(setLocation,motionBuf.data());
    }
    // Ring-style follow: the foreground pawn's absolute feet position is
    // sessionBase + Steve's reported displacement converted into PBZ centimetres.
    // Overriding it every tick also cancels PBZ's own locomotion/root motion.
    void applySteveMotion(Obj* p,Vector3& center,float extent,uint64_t now){
        if(!setLocation){
            if(!motionReported){motionReported=true;
                RC::Output::send<RC::LogLevel::Warning>(STR("[MCStageLive] steve follow: K2_SetActorLocation unavailable; PBZ pawn not driven\n"));}
            return;
        }
        const auto session=liveSession.load(std::memory_order_acquire);
        if(!session){motionSession=0;motionHave=false;motionAnchorOk=false;return;}
        if(motionSession!=session){motionSession=session;motionHave=false;motionAnchorOk=false;motionReported=false;}
        if(!motionAnchorOk){
            const auto anchor=readSteveAnchor();
            if(anchor){motionAnchor=*anchor;motionAnchorOk=true;}
        }
        if(!motionAnchorOk)return;
        const auto motion=readSteveMotion();
        if(motion&&motion->session==session&&now>=motion->stampMs&&now-motion->stampMs<250){
            const auto delta=view::scale3(view::mcDirectionToPbz(motionAnchor,motion->offset),motionAnchor.cmPerBlock);
            if(!view::bounded3(delta,100000.))return;
            if(!motionHave){
                const Vector3 feet{center[0],center[1],center[2]-extent};
                motionBase=view::sub3(feet,delta);motionHave=true;
            }
            motionDelta=delta;motionStamp=motion->stampMs;
        }
        if(!motionHave||now>motionStamp+2000)return;
        const auto feet=view::add3(motionBase,motionDelta);
        const Vector3 want{feet[0],feet[1],feet[2]+extent};
        if(!view::bounded3(want,1e9))return;
        if(std::abs(want[0]-center[0])+std::abs(want[1]-center[1])+std::abs(want[2]-center[2])<0.001)return;
        moveActor(p,want);
        center=want;
        if(!motionReported||now>=motionLogAt+2000){
            motionReported=true;motionLogAt=now;
            RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageLive] steve follow session={} pawn=({:.1f}, {:.1f}, {:.1f}) steve=({:.1f}, {:.1f}, {:.1f}) cm\n"),
                session,want[0],want[1],want[2],motionDelta[0],motionDelta[1],motionDelta[2]);
        }
    }
    void sample(Obj* context){
        if(!poseWanted.load(std::memory_order_acquire)){
            if(hadPawn||renderedHidden)clearSample();
            return;
        }
        const auto epoch=poseEpoch.load(std::memory_order_acquire);
        const auto now=view::cameraUnixMs();
        if(hadPawn&&sampledEpoch!=epoch)clearSample();
        if(poseRevoked()){clearSample();return;}
        if(!context||!init(now)){clearSample(true);return;}
        if(!focused()){clearSample(false);return;}
        struct ContextBool {Obj* context;bool value;};
        ContextBool net{context,false}, paused{context,false};
        system->ProcessEvent(standalone,&net);statics->ProcessEvent(pause,&paused);
        const auto clear=[this](){clearSample(true);};
        if(!net.value){clear();return;}
        if(paused.value){clearSample(false);return;}
        struct Player {Obj* context;int32_t index,pad;Obj* result;};
        Player pc{context,0,0,nullptr};
        statics->ProcessEvent(controller,&pc);
        if(!pc.result){clear();return;}
        Obj* p{};pc.result->ProcessEvent(pawn,&p);
        bool locked{};pc.result->ProcessEvent(ignored,&locked);
        if(!p||!p->IsA(playerClass)||locked){clear();return;}
        struct Capsule {Class* cls;Obj* out;};
        Capsule cap{capsuleClass,nullptr};p->ProcessEvent(component,&cap);
        if(!cap.out){clear();return;}
        Vector3 xyz{},facing{};float extent{};
        p->ProcessEvent(loc,&xyz);p->ProcessEvent(forward,&facing);cap.out->ProcessEvent(half,&extent);
        const auto norm=std::hypot(facing[0],facing[1]);
        if(!view::bounded3(xyz,1e12)||!view::bounded3(facing,1.001)||!(norm>.5)||!(extent>1&&extent<300)){clear();return;}
        if(hadPawn&&sampledPawn.Get()!=p){clear();return;}
        if(!hadPawn){sampledPawn=Weak{p};sampledEpoch=epoch;hadPawn=true;stageStart=now;fgTimingReported=false;reportFrameTiming();}
        if(!fgTimingReported&&now>=stageStart&&now-stageStart>=2000){fgTimingReported=true;reportFrameTiming();}
        const PoseIdentity identity{epoch,pawnLineage.load(std::memory_order_acquire)};
        if(identity!=activeIdentity()){clear();return;}
        if(!focused()){clearSample(false);return;}
        syncVisibility(p,identity,now);
        const bool live=liveSession.load(std::memory_order_acquire)!=0;
        suppressOwnControl(p,live);
        blockOwnInput.store(live,std::memory_order_release);
        applySteveMotion(p,xyz,extent,now);
        xyz[2]-=extent;facing={facing[0]/norm,facing[1]/norm,0};
        pawnPose.store(std::make_shared<PawnPose>(PawnPose{xyz,facing,now,identity}),std::memory_order_release);
        if(!reported){reported=true;RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageLive] offline pawn feet sampled on game thread\n"));}
    }
};
}
