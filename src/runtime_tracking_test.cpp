#include "runtime_tracking.hpp"
#include <cassert>
#include <cstdio>
#include <limits>

Hands::TrackingFrame Frame(DWORD tick){
    Hands::TrackingFrame f{};f.present=true;f.tick=tick;f.head.tick=tick;
    f.head.orientationValid=f.head.positionValid=true;f.head.sensorTime=1;
    f.head.rotation[0]=f.head.rotation[4]=f.head.rotation[8]=1;
    f.head.position[1]=1.7f;return f;
}
int main(){
    HeadPose p{};auto f=Frame(1000);
    assert(RuntimeTracking::Head(f,1000,p)&&p.valid&&p.p[1]==1.7f);
    assert(!RuntimeTracking::Head(f,1251,p)&&!p.valid);
    f=Frame(0xfffffff0u);assert(RuntimeTracking::Head(f,0x10u,p));
    f=Frame(1000);f.present=false;assert(!RuntimeTracking::Head(f,1000,p));
    f=Frame(1000);f.head.positionValid=false;assert(!RuntimeTracking::Head(f,1000,p));
    f=Frame(1000);f.head.position[0]=std::numeric_limits<float>::quiet_NaN();assert(!RuntimeTracking::Head(f,1000,p));
    f=Frame(1000);f.head.rotation[8]=-1;assert(!RuntimeTracking::Head(f,1000,p));
    f=Frame(1000);f.head.rotation[1]=0.7f;assert(!RuntimeTracking::Head(f,1000,p));
    f=Frame(1000);f.head.sensorTime=std::numeric_limits<double>::infinity();assert(!RuntimeTracking::Head(f,1000,p));
    f=Frame(1000);assert(RuntimeTracking::Head(f,1000,p));
    const auto retained=RuntimeTracking::KeepRenderPose(p,{},1060,true);
    assert(retained.valid&&retained.tick==1000);
    assert(!RuntimeTracking::KeepRenderPose(p,{},1101,true).valid);
    assert(!RuntimeTracking::KeepRenderPose(p,{},1060,false).valid);
    // Exercise the real mapping reader: coherent head without any controllers,
    // exact producer process, freshness, and refusal of a torn write or impostor.
    const DWORD game=GetCurrentProcessId();wchar_t name[96]{},path[32768]{};
    assert(GetModuleFileNameW(nullptr,path,32768));assert(HandsIPC::ActiveMappingName(game,name,96));
    const auto map=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(HandsIPC::SharedTracking),name);
    assert(map&&GetLastError()!=ERROR_ALREADY_EXISTS);
    auto* shared=static_cast<HandsIPC::SharedTracking*>(MapViewOfFile(map,FILE_MAP_ALL_ACCESS,0,0,sizeof(HandsIPC::SharedTracking)));
    assert(shared);std::memset(shared,0,sizeof(*shared));
    shared->magic=HandsIPC::Magic;shared->version=HandsIPC::Version;shared->bytes=sizeof(*shared);shared->gamePid=game;
    shared->hostPid=game;shared->connected=1;shared->sequence=2;
    shared->heartbeatTick=GetTickCount();shared->frame=Frame(GetTickCount());
    {
        RuntimeTracking::Reader reader(game,path),wrong(game,std::wstring(path)+L"-impostor");
        assert(reader.Sample(p)&&p.valid&&shared->consumerHeartbeatTick);
        assert(reader.SameLiveProducer(game));
        assert(!wrong.Sample(p)&&!p.valid);
        shared->sequence=3;assert(!reader.Sample(p));shared->sequence=4;
        shared->connected=0;assert(!reader.Sample(p));shared->connected=1;
        shared->heartbeatTick=GetTickCount()-1000;assert(!reader.Sample(p));shared->heartbeatTick=GetTickCount();
        shared->hostPid=0;assert(!reader.Sample(p)&&!reader.SameLiveProducer(game));shared->hostPid=game;
        shared->frame=Frame(GetTickCount()-1000);assert(!reader.Sample(p));
        shared->frame=Frame(GetTickCount());assert(reader.Sample(p));
    }
    UnmapViewOfFile(shared);CloseHandle(map);
    std::puts("Shared OpenXR head tracking: pose bounds, coherent samples, producer identity and freshness PASS");
}
