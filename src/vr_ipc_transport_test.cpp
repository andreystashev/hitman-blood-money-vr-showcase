// Actual production bridge publication and independently mapped consumer.
// Runs only private processes/sections; no game, headset or input is opened.
#include "vr_bridge.cpp"
#include <cassert>
#include <vector>
#include <cstdlib>
#include <string>

namespace {
unsigned checks=0;
void Check(bool value,const char* what){++checks;if(!value)std::fprintf(stderr,"IPC check failed: %s (Win32 %lu)\n",what,GetLastError());assert(value);}
struct Step {unsigned width,height,kind;};
constexpr Step Steps[]={{0,0,0},{1600,1200,VRIPC::kSceneFrame},{3840,2160,VRIPC::kSceneFrame},
    {3440,1440,VRIPC::kSceneFrame},{2160,3840,VRIPC::kSceneFrame},{800,600,VRIPC::kUiFrame},
    {0,0,0},{0,0,0},{3840,2160,VRIPC::kSceneFrame}};
unsigned char Pixel(std::size_t at,unsigned id,unsigned eye){return static_cast<unsigned char>((at/4096+id*17+eye*83)&255);}
void EventName(wchar_t* name,std::size_t count,const wchar_t* kind,DWORD pid){std::swprintf(name,count,L"Local\\BloodMoneyVR-Transport-%ls-%lu",kind,pid);}
bool ReadEye(const VRIPC::EyeFrame& eye,VRIPC::EyeMetadata& meta,std::vector<unsigned char>& pixels){
    const LONG before=eye.sequence;
    if(!before||(before&1))return false;
    MemoryBarrier();std::memcpy(&meta,&eye.metadata,sizeof(meta));std::size_t bytes=0;
    MemoryBarrier();if(eye.sequence!=before)return false;
    if(!VRIPC::ImageBytes(meta.width,meta.height,meta.stride,bytes)||!meta.frameId)return false;
    pixels.resize(bytes);std::memcpy(pixels.data(),eye.pixels,bytes);MemoryBarrier();
    return eye.sequence==before;
}
std::size_t Committed(const VRIPC::SharedFrames* shared){
    const auto begin=reinterpret_cast<std::uintptr_t>(shared),end=begin+sizeof(*shared);
    std::size_t result=0;
    for(auto at=begin;at<end;){MEMORY_BASIC_INFORMATION info{};Check(VirtualQuery(reinterpret_cast<void*>(at),&info,sizeof(info))==sizeof(info),"query private section");
        const auto stop=(std::min)(end,reinterpret_cast<std::uintptr_t>(info.BaseAddress)+static_cast<std::uintptr_t>(info.RegionSize));
        Check(stop>at,"query advances");if(info.State==MEM_COMMIT)result+=stop-at;at=stop;}
    return result;
}
int Reader(DWORD pid){
    wchar_t name[120]{};VRIPC::MappingName(name,120,pid);HANDLE mapping=OpenFileMappingW(FILE_MAP_READ,FALSE,name);Check(mapping!=nullptr,"reader opens producer section");
    const auto* shared=static_cast<const VRIPC::SharedFrames*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,sizeof(VRIPC::SharedFrames)));Check(shared!=nullptr,"reader maps reserved section before growth");
    EventName(name,120,L"request",pid);HANDLE request=OpenEventW(SYNCHRONIZE,FALSE,name);Check(request!=nullptr,"reader request event");
    EventName(name,120,L"ack",pid);HANDLE ack=OpenEventW(EVENT_MODIFY_STATE,FALSE,name);Check(ack!=nullptr,"reader ack event");
    Check(VRIPC::Compatible(shared,pid),"initial cross-process ABI");Check(SetEvent(ack)!=FALSE,"reader ready");
    for(;;){Check(WaitForSingleObject(request,20000)==WAIT_OBJECT_0,"reader receives publication");
        const auto step=static_cast<unsigned>(shared->hostSubmittedFrames);if(!step){Check(SetEvent(ack)!=FALSE,"reader final acknowledgement");break;}
        if(step==9){Check(!VRIPC::Compatible(shared,pid),"unknown protocol is rejected before pixel access");}
        else {
            Check(VRIPC::Compatible(shared,pid),"published protocol is compatible");
            for(unsigned side=0;side<2;++side){VRIPC::EyeMetadata meta{};std::vector<unsigned char> pixels;
                const bool valid=ReadEye(shared->eyes[side],meta,pixels);
                if(step==6||step==7||step==10){Check(!valid,"reset/unfinished/bad-stride frame is rejected");continue;}
                Check(valid,"newly committed pixels readable from pre-existing consumer view");
                Check(meta.width==Steps[step].width&&meta.height==Steps[step].height&&meta.poseValid==Steps[step].kind&&meta.frameId==step,"metadata follows actual source resize");
                bool equal=true;for(std::size_t at=0;at<pixels.size();++at)if(pixels[at]!=Pixel(at,step,side)){equal=false;break;}
                Check(equal,"every published byte matches its eye and frame");
            }
        }
        Check(SetEvent(ack)!=FALSE,"reader acknowledges complete verification");
    }
    UnmapViewOfFile(shared);CloseHandle(mapping);CloseHandle(request);CloseHandle(ack);
    std::printf("Independent %zu-bit IPC reader: %u checks passed.\n",sizeof(void*)*8,checks);return 0;
}
void Publish(VRIPC::SharedFrames* shared,unsigned step){
    const auto mode=Steps[step];const auto bytes=std::size_t(mode.width)*mode.height*4;
    std::vector<unsigned char> pixels(bytes);
    VRIPC::EyeMetadata meta{};meta.width=mode.width;meta.height=mode.height;meta.stride=mode.width*4;
    meta.tick=GetTickCount();meta.frameId=step;meta.poseValid=mode.kind;meta.headOrientation[3]=1;
    for(auto& tangent:meta.fov)tangent=1;
    for(unsigned side=0;side<2;++side){for(std::size_t at=0;at<bytes;++at)pixels[at]=Pixel(at,step,side);
        Check(VRBridge::Publish(side,meta,pixels.data(),meta.stride,false),"actual bridge publishes resolution");}
    Check(Committed(shared)<=2*33177600+32768,"commit bounded by largest published image, not maximum capacity");
}
}
int wmain(int argc,wchar_t** argv){
    if(argc==3&&!std::wcscmp(argv[1],L"--reader"))return Reader(static_cast<DWORD>(std::wcstoul(argv[2],nullptr,10)));
    const DWORD pid=GetCurrentProcessId();wchar_t name[120]{};VRIPC::MappingName(name,120,pid);
    HANDLE mapping=nullptr;VRIPC::SharedFrames* shared=nullptr;Check(VRIPC::CreateMapping(name,pid,mapping,shared),"producer reserves pointer-free production mapping");
    Check(Committed(shared)<=8192,"initial commit contains metadata pages only");
    HANDLE duplicate=nullptr;VRIPC::SharedFrames* rejected=nullptr;
    Check(!VRIPC::CreateMapping(name,pid,duplicate,rejected)&&GetLastError()==ERROR_ALREADY_EXISTS&&!duplicate&&!rejected,"existing section is never overwritten");
    EventName(name,120,L"request",pid);HANDLE request=CreateEventW(nullptr,FALSE,FALSE,name);Check(request!=nullptr,"producer request event");
    EventName(name,120,L"ack",pid);HANDLE ack=CreateEventW(nullptr,FALSE,FALSE,name);Check(ack!=nullptr,"producer ack event");
    wchar_t own[MAX_PATH]{};Check(GetModuleFileNameW(nullptr,own,MAX_PATH)!=0,"private executable identity");
    const wchar_t* executable=argc==2?argv[1]:own;
    auto command=L"\""+std::wstring(executable)+L"\" --reader "+std::to_wstring(pid);
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
    Check(CreateProcessW(executable,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child)!=FALSE,"start independent private consumer");CloseHandle(child.hThread);
    Check(WaitForSingleObject(ack,15000)==WAIT_OBJECT_0,"consumer maps before producer commits pixels");
    VRBridge::mapping=shared;VRBridge::requested=true;
    shared->captureEnabled=shared->hostReady=1;
    const auto next=[&](unsigned step){InterlockedExchange(&shared->hostSubmittedFrames,step);Check(SetEvent(request)!=FALSE,"notify consumer");
        Check(WaitForSingleObject(ack,15000)==WAIT_OBJECT_0,"consumer verifies before next mutation");};
    for(unsigned step=1;step<=5;++step){shared->hostHeartbeatTick=GetTickCount();Publish(shared,step);
        if(step==1)Check(Committed(shared)<20*1024*1024,"1600x1200 commits less than20MB for both eyes");next(step);}
    for(auto& eye:shared->eyes)InterlockedExchange(&eye.sequence,0);next(6);
    for(auto& eye:shared->eyes)InterlockedIncrement(&eye.sequence);next(7);
    for(auto& eye:shared->eyes)InterlockedExchange(&eye.sequence,0);
    shared->hostHeartbeatTick=GetTickCount();Publish(shared,8);next(8);
    shared->version=VRIPC::kVersion+1;next(9);shared->version=VRIPC::kVersion;
    for(auto& eye:shared->eyes){InterlockedIncrement(&eye.sequence);eye.metadata.stride-=4;InterlockedIncrement(&eye.sequence);}next(10);
    VRIPC::EyeMetadata bad{};bad.width=4097;bad.height=1;bad.stride=bad.width*4;bad.poseValid=VRIPC::kUiFrame;unsigned char pixel[4]{};
    shared->hostHeartbeatTick=GetTickCount();const auto sequence=shared->eyes[0].sequence;
    Check(!VRBridge::Publish(0,bad,pixel,bad.stride,false)&&shared->eyes[0].sequence==sequence,"over-limit source rejects before touching sequence/pixels");
    std::size_t committed=0;Check(!VRIPC::CommitEyePixels(shared->eyes[0],VRIPC::kMaxImageBytes+1,committed)&&!committed,"oversized commit rejects");
    next(0);Check(WaitForSingleObject(child.hProcess,15000)==WAIT_OBJECT_0,"private reader exits");DWORD code=1;
    Check(GetExitCodeProcess(child.hProcess,&code)&&!code,"private consumer passes all checks");CloseHandle(child.hProcess);
    VRBridge::mapping=nullptr;VRBridge::requested=false;UnmapViewOfFile(shared);CloseHandle(mapping);CloseHandle(request);CloseHandle(ack);
    std::printf("Production %zu-bit bridge IPCv%u: %u checks passed; 1600x1200/4K/ultrawide/portrait/resize/reset/odd/version guarded.\n",sizeof(void*)*8,VRIPC::kVersion,checks);return 0;
}
