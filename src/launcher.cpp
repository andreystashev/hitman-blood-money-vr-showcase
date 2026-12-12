#include <windows.h>
#include <tlhelp32.h>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cwchar>
#include <string>
#include "profile.hpp"
#include "game_runtime.hpp"
#include "launcher_readiness.hpp"
#include "steam_launch.hpp"
#include "direct_launch.hpp"
#include "game_renderer.hpp"
#include "openvr.h"

namespace {
enum class ExistingModule { Missing, SamePath, OtherPath };

bool RegularFile(const std::wstring& path) {
    const DWORD attributes=GetFileAttributesW(path.c_str());
    return attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring NormalizePath(std::wstring path) {
    for(wchar_t& c:path)if(c==L'/')c=L'\\';
    if(path.compare(0,4,L"\\\\?\\")==0)path.erase(0,4);
    return path;
}

bool SamePath(const std::wstring& a,const std::wstring& b) {
    const auto first=NormalizePath(a),second=NormalizePath(b);
    return _wcsicmp(first.c_str(),second.c_str())==0;
}

DWORD ParsePid(const wchar_t* argument) {
    if(!argument||!argument[0]||argument[0]<L'0'||argument[0]>L'9')return 0;
    wchar_t* end=nullptr;errno=0;
    const unsigned long value=wcstoul(argument,&end,10);
    return !errno&&end!=argument&&!*end&&value>0&&value<=ULONG_MAX?static_cast<DWORD>(value):0;
}

struct ModuleRequest {
    std::wstring path;
    std::size_t name;
    ExistingModule existing=ExistingModule::Missing;

    explicit ModuleRequest(const std::wstring& expected):path(NormalizePath(expected)),
        name(path.find_last_of(L'\\')+1){}
};
DWORD InspectModules(DWORD pid,ModuleRequest* modules,std::size_t count) {
    for(std::size_t i=0;i<count;++i)modules[i].existing=ExistingModule::Missing;
    const HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid);
    if(snapshot==INVALID_HANDLE_VALUE)return GetLastError();
    MODULEENTRY32W entry{};entry.dwSize=sizeof(entry);
    bool loadLibraryReady=false;
    if(Module32FirstW(snapshot,&entry))do {
        if(!_wcsicmp(entry.szModule,L"kernel32.dll"))loadLibraryReady=true;
        for(std::size_t i=0;i<count;++i){
            auto& module=modules[i];
            if(module.existing==ExistingModule::OtherPath||
               _wcsicmp(entry.szModule,module.path.c_str()+module.name))continue;
            // Keep a foreign-path match even if another copy from our path
            // appears later in the same snapshot.
            module.existing=SamePath(entry.szExePath,module.path)?ExistingModule::SamePath:ExistingModule::OtherPath;
        }
    }while(Module32NextW(snapshot,&entry));
    else {const auto error=GetLastError();CloseHandle(snapshot);return error;}
    const auto error=GetLastError();
    CloseHandle(snapshot);
    if(error!=ERROR_NO_MORE_FILES)return error;
    return loadLibraryReady?ERROR_SUCCESS:ERROR_NOT_READY;
}

template<class Inspect,class Alive,class Clock,class Pause>
DWORD WaitForModules(DWORD timeout,Inspect inspect,Alive alive,Clock clock,Pause pause) {
    const auto started=clock();
    for(;;){
        if(!alive())return ERROR_PROCESS_ABORTED;
        const auto status=inspect();
        // A recognized EXE can already be readable while Windows is still
        // initializing its loader lists. Permanent access errors fail closed.
        if(status!=ERROR_BAD_LENGTH&&status!=ERROR_PARTIAL_COPY&&
           status!=ERROR_NO_MORE_FILES&&status!=ERROR_NOT_READY)return status;
        const DWORD elapsed=clock()-started;
        if(elapsed>=timeout)return status;
        const DWORD remaining=timeout-elapsed;
        pause(remaining<25?remaining:25);
    }
}

bool RemoteLoad(HANDLE process,const wchar_t* path) {
    const SIZE_T size=(wcslen(path)+1)*sizeof(wchar_t);
    void* remote=VirtualAllocEx(process,nullptr,size,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    if(!remote)return false;
    SIZE_T written=0;
    if(!WriteProcessMemory(process,remote,path,size,&written)||written!=size) {
        VirtualFreeEx(process,remote,0,MEM_RELEASE);return false;
    }
    const auto load=reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"LoadLibraryW"));
    HANDLE thread=load?CreateRemoteThread(process,nullptr,0,load,remote,0,nullptr):nullptr;
    if(!thread){VirtualFreeEx(process,remote,0,MEM_RELEASE);return false;}
    const DWORD wait=WaitForSingleObject(thread,15000);DWORD result=0;
    if(wait==WAIT_OBJECT_0) {
        GetExitCodeThread(thread,&result);
        VirtualFreeEx(process,remote,0,MEM_RELEASE);
    }
    // A timed-out LoadLibrary may still read its argument; retain it until process exit.
    CloseHandle(thread);return wait==WAIT_OBJECT_0&&result!=0;
}

struct Package {
    std::wstring folder,camera,openvr,hands;
    bool withHands=false;
};

bool FindPackage(bool offline,Package& package) {
    wchar_t path[MAX_PATH]{};
    const DWORD length=GetModuleFileNameW(nullptr,path,MAX_PATH);
    wchar_t* tail=wcsrchr(path,L'\\');
    if(!length||length>=MAX_PATH||!tail) {
        std::puts("Cannot resolve the launcher's directory.");return false;
    }
    package.folder.assign(path,static_cast<size_t>(tail-path+1));
    package.camera=package.folder+L"BloodMoneyCamera.dll";
    package.openvr=package.folder+L"openvr_api.dll";
    package.hands=package.folder+L"BloodMoneyHands.dll";
    package.withHands=!offline&&RegularFile(package.hands);
    for(const auto& required:{package.camera,package.openvr})if(!RegularFile(required)) {
        std::wprintf(L"Required file is missing beside the launcher: %ls\n",required.c_str());return false;
    }
    if(package.withHands)for(const wchar_t* name:{L"HandsRelay.exe",L"BloodMoneyHandsRelay64.dll",L"MetaTouchTracking.exe",L"TouchInput.exe",L"hands.ini"}) {
        if(!RegularFile(package.folder+name)) {
            std::wprintf(L"The VR hands package is incomplete: %ls is missing. No DLLs loaded.\n",name);return false;
        }
    }
    return true;
}

bool OfflineTrackingConfigured(const Package& package){
    wchar_t backend[32]{};
    GetPrivateProfileStringW(L"Tracking",L"Backend",L"Meta",backend,32,(package.folder+L"camera.ini").c_str());
    if(!_wcsicmp(backend,L"None"))return true;
    std::puts("Offline Steam/attach requires camera.ini [Tracking] Backend=None: an existing process does not inherit this launcher's offline environment. No DLLs loaded.");
    return false;
}

bool LoadPackage(HANDLE process,DWORD pid,const Package& package,bool loadHands) {
    ModuleRequest requests[]{ModuleRequest(package.camera),ModuleRequest(package.openvr),ModuleRequest(package.hands)};
    const std::size_t count=package.withHands?3:2;
    const auto status=WaitForModules(5000,[&](){return InspectModules(pid,requests,count);},
        [&](){return WaitForSingleObject(process,0)==WAIT_TIMEOUT;},[](){return GetTickCount();},[](DWORD ms){Sleep(ms);});
    if(status!=ERROR_SUCCESS){
        std::printf("Cannot inspect the game's loaded modules (error %lu). No additional DLLs loaded.\n",status);
        return false;
    }
    for(std::size_t i=0;i<count;++i) {
        if(requests[i].existing==ExistingModule::OtherPath) {
            std::puts("A VR DLL from another folder is already loaded. Restart the game using this launcher to avoid duplicate hooks.");return false;
        }
    }
    if(requests[1].existing==ExistingModule::Missing&&!RemoteLoad(process,package.openvr.c_str())) {
        std::puts("openvr_api.dll loading failed or timed out.");return false;
    }
    if(requests[0].existing==ExistingModule::Missing&&!RemoteLoad(process,package.camera.c_str())) {
        std::puts("BloodMoneyCamera.dll loading failed or timed out. Check camera.log.");return false;
    }
    if(loadHands&&package.withHands&&requests[2].existing==ExistingModule::Missing&&!RemoteLoad(process,package.hands.c_str())) {
        std::puts("Camera loaded, but BloodMoneyHands.dll loading failed or timed out. Check hands.log and restart the game before retrying.");return false;
    }
    return true;
}

bool SupportedProcess(HANDLE process,const GameProfile::Profile** selected=nullptr) {
    wchar_t exe[MAX_PATH]{};DWORD length=MAX_PATH;char digest[65]{};
    if(QueryFullProcessImageNameW(process,0,exe,&length)&&HashFile(exe,digest)){
        if(const auto* profile=GameProfile::IdentifyDigest(digest)){if(selected)*selected=profile;return true;}
    }
    std::printf("Unsupported process EXE. SHA256: %s\nNo DLLs loaded.\n",digest);return false;
}

struct StartupWindow {DWORD pid=0;bool ready=false;};
BOOL CALLBACK FindStartupWindow(HWND window,LPARAM parameter){
    auto& query=*reinterpret_cast<StartupWindow*>(parameter);DWORD pid=0;
    GetWindowThreadProcessId(window,&pid);RECT client{};
    if(pid==query.pid&&IsWindowVisible(window)&&!GetWindow(window,GW_OWNER)&&
       GetClientRect(window,&client)&&client.right>client.left&&client.bottom>client.top){
        query.ready=true;return FALSE;
    }
    return TRUE;
}
bool WaitStartup(HANDLE process,DWORD pid,const GameProfile::Profile& profile,DWORD timeoutMilliseconds=30000){
    std::printf("Waiting for the game window and native D3D9 device (up to %lu seconds).\n",timeoutMilliseconds/1000);
    const auto read=[&](std::uintptr_t address,void* output,std::size_t size){
        SIZE_T copied=0;return ReadProcessMemory(process,reinterpret_cast<const void*>(address),output,size,&copied)&&copied==size;
    };
    const auto window=[&](){StartupWindow query{pid,false};EnumWindows(FindStartupWindow,reinterpret_cast<LPARAM>(&query));return query.ready;};
    LauncherReadiness::Failure failure{};
    const bool ready=LauncherReadiness::Poll(profile.kind,timeoutMilliseconds,read,window,[](){return GetTickCount();},
        [&](){return WaitForSingleObject(process,0)==WAIT_TIMEOUT;},[](DWORD milliseconds){Sleep(milliseconds);},&failure);
    if(ready)std::printf("Game startup ready: profile=%s; game window and native D3D9 device verified.\n",profile.name);
    else std::fprintf(stderr,"Game startup %s: profile=%s reason=%s timeout=%lu ms.\n",
        failure.exited?"exited before ready":"not ready",profile.name,failure.reason,timeoutMilliseconds);
    return ready;
}

bool AttachGame(HANDLE process,DWORD pid,const GameProfile::Profile& profile,const Package& package){
    // Menu XML may be read while the native renderer is still starting.
    // The camera worker owns that parser hook and waits for its real D3D9
    // device separately. Controller modules retain the window/device gate.
    if(!GameRuntime::Wait(process)||!LoadPackage(process,pid,package,false)||!WaitStartup(process,pid,profile))return false;
    return !package.withHands||LoadPackage(process,pid,package,true);
}

void PrintReady(const Package& package) {
    std::puts(package.withHands?"Camera and hands DLLs loaded. Check logs/camera-status.json and logs/hands-status.json."
        :"Camera DLL loaded. Check logs/camera-status.json.");
    std::puts("F6: VR options. F7: recenter. F9: headset output toggle/retry.");
    if(package.withHands)std::puts("Hands and Touch controls use hands.ini. F11: hands toggle; F12: controller calibration. Enable F9, wear the headset and wake both Touch controllers.");
}

int SelfTest() {
    const bool ok=ParsePid(L"42")==42&&ParsePid(L"0")==0&&ParsePid(L"-1")==0&&
        ParsePid(L"+42")==0&&ParsePid(L"42junk")==0&&ParsePid(L"4294967296")==0&&
        SamePath(L"C:\\VR\\BloodMoneyHands.dll",L"c:/vr/bloodmoneyhands.dll")&&
        SamePath(L"\\\\?\\C:\\VR\\BloodMoneyHands.dll",L"C:\\VR\\BloodMoneyHands.dll")&&
        !SamePath(L"C:\\old\\BloodMoneyHands.dll",L"C:\\VR\\BloodMoneyHands.dll");
    std::puts(ok?"Launcher PID/path tests passed; no game or VR runtime opened.":"Launcher PID/path tests failed.");
    return ok?0:12;
}
}

int wmain(int argc,wchar_t** argv) {
    if(argc==2&&wcscmp(argv[1],L"--self-test")==0)return SelfTest();
    if(argc==2&&(wcscmp(argv[1],L"--help")==0||wcscmp(argv[1],L"-h")==0)) {
        std::puts("Usage: LaunchCamera.exe [--offline] \"path\\HitmanBloodMoney.exe\"\n       LaunchCamera.exe --attach PID | --check-vr | --self-test\nHands load automatically when BloodMoneyHands.dll is beside the launcher. Offline mode skips hands.\nSupported Steam builds launch through the installed Steam client (AppID 6860). Runtime code is verified before loading VR DLLs.");return 0;
    }
    bool offline=false;
    if(argc==3&&wcscmp(argv[1],L"--offline")==0) {
        offline=true;SetEnvironmentVariableW(L"BLOODMONEY_VR_OFFLINE",L"1");
        argv[1]=argv[2];argc=2;
    } else {
        wchar_t value[3]{};
        offline=GetEnvironmentVariableW(L"BLOODMONEY_VR_OFFLINE",value,3)==1&&value[0]==L'1';
    }
    if(argc==2&&wcscmp(argv[1],L"--check-vr")==0) {
        vr::EVRInitError error=vr::VRInitError_None;auto* system=vr::VR_Init(&error,vr::VRApplication_Background);
        std::printf("OpenVR init error %d: %s\n",static_cast<int>(error),vr::VR_GetVRInitErrorAsEnglishDescription(error));
        if(!system)return 9;
        vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount]{};
        system->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding,0,poses,vr::k_unMaxTrackedDeviceCount);
        const bool valid=poses[0].bDeviceIsConnected&&poses[0].bPoseIsValid;
        std::printf("HMD connected=%d poseValid=%d; stereo output uses the Meta backend.\n",poses[0].bDeviceIsConnected,poses[0].bPoseIsValid);
        vr::VR_Shutdown();return valid?0:10;
    }
    Package package{};
    if(argc==3&&wcscmp(argv[1],L"--attach")==0) {
        const DWORD pid=ParsePid(argv[2]);
        if(!pid){std::puts("--attach requires a positive numeric process ID.");return 1;}
        if(!FindPackage(offline,package))return 3;
        if(offline&&!OfflineTrackingConfigured(package))return 3;
        HANDLE process=OpenProcess(PROCESS_CREATE_THREAD|PROCESS_QUERY_INFORMATION|PROCESS_VM_OPERATION|PROCESS_VM_WRITE|PROCESS_VM_READ|SYNCHRONIZE,FALSE,pid);
        if(!process){std::printf("OpenProcess failed: %lu\n",GetLastError());return 1;}
        const GameProfile::Profile* profile=nullptr;
        if(!SupportedProcess(process,&profile)){CloseHandle(process);return 2;}
        const bool ok=AttachGame(process,pid,*profile,package);CloseHandle(process);
        if(ok)PrintReady(package);
        return ok?0:7;
    }
    if(argc!=2){std::puts("Use LaunchCamera.exe --help for launch options.");return 1;}
    wchar_t exe[MAX_PATH]{};
    const DWORD length=GetFullPathNameW(argv[1],MAX_PATH,exe,nullptr);
    if(!length||length>=MAX_PATH)return 1;
    char digest[65]{};
    const auto* profile=HashFile(exe,digest)?GameProfile::IdentifyDigest(digest):nullptr;
    if(!profile) {
        std::printf("Unsupported EXE. SHA256: %s\nNo game launched or patched.\n",digest);return 2;
    }
    if(!FindPackage(offline,package))return 3;
    if(offline&&profile->kind==GameProfile::Kind::SteamPacked&&!OfflineTrackingConfigured(package))return 3;
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
    if(snapshot==INVALID_HANDLE_VALUE){std::puts("Cannot inspect running processes.");return 8;}
    bool running=false;
    if(Process32FirstW(snapshot,&entry))do {
        if(_wcsicmp(entry.szExeFile,L"HitmanBloodMoney.exe")==0){running=true;break;}
    }while(Process32NextW(snapshot,&entry));
    CloseHandle(snapshot);
    if(running){std::puts("Blood Money is already running. Close it before launching this package, or use --attach PID for the same build.");return 8;}
    auto renderer=GameRenderer::Kind::Original;std::wstring rendererError;
    if(!GameRenderer::Prepare(package.folder,exe,renderer,rendererError)){
        std::fwprintf(stderr,L"Game renderer: %ls\n",rendererError.c_str());return 11;
    }
    if(!rendererError.empty())std::fwprintf(stderr,L"%ls\n",rendererError.c_str());
    std::wprintf(L"Game renderer: %ls\n",RendererIdentity::Name(renderer));
    wchar_t dir[MAX_PATH]{};wcscpy(dir,exe);wchar_t* tail=wcsrchr(dir,L'\\');
    if(!tail)return 1;*tail=0;
    GameRenderer::WindowedStartup windowed;
    if(renderer==GameRenderer::Kind::OriginalWgc&&!windowed.Prepare(dir))
        std::fputws(L"Original (WGC): could not request windowed mode. Exclusive fullscreen uses CPU transport.\n",stderr);
    std::wstring command=L"\""+std::wstring(exe)+L"\"";
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    const bool steam=profile->kind==GameProfile::Kind::SteamPacked;
    if(steam) {
        if(!SteamLaunch::Start(exe,pi))return 4;
    } else if(profile->kind==GameProfile::Kind::Retail10) {
        if(!DirectLaunch::Start(exe,pi))return 4;
    } else {
        if(!CreateProcessW(exe,command.data(),nullptr,nullptr,FALSE,0,nullptr,dir,&si,&pi)) {
            std::printf("CreateProcess failed: %lu\n",GetLastError());return 4;
        }
        CloseHandle(pi.hThread);
    }
    const bool ok=AttachGame(pi.hProcess,pi.dwProcessId,*profile,package);CloseHandle(pi.hProcess);
    if(!ok)return 7;
    PrintReady(package);return 0;
}
