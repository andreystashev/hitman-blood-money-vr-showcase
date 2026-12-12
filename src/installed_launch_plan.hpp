#pragma once
#include <string>
#include <cwctype>

namespace InstalledLaunch {
inline bool Equal(const std::wstring& first,const std::wstring& second) {
    if(first.size()!=second.size())return false;
    for(size_t i=0;i<first.size();++i)if(std::towlower(first[i])!=std::towlower(second[i]))return false;
    return true;
}
inline std::wstring Trim(const std::wstring& text) {
    const auto start=text.find_first_not_of(L" \t\r");
    if(start==std::wstring::npos)return {};
    const auto end=text.find_last_not_of(L" \t\r");
    return text.substr(start,end-start+1);
}
// Only explicit, absolute game paths are passed to CreateProcess. A shell is
// never involved, and quotes/control characters are rejected at the boundary.
inline bool AbsolutePath(const std::wstring& path) {
    if(path.empty()||path.size()>=260)return false;
    for(wchar_t c:path)if(c<32||c==L'"'||c==L'*'||c==L'?'||c==L'|')return false;
    const auto slash=[](wchar_t c){return c==L'\\'||c==L'/';};
    const bool drive=path.size()>=3&&((path[0]>=L'A'&&path[0]<=L'Z')||(path[0]>=L'a'&&path[0]<=L'z'))&&
        path[1]==L':'&&slash(path[2]);
    bool network=false;
    if(path.size()>5&&slash(path[0])&&slash(path[1])&&!slash(path[2])) {
        const auto serverEnd=path.find_first_of(L"\\/",2);
        if(serverEnd!=std::wstring::npos&&serverEnd+1<path.size()&&!slash(path[serverEnd+1])&&
            path.substr(2,serverEnd-2)!=L"."&&path.substr(2,serverEnd-2)!=L"?") {
            const auto shareEnd=path.find_first_of(L"\\/",serverEnd+1);
            network=shareEnd==std::wstring::npos||shareEnd>serverEnd+1;
        }
    }
    return drive||network;
}
inline bool GamePath(const std::wstring& path) {
    if(!AbsolutePath(path))return false;
    if((path[0]==L'\\'||path[0]==L'/')&&(path[1]==L'\\'||path[1]==L'/')) {
        const auto serverEnd=path.find_first_of(L"\\/",2);
        // A UNC share itself is a valid installation directory, but cannot
        // also be the executable; require a filename below that share.
        if(serverEnd==std::wstring::npos||path.find_first_of(L"\\/",serverEnd+1)==std::wstring::npos)return false;
    }
    const auto name=path.find_last_of(L"\\/");
    return name!=std::wstring::npos&&Equal(path.substr(name+1),L"HitmanBloodMoney.exe");
}
inline std::wstring ComparablePath(std::wstring path) {
    for(auto& c:path)if(c==L'/')c=L'\\';
    if(path.size()>=8&&Equal(path.substr(0,8),L"\\\\?\\UNC\\"))path=L"\\\\"+path.substr(8);
    else if(path.compare(0,4,L"\\\\?\\")==0)path.erase(0,4);
    while(path.size()>3&&path.back()==L'\\')path.pop_back();
    return path;
}
inline bool UnderDirectory(const std::wstring& file,const std::wstring& directory) {
    auto parent=ComparablePath(directory),child=ComparablePath(file);
    if(parent.empty()||child.size()<=parent.size())return false;
    if(parent.back()!=L'\\')parent+=L'\\';
    return child.size()>parent.size()&&Equal(child.substr(0,parent.size()),parent);
}
struct Configuration {
    bool found=false;
    std::wstring game,error;
};
inline Configuration ParseConfiguration(const std::wstring& text) {
    Configuration result;
    if(text.find(L'\0')!=std::wstring::npos){result.error=L"launcher.ini contains a NUL character.";return result;}
    bool gameSection=false;
    for(size_t start=0;start<text.size();) {
        const auto end=text.find(L'\n',start);
        const auto line=Trim(text.substr(start,end==std::wstring::npos?end:end-start));
        start=end==std::wstring::npos?text.size():end+1;
        if(line.empty()||line[0]==L';'||line[0]==L'#')continue;
        if(line[0]==L'[') {
            if(line.back()!=L']'){result.error=L"launcher.ini contains an invalid section.";return result;}
            gameSection=Equal(Trim(line.substr(1,line.size()-2)),L"Game");continue;
        }
        if(!gameSection)continue;
        const auto equals=line.find(L'=');
        if(equals==std::wstring::npos){result.error=L"launcher.ini contains an invalid [Game] entry.";return result;}
        if(!Equal(Trim(line.substr(0,equals)),L"Exe"))continue;
        if(result.found){result.error=L"launcher.ini contains more than one [Game] Exe entry.";return result;}
        result.found=true;result.game=Trim(line.substr(equals+1));
        if(!GamePath(result.game)){result.error=L"[Game] Exe must be an absolute, unquoted path to HitmanBloodMoney.exe (under 260 characters).";return result;}
    }
    if(!result.found)result.error=L"launcher.ini is missing [Game] Exe. Run the installer again to select your game folder.";
    return result;
}
inline std::wstring Command(const std::wstring& launcher,const std::wstring& game) {
    return L"\""+launcher+L"\" \""+game+L"\"";
}
inline bool SelfTest() {
    const std::wstring game=L"D:\\Steam Library\\Hitman Blood Money\\HitmanBloodMoney.exe";
    return GamePath(game)&&GamePath(L"\\\\server\\games\\HitmanBloodMoney.exe")&&
        !GamePath(L"")&&!GamePath(L"HitmanBloodMoney.exe")&&!GamePath(L"C:HitmanBloodMoney.exe")&&
        !GamePath(game+L"\n")&&!GamePath(L"\""+game+L"\"")&&
        UnderDirectory(L"D:/VR Mod/BloodMoneyVR.exe",L"d:\\vr mod\\")&&
        !UnderDirectory(L"D:\\VR Mod Extra\\BloodMoneyVR.exe",L"D:\\VR Mod")&&
        ParseConfiguration(L"[Game]\r\nExe="+game+L"\r\n").game==game&&
        !ParseConfiguration(L"[Game]\nExe="+game+L"\nExe="+game).error.empty()&&
        Command(L"D:\\VR Mod\\LaunchVR.exe",game)==L"\"D:\\VR Mod\\LaunchVR.exe\" \""+game+L"\"";
}
} // namespace InstalledLaunch
