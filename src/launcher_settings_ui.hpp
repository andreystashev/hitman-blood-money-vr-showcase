#pragma once
#include <memory>
#include "launcher_connection.hpp"
#include "vr_backend.hpp"
#include "launcher_startup.hpp"
#include "launcher_vr_check.hpp"
#include "launcher_vr_start.hpp"
#include "../vendor/vr-mod-shared/include/vr_mod_shared/window.hpp"
#include "../vendor/vr-mod-shared/include/vr_mod_shared/game_discovery.hpp"

namespace LauncherSettings {
namespace SharedAdapter {
using namespace VrModLauncher;
struct Context {
    LauncherConnection::Settings connection;std::wstring folder,lastGame,lastMode;
    bool gameRefreshed=false,modeRefreshed=false;
    LauncherConnection::RuntimeLocator locate=LauncherConnection::DiscoverRuntime;
};
inline Field Value(const wchar_t* id,const wchar_t* label,Kind kind,std::wstring value,const wchar_t* help=L""){
    Field field;field.id=id;field.label=label;field.kind=kind;field.value=std::move(value);field.help=help;return field;
}
inline LauncherConnection::Settings Connection(const Context& context,const Model& model){
    auto settings=context.connection;settings.game=model.Get(L"game").value;settings.runtimeJson=model.Get(L"runtime").value;bool valid=false;
    settings.mode=LauncherConnection::Detail::ParseMode(model.Get(L"connection").value,valid);
    settings.renderer=RendererIdentity::Parse(model.Get(L"renderer").value.c_str());return settings;
}
inline void Refresh(Context& context,Model& model){
    const auto& mode=model.Get(L"connection").value;
    if(context.modeRefreshed&&context.lastMode!=mode){
        bool valid=false;const auto selected=LauncherConnection::Detail::ParseMode(mode,valid);
        // A pin belongs to its chosen environment. Selecting another connection
        // must not carry a VDXR JSON into SteamVR, or a SteamVR JSON into OpenXR.
        model.Get(L"runtime").value=valid&&context.locate&&
            (selected==LauncherConnection::Mode::VDXR||selected==LauncherConnection::Mode::SteamVR)?context.locate(selected):L"";
    }
    context.lastMode=mode;context.modeRefreshed=true;
    model.Get(L"runtime").enabled=mode!=L"Auto"&&mode!=L"Meta";
    const auto& game=model.Get(L"game").value;if(context.gameRefreshed&&context.lastGame==game)return;context.gameRefreshed=true;
    context.lastGame=game;model.Get(L"gameStatus").value=LauncherConnection::InspectGame(game).message;
}
inline bool Validate(Model& model,std::wstring& error){
    if(!ValidateModel(model,error))return false;
    bool valid=false;const auto mode=LauncherConnection::Detail::ParseMode(model.Get(L"connection").value,valid);
    if(!valid){error=L"Choose a headset connection.";return false;}
    if(mode!=LauncherConnection::Mode::Auto&&mode!=LauncherConnection::Mode::Meta&&!model.Get(L"runtime").value.empty())return LauncherConnection::ValidateRuntime(model.Get(L"runtime").value,error);
    return true;
}
inline bool Save(Context& context,Model& model,std::wstring& error){
    if(!Validate(model,error))return false;
    const auto settings=Connection(context,model);
    if(!LauncherConnection::Save(context.folder,settings,error)||!LauncherConnection::Load(context.folder,context.connection,error))return false;
    model.Get(L"game").value=context.connection.game;model.Get(L"runtime").value=context.connection.runtimeJson;Refresh(context,model);return true;
}
// Check must select the same environment as the saved launch would use. In
// older profiles an absent runtime key deliberately keeps XR_RUNTIME_JSON.
inline VRBackend::RuntimeJsonChoice CheckRuntimeChoice(const LauncherConnection::Settings& settings,const std::wstring& runtime){
    VRBackend::RuntimeJsonChoice choice;choice.specified=true;choice.path=runtime;
    using Mode=LauncherConnection::Mode;
    const bool unchanged=settings.game==settings.originalGame&&settings.mode==settings.originalMode&&settings.runtimeJson==settings.originalRuntimeJson;
    if(unchanged&&runtime.empty()&&(settings.mode==Mode::Auto||settings.mode==Mode::OpenXR)){
        LauncherConnection::Detail::Ini ini;std::wstring error;
        if(!LauncherConnection::Detail::ParseIni(settings.snapshots[1].bytes,LauncherConnection::Detail::VRKeys,ini,error))
            return VRBackend::RuntimeJsonError(ERROR_INVALID_DATA,error.c_str());
        const auto backend=ini.found[0]?ini.values[0]:L"Auto";
        const auto expected=settings.mode==Mode::Auto?L"Auto":L"OpenXR";
        if(!_wcsicmp(backend.c_str(),expected))return VRBackend::ParseOpenXRRuntimeJson(ini.document.text);
    }
    return choice;
}
inline bool CheckOnce(const Context& context,const LauncherConnection::Settings& settings,bool fallback,std::wstring& report){
    using Mode=LauncherConnection::Mode;
    const bool meta=settings.mode==Mode::Meta||(settings.mode==Mode::Auto&&!fallback&&VRBackend::MetaInstalled());
    auto runtime=(settings.mode==Mode::Meta||settings.mode==Mode::Auto)?std::wstring{}:settings.runtimeJson;
    if(runtime.empty()&&(settings.mode==Mode::VDXR||settings.mode==Mode::SteamVR))runtime=LauncherConnection::DiscoverRuntime(settings.mode);
    if((settings.mode==Mode::VDXR||settings.mode==Mode::SteamVR)&&runtime.empty()){report=L"The selected VR runtime was not found. Install its PC software or choose the runtime JSON.";return false;}
    if(!runtime.empty()&&!LauncherConnection::ValidateRuntime(runtime,report))return false;
    const bool steamVR=settings.mode==Mode::SteamVR;
    const auto executable=context.folder+(steamVR?L"BloodMoneyVR.exe":meta?L"MetaVRHost.exe":L"OpenXRVRHost.exe");
    const auto choice=CheckRuntimeChoice(settings,runtime);if(!choice.valid){report=choice.error;return false;}
    const auto inherited=GetEnvironmentStringsW();auto environment=VRBackend::BuildOpenXRHostEnvironment(inherited,choice);if(inherited)FreeEnvironmentStringsW(inherited);
    SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};HANDLE output=nullptr,read=nullptr;
    if(!CreatePipe(&read,&output,&security,0)){report=L"Could not create the VR check output pipe.";return false;}
    SetHandleInformation(read,HANDLE_FLAG_INHERIT,0);
    const auto input=CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,0,nullptr);
    STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESTDHANDLES;startup.hStdInput=input;startup.hStdOutput=output;startup.hStdError=output;
    auto command=L"\""+executable+(steamVR?L"\" --check-steamvr":L"\" --check");PROCESS_INFORMATION process{};
    const bool started=CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|CREATE_UNICODE_ENVIRONMENT,environment.data(),context.folder.c_str(),&startup,&process)!=FALSE;
    CloseHandle(output);if(input!=INVALID_HANDLE_VALUE)CloseHandle(input);
    if(!started){CloseHandle(read);report=L"Could not start the packaged VR check. Extract the complete package.";return false;}
    CloseHandle(process.hThread);const auto began=GetTickCount64();std::string bytes;bool timeout=false;
    for(;;){DWORD available=0;
        while(PeekNamedPipe(read,nullptr,0,nullptr,&available,nullptr)&&available){char buffer[2048];DWORD got=0;if(!ReadFile(read,buffer,std::min<DWORD>(available,sizeof(buffer)),&got,nullptr)||!got)break;
            if(bytes.size()<16384)bytes.append(buffer,std::min<std::size_t>(got,16384-bytes.size()));}
        if(WaitForSingleObject(process.hProcess,100)==WAIT_OBJECT_0)break;
        if(GetTickCount64()-began>20000){timeout=true;TerminateProcess(process.hProcess,ERROR_TIMEOUT);WaitForSingleObject(process.hProcess,5000);break;}}
    DWORD code=1;GetExitCodeProcess(process.hProcess,&code);CloseHandle(process.hProcess);CloseHandle(read);
    const auto logs=context.folder+L"logs";CreateDirectoryW(logs.c_str(),nullptr);
    if(FILE* log=_wfopen((logs+L"\\connection-check.log").c_str(),L"wb")){std::fwrite(bytes.data(),1,bytes.size(),log);std::fclose(log);}
    if(code==0&&bytes.find("HMD present=0")!=std::string::npos)code=1;
    if(timeout){report=L"The VR application did not respond. Check the headset connection and retry.";return false;}
    if(code==0){report=L"VR runtime check passed. Connect and wear the headset before Save & play.";return true;}
    LauncherVRCheck::Result checked;if(LauncherVRCheck::DecodeExitCode(code,checked))report=LauncherVRCheck::Message(checked);
    else report=L"Headset unavailable. Connect through the selected VR application and retry. Details: logs/connection-check.log.";
    return false;
}
inline App Create(const std::shared_ptr<Context>& context){
    App app;app.id=L"BloodMoneyVRSettings";app.title=L"Blood Money VR - Settings & launch";app.heading=L"HITMAN: BLOOD MONEY";
    app.description=L"Choose the game, headset connection and renderer for the next launch. Gameplay modifiers are in the game's Options menu.";
    Page connection;connection.id=L"connection";connection.label=L"Connection & game";
    auto mode=Value(L"connection",L"Headset connection",Kind::Choice,LauncherConnection::Name(context->connection.mode));mode.choices={L"Auto",L"Meta",L"VDXR",L"SteamVR",L"OpenXR"};connection.fields.push_back(mode);
    auto renderer=Value(L"renderer",L"Game renderer",Kind::Choice,RendererIdentity::Name(context->connection.renderer),
        L"Original uses Direct3D 9. Original (WGC) uses system D3D9 with Windows Graphics Capture in windowed mode and falls back to CPU capture. DXVK uses Vulkan. D3D9On12 uses Windows Direct3D 12. Headset connection is selected separately.");
    renderer.choices={L"Original",L"Original (WGC)",L"DXVK",L"D3D9On12"};connection.fields.push_back(std::move(renderer));
    connection.fields.push_back(Value(L"runtime",L"OpenXR runtime JSON (optional)",Kind::File,context->connection.runtimeJson));
    connection.fields.push_back(Value(L"game",L"Game executable or folder",Kind::File,context->connection.game));
    connection.fields.push_back(Value(L"gameStatus",L"Game version",Kind::Note,L""));
    Page support;support.id=L"support";support.label=L"Support";support.fields.push_back(Value(L"logs",L"Startup and VR logs",Kind::Note,context->folder+L"logs",L"Logs remain on your PC. Choose which files to share when asking for help."));
    app.model.pages={connection,support};app.changed=[context](Model& model){Refresh(*context,model);};app.validate=Validate;
    app.save=[context](Model& model,std::wstring& error){return Save(*context,model,error);};
    app.discover=[](){return VrModGameDiscovery::Discover({L"6860",L"HitmanBloodMoney.exe"});};
    app.inspect=[context](const Model& model,std::wstring& report){
        if(!LauncherStartup::CheckPackage(context->folder,report))return false;
        if(LauncherStartup::RunningGame()){report=L"Close Blood Money before running a separate headset check.";return false;}
        const auto game=LauncherConnection::InspectGame(model.Get(L"game").value);if(!game.supported){report=game.message;return false;}
        auto settings=Connection(*context,model);if(CheckOnce(*context,settings,false,report))return true;
        return settings.mode==LauncherConnection::Mode::Auto&&VRBackend::MetaInstalled()&&CheckOnce(*context,settings,true,report);};
    app.launch=[context](const Model& model,std::wstring& report,std::function<void(const std::wstring&)> progress){
        if(!LauncherStartup::CheckPackage(context->folder,report))return false;
        if(const auto pid=LauncherStartup::RunningGame()){report=LauncherStartup::RunningMessage(pid);return false;}
        const auto game=LauncherConnection::InspectGame(model.Get(L"game").value);if(!game.supported){report=game.message;return false;}
        const auto executable=context->folder+L"BloodMoneyVR.exe";auto command=L"\""+executable+L"\"";STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
        if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,context->folder.c_str(),&startup,&process)){report=L"Settings saved, but the play launcher could not be started.";return false;}
        CloseHandle(process.hThread);progress(L"Checking the connection and starting VR. Follow any headset or Steam prompts on the PC.");
        WaitForSingleObject(process.hProcess,INFINITE);DWORD code=1;GetExitCodeProcess(process.hProcess,&code);CloseHandle(process.hProcess);
        if(code==0){report=L"VR output confirmed. Switch back to Blood Money in the headset.";return true;}
        LauncherVRCheck::Result checked;if(LauncherVRCheck::DecodeExitCode(code,checked))report=LauncherVRCheck::Message(checked);
        else if(code==18||code==19)report=LauncherStartup::FailureMessage(code,{});
        else report=L"Launch failed. Check the launcher's error window and logs/launch-vr.log.";return false;};
    app.actions.push_back({L"Open logs folder",[context](const Model&){ShellExecuteW(nullptr,L"open",(context->folder+L"logs").c_str(),nullptr,nullptr,SW_SHOWNORMAL);}});
    Refresh(*context,app.model);return app;
}
}
inline int ShowEditor(HINSTANCE instance,const std::wstring& folder,bool smoke=false){
    auto context=std::make_shared<SharedAdapter::Context>();context->folder=folder+(folder.empty()||folder.back()==L'\\'?L"":L"\\");
    std::wstring error;if(!LauncherConnection::Load(context->folder,context->connection,error)){
        if(!smoke)MessageBoxW(nullptr,error.c_str(),L"Blood Money VR settings",MB_OK|MB_ICONERROR);return 3;}
    if(context->connection.game.empty())context->connection.game=VrModGameDiscovery::Discover({L"6860",L"HitmanBloodMoney.exe"});
    return VrModLauncher::Run(instance,SharedAdapter::Create(context),smoke);
}
}
