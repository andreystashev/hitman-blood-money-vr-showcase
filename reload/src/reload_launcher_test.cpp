#define wmain ReloadLauncherEntryNotInvoked
#include "reload_launcher.cpp"
#undef wmain
#include <cassert>

namespace {
void StatusChecks() {
    std::string reason;
    assert(ParseReloadMode(R"({"enabled":false})")==ReloadMode::Button);
    assert(ParseReloadMode(R"({"enabled":true})")==ReloadMode::Physical);
    assert(ParseReloadMode(R"({"hookInstalled":true})")==ReloadMode::Unknown);
    assert(ParseReloadMode(R"({"enabled":"false"})")==ReloadMode::Unknown);
    assert(ParseReloadMode(R"({"enabled":false,"enabled":true})")==ReloadMode::Unknown);
    assert(std::strstr(ReloadModeMessage(ParseReloadMode(R"({"enabled":false})")),"button reload"));
    assert(!std::strstr(ReloadModeMessage(ParseReloadMode(R"({"enabled":false})")),"physical reload"));
    assert(std::strstr(ReloadModeMessage(ParseReloadMode(R"({"enabled":true})")),"physical reload"));
    const auto ready=R"({"pid":42,"updatedTick":100,"phase":"running","hookInstalled":true,"debugMode":true})";
    assert(ParseStatus(ready,42,99,true,reason)==Readiness::Ready);
    assert(ParseStatus(ready,42,100,false,reason)==Readiness::Ready);
    assert(ParseStatus(ready,43,99,true,reason)==Readiness::Waiting);
    assert(ParseStatus(ready,42,101,true,reason)==Readiness::Waiting);
    assert(ParseStatus(R"({"pid":42,"updatedTick":100,"phase":"running","hookInstalled":true,"debugMode":false})",42,99,true,reason)==Readiness::Waiting);
    assert(ParseStatus(R"({"pid":42,"updatedTick":100,"phase":"running","hookInstalled":false,"debugMode":true})",42,99,true,reason)==Readiness::Waiting);
    assert(ParseStatus(R"({"pid":42,"updatedTick":100,"phase":"running","hookInstalled":"true","debugMode":true})",42,99,true,reason)==Readiness::Waiting);
    assert(ParseStatus(R"({"pid":"42","updatedTick":100,"phase":"running","hookInstalled":true,"debugMode":true})",42,99,true,reason)==Readiness::Waiting);
    assert(ParseStatus(R"({"pid":42,"pid":42,"updatedTick":100,"phase":"running","hookInstalled":true,"debugMode":true})",42,99,true,reason)==Readiness::Waiting);
    assert(ParseStatus(std::string(ready)+"junk",42,99,true,reason)==Readiness::Waiting);
    assert(ParseStatus("{",42,99,true,reason)==Readiness::Waiting);
    assert(ParseStatus(R"({"pid":42,"updatedTick":100,"phase":"hook_failed"})",42,99,true,reason)==Readiness::Failed&&reason=="hook_failed");
    assert(ParseStatus(R"({"pid":42,"updatedTick":100,"phase":"unsupported_exe"})",42,99,true,reason)==Readiness::Failed);
    assert(ParseStatus(R"({"pid":42,"updatedTick":100,"phase":"bootstrap_failed"})",42,99,true,reason)==Readiness::Failed);
    assert(ParseStatus(R"({"pid":42,"updatedTick":5,"phase":"running","hookInstalled":true,"debugMode":true})",42,MAXDWORD-10,true,reason)==Readiness::Ready);
    assert(ParseStatus(R"({"pid":429496729600,"updatedTick":100,"phase":"running","hookInstalled":true,"debugMode":true})",42,99,true,reason)==Readiness::Waiting);
    const auto vr=R"({"pid":42,"updatedTick":100,"phase":"running","hookInstalled":true,"heldItemRefs":[11,0],"handOwners":[2,0],"aimHooksInstalled":true,"interactionInstalled":true,"interactionPlayerTickConnected":true,"immersiveScopeInstalled":true})";
    assert(ParseVRStatus(vr,42,99,true,true,true,true,reason)==Readiness::Ready);
    assert(ParseVRStatus(R"({"pid":42,"updatedTick":100,"phase":"running","hookInstalled":true,"trackingMessage":"Runtime\nerror\u000aextra\tline"})",42,99,false,false,false,false,reason)==Readiness::Ready);
    assert(ParseVRStatus(vr,42,101,true,true,true,true,reason)==Readiness::Waiting);
    assert(ParseVRStatus(vr,43,99,true,true,true,true,reason)==Readiness::Waiting);
    assert(ParseVRStatus(R"({"pid":42,"updatedTick":100,"phase":"running","hookInstalled":true,"aimHooksInstalled":true,"interactionInstalled":true,"interactionPlayerTickConnected":false,"immersiveScopeInstalled":true})",42,99,true,true,true,true,reason)==Readiness::Waiting);
    const auto missing=R"({"pid":42,"updatedTick":100,"phase":"running","hookInstalled":true,"aimHooksInstalled":true,"interactionInstalled":false,"immersiveScopeInstalled":true})";
    assert(ParseVRStatus(missing,42,99,true,true,true,true,reason)==Readiness::Failed&&reason=="interactionInstalled");
    assert(ParseVRStatus(missing,42,99,true,true,false,true,reason)==Readiness::Ready);
    assert(ParseVRStatus(R"({"pid":42,"updatedTick":100,"phase":"starting","hookInstalled":false})",42,99,false,false,false,false,reason)==Readiness::Waiting);
    assert(ParseVRStatus(R"({"pid":42,"updatedTick":100,"phase":"aim_hook_failed","hookInstalled":true})",42,99,false,false,false,false,reason)==Readiness::Failed);
}
void HeadsetStatusChecks() {
    const std::string ready=R"({"pid":42,"updatedTick":100,"phase":"running","hookInstalled":true,"tracking":"valid","enabled":true,"testYaw":false,"vrRequested":true,"vrHostRunning":true,"vrHostReady":true,"vrHostError":0,"vrSubmittedFrames":1,"vrVisible":1,"stereo":true})";
    std::string reason;bool stereo=false;
    const auto parse=[&](const std::string& status,DWORD now=100){return ParseHeadsetStatus(status,42,99,now,stereo,reason);};
    const auto changed=[&](const char* from,const char* to){auto status=ready;const auto pos=status.find(from);assert(pos!=std::string::npos);status.replace(pos,std::strlen(from),to);return status;};
    assert(parse(ready)==Readiness::Ready&&stereo&&reason.empty());
    // A menu panel is valid headset output even before a 3D mission exists.
    assert(parse(changed("\"stereo\":true","\"stereo\":false"))==Readiness::Ready&&!stereo);
    assert(parse(changed("\"tracking\":\"valid\"","\"tracking\":\"not_connected\""))==Readiness::Waiting);
    assert(parse(changed("\"enabled\":true","\"enabled\":false"))==Readiness::Waiting);
    assert(parse(changed("\"testYaw\":false","\"testYaw\":true"))==Readiness::Waiting);
    assert(parse(changed("\"vrRequested\":true","\"vrRequested\":false"))==Readiness::Waiting);
    assert(parse(changed("\"vrHostRunning\":true","\"vrHostRunning\":false"))==Readiness::Waiting);
    assert(parse(changed("\"vrHostReady\":true","\"vrHostReady\":false"))==Readiness::Waiting);
    assert(parse(changed("\"vrHostReady\":true","\"vrHostReady\":\"true\""))==Readiness::Waiting);
    assert(parse(changed("\"vrSubmittedFrames\":1","\"vrSubmittedFrames\":0"))==Readiness::Waiting);
    assert(parse(changed("\"vrSubmittedFrames\":1","\"vrSubmittedFrames\":\"1\""))==Readiness::Waiting);
    assert(parse(changed("\"vrVisible\":1","\"vrVisible\":0"))==Readiness::Waiting);
    assert(parse(changed("\"vrHostError\":0","\"vrHostError\":-1006"))==Readiness::Failed&&reason=="VR runtime reported error -1006");
    assert(parse(changed("\"pid\":42","\"pid\":43"))==Readiness::Waiting);
    assert(parse(changed("\"updatedTick\":100","\"updatedTick\":98"))==Readiness::Waiting);
    assert(parse(ready,2601)==Readiness::Waiting&&!stereo);
    assert(parse(R"({"pid":42,"updatedTick":100,"phase":"running","hookInstalled":true})")==Readiness::Waiting);
    assert(ParseHeadsetStatus(R"({"pid":42,"updatedTick":5,"tracking":"valid","enabled":true,"vrRequested":true,"vrHostRunning":true,"vrHostReady":true,"vrSubmittedFrames":1,"vrVisible":1})",42,MAXDWORD-10,6,stereo,reason)==Readiness::Ready);
}
void HeadsetStartupChecks() {
    wchar_t parent[MAX_PATH]{},unique[MAX_PATH]{};assert(GetTempPathW(MAX_PATH,parent)&&GetTempFileNameW(parent,L"rvh",0,unique));
    assert(DeleteFileW(unique)&&CreateDirectoryW(unique,nullptr));
    const auto camera=RuntimePaths::File(unique,L"camera-status.json"),hands=RuntimePaths::File(unique,L"hands-status.json"),log=RuntimePaths::File(unique,L"launch-reload.log");
    const DWORD pid=GetCurrentProcessId(),started=GetTickCount();FILETIME since{};
    const auto write=[](const std::wstring& path,const std::string& text){FILE* file=_wfopen(path.c_str(),L"wb");assert(file);assert(std::fwrite(text.data(),1,text.size(),file)==text.size());std::fclose(file);};
    const std::string identity="\"pid\":"+std::to_string(pid)+",\"updatedTick\":"+std::to_string(started)+",\"phase\":\"running\",\"hookInstalled\":true";
    const std::string features=",\"aimHooksInstalled\":true,\"interactionInstalled\":true,\"interactionPlayerTickConnected\":true,\"immersiveScopeInstalled\":true";
    write(hands,"{"+identity+features+"}");
    launchLog=_wfopen(log.c_str(),L"wb");assert(launchLog);
    write(camera,"{"+identity+",\"tracking\":\"not_connected\",\"vrRequested\":true,\"enabled\":true}");
    // Healthy hooks with an unmounted headset are pending, never full VR success
    // and never a module-injection failure (exit 12).
    assert(WaitVRReady(GetCurrentProcess(),unique,pid,started,since,0)==VRReadiness::Waiting);
    write(camera,"{"+identity+",\"vrHostError\":-1006}");
    assert(WaitVRReady(GetCurrentProcess(),unique,pid,started,since,0)==VRReadiness::Failed);
    write(camera,"{"+identity+",\"tracking\":\"valid\",\"enabled\":true,\"vrRequested\":true,\"vrHostRunning\":true,\"vrHostReady\":true,\"vrSubmittedFrames\":2,\"vrVisible\":1,\"stereo\":false}");
    assert(WaitVRReady(GetCurrentProcess(),unique,pid,started,since,0)==VRReadiness::Ready);
    write(camera,"{"+identity+",\"enabled\":true,\"vrRequested\":false}");
    assert(WaitVRReady(GetCurrentProcess(),unique,pid,started,since,0)==VRReadiness::Waiting);
    write(hands,"{"+identity+",\"aimHooksInstalled\":false}");
    assert(WaitVRReady(GetCurrentProcess(),unique,pid,started,since,0)==VRReadiness::ModulesMissing);
    std::fclose(launchLog);launchLog=nullptr;
    FILE* captured=_wfopen(log.c_str(),L"rb");assert(captured);char bytes[8192]{};
    const auto count=std::fread(bytes,1,sizeof(bytes)-1,captured);std::fclose(captured);const std::string messages(bytes,count);
    assert(messages.find("VR modules LOADED")!=std::string::npos&&messages.find("output PENDING")!=std::string::npos);
    assert(messages.find("output UNAVAILABLE: VR runtime reported error -1006")!=std::string::npos);
    assert(messages.find("output READY: valid tracking")!=std::string::npos&&messages.find("headset panel active")!=std::string::npos);
    assert(messages.find("output is not requested")!=std::string::npos&&messages.find("press F9")!=std::string::npos);
    assert(messages.find("VR module readiness FAILED:")!=std::string::npos);
    assert(messages.find("VR startup complete.")==std::string::npos&&messages.find("if it does not recover")==std::string::npos);
    assert(messages.find("VR components READY")==std::string::npos);
    assert(DeleteFileW(camera.c_str())&&DeleteFileW(hands.c_str())&&DeleteFileW(log.c_str()));
    assert(RemoveDirectoryW(RuntimePaths::Join(unique,L"logs").c_str())&&RemoveDirectoryW(unique));
}
void HeadsetWaitPolicyChecks(){
    assert(VRReadinessExitCode(VRReadiness::Ready)==0);
    assert(VRReadinessExitCode(VRReadiness::Failed)==18);
    assert(VRReadinessExitCode(VRReadiness::Waiting)==19);
    assert(VRReadinessExitCode(VRReadiness::ModulesMissing)==12);
    DWORD tick=100;unsigned polls=0;
    // A first runtime error can be transient during Auto fallback. Keep polling
    // and accept a later ready sample within the same bounded startup attempt.
    const VRReadiness sequence[]={VRReadiness::Failed,VRReadiness::Waiting,VRReadiness::Ready};
    auto result=PollVRReadiness(150,[&](){return VRReadinessSample{sequence[polls++],false};},
        [&](){return tick;},[&](){tick+=50;});
    assert(result==VRReadiness::Ready&&polls==3&&tick==200);
    // A persistent runtime error and a sleeping/disabled headset remain
    // distinct non-success outcomes at the deadline.
    tick=0;polls=0;
    result=PollVRReadiness(100,[&](){++polls;return VRReadinessSample{VRReadiness::Failed,false};},
        [&](){return tick;},[&](){tick+=50;});
    assert(result==VRReadiness::Failed&&polls==3&&VRReadinessExitCode(result)!=0);
    tick=0;polls=0;
    result=PollVRReadiness(100,[&](){++polls;return VRReadinessSample{VRReadiness::Waiting,false};},
        [&](){return tick;},[&](){tick+=50;});
    assert(result==VRReadiness::Waiting&&polls==3&&VRReadinessExitCode(result)!=0);
    // Missing initial status waits for the bounded deadline; a refused module
    // or exited process is terminal and must not consume the rest of it.
    tick=0;polls=0;
    result=PollVRReadiness(100,[&](){++polls;return VRReadinessSample{VRReadiness::ModulesMissing,false};},
        [&](){return tick;},[&](){tick+=50;});
    assert(result==VRReadiness::ModulesMissing&&polls==3);
    tick=0;polls=0;
    result=PollVRReadiness(100,[&](){++polls;return VRReadinessSample{VRReadiness::ModulesMissing,true};},
        [&](){return tick;},[&](){tick+=50;});
    assert(result==VRReadiness::ModulesMissing&&polls==1&&tick==0);
    // The bounded wait also expires correctly through GetTickCount wrap.
    tick=MAXDWORD-20;polls=0;
    result=PollVRReadiness(100,[&](){++polls;return VRReadinessSample{VRReadiness::Waiting,false};},
        [&](){return tick;},[&](){tick+=50;});
    assert(result==VRReadiness::Waiting&&polls==3);
}
void StatusPathChecks(){
    wchar_t parent[MAX_PATH]{},unique[MAX_PATH]{};assert(GetTempPathW(MAX_PATH,parent)&&GetTempFileNameW(parent,L"rlp",0,unique));
    assert(DeleteFileW(unique)&&CreateDirectoryW(unique,nullptr));
    const auto current=RuntimePaths::File(unique,L"reload-status.json"),legacy=RuntimePaths::Join(unique,L"reload-status.json");
    const auto write=[](const std::wstring& path,const char* text){FILE* file=_wfopen(path.c_str(),L"wb");assert(file);std::fputs(text,file);std::fclose(file);};
    FILETIME since{};std::string json,reason;
    write(current,R"({"pid":99,"updatedTick":110,"phase":"hook_failed"})");
    write(legacy,R"({"pid":42,"updatedTick":100,"phase":"running","hookInstalled":true})");
    assert(FreshStatus(unique,L"reload-status.json",since,42,99,json)&&ParseStatus(json,42,99,false,reason)==Readiness::Ready);
    write(current,R"({"pid":42,"updatedTick":101,"phase":"starting","hookInstalled":false})");
    assert(FreshStatus(unique,L"reload-status.json",since,42,99,json)&&ParseStatus(json,42,99,false,reason)==Readiness::Waiting);
    assert(!FreshStatus(unique,L"reload-status.json",since,43,99,json)&&!FreshStatus(unique,L"reload-status.json",since,42,102,json));
    assert(DeleteFileW(current.c_str()));
    assert(FreshStatus(unique,L"reload-status.json",since,42,99,json)&&ParseStatus(json,42,99,false,reason)==Readiness::Ready);
    assert(DeleteFileW(legacy.c_str())&&RemoveDirectoryW(RuntimePaths::Join(unique,L"logs").c_str())&&RemoveDirectoryW(unique));
}
void BootstrapChecks() {
    const DWORD pid=GetCurrentProcessId();ReloadBootstrap::Options options{};
    assert(!ReloadBootstrap::Read(pid,options));
    wchar_t name[128]{},small[2]{};
    assert(ReloadBootstrap::MappingName(pid,name,128));
    assert(!ReloadBootstrap::MappingName(pid,small,2));
    assert(!ReloadBootstrap::MappingName(0,name,128));
    {
        Bootstrap boot;assert(boot.Create(pid,true));
        assert(ReloadBootstrap::Read(pid,options));
        assert(options.magic==ReloadBootstrap::Magic&&options.version==ReloadBootstrap::Version&&options.bytes==24&&
            options.gamePid==pid&&options.launcherPid==pid&&options.flags==ReloadBootstrap::DebugFlag);
        Bootstrap duplicate;assert(!duplicate.Create(pid,false));
        ReloadBootstrap::Options unchanged{};assert(ReloadBootstrap::Read(pid,unchanged)&&unchanged.flags==ReloadBootstrap::DebugFlag);
    }
    assert(!ReloadBootstrap::Read(pid,options));
    {Bootstrap boot;assert(boot.Create(pid,false));assert(ReloadBootstrap::Read(pid,options)&&options.flags==0);}
    assert(!ReloadBootstrap::Read(pid,options));
}
std::wstring TempFile() {
    wchar_t folder[MAX_PATH]{},file[MAX_PATH]{};
    assert(GetTempPathW(MAX_PATH,folder));assert(GetTempFileNameW(folder,L"rlf",0,file));return file;
}
void FileAndChildChecks() {
    wchar_t ownPath[32768]{};assert(GetModuleFileNameW(nullptr,ownPath,32768));
    const std::wstring requested=ownPath;
    assert(ProcessMatches(GetCurrentProcess(),requested));
    auto alternateSlashes=requested;for(auto& c:alternateSlashes)if(c==L'\\')c=L'/';
    assert(ProcessMatches(GetCurrentProcess(),alternateSlashes));
    assert(!ProcessMatches(GetCurrentProcess(),requested+L".other-install"));
    FILETIME created{},exited{},kernel{},user{};
    assert(GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user));
    assert(ProcessMatches(GetCurrentProcess(),requested,&created));
    ULARGE_INTEGER later{};later.LowPart=created.dwLowDateTime;later.HighPart=created.dwHighDateTime;++later.QuadPart;
    const FILETIME afterCreation{later.LowPart,later.HighPart};
    assert(!ProcessMatches(GetCurrentProcess(),requested,&afterCreation));
    const auto file=TempFile();
    FILETIME started{};GetSystemTimeAsFileTime(&started);
    {
        Handle output(CreateFileW(file.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));assert(output.Valid());
        const char value[]="{\"pid\":42}";DWORD written=0;
        assert(WriteFile(output.value,value,sizeof(value)-1,&written,nullptr)&&written==sizeof(value)-1);
        assert(SetFileTime(output.value,nullptr,nullptr,&started));
    }
    std::string json;assert(FreshFile(file,started,json)&&json=="{\"pid\":42}");
    FILETIME newer=started;++newer.dwHighDateTime;assert(!FreshFile(file,newer,json));assert(DeleteFileW(file.c_str()));
    const auto log=TempFile();launchLog=_wfopen(log.c_str(),L"wb");assert(launchLog);
    wchar_t own[MAX_PATH]{};assert(GetModuleFileNameW(nullptr,own,MAX_PATH));
    const std::wstring executable=own,folder=executable.substr(0,executable.find_last_of(L'\\')+1);
    assert(!StartBase(executable,L"--pipe-fixture",folder));std::fclose(launchLog);launchLog=nullptr;
    FILE* captured=_wfopen(log.c_str(),L"rb");assert(captured);char bytes[4096]{};
    const auto size=std::fread(bytes,1,sizeof(bytes)-1,captured);std::fclose(captured);const std::string result(bytes,size);
    assert(result.find("child stdout fixture")!=std::string::npos&&result.find("child stderr fixture")!=std::string::npos&&result.find("exit=7")!=std::string::npos);
    assert(DeleteFileW(log.c_str()));
}
}

int wmain(int argc,wchar_t** argv) {
    if(argc==2&&wcscmp(argv[1],L"--pipe-fixture")==0){std::puts("child stdout fixture");std::fputs("child stderr fixture\n",stderr);return 7;}
    assert(argc==3);
    StatusChecks();HeadsetStatusChecks();HeadsetStartupChecks();HeadsetWaitPolicyChecks();StatusPathChecks();BootstrapChecks();FileAndChildChecks();
    const std::wstring expected=std::wstring(argv[1])+L"\\",other=std::wstring(argv[2])+L"\\";
    const DWORD pid=GetCurrentProcessId();
    assert(ReloadAbsent(pid));
    assert(!Modules(pid,expected,true)&&!Modules(pid,expected,false));
    const auto camera=LoadLibraryW((expected+L"BloodMoneyCamera.dll").c_str());assert(camera);
    assert(!Modules(pid,expected,true)&&Modules(pid,expected,false));
    const auto hands=LoadLibraryW((expected+L"BloodMoneyHands.dll").c_str());assert(hands);
    assert(Modules(pid,expected,true));
    const auto foreignHands=LoadLibraryW((other+L"BloodMoneyHands.dll").c_str());assert(foreignHands);
    assert(!Modules(pid,expected,true)&&!Modules(pid,expected,false));
    assert(ReloadAbsent(pid)); // Reload-only debug preserves arbitrary camera/hands packages.
    FreeLibrary(foreignHands);assert(Modules(pid,expected,true));
    const auto foreignCamera=LoadLibraryW((other+L"BloodMoneyCamera.dll").c_str());assert(foreignCamera);
    assert(!Modules(pid,expected,true));FreeLibrary(foreignCamera);
    const auto reload=LoadLibraryW((expected+L"BloodMoneyReload.dll").c_str());assert(reload);
    assert(!ReloadAbsent(pid));
    assert(!Modules(pid,expected,true)&&!Modules(pid,expected,false));FreeLibrary(reload);
    assert(Modules(pid,expected,true));FreeLibrary(hands);FreeLibrary(camera);
    assert(!Modules(pid,expected,true));
    assert(ReloadAbsent(pid));
    const auto foreignReloadPath=other+L"BloodMoneyReload.dll";
    assert(CopyFileW((expected+L"BloodMoneyReload.dll").c_str(),foreignReloadPath.c_str(),FALSE));
    assert(Load(GetCurrentProcess(),foreignReloadPath));
    const auto foreignReload=GetModuleHandleW(L"BloodMoneyReload.dll");assert(foreignReload&&!ReloadAbsent(pid));
    FreeLibrary(foreignReload);assert(ReloadAbsent(pid));assert(DeleteFileW(foreignReloadPath.c_str()));
    std::puts("Reload launcher PASS: exact process path/creation time, bootstrap lifetime/duplicate, strict hook handshakes, separate fresh headset/frame readiness, pending/unmounted startup, child stdout+stderr failure propagation, strict VR modules and reload-only debug with foreign modules; dummy DLLs only.");
    return 0;
}
