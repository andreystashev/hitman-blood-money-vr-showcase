#pragma once
#include "hands_input.hpp"
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <type_traits>

// Independent pointer-free x86/x64 IPC. The game only publishes tracking and
// gates; the separate helper owns synthesized input and watches the game exit.
namespace HandsInputIPC {
constexpr uint32_t Magic=0x49564d48; // HMVI
constexpr uint32_t Version=11; // Update Hands and TouchInput together.
constexpr DWORD ProducerTimeoutMs=1000;
constexpr DWORD HostTimeoutMs=1000;
enum Gate : uint32_t {Enabled=1,Focused=2,Gameplay=4,Menu=8,Cutscene=16,Inventory=32,PhysicalCrouch=64,NativeThrow=128,RequiemWake=256,WalkOnly=512,NativeContextPickup=1024,Map=2048,SuppressNativeInventory=4096};
// Inventory means any controller-owned native list; no wire layout change.
enum class ExitReason : uint32_t {Running=0,GameGone=1,ProducerStale=2,Shutdown=3,InvalidMapping=4,ClaimLost=5};

#pragma pack(push,8)
struct FramePayload {
    Hands::TrackingFrame frame{};
    uint32_t gates=0,reserved=0;
    float bodyTurn=0;
    float bodyPitch=0;
};
struct StatsPayload {
    uint32_t events=0,failures=0,gatedTicks=0,mouseSteps=0,releasesPreservingPhysical=0;
    uint32_t armedMask=0,heldMask=0,inputReady=0,nativeError=0;
    uint32_t exitReason=0,releaseCount=0,testOwnedCount=0,activeFrameTick=0;
    uint32_t reserved[3]{}; // [0] helper PID; [1] menu held mask; [2] menu active (0/1).
};
struct alignas(64) SharedInput {
    uint32_t magic=0,version=0,bytes=0,gamePid=0;
    volatile LONG producerSequence=0,shutdown=0,producerHeartbeatTick=0,hostPid=0;
    volatile LONG hostHeartbeatTick=0,statsSequence=0;
    uint32_t reserved[6]{};
    FramePayload sample{};
    StatsPayload stats{};
};
#pragma pack(pop)
static_assert(sizeof(LONG)==4&&sizeof(DWORD)==4,"Unexpected Win32 input IPC ABI");
static_assert(sizeof(Hands::TrackingFrame)==264,"Unexpected tracking frame ABI");
static_assert(sizeof(FramePayload)==280&&sizeof(StatsPayload)==64,"Unexpected input payload ABI");
static_assert(sizeof(SharedInput)==448&&alignof(SharedInput)==64,"Unexpected input mapping ABI");
static_assert(offsetof(SharedInput,sample)==64&&offsetof(SharedInput,stats)==344,"Unexpected input mapping offsets");
static_assert(std::is_standard_layout<SharedInput>::value&&std::is_trivially_copyable<SharedInput>::value,
    "Input mapping must be pointer-free copyable wire data");

inline bool MappingName(DWORD gamePid,wchar_t* destination,size_t characters) {
    if(!gamePid||!destination||!characters)return false;
    const int written=std::swprintf(destination,characters,L"Local\\BloodMoneyTouchInput-%lu",gamePid);
    return written>0&&static_cast<size_t>(written)<characters;
}
inline bool Compatible(const SharedInput& shared,DWORD gamePid) {
    return shared.magic==Magic&&shared.version==Version&&shared.bytes==sizeof(SharedInput)&&shared.gamePid==gamePid;
}
inline void Initialize(SharedInput& shared,DWORD gamePid,DWORD now) {
    std::memset(&shared,0,sizeof(shared));shared.magic=Magic;shared.version=Version;
    shared.bytes=sizeof(shared);shared.gamePid=gamePid;
    InterlockedExchange(&shared.producerHeartbeatTick,static_cast<LONG>(now));
}
inline void PublishFrame(SharedInput& shared,const Hands::TrackingFrame& frame,const HandsInput::Gates& gates,DWORD now) {
    FramePayload payload{};payload.frame=frame;
    payload.reserved=gates.fireAllowedMask&3u;
    payload.bodyTurn=gates.bodyTurn;payload.bodyPitch=gates.bodyPitch;
    payload.gates=(gates.enabled?Enabled:0)|(gates.focused?Focused:0)|(gates.gameplay?Gameplay:0)|(gates.menu?Menu:0)|(gates.cutscene?Cutscene:0)|(gates.inventory?Inventory:0)|(gates.physicalCrouch?PhysicalCrouch:0)|(gates.nativeThrow?NativeThrow:0)|(gates.requiemWake?RequiemWake:0)|(gates.walkOnly?WalkOnly:0)|(gates.nativeContextPickup?NativeContextPickup:0)|(gates.map?Map:0)|SuppressNativeInventory;
    InterlockedIncrement(&shared.producerSequence);MemoryBarrier();shared.sample=payload;MemoryBarrier();
    InterlockedIncrement(&shared.producerSequence);
    InterlockedExchange(&shared.producerHeartbeatTick,static_cast<LONG>(now));
}
inline bool ReadFrame(SharedInput& shared,FramePayload& destination) {
    for(int attempt=0;attempt<3;++attempt) {
        const LONG before=InterlockedCompareExchange(&shared.producerSequence,0,0);if(before&1)continue;
        MemoryBarrier();const FramePayload copy=shared.sample;MemoryBarrier();
        if(InterlockedCompareExchange(&shared.producerSequence,0,0)==before) {destination=copy;return true;}
    }
    destination={};return false;
}
inline HandsInput::Gates Gates(const FramePayload& payload) {
    return {(payload.gates&Enabled)!=0,(payload.gates&Focused)!=0,(payload.gates&Gameplay)!=0,(payload.gates&Menu)!=0,(payload.gates&Cutscene)!=0,payload.reserved&3u,(payload.gates&Inventory)!=0,payload.bodyTurn,payload.bodyPitch,(payload.gates&PhysicalCrouch)!=0,(payload.gates&NativeThrow)!=0,(payload.gates&RequiemWake)!=0,(payload.gates&WalkOnly)!=0,(payload.gates&NativeContextPickup)!=0,(payload.gates&Map)!=0};
}
inline void PublishStats(SharedInput& shared,const StatsPayload& stats,DWORD now) {
    InterlockedIncrement(&shared.statsSequence);MemoryBarrier();shared.stats=stats;MemoryBarrier();
    InterlockedIncrement(&shared.statsSequence);
    InterlockedExchange(&shared.hostHeartbeatTick,static_cast<LONG>(now));
}
inline bool ReadStats(SharedInput& shared,StatsPayload& destination) {
    for(int attempt=0;attempt<3;++attempt) {
        const LONG before=InterlockedCompareExchange(&shared.statsSequence,0,0);if(before&1)continue;
        MemoryBarrier();const StatsPayload copy=shared.stats;MemoryBarrier();
        if(InterlockedCompareExchange(&shared.statsSequence,0,0)==before) {destination=copy;return true;}
    }
    destination={};return false;
}
inline bool ReadStatus(SharedInput& shared,StatsPayload& destination) {return ReadStats(shared,destination);}
} // namespace HandsInputIPC
