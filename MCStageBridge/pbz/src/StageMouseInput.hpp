#pragma once
#include "StagePawnPose.hpp"
#include "StageClickQueue.hpp"
#include <DynamicOutput/DynamicOutput.hpp>
#include <cstddef>
#include <cstring>
#include <mutex>

namespace stage::live {
// Only this PBZ executable's existing input reads and its viewport window
// thread. No global hook, input injection, or raw-device registration.
class MouseCapture {
    static_assert(sizeof(void*)==8);
    struct Import {
        void** slot{};void* original{};void* replacement{};
        bool swap(void* expected,void* value) const {
            DWORD protect{};
            if(!slot||!VirtualProtect(slot,sizeof(*slot),PAGE_READWRITE,&protect))return false;
            const auto previous=InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(slot),value,expected);
            DWORD ignored{};VirtualProtect(slot,sizeof(*slot),protect,&ignored);
            return previous==expected;
        }
        void stop(){if(slot&&swap(replacement,original))slot=nullptr;}
    } data,buffer;
    std::atomic_bool active{};
    std::mutex mutex;
    HWND window{};
    HHOOK hook{};
    ClickQueue clicks;
    PoseIdentity identity{};
    HRAWINPUT previousHandle{};
    uint64_t previousAt{};
    std::atomic<uintptr_t> filterWindow{};
    WNDPROC originalProc{};
    bool swallowMouse[2]{};
    bool swallowKey[256]{};
    std::atomic<unsigned> blockedMouse{}, blockedKeys{};

    static bool install(Import& tap,const char* name,void* system,void* replacement){
        if(tap.slot)return true;
        auto* base=reinterpret_cast<std::byte*>(GetModuleHandleW(nullptr));
        if(!base||!system)return false;
        const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if(dos->e_magic!=IMAGE_DOS_SIGNATURE||dos->e_lfanew<=0||dos->e_lfanew>0x1000)return false;
        const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS64*>(base+dos->e_lfanew);
        if(nt->Signature!=IMAGE_NT_SIGNATURE||nt->OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC||
            nt->OptionalHeader.NumberOfRvaAndSizes<=IMAGE_DIRECTORY_ENTRY_IMPORT)return false;
        const size_t length=nt->OptionalHeader.SizeOfImage;
        const auto valid=[length](size_t at,size_t bytes){return at&&at<=length&&bytes<=length-at;};
        const auto text=[&](size_t at,const char* expected,bool fold){
            const auto n=std::strlen(expected)+1;
            if(!valid(at,n))return false;
            const auto* str=reinterpret_cast<const char*>(base+at);
            return fold?_strnicmp(str,expected,n)==0:std::memcmp(str,expected,n)==0;
        };
        const auto dir=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if(!valid(dir.VirtualAddress,dir.Size))return false;
        for(size_t off=0;off+sizeof(IMAGE_IMPORT_DESCRIPTOR)<=dir.Size;off+=sizeof(IMAGE_IMPORT_DESCRIPTOR)){
            const auto* d=reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base+dir.VirtualAddress+off);
            if(!d->Name)break;
            if(!text(d->Name,"USER32.dll",true)||!d->OriginalFirstThunk||!d->FirstThunk)continue;
            for(size_t i=0;i<4096;++i){
                const auto a=size_t(d->OriginalFirstThunk)+i*sizeof(IMAGE_THUNK_DATA64);
                const auto b=size_t(d->FirstThunk)+i*sizeof(IMAGE_THUNK_DATA64);
                if(!valid(a,sizeof(IMAGE_THUNK_DATA64))||!valid(b,sizeof(void*)))break;
                const auto id=reinterpret_cast<const IMAGE_THUNK_DATA64*>(base+a)->u1.AddressOfData;
                if(!id)break;
                if(IMAGE_SNAP_BY_ORDINAL64(id)||id>=length||!text(size_t(id)+2,name,false))continue;
                Import next{reinterpret_cast<void**>(base+b),system,replacement};
                if(!next.swap(system,replacement))return false;
                tap=next;return true;
            }
        }
        return false;
    }
    static LRESULT CALLBACK messages(int code,WPARAM message,LPARAM value){
        if(code==HC_ACTION&&(message==WM_LBUTTONDOWN||message==WM_LBUTTONDBLCLK)&&value){
            const auto* m=reinterpret_cast<const MOUSEHOOKSTRUCT*>(value);
            if(m->wHitTestCode==HTCLIENT)instance().press(ClickQueue::Legacy,m->hwnd);
        }
        return CallNextHookEx(nullptr,code,message,value);
    }
    static constexpr size_t mouseBytes=sizeof(RAWINPUTHEADER)+sizeof(RAWMOUSE);
    static bool rawPress(const RAWINPUT& input,size_t size){
        return size>=mouseBytes&&input.header.dwSize>=mouseBytes&&input.header.dwSize<=size&&
            input.header.dwType==RIM_TYPEMOUSE&&(input.data.mouse.usButtonFlags&RI_MOUSE_LEFT_BUTTON_DOWN);
    }
    // Ring-style tellKeys mirror: while the live session owns the foreground
    // pawn, PBZ's own attack/dodge/skill and locomotion keys do not reach it.
    // Camera look (Mouse2D), menus (Tab/Escape/M), interaction (E), lock target
    // and the F-keys stay with PBZ.
    static bool blockedKey(WPARAM vk){
        switch(vk){
            case 'W': case 'A': case 'S': case 'D':
            case 'F': case 'Q': case 'C': case '1': case '2':
            case VK_SPACE: case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
            case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
                return true;
        }
        return false;
    }
    static void stripButtons(RAWINPUT& r,size_t size){
        const auto bytes=size_t(r.header.dwSize);
        if(bytes<mouseBytes||bytes>size||r.header.dwType!=RIM_TYPEMOUSE)return;
        r.data.mouse.usButtonFlags&=~(RI_MOUSE_LEFT_BUTTON_DOWN|RI_MOUSE_LEFT_BUTTON_UP|
            RI_MOUSE_RIGHT_BUTTON_DOWN|RI_MOUSE_RIGHT_BUTTON_UP);
    }
    static LRESULT CALLBACK filter(HWND h,UINT msg,WPARAM w,LPARAM l){
        auto& s=instance();
        if(s.active.load(std::memory_order_acquire)&&s.filterWindow.load(std::memory_order_relaxed)==reinterpret_cast<uintptr_t>(h)){
            const bool block=blockOwnInput.load(std::memory_order_acquire);
            switch(msg){
                case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
                    if(block){s.swallowMouse[0]=true;++s.blockedMouse;return 0;}
                    break;
                case WM_LBUTTONUP:
                    if(s.swallowMouse[0]){s.swallowMouse[0]=false;if(block)return 0;}
                    break;
                case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
                    if(block){s.swallowMouse[1]=true;++s.blockedMouse;return 0;}
                    break;
                case WM_RBUTTONUP:
                    if(s.swallowMouse[1]){s.swallowMouse[1]=false;if(block)return 0;}
                    break;
                case WM_KEYDOWN: case WM_SYSKEYDOWN:
                    if(block&&w<256&&blockedKey(w)){s.swallowKey[w]=true;++s.blockedKeys;return 0;}
                    break;
                case WM_KEYUP: case WM_SYSKEYUP:
                    if(w<256&&s.swallowKey[w]){s.swallowKey[w]=false;if(block)return 0;}
                    break;
            }
        }
        return CallWindowProcW(s.originalProc?s.originalProc:DefWindowProcW,h,msg,w,l);
    }
    static UINT WINAPI readData(HRAWINPUT handle,UINT command,void* out,UINT* length,UINT header){
        const auto count=GetRawInputData(handle,command,out,length,header);
        if(command==RID_INPUT&&out&&count!=UINT(-1)&&header==sizeof(RAWINPUTHEADER)){
            auto& input=*static_cast<RAWINPUT*>(out);
            if(instance().active.load(std::memory_order_relaxed)&&rawPress(input,count)){
                const auto error=GetLastError();instance().press(ClickQueue::Raw,nullptr,handle);SetLastError(error);
            }
            if(blockOwnInput.load(std::memory_order_acquire))stripButtons(input,count);
        }
        return count;
    }
    static UINT WINAPI readBuffer(RAWINPUT* out,UINT* length,UINT header){
        const auto capacity=(out&&length)?*length:0;
        const auto count=GetRawInputBuffer(out,length,header);
        if(!out||!count||count==UINT(-1)||header!=sizeof(RAWINPUTHEADER)||!instance().active.load(std::memory_order_relaxed))return count;
        const auto error=GetLastError();
        const auto* bytes=reinterpret_cast<const std::byte*>(out);
        size_t offset=0;
        for(UINT i=0;i<count&&offset<=capacity&&capacity-offset>=sizeof(RAWINPUTHEADER);++i){
            auto& entry=*reinterpret_cast<RAWINPUT*>(const_cast<std::byte*>(bytes+offset));
            const auto size=entry.header.dwSize;
            if(size<sizeof(RAWINPUTHEADER)||size>capacity-offset)break;
            if(rawPress(entry,size))instance().press(ClickQueue::Raw);
            if(blockOwnInput.load(std::memory_order_acquire))stripButtons(entry,size);
            // NEXTRAWINPUTBLOCK uses the native Win64 8-byte block alignment.
            offset+=(static_cast<size_t>(size)+7u)&~size_t(7u);
        }
        SetLastError(error);return count;
    }
    bool syncIdentity(){
        const auto current=activeIdentity();
        const auto pose=pawnPose.load(std::memory_order_acquire);
        if(!current.valid()||!pose||pose->identity!=current){clicks.clear();identity={};return false;}
        if(identity!=current){clicks.clear();identity=current;previousHandle=nullptr;}
        return true;
    }
    void press(ClickQueue::Source type,HWND destination=nullptr,HRAWINPUT handle=nullptr){
        if(!active.load(std::memory_order_acquire))return;
        std::lock_guard lock(mutex);
        if(!active.load(std::memory_order_relaxed)||!window||
            (destination&&destination!=window&&!IsChild(window,destination)))return;
        if(GetForegroundWindow()!=window){clicks.clear();return;}
        if(!syncIdentity())return;
        const auto now=GetTickCount64();
        if(handle&&handle==previousHandle&&now-previousAt<8)return;
        previousHandle=handle;previousAt=now;
        clicks.press(type,now);
    }
public:
    static MouseCapture& instance(){static auto* state=new MouseCapture;return *state;}
    void arm(HWND target){
        stop();
        DWORD pid{};const auto owner=GetWindowThreadProcessId(target,&pid);
        if(!owner||pid!=GetCurrentProcessId())return;
        const bool one=install(data,"GetRawInputData",reinterpret_cast<void*>(&GetRawInputData),reinterpret_cast<void*>(&readData));
        const bool many=install(buffer,"GetRawInputBuffer",reinterpret_cast<void*>(&GetRawInputBuffer),reinterpret_cast<void*>(&readBuffer));
        const auto observer=SetWindowsHookExW(WH_MOUSE,messages,nullptr,owner);
        const auto previous=SetWindowLongPtrW(target,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&filter));
        {
            std::lock_guard lock(mutex);
            window=target;hook=observer;originalProc=previous?reinterpret_cast<WNDPROC>(previous):nullptr;
            filterWindow.store(reinterpret_cast<uintptr_t>(target),std::memory_order_release);
            clicks={};identity={};previousHandle=nullptr;previousAt=0;
            for(bool& b:swallowMouse)b=false;
            for(bool& k:swallowKey)k=false;
            blockedMouse.store(0,std::memory_order_relaxed);blockedKeys.store(0,std::memory_order_relaxed);
            active.store(true,std::memory_order_release);
        }
        RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageMouse] rawData={} rawBuffer={} window={} ownFilter={}\n"),one,many,observer!=nullptr,previous!=0);
    }
    void take(bool permit,bool focusedAlive,bool held,unsigned& count){
        std::lock_guard lock(mutex);
        const bool live=active.load(std::memory_order_relaxed)&&focusedAlive&&syncIdentity();
        count+=clicks.sample(live,permit,held,GetTickCount64());
    }
    void stop(){
        const bool was=active.exchange(false,std::memory_order_acq_rel);
        HHOOK old{};ClickQueue stats{};WNDPROC previous{};HWND target{};
        {
            std::lock_guard lock(mutex);
            old=hook;hook=nullptr;window=nullptr;
            previous=originalProc;originalProc=nullptr;
            target=reinterpret_cast<HWND>(filterWindow.exchange(0,std::memory_order_acq_rel));
            stats=clicks;clicks.clear();
        }
        if(old)UnhookWindowsHookEx(old);
        if(previous&&target)SetWindowLongPtrW(target,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(previous));
        data.stop();buffer.stop();
        if(was)RC::Output::send<RC::LogLevel::Normal>(STR("[MCStageMouse] captured={} forwarded={} raw={} window={} heldFallback={} blockedMouse={} blockedKeys={}\n"),
            stats.total,stats.forwarded,stats.bySource[ClickQueue::Raw],stats.bySource[ClickQueue::Legacy],stats.bySource[ClickQueue::Held],
            blockedMouse.load(std::memory_order_relaxed),blockedKeys.load(std::memory_order_relaxed));
    }
};
}
