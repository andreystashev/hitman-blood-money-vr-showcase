#pragma once
#include <windows.h>
#include <cwchar>
#include <string>
#include <cstdint>
#include <vector>
#include <algorithm>
#include <utility>
#include "meta_runtime.hpp"

namespace VRBackend {
enum class Kind : std::uint32_t { Auto=0,Meta=1,OpenXR=2,Invalid=0xffffffffu };
inline Kind Parse(const wchar_t* value) {
    if(!value||!_wcsicmp(value,L"Auto"))return Kind::Auto;
    if(!_wcsicmp(value,L"Meta"))return Kind::Meta;
    if(!_wcsicmp(value,L"OpenXR"))return Kind::OpenXR;
    return Kind::Invalid;
}
inline const char* Name(Kind value) {
    return value==Kind::Meta?"Meta":value==Kind::OpenXR?"OpenXR":value==Kind::Auto?"Auto":"Invalid";
}
inline Kind Load(const wchar_t* folder) {
    wchar_t value[64]{};const auto path=std::wstring(folder)+L"\\vr.ini";
    GetPrivateProfileStringW(L"VR",L"Backend",L"Auto",value,64,path.c_str());return Parse(value);
}
inline bool AllowFallback(const wchar_t* folder,Kind configured) {
    // Named headset connections must retain ownership of their selected runtime,
    // even when an older Auto profile leaves AllowBackendFallback=1 behind.
    if(configured!=Kind::Auto)return false;
    const auto path=std::wstring(folder)+L"\\vr.ini";
    return GetPrivateProfileIntW(L"VR",L"AllowBackendFallback",1,path.c_str())!=0;
}
enum class Failure { None,RuntimeUnavailable,InitializationFailed,HeadsetNotFound,HostFailed };
inline const char* FailureName(Failure failure) {
    switch(failure) {
        case Failure::RuntimeUnavailable:return "meta_runtime_unavailable";
        case Failure::InitializationFailed:return "meta_initialization_failed";
        case Failure::HeadsetNotFound:return "meta_headset_not_found";
        case Failure::HostFailed:return "meta_host_failed";
        default:return "none";
    }
}
struct StartupSample {
    Kind backend=Kind::Auto;
    bool freshPose=false,hostReady=false,submitted=false,hostVisible=false;
    bool metaConnected=false,metaPresent=false;
    int metaError=0,hostError=0;
};
inline bool StartupReady(const StartupSample& sample) {
    return (sample.backend==Kind::Meta||sample.backend==Kind::OpenXR)&&sample.freshPose&&sample.hostReady&&sample.submitted&&sample.hostVisible&&!sample.hostError;
}
// A one-way decision for this launch. An absent/unmounted HMD or a tracking
// gap after valid tracking is not evidence that another runtime should take
// ownership. Only a persistent initialization/host error may switch it then.
class FallbackPolicy {
    bool allowed_=false,used_=false,tracked_=false;
    std::uint32_t started_=0,failureSince_=0;
    Failure pending_=Failure::None;
public:
    FallbackPolicy(bool allowed,std::uint32_t now):allowed_(allowed),started_(now){}
    bool Used()const{return used_;}
    void MarkUsed(){used_=true;}
    Failure Observe(std::uint32_t now,const StartupSample& sample,bool xrConfigured) {
        tracked_|=sample.freshPose;
        if(!allowed_||used_||sample.backend!=Kind::Meta||!xrConfigured)return Failure::None;
        Failure failure=Failure::None;
        // LibOVR -6000 (display lost), -1002 (closed session) and -1007
        // (NoHmd) can follow cable/sleep transitions. Preserve a working rig.
        if(sample.hostError&&(!tracked_||sample.hostError!=-6000)&&(!tracked_||sample.hostError!=-1002)&&
           (!tracked_||sample.hostError!=-1007))failure=Failure::HostFailed;
        else if(!sample.metaConnected&&sample.metaError&&(!tracked_||sample.metaError!=-1002)&&
                (!tracked_||sample.metaError!=-1007))
            failure=sample.metaError==-90001||sample.metaError==-90002?Failure::RuntimeUnavailable:Failure::InitializationFailed;
        else if(!tracked_&&!sample.metaPresent&&now-started_>=5000)failure=Failure::HeadsetNotFound;
        if(failure==Failure::None){pending_=failure;return failure;}
        if(failure!=pending_){pending_=failure;failureSince_=now;}
        if(now-started_<5000||now-failureSince_<1500)return Failure::None;
        used_=true;return failure;
    }
};
inline bool RegularFile(const wchar_t* path) {
    const auto flags=GetFileAttributesW(path);return flags!=INVALID_FILE_ATTRIBUTES&&!(flags&FILE_ATTRIBUTE_DIRECTORY);
}
struct RuntimeJsonChoice {
    bool specified=false,valid=true;
    std::wstring path,error;
    DWORD errorCode=0;
};
inline RuntimeJsonChoice RuntimeJsonError(DWORD code,const wchar_t* message) {
    RuntimeJsonChoice result;result.specified=true;result.valid=false;result.errorCode=code;result.error=message;return result;
}
inline std::wstring TrimRuntimeText(const std::wstring& text) {
    const auto start=text.find_first_not_of(L" \t\r");
    if(start==std::wstring::npos)return {};
    return text.substr(start,text.find_last_not_of(L" \t\r")-start+1);
}
inline bool DecodeRuntimeConfiguration(const std::vector<unsigned char>& bytes,std::wstring& text) {
    text.clear();
    if(bytes.size()>=2&&bytes[0]==0xff&&bytes[1]==0xfe) {
        if(bytes.size()%2)return false;
        for(size_t i=2;i<bytes.size();i+=2)text.push_back(static_cast<wchar_t>(bytes[i]|(bytes[i+1]<<8)));
        for(size_t i=0;i<text.size();++i) {
            const auto c=static_cast<unsigned>(text[i]);
            if(c>=0xd800&&c<=0xdbff){if(++i>=text.size()||text[i]<0xdc00||text[i]>0xdfff)return false;}
            else if(c>=0xdc00&&c<=0xdfff)return false;
        }
    }else {
        const size_t start=bytes.size()>=3&&bytes[0]==0xef&&bytes[1]==0xbb&&bytes[2]==0xbf?3:0;
        if(bytes.size()==start)return true;
        const auto* data=reinterpret_cast<const char*>(bytes.data()+start);const int count=static_cast<int>(bytes.size()-start);
        const int length=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,data,count,nullptr,0);
        if(!length)return false;text.resize(static_cast<size_t>(length));
        if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,data,count,text.data(),length)!=length)return false;
    }
    return text.find(L'\0')==std::wstring::npos;
}
inline RuntimeJsonChoice ParseOpenXRRuntimeJson(const std::wstring& text) {
    RuntimeJsonChoice result;bool vrSection=false;
    if(text.find(L'\0')!=std::wstring::npos)return RuntimeJsonError(ERROR_INVALID_DATA,L"vr.ini contains a NUL character. Save it as UTF-8 or UTF-16 LE in Blood Money VR settings.");
    for(size_t start=0;start<text.size();) {
        const auto end=text.find(L'\n',start);
        const auto line=TrimRuntimeText(text.substr(start,end==std::wstring::npos?end:end-start));
        start=end==std::wstring::npos?text.size():end+1;
        if(line.empty()||line[0]==L';'||line[0]==L'#')continue;
        if(line[0]==L'[') {
            if(line.back()!=L']')return RuntimeJsonError(ERROR_INVALID_DATA,L"vr.ini contains a malformed section. Repair it in Blood Money VR settings before choosing an OpenXR runtime.");
            vrSection=!_wcsicmp(TrimRuntimeText(line.substr(1,line.size()-2)).c_str(),L"VR");continue;
        }
        if(!vrSection)continue;
        const auto equals=line.find(L'=');
        if(_wcsicmp(TrimRuntimeText(line.substr(0,equals)).c_str(),L"OpenXRRuntimeJson"))continue;
        if(equals==std::wstring::npos)return RuntimeJsonError(ERROR_INVALID_DATA,L"[VR] OpenXRRuntimeJson is missing '='. Repair the entry in Blood Money VR settings.");
        if(result.specified)return RuntimeJsonError(ERROR_INVALID_DATA,L"vr.ini contains more than one [VR] OpenXRRuntimeJson entry. Keep a single runtime selection in Blood Money VR settings.");
        result.specified=true;result.path=TrimRuntimeText(line.substr(equals+1));
        if(result.path.size()>=2&&((result.path.front()==L'\"'&&result.path.back()==L'\"')||
            (result.path.front()==L'\''&&result.path.back()==L'\'')))result.path=result.path.substr(1,result.path.size()-2);
    }
    return result;
}
// An absent key preserves older launchers' environment override. An explicit
// empty key means the system runtime, even if Steam inherited an old override.
inline RuntimeJsonChoice LoadOpenXRRuntimeJson(const wchar_t* folder) {
    RuntimeJsonChoice result;
    if(!folder||!*folder)return result;
    const auto ini=std::wstring(folder)+L"\\vr.ini";
    const HANDLE file=CreateFileW(ini.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    if(file==INVALID_HANDLE_VALUE) {
        const auto code=GetLastError();
        if(code==ERROR_FILE_NOT_FOUND||code==ERROR_PATH_NOT_FOUND)return result;
        return RuntimeJsonError(code,L"Cannot read vr.ini for the OpenXR runtime selection. Check file access in Blood Money VR settings.");
    }
    LARGE_INTEGER size{};DWORD code=0;
    if(!GetFileSizeEx(file,&size))code=GetLastError();
    else if(size.QuadPart<0||size.QuadPart>1024*1024)code=ERROR_FILE_TOO_LARGE;
    std::vector<unsigned char> bytes;
    if(!code) {
        bytes.resize(static_cast<size_t>(size.QuadPart));DWORD read=0;
        if(!bytes.empty()&&(!ReadFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&read,nullptr)||read!=bytes.size()))code=ERROR_READ_FAULT;
    }
    CloseHandle(file);
    if(code)return RuntimeJsonError(code,L"Cannot read the complete vr.ini runtime selection (maximum 1 MB). Repair it in Blood Money VR settings.");
    std::wstring text;
    if(!DecodeRuntimeConfiguration(bytes,text))return RuntimeJsonError(ERROR_INVALID_DATA,L"vr.ini must contain valid UTF-8 or UTF-16 LE text without NUL characters. Save it again in Blood Money VR settings.");
    result=ParseOpenXRRuntimeJson(text);
    if(!result.valid||!result.specified)return result;
    if(result.path.empty())return result;
    const auto fail=[&](DWORD code,const wchar_t* message){result.valid=false;result.errorCode=code;result.error=message;};
    const auto* path=result.path.c_str();
    const bool drive=result.path.size()>2&&((path[0]>=L'A'&&path[0]<=L'Z')||(path[0]>=L'a'&&path[0]<=L'z'))&&
        path[1]==L':'&&(path[2]==L'\\'||path[2]==L'/');
    const bool unc=result.path.size()>4&&result.path[0]==L'\\'&&result.path[1]==L'\\';
    if(result.path.size()>=32767)fail(ERROR_FILENAME_EXCED_RANGE,L"[VR] OpenXRRuntimeJson is too long. Select the runtime JSON again in Blood Money VR settings.");
    else if((!drive&&!unc)||result.path.find_first_of(L"\r\n\"")!=std::wstring::npos)
        fail(ERROR_BAD_PATHNAME,L"[VR] OpenXRRuntimeJson must be an absolute path to a runtime JSON manifest. Select it again in Blood Money VR settings.");
    else if(result.path.size()<5||_wcsicmp(result.path.c_str()+result.path.size()-5,L".json"))
        fail(ERROR_INVALID_DATA,L"[VR] OpenXRRuntimeJson must name a .json runtime manifest, not an executable or folder.");
    else {
        const auto flags=GetFileAttributesW(path);
        if(flags==INVALID_FILE_ATTRIBUTES)fail(GetLastError(),L"The selected OpenXR runtime manifest is unavailable. Reinstall its runtime or select the existing JSON in Blood Money VR settings.");
        else if(flags&FILE_ATTRIBUTE_DIRECTORY)fail(ERROR_DIRECTORY,L"The selected OpenXR runtime path is a folder. Select its .json manifest in Blood Money VR settings.");
    }
    return result;
}
// Build a private environment for the compositor; do not mutate either the
// game process or Windows' active runtime. Hidden drive variables are retained.
inline std::vector<wchar_t> BuildOpenXRHostEnvironment(const wchar_t* inherited,const RuntimeJsonChoice& selected) {
    if(!selected.valid)return {};
    std::vector<std::wstring> entries;
    for(const wchar_t* cursor=inherited;cursor&&*cursor;cursor+=std::wcslen(cursor)+1) {
        std::wstring entry=cursor;
        const auto equals=entry.find(L'=');
        if(selected.specified&&equals!=std::wstring::npos&&
            !_wcsicmp(entry.substr(0,equals).c_str(),L"XR_RUNTIME_JSON"))continue;
        entries.push_back(std::move(entry));
    }
    if(selected.specified&&!selected.path.empty())entries.push_back(L"XR_RUNTIME_JSON="+selected.path);
    std::sort(entries.begin(),entries.end(),[](const std::wstring& a,const std::wstring& b){return _wcsicmp(a.c_str(),b.c_str())<0;});
    std::vector<wchar_t> result;
    for(const auto& entry:entries){result.insert(result.end(),entry.begin(),entry.end());result.push_back(L'\0');}
    if(result.empty())result.push_back(L'\0');
    result.push_back(L'\0');return result;
}
inline bool MetaInstalled() {
    return MetaRuntime::Installed();
}
inline bool OpenXRConfigured(const wchar_t* folder=nullptr) {
    const auto selected=LoadOpenXRRuntimeJson(folder);
    if(!selected.valid)return false;
    if(selected.specified&&!selected.path.empty())return true;
    wchar_t path[32768]{};
    if(!selected.specified){
        const auto count=GetEnvironmentVariableW(L"XR_RUNTIME_JSON",path,32768);
        if(count&&count<32768)return RegularFile(path);
    }
    HKEY key=nullptr;
    if(RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Khronos\\OpenXR\\1",0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&key)!=ERROR_SUCCESS)return false;
    DWORD bytes=sizeof(path);
    const auto error=RegGetValueW(key,nullptr,L"ActiveRuntime",RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,nullptr,path,&bytes);
    RegCloseKey(key);return error==ERROR_SUCCESS&&path[0]&&RegularFile(path);
}
// Auto probes installed Meta tracking first, preserving an already connected
// Quest/Link session even if SteamVR happens to be the registered XR runtime.
// Other headsets use the installed x64 OpenXR runtime; no registry is changed.
inline Kind AutoChoice(bool metaInstalled,bool metaPresent,bool xrConfigured,bool probeExpired) {
    if(metaPresent)return Kind::Meta;
    if(!metaInstalled)return Kind::OpenXR;
    if(!probeExpired)return Kind::Auto;
    return xrConfigured?Kind::OpenXR:Kind::Meta;
}
} // namespace VRBackend
