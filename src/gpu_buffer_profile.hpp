#pragma once
// Opt-in API diagnostics. Never changes resource descriptors, Lock flags,
// returned pointers, HRESULTs, draw submission, or resource ownership.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "MinHook.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <algorithm>
#include <utility>
#include <cwchar>
#ifdef _MSC_VER
#include <intrin.h>
#define GPU_BUFFER_PROFILE_CALLER() reinterpret_cast<std::uintptr_t>(_ReturnAddress())
#else
#define GPU_BUFFER_PROFILE_CALLER() reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))
#endif

namespace GPUBufferProfile {
enum Operation:unsigned {BufferLock,BufferUnlock,Capture,Readback,PixelMap,Publish,NativePresent,
    GPUPublishLock,GPUUnwrap,GPUSubmit,GPUReturn,PairBlit,StereoLeftRender,StereoRightRender,OperationCount};
inline constexpr const char* Names[]={"bufferLock","bufferUnlock","capture","readback","pixelMap","publish","nativePresent",
    "gpuPublishLock","gpuUnwrap","gpuSubmit","gpuReturn","pairBlit","stereoLeftRender","stereoRightRender"};
// Retain a full worker interval even when DXVK makes hundreds of short
// buffer calls worth sampling per second.
inline constexpr unsigned HookCapacity=12,EventCapacity=2048;
struct Counter {std::atomic<std::uint64_t> calls{0},totalUs{0},maxUs{0},slowCalls{0},failures{0},requestedBytes{0},zeroSizeCalls{0};};
struct Event {std::uint64_t sequence=0,startUs=0,wallUs=0,frame=0;std::uintptr_t resource=0,caller=0;
    unsigned thread=0,operation=0,kind=0,offset=0,bytes=0,flags=0,capacity=0,usage=0,pool=0;HRESULT result=S_OK;};
struct Entry {std::atomic<unsigned> state{0},kind{0};std::atomic<void*> target{nullptr},original{nullptr};unsigned operation=0;std::int32_t status=0;};
inline std::atomic<bool> enabled{false};
inline std::array<std::atomic<void*>,4> probedDevices{};
inline std::atomic<std::uint64_t> probeFailures{0};
inline Counter counters[OperationCount],lockFlags[4]; // zero, DISCARD, NOOVERWRITE, other
inline std::array<Entry,HookCapacity> entries;
inline SRWLOCK entryLock=SRWLOCK_INIT,eventLock=SRWLOCK_INIT;
inline std::array<Event,EventCapacity> events;
inline std::uint64_t eventSequence=0;
inline std::atomic<std::uint64_t> droppedEvents{0},untrackedTargets{0},frames{0},frameIntervalTotalUs{0},frameIntervalMaxUs{0},lastFrameUs{0};
inline std::wstring directory;inline std::string tag;
inline HANDLE file=INVALID_HANDLE_VALUE;inline std::wstring stem;inline unsigned part=0;
inline std::uint64_t fileBytes=0,lastTick=0,after=0;inline bool capped=false;
inline constexpr std::uint64_t PartBytes=16u*1024u*1024u;
inline std::uint64_t Frequency(){static const auto f=[](){LARGE_INTEGER n{};QueryPerformanceFrequency(&n);return std::uint64_t(n.QuadPart);}();return f;}
inline std::uint64_t Clock(){LARGE_INTEGER n{};QueryPerformanceCounter(&n);const auto f=Frequency(),v=std::uint64_t(n.QuadPart);return f?(v/f)*1000000+(v%f)*1000000/f:0;}
inline void Maximum(std::atomic<std::uint64_t>& target,std::uint64_t value){auto old=target.load(std::memory_order_relaxed);while(old<value&&!target.compare_exchange_weak(old,value,std::memory_order_relaxed)){};}
inline std::string Quote(const std::string& value){std::string out="\"";for(unsigned char c:value){if(c=='"'||c=='\\'){out+='\\';out+=char(c);}else if(c>=32)out+=char(c);else out+=' ';}return out+'"';}
inline std::string Utf8(const std::wstring& value){const auto n=WideCharToMultiByte(CP_UTF8,0,value.data(),int(value.size()),nullptr,0,nullptr,nullptr);std::string out(n>0?n:0,'\0');if(n>0)WideCharToMultiByte(CP_UTF8,0,value.data(),int(value.size()),out.data(),n,nullptr,nullptr);return out;}
inline bool Read(std::uintptr_t at,void* output,std::size_t bytes){SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),output,bytes,&got)&&got==bytes;}
inline void Count(Counter& c,std::uint64_t us,HRESULT result,unsigned bytes){c.calls.fetch_add(1,std::memory_order_relaxed);c.totalUs.fetch_add(us,std::memory_order_relaxed);Maximum(c.maxUs,us);if(us>=1000)c.slowCalls.fetch_add(1,std::memory_order_relaxed);if(FAILED(result))c.failures.fetch_add(1,std::memory_order_relaxed);c.requestedBytes.fetch_add(bytes,std::memory_order_relaxed);if(!bytes)c.zeroSizeCalls.fetch_add(1,std::memory_order_relaxed);}
using GetType=unsigned(STDMETHODCALLTYPE*)(void*);
using GetDesc=HRESULT(STDMETHODCALLTYPE*)(void*,void*);
struct BufferDesc {unsigned format=0,type=0,usage=0,pool=0,size=0,fvf=0;};
inline void Record(Event e){
    Count(counters[e.operation],e.wallUs,e.result,e.bytes);
    if(e.operation==BufferLock){const unsigned bucket=!e.flags?0:(e.flags&0x2000)?1:(e.flags&0x1000)?2:3;Count(lockFlags[bucket],e.wallUs,e.result,e.bytes);}
    static std::atomic<std::uint64_t> sample{0};
    if(e.wallUs<500&&sample.fetch_add(1,std::memory_order_relaxed)%128)return;
    // Descriptor queries are diagnostic samples after the timed call, never
    // part of its wall time and never used to authorize a resource write.
    if(e.resource&&(e.operation==BufferLock||e.operation==BufferUnlock)){
        std::uintptr_t table=0,fn=0;BufferDesc d{};
        if(Read(e.resource,&table,sizeof(table))&&Read(table+13*sizeof(void*),&fn,sizeof(fn))&&fn&&
           SUCCEEDED(reinterpret_cast<GetDesc>(fn)(reinterpret_cast<void*>(e.resource),&d))){
            e.capacity=d.size;e.usage=d.usage;e.pool=d.pool;if(d.type==6)e.kind=1;else if(d.type==7)e.kind=2;}
    }
    if(TryAcquireSRWLockExclusive(&eventLock)){e.sequence=++eventSequence;events[(e.sequence-1)%EventCapacity]=e;ReleaseSRWLockExclusive(&eventLock);}
    else droppedEvents.fetch_add(1,std::memory_order_relaxed);
}
using Lock=HRESULT(STDMETHODCALLTYPE*)(void*,UINT,UINT,void**,DWORD);
using Unlock=HRESULT(STDMETHODCALLTYPE*)(void*);
template<unsigned I> HRESULT STDMETHODCALLTYPE LockHook(void* resource,UINT offset,UINT bytes,void** output,DWORD flags){
    const auto original=reinterpret_cast<Lock>(entries[I].original.load(std::memory_order_acquire));
    if(!enabled.load(std::memory_order_relaxed))return original(resource,offset,bytes,output,flags);
    const DWORD incoming=GetLastError();Event e;e.startUs=Clock();e.operation=BufferLock;e.kind=entries[I].kind.load();e.resource=reinterpret_cast<std::uintptr_t>(resource);
    e.offset=offset;e.bytes=bytes;e.flags=flags;e.thread=GetCurrentThreadId();e.frame=frames.load(std::memory_order_relaxed);e.caller=GPU_BUFFER_PROFILE_CALLER();
    const auto start=Clock();SetLastError(incoming);const auto result=original(resource,offset,bytes,output,flags);const DWORD outgoing=GetLastError();
    e.wallUs=Clock()-start;e.result=result;Record(e);SetLastError(outgoing);return result;
}
template<unsigned I> HRESULT STDMETHODCALLTYPE UnlockHook(void* resource){
    const auto original=reinterpret_cast<Unlock>(entries[I].original.load(std::memory_order_acquire));
    if(!enabled.load(std::memory_order_relaxed))return original(resource);
    const DWORD incoming=GetLastError();Event e;e.startUs=Clock();e.operation=BufferUnlock;e.kind=entries[I].kind.load();e.resource=reinterpret_cast<std::uintptr_t>(resource);
    e.thread=GetCurrentThreadId();e.frame=frames.load(std::memory_order_relaxed);e.caller=GPU_BUFFER_PROFILE_CALLER();
    const auto start=Clock();SetLastError(incoming);const auto result=original(resource);const DWORD outgoing=GetLastError();
    e.wallUs=Clock()-start;e.result=result;Record(e);SetLastError(outgoing);return result;
}
template<std::size_t... I> auto LockHooks(std::index_sequence<I...>){return std::array<void*,sizeof...(I)>{reinterpret_cast<void*>(&LockHook<I>)...};}
template<std::size_t... I> auto UnlockHooks(std::index_sequence<I...>){return std::array<void*,sizeof...(I)>{reinterpret_cast<void*>(&UnlockHook<I>)...};}
inline void ObserveTarget(void* target,unsigned operation,unsigned kind){
    if(!target)return;
    for(auto& entry:entries)if(entry.state.load(std::memory_order_acquire)&&entry.target.load()==target){if(entry.operation==operation&&entry.kind.load()!=kind)entry.kind=3;return;}
    if(!TryAcquireSRWLockExclusive(&entryLock)){untrackedTargets.fetch_add(1);return;}
    for(auto& entry:entries)if(entry.state.load()&&entry.target.load()==target){ReleaseSRWLockExclusive(&entryLock);return;}
    for(auto& entry:entries)if(!entry.state.load()){
        entry.operation=operation;entry.kind=kind;entry.target=target;entry.state.store(1,std::memory_order_release);ReleaseSRWLockExclusive(&entryLock);return;}
    ReleaseSRWLockExclusive(&entryLock);untrackedTargets.fetch_add(1);
}
// D3D8 and D3D9 VB/IB share these SDK ABI slots (Lock11/Unlock12/GetDesc13).
// Caller owns a temporary reference and releases it after this observation.
inline void ObserveBuffer(void* buffer,unsigned kind){
    if(!enabled.load(std::memory_order_relaxed)||!buffer)return;const DWORD error=GetLastError();
    std::uintptr_t table=0;void* methods[2]{};
    if(Read(reinterpret_cast<std::uintptr_t>(buffer),&table,sizeof(table))&&Read(table+11*sizeof(void*),methods,sizeof(methods))){
        if(methods[0]!=methods[1]){ObserveTarget(methods[0],BufferLock,kind);ObserveTarget(methods[1],BufferUnlock,kind);}}
    SetLastError(error);
}
inline void Frame(){if(!enabled.load(std::memory_order_relaxed))return;const DWORD error=GetLastError();const auto now=Clock(),prior=lastFrameUs.exchange(now);
    frames.fetch_add(1);if(prior&&now>=prior){frameIntervalTotalUs.fetch_add(now-prior);Maximum(frameIntervalMaxUs,now-prior);}SetLastError(error);}
inline void ResetDevices(){for(auto& d:probedDevices)d.store(nullptr,std::memory_order_release);}
template<unsigned Version,class Device,class VertexBuffer,class IndexBuffer,class Pool,class Format>
void DeviceFrame(Device* device,Pool pool,Format indexFormat){
    if(!enabled.load(std::memory_order_relaxed)||!device)return;const DWORD error=GetLastError();Frame();
    VertexBuffer* vb=nullptr;IndexBuffer* ib=nullptr;UINT stride=0,offset=0;
    if constexpr(Version==9){device->GetStreamSource(0,&vb,&offset,&stride);device->GetIndices(&ib);}
    else{device->GetStreamSource(0,&vb,&stride);device->GetIndices(&ib,&offset);}
    if(vb){ObserveBuffer(vb,1);vb->Release();}if(ib){ObserveBuffer(ib,2);ib->Release();}
    bool probe=false;
    for(auto& slot:probedDevices){if(slot.load(std::memory_order_acquire)==device)break;void* empty=nullptr;
        if(slot.compare_exchange_strong(empty,device,std::memory_order_acq_rel)){probe=true;break;}}
    // Two private 64-byte resources discover the API implementation even if
    // the final UI draw used UP and left stream0 null. No binding is changed.
    // They are released immediately, once per actual device/Reset, not per frame.
    if(probe){vb=nullptr;ib=nullptr;HRESULT a,b;
        if constexpr(Version==9){a=device->CreateVertexBuffer(64,8,0,pool,&vb,nullptr);b=device->CreateIndexBuffer(64,8,indexFormat,pool,&ib,nullptr);}
        else{a=device->CreateVertexBuffer(64,8,0,pool,&vb);b=device->CreateIndexBuffer(64,8,indexFormat,pool,&ib);}
        if(FAILED(a)||FAILED(b))probeFailures.fetch_add(1);
        if(vb){ObserveBuffer(vb,1);vb->Release();}if(ib){ObserveBuffer(ib,2);ib->Release();}
    }
    SetLastError(error);
}
struct Scope {
    unsigned operation;std::uint64_t start=0;DWORD incoming=0;
    explicit Scope(unsigned op):operation(op){if(enabled.load(std::memory_order_relaxed)){incoming=GetLastError();start=Clock();SetLastError(incoming);}}
    ~Scope(){if(!start)return;const DWORD outgoing=GetLastError();Event e;e.operation=operation;e.startUs=start;e.wallUs=Clock()-start;e.thread=GetCurrentThreadId();e.frame=frames.load();Record(e);SetLastError(outgoing);}
};
template<class Function> auto Timed(unsigned operation,Function function){Scope scope(operation);return function();}
inline void Configure(const wchar_t* folder,const char* game,bool value){directory=folder?folder:L"";tag=game?game:"";enabled.store(value,std::memory_order_release);}
inline bool Enabled(){return enabled.load(std::memory_order_relaxed);}
inline bool Write(const std::string& text){if(file==INVALID_HANDLE_VALUE)return false;DWORD written=0;const bool okay=WriteFile(file,text.data(),DWORD(text.size()),&written,nullptr)&&written==text.size();if(okay)fileBytes+=written;return okay;}
inline bool OpenPart(){
    fileBytes=0;const auto path=stem+L"-part"+std::to_wstring(part)+L".jsonl";
    file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);return file!=INVALID_HANDLE_VALUE;
}
inline bool Open(){
    if(directory.empty()||capped)return false;const auto logs=directory+(directory.back()==L'\\'?L"":L"\\")+L"logs";
    if(!CreateDirectoryW(logs.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
    SYSTEMTIME now{};GetSystemTime(&now);FILETIME born{},end{},kernel{},user{};GetProcessTimes(GetCurrentProcess(),&born,&end,&kernel,&user);
    const auto creation=(std::uint64_t(born.dwHighDateTime)<<32)|born.dwLowDateTime;wchar_t name[180]{};
    std::swprintf(name,180,L"\\buffer-profile-%04u%02u%02uT%02u%02u%02u-%03u-%lu-%llu",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,now.wMilliseconds,GetCurrentProcessId(),static_cast<unsigned long long>(creation));
    stem=logs+name;if(!OpenPart())return false;
    wchar_t exe[32768]{};GetModuleFileNameW(nullptr,exe,32768);
    return Write("{\"event\":\"session\",\"formatVersion\":1,\"game\":"+Quote(tag)+",\"pid\":"+std::to_string(GetCurrentProcessId())+",\"processCreationFileTime\":"+std::to_string(creation)+",\"exe\":"+Quote(Utf8(exe))+",\"exeBase\":"+std::to_string(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)))+",\"qpcFrequency\":"+std::to_string(Frequency())+",\"failureCoverage\":\"bufferLock and bufferUnlock only; manual stage outcomes belong to existing mod logs\",\"detailPolicy\":\"all calls counted; calls >=500us and 1/128 other calls sampled; descriptors sampled after timing; no GPU flags changed\"}\n");
}
inline std::string CounterJSON(const Counter& c){return "{\"calls\":"+std::to_string(c.calls.load())+",\"totalUs\":"+std::to_string(c.totalUs.load())+",\"maxUs\":"+std::to_string(c.maxUs.load())+",\"slowCalls\":"+std::to_string(c.slowCalls.load())+",\"failures\":"+std::to_string(c.failures.load())+",\"requestedBytes\":"+std::to_string(c.requestedBytes.load())+",\"zeroSizeCalls\":"+std::to_string(c.zeroSizeCalls.load())+"}";}
inline void Tick(){
    const DWORD error=GetLastError();
    if(!enabled.load(std::memory_order_relaxed)){if(file!=INVALID_HANDLE_VALUE){FlushFileBuffers(file);CloseHandle(file);file=INVALID_HANDLE_VALUE;}SetLastError(error);return;}
    const auto locks=LockHooks(std::make_index_sequence<HookCapacity>{}),unlocks=UnlockHooks(std::make_index_sequence<HookCapacity>{});
    for(unsigned i=0;i<entries.size();++i){auto& e=entries[i];unsigned pending=1;if(!e.state.compare_exchange_strong(pending,2,std::memory_order_acq_rel))continue;
        void* original=nullptr;auto status=MH_CreateHook(e.target.load(),e.operation==BufferLock?locks[i]:unlocks[i],&original);
        if(status==MH_OK){e.original.store(original,std::memory_order_release);status=MH_EnableHook(e.target.load());}
        e.status=status;e.state.store(status==MH_OK?3u:4u,std::memory_order_release);
    }
    const auto now=GetTickCount64();if(lastTick&&now-lastTick<1000){SetLastError(error);return;}lastTick=now;
    if(file==INVALID_HANDLE_VALUE&&!Open()){SetLastError(error);return;}
    std::string text="{\"event\":\"sample\",\"tick\":"+std::to_string(now)+",\"qpcUs\":"+std::to_string(Clock())+",\"pid\":"+std::to_string(GetCurrentProcessId())+",\"frames\":"+std::to_string(frames.load())+",\"frameIntervalTotalUs\":"+std::to_string(frameIntervalTotalUs.load())+",\"frameIntervalMaxUs\":"+std::to_string(frameIntervalMaxUs.load())+",\"droppedEvents\":"+std::to_string(droppedEvents.load())+",\"untrackedTargets\":"+std::to_string(untrackedTargets.load())+",\"probeFailures\":"+std::to_string(probeFailures.load())+",\"counters\":{";
    for(unsigned i=0;i<OperationCount;++i)text+=(i?",":"")+Quote(Names[i])+":"+CounterJSON(counters[i]);
    text+="},\"lockFlagBuckets\":[";for(unsigned i=0;i<4;++i)text+=(i?",":"")+CounterJSON(lockFlags[i]);text+="],\"hooks\":[";
    bool comma=false;for(const auto& e:entries)if(e.state.load()){if(comma)text+=',';comma=true;
        HMODULE module=nullptr;wchar_t path[MAX_PATH]{};GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(e.target.load()),&module);if(module)GetModuleFileNameW(module,path,MAX_PATH);
        text+="{\"operation\":"+std::to_string(e.operation)+",\"kind\":"+std::to_string(e.kind.load())+",\"state\":"+std::to_string(e.state.load())+",\"status\":"+std::to_string(e.status)+",\"target\":"+std::to_string(reinterpret_cast<std::uintptr_t>(e.target.load()))+",\"module\":"+Quote(Utf8(path))+"}";}
    std::array<Event,EventCapacity> copied{};std::size_t count=0;std::uint64_t lost=0;
    AcquireSRWLockShared(&eventLock);const auto oldest=eventSequence>=EventCapacity?eventSequence-EventCapacity+1:1;
    const auto first=std::max(after+1,oldest);if(eventSequence>=first){lost=first-after-1;count=std::size_t(eventSequence-first+1);for(std::size_t i=0;i<count;++i)copied[i]=events[(first+i-1)%EventCapacity];}ReleaseSRWLockShared(&eventLock);
    text+="],\"overwritten\":"+std::to_string(lost)+",\"columns\":[\"seq\",\"startUs\",\"wallUs\",\"frame\",\"thread\",\"op\",\"kind\",\"resource\",\"caller\",\"offset\",\"bytes\",\"flags\",\"capacity\",\"usage\",\"pool\",\"result\"],\"events\":[";
    for(std::size_t i=0;i<count;++i){const auto& e=copied[i];char row[440]{};std::snprintf(row,sizeof(row),"%s[%llu,%llu,%llu,%llu,%u,%u,%u,%llu,%llu,%u,%u,%u,%u,%u,%u,%ld]",i?",":"",static_cast<unsigned long long>(e.sequence),static_cast<unsigned long long>(e.startUs),static_cast<unsigned long long>(e.wallUs),static_cast<unsigned long long>(e.frame),e.thread,e.operation,e.kind,static_cast<unsigned long long>(e.resource),static_cast<unsigned long long>(e.caller),e.offset,e.bytes,e.flags,e.capacity,e.usage,e.pool,static_cast<long>(e.result));text+=row;}
    text+="]}\n";
    if(fileBytes+text.size()>PartBytes){CloseHandle(file);file=INVALID_HANDLE_VALUE;if(++part>=4)capped=true;else OpenPart();}
    if(Write(text)){if(count)after=copied[count-1].sequence;FlushFileBuffers(file);}SetLastError(error);
}
}
