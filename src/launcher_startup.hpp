#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <string>
#include <vector>

namespace LauncherStartup {
inline constexpr const wchar_t* Required[]{L"LaunchVR.exe",L"LaunchCamera.exe",L"BloodMoneyCamera.dll",
    L"BloodMoneyHands.dll",L"BloodMoneyReload.dll",L"openvr_api.dll",L"HandsRelay.exe",
    L"BloodMoneyHandsRelay64.dll",L"MetaTouchTracking.exe",L"TouchInput.exe",L"camera.ini",L"hands.ini",L"reload.ini"};
inline std::wstring SecurityHelp(){
    return L"The mod loads its camera and controller DLLs into the game process; antivirus software can block a launcher or DLL. A detection is not automatically a false positive.\n\nCheck Windows Security > Virus & threat protection > Protection history (or your antivirus history) for the exact file. Verify the download source and release SHA-256 before deciding what to do. The launcher does not change antivirus settings.";
}
inline std::vector<std::wstring> Missing(const std::wstring& folder){
    std::vector<std::wstring> missing;
    for(const auto* name:Required){
        const auto attributes=GetFileAttributesW((folder+name).c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_DIRECTORY))missing.emplace_back(name);
    }return missing;
}
inline std::wstring MissingMessage(const std::wstring& folder,const std::vector<std::wstring>& missing){
    if(missing.empty())return {};
    std::wstring text=L"The mod package is incomplete. Missing components:";
    bool binary=false;
    for(const auto& name:missing){text+=L"\n"+name;const auto dot=name.find_last_of(L'.');
        binary|=dot!=std::wstring::npos&&(name.substr(dot)==L".exe"||name.substr(dot)==L".dll");}
    text+=L"\n\nMod folder: "+folder;
    if(binary)text+=L"\n\n"+SecurityHelp();
    text+=L"\n\nAfter checking the cause, extract or reinstall the complete mod package. Copying only the shortcut is not sufficient.";
    return text;
}
inline bool CheckPackage(const std::wstring& folder,std::wstring& error){
    error=MissingMessage(folder,Missing(folder));return error.empty();
}
inline DWORD RunningGame(){
    const auto snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);if(snapshot==INVALID_HANDLE_VALUE)return 0;
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);DWORD pid=0;
    if(Process32FirstW(snapshot,&entry))do{
        if(_wcsicmp(entry.szExeFile,L"HitmanBloodMoney.exe"))continue;
        const auto process=OpenProcess(SYNCHRONIZE,FALSE,entry.th32ProcessID);
        const bool live=!process||WaitForSingleObject(process,0)!=WAIT_OBJECT_0;
        if(process)CloseHandle(process);if(live){pid=entry.th32ProcessID;break;}
    }while(Process32NextW(snapshot,&entry));
    CloseHandle(snapshot);return pid;
}
inline std::wstring RunningMessage(DWORD pid){
    std::wstring text=L"Blood Money is already running";
    if(pid)text+=L" (PID "+std::to_wstring(pid)+L")";
    return text+L".\n\nClose the game before starting the VR mod again. If there is no game window after a failed launch, check Task Manager for HitmanBloodMoney.exe and end that leftover process. Save any active game first.";
}
inline bool SecurityError(DWORD code){return code==ERROR_VIRUS_INFECTED||code==ERROR_VIRUS_DELETED;}
inline bool ReportedSecurityError(const std::string& output){
    for(const auto* token:{"error=225","error=226","error 225","error 226"}){
        for(auto at=output.find(token);at!=std::string::npos;at=output.find(token,at+1)){
            const auto end=at+std::char_traits<char>::length(token);
            if(end==output.size()||output[end]<'0'||output[end]>'9')return true;
        }
    }return false;
}
inline std::wstring FailureMessage(DWORD code,const std::string& output){
    if(SecurityError(code)||ReportedSecurityError(output))return std::wstring(L"Windows antivirus protection blocked a mod component (error 225/226). The game could not be started in VR.\n\n")+
        (output.find("Camera/hands child creation failed")!=std::string::npos?std::wstring(L"LaunchCamera.exe\n\n"):std::wstring{})+SecurityHelp();
    if(output.find("Blood Money is already running")!=std::string::npos)return RunningMessage(0);
    if(code==18||output.find("VR headset output UNAVAILABLE:")!=std::string::npos)return L"The game modules loaded, but the selected VR connection failed.\n\nFor Steam Link: connect to this PC from Steam Link on the headset and wait for the SteamVR VR environment.\nFor Virtual Desktop: connect to this PC and enter VR mode.\n\nThen focus the running game and press F9 to retry headset output, or close the game and launch the mod again. Loading the mod again into the same running game is unnecessary.";
    if(code==19||output.find("VR headset output PENDING:")!=std::string::npos)return L"VR output is still waiting for the headset; launch is not complete. Put on the headset, return to the game from the VR dashboard and wake the controllers. If headset output was disabled, focus the game and press F9. The game remains open.";
    if(output.find("loading failed or timed out")!=std::string::npos)return L"The VR mod could not finish loading its DLLs. See logs/camera.log and logs/hands.log. If the failed launch left a game process without a window, close it before retrying. Check antivirus history for any recorded block; a timeout alone does not identify the cause.";
    return std::wstring(L"The VR launcher stopped with error code ")+std::to_wstring(code)+L".";
}
}
