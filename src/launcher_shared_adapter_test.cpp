#include "launcher_settings_ui.hpp"
#include <cassert>
#include <cstdio>
namespace {
void Write(const std::wstring& path,const std::string& bytes){const auto f=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);assert(f!=INVALID_HANDLE_VALUE);DWORD n=0;assert(WriteFile(f,bytes.data(),static_cast<DWORD>(bytes.size()),&n,nullptr)&&n==bytes.size());assert(CloseHandle(f));}
std::string Read(const std::wstring& path){std::string bytes;std::wstring error;assert(LauncherConnection::Detail::Read(path,bytes,error));return bytes;}
void SuccessfulLaunchKeepsGameFocus(){
    using namespace VrModLauncher::WindowDetail;
    const auto instance=GetModuleHandleW(nullptr);WNDCLASSW type{};
    type.hInstance=instance;type.lpfnWndProc=DefWindowProcW;type.lpszClassName=L"BloodMoneyLaunchFocusFixture";
    assert(RegisterClassW(&type));
    const auto window=CreateWindowExW(WS_EX_TOOLWINDOW,type.lpszClassName,L"Focus fixture",WS_OVERLAPPEDWINDOW,
        -32000,-32000,320,200,nullptr,nullptr,instance,nullptr);assert(window);
    Context context;context.window=window;context.busy=true;
    context.status=CreateWindowW(L"EDIT",L"",WS_CHILD,0,0,10,10,window,nullptr,instance,nullptr);assert(context.status);
    context.worker=CreateEventW(nullptr,TRUE,TRUE,nullptr);assert(context.worker);
    SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&context));
    ShowWindow(window,SW_SHOWMINNOACTIVE);assert(IsIconic(window));
    const auto foreground=GetForegroundWindow();
    auto result=std::make_unique<Result>();result->launch=true;result->okay=true;result->text=L"VR ready; game continues";
    ProcedureImpl(window,Finished,0,reinterpret_cast<LPARAM>(result.release()));
    assert(IsIconic(window)&&GetForegroundWindow()==foreground&&!context.busy&&!context.worker);
    DestroyWindow(window);UnregisterClassW(type.lpszClassName,instance);
}
std::wstring RuntimeForMode(LauncherConnection::Mode mode){return mode==LauncherConnection::Mode::VDXR?L"C:\\vdxr-runtime.json":mode==LauncherConnection::Mode::SteamVR?L"C:\\steamvr-runtime.json":L"";}
}
int main(){
    SuccessfulLaunchKeepsGameFocus();
    using namespace LauncherSettings;wchar_t parent[MAX_PATH]{},folder[MAX_PATH]{};assert(GetTempPathW(MAX_PATH,parent));assert(GetTempFileNameW(parent,L"bms",0,folder)&&DeleteFileW(folder)&&CreateDirectoryW(folder,nullptr));
    const auto base=std::wstring(folder)+L"\\";Write(base+L"mod.ini","[Features]\nAutoReload=0\n[Foreign]\nKeep=42\n");Write(base+L"hands.ini","[Interaction]\nPhysicalPunches=0\nPunchKnockout=0\n");Write(base+L"vr.ini","[VR]\nBackend=Auto\n");
    auto context=std::make_shared<SharedAdapter::Context>();context->folder=base;std::wstring error;assert(LauncherConnection::Load(base,context->connection,error));
    // Absent and explicitly empty runtime keys have distinct inherited-environment semantics.
    auto choiceSettings=context->connection;
    for(const auto mode:{LauncherConnection::Mode::Auto,LauncherConnection::Mode::OpenXR}){
        choiceSettings.mode=choiceSettings.originalMode=mode;
        choiceSettings.snapshots[1].bytes=mode==LauncherConnection::Mode::Auto?"[VR]\nBackend=Auto\n":"[VR]\nBackend=OpenXR\n";
        assert(!SharedAdapter::CheckRuntimeChoice(choiceSettings,L"").specified);
        choiceSettings.snapshots[1].bytes+="OpenXRRuntimeJson=\n";
        const auto explicitSystem=SharedAdapter::CheckRuntimeChoice(choiceSettings,L"");assert(explicitSystem.specified&&explicitSystem.path.empty());
    }
    choiceSettings=context->connection;choiceSettings.game=L"new game selection";
    assert(SharedAdapter::CheckRuntimeChoice(choiceSettings,L"").specified);
    choiceSettings.mode=LauncherConnection::Mode::VDXR;const auto pinned=SharedAdapter::CheckRuntimeChoice(choiceSettings,L"C:\\runtime.json");assert(pinned.specified&&pinned.path==L"C:\\runtime.json");
    // Keep an initially loaded custom pin, but replace it when selecting another environment.
    auto switching=std::make_shared<SharedAdapter::Context>(*context);switching->locate=RuntimeForMode;
    switching->connection.mode=LauncherConnection::Mode::VDXR;switching->connection.runtimeJson=L"C:\\custom-vdxr.json";
    auto switchingApp=SharedAdapter::Create(switching);assert(switchingApp.model.Get(L"runtime").value==L"C:\\custom-vdxr.json");
    switchingApp.model.Get(L"connection").value=L"SteamVR";switchingApp.changed(switchingApp.model);assert(switchingApp.model.Get(L"runtime").value==RuntimeForMode(LauncherConnection::Mode::SteamVR));
    switchingApp.model.Get(L"connection").value=L"Meta";switchingApp.changed(switchingApp.model);assert(switchingApp.model.Get(L"runtime").value.empty()&&!switchingApp.model.Get(L"runtime").enabled);
    switchingApp.model.Get(L"runtime").value=L"C:\\stale-meta.json";switchingApp.model.Get(L"connection").value=L"OpenXR";switchingApp.changed(switchingApp.model);assert(switchingApp.model.Get(L"runtime").value.empty()&&switchingApp.model.Get(L"runtime").enabled);
    switchingApp.model.Get(L"runtime").value=L"C:\\custom-openxr.json";switchingApp.changed(switchingApp.model);assert(switchingApp.model.Get(L"runtime").value==L"C:\\custom-openxr.json");
    switchingApp.model.Get(L"connection").value=L"Auto";switchingApp.changed(switchingApp.model);assert(switchingApp.model.Get(L"runtime").value.empty()&&!switchingApp.model.Get(L"runtime").enabled);
    switchingApp.model.Get(L"connection").value=L"VDXR";switchingApp.changed(switchingApp.model);assert(switchingApp.model.Get(L"runtime").value==RuntimeForMode(LauncherConnection::Mode::VDXR));
    auto app=SharedAdapter::Create(context);assert(VrModLauncher::ValidateModel(app.model,error));
    assert(app.model.pages.size()==2&&app.model.pages[0].id==L"connection"&&app.model.pages[1].id==L"support");
    app.model.Get(L"connection").value=L"SteamVR";app.changed(app.model);assert(app.model.Get(L"runtime").enabled);app.model.Get(L"connection").value=L"Meta";app.changed(app.model);assert(!app.model.Get(L"runtime").enabled);
    // Renderer and headset selection are independent. No runtime is loaded by this model check.
    for(const auto mode:{LauncherConnection::Mode::Auto,LauncherConnection::Mode::Meta,LauncherConnection::Mode::VDXR,LauncherConnection::Mode::SteamVR,LauncherConnection::Mode::OpenXR}){
        app.model.Get(L"connection").value=LauncherConnection::Name(mode);
        for(const auto* renderer:{L"Original",L"Original (WGC)",L"DXVK",L"D3D9On12"}){
            app.model.Get(L"renderer").value=renderer;app.changed(app.model);
            const auto selected=SharedAdapter::Connection(*context,app.model);
            assert(selected.mode==mode&&selected.renderer==RendererIdentity::Parse(renderer));
            assert(app.model.Get(L"runtime").enabled==(mode!=LauncherConnection::Mode::Auto&&mode!=LauncherConnection::Mode::Meta));
        }
    }
    app.model.Get(L"renderer").value=L"unknown";assert(!app.validate(app.model,error));
    app.model.Get(L"renderer").value=L"Original";
    app.model.Get(L"connection").value=L"Auto";assert(app.save(app.model,error));
    // Gameplay settings can change while the desktop window is open.
    const auto modifiers=Read(base+L"mod.ini")+"[Controls]\nSnapTurn=1\n";
    const auto hands=Read(base+L"hands.ini");Write(base+L"mod.ini",modifiers);
    const auto game=base+L"HitmanBloodMoney.exe";Write(game,"Inert model fixture; never executed.");
    app.model.Get(L"game").value=game;app.model.Get(L"renderer").value=L"DXVK";
    assert(app.save(app.model,error));assert(context->connection.renderer==RendererIdentity::Kind::DXVK&&Read(base+L"launcher.ini").find("Renderer=DXVK")!=std::string::npos);
    app.model.Get(L"renderer").value=L"D3D9On12";
    assert(app.save(app.model,error)&&context->connection.renderer==RendererIdentity::Kind::D3D9On12);
    assert(Read(base+L"launcher.ini").find("Renderer=D3D9On12")!=std::string::npos);
    app.model.Get(L"renderer").value=L"Original (WGC)";
    assert(app.save(app.model,error)&&context->connection.renderer==RendererIdentity::Kind::OriginalWgc&&
        Read(base+L"launcher.ini").find("Renderer=Original (WGC)")!=std::string::npos);
    app.model.Get(L"renderer").value=L"Original";
    assert(app.save(app.model,error));assert(context->connection.renderer==RendererIdentity::Kind::Original&&Read(base+L"launcher.ini").find("Renderer=Original")!=std::string::npos);
    assert(Read(base+L"mod.ini")==modifiers&&Read(base+L"hands.ini")==hands);
    const auto external=Read(base+L"launcher.ini")+"; external edit\n";Write(base+L"launcher.ini",external);
    app.model.Get(L"renderer").value=L"DXVK";assert(!app.save(app.model,error));assert(Read(base+L"launcher.ini")==external);
    assert(!app.inspect(app.model,error));
    for(const auto* file:{L"mod.ini",L"hands.ini",L"vr.ini",L"launcher.ini",L"HitmanBloodMoney.exe"})assert(DeleteFileW((base+file).c_str()));assert(RemoveDirectoryW(folder));std::puts("Blood Money shared adapter: connection and support pages, separate renderer and headset choices, untouched modifiers and concurrent-edit preservation passed.");
}
