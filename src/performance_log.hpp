#pragma once
#include "runtime_paths.hpp"
#include "profile.hpp"
#include "renderer_identity.hpp"
#include <algorithm>
#include <cstdlib>
#include <limits>

// Sample only on the camera's diagnostics worker, after its atomic status
// publication. Never do disk IO, JSON parsing or INI polling in a render hook.
namespace PerformanceLog {
inline std::string Quote(const std::string& text){
    std::string out="\"";constexpr char hex[]="0123456789abcdef";
    for(unsigned char c:text){if(c=='"'||c=='\\'){out+='\\';out+=char(c);}
        else if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}else out+=char(c);}
    return out+'"';
}
inline std::string Utf8(const std::wstring& text){
    const int n=WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),nullptr,0,nullptr,nullptr);
    if(n<=0)return {};std::string result(n,'\0');WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),result.data(),n,nullptr,nullptr);return result;
}
inline std::string Compact(const std::string& text){
    std::string out;bool string=false,escape=false;
    for(char c:text){
        if(string){out+=c;if(escape)escape=false;else if(c=='\\')escape=true;else if(c=='"')string=false;}
        else if(c=='"'){string=true;out+=c;}else if(c!=' '&&c!='\t'&&c!='\r'&&c!='\n')out+=c;
    }return out;
}
// Validate a complete bounded object before embedding it in JSONL. In addition
// to rejecting torn writes, only top-level identity fields may match a PID.
class Json {
    const std::string& s;std::size_t at=0;std::string wanted;
    bool found=false,duplicate=false;std::uint64_t integer=0;
    void Space(){while(at<s.size()&&(s[at]==' '||s[at]=='\n'||s[at]=='\r'||s[at]=='\t'))++at;}
    bool Take(char c){Space();if(at==s.size()||s[at]!=c)return false;++at;return true;}
    bool String(std::string* value=nullptr){
        if(!Take('"'))return false;
        while(at<s.size()){
            unsigned char c=s[at++];if(c=='"')return true;if(c<32)return false;
            if(c=='\\'){
                if(at==s.size())return false;c=s[at++];
                if(c=='u'){for(unsigned i=0;i<4;++i){if(at==s.size())return false;
                    const char h=s[at++];if(!((h>='0'&&h<='9')||(h>='a'&&h<='f')||(h>='A'&&h<='F')))return false;}c='?';}
                else if(c!='"'&&c!='\\'&&c!='/'&&c!='b'&&c!='f'&&c!='n'&&c!='r'&&c!='t')return false;
            }
            if(value)*value+=char(c);
        }return false;
    }
    bool Number(){
        if(at<s.size()&&s[at]=='-')++at;
        if(at==s.size())return false;
        if(s[at]=='0')++at;else {if(s[at]<'1'||s[at]>'9')return false;while(at<s.size()&&s[at]>='0'&&s[at]<='9')++at;}
        if(at<s.size()&&s[at]=='.'){++at;const auto start=at;while(at<s.size()&&s[at]>='0'&&s[at]<='9')++at;if(start==at)return false;}
        if(at<s.size()&&(s[at]=='e'||s[at]=='E')){++at;if(at<s.size()&&(s[at]=='+'||s[at]=='-'))++at;
            const auto start=at;while(at<s.size()&&s[at]>='0'&&s[at]<='9')++at;if(start==at)return false;}
        return true;
    }
    bool Value(unsigned depth){
        Space();if(at==s.size()||depth>24)return false;
        if(s[at]=='{')return Object(depth);
        if(s[at]=='['){++at;Space();if(Take(']'))return true;do{if(!Value(depth+1))return false;Space();if(Take(']'))return true;}while(Take(','));return false;}
        if(s[at]=='"')return String();
        for(const char* word:{"true","false","null"}){const std::size_t n=std::strlen(word);if(s.compare(at,n,word)==0){at+=n;return true;}}
        return Number();
    }
    bool Object(unsigned depth){
        if(!Take('{'))return false;Space();if(Take('}'))return true;
        do{
            std::string key;if(!String(&key)||!Take(':'))return false;Space();const auto first=at;
            if(!Value(depth+1))return false;
            if(!depth&&key==wanted){
                if(found)duplicate=true;found=true;integer=0;
                if(first==at)return false;
                for(std::size_t i=first;i<at;++i){const char c=s[i];if(c<'0'||c>'9'||integer>(std::numeric_limits<std::uint64_t>::max()-unsigned(c-'0'))/10)return false;integer=integer*10+unsigned(c-'0');}
            }
            Space();if(Take('}'))return true;
        }while(Take(','));return false;
    }
public:
    explicit Json(const std::string& bytes):s(bytes){}
    bool Unsigned(const char* key,std::uint64_t& value){
        wanted=key;if(!Object(0))return false;Space();if(at!=s.size()||!found||duplicate)return false;value=integer;return true;
    }
};
inline std::string Snapshot(const std::wstring& directory,const wchar_t* name,const char* pidKey,DWORD pid,DWORD now,bool tick){
    for(const auto& path:RuntimePaths::ReadCandidates(directory,name)){
        const HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)continue;
        LARGE_INTEGER size{};FILETIME written{},clock{};GetSystemTimeAsFileTime(&clock);
        bool ok=GetFileSizeEx(file,&size)&&size.QuadPart>0&&size.QuadPart<=65536&&GetFileTime(file,nullptr,nullptr,&written);
        const auto utc=[](FILETIME f){return (std::uint64_t(f.dwHighDateTime)<<32)|f.dwLowDateTime;};
        ok=ok&&utc(clock)>=utc(written)&&utc(clock)-utc(written)<=30000000;
        std::string bytes(ok?std::size_t(size.QuadPart):0,'\0');DWORD got=0;
        ok=ok&&ReadFile(file,bytes.data(),DWORD(bytes.size()),&got,nullptr)&&got==bytes.size();CloseHandle(file);
        std::uint64_t identity=0,stamp=0;
        if(!ok||!Json(bytes).Unsigned(pidKey,identity)||identity!=pid)continue;
        if(tick&&(!Json(bytes).Unsigned("updatedTick",stamp)||stamp>MAXDWORD||now-DWORD(stamp)>3000))continue;
        return Compact(bytes);
    }return "null";
}
inline std::string Utc(SYSTEMTIME time){char text[48]{};std::snprintf(text,sizeof(text),"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,time.wMilliseconds);return text;}
class Recorder {
    HANDLE file_=INVALID_HANDLE_VALUE;std::wstring path_;
    std::uint64_t bytes_=0,limit_=64ull*1024*1024,started_=0,last_=0;
    bool saturated_=false;
    bool Write(const std::string& text){
        if(file_==INVALID_HANDLE_VALUE)return false;
        if(bytes_+text.size()>limit_){Close("size_limit");saturated_=true;return false;}
        DWORD written=0;const bool ok=WriteFile(file_,text.data(),DWORD(text.size()),&written,nullptr)&&written==text.size();
        if(!ok){CloseHandle(file_);file_=INVALID_HANDLE_VALUE;saturated_=true;return false;}bytes_+=written;return true;
    }
    void Close(const char* reason){
        if(file_==INVALID_HANDLE_VALUE)return;
        const std::string end="{\"event\":\"end\",\"reason\":"+Quote(reason)+"}\n";DWORD n=0;
        WriteFile(file_,end.data(),DWORD(end.size()),&n,nullptr);CloseHandle(file_);file_=INVALID_HANDLE_VALUE;
    }
    bool Open(const std::wstring& directory,DWORD pid){
        SYSTEMTIME time{};GetSystemTime(&time);const auto utc=Utc(time);wchar_t name[128]{};
        for(unsigned i=0;i<16;++i){
            std::swprintf(name,128,L"performance-%04u%02u%02uT%02u%02u%02u-%03u-%lu-%u.jsonl",time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,time.wMilliseconds,pid,i);
            path_=RuntimePaths::File(directory,name);
            file_=CreateFileW(path_.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(file_!=INVALID_HANDLE_VALUE)break;if(GetLastError()!=ERROR_FILE_EXISTS)return false;
        }
        if(file_==INVALID_HANDLE_VALUE)return false;
        started_=GetTickCount64();bytes_=0;
        wchar_t renderer[32]{},backend[32]{},module[32768]{};
        GetPrivateProfileStringW(L"Launcher",L"Renderer",L"Original",renderer,32,RuntimePaths::Join(directory,L"launcher.ini").c_str());
        GetPrivateProfileStringW(L"VR",L"Backend",L"Auto",backend,32,RuntimePaths::Join(directory,L"vr.ini").c_str());
        if(const auto d3d=GetModuleHandleW(L"d3d9.dll"))GetModuleFileNameW(d3d,module,32768);
        std::string actual="Unknown";char digest[65]{};
        if(*module){
            wchar_t system[32768]{},wow64[32768]{};GetSystemDirectoryW(system,32768);GetSystemWow64DirectoryW(wow64,32768);
            const auto original=RuntimePaths::Join(system,L"d3d9.dll");
            const auto original32=*wow64?RuntimePaths::Join(wow64,L"d3d9.dll"):std::wstring{};
            if(!_wcsicmp(module,original.c_str())||(!original32.empty()&&!_wcsicmp(module,original32.c_str())))actual="Original";
            else if(HashFile(module,digest))actual=!std::strcmp(digest,RendererIdentity::DXVKDllSha256)?"DXVK":!std::strcmp(digest,RendererIdentity::On12DllSha256)?"D3D9On12":"Custom";
        }
        wchar_t game[32768]{};char gameHash[65]{};GetModuleFileNameW(nullptr,game,32768);HashFile(game,gameHash);
        const auto* profile=GameProfile::IdentifyDigest(gameHash);
        return Write("{\"event\":\"session\",\"formatVersion\":1,\"utc\":"+Quote(utc)+",\"gamePid\":"+std::to_string(pid)+
            ",\"renderer\":"+Quote(actual)+",\"configuredRenderer\":"+Quote(Utf8(renderer))+",\"configuredBackend\":"+Quote(Utf8(backend))+",\"d3d9Module\":"+Quote(Utf8(module))+
            ",\"gameExe\":"+Quote(Utf8(game))+",\"gameExeSha256\":"+Quote(gameHash)+",\"gameProfile\":"+Quote(profile?profile->name:"unknown")+
            ",\"sampling\":\"status snapshots; rates are windows and timings are cumulative means/maxima, not per-frame percentiles\"}\n");
    }
public:
    Recorder()=default;Recorder(const Recorder&)=delete;Recorder& operator=(const Recorder&)=delete;
    ~Recorder(){Close("worker_exit");}
    const std::wstring& Path()const{return path_;}
    // Called alongside the existing one-second status publication. Changing
    // PerformanceLogging in mod.ini takes effect without restarting the game.
    void Tick(const std::wstring& directory,DWORD pid,std::uint64_t now=GetTickCount64()){
        const auto ini=RuntimePaths::Join(directory,L"mod.ini");
        if(!GetPrivateProfileIntW(L"Diagnostics",L"PerformanceLogging",0,ini.c_str())){Close("disabled");saturated_=false;return;}
        if(saturated_)return;
        const auto interval=std::clamp(GetPrivateProfileIntW(L"Diagnostics",L"PerformanceIntervalSeconds",1,ini.c_str()),1u,10u)*1000ull;
        if(file_!=INVALID_HANDLE_VALUE&&now-last_<interval)return;
        limit_=std::clamp(GetPrivateProfileIntW(L"Diagnostics",L"PerformanceMaxMegabytes",64,ini.c_str()),1u,256u)*1024ull*1024;
        if(file_==INVALID_HANDLE_VALUE&&!Open(directory,pid))return;last_=now;
        SYSTEMTIME time{};GetSystemTime(&time);
        const auto camera=Snapshot(directory,L"camera-status.json","pid",pid,DWORD(now),true);
        if(camera=="null")return;
        const auto meta=Snapshot(directory,L"BloodMoneyVR-status.json","gamePid",pid,DWORD(now),false);
        const auto xr=Snapshot(directory,L"BloodMoneyOpenXR-status.json","gamePid",pid,DWORD(now),false);
        const auto hands=Snapshot(directory,L"hands-status.json","pid",pid,DWORD(now),true);
        Write("{\"event\":\"sample\",\"utc\":"+Quote(Utc(time))+",\"elapsedMs\":"+std::to_string(GetTickCount64()-started_)+
            ",\"gamePid\":"+std::to_string(pid)+",\"camera\":"+camera+",\"meta\":"+meta+",\"openxr\":"+xr+",\"hands\":"+hands+"}\n");
    }
};
}
