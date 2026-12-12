#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <cstdlib>
#include "meta_tracker.hpp"

int wmain(int argc,wchar_t** argv) {
    unsigned int seconds=2;
    if(argc!=1) {
        if(argc!=3||std::wcscmp(argv[1],L"--seconds")) {
            std::fprintf(stderr,"Usage: MetaProbe.exe [--seconds 1..20]\n");return 2;
        }
        wchar_t* end=nullptr;unsigned long parsed=std::wcstoul(argv[2],&end,10);
        if(!end||*end||parsed<1||parsed>20) {
            std::fprintf(stderr,"--seconds must be between 1 and 20.\n");return 2;
        }
        seconds=static_cast<unsigned int>(parsed);
    }
    MetaTracker tracker;
    std::printf("Native Meta Link x86 tracking probe; no SteamVR, no rendered headset frames.\n");
    if(!tracker.Connect()) {
        std::printf("connected=0 error=%d message=%s\n",tracker.ErrorCode(),tracker.ErrorText());return 1;
    }
    HeadPose first{};bool observed=false;
    const DWORD begin=GetTickCount();DWORD nextPrint=begin;
    while(GetTickCount()-begin<seconds*1000) {
        HeadPose pose{};bool valid=tracker.Sample(pose);
        if(valid&&!first.valid)first=pose;
        if(valid)observed=true;
        const DWORD now=GetTickCount();
        if(static_cast<LONG>(now-nextPrint)>=0||!tracker.Connected()) {
            const auto& f=tracker.Flags();
            float angle=0;
            if(valid&&first.valid) {
                float rotation[3][3];RelativeRotation(first,pose,rotation);
                float cosine=(rotation[0][0]+rotation[1][1]+rotation[2][2]-1)*0.5f;
                if(cosine>1)cosine=1;if(cosine<-1)cosine=-1;
                angle=std::acos(cosine)*180.0f/3.14159265359f;
            }
            std::printf("connected=%d present=%d mounted=%d visible=%d orientationTracked=%d positionTracked=%d poseValid=%d headChangeDeg=%.2f position=(%.3f,%.3f,%.3f) error=%d message=%s\n",
                tracker.Connected(),f.present,f.mounted,f.visible,f.orientationTracked,f.positionTracked,valid,
                angle,pose.p[0],pose.p[1],pose.p[2],tracker.ErrorCode(),tracker.ErrorText());
            std::fflush(stdout);nextPrint=now+250;
        }
        if(!tracker.Connected())break;
        Sleep(5);
    }
    std::printf("result: validPoseObserved=%d\n",observed);
    return observed?0:1;
}
