#pragma once
#include "same_frame_stereo.hpp"
#include "same_frame_timing.hpp"
#include "cpu_timer.hpp"
#include "gpu_buffer_profile.hpp"
#include "MinHook.h"
#include <algorithm>
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <utility>
#include <vector>

// Opt-in native reentry research, disabled by default. Mode 1 records one
// pair (CPU thumbnails); mode 2 keeps repeating only after successful pairs.
// No renderer memory/owned render entries are cloned or restored.
namespace SameFrameProbe {
using Counters=SameFrameStereo::RenderCounters;
struct Result {
    unsigned mode=0,attempts=0,completed=0,failed=0,bypassed=0,discardedPairs=0,gpuResets=0,presents=0,suppressed=0,nativePresents=0;
    unsigned viewTransitionDiscards=0,viewTransitionStreak=0;
    std::uint64_t outerFrames=0,attemptOuter=0,target=0,leftId=0,rightId=0,leftHash=0,rightHash=0;
    Counters before{},left{},right{};
    float position[2][3]{};
    double sensorTime[2]{};
    float orientation[2][4]{};
    bool installed=false,imagesWritten=false,faulted=false,lastAttemptComplete=false;
};
struct Image {unsigned width=0,height=0;std::vector<unsigned char> pixels;};
using NativeFrame=void(__thiscall*)(void*);
inline NativeFrame original=nullptr;
inline bool (*prepare)(void*,Counters&,bool&)=nullptr;
inline bool (*canReplayProtected)()=nullptr;
inline Counters (*sample)(void*)=nullptr;
inline void (*beginLeft)()=nullptr;
inline void (*discardPair)()=nullptr;
inline bool (*finishPair)(bool)=nullptr;
inline std::atomic<unsigned> mode{0};
inline std::atomic<bool> faulted{false};
inline SRWLOCK lock=SRWLOCK_INIT;
inline Result result;
inline SameFrameTiming::Window timing;
inline std::array<SameFrameTiming::Stall,16> stalls;
inline unsigned stallCount=0;
inline std::atomic<bool> timingEnabled{false};
inline std::uint64_t classificationReuses=0;
inline Image images[2];
inline bool imagesReady=false;
inline thread_local SameFrameStereo::Cycle cycle;
inline thread_local SameFrameStereo::ViewGapRecovery viewRecovery;
inline thread_local Result captured;
inline thread_local bool inside=false;
inline thread_local bool timingCapture=false;
inline thread_local std::uint64_t pairReady=0;
inline thread_local SameFrameTiming::StallWatch stallWatch;
inline thread_local DWORD presentStart=0,longestPresent=0;
inline thread_local bool presentPending=false;
inline SameFrameTiming::CPUStamp ThreadCPU(){
    FILETIME created{},exited{},kernel{},user{};
    if(!GetThreadTimes(GetCurrentThread(),&created,&exited,&kernel,&user))return {};
    const auto ticks=[](const FILETIME& value){return (std::uint64_t(value.dwHighDateTime)<<32)|value.dwLowDateTime;};
    return {ticks(kernel),ticks(user),true};
}
inline void __fastcall Hook(void* renderer,void*){
    if(inside){original(renderer);return;}
    AcquireSRWLockExclusive(&lock);++result.outerFrames;const auto attempts=result.attempts;ReleaseSRWLockExclusive(&lock);
    const auto requested=mode.load();Counters before{};bool retainLeftPresent=false;
    if(!requested||faulted.load()||(requested==1&&attempts)||!prepare||!prepare(renderer,before,retainLeftPresent)){original(renderer);return;}
    inside=true;cycle.Begin(true,retainLeftPresent);captured={};
    AcquireSRWLockExclusive(&lock);++result.attempts;const auto attemptOuter=result.outerFrames;ReleaseSRWLockExclusive(&lock);
    if(beginLeft)beginLeft();
    const bool timed=timingEnabled.load();timingCapture=timed;pairReady=0;
    const auto cpuBegin=timed?ThreadCPU():SameFrameTiming::CPUStamp{};
    const auto start=timed?FrameMetrics::Counter():0;
    const DWORD stallStart=GetTickCount();
    longestPresent=0;
    GPUBufferProfile::Timed(GPUBufferProfile::StereoLeftRender,[&](){original(renderer);});
    const DWORD stallLeftEnd=GetTickCount();
    const auto leftEnd=timed?FrameMetrics::Counter():0;
    const auto left=sample(renderer);
    const bool repeat=(!retainLeftPresent||(cycle.BetweenEyes()&&canReplayProtected&&canReplayProtected()))&&cycle.Repeat();
    const auto rightStart=timed?FrameMetrics::Counter():0;
    const DWORD stallRightStart=GetTickCount();
    if(repeat)GPUBufferProfile::Timed(GPUBufferProfile::StereoRightRender,[&](){original(renderer);});
    const DWORD stallRightEnd=GetTickCount();
    const auto right=sample(renderer);
    const bool rendered=SameFrameStereo::CompleteNativePair(before,left,right);
    const bool valid=cycle.Complete()&&rendered;
    if(finishPair&&finishPair(valid)&&timed)pairReady=FrameMetrics::Counter();
    const auto end=timed?FrameMetrics::Counter():0;
    const auto cpuEnd=timed?ThreadCPU():SameFrameTiming::CPUStamp{};
    const auto stall=stallWatch.Observe(attemptOuter,stallStart,stallLeftEnd,stallRightStart,
        stallRightEnd,GetTickCount(),longestPresent,valid);
    bool recover=false;
    AcquireSRWLockExclusive(&lock);
    if(stall.outer&&stallCount<stalls.size())stalls[stallCount++]=stall;
    if(valid&&timed&&timingEnabled.load()){
        std::uint64_t cpuUs=0;const bool cpuValid=SameFrameTiming::CPUDelta(cpuBegin,cpuEnd,cpuUs);
        timing.Observe(FrameMetrics::CounterMicroseconds(start),FrameMetrics::CounterMicroseconds(leftEnd),
            FrameMetrics::CounterMicroseconds(rightStart),FrameMetrics::CounterMicroseconds(pairReady),FrameMetrics::CounterMicroseconds(end),cpuValid,cpuUs);
    }
    result.attemptOuter=attemptOuter;result.before=before;result.left=left;result.right=right;
    result.presents=cycle.presentCalls();result.suppressed=cycle.skippedPresents();result.nativePresents=cycle.nativePresents();
    // Publish one coherent finished attempt, never a new left pose with the
    // preceding attempt's right pose while the diagnostics worker samples.
    result.leftId=captured.leftId;result.rightId=captured.rightId;result.leftHash=captured.leftHash;result.rightHash=captured.rightHash;
    std::memcpy(result.position,captured.position,sizeof(result.position));std::memcpy(result.sensorTime,captured.sensorTime,sizeof(result.sensorTime));
    std::memcpy(result.orientation,captured.orientation,sizeof(result.orientation));result.lastAttemptComplete=valid;
    if(valid){++result.completed;viewRecovery.Complete();}
    else if(requested==2&&cycle.SafeSingleFallback()){++result.bypassed;recover=true;}
    else if(requested==2&&rendered&&cycle.SafePairFallback()){++result.discardedPairs;recover=true;}
    else if(requested==2&&cycle.SafePairFallback()&&viewRecovery.Retry(before,left,right)){
        ++result.discardedPairs;++result.viewTransitionDiscards;recover=true;
    }
    else {++result.failed;faulted=true;result.faulted=true;}
    result.viewTransitionStreak=viewRecovery.consecutive();
    imagesReady=valid&&requested==1&&!images[0].pixels.empty()&&!images[1].pixels.empty();
    ReleaseSRWLockExclusive(&lock);
    cycle.End();timingCapture=false;if(recover&&discardPair)discardPair();inside=false;
}
inline bool PresentNative(void*){
    const bool native=cycle.PresentNative();
    presentPending=native&&inside;
    if(presentPending)presentStart=GetTickCount();
    return native;
}
inline void PresentResult(std::int32_t status,void*){
    if(presentPending){
        longestPresent=std::max(longestPresent,GetTickCount()-presentStart);
        presentPending=false;
    }
    cycle.OnPresentResult(status>=0);
}
inline bool CPUProof(){return cycle.active()&&mode.load()==1;}
inline void Capture(unsigned eye,bool accepted,std::uint64_t id,const float* position,
                    const unsigned char* pixels,unsigned width,unsigned height,unsigned stride,bool provisional=false,double sensorTime=0,const float* orientation=nullptr){
    if(!cycle.active())return;
    cycle.OnCapture(eye,accepted,provisional);
    if(!accepted||eye>1)return;
    if(eye==1&&timingCapture)pairReady=FrameMetrics::Counter();
    (eye?captured.rightId:captured.leftId)=id;
    captured.sensorTime[eye]=sensorTime;
    if(orientation)std::memcpy(captured.orientation[eye],orientation,4*sizeof(float));
    if(position)std::memcpy(captured.position[eye],position,3*sizeof(float));
    if(CPUProof()&&pixels&&width&&height&&stride>=width*4){
        const auto step=std::max(1u,std::max((width+1279)/1280,(height+719)/720));
        auto& out=images[eye];out.width=(width+step-1)/step;out.height=(height+step-1)/step;
        try {out.pixels.resize(std::size_t(out.width)*out.height*4);}
        catch(...){cycle.OnCapture(2,false);return;}
        std::uint64_t hash=1469598103934665603ull;
        for(unsigned y=0;y<out.height;++y)for(unsigned x=0;x<out.width;++x){
            const auto* src=pixels+std::size_t(y*step)*stride+x*step*4;auto* dst=out.pixels.data()+(std::size_t(y)*out.width+x)*4;
            for(unsigned c=0;c<3;++c){dst[c]=src[c];hash=(hash^src[c])*1099511628211ull;}dst[3]=255;
        }
        (eye?captured.rightHash:captured.leftHash)=hash;
    }
}
inline bool Install(std::uintptr_t renderer,unsigned requested,bool (*ready)(void*,Counters&,bool&),Counters (*read)(void*),
                    void (*left)(),void (*discard)(),bool (*finish)(bool),bool (*replayProtected)()){
    if(!requested)return true;
    std::uintptr_t table=0,target=0;SIZE_T n=0;unsigned char code[16]{};
    const auto copy=[&](std::uintptr_t at,void* out,std::size_t bytes){return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),out,bytes,&n)&&n==bytes;};
    if(!copy(renderer,&table,sizeof(table))||!copy(table+0xAC,&target,sizeof(target))||!copy(target,code,sizeof(code)))return false;
    const unsigned char signature[]={0x8A,0x81,0x48,0x13,0,0,0x84,0xC0,0x75,0x05,0xE9};
    if(std::memcmp(code,signature,sizeof(signature))||code[15]!=0xC3)return false;
    prepare=ready;sample=read;beginLeft=left;discardPair=discard;finishPair=finish;canReplayProtected=replayProtected;mode=requested;
    if(MH_CreateHook(reinterpret_cast<void*>(target),reinterpret_cast<void*>(&Hook),reinterpret_cast<void**>(&original))!=MH_OK||
       MH_EnableHook(reinterpret_cast<void*>(target))!=MH_OK){mode=0;return false;}
    AcquireSRWLockExclusive(&lock);result.mode=requested;result.installed=true;result.target=target;ReleaseSRWLockExclusive(&lock);return true;
}
inline Result Snapshot(){AcquireSRWLockShared(&lock);const auto value=result;ReleaseSRWLockShared(&lock);return value;}
inline void SetTiming(bool enabled){
    AcquireSRWLockExclusive(&lock);if(timingEnabled.exchange(enabled)!=enabled)timing.Reset();ReleaseSRWLockExclusive(&lock);
}
inline SameFrameTiming::Summary TimingSnapshot(){
    AcquireSRWLockShared(&lock);const auto value=timing;ReleaseSRWLockShared(&lock);return value.Describe();
}
template<class Log> void DrainStalls(Log log){
    std::array<SameFrameTiming::Stall,stalls.size()> pending;
    AcquireSRWLockExclusive(&lock);
    const auto count=stallCount;
    std::copy_n(stalls.begin(),count,pending.begin());
    stallCount=0;
    ReleaseSRWLockExclusive(&lock);
    for(unsigned i=0;i<count;++i)log(pending[i]);
}
inline void ReuseClassification(){AcquireSRWLockExclusive(&lock);++classificationReuses;ReleaseSRWLockExclusive(&lock);}
inline std::uint64_t ClassificationReuses(){AcquireSRWLockShared(&lock);const auto value=classificationReuses;ReleaseSRWLockShared(&lock);return value;}
inline void WriteImages(const wchar_t* folder){
    Image pending[2];AcquireSRWLockExclusive(&lock);
    if(!imagesReady){ReleaseSRWLockExclusive(&lock);return;}
    imagesReady=false;pending[0]=std::move(images[0]);pending[1]=std::move(images[1]);ReleaseSRWLockExclusive(&lock);
    bool written=true;
    for(unsigned eye=0;eye<2;++eye){
        wchar_t path[MAX_PATH]{};std::swprintf(path,MAX_PATH,L"%ls\\same-frame-%ls.bmp",folder,eye?L"right":L"left");
        FILE* file=_wfopen(path,L"wb");if(!file){written=false;continue;}
        BITMAPFILEHEADER header{};header.bfType=0x4d42;header.bfOffBits=sizeof(header)+sizeof(BITMAPINFOHEADER);
        BITMAPINFOHEADER info{};info.biSize=sizeof(info);info.biWidth=pending[eye].width;info.biHeight=-static_cast<LONG>(pending[eye].height);
        info.biPlanes=1;info.biBitCount=32;info.biSizeImage=static_cast<DWORD>(pending[eye].pixels.size());header.bfSize=header.bfOffBits+info.biSizeImage;
        written&=std::fwrite(&header,sizeof(header),1,file)==1&&std::fwrite(&info,sizeof(info),1,file)==1&&
            std::fwrite(pending[eye].pixels.data(),1,pending[eye].pixels.size(),file)==pending[eye].pixels.size();
        written&=std::fclose(file)==0;
    }
    AcquireSRWLockExclusive(&lock);result.imagesWritten=written;ReleaseSRWLockExclusive(&lock);
}
}
