#pragma once
#include "launcher_connection.hpp"
#include "renderer_identity.hpp"
#include <tlhelp32.h>

// Optional game-side D3D9 translation. The 64-bit VR compositor keeps D3D11.
// Only our pinned DLL, installed into an originally empty slot, may be removed.
// Existing ReShade/ENB/other renderer DLLs are never replaced or renamed.
namespace GameRenderer {
using Kind=RendererIdentity::Kind;
inline constexpr const char* DllSha256=RendererIdentity::DXVKDllSha256;
inline constexpr const char* LicenseSha256="a5cb1a6ded7d2d7e92d550ba28edd21be2d1d4044662b399887351023e30ce64";
inline bool Fail(std::wstring& error,const wchar_t* message){error=message;return false;}
inline std::wstring Join(const std::wstring& folder,const wchar_t* name){return LauncherConnection::Detail::Join(folder,name);}
inline bool Exists(const std::wstring& path){return GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES;}
inline bool Hash(const std::wstring& path,const char* expected){char digest[65]{};return HashFile(path.c_str(),digest)&&!std::strcmp(digest,expected);}
inline bool Regular(const std::wstring& path){const auto a=GetFileAttributesW(path.c_str());return a!=INVALID_FILE_ATTRIBUTES&&!(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));}
inline const wchar_t* BundleFile(Kind renderer){return renderer==Kind::D3D9On12?L"renderer-d3d9on12-x86\\d3d9.dll":L"renderer-dxvk-x86\\d3d9.dll";}
inline const char* BundleHash(Kind renderer){return renderer==Kind::D3D9On12?RendererIdentity::On12DllSha256:DllSha256;}
inline bool OwnedDll(const std::wstring& path){return Hash(path,DllSha256)||Hash(path,RendererIdentity::On12DllSha256);}
inline bool Bundle(const std::wstring& folder,std::wstring& error,Kind renderer=Kind::DXVK){
    const auto dll=Join(folder,BundleFile(renderer)),license=Join(folder,L"renderer-dxvk-x86\\LICENSE");
    if(!Regular(dll)||!Hash(dll,BundleHash(renderer))||
       (renderer==Kind::DXVK&&(!Regular(license)||!Hash(license,LicenseSha256))))
        return Fail(error,L"The selected pinned renderer x86 bundle is missing/changed. Restore the complete VR mod package.");
    LauncherSettings::Detail::Handle file(CreateFileW(dll.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
    IMAGE_DOS_HEADER dos{};DWORD read=0;IMAGE_NT_HEADERS32 nt{};
    if(!file||!ReadFile(file.value,&dos,sizeof(dos),&read,nullptr)||read!=sizeof(dos)||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<0||
       SetFilePointer(file.value,dos.e_lfanew,nullptr,FILE_BEGIN)==INVALID_SET_FILE_POINTER||
       !ReadFile(file.value,&nt,sizeof(nt),&read,nullptr)||read!=sizeof(nt)||nt.Signature!=IMAGE_NT_SIGNATURE||
       nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_I386||nt.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR32_MAGIC)
        return Fail(error,L"The selected D3D9 renderer library must be a PE32 x86 image.");
    return true;
}
inline bool Selection(const std::wstring& folder,Kind& renderer,std::wstring& error){
    renderer=Kind::Original;const auto ini=Join(folder,L"launcher.ini");
    if(!Exists(ini))return GetLastError()==ERROR_FILE_NOT_FOUND||Fail(error,L"Cannot inspect launcher.ini.");
    std::string bytes;LauncherConnection::Detail::Ini parsed;
    if(!LauncherConnection::Detail::Read(ini,bytes,error)||!LauncherConnection::Detail::ParseIni(bytes,LauncherConnection::Detail::LauncherKeys,parsed,error))return false;
    if(!parsed.found[2])return true;
    renderer=RendererIdentity::Parse(parsed.values[2].c_str());
    return renderer!=Kind::Unknown||Fail(error,L"Unknown renderer in launcher.ini. Select a renderer in Blood Money VR settings.");
}
inline bool NoGame(std::wstring& error){
    LauncherSettings::Detail::Handle processes(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
    if(!processes)return Fail(error,L"Cannot inspect running games before changing the renderer.");
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
    if(!Process32FirstW(processes.value,&entry))return Fail(error,L"Cannot enumerate running games.");
    do{if(!_wcsicmp(entry.szExeFile,L"HitmanBloodMoney.exe"))return Fail(error,L"Close Blood Money before changing its renderer.");}while(Process32NextW(processes.value,&entry));
    return GetLastError()==ERROR_NO_MORE_FILES||Fail(error,L"Process enumeration failed before renderer switching.");
}
inline std::string Receipt(const std::wstring& directory,const char* gameHash){
    auto canonical=LauncherSettings::Detail::Lower(LauncherConnection::Detail::Full(directory));
    for(auto& c:canonical)if(c==L'/')c=L'\\';
    while(canonical.size()>3&&canonical.back()==L'\\')canonical.pop_back();
    const auto text=L"BloodMoneyVR-DXVK-1\r\n"+canonical+L"\r\n"+LauncherConnection::Detail::Wide(gameHash)+L"\r\nOriginalD3D9=Absent\r\n";
    std::string bytes="\xff\xfe";for(const auto c:text){bytes+=char(c&255);bytes+=char((unsigned(c)>>8)&255);}return bytes;
}
inline constexpr char DxvkProfile[] =
    "# Blood Money VR default DXVK profile\r\n"
    "# Keep compiled pipeline libraries across gameplay draws.\r\n"
    "dxvk.trackPipelineLifetime = False\r\n";

inline void ApplyDxvkProfile(const std::wstring& directory,Kind renderer,std::wstring& advisory){
    const auto config=Join(directory,L"dxvk.conf");
    if(renderer!=Kind::DXVK){
        // An edited default belongs to the user. Hold the same file open
        // for verification and removal so it cannot be replaced in between.
        LauncherSettings::Detail::Handle file(CreateFileW(config.c_str(),GENERIC_READ|DELETE,FILE_SHARE_READ,
            nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        if(!file)return;
        BY_HANDLE_FILE_INFORMATION info{};
        char contents[sizeof(DxvkProfile)]{};DWORD count=0;
        if(GetFileInformationByHandle(file.value,&info)&&
           !(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))&&
           ReadFile(file.value,contents,sizeof(contents),&count,nullptr)&&count==sizeof(DxvkProfile)-1&&
           std::memcmp(contents,DxvkProfile,count)==0){
            FILE_DISPOSITION_INFO disposition{TRUE};
            SetFileInformationByHandle(file.value,FileDispositionInfo,&disposition,sizeof(disposition));
        }
        return;
    }
    if(Exists(config))return;
    const auto path=config+L".vr-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".tmp";
    bool staged=false;
    {
        LauncherSettings::Detail::Handle file(CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        if(file){
            DWORD written=0;
            staged=WriteFile(file.value,DxvkProfile,sizeof(DxvkProfile)-1,&written,nullptr)&&
                written==sizeof(DxvkProfile)-1&&FlushFileBuffers(file.value);
        }
        if(!file){
            advisory=L"DXVK is starting with its existing configuration. The performance profile could not be staged.";
            return;
        }
    }
    if(staged&&MoveFileExW(path.c_str(),config.c_str(),MOVEFILE_WRITE_THROUGH))return;
    DeleteFileW(path.c_str());
    if(!Exists(config))advisory=L"DXVK is starting with its existing configuration. The performance profile could not be installed.";
}
// Caller has already verified game identity and absence of a running game.
// Kept separate for isolated filesystem tests which never launch a game.
inline bool Switch(const std::wstring& package,const std::wstring& directory,const char* gameHash,Kind renderer,std::wstring& error){
    if(renderer==Kind::Unknown)return Fail(error,L"Invalid renderer selection.");
    error.clear();const auto target=Join(directory,L"d3d9.dll"),receipt=Join(directory,L".bloodmoney-vr-dxvk-owner");
    const bool installed=Exists(target),owned=Exists(receipt);
    // Original mode preserves an unrelated pre-existing renderer as-is.
    const bool useSystem=RendererIdentity::SystemD3D9(renderer);
    if(renderer==Kind::Original&&!owned)return true;
    if(renderer==Kind::OriginalWgc&&!owned&&!installed)return true;
    if(!useSystem&&!Bundle(package,error,renderer))return false;
    LauncherSettings::Detail::Handle lock(CreateFileW(Join(directory,L".bloodmoney-vr-renderer-lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr));
    if(!lock)return Fail(error,L"Cannot lock the game renderer for switching. Check game folder write access and other launchers.");
    const auto expected=Receipt(directory,gameHash);
    if(owned){
        std::string previous;
        if(!Regular(receipt)||!LauncherConnection::Detail::Read(receipt,previous,error)||previous!=expected)
            return Fail(error,L"The DXVK ownership receipt belongs to another game/path or was changed. Renderer files were preserved.");
    }
    if(installed&&(!owned||!Regular(target)||!OwnedDll(target)))
        return Fail(error,L"An existing d3d9.dll is not owned by this VR renderer switch. Preserve/remove your ReShade, ENB or other renderer manually before enabling a renderer.");
    if(!useSystem&&installed&&Hash(target,BundleHash(renderer))){
        ApplyDxvkProfile(directory,renderer,error);
        return true;
    }
    if(useSystem){
        if(installed&&!DeleteFileW(target.c_str()))return Fail(error,L"Cannot remove the owned DXVK DLL. Close the game and check write access.");
        ApplyDxvkProfile(directory,renderer,error);
        return true; // Keep the immutable receipt for the next switch.
    }
    if(!owned){
        LauncherSettings::Detail::Handle file(CreateFileW(receipt.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));DWORD written=0;
        if(!file||!WriteFile(file.value,expected.data(),static_cast<DWORD>(expected.size()),&written,nullptr)||written!=expected.size()||!FlushFileBuffers(file.value))
            return Fail(error,L"Cannot create the original-renderer receipt. No renderer DLL was installed.");
    }
    // Stage/hash first; only replace a verified, mod-owned renderer. A failed
    // move (including a locked target) leaves the previous DLL intact.
    const auto stage=Join(directory,(L".bloodmoney-vr-d3d9-"+std::to_wstring(GetCurrentProcessId())+L".tmp").c_str());
    if(!CopyFileW(Join(package,BundleFile(renderer)).c_str(),stage.c_str(),TRUE))
        return Fail(error,L"Cannot stage the selected renderer beside the game. No renderer DLL was installed.");
    const bool ok=Hash(stage,BundleHash(renderer))&&MoveFileExW(stage.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH|(installed?MOVEFILE_REPLACE_EXISTING:0));
    if(!ok){DeleteFileW(stage.c_str());return Fail(error,L"Cannot verify/install DXVK. The existing renderer slot was preserved.");}
    ApplyDxvkProfile(directory,renderer,error);
    return true;
}
inline bool Prepare(const std::wstring& package,const std::wstring& game,Kind& renderer,std::wstring& error){
    if(!Selection(package,renderer,error))return false;
    if(renderer==Kind::D3D9On12){
        const auto native=LoadLibraryExW(L"d3d9.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        const bool supported=native&&GetProcAddress(native,"Direct3DCreate9On12");if(native)FreeLibrary(native);
        if(!supported)return Fail(error,L"Windows D3D9On12 is unavailable. Select Original or DXVK on this system.");
    }
    char digest[65]{};if(!HashFile(game.c_str(),digest)||!GameProfile::SupportedHash(digest))return Fail(error,L"Renderer switch refused an unsupported game executable.");
    if(!NoGame(error))return false;
    const auto directory=LauncherConnection::Detail::Parent(LauncherConnection::Detail::Full(game));
    return !directory.empty()&&Switch(package,directory,digest,renderer,error);
}

// Exclusive D3D9 cannot create the two capture swapchains. Limit the game INI
// override to startup, and only restore bytes that still match our override.
class WindowedStartup {
    std::wstring path,backup;
    std::string expected;

    static bool Windowed(std::string& text){
        if(text.find('\0')!=std::string::npos)return false;
        const auto bom=text.compare(0,3,"\xef\xbb\xbf")==0?3u:0u;
        std::size_t value=std::string::npos;
        for(std::size_t start=bom;start<text.size();){
            const auto newline=text.find('\n',start);
            const auto end=newline==std::string::npos?text.size():newline;
            auto token=start;
            while(token<end&&(text[token]==' '||text[token]=='\t'))++token;
            if(end-token>=6&&!_strnicmp(text.data()+token,"Window",6)&&
               (token+6==end||text[token+6]==' '||text[token+6]=='\t'||text[token+6]=='\r')){
                token+=6;
                while(token<end&&(text[token]==' '||text[token]=='\t'))++token;
                if(value!=std::string::npos||token==end||(text[token]!='0'&&text[token]!='1')||
                   (token+1<end&&!std::strchr(" \t\r;#",text[token+1])))return false;
                value=token;
            }
            if(newline==std::string::npos)break;
            start=newline+1;
        }
        if(value!=std::string::npos)text[value]='1';
        else {
            const auto eol=text.find("\r\n")!=std::string::npos?"\r\n":"\n";
            if(text.size()>bom&&text.back()!='\n')text+=eol;
            text+="Window 1";
            text+=eol;
        }
        return true;
    }
public:
    WindowedStartup()=default;
    WindowedStartup(const WindowedStartup&)=delete;
    WindowedStartup& operator=(const WindowedStartup&)=delete;
    ~WindowedStartup(){
        if(backup.empty())return;
        LauncherSettings::Detail::Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        std::string current;std::wstring error;
        if(Regular(path)&&file&&LauncherSettings::Detail::Read(file.value,current,error)&&current==expected&&
           ReplaceFileW(path.c_str(),backup.c_str(),nullptr,0,nullptr,nullptr))return;
        std::fwprintf(stderr,L"Original (WGC): check the saved game INI backup %ls.\n",backup.c_str());
    }
    bool Prepare(const std::wstring& directory){
        path=Join(directory,L"HitmanBloodMoney.ini");
        if(!Regular(path))return false;
        LauncherSettings::Detail::Handle source(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        std::string original;std::wstring error;
        if(!source||!LauncherSettings::Detail::Read(source.value,original,error))return false;
        expected=original;
        if(!Windowed(expected))return false;
        if(expected==original)return true;

        const auto staged=path+L".vr-window-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".tmp";
        DWORD written=0;
        bool ready=false;
        {
            LauncherSettings::Detail::Handle file(CreateFileW(staged.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr));
            if(!file)return false;
            ready=WriteFile(file.value,expected.data(),static_cast<DWORD>(expected.size()),&written,nullptr)&&
                written==expected.size()&&FlushFileBuffers(file.value);
        }
        const auto recovery=staged+L".bak";
        if(ready&&!Exists(recovery)&&ReplaceFileW(path.c_str(),staged.c_str(),recovery.c_str(),0,nullptr,nullptr)){
            backup=recovery;
            return true;
        }
        DeleteFileW(staged.c_str());
        return false;
    }
};
}
