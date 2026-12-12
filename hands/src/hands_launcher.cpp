#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cwchar>
#include <cerrno>
#include <climits>
#include "profile.hpp"
#include "game_runtime.hpp"

namespace {
bool AlreadyLoaded(DWORD pid) {
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid);
    if(snapshot==INVALID_HANDLE_VALUE)return true; // Do not attach when module enumeration fails.
    MODULEENTRY32W entry{};entry.dwSize=sizeof(entry);bool found=false;
    if(Module32FirstW(snapshot,&entry))do {
        if(_wcsicmp(entry.szModule,L"BloodMoneyHands.dll")==0){found=true;break;}
    }while(Module32NextW(snapshot,&entry));
    else found=true;
    CloseHandle(snapshot);return found;
}
DWORD FindGame() {
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(snapshot==INVALID_HANDLE_VALUE)return 0;
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);DWORD pid=0;
    if(Process32FirstW(snapshot,&entry))do {
        if(_wcsicmp(entry.szExeFile,L"HitmanBloodMoney.exe")==0) {
            if(pid){pid=0;break;} // Require --attach PID when several games are open.
            pid=entry.th32ProcessID;
        }
    }while(Process32NextW(snapshot,&entry));
    CloseHandle(snapshot);return pid;
}
bool Load(HANDLE process,const wchar_t* path) {
    const SIZE_T size=(wcslen(path)+1)*sizeof(wchar_t);
    void* remote=VirtualAllocEx(process,nullptr,size,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    if(!remote)return false;
    SIZE_T written=0;
    if(!WriteProcessMemory(process,remote,path,size,&written)||written!=size) {
        VirtualFreeEx(process,remote,0,MEM_RELEASE);return false;
    }
    auto load=reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"LoadLibraryW"));
    HANDLE thread=load?CreateRemoteThread(process,nullptr,0,load,remote,0,nullptr):nullptr;
    if(!thread){VirtualFreeEx(process,remote,0,MEM_RELEASE);return false;}
    const DWORD wait=WaitForSingleObject(thread,15000);DWORD result=0;
    if(wait==WAIT_OBJECT_0) {
        GetExitCodeThread(thread,&result);VirtualFreeEx(process,remote,0,MEM_RELEASE);
    }
    // Keep the argument allocation if LoadLibrary is still running after a timeout.
    CloseHandle(thread);return wait==WAIT_OBJECT_0&&result!=0;
}
}

int wmain(int argc,wchar_t** argv) {
    DWORD pid=0;
    if(argc==2&&wcscmp(argv[1],L"--attach-auto")==0)pid=FindGame();
    else if(argc==3&&wcscmp(argv[1],L"--attach")==0) {
        wchar_t* end=nullptr;errno=0;
        const unsigned long value=wcstoul(argv[2],&end,10);
        if(!errno&&end!=argv[2]&&!*end&&argv[2][0]!=L'-'&&value>0&&value<=ULONG_MAX)pid=value;
    } else {
        std::puts("Usage: LaunchHands.exe --attach-auto | --attach PID\nStart the existing camera prototype and load a mission first.");return 1;
    }
    if(!pid){std::puts("Cannot select one running Blood Money process. Start the game or use --attach PID.");return 2;}
    HANDLE process=OpenProcess(PROCESS_CREATE_THREAD|PROCESS_QUERY_INFORMATION|
        PROCESS_VM_OPERATION|PROCESS_VM_WRITE|PROCESS_VM_READ|SYNCHRONIZE,FALSE,pid);
    if(!process){std::printf("OpenProcess failed: %lu\n",GetLastError());return 3;}
    wchar_t exe[MAX_PATH]{};DWORD length=MAX_PATH;char digest[65]{};
    if(!QueryFullProcessImageNameW(process,0,exe,&length)||
       !HashFile(exe,digest)||!GameProfile::SupportedHash(digest)) {
        std::printf("Unsupported process EXE. SHA256: %s\n",digest);CloseHandle(process);return 4;
    }
    if(AlreadyLoaded(pid)) {
        std::puts("Hands module already loaded, or module list unavailable. Check hands-status.json; restart the game to replace a DLL.");
        CloseHandle(process);return 5;
    }
    wchar_t dll[MAX_PATH]{};
    constexpr wchar_t dllName[]=L"BloodMoneyHands.dll";
    DWORD dllLength=GetModuleFileNameW(nullptr,dll,MAX_PATH);
    wchar_t* tail=wcsrchr(dll,L'\\');
    if(!dllLength||dllLength>=MAX_PATH||!tail||
       static_cast<size_t>(tail-dll+1)+sizeof(dllName)/sizeof(dllName[0])>MAX_PATH) {
        CloseHandle(process);return 6;
    }
    wcscpy(tail+1,dllName);
    if(GetFileAttributesW(dll)==INVALID_FILE_ATTRIBUTES) {
        std::puts("BloodMoneyHands.dll missing beside launcher.");CloseHandle(process);return 6;
    }
    const bool ok=GameRuntime::Wait(process)&&Load(process,dll);CloseHandle(process);
    if(!ok){std::puts("DLL load failed or timed out.");return 7;}
    std::printf("Hands DLL loaded into PID %lu. Installation is reported separately in hands-status.json.\n",pid);
    std::puts("F11: toggle experimental hands. F12: calibrate controllers. Controls require game focus.\nClose the game to remove this module.");
    return 0;
}
