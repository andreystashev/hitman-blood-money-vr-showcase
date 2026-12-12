#pragma once
#include "game_address.hpp"
#include <cstddef>
#include <cstdint>

// Unpacked native instructions establish ABI identity, not application startup.
// Keep this mutable renderer/window gate separate from GameRuntime::Probe.
namespace LauncherReadiness {
constexpr DWORD ImageBase=0x400000;
constexpr DWORD RendererSlotRva=0x50AF0C;
struct Failure {const char* reason="not_checked";bool exited=false;};
inline bool Reject(Failure* failure,const char* reason){if(failure)*failure={reason,false};return false;}
inline bool ObjectAddress(DWORD value,DWORD remaining=0){return value&&!(value&3u)&&value<=UINT32_MAX-remaining;}

template<class Read>
bool Probe(GameProfile::Kind kind,Read read,bool windowReady,Failure* failure=nullptr){
    if(failure)*failure={};
    if(!windowReady)return Reject(failure,"game_window_not_ready");
    const auto rva=GameAddress::Translate(kind,RendererSlotRva);
    if(!rva||rva>UINT32_MAX-ImageBase)return Reject(failure,"renderer_slot_unmapped");
    // Target pointers are always 32-bit, including when a fixture runs x64.
    DWORD wrapper=0,device=0,table=0;
    if(!read(std::uintptr_t(ImageBase)+rva,&wrapper,sizeof(wrapper)))return Reject(failure,"renderer_slot_unreadable");
    if(!ObjectAddress(wrapper,4))return Reject(failure,"renderer_wrapper_unavailable");
    if(!read(std::uintptr_t(wrapper)+4,&device,sizeof(device)))return Reject(failure,"renderer_device_unreadable");
    if(!ObjectAddress(device))return Reject(failure,"renderer_device_unavailable");
    if(!read(std::uintptr_t(device),&table,sizeof(table)))return Reject(failure,"device_vtable_unreadable");
    DWORD methods[3]{};
    if(!ObjectAddress(table,sizeof(methods)-1))return Reject(failure,"device_vtable_unavailable");
    if(!read(std::uintptr_t(table),methods,sizeof(methods)))return Reject(failure,"device_vtable_unreadable");
    // QueryInterface/AddRef/Release must point at readable code before a DLL
    // can safely use this device for hook discovery. No target code is called.
    for(const DWORD method:methods){
        unsigned char instruction=0;
        if(!method||!read(std::uintptr_t(method),&instruction,sizeof(instruction)))
            return Reject(failure,"device_method_unreadable");
    }
    if(failure)*failure={"ready",false};return true;
}

template<class Read,class Window,class Clock,class Alive,class Pause>
bool Poll(GameProfile::Kind kind,DWORD timeoutMilliseconds,Read read,Window window,
          Clock clock,Alive alive,Pause pause,Failure* failure=nullptr){
    const DWORD started=clock();Failure last{};
    for(;;){
        if(!alive()){if(failure)*failure={"process_exited",true};return false;}
        if(Probe(kind,read,window(),&last)){if(failure)*failure=last;return true;}
        const DWORD elapsed=DWORD(clock()-started);
        if(elapsed>=timeoutMilliseconds){if(failure)*failure=last;return false;}
        const DWORD remaining=timeoutMilliseconds-elapsed;
        pause(remaining<25?remaining:25);
    }
}
} // namespace LauncherReadiness
