#include "vr_backend.hpp"
#include <cassert>
#include <cstdio>
namespace {
void RuntimeParserTests() {
    using namespace VRBackend;
    std::wstring text;
    assert(DecodeRuntimeConfiguration({},text)&&text.empty());
    assert(!DecodeRuntimeConfiguration({0xc0,0xaf},text)); // Invalid UTF-8, never reinterpreted in the ANSI code page.
    assert(!DecodeRuntimeConfiguration({0xff,0xfe,0x5b},text)); // Truncated UTF-16 code unit.
    assert(!DecodeRuntimeConfiguration({0xff,0xfe,0x00,0xd8},text)); // Unpaired surrogate.
    assert(!DecodeRuntimeConfiguration({0xff,0xfe,0x00,0x00},text));
    assert(!DecodeRuntimeConfiguration({'[','V','R',']',0},text));
    const std::vector<unsigned char> bomUtf8={0xef,0xbb,0xbf,'[','V','R',']','\n',';','x'};
    assert(DecodeRuntimeConfiguration(bomUtf8,text)&&text==L"[VR]\n;x");
    assert(!ParseOpenXRRuntimeJson(L"[Other]\nOpenXRRuntimeJson=C:\\irrelevant.json\n[VR]\nBackend=Auto").specified);
    auto value=ParseOpenXRRuntimeJson(L"[ vR ]\r\n; comment\r\n openxrruntimejson = \"C:\\Custom \x0416\\runtime.json\" \r\n");
    assert(value.valid&&value.specified&&value.path==L"C:\\Custom \x0416\\runtime.json");
    value=ParseOpenXRRuntimeJson(L"[VR]\nOpenXRRuntimeJson=\n");assert(value.valid&&value.specified&&value.path.empty());
    assert(!ParseOpenXRRuntimeJson(L"[VR]\nOpenXRRuntimeJson=\nOpenXRRuntimeJson=other").valid);
    assert(!ParseOpenXRRuntimeJson(L"[VR]\nOpenXRRuntimeJson=\n[vr]\nOPENXRRUNTIMEJSON=other").valid);
    assert(!ParseOpenXRRuntimeJson(L"[VR\nOpenXRRuntimeJson=other").valid);
    assert(!ParseOpenXRRuntimeJson(L"[VR]\nOpenXRRuntimeJson").valid);
}
std::vector<std::wstring> EnvironmentEntries(const std::vector<wchar_t>& block) {
    assert(block.size()>=2&&block.back()==L'\0'&&block[block.size()-2]==L'\0');
    std::vector<std::wstring> entries;
    for(const wchar_t* cursor=block.data();*cursor;cursor+=std::wcslen(cursor)+1)entries.emplace_back(cursor);
    return entries;
}
void RuntimeSelectionTests(const wchar_t* folder,const std::wstring& ini) {
    using namespace VRBackend;
    auto choice=LoadOpenXRRuntimeJson(folder);
    assert(!choice.specified&&choice.valid&&choice.path.empty());
    // Win32 profile APIs preserve non-ASCII paths when the INI is UTF-16LE.
    const HANDLE config=CreateFileW(ini.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);assert(config!=INVALID_HANDLE_VALUE);
    const unsigned char bom[]={0xff,0xfe};DWORD saved=0;
    assert(WriteFile(config,bom,sizeof(bom),&saved,nullptr)&&saved==sizeof(bom));assert(CloseHandle(config));
    const wchar_t inherited[]=L"Path=C:\\Windows\0Xr_Runtime_Json=old.json\0=C:=C:\\old cwd\0OTHER=\x0416\0XR_RUNTIME_JSON=duplicate.json\0\0";
    const auto unchanged=EnvironmentEntries(BuildOpenXRHostEnvironment(inherited,choice));
    assert(unchanged.size()==5&&std::find(unchanged.begin(),unchanged.end(),L"Xr_Runtime_Json=old.json")!=unchanged.end());
    assert(WritePrivateProfileStringW(L"VR",L"OpenXRRuntimeJson",L"",ini.c_str()));
    choice=LoadOpenXRRuntimeJson(folder);assert(choice.specified&&choice.valid&&choice.path.empty());
    const auto system=EnvironmentEntries(BuildOpenXRHostEnvironment(inherited,choice));
    assert(system.size()==3&&system.front()==L"=C:=C:\\old cwd"&&
        std::find(system.begin(),system.end(),L"OTHER=\x0416")!=system.end()&&
        std::find(system.begin(),system.end(),L"Path=C:\\Windows")!=system.end());
    assert(EnvironmentEntries(BuildOpenXRHostEnvironment(nullptr,choice)).empty());
    const auto manifest=std::wstring(folder)+L"\\Custom \x0416 Runtime.JSON";
    const HANDLE file=CreateFileW(manifest.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);assert(file!=INVALID_HANDLE_VALUE);
    constexpr char json[]="{\"file_format_version\":\"1.0.0\",\"runtime\":{\"library_path\":\"fixture.dll\"}}";
    DWORD written=0;assert(WriteFile(file,json,sizeof(json)-1,&written,nullptr)&&written==sizeof(json)-1);assert(CloseHandle(file));
    // A hand-edited UTF-8 INI must also preserve a runtime path outside ASCII,
    // independently of the machine's Windows ANSI code page.
    const auto utf8Folder=std::wstring(folder)+L"\\utf8";assert(CreateDirectoryW(utf8Folder.c_str(),nullptr));
    const auto utf8Ini=utf8Folder+L"\\vr.ini";
    const auto utf8Text=MetaRuntime::Utf8(L"[VR]\nOpenXRRuntimeJson="+manifest+L"\n");
    const HANDLE utf8File=CreateFileW(utf8Ini.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);assert(utf8File!=INVALID_HANDLE_VALUE);
    assert(WriteFile(utf8File,utf8Text.data(),static_cast<DWORD>(utf8Text.size()),&written,nullptr)&&written==utf8Text.size());assert(CloseHandle(utf8File));
    choice=LoadOpenXRRuntimeJson(utf8Folder.c_str());assert(choice.valid&&choice.specified&&choice.path==manifest);
    assert(DeleteFileW(utf8Ini.c_str())&&RemoveDirectoryW(utf8Folder.c_str()));
    assert(WritePrivateProfileStringW(L"VR",L"OpenXRRuntimeJson",manifest.c_str(),ini.c_str()));
    choice=LoadOpenXRRuntimeJson(folder);assert(choice.specified&&choice.valid&&choice.path==manifest&&choice.error.empty());
    const auto priorOverride=MetaRuntime::Environment(L"XR_RUNTIME_JSON");
    assert(SetEnvironmentVariableW(L"XR_RUNTIME_JSON",L"Z:\\missing-inherited.json"));
    assert(OpenXRConfigured(folder)); // A saved choice must win over Steam's inherited environment.
    const auto custom=EnvironmentEntries(BuildOpenXRHostEnvironment(inherited,choice));
    assert(custom.size()==4&&std::find(custom.begin(),custom.end(),L"XR_RUNTIME_JSON="+manifest)!=custom.end());
    assert(MetaRuntime::Environment(L"XR_RUNTIME_JSON")==L"Z:\\missing-inherited.json"); // No process-wide mutation.
    assert(DeleteFileW(manifest.c_str()));
    choice=LoadOpenXRRuntimeJson(folder);assert(choice.specified&&!choice.valid&&choice.errorCode&&!choice.error.empty());
    assert(!OpenXRConfigured(folder)&&BuildOpenXRHostEnvironment(inherited,choice).empty());
    assert(WritePrivateProfileStringW(L"VR",L"OpenXRRuntimeJson",L"relative-runtime.json",ini.c_str()));
    choice=LoadOpenXRRuntimeJson(folder);assert(!choice.valid&&choice.errorCode==ERROR_BAD_PATHNAME);
    assert(WritePrivateProfileStringW(L"VR",L"OpenXRRuntimeJson",(std::wstring(folder)+L"\\runtime.exe").c_str(),ini.c_str()));
    choice=LoadOpenXRRuntimeJson(folder);assert(!choice.valid&&choice.errorCode==ERROR_INVALID_DATA);
    const auto directory=std::wstring(folder)+L"\\folder.json";assert(CreateDirectoryW(directory.c_str(),nullptr));
    assert(WritePrivateProfileStringW(L"VR",L"OpenXRRuntimeJson",directory.c_str(),ini.c_str()));
    choice=LoadOpenXRRuntimeJson(folder);assert(!choice.valid&&choice.errorCode==ERROR_DIRECTORY);
    assert(RemoveDirectoryW(directory.c_str()));
    assert(WritePrivateProfileStringW(L"VR",L"OpenXRRuntimeJson",nullptr,ini.c_str()));
    assert(!LoadOpenXRRuntimeJson(folder).specified&&!OpenXRConfigured(folder)); // Missing key retains old env behavior.
    assert(SetEnvironmentVariableW(L"XR_RUNTIME_JSON",priorOverride.empty()?nullptr:priorOverride.c_str()));
}
}
int main(){
    using namespace VRBackend;
    RuntimeParserTests();
    assert(Parse(nullptr)==Kind::Auto&&Parse(L"auto")==Kind::Auto);
    assert(Parse(L"META")==Kind::Meta&&Parse(L"OpenXR")==Kind::OpenXR);
    assert(Parse(L"")==Kind::Invalid&&Parse(L"SteamVR")==Kind::Invalid&&Parse(L"garbage")==Kind::Invalid);
    // A connected Quest wins even when SteamVR is the registered XR runtime.
    assert(AutoChoice(true,true,true,false)==Kind::Meta);
    assert(AutoChoice(true,true,true,true)==Kind::Meta);
    assert(AutoChoice(true,false,true,false)==Kind::Auto);
    assert(AutoChoice(true,false,true,true)==Kind::OpenXR);
    assert(AutoChoice(true,false,false,true)==Kind::Meta);
    assert(AutoChoice(false,false,true,false)==Kind::OpenXR);
    assert(AutoChoice(false,false,false,false)==Kind::OpenXR);
    wchar_t temp[MAX_PATH]{},file[MAX_PATH]{};assert(GetTempPathW(MAX_PATH,temp));
    assert(GetTempFileNameW(temp,L"vbr",0,file));assert(DeleteFileW(file));assert(CreateDirectoryW(file,nullptr));
    const std::wstring ini=std::wstring(file)+L"\\vr.ini";
    RuntimeSelectionTests(file,ini);
    assert(Load(file)==Kind::Auto); // Existing packages need no destructive INI migration.
    assert(AllowFallback(file,Kind::Auto)&&!AllowFallback(file,Kind::Meta)&&!AllowFallback(file,Kind::OpenXR));
    assert(WritePrivateProfileStringW(L"VR",L"AllowBackendFallback",L"1",ini.c_str()));
    assert(AllowFallback(file,Kind::Auto));
    assert(!AllowFallback(file,Kind::Meta)&&!AllowFallback(file,Kind::OpenXR));
    assert(!AllowFallback(file,Kind::Invalid));
    assert(WritePrivateProfileStringW(L"VR",L"AllowBackendFallback",L"0",ini.c_str()));
    assert(!AllowFallback(file,Kind::Auto)&&!AllowFallback(file,Kind::Meta)&&!AllowFallback(file,Kind::OpenXR));
    assert(WritePrivateProfileStringW(L"VR",L"Backend",L"OpenXR",ini.c_str()));
    assert(Load(file)==Kind::OpenXR);
    assert(WritePrivateProfileStringW(L"VR",L"Backend",L"Meta",ini.c_str()));assert(Load(file)==Kind::Meta);
    assert(WritePrivateProfileStringW(L"VR",L"Backend",L"Typo",ini.c_str()));assert(Load(file)==Kind::Invalid);
    assert(DeleteFileW(ini.c_str())&&RemoveDirectoryW(file));
    StartupSample sample{};sample.backend=Kind::Meta;sample.metaError=-90001;
    assert(!StartupReady(sample));
    sample.freshPose=true;assert(!StartupReady(sample));
    sample.hostReady=true;assert(!StartupReady(sample));
    sample.submitted=true;assert(!StartupReady(sample));
    sample.hostVisible=true;assert(StartupReady(sample));
    sample.hostError=-90001;assert(!StartupReady(sample));
    sample={};sample.backend=Kind::Meta;sample.metaError=-90001;
    FallbackPolicy missing(true,100);
    assert(missing.Observe(100,sample,true)==Failure::None);
    assert(missing.Observe(5099,sample,true)==Failure::None);
    assert(missing.Observe(5100,sample,true)==Failure::RuntimeUnavailable&&missing.Used());
    sample.backend=Kind::OpenXR;
    assert(missing.Observe(10000,sample,true)==Failure::None); // No ping-pong or second attempt.
    sample.backend=Kind::Meta;
    assert(missing.Observe(20000,sample,true)==Failure::None);
    FallbackPolicy pinned(false,100);
    assert(pinned.Observe(100,sample,true)==Failure::None&&pinned.Observe(20000,sample,true)==Failure::None&&!pinned.Used());
    FallbackPolicy noRuntime(true,100);
    assert(noRuntime.Observe(100,sample,false)==Failure::None&&noRuntime.Observe(20000,sample,false)==Failure::None);
    // A brief failure must recover without consuming the one fallback.
    FallbackPolicy transient(true,100);sample.metaError=-3003;
    assert(transient.Observe(6000,sample,true)==Failure::None);
    sample.metaError=0;sample.metaConnected=sample.metaPresent=sample.freshPose=true;
    assert(transient.Observe(7000,sample,true)==Failure::None&&!transient.Used());
    sample.freshPose=false;sample.metaPresent=false;sample.metaError=-1007;
    assert(transient.Observe(9000,sample,true)==Failure::None&&transient.Observe(30000,sample,true)==Failure::None);
    // Cable/display loss after working tracking waits for reconnection.
    sample.metaConnected=false;sample.metaError=-1002;sample.hostError=-6000;
    assert(transient.Observe(31000,sample,true)==Failure::None&&transient.Observe(40000,sample,true)==Failure::None);
    // A real persistent compositor error still switches the whole rig.
    sample.hostError=-90005;
    assert(transient.Observe(41000,sample,true)==Failure::None);
    assert(transient.Observe(42499,sample,true)==Failure::None);
    assert(transient.Observe(42500,sample,true)==Failure::HostFailed);
    FallbackPolicy unmounted(true,100);sample={};sample.backend=Kind::Meta;sample.metaPresent=sample.metaConnected=true;
    assert(unmounted.Observe(100,sample,true)==Failure::None&&unmounted.Observe(30000,sample,true)==Failure::None);
    FallbackPolicy absent(true,100);sample.metaPresent=false;
    assert(absent.Observe(5100,sample,true)==Failure::None);
    assert(absent.Observe(6600,sample,true)==Failure::HeadsetNotFound);
    // DWORD wrap does not turn the grace interval into an immediate switch.
    FallbackPolicy wrap(true,0xfffff000u);sample.metaConnected=false;sample.metaError=-90001;
    assert(wrap.Observe(0xfffff100u,sample,true)==Failure::None);
    assert(wrap.Observe(0x00000400u,sample,true)==Failure::RuntimeUnavailable);
    std::puts("Runtime backend configuration and connected-Meta/active-OpenXR selection PASS");
}
