#define INSTALLED_LAUNCHER_TEST
#include "installed_launcher.cpp"
#include <cassert>
#include <cstring>
#include "launcher_vr_check_test.hpp"
#include "launcher_vr_start_test.hpp"

int main() {
    using namespace InstalledLaunch;
    // The progress notice used to activate after the game was created,
    // minimizing fullscreen output and disabling focus-gated controller input.
    const auto active=GetActiveWindow();
    const auto notice=StatusWindow(GetModuleHandleW(nullptr),false);
    assert(notice&&IsWindowVisible(notice)&&GetActiveWindow()==active);
    assert(GetWindowLongPtrW(notice,GWL_EXSTYLE)&WS_EX_NOACTIVATE);
    SendMessageW(notice,WM_CLOSE,0,0);
    assert(!IsWindowVisible(notice)&&DestroyWindow(notice));
    LauncherVRCheckTests::Run();
    LauncherVRStartTests::Run();
    unsigned checks=0,starts=0;
    assert(!StartWhenConnected(LauncherConnection::Mode::SteamVR,[&]{++checks;return false;},[&]{++starts;return true;})&&checks==1&&starts==0);
    assert(StartWhenConnected(LauncherConnection::Mode::SteamVR,[&]{++checks;return true;},[&]{++starts;return true;})&&checks==2&&starts==1);
    assert(StartWhenConnected(LauncherConnection::Mode::VDXR,[&]{++checks;return false;},[&]{++starts;return true;})&&checks==2&&starts==2);
    assert(!StartWhenConnected(LauncherConnection::Mode::SteamVR,[]{return true;},[]{return false;}));
    assert(LauncherStartup::FailureMessage(18,{}).find(L"F9")!=std::wstring::npos);
    assert(LauncherStartup::FailureMessage(19,{}).find(L"not complete")!=std::wstring::npos);
    // Explicit asInvoker disables Windows' "install" filename heuristic.
    // Verify the final linked resource, not just the catalogue's linker flags.
    const HRSRC manifest=FindResourceW(nullptr,MAKEINTRESOURCEW(1),MAKEINTRESOURCEW(24));
    const HGLOBAL loaded=manifest?LoadResource(nullptr,manifest):nullptr;
    const auto* data=loaded?static_cast<const char*>(LockResource(loaded)):nullptr;
    const DWORD manifestSize=manifest?SizeofResource(nullptr,manifest):0;
    if(!data||!manifestSize)return 11;
    const std::string xml(data,manifestSize);
    if(xml.find("requestedExecutionLevel")==std::string::npos||
        (xml.find("level=\"asInvoker\"")==std::string::npos&&xml.find("level='asInvoker'")==std::string::npos)||
        xml.find("requireAdministrator")!=std::string::npos)return 11;
    if(!SelfTest())return 1;
    const std::wstring game=L"D:\\\u0418\u0433\u0440\u044b Steam\\Blood Money\\HitmanBloodMoney.exe";
    if(!GamePath(game)||GamePath(L"\\\\server\\HitmanBloodMoney.exe")||GamePath(L"D:\\Other.exe")||
        !UnderDirectory(L"D:\\game\\mod\\x.dll",L"d:\\Game\\Mod")||
        UnderDirectory(L"D:\\game\\mod2\\x.dll",L"D:\\game\\mod")||
        UnderDirectory(L"D:\\game\\mod",L"D:\\game\\mod"))return 2;
    for(const auto& bad:{L"",L"[Game]\nExe=",L"[Game]\nExe=relative\\HitmanBloodMoney.exe",L"[Game]\nExe=\"D:\\HitmanBloodMoney.exe\"",
        L"[Game]\nExe=D:\\HitmanBloodMoney.exe\nmalicious argument"})if(ParseConfiguration(bad).error.empty())return 3;
    if(ParseConfiguration(L"; comment\r\n[gAmE]\r\neXe="+game+L"\r\n").game!=game)return 4;
    std::wstring decoded;
    if(!DecodeConfiguration({0xFF,0xFE,'[',0,'G',0,']',0},decoded)||decoded!=L"[G]")return 5;
    if(!DecodeConfiguration({0xEF,0xBB,0xBF,0xD1,0x8F},decoded)||decoded!=L"\u044f")return 5;
    if(DecodeConfiguration({0xFF,0xFE,'a'},decoded)||DecodeConfiguration({0xC0,0xAF},decoded))return 6;
    wchar_t temporary[MAX_PATH]{},file[MAX_PATH]{};
    if(!GetTempPathW(MAX_PATH,temporary)||!GetTempFileNameW(temporary,L"bvr",0,file))return 7;
    // An earlier successful launch may remain in the append-only log. A new
    // DLL failure must display only this run's captured output, even when the
    // historical file still contains the old physical-reload banner.
    const std::string history="Previous launch: Physical reload module loaded.\nVR launcher completed successfully.\n";
    const auto historyHandle=CreateFileW(file,GENERIC_WRITE,0,nullptr,TRUNCATE_EXISTING,0,nullptr);assert(historyHandle!=INVALID_HANDLE_VALUE);
    DWORD historyWritten=0;assert(WriteFile(historyHandle,history.data(),static_cast<DWORD>(history.size()),&historyWritten,nullptr)&&historyWritten==history.size());CloseHandle(historyHandle);
    const auto failed=FailureDialog(L"The VR mod could not finish loading its DLLs.","BloodMoneyHands.dll loading failed or timed out.\n",file);
    assert(failed.find(L"BloodMoneyHands.dll")!=std::wstring::npos&&failed.find(L"Physical reload")==std::wstring::npos&&failed.find(file)!=std::wstring::npos);
    assert(FailureDialog(L"Current failure",{},file).find(L"completed successfully")==std::wstring::npos);
    assert(StartupOutputTail(std::string("old ")+"\xD0\xAF"+"ok",3)==L"ok"&&StartupOutputTail({},1500).empty());
    const auto missing=std::wstring(file)+L".missing\\HitmanBloodMoney.exe";
    std::wstring error;
    if(Validate(temporary,missing,error)!=4){DeleteFileW(file);return 8;}
    // A real readable file with an unknown digest must be rejected before any
    // launch or module loading. The test never creates a Steam/game process.
    const int unsupported=Validate(temporary,file,error);
    DeleteFileW(file);
    if(unsupported!=5||error.find(L"SHA-256")==std::wstring::npos)return 9;
    if(CheckInstallPath(L"relative-folder")!=5)return 10;
    // A normal Play launch must restore the saved SteamVR selection after an
    // installer has replaced vr.ini with its Auto defaults. Runtime fixtures
    // are only read as PE headers; no game or VR runtime is executed.
    assert(GetTempFileNameW(temporary,L"lcp",0,file)&&DeleteFileW(file)&&CreateDirectoryW(file,nullptr));
    const auto connectionFolder=std::wstring(file)+L"\\";
    const auto fixtureGame=connectionFolder+L"HitmanBloodMoney.exe",runtimeLibrary=connectionFolder+L"runtime.dll";
    static std::wstring runtimeManifest;runtimeManifest=connectionFolder+L"runtime.json";
    const auto writeBytes=[](const std::wstring& path,const void* bytes,DWORD size){
        const auto handle=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);assert(handle!=INVALID_HANDLE_VALUE);
        DWORD count=0;assert(WriteFile(handle,bytes,size,&count,nullptr)&&count==size);assert(CloseHandle(handle));
    };
    const auto writeWide=[&](const std::wstring& path,const std::wstring& text){
        const auto encoded=std::wstring(1,wchar_t(0xFEFF))+text;writeBytes(path,encoded.data(),static_cast<DWORD>(encoded.size()*sizeof(wchar_t)));
    };
    const char inert[]="Only a readable path fixture; never executed.";writeBytes(fixtureGame,inert,sizeof(inert)-1);
    IMAGE_DOS_HEADER fixtureDos{};fixtureDos.e_magic=IMAGE_DOS_SIGNATURE;fixtureDos.e_lfanew=128;
    IMAGE_NT_HEADERS64 fixtureNt{};fixtureNt.Signature=IMAGE_NT_SIGNATURE;fixtureNt.FileHeader.Machine=IMAGE_FILE_MACHINE_AMD64;fixtureNt.OptionalHeader.Magic=IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    std::vector<unsigned char> runtimeBytes(128+sizeof(fixtureNt));std::memcpy(runtimeBytes.data(),&fixtureDos,sizeof(fixtureDos));std::memcpy(runtimeBytes.data()+128,&fixtureNt,sizeof(fixtureNt));
    writeBytes(runtimeLibrary,runtimeBytes.data(),static_cast<DWORD>(runtimeBytes.size()));
    const char runtimeJson[]="{\"runtime\":{\"library_path\":\"runtime.dll\"}}";writeBytes(runtimeManifest,runtimeJson,sizeof(runtimeJson)-1);
    const auto connectionIni=connectionFolder+L"launcher.ini",renderIni=connectionFolder+L"vr.ini";
    writeWide(connectionIni,L"[Game]\r\nExe="+fixtureGame+L"\r\n[Launcher]\r\nConnection=SteamVR\r\nLanguage=ru\r\n");
    const std::wstring factoryVR=L"[VR]\r\nBackend=Auto\r\nPanelWidthMm=3141\r\n[Audio]\r\nOutput=Auto\r\n";
    writeWide(renderIni,factoryVR);
    const auto locate=+[](LauncherConnection::Mode mode){assert(mode==LauncherConnection::Mode::SteamVR);return runtimeManifest;};
    LauncherConnection::Settings prepared;
    assert(PrepareConnection(connectionFolder,prepared,error,locate)&&prepared.mode==LauncherConnection::Mode::SteamVR&&prepared.runtimeJson==runtimeManifest);
    wchar_t effectiveBackend[32]{};assert(GetPrivateProfileStringW(L"VR",L"Backend",L"",effectiveBackend,32,renderIni.c_str())&&wcscmp(effectiveBackend,L"OpenXR")==0);
    assert(GetPrivateProfileIntW(L"VR",L"PanelWidthMm",0,renderIni.c_str())==3141);
    writeWide(renderIni,factoryVR);
    const auto missingRuntime=+[](LauncherConnection::Mode){return std::wstring{};};
    assert(!PrepareConnection(connectionFolder,prepared,error,missingRuntime)&&!error.empty());
    assert(GetPrivateProfileStringW(L"VR",L"Backend",L"",effectiveBackend,32,renderIni.c_str())&&wcscmp(effectiveBackend,L"Auto")==0);
    for(const auto& path:{fixtureGame,runtimeLibrary,runtimeManifest,connectionIni,renderIni})assert(DeleteFileW(path.c_str()));
    assert(RemoveDirectoryW(file));
    // Reproduce quarantine/missing-component reporting without touching a real
    // package or changing Windows protection. Keep unrelated failures distinct.
    assert(LauncherStartup::SecurityError(225)&&LauncherStartup::SecurityError(226)&&!LauncherStartup::SecurityError(5));
    assert(LauncherStartup::FailureMessage(5,"Camera/hands child creation failed error=225\n").find(L"antivirus protection blocked")!=std::wstring::npos);
    assert(LauncherStartup::FailureMessage(5,"Camera/hands child creation failed error=225\n").find(L"LaunchCamera.exe")!=std::wstring::npos);
    assert(LauncherStartup::FailureMessage(5,"Camera/hands child creation failed error=2250\n").find(L"antivirus")==std::wstring::npos);
    assert(LauncherStartup::FailureMessage(5,"Blood Money is already running.").find(L"Task Manager")!=std::wstring::npos);
    assert(LauncherStartup::FailureMessage(5,"DLL loading failed or timed out.").find(L"timeout alone")!=std::wstring::npos);
    assert(GetTempFileNameW(temporary,L"bvr",0,file)&&DeleteFileW(file)&&CreateDirectoryW(file,nullptr));
    const auto package=std::wstring(file)+L"\\";
    for(const auto* name:LauncherStartup::Required){
        const auto h=CreateFileW((package+name).c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);assert(h!=INVALID_HANDLE_VALUE);CloseHandle(h);
    }
    assert(LauncherStartup::CheckPackage(package,error));
    assert(DeleteFileW((package+L"LaunchCamera.exe").c_str()));
    assert(!LauncherStartup::CheckPackage(package,error)&&error.find(L"LaunchCamera.exe")!=std::wstring::npos&&
        error.find(L"Protection history")!=std::wstring::npos&&error.find(L"not automatically a false positive")!=std::wstring::npos);
    assert(CreateDirectoryW((package+L"LaunchCamera.exe").c_str(),nullptr)&&!LauncherStartup::CheckPackage(package,error));
    assert(RemoveDirectoryW((package+L"LaunchCamera.exe").c_str()));
    for(const auto* name:LauncherStartup::Required)if(std::wstring(name)!=L"LaunchCamera.exe")assert(DeleteFileW((package+name).c_str()));
    assert(RemoveDirectoryW(file));
    std::puts("Installed launcher path, Unicode/config encoding, missing EXE and unsupported digest checks passed; no game started.");
    return 0;
}
