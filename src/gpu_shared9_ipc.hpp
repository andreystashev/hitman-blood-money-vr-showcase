#pragma once
#include "gpu_frame_objects.hpp"
#include "vr_ipc.hpp"
#include <memory>

// A separate side channel from GPUFrame v1 (D3D9On12 and NT fences). The
// D3D11 host owns legacy KMT textures that the D3D9 game imports via DXVK.
// Adapted from the Kane & Lynch 2 VR Shared9 protocol (33e25d3, 1bf8bd4).
namespace SharedD3D9 {
constexpr unsigned Magic=0x3953474b,Version=2,PerEye=3,Slots=PerEye*2;
constexpr unsigned SlotTag=0x80000000u;
enum : LONG { Free=0,Writing=1,Ready=2,Reading=3,ReadPending=4 };

inline LONG Load(const volatile LONG& value) {
    return InterlockedCompareExchange(const_cast<volatile LONG*>(&value),0,0);
}
inline std::uint64_t Born(HANDLE process) {
    FILETIME creation{},exit{},kernel{},user{};
    if(!GetProcessTimes(process,&creation,&exit,&kernel,&user))return 0;
    return (std::uint64_t(creation.dwHighDateTime)<<32)|creation.dwLowDateTime;
}
inline bool SameAdapter(LUID a,LUID b) {
    return a.HighPart==b.HighPart&&a.LowPart==b.LowPart;
}

#pragma pack(push,8)
struct Identity {
    std::uint32_t magic,version,bytes,pid;
    std::uint64_t creation;
    std::uint8_t reserved[40];
};
struct Source {
    volatile LONG sequence;
    std::uint32_t request;
    volatile LONG tick;
    std::uint32_t width,height;
    LUID adapter;
    volatile LONG accepted;
    std::uint8_t reserved[32];
};
struct Offer {
    volatile LONG sequence,pid,tick,enabled;
    std::uint64_t creation;
    std::uint32_t request,generation,width,height,format;
    LUID adapter;
    std::uint32_t pad;
    std::uint64_t handles[Slots];
    volatile LONG failedRequest;
    std::uint8_t reserved[20];
};
struct alignas(64) Slot {
    volatile LONG state;
    std::uint32_t generation;
    std::uint64_t serial;
    std::uint32_t epoch,mask;
    VRIPC::EyeMetadata metadata;
    std::uint64_t queuedCounter,readyCounter;
    std::uint8_t reserved[8];
};
struct alignas(64) Shared { Identity identity; Source source; Offer offer; Slot slots[Slots]; };
#pragma pack(pop)

static_assert(sizeof(Identity)==64&&sizeof(Source)==64&&sizeof(Offer)==128,"Shared9 header ABI");
static_assert(sizeof(Slot)==128&&offsetof(Slot,generation)==4&&offsetof(Slot,metadata)==24,"Shared9 slot ABI");
static_assert(offsetof(Shared,slots)==256&&sizeof(Shared)==1024,"Shared9 wire ABI");
static_assert(offsetof(Slot,queuedCounter)==104&&offsetof(Slot,readyCounter)==112,"Shared9 timing offsets");

struct Request { unsigned id=0,width=0,height=0; LUID adapter{}; };
struct Description {
    unsigned request=0,generation=0,width=0,height=0,format=0;
    LUID adapter{};
    std::uint64_t handles[Slots]{};
};
inline bool ValidSize(unsigned width,unsigned height) {
    return width>=16&&height>=16&&width<=VRIPC::kMaxWidth&&height<=VRIPC::kMaxHeight;
}
inline bool Compatible(const Shared* shared,DWORD pid,std::uint64_t creation) {
    return shared&&shared->identity.magic==Magic&&shared->identity.version==Version&&
        shared->identity.bytes==sizeof(Shared)&&shared->identity.pid==pid&&creation&&shared->identity.creation==creation;
}
inline void Name(wchar_t* output,std::size_t count,DWORD pid) {
    std::swprintf(output,count,L"Local\\BloodMoneyVR-Shared9-v2-%lu",pid);
}
inline bool ReadRequest(const Shared& shared,Request& request) {
    const auto seq=Load(shared.source.sequence);
    if(!seq||(seq&1))return false;
    const Request value{shared.source.request,shared.source.width,shared.source.height,shared.source.adapter};
    MemoryBarrier();
    if(seq!=Load(shared.source.sequence))return false;
    request=value;
    return true;
}
inline bool ReadOffer(const Shared& shared,Description& offer) {
    const auto seq=Load(shared.offer.sequence);
    if(!seq||(seq&1))return false;
    Description value{shared.offer.request,shared.offer.generation,shared.offer.width,shared.offer.height,
        shared.offer.format,shared.offer.adapter,{}};
    std::memcpy(value.handles,shared.offer.handles,sizeof(value.handles));
    MemoryBarrier();
    if(seq!=Load(shared.offer.sequence))return false;
    offer=value;
    return true;
}
inline bool Change(Slot& slot,unsigned generation,LONG from,LONG to) {
    const auto prefix=std::uint64_t(generation)<<32;
    const auto expected=LONG64(prefix|unsigned(from));
    return InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(&slot),LONG64(prefix|unsigned(to)),expected)==expected;
}

struct Section {
    GPUFrame::Handle handle;
    Shared* shared=nullptr;
    ~Section(){if(shared)UnmapViewOfFile(shared);}
};
inline std::shared_ptr<Section> OpenSection(DWORD pid,std::uint64_t creation,bool create) {
    if(!pid||!creation)return {};
    wchar_t name[100]{};
    Name(name,100,pid);
    std::shared_ptr<Section> section;
    try {section=std::make_shared<Section>();}
    catch(...){return {};}
    section->handle.p=create?CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),name):
        OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
    if(!section->handle.p)return {};
    const bool existed=create&&GetLastError()==ERROR_ALREADY_EXISTS;
    section->shared=static_cast<Shared*>(MapViewOfFile(section->handle.p,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
    if(!section->shared)return {};
    if(create&&!existed){
        std::memset(section->shared,0,sizeof(Shared));
        section->shared->identity={0,Version,sizeof(Shared),pid,creation,{}};
        InterlockedExchange(reinterpret_cast<volatile LONG*>(&section->shared->identity.magic),Magic);
    }
    return Compatible(section->shared,pid,creation)?section:nullptr;
}
}
