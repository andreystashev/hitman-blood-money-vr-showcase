#include "launcher_connection.hpp"
#include <cassert>
#include <cstdio>

namespace {
std::wstring folder,launcher,vr,game,manifest,library;
void Write(const std::wstring& path,const std::string& bytes){
    const auto file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);assert(file!=INVALID_HANDLE_VALUE);
    DWORD count=0;assert(WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&count,nullptr)&&count==bytes.size());assert(CloseHandle(file));
}
std::string Read(const std::wstring& path){std::string bytes;std::wstring error;assert(LauncherConnection::Detail::Read(path,bytes,error));return bytes;}
std::string Utf8(const std::wstring& text){
    const int count=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);assert(count>0);
    std::string bytes(static_cast<std::size_t>(count),'\0');assert(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),bytes.data(),count,nullptr,nullptr));return bytes;
}
std::string Utf16(const std::wstring& text){std::string bytes="\xff\xfe";for(auto c:text){bytes+=char(c&255);bytes+=char((unsigned(c)>>8)&255);}return bytes;}
void Runtime(bool x64=true){
    IMAGE_DOS_HEADER dos{};dos.e_magic=IMAGE_DOS_SIGNATURE;dos.e_lfanew=128;
    IMAGE_NT_HEADERS64 nt{};nt.Signature=IMAGE_NT_SIGNATURE;nt.FileHeader.Machine=x64?IMAGE_FILE_MACHINE_AMD64:IMAGE_FILE_MACHINE_I386;
    nt.OptionalHeader.Magic=x64?IMAGE_NT_OPTIONAL_HDR64_MAGIC:IMAGE_NT_OPTIONAL_HDR32_MAGIC;
    std::string bytes(128+sizeof(nt),'\0');std::memcpy(bytes.data(),&dos,sizeof(dos));std::memcpy(bytes.data()+128,&nt,sizeof(nt));Write(library,bytes);
    Write(manifest,"{\"file_format_version\":\"1.0.0\",\"runtime\":{\"library_path\":\".\\\\runtime.dll\",\"name\":\"Fixture only; never loaded\"}}");
}
std::string Launcher(){return Utf8(L"; retain game launcher notes\r\n[Game]\r\nExe="+game+L"\r\n[Launcher]\r\nConnection=Auto\r\n[Foreign]\r\nKeepMe=27\r\n");}
const std::string VR="; retain rendering settings\r\n[VR]\r\nBackend=Auto\r\nOpenXRRuntimeJson=\r\nPanelWidthMm=2391\r\n[Foreign]\r\nFramePacing=0.81\r\n";
LauncherConnection::Mode locatedMode=LauncherConnection::Mode::Auto;
unsigned locatorCalls=0;
std::wstring LocateFixture(LauncherConnection::Mode mode){locatedMode=mode;++locatorCalls;return manifest;}
std::wstring LocateMissing(LauncherConnection::Mode mode){locatedMode=mode;++locatorCalls;return {};}
std::wstring LocateInvalid(LauncherConnection::Mode mode){locatedMode=mode;++locatorCalls;return game;}
FILETIME Modified(const std::wstring& path){WIN32_FILE_ATTRIBUTE_DATA data{};assert(GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data));return data.ftLastWriteTime;}
}
int main(){
    using namespace LauncherConnection;wchar_t temp[MAX_PATH]{},unique[MAX_PATH]{};assert(GetTempPathW(MAX_PATH,temp));
    assert(GetTempFileNameW(temp,L"lcn",0,unique)&&DeleteFileW(unique)&&CreateDirectoryW(unique,nullptr));folder=unique;
    launcher=folder+L"\\launcher.ini";vr=folder+L"\\vr.ini";game=folder+L"\\HitmanBloodMoney.exe";manifest=folder+L"\\runtime.json";library=folder+L"\\runtime.dll";
    Write(game,"A non-executable fixture, deliberately unsupported.");Runtime();std::wstring error,normalized;
    assert(NormalizeGame(folder,normalized,error)&&normalized==game);assert(NormalizeGame(L"  "+game+L"  ",normalized,error)&&normalized==game);
    assert(!NormalizeGame(L"HitmanBloodMoney.exe",normalized,error));assert(!NormalizeGame(L"\""+game+L"\"",normalized,error));
    assert(!NormalizeGame(folder+L"\\Missing.exe",normalized,error));
    for(const auto& profile:GameProfile::Profiles){const auto status=InspectDigest(profile.sha256);assert(status.supported&&status.kind==GameStatus::Kind::Supported&&!status.profile.empty()&&status.sha256.size()==64);}
    assert(!InspectDigest("bad-digest").supported);
    const auto unknown=InspectGame(game);assert(!unknown.supported&&unknown.kind==GameStatus::Kind::Unsupported&&unknown.sha256.size()==64&&!unknown.message.empty());
    assert(InspectGame(folder+L"\\missing\\HitmanBloodMoney.exe").kind==GameStatus::Kind::Missing);
    const auto gameLock=CreateFileW(game.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);assert(gameLock!=INVALID_HANDLE_VALUE);
    assert(InspectGame(game).kind==GameStatus::Kind::Unreadable);assert(CloseHandle(gameLock));
    assert(ValidateRuntime(manifest,error));
    Runtime(false);assert(!ValidateRuntime(manifest,error)&&!error.empty());Runtime();
    assert(!ValidateRuntime(L"runtime.json",error));assert(!ValidateRuntime(game,error));
    const auto validManifest=Read(manifest);
    for(const auto& invalid:{"{\"runtime\":{\"library_path\":\"missing.dll\"}}","{\"library_path\":\"runtime.dll\"}","{\"runtime\":{\"library_path\":false}}",
         "{\"runtime\":{\"library_path\":\"runtime.dll\",\"library_path\":\"other.dll\"}}","{\"runtime\":{\"library_path\":\"runtime.dll\"},}","{\"runtime\":{\"library_path\":\"runtime.dll\"}} trailing"}){
        Write(manifest,invalid);assert(!ValidateRuntime(manifest,error)&&!error.empty());}
    Write(manifest,validManifest);Write(library,"not a PE library");assert(!ValidateRuntime(manifest,error));Runtime();
    // A discovery fallback must honor the inherited per-process runtime without
    // changing the machine registry or launching/loading any fixture binary.
    wchar_t inherited[32768]{};const DWORD inheritedCount=GetEnvironmentVariableW(L"XR_RUNTIME_JSON",inherited,32768);
    assert(SetEnvironmentVariableW(L"XR_RUNTIME_JSON",manifest.c_str()));assert(DiscoverRuntime(Mode::OpenXR)==manifest);
    assert(SetEnvironmentVariableW(L"XR_RUNTIME_JSON",inheritedCount&&inheritedCount<32768?inherited:nullptr));
    Write(launcher,Launcher());Write(vr,VR);const auto mod=folder+L"\\mod.ini",hands=folder+L"\\hands.ini";
    const std::string modBytes="[Features]\nAutoReload=0\nRecoverThrownBlades=0\nCustomModifier=19\n",handsBytes="[Interaction]\nPhysicalPunches=0\nCustomThreshold=4.7\n";
    Write(mod,modBytes);Write(hands,handsBytes);
    Settings settings;assert(Load(folder,settings,error)&&settings.game==game&&settings.mode==Mode::Auto&&settings.runtimeJson.empty());
    const auto launcherBefore=Read(launcher),vrBefore=Read(vr);assert(UnchangedOnDisk(folder,settings,error));assert(Save(folder,settings,error));
    assert(Read(launcher)==launcherBefore&&Read(vr)==vrBefore);
    // The missing runtime key retains an inherited override. Rechecking an
    // already matching Auto or unpinned OpenXR backend must not add an empty
    // key, which would instead select the Windows runtime for the VR host.
    assert(SetEnvironmentVariableW(L"XR_RUNTIME_JSON",manifest.c_str()));
    for(const auto mode:{Mode::Auto,Mode::OpenXR}){
        auto launch=Launcher();const auto name=Utf8(Name(mode));launch.replace(launch.find("Connection=Auto"),15,"Connection="+name);
        const auto noPin="; inherited runtime remains selected\r\n[VR]\r\nBackend="+name+"\r\nPanelWidthMm=2391\r\n";
        Write(launcher,launch);Write(vr,noPin);assert(Load(folder,settings,error)&&settings.mode==mode&&settings.runtimeJson.empty());
        locatorCalls=0;assert(Save(folder,settings,error,LocateMissing)&&locatorCalls==0);
        assert(Read(launcher)==launch&&Read(vr)==noPin);
        settings.renderer=RendererIdentity::Kind::DXVK;assert(Save(folder,settings,error,LocateMissing));
        assert(Read(vr)==noPin&&Read(launcher).find("Renderer=DXVK")!=std::string::npos);
        wchar_t selected[MAX_PATH]{};assert(GetEnvironmentVariableW(L"XR_RUNTIME_JSON",selected,MAX_PATH)&&std::wstring(selected)==manifest);
    }
    const std::string noBackend="[VR]\r\nPanelWidthMm=2391\r\n";
    Write(launcher,Launcher());Write(vr,noBackend);assert(Load(folder,settings,error)&&settings.mode==Mode::Auto);
    assert(Save(folder,settings,error,LocateMissing)&&Read(launcher)==Launcher()&&Read(vr)==noBackend);
    assert(SetEnvironmentVariableW(L"XR_RUNTIME_JSON",inheritedCount&&inheritedCount<32768?inherited:nullptr));
    Write(launcher,Launcher());Write(vr,VR);assert(Load(folder,settings,error));
    assert(settings.renderer==RendererIdentity::Kind::Original);settings.renderer=RendererIdentity::Kind::DXVK;assert(Save(folder,settings,error));
    assert(Read(launcher).find("Renderer=DXVK")!=std::string::npos&&Read(vr)==vrBefore);
    assert(Load(folder,settings,error)&&settings.renderer==RendererIdentity::Kind::DXVK&&settings.originalRenderer==RendererIdentity::Kind::DXVK);
    settings.renderer=RendererIdentity::Kind::Original;assert(Save(folder,settings,error));assert(Load(folder,settings,error)&&settings.renderer==RendererIdentity::Kind::Original);
    settings.renderer=RendererIdentity::Kind::D3D9On12;assert(Save(folder,settings,error));
    assert(Load(folder,settings,error)&&settings.renderer==RendererIdentity::Kind::D3D9On12&&Read(launcher).find("Renderer=D3D9On12")!=std::string::npos);
    Write(launcher,Launcher());assert(Load(folder,settings,error));
    const auto otherFolder=folder+L"\\Other Game",otherGame=otherFolder+L"\\HitmanBloodMoney.exe";
    assert(CreateDirectoryW(otherFolder.c_str(),nullptr));Write(otherGame,"Another unsupported inert game fixture.");
    assert(NormalizeGame(otherFolder,normalized,error)&&normalized==otherGame);settings.game=otherFolder;
    assert(Save(folder,settings,error)&&Read(vr)==vrBefore);assert(Load(folder,settings,error)&&settings.game==otherGame);
    settings.game=game;assert(Save(folder,settings,error));assert(Load(folder,settings,error)&&settings.game==game);
    assert(DeleteFileW(otherGame.c_str())&&RemoveDirectoryW(otherFolder.c_str()));
    // Store an existing unsupported executable for repair/inspection, while the
    // existing launcher hash gate continues to reject it at actual startup.
    settings.mode=Mode::VDXR;settings.runtimeJson=manifest;assert(Save(folder,settings,error));
    const auto connectedLauncher=Read(launcher),connectedVR=Read(vr);
    assert(connectedLauncher.find("Connection=VDXR")!=std::string::npos&&connectedLauncher.find("KeepMe=27")!=std::string::npos);
    assert(connectedVR.find("Backend=OpenXR")!=std::string::npos&&connectedVR.find("OpenXRRuntimeJson="+Utf8(manifest))!=std::string::npos);
    assert(connectedVR.find("PanelWidthMm=2391")!=std::string::npos&&connectedVR.find("FramePacing=0.81")!=std::string::npos);
    assert(Read(mod)==modBytes&&Read(hands)==handsBytes);
    assert(!UnchangedOnDisk(folder,settings,error)&&!Save(folder,settings,error));assert(Load(folder,settings,error)&&settings.mode==Mode::VDXR&&settings.runtimeJson==manifest);
    settings.mode=Mode::Meta;assert(Save(folder,settings,error));assert(Read(vr).find("Backend=Meta\r\nOpenXRRuntimeJson=\r\n")!=std::string::npos);
    assert(Load(folder,settings,error)&&settings.mode==Mode::Meta&&settings.runtimeJson.empty());settings.mode=Mode::Auto;assert(Save(folder,settings,error));
    assert(Read(vr).find("Backend=Auto\r\nOpenXRRuntimeJson=\r\n")!=std::string::npos);
    // Updating the mod resets vr.ini but retains the launcher's selected
    // connection. An unchanged settings save must restore the actual backend
    // and runtime pin, rather than silently accepting those factory defaults.
    for(const auto mode:{Mode::SteamVR,Mode::VDXR}){
        Write(launcher,Launcher());Write(vr,VR);assert(Load(folder,settings,error));
        settings.mode=mode;settings.runtimeJson=manifest;assert(Save(folder,settings,error));
        const auto selectedLauncher=Read(launcher);
        Write(vr,VR);assert(Load(folder,settings,error)&&settings.mode==mode&&settings.runtimeJson.empty());
        assert(settings.mode==settings.originalMode&&settings.runtimeJson==settings.originalRuntimeJson);
        locatorCalls=0;assert(Save(folder,settings,error,LocateFixture)&&locatorCalls==1&&locatedMode==mode);
        assert(Read(launcher)==selectedLauncher);
        const auto restored=Read(vr);
        assert(restored.find("Backend=OpenXR\r\n")!=std::string::npos&&restored.find("OpenXRRuntimeJson="+Utf8(manifest))!=std::string::npos);
        assert(restored.find("PanelWidthMm=2391")!=std::string::npos&&restored.find("FramePacing=0.81")!=std::string::npos);
        assert(Read(mod)==modBytes&&Read(hands)==handsBytes);
        assert(Load(folder,settings,error)&&settings.mode==mode&&settings.runtimeJson==manifest);
        const auto launcherTime=Modified(launcher),vrTime=Modified(vr);
        locatorCalls=0;assert(Save(folder,settings,error,LocateMissing)&&locatorCalls==0);
        const auto launcherAfter=Modified(launcher),vrAfter=Modified(vr);
        assert(Read(launcher)==selectedLauncher&&Read(vr)==restored&&CompareFileTime(&launcherTime,&launcherAfter)==0&&CompareFileTime(&vrTime,&vrAfter)==0);
        // A runtime that cannot be found/validated must not replace either INI
        // with a fallback runtime or a partial connection change.
        Write(vr,VR);assert(Load(folder,settings,error));
        locatorCalls=0;assert(!Save(folder,settings,error,LocateMissing)&&!error.empty()&&locatorCalls==1&&locatedMode==mode);
        assert(Read(launcher)==selectedLauncher&&Read(vr)==VR);
        assert(!Save(folder,settings,error,nullptr)&&!error.empty()&&Read(launcher)==selectedLauncher&&Read(vr)==VR);
        locatorCalls=0;assert(!Save(folder,settings,error,LocateInvalid)&&!error.empty()&&locatorCalls==1&&locatedMode==mode);
        assert(Read(launcher)==selectedLauncher&&Read(vr)==VR&&Read(mod)==modBytes&&Read(hands)==handsBytes);
    }
    // A retained Meta/Auto choice must also override an incompatible restored
    // backend, without trying an OpenXR runtime locator.
    Write(launcher,Launcher());Write(vr,VR);assert(Load(folder,settings,error));settings.mode=Mode::Meta;assert(Save(folder,settings,error));
    Write(vr,VR);assert(Load(folder,settings,error)&&settings.mode==Mode::Meta);
    locatorCalls=0;assert(Save(folder,settings,error,LocateMissing)&&locatorCalls==0&&Read(vr).find("Backend=Meta\r\nOpenXRRuntimeJson=\r\n")!=std::string::npos);
    Write(launcher,Launcher());assert(Load(folder,settings,error)&&settings.mode==Mode::Auto);
    assert(Save(folder,settings,error,LocateMissing)&&Read(vr)==VR&&Read(mod)==modBytes&&Read(hands)==handsBytes);
    // File conflicts refuse the whole transaction before staging any changes.
    assert(Load(folder,settings,error));settings.mode=Mode::Meta;Write(vr,Read(vr)+"ExternalVR=5\r\n");const auto externalVR=Read(vr),unchangedLauncher=Read(launcher);
    assert(!UnchangedOnDisk(folder,settings,error)&&!Save(folder,settings,error));assert(Read(vr)==externalVR&&Read(launcher)==unchangedLauncher);
    // Wrong folder, absent game and invalid manifest cannot change any INI.
    assert(Load(folder,settings,error));assert(!Save(folder+L"\\other",settings,error));settings.game=folder+L"\\missing\\HitmanBloodMoney.exe";
    assert(!Save(folder,settings,error));settings.game=game;settings.mode=Mode::VDXR;settings.runtimeJson=game;assert(!Save(folder,settings,error));
    assert(Read(vr)==externalVR&&Read(launcher)==unchangedLauncher);
    // Encoding and unknown values survive connection changes byte for byte.
    const std::wstring unicodeLauncher=L"; \u043d\u0430\u0441\u0442\u0440\u043e\u0439\u043a\u0438 \u043f\u043e\u043b\u044c\u0437\u043e\u0432\u0430\u0442\u0435\u043b\u044f\r\n[Game]\r\nExe="+game+L"\r\n[Launcher]\r\nConnection=Auto\r\n";
    Write(launcher,Utf16(unicodeLauncher));Write(vr,"\xef\xbb\xbf"+VR);assert(Load(folder,settings,error));settings.mode=Mode::Meta;assert(Save(folder,settings,error));
    auto expected=unicodeLauncher;expected.replace(expected.find(L"Connection=Auto"),15,L"Connection=Meta");assert(Read(launcher)==Utf16(expected));
    auto expectedVR=VR;expectedVR.replace(expectedVR.find("Backend=Auto"),12,"Backend=Meta");assert(Read(vr)=="\xef\xbb\xbf"+expectedVR);
    // Allow reading the second INI but deny its replacement; first-file commit
    // must be rolled back after that real sharing violation.
    Write(launcher,Launcher());Write(vr,VR);assert(Load(folder,settings,error));settings.mode=Mode::Meta;
    const auto secondLock=CreateFileW(vr.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);assert(secondLock!=INVALID_HANDLE_VALUE);
    assert(!Save(folder,settings,error));assert(CloseHandle(secondLock));assert(Read(launcher)==Launcher()&&Read(vr)==VR);
    assert(SetFileAttributesW(vr.c_str(),FILE_ATTRIBUTE_READONLY));assert(!Save(folder,settings,error));assert(SetFileAttributesW(vr.c_str(),FILE_ATTRIBUTE_NORMAL));
    assert(Read(launcher)==Launcher()&&Read(vr)==VR);
    // Missing launcher.ini is repairable; missing vr.ini never resets rendering.
    assert(DeleteFileW(launcher.c_str()));assert(Load(folder,settings,error)&&settings.game==game);settings.mode=Mode::Meta;assert(Save(folder,settings,error));
    assert(Load(folder,settings,error)&&settings.mode==Mode::Meta&&settings.game==game);
    Write(vr,"[VR]\nBackend=Unknown\n");assert(!Load(folder,settings,error));Write(vr,"[VR]\nBackend=Auto\nBackend=Meta\n");assert(!Load(folder,settings,error));
    assert(DeleteFileW(vr.c_str()));assert(!Load(folder,settings,error));
    for(const auto& file:{launcher,game,manifest,library,mod,hands})assert(DeleteFileW(file.c_str()));
    WIN32_FIND_DATAW data{};const auto leftovers=FindFirstFileW((folder+L"\\*.connection-*").c_str(),&data);assert(leftovers==INVALID_HANDLE_VALUE);assert(RemoveDirectoryW(folder.c_str()));
    std::puts("Launcher connection: exact profile hashes, game path/status, x64 JSON/library checks, discovery, unchanged SteamVR/VDXR/Meta selection repair after factory reset, consistent byte-exact no-op, own-key Unicode persistence, stale snapshots and multi-file rollback PASS");
}
