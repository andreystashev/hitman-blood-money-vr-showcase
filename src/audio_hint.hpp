#pragma once
#include <windows.h>
#include <cstdint>
#include <cwchar>
#include <string>

// Optional, separate IPC: does not change the frame/controller wire formats.
// Hosts identify an endpoint when their runtime provides an audio-device API.
namespace AudioHint {
constexpr std::uint32_t Magic=0x424d4155,Version=1;
struct Shared {
    std::uint32_t magic,version,bytes,gamePid;
    volatile LONG producer,sequence;
    std::uint32_t backend,tick;
    wchar_t endpoint[128];
};
static_assert(sizeof(Shared)==288,"Audio hint IPC must match x86/x64");
inline LONG Atomic(volatile LONG& value){return InterlockedCompareExchange(&value,0,0);}
inline void Name(wchar_t* buffer,DWORD pid){swprintf(buffer,100,L"Local\\BloodMoneyVR-Audio-%lu",pid);}
inline bool Compatible(const Shared& data,DWORD pid){return data.magic==Magic&&data.version==Version&&data.bytes==sizeof(Shared)&&data.gamePid==pid;}
struct Writer {
    HANDLE mapping=nullptr;Shared* shared=nullptr;bool claimed=false;
    ~Writer(){Close();}
    void Close(){
        if(shared){if(claimed&&Atomic(shared->producer)==LONG(GetCurrentProcessId())){
            Publish(L"");InterlockedCompareExchange(&shared->producer,0,LONG(GetCurrentProcessId()));}
            UnmapViewOfFile(shared);shared=nullptr;}
        if(mapping){CloseHandle(mapping);mapping=nullptr;}
        claimed=false;
    }
    bool Open(DWORD gamePid,unsigned backend){
        Close();wchar_t name[100]{};Name(name,gamePid);
        mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),name);
        if(!mapping)return false;const bool fresh=GetLastError()!=ERROR_ALREADY_EXISTS;
        shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
        if(!shared){Close();return false;}
        if(fresh){shared->version=Version;shared->bytes=sizeof(Shared);shared->gamePid=gamePid;MemoryBarrier();shared->magic=Magic;}
        if(!Compatible(*shared,gamePid)){Close();return false;}
        const auto prior=Atomic(shared->producer);
        if(prior){HANDLE process=OpenProcess(SYNCHRONIZE,FALSE,DWORD(prior));
            const bool dead=process?WaitForSingleObject(process,0)==WAIT_OBJECT_0:GetLastError()==ERROR_INVALID_PARAMETER;
            if(process)CloseHandle(process);if(!dead){UnmapViewOfFile(shared);shared=nullptr;Close();return false;}}
        if(InterlockedCompareExchange(&shared->producer,LONG(GetCurrentProcessId()),prior)!=prior){UnmapViewOfFile(shared);shared=nullptr;Close();return false;}
        claimed=true;shared->backend=backend;Publish(L"");return true;
    }
    void Publish(const std::wstring& endpoint){
        if(!shared||!claimed||Atomic(shared->producer)!=LONG(GetCurrentProcessId()))return;
        auto sequence=Atomic(shared->sequence);if(sequence&1)++sequence;
        InterlockedExchange(&shared->sequence,sequence+1);
        std::wcsncpy(shared->endpoint,endpoint.c_str(),127);shared->endpoint[127]=0;shared->tick=GetTickCount();
        MemoryBarrier();InterlockedExchange(&shared->sequence,sequence+2);
    }
};
struct Reader {
    HANDLE mapping=nullptr,producer=nullptr;Shared* shared=nullptr;DWORD producerPid=0;
    std::wstring producerImage;
    ~Reader(){Close();}
    void Close(){if(shared)UnmapViewOfFile(shared);shared=nullptr;if(mapping)CloseHandle(mapping);mapping=nullptr;
        if(producer)CloseHandle(producer);producer=nullptr;producerPid=0;producerImage.clear();}
    bool Read(DWORD gamePid,unsigned backend,const std::wstring& expectedExecutable,std::wstring& endpoint){
        endpoint.clear();
        if(!mapping){wchar_t name[100]{};Name(name,gamePid);mapping=OpenFileMappingW(FILE_MAP_READ,FALSE,name);
            if(!mapping)return false;shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,sizeof(Shared)));}
        if(!shared||!Compatible(*shared,gamePid)){Close();return false;}
        // FILE_MAP_READ: use ordinary volatile reads, never an interlocked write.
        const auto sequence=shared->sequence;if(!sequence||(sequence&1))return false;MemoryBarrier();
        const DWORD pid=DWORD(shared->producer);const auto kind=shared->backend,tick=shared->tick;
        wchar_t value[128]{};std::wmemcpy(value,shared->endpoint,128);MemoryBarrier();
        if(shared->sequence!=sequence||!pid||kind!=backend||GetTickCount()-tick>5000||value[127])return false;
        if(pid!=producerPid||_wcsicmp(producerImage.c_str(),expectedExecutable.c_str())){
            if(producer)CloseHandle(producer);producer=nullptr;producerPid=0;
            HANDLE next=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!next)return false;
            wchar_t image[32768]{};DWORD count=32768;
            if(!QueryFullProcessImageNameW(next,0,image,&count)||_wcsicmp(image,expectedExecutable.c_str())){CloseHandle(next);return false;}
            producer=next;producerPid=pid;producerImage=expectedExecutable;
        }
        if(!producer||WaitForSingleObject(producer,0)!=WAIT_TIMEOUT)return false;
        endpoint=value;return true;
    }
};
}
