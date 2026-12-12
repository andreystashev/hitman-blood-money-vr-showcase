#pragma once
#include "../hands/src/hands_ipc.hpp"
#include "math.hpp"
#include <cmath>
#include <cstring>
#include <string>

// Head tracking comes from the same OpenXR session that owns the submitted
// image and controller actions. The x86 game never loads an OpenXR runtime.
namespace RuntimeTracking {
inline bool Head(const Hands::TrackingFrame& frame,DWORD now,HeadPose& output) {
    output={};
    const auto& pose=frame.head;
    if(!frame.present||!pose.orientationValid||!pose.positionValid||now-frame.tick>250||now-pose.tick>250)return false;
    for(int i=0;i<3;++i){
        if(!std::isfinite(pose.position[i])||std::fabs(pose.position[i])>10000)return false;
        for(int j=0;j<3;++j)if(!std::isfinite(pose.rotation[i*3+j]))return false;
    }
    for(int column=0;column<3;++column){
        float length=0;for(int row=0;row<3;++row)length+=pose.rotation[row*3+column]*pose.rotation[row*3+column];
        if(std::fabs(length-1)>0.05f)return false;
        for(int other=column+1;other<3;++other){float dot=0;
            for(int row=0;row<3;++row)dot+=pose.rotation[row*3+column]*pose.rotation[row*3+other];
            if(std::fabs(dot)>0.05f)return false;
        }
    }
    const auto* r=pose.rotation;
    const float determinant=r[0]*(r[4]*r[8]-r[5]*r[7])-r[1]*(r[3]*r[8]-r[5]*r[6])+r[2]*(r[3]*r[7]-r[4]*r[6]);
    if(determinant<0.9f||determinant>1.1f)return false;
    std::memcpy(output.r,pose.rotation,sizeof(output.r));std::memcpy(output.p,pose.position,sizeof(output.p));
    output.sensorTime=pose.sensorTime;output.tick=pose.tick;output.valid=std::isfinite(pose.sensorTime);return output.valid;
}
// Render only. Keep the original timestamp for late reprojection. Calibration
// and controller input must still see the missing live sample.
inline HeadPose KeepRenderPose(const HeadPose& previous,const HeadPose& live,DWORD now,bool sameProducer){
    if(live.valid)return live;
    if(sameProducer&&previous.valid&&now-previous.tick<=100)return previous;
    return {};
}
class Reader {
    DWORD gamePid{};std::wstring expected;
    HANDLE mapping=nullptr,producer=nullptr;DWORD producerPid=0;
    HandsIPC::SharedTracking* shared=nullptr;
    bool mounted=false;
    bool Producer(DWORD pid) {
        if(!pid)return false;
        if(pid!=producerPid){
            if(producer)CloseHandle(producer);producer=nullptr;producerPid=0;
            const auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid);
            if(!process)return false;
            wchar_t path[32768]{};DWORD chars=32768;
            if(!QueryFullProcessImageNameW(process,0,path,&chars)||_wcsicmp(path,expected.c_str())){CloseHandle(process);return false;}
            producer=process;producerPid=pid;
        }
        return producer&&WaitForSingleObject(producer,0)==WAIT_TIMEOUT;
    }
public:
    Reader(DWORD pid,const std::wstring& hostPath):gamePid(pid),expected(hostPath){}
    Reader(const Reader&)=delete;Reader& operator=(const Reader&)=delete;
    ~Reader(){if(shared)UnmapViewOfFile(shared);if(mapping)CloseHandle(mapping);if(producer)CloseHandle(producer);}
    DWORD ProducerPid() const {return producerPid;}
    bool Mounted()const{return mounted;}
    bool SameLiveProducer(DWORD pid)const {
        return pid&&pid==producerPid&&shared&&producer&&
            DWORD(InterlockedCompareExchange(&shared->hostPid,0,0))==pid&&
            !InterlockedCompareExchange(&shared->shutdown,0,0)&&
            WaitForSingleObject(producer,0)==WAIT_TIMEOUT;
    }
    bool Sample(HeadPose& output) {
        output={};mounted=false;
        if(!shared){
            wchar_t name[96]{};if(!HandsIPC::ActiveMappingName(gamePid,name,96))return false;
            mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);if(!mapping)return false;
            shared=static_cast<HandsIPC::SharedTracking*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(HandsIPC::SharedTracking)));
            if(!shared||!HandsIPC::Compatible(*shared,gamePid)){
                if(shared)UnmapViewOfFile(shared);shared=nullptr;CloseHandle(mapping);mapping=nullptr;return false;
            }
        }
        InterlockedExchange(&shared->consumerHeartbeatTick,static_cast<LONG>(GetTickCount()));
        for(unsigned attempt=0;attempt<3;++attempt){
            const auto before=InterlockedCompareExchange(&shared->sequence,0,0);if(before&1)continue;
            Hands::TrackingFrame frame{};std::memcpy(&frame,&shared->frame,sizeof(frame));
            const auto pid=static_cast<DWORD>(InterlockedCompareExchange(&shared->hostPid,0,0));
            const auto heartbeat=static_cast<DWORD>(InterlockedCompareExchange(&shared->heartbeatTick,0,0));
            const bool connected=InterlockedCompareExchange(&shared->connected,0,0)!=0;
            MemoryBarrier();const auto after=InterlockedCompareExchange(&shared->sequence,0,0);
            if(before!=after||(after&1))continue;
            const bool valid=connected&&heartbeat&&GetTickCount()-heartbeat<=250&&Producer(pid)&&Head(frame,GetTickCount(),output);
            mounted=valid&&frame.mounted;return valid;
        }
        return false;
    }
};
} // namespace RuntimeTracking
