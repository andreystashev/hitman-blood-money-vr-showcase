#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "runtime_paths.hpp"
#include <shellapi.h>
#include <tlhelp32.h>
#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>
#include "profile.hpp"
#include "installed_launch_plan.hpp"
#include "launcher_settings_ui.hpp"
#include "launcher_startup.hpp"

namespace InstalledLaunch {
bool RegularFile(const std::wstring& path) {
    const DWORD attributes=GetFileAttributesW(path.c_str());
    return attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&FILE_ATTRIBUTE_DIRECTORY);
}
std::wstring FullPath(const std::wstring& path) {
    wchar_t full[32768]{};
    const DWORD count=GetFullPathNameW(path.c_str(),32768,full,nullptr);
    return count&&count<32768?full:L"";
}
std::wstring Folder() {
    wchar_t executable[32768]{};
    const DWORD count=GetModuleFileNameW(nullptr,executable,32768);
    if(!count||count>=32768)return {};
    const std::wstring path(executable,count);
    const auto separator=path.find_last_of(L"\\/");
    return separator==std::wstring::npos?L"":path.substr(0,separator+1);
}
// Installer/uninstaller preflight: do not replace a module that is loaded from
// this installation. A game or helper from another mod directory is allowed.
// Current PID is excluded because uninstallation invokes this helper in place.
int CheckInstallPath(const std::wstring& requested) {
    if(!AbsolutePath(requested))return 5;
    const auto directory=FullPath(requested);
    if(directory.empty())return 5;
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(snapshot==INVALID_HANDLE_VALUE)return 5;
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);int result=0;
    if(!Process32FirstW(snapshot,&entry)){CloseHandle(snapshot);return 5;}
    do {
        if(entry.th32ProcessID==GetCurrentProcessId())continue;
        const bool game=Equal(entry.szExeFile,L"HitmanBloodMoney.exe");
        bool helper=false;
        for(const wchar_t* name:{L"MetaVRHost.exe",L"OpenXRVRHost.exe",L"HandsRelay.exe",L"MetaTouchTracking.exe",L"TouchInput.exe",L"BloodMoneyVR.exe"})
            helper=helper||Equal(entry.szExeFile,name);
        if(!game&&!helper)continue;
        const HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,entry.th32ProcessID);
        if(!process){if(GetLastError()!=ERROR_INVALID_PARAMETER)result=5;continue;}
        wchar_t image[32768]{};DWORD length=32768;
        if(!QueryFullProcessImageNameW(process,0,image,&length)) {
            if(WaitForSingleObject(process,0)!=WAIT_OBJECT_0)result=5;
            CloseHandle(process);continue;
        }
        const auto processPath=FullPath(image);
        if(processPath.empty()){CloseHandle(process);result=5;continue;}
        if(UnderDirectory(processPath,directory)){CloseHandle(process);result=4;break;}
        if(game) {
            HANDLE modules=INVALID_HANDLE_VALUE;
            for(int attempt=0;attempt<8;++attempt){modules=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,entry.th32ProcessID);
                if(modules!=INVALID_HANDLE_VALUE||GetLastError()!=ERROR_BAD_LENGTH)break;Sleep(1);}
            if(modules==INVALID_HANDLE_VALUE) {
                if(WaitForSingleObject(process,0)!=WAIT_OBJECT_0)result=5;
            }else{
                MODULEENTRY32W module{};module.dwSize=sizeof(module);
                if(!Module32FirstW(modules,&module)){if(WaitForSingleObject(process,0)!=WAIT_OBJECT_0)result=5;}
                else {
                    do {const auto modulePath=FullPath(module.szExePath);
                        if(modulePath.empty()){result=5;continue;}
                        if(UnderDirectory(modulePath,directory)){result=4;break;}
                    }while(Module32NextW(modules,&module));
                    if(result!=4&&GetLastError()!=ERROR_NO_MORE_FILES&&WaitForSingleObject(process,0)!=WAIT_OBJECT_0)result=5;
                }
                CloseHandle(modules);
            }
        }
        CloseHandle(process);
        if(result==4)break;
    }while(Process32NextW(snapshot,&entry));
    if(result!=4&&GetLastError()!=ERROR_NO_MORE_FILES)result=5;
    CloseHandle(snapshot);return result;
}
bool ReadBytes(const std::wstring& path,std::vector<unsigned char>& bytes) {
    const HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    LARGE_INTEGER size{};
    bool ok=GetFileSizeEx(file,&size)&&size.QuadPart>=0&&size.QuadPart<=65536;
    if(ok){bytes.resize(static_cast<size_t>(size.QuadPart));DWORD read=0;
        ok=ReadFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&read,nullptr)&&read==bytes.size();}
    CloseHandle(file);return ok;
}
bool DecodeConfiguration(const std::vector<unsigned char>& bytes,std::wstring& text) {
    text.clear();
    if(bytes.size()>=2&&bytes[0]==0xFF&&bytes[1]==0xFE) {
        if(bytes.size()%2)return false;
        for(size_t offset=2;offset<bytes.size();offset+=2)text+=static_cast<wchar_t>(bytes[offset]|(bytes[offset+1]<<8));
        return true;
    }
    const size_t offset=bytes.size()>=3&&bytes[0]==0xEF&&bytes[1]==0xBB&&bytes[2]==0xBF?3:0;
    if(bytes.size()==offset)return true;
    const auto begin=reinterpret_cast<const char*>(bytes.data()+offset);
    const auto count=static_cast<int>(bytes.size()-offset);
    const int length=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,begin,count,nullptr,0);
    if(length<=0)return false;
    text.resize(static_cast<size_t>(length));
    return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,begin,count,&text[0],length)==length;
}
bool ResolveGame(const std::wstring& folder,std::wstring& game,std::wstring& error) {
    const auto configuration=folder+L"launcher.ini";
    if(GetFileAttributesW(configuration.c_str())!=INVALID_FILE_ATTRIBUTES) {
        std::vector<unsigned char> bytes;std::wstring text;
        if(!ReadBytes(configuration,bytes)||!DecodeConfiguration(bytes,text)) {
            error=L"Cannot read launcher.ini. Use UTF-8 or UTF-16LE text, or run the installer again.";return false;
        }
        const auto parsed=ParseConfiguration(text);
        if(!parsed.error.empty()){error=parsed.error;return false;}
        game=FullPath(parsed.game);
    }else{
        const auto parent=FullPath(folder+L"..\\HitmanBloodMoney.exe");
        game=RegularFile(parent)?parent:FullPath(folder+L"HitmanBloodMoney.exe");
    }
    if(!GamePath(game)) {error=L"Cannot resolve an absolute game EXE path. Run the installer again.";return false;}
    return true;
}
int Validate(const std::wstring& folder,const std::wstring& game,std::wstring& error) {
    if(!RegularFile(game)){error=L"The game executable was not found:\n"+game+L"\n\nRun the installer again and select the folder containing HitmanBloodMoney.exe.";return 4;}
    char digest[65]{};
    if(!HashFile(game.c_str(),digest)){error=L"Cannot read the game executable:\n"+game;return 4;}
    if(!GameProfile::SupportedHash(digest)) {
        std::wstring hash;for(const char* c=digest;*c;++c)hash+=static_cast<wchar_t>(*c);
        error=L"This game executable is not supported by this mod version. No game was started or modified.\n\nSHA-256: "+hash+L"\n\nInstall the supported Steam release or check the mod compatibility notes.";return 5;
    }
    if(!LauncherStartup::CheckPackage(folder,error))return 6;
    return 0;
}
void Log(HANDLE& file,const std::wstring& text) {
    const int size=WideCharToMultiByte(CP_UTF8,0,text.c_str(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);
    if(size<=0||!RuntimePaths::Maintain(file))return;
    std::string bytes(static_cast<size_t>(size),'\0');
    WideCharToMultiByte(CP_UTF8,0,text.c_str(),static_cast<int>(text.size()),&bytes[0],size,nullptr,nullptr);
    DWORD written=0;WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr);FlushFileBuffers(file);
}
void DrainLog(HANDLE pipe,HANDLE& log,std::string* output=nullptr){
    // Startup output is a pipe, not an inherited disk handle: the desktop
    // launcher retains control of rotation even while its child is running.
    char bytes[4096];DWORD available=0;
    for(unsigned chunk=0;chunk<64&&PeekNamedPipe(pipe,nullptr,0,nullptr,&available,nullptr)&&available;++chunk){
        DWORD read=0,written=0;
        if(!ReadFile(pipe,bytes,std::min<DWORD>(sizeof(bytes),available),&read,nullptr)||!read)break;
        if(output){output->append(bytes,read);if(output->size()>32768)output->erase(0,output->size()-32768);}
        if(RuntimePaths::Maintain(log))WriteFile(log,bytes,read,&written,nullptr);
    }
}
std::wstring SystemError(DWORD code) {
    wchar_t* message=nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER|FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,code,0,reinterpret_cast<wchar_t*>(&message),0,nullptr);
    std::wstring text=message?message:L"Unknown Windows error";
    if(message)LocalFree(message);
    return text+L" ("+std::to_wstring(code)+L")";
}
std::wstring StartupOutputTail(const std::string& output,std::size_t limit=1500) {
    if(output.empty()||!limit)return {};
    auto begin=output.size()>limit?output.size()-limit:0;
    // Pipe chunks and the bounded tail can split a UTF-8 code point. Start
    // the displayed current-run excerpt at a complete character.
    while(begin<output.size()&&(static_cast<unsigned char>(output[begin])&0xC0)==0x80)++begin;
    if(begin==output.size())return {};
    const auto* bytes=output.data()+begin;const auto size=static_cast<int>(output.size()-begin);
    std::wstring text;
    const int count=MultiByteToWideChar(CP_UTF8,0,bytes,size,nullptr,0);
    if(count>0){text.resize(static_cast<size_t>(count));MultiByteToWideChar(CP_UTF8,0,bytes,size,&text[0],count);}
    return text;
}
std::wstring FailureDialog(const std::wstring& error,const std::string& startupOutput,const std::wstring& logPath) {
    // The append-only log contains earlier launches. Their successes/errors
    // belong in the full diagnostic file, never in this launch's error box.
    return error+L"\n\n"+StartupOutputTail(startupOutput)+L"\n\nFull log: "+logPath;
}
LRESULT CALLBACK StatusProcedure(HWND window,UINT message,WPARAM wparam,LPARAM lparam) {
    // Closing this progress notice hides it; it never terminates the game or
    // interrupts a DLL load already in progress in the existing launchers.
    if(message==WM_CLOSE){ShowWindow(window,SW_HIDE);return 0;}
    return DefWindowProcW(window,message,wparam,lparam);
}
const wchar_t* StatusText(bool checking){
    return checking?
        L"Starting SteamVR...\r\n\r\nConnect Steam Link to this PC and put on the headset.\r\nWaiting for the VR connection before starting the game.":
        L"Starting Blood Money VR...\r\n\r\nWaiting for the game and headset output.\r\nRespond to any Steam prompt on the PC.";
}
void PumpMessages(){
    MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
}
HWND StatusWindow(HINSTANCE instance,bool checking=false) {
    WNDCLASSW type{};type.lpfnWndProc=StatusProcedure;type.hInstance=instance;
    type.lpszClassName=L"BloodMoneyVRLaunchStatus";type.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    type.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
    RegisterClassW(&type);
    constexpr int width=470,height=155;
    const HWND window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,type.lpszClassName,L"Blood Money VR",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU,
        (GetSystemMetrics(SM_CXSCREEN)-width)/2,(GetSystemMetrics(SM_CYSCREEN)-height)/2,width,height,
        nullptr,nullptr,instance,nullptr);
    if(window){const HWND label=CreateWindowW(L"STATIC",StatusText(checking),
        WS_CHILD|WS_VISIBLE,18,16,width-36,height-48,window,reinterpret_cast<HMENU>(1),instance,nullptr);
        SendMessageW(label,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);
        ShowWindow(window,SW_SHOWNOACTIVATE);UpdateWindow(window);}
    return window;
}
bool PrepareConnection(const std::wstring& folder,LauncherConnection::Settings& settings,std::wstring& error,
    LauncherConnection::RuntimeLocator locate=LauncherConnection::DiscoverRuntime) {
    // Updates replace vr.ini but keep the selected connection in launcher.ini.
    // Reapply that selection before the Steam-launched game loads any DLLs;
    // the game's process cannot reliably inherit this launcher's environment.
    return LauncherConnection::Load(folder,settings,error)&&
        LauncherConnection::Save(folder,settings,error,locate)&&
        LauncherConnection::Load(folder,settings,error);
}
// Both the settings button and the play shortcut enter this gate. A failed
// headset check must never reach the callback which starts the game launcher.
template<class Check,class Start>
bool StartWhenConnected(LauncherConnection::Mode mode,Check check,Start start){
    return (mode!=LauncherConnection::Mode::SteamVR||check())&&start();
}
void ProbeOutput(const std::wstring& message){
    const int size=WideCharToMultiByte(CP_UTF8,0,message.data(),static_cast<int>(message.size()),nullptr,0,nullptr,nullptr);
    if(size<=0)return;std::string bytes(static_cast<size_t>(size),'\0');
    WideCharToMultiByte(CP_UTF8,0,message.data(),static_cast<int>(message.size()),bytes.data(),size,nullptr,nullptr);
    DWORD written=0;WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr);
}
int Run(HINSTANCE instance,int argc,wchar_t** argv) {
    if(argc==2&&Equal(argv[1],L"--self-test"))return SelfTest()?0:1;
    if(argc==3&&Equal(argv[1],L"--check-install-path"))return CheckInstallPath(argv[2]);
    if(argc==2&&Equal(argv[1],L"--check-steamvr")){
        const auto folder=Folder();if(folder.empty())return 3;
        const auto checked=LauncherVRCheck::CheckSteamVR(folder);
        ProbeOutput(LauncherVRCheck::Message(checked)+L"\r\n");
        return static_cast<int>(LauncherVRCheck::ExitCode(checked));
    }
    if(argc==2&&(Equal(argv[1],L"--settings")||Equal(argv[1],L"--ui-smoke"))) {
        const auto folder=Folder();
        return folder.empty()?3:LauncherSettings::ShowEditor(instance,folder,Equal(argv[1],L"--ui-smoke"));
    }
    const bool validateOnly=argc==2&&Equal(argv[1],L"--validate");
    if(argc!=1&&!validateOnly){MessageBoxW(nullptr,L"Usage: BloodMoneyVR.exe [--settings | --validate | --self-test | --check-install-path <directory> | --check-steamvr]",L"Blood Money VR",MB_OK|MB_ICONINFORMATION);return 2;}
    const auto folder=Folder();
    if(folder.empty()){if(!validateOnly)MessageBoxW(nullptr,L"Cannot locate the VR mod folder.",L"Blood Money VR",MB_OK|MB_ICONERROR);return 3;}
    auto logPath=RuntimePaths::File(folder,L"launch-vr.log");
    SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};
    HANDLE log=RuntimePaths::OpenLogHandle(logPath);
    if(log==INVALID_HANDLE_VALUE){if(!validateOnly)MessageBoxW(nullptr,(L"Cannot write the launch log:\n"+logPath+L"\n\nInstall the mod in a writable folder, separate from the game.").c_str(),L"Blood Money VR",MB_OK|MB_ICONERROR);return 3;}
    std::wstring game,error;int result=0;
    if(!ResolveGame(folder,game,error))result=3;
    if(!result)result=Validate(folder,game,error);
    if(!result&&!validateOnly)if(const auto pid=LauncherStartup::RunningGame()){
        result=8;error=LauncherStartup::RunningMessage(pid);
    }
    LauncherConnection::Settings connection;
    if(!result&&!validateOnly&&!PrepareConnection(folder,connection,error))result=3;
    Log(log,L"Blood Money VR desktop launcher\r\nGame: "+game+L"\r\n");
    if(result){Log(log,error+L"\r\n");CloseHandle(log);if(!validateOnly)MessageBoxW(nullptr,(error+L"\n\nLog: "+logPath).c_str(),L"Blood Money VR",MB_OK|MB_ICONERROR);return result;}
    if(validateOnly){Log(log,L"Validation passed. No game started.\r\n");CloseHandle(log);return 0;}
    Log(log,std::wstring(L"Connection: ")+LauncherConnection::Name(connection.mode)+L"\r\n");
    if(!connection.runtimeJson.empty())Log(log,L"OpenXR runtime: "+connection.runtimeJson+L"\r\n");
    const HANDLE input=CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,0,nullptr);
    if(input==INVALID_HANDLE_VALUE){Log(log,L"Cannot open the launcher input stream.\r\n");CloseHandle(log);MessageBoxW(nullptr,L"Cannot create the game launcher input stream.",L"Blood Money VR",MB_OK|MB_ICONERROR);return 7;}
    HANDLE outputRead=nullptr,outputWrite=nullptr;
    if(!CreatePipe(&outputRead,&outputWrite,&security,0)||!SetHandleInformation(outputRead,HANDLE_FLAG_INHERIT,0)){
        Log(log,L"Cannot create the launcher output stream.\r\n");if(outputRead)CloseHandle(outputRead);if(outputWrite)CloseHandle(outputWrite);CloseHandle(input);CloseHandle(log);return 7;
    }
    STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW;
    startup.wShowWindow=SW_HIDE;startup.hStdOutput=outputWrite;startup.hStdError=outputWrite;startup.hStdInput=input;
    PROCESS_INFORMATION process{};const auto launcher=folder+L"LaunchVR.exe";
    auto command=Command(launcher,game);
    DWORD connectionCode=0,launchError=0;
    HWND status=nullptr;
    const bool created=StartWhenConnected(connection.mode,[&]{
        for(;;){
            if(!status)status=StatusWindow(instance,true);
            Log(log,L"Preparing SteamVR connection; starting SteamVR if needed, before the game.\r\n");
            const auto checked=LauncherVRStart::PrepareSteamVR(folder,20000,PumpMessages);
            if(checked.Ready()){connectionCode=0;Log(log,L"SteamVR connection READY: active headset and compositor verified before game launch.\r\n");return true;}
            error=LauncherVRCheck::Message(checked);connectionCode=LauncherVRCheck::ExitCode(checked);
            Log(log,L"SteamVR connection NOT READY; no game started.\r\n"+error+L"\r\n");
            if(status){DestroyWindow(status);status=nullptr;}
            const auto prompt=error+L"\n\nConnect the headset, then choose Retry. The game has not been started.";
            if(MessageBoxW(nullptr,prompt.c_str(),L"Blood Money VR",MB_RETRYCANCEL|MB_ICONINFORMATION)!=IDRETRY)return false;
        }
    },[&]{
        // Create/update the notice before the game exists. It must never
        // activate over a fullscreen game after Meta/VDXR startup.
        if(!status)status=StatusWindow(instance);
        else SetDlgItemTextW(status,1,StatusText(false));
        const bool started=CreateProcessW(launcher.c_str(),&command[0],nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,folder.c_str(),&startup,&process)!=FALSE;
        if(!started)launchError=GetLastError();return started;
    });
    if(!created) {
        if(status){DestroyWindow(status);status=nullptr;}
        if(connectionCode){CloseHandle(input);CloseHandle(outputRead);CloseHandle(outputWrite);CloseHandle(log);return static_cast<int>(connectionCode);}
        const DWORD code=launchError?launchError:ERROR_GEN_FAILURE;error=L"Cannot start LaunchVR.exe:\n"+SystemError(code);
        if(LauncherStartup::SecurityError(code))error+=L"\n\n"+LauncherStartup::FailureMessage(code,{});
        Log(log,error+L"\r\n");CloseHandle(input);CloseHandle(outputRead);CloseHandle(outputWrite);CloseHandle(log);
        MessageBoxW(nullptr,(error+L"\n\nLog: "+logPath).c_str(),L"Blood Money VR",MB_OK|MB_ICONERROR);return 7;
    }
    CloseHandle(process.hThread);CloseHandle(input);CloseHandle(outputWrite);
    std::string startupOutput;
    while(true) {
        DrainLog(outputRead,log,&startupOutput);
        const DWORD waiting=MsgWaitForMultipleObjects(1,&process.hProcess,FALSE,100,QS_ALLINPUT);
        if(waiting==WAIT_OBJECT_0)break;
        if(waiting==WAIT_TIMEOUT)continue;
        if(waiting!=WAIT_OBJECT_0+1){error=L"Cannot wait for the VR launcher:\n"+SystemError(GetLastError());result=7;break;}
        PumpMessages();
    }
    DrainLog(outputRead,log,&startupOutput);CloseHandle(outputRead);
    if(status)DestroyWindow(status);
    DWORD exitCode=0;
    if(!result&&!GetExitCodeProcess(process.hProcess,&exitCode)){error=L"Cannot read the VR launcher result.";result=7;}
    CloseHandle(process.hProcess);
    if(!result&&exitCode){result=static_cast<int>(exitCode);error=LauncherStartup::FailureMessage(exitCode,startupOutput);}
    if(!result)Log(log,L"\r\nVR launcher completed successfully.\r\n");
    else Log(log,L"\r\n"+error+L"\r\n");
    CloseHandle(log);
    if(result)MessageBoxW(nullptr,FailureDialog(error,startupOutput,logPath).c_str(),L"Blood Money VR",MB_OK|(result==19?MB_ICONINFORMATION:MB_ICONERROR));
    return result;
}
} // namespace InstalledLaunch

#ifndef INSTALLED_LAUNCHER_TEST
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,wchar_t*,int) {
    int argc=0;wchar_t** argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv)return 2;
    const int result=InstalledLaunch::Run(instance,argc,argv);LocalFree(argv);return result;
}
#endif
