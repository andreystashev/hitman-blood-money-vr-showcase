#pragma once
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cwchar>
#include <cstring>

// Fixed-width, pointer-free ABI shared by the x86 game and x64 Meta host.
// Sequence is odd during a write; reader accepts matching even values only.
namespace VRIPC {
constexpr LONG kOpenXRRebaseRequired=-92010;
constexpr std::uint32_t kMagic=0x42564D48;
// v6 limits each eye to 4096x4096, reducing x86 reservation from 512 to 128 MiB.
// The mapping still commits only headers and pixels published by the game.
// Both hosts must agree on this layout before accessing the eye array.
// v7 retains the v6 allocation/offsets, but identifies GPU-only metadata.
// Old hosts/recorders must reject v7 rather than reading stale CPU pixels.
constexpr std::uint32_t kVersion=7;
constexpr std::uint32_t kCPU=0,kGPU=1;
constexpr std::uint32_t kSceneFrame=1,kUiFrame=2,kScopeFrame=3,kContextFrame=4;
constexpr std::uint32_t kMaxWidth=4096,kMaxHeight=4096;
constexpr std::size_t kMaxImageBytes=std::size_t(kMaxWidth)*kMaxHeight*4;

#pragma pack(push,8)
struct EyeMetadata {
    std::uint32_t width,height,stride,tick;
    std::uint64_t frameId;
    double sensorTime;
    // Absolute tracking pose of the head at source rendering time (x,y,z,w).
    float headOrientation[4];
    float headPosition[3];
    // Actual rendered projection tangents: left,right,up,down. All positive.
    float fov[4];
    // Version 4: 1=stereo scene, 2=mono UI, 3=full-view mono scope,
    // 4=native context list (X/Y), eligible for the optional hand panel.
    // UI/context ignore pose/FOV; scope has matching images and FOVs.
    std::uint32_t poseValid;
};
struct alignas(64) EyeFrame {
    volatile LONG sequence;
    std::uint32_t transport,transportEpoch,gpuSlot;
    EyeMetadata metadata;
    alignas(16) std::uint8_t pixels[kMaxImageBytes];
};
struct alignas(64) SharedFrames {
    std::uint32_t magic,version,bytes,gamePid;
    volatile LONG captureEnabled,shutdown,hostReady,hostError;
    volatile LONG hostSubmittedFrames,hostVisible,hostHmdPresent,hostHeartbeatTick;
    // Published before hostReady=1; immutable for a given host session.
    float eyeOffset[2][3];
    float eyeFov[2][4];
    std::uint32_t recommendedWidth[2],recommendedHeight[2];
    // Previously reserved: millimetres; zero remains compatible with older producers.
    volatile LONG panelWidthMm,panelDistanceMm;
    EyeFrame eyes[2];
};
#pragma pack(pop)
static_assert(sizeof(LONG)==4,"IPC requires 32-bit interlocked integers");
static_assert(sizeof(EyeMetadata)==80,"IPC metadata ABI changed");
static_assert(offsetof(EyeFrame,metadata)==16,"IPC metadata alignment changed");
static_assert(offsetof(SharedFrames,eyes)==128,"IPC header ABI changed");
static_assert(offsetof(EyeFrame,pixels)==96&&sizeof(EyeFrame)==67108992,"IPC eye ABI changed");
static_assert(sizeof(SharedFrames)==134218112,"IPC mapping ABI changed");
inline void MappingName(wchar_t* out,std::size_t count,DWORD pid) {
    swprintf(out,count,L"Local\\BloodMoneyVR-%lu",pid);
}
inline void RecorderLeaseName(wchar_t* out,std::size_t count,DWORD pid){
    swprintf(out,count,L"Local\\BloodMoneyVR-CPURecorder-%lu",pid);
}
inline bool RecorderActive(DWORD pid){
    wchar_t name[100];RecorderLeaseName(name,100,pid);
    HANDLE lease=OpenEventW(SYNCHRONIZE,FALSE,name);
    if(lease){CloseHandle(lease);return true;}
    // An unreadable lease also requests the conservative transport.
    return GetLastError()!=ERROR_FILE_NOT_FOUND;
}
inline bool Compatible(const SharedFrames* shared,DWORD pid) {
    return shared&&shared->magic==kMagic&&shared->version==kVersion&&
        shared->bytes==sizeof(SharedFrames)&&shared->gamePid==pid;
}
inline bool ImageBytes(std::uint32_t width,std::uint32_t height,std::uint32_t stride,std::size_t& bytes) {
    bytes=0;
    if(!width||!height||width>kMaxWidth||height>kMaxHeight||stride!=width*4)return false;
    bytes=std::size_t(stride)*height;return bytes<=kMaxImageBytes;
}
inline bool CommitRange(void* address,std::size_t bytes) {
    if(!address||!bytes){SetLastError(ERROR_INVALID_PARAMETER);return false;}
    static const std::size_t page=[](){SYSTEM_INFO info{};GetSystemInfo(&info);return std::size_t(info.dwPageSize);}();
    const auto first=reinterpret_cast<std::uintptr_t>(address);
    const auto begin=first-first%page;
    if(bytes>SIZE_MAX-first||first+bytes>SIZE_MAX-(page-1)){SetLastError(ERROR_INVALID_PARAMETER);return false;}
    const auto end=(first+bytes+page-1)/page*page;
    return VirtualAlloc(reinterpret_cast<void*>(begin),end-begin,MEM_COMMIT,PAGE_READWRITE)!=nullptr;
}
inline bool CommitHeaders(SharedFrames* shared) {
    if(!shared||!CommitRange(shared,offsetof(SharedFrames,eyes)))return false;
    for(auto& eye:shared->eyes)if(!CommitRange(&eye,offsetof(EyeFrame,pixels)))return false;
    return true;
}
// Producer-local high-water marks. Never decommit old pixels while a reader
// might still be copying them before rejecting a changed sequence.
inline bool CommitEyePixels(EyeFrame& eye,std::size_t bytes,std::size_t& committed) {
    if(!bytes||bytes>kMaxImageBytes||committed>kMaxImageBytes){SetLastError(ERROR_INVALID_PARAMETER);return false;}
    if(bytes<=committed)return true;
    if(!CommitRange(eye.pixels+committed,bytes-committed))return false;
    committed=bytes;return true;
}
inline bool CreateMapping(const wchar_t* name,DWORD pid,HANDLE& handle,SharedFrames*& shared) {
    handle=nullptr;shared=nullptr;
    HANDLE created=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE|SEC_RESERVE,0,sizeof(SharedFrames),name);
    if(!created)return false;
    if(GetLastError()==ERROR_ALREADY_EXISTS){CloseHandle(created);SetLastError(ERROR_ALREADY_EXISTS);return false;}
    auto* view=static_cast<SharedFrames*>(MapViewOfFile(created,FILE_MAP_ALL_ACCESS,0,0,sizeof(SharedFrames)));
    if(!view||!CommitHeaders(view)) {
        const DWORD error=GetLastError();if(view)UnmapViewOfFile(view);CloseHandle(created);SetLastError(error);return false;
    }
    std::memset(view,0,offsetof(SharedFrames,eyes));
    for(auto& eye:view->eyes)std::memset(&eye,0,offsetof(EyeFrame,pixels));
    view->version=kVersion;view->bytes=sizeof(SharedFrames);view->gamePid=pid;
    MemoryBarrier();view->magic=kMagic;handle=created;shared=view;return true;
}
}
