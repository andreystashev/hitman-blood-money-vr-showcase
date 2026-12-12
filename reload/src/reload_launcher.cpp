#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../../src/runtime_paths.hpp"
#include <tlhelp32.h>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <cstring>
#include <cstdarg>
#include <cerrno>
#include <climits>
#include <string>
#include <map>
#include "profile.hpp"
#include "game_runtime.hpp"
#include "steam_launch.hpp"
#include "direct_launch.hpp"
#include "reload_bootstrap.hpp"

namespace {
FILE* launchLog=nullptr;
void Say(const char* format,...) {
    char message[4096]{};va_list args;va_start(args,format);
    std::vsnprintf(message,sizeof(message),format,args);va_end(args);
    std::printf("%s\n",message);std::fflush(stdout);
    RuntimePaths::Print(launchLog,"[%lu] %s\n",GetTickCount(),message);
}
struct Handle {
    HANDLE value=nullptr;
    Handle()=default;explicit Handle(HANDLE h):value(h){}
    ~Handle(){Close();}
    Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;
    void Close(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);value=nullptr;}
    bool Valid()const{return value&&value!=INVALID_HANDLE_VALUE;}
};
DWORD Pid(const wchar_t* text) {
    if(!text||text[0]<L'0'||text[0]>L'9')return 0;
    wchar_t* end=nullptr;errno=0;const auto value=wcstoul(text,&end,10);
    return !errno&&end!=text&&!*end&&value&&value<=ULONG_MAX?static_cast<DWORD>(value):0;
}
bool File(const std::wstring& path){const auto value=GetFileAttributesW(path.c_str());return value!=INVALID_FILE_ATTRIBUTES&&!(value&FILE_ATTRIBUTE_DIRECTORY);}
std::wstring NormalizePath(std::wstring path){for(auto& c:path)if(c==L'/')c=L'\\';if(path.compare(0,4,L"\\\\?\\")==0)path.erase(0,4);return path;}
bool SamePath(const std::wstring& a,const std::wstring& b){return _wcsicmp(NormalizePath(a).c_str(),NormalizePath(b).c_str())==0;}
HANDLE ModuleList(DWORD pid) {
    HANDLE snapshot=INVALID_HANDLE_VALUE;
    for(int i=0;i<8;++i){snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid);if(snapshot!=INVALID_HANDLE_VALUE||GetLastError()!=ERROR_BAD_LENGTH)break;Sleep(1);}
    return snapshot;
}
int Inspect(DWORD pid) {
    Handle snapshot(ModuleList(pid));if(!snapshot.Valid()){Say("Module inspection error=%lu",GetLastError());return 1;}
    MODULEENTRY32W entry{};entry.dwSize=sizeof(entry);
    if(!Module32FirstW(snapshot.value,&entry)){Say("Module enumeration error=%lu",GetLastError());return 1;}
    do {
        std::wstring lower=entry.szModule;for(auto& c:lower)c=std::towlower(c);
        if(_wcsicmp(entry.szModule,L"HitmanBloodMoney.exe")==0||_wcsicmp(entry.szModule,L"openvr_api.dll")==0||lower.find(L"bloodmoney")!=std::wstring::npos)
            std::wprintf(L"%ls: %ls\n",entry.szModule,entry.szExePath);
    }while(Module32NextW(snapshot.value,&entry));return 0;
}
bool ProcessMatches(HANDLE process,const std::wstring& expected,const FILETIME* createdAfter=nullptr) {
    return SteamLaunch::ProcessMatches(process,expected,createdAfter);
}
bool FindGames(DWORD& pid,unsigned& count,const std::wstring& expected,const FILETIME* createdAfter=nullptr) {
    pid=0;count=0;Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));if(!snapshot.Valid())return false;
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);if(!Process32FirstW(snapshot.value,&entry))return false;
    do {if(_wcsicmp(entry.szExeFile,L"HitmanBloodMoney.exe")==0) {
        Handle candidate(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,entry.th32ProcessID));
        if(!candidate.Valid()){Say("Cannot inspect game process pid=%lu error=%lu",entry.th32ProcessID,GetLastError());return false;}
        if(ProcessMatches(candidate.value,expected,createdAfter)){pid=entry.th32ProcessID;++count;}
    }}while(Process32NextW(snapshot.value,&entry));return GetLastError()==ERROR_NO_MORE_FILES;
}
bool ReloadAbsent(DWORD pid) {
    Handle snapshot(ModuleList(pid));if(!snapshot.Valid())return false;
    MODULEENTRY32W entry{};entry.dwSize=sizeof(entry);if(!Module32FirstW(snapshot.value,&entry))return false;
    do {if(_wcsicmp(entry.szModule,L"BloodMoneyReload.dll")==0)return false;}while(Module32NextW(snapshot.value,&entry));return GetLastError()==ERROR_NO_MORE_FILES;
}
bool Modules(DWORD pid,const std::wstring& folder,bool requireHands) {
    const auto camera=folder+L"BloodMoneyCamera.dll",hands=folder+L"BloodMoneyHands.dll";
    Handle snapshot(ModuleList(pid));if(!snapshot.Valid())return false;
    MODULEENTRY32W entry{};entry.dwSize=sizeof(entry);bool valid=false,validHands=false,conflict=false;
    if(!Module32FirstW(snapshot.value,&entry))return false;
    do {
        if(_wcsicmp(entry.szModule,L"BloodMoneyCamera.dll")==0){if(!SamePath(entry.szExePath,camera))conflict=true;else valid=true;}
        if(_wcsicmp(entry.szModule,L"BloodMoneyHands.dll")==0){if(!SamePath(entry.szExePath,hands))conflict=true;else validHands=true;}
        if(_wcsicmp(entry.szModule,L"BloodMoneyReload.dll")==0)conflict=true;
    }while(Module32NextW(snapshot.value,&entry));return GetLastError()==ERROR_NO_MORE_FILES&&valid&&!conflict&&(!requireHands||validHands);
}
bool Load(HANDLE process,const std::wstring& dll) {
    const auto bytes=(dll.size()+1)*sizeof(wchar_t);void* remote=VirtualAllocEx(process,nullptr,bytes,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    if(!remote){Say("Reload allocation failed error=%lu",GetLastError());return false;}
    SIZE_T written=0;if(!WriteProcessMemory(process,remote,dll.c_str(),bytes,&written)||written!=bytes){Say("Reload path write failed error=%lu",GetLastError());VirtualFreeEx(process,remote,0,MEM_RELEASE);return false;}
    const auto load=reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"LoadLibraryW"));
    Handle thread(load?CreateRemoteThread(process,nullptr,0,load,remote,0,nullptr):nullptr);
    if(!thread.Valid()){Say("Reload thread creation failed error=%lu",GetLastError());VirtualFreeEx(process,remote,0,MEM_RELEASE);return false;}
    const auto wait=WaitForSingleObject(thread.value,15000);DWORD code=0;
    if(wait==WAIT_OBJECT_0){GetExitCodeThread(thread.value,&code);VirtualFreeEx(process,remote,0,MEM_RELEASE);}
    // A timed-out thread may still read its path; retain it until process exit.
    Say("Reload LoadLibrary wait=%lu result=0x%08lx",wait,code);return wait==WAIT_OBJECT_0&&code!=0;
}
struct Bootstrap {
    Handle mapping;
    bool Create(DWORD pid,bool debug) {
        wchar_t name[128]{};if(!ReloadBootstrap::MappingName(pid,name,128))return false;
        SetLastError(ERROR_SUCCESS);
        HANDLE created=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(ReloadBootstrap::Options),name);
        const DWORD error=GetLastError();mapping.value=created;
        if(!mapping.Valid()||error==ERROR_ALREADY_EXISTS){Say("Bootstrap refused error=%lu (existing mappings are never reused)",error);mapping.Close();return false;}
        auto* view=static_cast<ReloadBootstrap::Options*>(MapViewOfFile(mapping.value,FILE_MAP_WRITE|FILE_MAP_READ,0,0,sizeof(ReloadBootstrap::Options)));
        if(!view){Say("Bootstrap mapping failed error=%lu",GetLastError());mapping.Close();return false;}
        *view={ReloadBootstrap::Magic,ReloadBootstrap::Version,sizeof(ReloadBootstrap::Options),pid,GetCurrentProcessId(),debug?ReloadBootstrap::DebugFlag:0u};
        MemoryBarrier();UnmapViewOfFile(view);Say("Bootstrap published pid=%lu debug=%d",pid,debug);return true;
    }
};
void Space(const std::string& json,size_t& pos){while(pos<json.size()&&(json[pos]==' '||json[pos]=='\t'||json[pos]=='\r'||json[pos]=='\n'))++pos;}
bool Quoted(const std::string& json,size_t& pos,std::string& out) {
    if(pos>=json.size()||json[pos++]!='"')return false;out.clear();
    while(pos<json.size()) {
        const char c=json[pos++];if(c=='"')return true;if(static_cast<unsigned char>(c)<32)return false;
        if(c=='\\'){
            if(pos>=json.size())return false;const char escaped=json[pos++];
            if(escaped=='"'||escaped=='\\'||escaped=='/')out+=escaped;
            else if(escaped=='b')out+='\b';else if(escaped=='f')out+='\f';else if(escaped=='n')out+='\n';
            else if(escaped=='r')out+='\r';else if(escaped=='t')out+='\t';
            else if(escaped=='u'){
                unsigned unit=0;
                for(unsigned i=0;i<4;++i){if(pos>=json.size())return false;const char hex=json[pos++];
                    const int digit=hex>='0'&&hex<='9'?hex-'0':hex>='a'&&hex<='f'?hex-'a'+10:hex>='A'&&hex<='F'?hex-'A'+10:-1;
                    if(digit<0)return false;unit=unit*16+static_cast<unsigned>(digit);
                }
                // Required keys/phases are ASCII. Other status text is opaque.
                out+=unit<128?static_cast<char>(unit):'?';
            }else return false;
        }
        else out+=c;
    }return false;
}
struct JsonValue{std::string text;bool quoted=false;};
bool FlatJson(const std::string& json,std::map<std::string,JsonValue>& values) {
    values.clear();size_t pos=0;Space(json,pos);if(pos>=json.size()||json[pos++]!='{')return false;
    Space(json,pos);if(pos<json.size()&&json[pos]=='}'){++pos;Space(json,pos);return pos==json.size();}
    for(;;) {
        std::string key;Space(json,pos);if(!Quoted(json,pos,key))return false;
        Space(json,pos);if(pos>=json.size()||json[pos++]!=':')return false;Space(json,pos);JsonValue value{};
        if(pos<json.size()&&json[pos]=='"'){value.quoted=true;if(!Quoted(json,pos,value.text))return false;}
        else if(pos<json.size()&&(json[pos]=='['||json[pos]=='{')) {
            const size_t begin=pos;unsigned depth=0;bool quoted=false,escaped=false;
            do {const char c=json[pos++];
                if(quoted){if(escaped)escaped=false;else if(c=='\\')escaped=true;else if(c=='"')quoted=false;}
                else if(c=='"')quoted=true;else if(c=='['||c=='{')++depth;else if(c==']'||c=='}')--depth;
            }while(pos<json.size()&&(depth||quoted));
            if(depth||quoted)return false;value.text=json.substr(begin,pos-begin);
        }
        else {const size_t begin=pos;while(pos<json.size()&&json[pos]!=','&&json[pos]!='}'&&json[pos]!=' '&&json[pos]!='\r'&&json[pos]!='\n'&&json[pos]!='\t')++pos;if(pos==begin)return false;value.text=json.substr(begin,pos-begin);}
        if(!values.emplace(key,value).second)return false;Space(json,pos);if(pos>=json.size())return false;
        if(json[pos]=='}'){++pos;Space(json,pos);return pos==json.size();}if(json[pos++]!=',')return false;
    }
}
bool Unsigned(const JsonValue& value,DWORD& out) {
    if(value.quoted||value.text.empty())return false;unsigned long long number=0;
    for(const char c:value.text){if(c<'0'||c>'9')return false;number=number*10+static_cast<unsigned>(c-'0');if(number>MAXDWORD)return false;}out=static_cast<DWORD>(number);return true;
}
enum class Readiness{Waiting,Ready,Failed};
enum class VRReadiness{Waiting,Ready,Failed,ModulesMissing};
int VRReadinessExitCode(VRReadiness result) {
    switch(result){
        case VRReadiness::Ready:return 0;
        case VRReadiness::Failed:return 18;
        case VRReadiness::Waiting:return 19;
        case VRReadiness::ModulesMissing:return 12;
    }
    return 12;
}
struct VRReadinessSample {VRReadiness result=VRReadiness::ModulesMissing;bool terminal=false;};
template<class Observe,class Clock,class Pause>
VRReadiness PollVRReadiness(DWORD timeoutMs,Observe observe,Clock now,Pause pause) {
    const DWORD begin=now();
    for(;;){
        const auto sample=observe();
        // Host errors can clear during Auto fallback. Only a ready headset or
        // a terminal module/process failure ends the bounded wait early.
        if(sample.result==VRReadiness::Ready||sample.terminal)return sample.result;
        if(now()-begin>=timeoutMs)return sample.result;
        pause();
    }
}
enum class ReloadMode{Unknown,Button,Physical};
ReloadMode ParseReloadMode(const std::string& json) {
    std::map<std::string,JsonValue> values;if(!FlatJson(json,values))return ReloadMode::Unknown;
    const auto enabled=values["enabled"];
    if(enabled.quoted)return ReloadMode::Unknown;
    if(enabled.text=="true")return ReloadMode::Physical;
    if(enabled.text=="false")return ReloadMode::Button;
    return ReloadMode::Unknown;
}
const char* ReloadModeMessage(ReloadMode mode) {
    if(mode==ReloadMode::Physical)return "VR startup complete. Reload mode: physical reload.";
    if(mode==ReloadMode::Button)return "VR startup complete. Reload mode: button reload.";
    return "VR startup complete. Reload mode follows the saved mod settings.";
}
Readiness ParseStatus(const std::string& json,DWORD pid,DWORD started,bool debug,std::string& reason) {
    std::map<std::string,JsonValue> values;if(!FlatJson(json,values))return Readiness::Waiting;
    DWORD found=0,tick=0;if(!Unsigned(values["pid"],found)||found!=pid||!Unsigned(values["updatedTick"],tick)||static_cast<LONG>(tick-started)<0)return Readiness::Waiting;
    const auto phase=values["phase"];if(!phase.quoted)return Readiness::Waiting;
    if(phase.text=="hook_failed"||phase.text=="unsupported_exe"||phase.text=="bootstrap_failed"){reason=phase.text;return Readiness::Failed;}
    const auto hook=values["hookInstalled"],mode=values["debugMode"];
    if(phase.text=="running"&&!hook.quoted&&hook.text=="true"&&(!debug||(!mode.quoted&&mode.text=="true")))return Readiness::Ready;
    return Readiness::Waiting;
}
Readiness ParseVRStatus(const std::string& json,DWORD pid,DWORD started,bool hands,
                       bool aim,bool interaction,bool scope,std::string& reason) {
    std::map<std::string,JsonValue> values;if(!FlatJson(json,values))return Readiness::Waiting;
    DWORD found=0,tick=0;if(!Unsigned(values["pid"],found)||found!=pid||!Unsigned(values["updatedTick"],tick)||
        static_cast<LONG>(tick-started)<0)return Readiness::Waiting;
    const auto phase=values["phase"];if(!phase.quoted||phase.text=="starting")return Readiness::Waiting;
    if(phase.text!="running"){reason=phase.text;return Readiness::Failed;}
    auto installed=[&](const char* key){const auto v=values[key];return !v.quoted&&v.text=="true";};
    if(!installed("hookInstalled")){reason="hookInstalled=false";return Readiness::Failed;}
    if(hands)for(const auto& feature:{std::pair<const char*,bool>{"aimHooksInstalled",aim},
        {"interactionInstalled",interaction},{"immersiveScopeInstalled",scope}})
        if(feature.second&&!installed(feature.first)){reason=feature.first;return Readiness::Failed;}
    // The reload owner is now loaded, so a missing handshake must not be
    // reported as a complete VR package with inactive grip/fire dispatch.
    if(hands&&interaction&&!installed("interactionPlayerTickConnected"))return Readiness::Waiting;
    return Readiness::Ready;
}
Readiness ParseHeadsetStatus(const std::string& json,DWORD pid,DWORD started,DWORD now,
                            bool& stereo,std::string& reason) {
    stereo=false;reason="waiting for fresh camera output status";
    std::map<std::string,JsonValue> values;if(!FlatJson(json,values))return Readiness::Waiting;
    DWORD owner=0,tick=0;
    if(!Unsigned(values["pid"],owner)||owner!=pid||!Unsigned(values["updatedTick"],tick)||
       static_cast<LONG>(tick-started)<0||now-tick>2500)return Readiness::Waiting;
    auto enabled=[&](const char* key){const auto value=values[key];return !value.quoted&&value.text=="true";};
    const auto error=values["vrHostError"];
    if(!error.quoted&&!error.text.empty()&&error.text!="0") {
        // Do not let an opaque status string introduce new lines into the log.
        bool numeric=true;for(size_t i=0;i<error.text.size();++i)
            if((error.text[i]<'0'||error.text[i]>'9')&&!(i==0&&error.text[i]=='-'))numeric=false;
        if(numeric&&error.text!="-") {reason="VR runtime reported error "+error.text;return Readiness::Failed;}
    }
    if(!enabled("vrRequested")){reason="headset output is not requested; enable F9 or [VR] AutoStart=1";return Readiness::Waiting;}
    if(!enabled("enabled")||enabled("testYaw")){reason="head-tracked camera is not enabled";return Readiness::Waiting;}
    const auto tracking=values["tracking"];
    if(!tracking.quoted||tracking.text!="valid"){reason="waiting for valid headset tracking; connect or put on the headset";return Readiness::Waiting;}
    if(!enabled("vrHostRunning")){reason="waiting for the VR compositor process";return Readiness::Waiting;}
    if(!enabled("vrHostReady")){reason="waiting for the VR runtime session";return Readiness::Waiting;}
    DWORD frames=0;
    if(!Unsigned(values["vrSubmittedFrames"],frames)||!frames){reason="waiting for the first frame submitted to the headset";return Readiness::Waiting;}
    DWORD visible=0;
    if(!Unsigned(values["vrVisible"],visible)||!visible){reason="waiting for headset focus; put on the headset or close the runtime overlay";return Readiness::Waiting;}
    // Menus, movies and scopes use a headset panel, so stereo=false alone is
    // not a failed launch. Announce gameplay stereo only when it is observed.
    stereo=enabled("stereo");reason.clear();return Readiness::Ready;
}
bool FreshFile(const std::wstring& path,const FILETIME& since,std::string& json) {
    Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(!file.Valid())return false;BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(file.value,&info)||CompareFileTime(&info.ftLastWriteTime,&since)<0||info.nFileSizeHigh||info.nFileSizeLow>65536)return false;
    json.assign(info.nFileSizeLow,'\0');DWORD read=0;return ReadFile(file.value,json.data(),info.nFileSizeLow,&read,nullptr)&&read==info.nFileSizeLow;
}
bool FreshStatus(const std::wstring& folder,const std::wstring& name,const FILETIME& since,DWORD pid,DWORD started,std::string& json){
    bool found=false;DWORD newest=0;
    for(const auto& path:RuntimePaths::ReadCandidates(folder,name)){
        std::string candidate;std::map<std::string,JsonValue> values;DWORD owner=0,tick=0;
        if(!FreshFile(path,since,candidate)||!FlatJson(candidate,values)||!Unsigned(values["pid"],owner)||owner!=pid||
           !Unsigned(values["updatedTick"],tick)||static_cast<LONG>(tick-started)<0)continue;
        if(!found||static_cast<LONG>(tick-newest)>0){json=std::move(candidate);newest=tick;found=true;}
    }
    return found;
}
bool WaitReady(HANDLE process,const std::wstring& folder,DWORD pid,DWORD started,const FILETIME& fileStarted,bool debug,ReloadMode* mode=nullptr) {
    const DWORD begin=GetTickCount();std::string json,reason;
    while(GetTickCount()-begin<15000) {
        if(WaitForSingleObject(process,0)==WAIT_OBJECT_0){DWORD code=0;GetExitCodeProcess(process,&code);Say("Game exited before reload readiness, exit=%lu",code);return false;}
        if(FreshStatus(folder,L"reload-status.json",fileStarted,pid,started,json)) {
            const auto status=ParseStatus(json,pid,started,debug,reason);
            if(status==Readiness::Ready){if(mode)*mode=ParseReloadMode(json);Say("Reload ready pid=%lu hookInstalled=true debug=%d",pid,debug);return true;}
            if(status==Readiness::Failed){Say("Reload worker refused startup: %s",reason.c_str());return false;}
        }Sleep(50);
    }Say("Reload module loaded but not ready after 15 seconds. Check reload.log/reload-status.json; do not inject it again.");return false;
}
VRReadiness WaitVRReady(HANDLE process,const std::wstring& folder,DWORD pid,DWORD started,const FILETIME& fileStarted,DWORD timeoutMs=15000) {
    const std::wstring ini=folder+L"hands.ini";
    const bool aim=GetPrivateProfileIntW(L"Hands",L"ControllerAim",1,ini.c_str())!=0;
    const bool interaction=GetPrivateProfileIntW(L"Interaction",L"Enabled",1,ini.c_str())!=0;
    const bool scope=GetPrivateProfileIntW(L"Scope",L"Enabled",1,ini.c_str())!=0;
    std::string json,reason,cameraJson,outputReason="waiting for fresh camera output status";
    bool camera=false,hands=false,announcedModules=false,moduleFailureReported=false;Readiness output=Readiness::Waiting;
    const auto result=PollVRReadiness(timeoutMs,[&]() -> VRReadinessSample {
        if(WaitForSingleObject(process,0)==WAIT_OBJECT_0){
            Say("VR module readiness FAILED: the game exited before headset output was ready.");
            moduleFailureReported=true;
            return {VRReadiness::ModulesMissing,true};
        }
        for(unsigned component=0;component<2;++component) {
            if(!FreshStatus(folder,component?L"hands-status.json":L"camera-status.json",fileStarted,pid,started,json))continue;
            const auto ready=ParseVRStatus(json,pid,started,component!=0,aim,interaction,scope,reason);
            if(ready==Readiness::Failed){Say("VR module readiness FAILED: %s: %s. No additional DLLs should be injected; inspect its status and log.",component?"hands":"camera",reason.c_str());moduleFailureReported=true;return {VRReadiness::ModulesMissing,true};}
            if(component)hands=ready==Readiness::Ready;else {camera=ready==Readiness::Ready;cameraJson=json;}
        }
        if(camera&&hands) {
            if(!announcedModules){Say("VR modules LOADED: camera/hands hooks and requested aim, grip and scope hooks verified. Checking headset output separately.");announcedModules=true;}
            bool stereo=false;output=ParseHeadsetStatus(cameraJson,pid,started,GetTickCount(),stereo,outputReason);
            if(output==Readiness::Ready){Say("VR headset output READY: valid tracking, compositor ready and frames submitted; %s.",stereo?"gameplay stereo active":"headset panel active (gameplay stereo is checked in a mission)");return {VRReadiness::Ready,false};}
            return {output==Readiness::Failed?VRReadiness::Failed:VRReadiness::Waiting,false};
        }
        return {VRReadiness::ModulesMissing,false};
    },[](){return GetTickCount();},[](){Sleep(50);});
    if(result==VRReadiness::Failed) {
        Say("VR headset output UNAVAILABLE: %s. The game remains running. Connect the headset to this PC through the selected VR application (for Steam Link, connect Steam Link inside the headset and check SteamVR). Then focus the game and press F9 to retry headset output, or close the game and launch the mod again. See logs/camera-status.json and logs/camera.log. Do not inject again.",outputReason.c_str());
    }else if(result==VRReadiness::Waiting){
        Say("VR headset output PENDING: %s. VR startup is not complete. The game remains running. Connect and put on the headset, then close the runtime overlay. If headset output is disabled, focus the game and press F9; otherwise close the game and retry the mod after checking the connection. See logs/camera-status.json and logs/camera.log. Do not inject again.",outputReason.c_str());
    }else if(result==VRReadiness::ModulesMissing&&!moduleFailureReported){
        Say("VR module readiness FAILED: module readiness timed out. Inspect logs/camera-status.json and logs/hands-status.json; do not inject again.");
    }
    return result;
}
bool StartBase(const std::wstring& launcher,const std::wstring& game,const std::wstring& folder) {
    SECURITY_ATTRIBUTES attributes{sizeof(attributes),nullptr,TRUE};HANDLE readPipe=nullptr,writePipe=nullptr;
    if(!CreatePipe(&readPipe,&writePipe,&attributes,0)){Say("Child output pipe failed error=%lu",GetLastError());return false;}
    Handle reader(readPipe),writer(writePipe);if(!SetHandleInformation(reader.value,HANDLE_FLAG_INHERIT,0))return false;
    Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&attributes,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));if(!input.Valid())return false;
    std::wstring command=L"\""+launcher+L"\" \""+game+L"\"";
    STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESTDHANDLES;
    startup.hStdInput=input.value;startup.hStdOutput=writer.value;startup.hStdError=writer.value;PROCESS_INFORMATION child{};
    if(!CreateProcessW(launcher.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,folder.c_str(),&startup,&child)){Say("Camera/hands child creation failed error=%lu",GetLastError());return false;}
    Handle process(child.hProcess),thread(child.hThread);writer.Close();thread.Close();input.Close();
    Say("Camera/hands launcher started pid=%lu; output follows",child.dwProcessId);const DWORD begin=GetTickCount();bool exited=false;
    for(;;) {
        // Enforce the deadline even if a noisy child continuously fills stdout.
        if(GetTickCount()-begin>=150000)break;
        DWORD available=0;
        if(PeekNamedPipe(reader.value,nullptr,0,nullptr,&available,nullptr)&&available) {
            char bytes[4096];DWORD count=0;
            if(ReadFile(reader.value,bytes,(available<sizeof(bytes)?available:sizeof(bytes)),&count,nullptr)&&count) {
                std::fwrite(bytes,1,count,stdout);std::fflush(stdout);RuntimePaths::Write(launchLog,bytes,count);continue;
            }
        }
        exited=WaitForSingleObject(process.value,0)==WAIT_OBJECT_0;if(exited||GetTickCount()-begin>=150000)break;Sleep(25);
    }
    DWORD code=STILL_ACTIVE;if(exited)GetExitCodeProcess(process.value,&code);Say("Camera/hands child finished=%d exit=%lu",exited,code);
    if(!exited)Say("Camera/hands launcher timed out; inspect the game before retrying. No reload injected.");return exited&&code==0;
}
bool StartGame(const std::wstring& game,DWORD& pid) {
    char digest[65]{};
    if(!HashFile(game.c_str(),digest))return false;
    const auto profile=GameProfile::IdentifyDigest(digest);
    if(!profile)return false;
    if(profile->kind==GameProfile::Kind::SteamPacked) {
        PROCESS_INFORMATION started{};
        if(!SteamLaunch::Start(game,started))return false;
        Handle process(started.hProcess);pid=started.dwProcessId;
        Say("Original Steam game started pid=%lu",pid);return true;
    }
    if(profile->kind==GameProfile::Kind::Retail10) {
        PROCESS_INFORMATION started{};
        if(!DirectLaunch::Start(game,started))return false;
        Handle process(started.hProcess);pid=started.dwProcessId;
        Say("Original retail game started pid=%lu after bootstrap handoff",pid);return true;
    }
    const auto slash=game.find_last_of(L'\\');if(slash==std::wstring::npos)return false;
    const auto directory=game.substr(0,slash);std::wstring command=L"\""+game+L"\"";
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
    if(!CreateProcessW(game.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,directory.c_str(),&startup,&child)){Say("Original game creation failed error=%lu",GetLastError());return false;}
    Handle process(child.hProcess),thread(child.hThread);pid=child.dwProcessId;
    const DWORD wait=WaitForInputIdle(process.value,15000);Say("Original game started pid=%lu inputIdle=%lu",pid,wait);return WaitForSingleObject(process.value,0)!=WAIT_OBJECT_0;
}
}
int wmain(int argc,wchar_t** argv) {
    if(argc==2&&wcscmp(argv[1],L"--help")==0){
        std::puts("LaunchReload.exe [game.exe]\nLaunchReload.exe --offline [game.exe] (reload-only debug; attach unique existing game or start original)\nLaunchReload.exe --attach PID (strict same-package camera/hands)\nLaunchReload.exe --attach-debug PID (reload-only debug; preserves existing camera/hands)\nLaunchReload.exe --inspect PID\nOffline: F1 eject, F2 take, F3 insert, hold/release F4 rack; F5 returns vanilla reload.");return 0;
    }
    if(argc==2&&wcscmp(argv[1],L"--self-test")==0){
        const bool ok=Pid(L"42")==42&&!Pid(L"0")&&!Pid(L"-1")&&!Pid(L"+42")&&!Pid(L"42x")&&!Pid(L"4294967296")&&sizeof(ReloadBootstrap::Options)==24;
        std::puts(ok?"Reload launcher argument/bootstrap checks passed; no game launched.":"Reload launcher checks failed.");return ok?0:1;
    }
    if(argc==3&&wcscmp(argv[1],L"--inspect")==0){const auto pid=Pid(argv[2]);return pid?Inspect(pid):1;}
    wchar_t path[MAX_PATH]{};const auto length=GetModuleFileNameW(nullptr,path,MAX_PATH);wchar_t* slash=wcsrchr(path,L'\\');
    if(!length||length>=MAX_PATH||!slash)return 1;slash[1]=0;const std::wstring folder=path;
    launchLog=RuntimePaths::OpenLog(RuntimePaths::File(folder,L"launch-reload.log"));struct LogCloser{~LogCloser(){if(launchLog)std::fclose(launchLog);launchLog=nullptr;}} logCloser;
    DWORD pid=0;bool debug=false,attach=false;const wchar_t* argument=L"HitmanBloodMoney.exe";
    if(argc==3&&(wcscmp(argv[1],L"--attach")==0||wcscmp(argv[1],L"--attach-debug")==0)) {
        attach=true;debug=wcscmp(argv[1],L"--attach-debug")==0;pid=Pid(argv[2]);if(!pid){Say("Invalid attach PID");return 1;}
    } else {
        int index=1;if(argc>index&&wcscmp(argv[index],L"--offline")==0){debug=true;++index;}
        if(argc>index)argument=argv[index++];if(argc!=index){Say("Invalid launch arguments; use --help");return 1;}
    }
    Say("Launch mode=%s requestedPID=%lu",debug?"reload-only debug":attach?"strict VR attach":"VR fresh package",pid);
    const auto dll=folder+L"BloodMoneyReload.dll",launcher=folder+L"LaunchCamera.exe";
    if(!File(dll)||(!debug&&(!File(folder+L"BloodMoneyCamera.dll")||!File(folder+L"BloodMoneyHands.dll")||!File(launcher)))){Say("Incomplete requested reload package");return 2;}
    if(!attach) {
        wchar_t full[MAX_PATH]{};const DWORD size=GetFullPathNameW(argument,MAX_PATH,full,nullptr);
        if(!size||size>=MAX_PATH||wcschr(argument,L'\"'))return 1;const std::wstring game=full;
        if(debug) {
            unsigned count=0;if(!FindGames(pid,count,game)){Say("Cannot inspect running games for requested path error=%lu",GetLastError());return 6;}
            if(count>1){Say("Multiple games are running. Use --attach-debug PID to choose explicitly.");return 6;}
            if(count==1)Say("Attaching only reload to existing game pid=%lu; camera/hands left loaded",pid);
            else {
                char digest[65]{};if(!HashFile(game.c_str(),digest)||!GameProfile::SupportedHash(digest)){Say("Unsupported original game SHA256=%s",digest);return 3;}
                if(!StartGame(game,pid))return 4;
            }
        } else {
            char digest[65]{};if(!HashFile(game.c_str(),digest)||!GameProfile::SupportedHash(digest)){Say("Unsupported original game SHA256=%s",digest);return 3;}
            FILETIME launchStarted{};GetSystemTimeAsFileTime(&launchStarted);
            if(!StartBase(launcher,game,folder))return 5;
            unsigned count=0;if(!FindGames(pid,count,game,&launchStarted)||count!=1){Say("Cannot select exactly one newly started game at the requested path after camera/hands launch");return 6;}
        }
    }
    Handle process(OpenProcess(PROCESS_CREATE_THREAD|PROCESS_QUERY_INFORMATION|PROCESS_VM_OPERATION|PROCESS_VM_WRITE|PROCESS_VM_READ|SYNCHRONIZE,FALSE,pid));
    if(!process.Valid()){Say("OpenProcess failed pid=%lu error=%lu",pid,GetLastError());return 7;}
    wchar_t exe[MAX_PATH]{};DWORD characters=MAX_PATH;char hash[65]{};
    if(!QueryFullProcessImageNameW(process.value,0,exe,&characters)||!HashFile(exe,hash)||!GameProfile::SupportedHash(hash)){Say("Refused unsupported process original EXE SHA256=%s",hash);return 8;}
    if(!(debug?ReloadAbsent(pid):Modules(pid,folder,true))){Say("Refused existing reload DLL or missing/mismatched strict VR camera/hands modules. No reload injected.");return 8;}
    if(!GameRuntime::Wait(process.value)){Say("Game runtime verification failed; no reload injected.");return 8;}
    Bootstrap bootstrap;if(!bootstrap.Create(pid,debug))return 10;
    FILETIME startedFile{};GetSystemTimeAsFileTime(&startedFile);const DWORD started=GetTickCount();Say("Injecting reload only pid=%lu",pid);
    if(!Load(process.value,dll)){Say("Reload DLL load failed or timed out; check launch-reload.log");return 9;}
    ReloadMode mode=ReloadMode::Unknown;
    if(!WaitReady(process.value,folder,pid,started,startedFile,debug,&mode))return 11;
    if(!debug){
        const auto ready=WaitVRReady(process.value,folder,pid,started,startedFile);
        if(ready!=VRReadiness::Ready)return VRReadinessExitCode(ready);
    }
    Say(debug?"Reload debug READY: focus game, load mission and equip one supported firearm. F1 eject/open/close, F2 take ammo, F3 insert, hold/release F4 cycle; F5 disables."
        :ReloadModeMessage(mode));return 0;
}
