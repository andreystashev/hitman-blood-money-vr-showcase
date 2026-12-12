#pragma once
#include "vr_ipc.hpp"
#include "gpu_frame_objects.hpp"
#include <iterator>

namespace BloodMoneyWgc {
constexpr std::uint32_t Magic=0x57474331,Version=1;
constexpr unsigned SlotCount=64,MarkerWidth=2,MarkerCount=2;
constexpr DWORD MaxAgeMs=100,StartupMs=2500;
inline constexpr wchar_t WindowClass[]=L"BloodMoneyVR.WindowsGraphicsCapture";
inline constexpr wchar_t WindowGeneration[]=L"BloodMoneyVR.WGC.Generation";

enum class Fault : std::uint32_t {
    None, Inactive, Display, Backbuffer, Window, Swapchain, Copy, Present,
    ConsumerTimeout, CaptureApi, CaptureWindow, CaptureTexture, Marker
};

#pragma pack(push,8)
struct WindowOffer {
    std::uint32_t generation=0,width=0,height=0;
    std::uint64_t handles[2]{};
};
struct Frame {
    std::uint32_t generation=0,serial=0;
    VRIPC::EyeMetadata eyes[2]{};
};
struct Receiver {
    std::uint32_t generation=0,tick=0;
    Fault fault=Fault::None;
    std::int32_t result=0;
};
template<class T> struct alignas(8) Snapshot {
    volatile LONG sequence;
    T value;
};
struct Shared {
    std::uint32_t magic,version,bytes,pid;
    std::uint64_t creation;
    Snapshot<WindowOffer> windows;
    Snapshot<Receiver> receiver;
    Snapshot<Frame> frames[SlotCount];
};
#pragma pack(pop)
static_assert(sizeof(WindowOffer)==32&&sizeof(Frame)==168&&sizeof(Receiver)==16);
static_assert(offsetof(Shared,frames)==88&&sizeof(Shared)==11352,"WGC x86/x64 ABI");

inline std::uint64_t ProcessCreation(HANDLE process){
    FILETIME born{},exit{},kernel{},user{};
    return GetProcessTimes(process,&born,&exit,&kernel,&user)?
        (std::uint64_t(born.dwHighDateTime)<<32)|born.dwLowDateTime:0;
}
inline bool Compatible(const Shared& shared,DWORD pid,std::uint64_t creation){
    return shared.magic==Magic&&shared.version==Version&&shared.bytes==sizeof(Shared)&&
           shared.pid==pid&&creation&&shared.creation==creation;
}
template<class T> inline void Write(Snapshot<T>& slot,const T& value){
    InterlockedIncrement(&slot.sequence);
    slot.value=value;
    InterlockedIncrement(&slot.sequence);
}
template<class T> inline bool Read(Snapshot<T>& slot,T& value){
    const LONG before=InterlockedCompareExchange(&slot.sequence,0,0);
    if(!before||(before&1))return false;
    const T snapshot=slot.value;
    MemoryBarrier();
    if(before!=InterlockedCompareExchange(&slot.sequence,0,0))return false;
    value=snapshot;
    return true;
}
struct Mapping {
    GPUFrame::Handle handle;
    Shared* view=nullptr;
    ~Mapping(){Close();}
    void Close(){
        if(view)UnmapViewOfFile(view);
        view=nullptr;
        handle.Reset();
    }
    bool Open(DWORD pid,std::uint64_t creation,bool producer){
        if(view)return true;
        if(!pid||!creation)return false;
        wchar_t name[96]{};
        std::swprintf(name,std::size(name),L"Local\\BloodMoneyVR-WGC-%lu-%llx",pid,
            static_cast<unsigned long long>(creation));
        bool created=false;
        if(producer){
            handle.p=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),name);
            created=handle.p&&GetLastError()!=ERROR_ALREADY_EXISTS;
        }else handle.p=OpenFileMappingW(FILE_MAP_WRITE|FILE_MAP_READ,FALSE,name);
        if(!handle.p)return false;
        view=static_cast<Shared*>(MapViewOfFile(handle.p,FILE_MAP_WRITE|FILE_MAP_READ,0,0,sizeof(Shared)));
        if(created&&view){
            view->version=Version;
            view->bytes=sizeof(Shared);
            view->pid=pid;
            view->creation=creation;
            MemoryBarrier();
            view->magic=Magic;
        }
        if(view&&Compatible(*view,pid,creation))return true;
        Close();
        return false;
    }
};

inline bool Requested(const wchar_t* launcherPath){
    wchar_t renderer[40]{};
    GetPrivateProfileStringW(L"Launcher",L"Renderer",L"Original",renderer,std::size(renderer),launcherPath);
    return !_wcsicmp(renderer,L"Original (WGC)");
}

inline bool ValidSize(unsigned w,unsigned h){
    return w>=16&&h>=16&&w<=VRIPC::kMaxWidth&&h<=VRIPC::kMaxHeight;
}
inline bool ReadFrame(Shared& shared,unsigned generation,std::uint32_t serial,Frame& output){
    return serial&&Read(shared.frames[serial%SlotCount],output)&&
        output.generation==generation&&output.serial==serial;
}
inline bool PairMetadata(const Frame& pair,const WindowOffer& windows){
    const auto& a=pair.eyes[0];
    const auto& b=pair.eyes[1];
    return a.poseValid==VRIPC::kSceneFrame&&b.poseValid==VRIPC::kSceneFrame&&a.frameId>0&&
        !(a.frameId&1)&&b.frameId==a.frameId+1&&a.tick==b.tick&&
        a.width==windows.width&&b.width==a.width&&a.height==windows.height&&b.height==a.height&&
        a.stride==a.width*4&&b.stride==a.stride;
}
inline unsigned MarkerX(unsigned width,unsigned corner){return corner?width-MarkerWidth-1:1;}
inline unsigned MarkerY(unsigned height,unsigned corner){return corner?height-2:1;}
inline std::uint32_t Checksum(std::uint32_t serial,unsigned generation,unsigned eye){
    const auto mixed=(serial*0x9e3779b9u)^(generation*0x85ebca6bu)^(eye?0xb4ec757bu:0x39cf75afu);
    return ((mixed>>8)&0x00ffff00u)|(serial>>24);
}
inline std::uint32_t MarkerPixel(std::uint32_t serial,unsigned generation,unsigned eye,unsigned pixel){
    return 0xff000000u|(pixel?Checksum(serial,generation,eye):(serial&0x00ffffffu));
}
inline std::uint32_t DecodeMarker(const void* mapped,unsigned generation,unsigned eye){
    std::uint32_t color[MarkerWidth*MarkerCount]{};
    std::memcpy(color,mapped,sizeof(color));
    constexpr std::uint32_t rgb=0x00ffffffu;
    if(((color[0]^color[2])&rgb)||((color[1]^color[3])&rgb))return 0;
    const auto serial=(color[0]&rgb)|((color[1]&0xffu)<<24);
    return Checksum(serial,generation,eye)==(color[1]&rgb)?serial:0;
}
}
