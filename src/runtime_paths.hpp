#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <cwchar>
#include <cstdint>
#include <string>
#include <vector>
#include <utility>
#include <io.h>

// Local diagnostics only. No game data moves out of the package, old files are
// never migrated/deleted, and a failed logger must not prevent game startup.
namespace RuntimePaths {
constexpr std::uint64_t LogLimit=2u*1024u*1024u;
constexpr std::size_t PathLimit=32700;
inline bool Name(const std::wstring& name){
    if(name.empty()||name.size()>128||name==L"."||name==L"..")return false;
    for(wchar_t c:name)if(!((c>=L'a'&&c<=L'z')||(c>=L'A'&&c<=L'Z')||(c>=L'0'&&c<=L'9')||c==L'.'||c==L'_'||c==L'-'))return false;
    return true;
}
inline std::wstring Join(const std::wstring& directory,const std::wstring& name){
    if(!Name(name)||directory.size()+name.size()+2>PathLimit)return {};
    auto path=directory.empty()?std::wstring(L"."):directory;
    if(path.back()!=L'\\'&&path.back()!=L'/')path+=L'\\';
    return path+name;
}
inline std::wstring Parent(const std::wstring& file){
    const auto slash=file.find_last_of(L"\\/");
    return slash==std::wstring::npos?L".":file.substr(0,slash+1);
}
inline bool Regular(const std::wstring& path){
    if(path.empty())return false;const DWORD flags=GetFileAttributesW(path.c_str());
    return flags!=INVALID_FILE_ATTRIBUTES&&!(flags&FILE_ATTRIBUTE_DIRECTORY);
}
inline std::wstring File(const std::wstring& directory,const std::wstring& name,bool create=true){
    const auto logs=Join(directory,L"logs"),path=Join(logs,name);
    if(logs.empty()||path.empty())return {};
    if(!create)return path;
    if(CreateDirectoryW(logs.c_str(),nullptr))return path;
    const DWORD flags=GetFileAttributesW(logs.c_str());
    if(flags!=INVALID_FILE_ATTRIBUTES&&(flags&FILE_ATTRIBUTE_DIRECTORY))return path;
    // A read-only/invalid logs directory must not fail the mod. Keep this
    // fallback inside the same package; consumers independently check both.
    return Join(directory,name);
}
inline std::wstring FromFile(const std::wstring& file,const std::wstring& name,bool create=true){return file.empty()?std::wstring{}:File(Parent(file),name,create);}
inline std::vector<std::wstring> ReadCandidates(const std::wstring& directory,const std::wstring& name){
    std::vector<std::wstring> paths;const auto current=File(directory,name,false),legacy=Join(directory,name);
    if(!current.empty())paths.push_back(current);if(!legacy.empty()&&legacy!=current)paths.push_back(legacy);return paths;
}
inline std::wstring ModuleFile(const void* address){
    HMODULE module=nullptr;wchar_t file[32768]{};
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(address),&module))return {};
    const DWORD n=GetModuleFileNameW(module,file,32768);return n&&n<32768?std::wstring(file,n):std::wstring{};
}
inline bool Verbose(const std::wstring& directory){
    wchar_t value[8]{};const DWORD size=GetEnvironmentVariableW(L"BLOODMONEY_VR_VERBOSE",value,8);
    if(size==1&&value[0]==L'1')return true;
    const auto ini=Join(directory,L"mod.ini");return !ini.empty()&&GetPrivateProfileIntW(L"Diagnostics",L"VerboseTraces",0,ini.c_str())!=0;
}
inline bool VerboseModule(const void* address){const auto file=ModuleFile(address);return !file.empty()&&Verbose(Parent(file));}
inline std::wstring TraceFromFile(const std::wstring& file,const std::wstring& name){return !file.empty()&&Verbose(Parent(file))?FromFile(file,name):std::wstring{};}
inline bool Rotate(const std::wstring& path,std::uint64_t limit=LogLimit){
    if(path.empty()||path.size()+2>PathLimit||!limit)return false;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&info))return GetLastError()==ERROR_FILE_NOT_FOUND;
    if(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)return false;
    const auto size=(std::uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;if(size<limit)return true;
    const auto one=path+L".1",two=path+L".2";
    if(Regular(one)&&!MoveFileExW(one.c_str(),two.c_str(),MOVEFILE_REPLACE_EXISTING))return false;
    return MoveFileExW(path.c_str(),one.c_str(),MOVEFILE_REPLACE_EXISTING)!=FALSE;
}
inline std::wstring LegacyFallback(const std::wstring& path){
    auto parent=Parent(path);while(!parent.empty()&&(parent.back()==L'\\'||parent.back()==L'/'))parent.pop_back();
    const auto slash=parent.find_last_of(L"\\/");
    if(slash==std::wstring::npos||_wcsicmp(parent.substr(slash+1).c_str(),L"logs"))return {};
    const auto leaf=path.substr(path.find_last_of(L"\\/")+1);return Join(parent.substr(0,slash+1),leaf);
}
inline FILE* OpenLog(const std::wstring& path,std::uint64_t limit=LogLimit){
    const auto open=[&](const std::wstring& candidate)->FILE*{
        if(candidate.empty()||!Rotate(candidate,limit))return nullptr;
        FILE* file=_wfopen(candidate.c_str(),L"ab");if(file&&_fseeki64(file,0,SEEK_END)){std::fclose(file);return nullptr;}return file;
    };
    if(FILE* file=open(path))return file;return open(LegacyFallback(path));
}
// Persistent writers check just their buffered byte offset. Resolving the
// actual handle path and rotating occurs only after reaching the size limit.
inline bool Maintain(FILE*& file,std::uint64_t limit=LogLimit){
    if(!file)return false;const auto position=_ftelli64(file);if(position<0)return false;
    if(std::uint64_t(position)<limit)return true;
    const auto handle=reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(file)));wchar_t path[32768]{};
    const DWORD length=GetFinalPathNameByHandleW(handle,path,32768,FILE_NAME_NORMALIZED);
    if(!length||length>=32768)return false;
    std::fclose(file);file=nullptr;
    file=OpenLog(std::wstring(path,length),limit);return file!=nullptr;
}
inline SRWLOCK& LogLock(){static SRWLOCK lock=SRWLOCK_INIT;return lock;}
inline void Print(FILE*& file,const char* format,...){
    AcquireSRWLockExclusive(&LogLock());
    if(Maintain(file)){va_list args;va_start(args,format);std::vfprintf(file,format,args);va_end(args);std::fflush(file);}
    ReleaseSRWLockExclusive(&LogLock());
}
inline void Write(FILE*& file,const void* bytes,std::size_t count){
    AcquireSRWLockExclusive(&LogLock());
    if(Maintain(file)){std::fwrite(bytes,1,count,file);std::fflush(file);}
    ReleaseSRWLockExclusive(&LogLock());
}
inline HANDLE OpenLogHandle(std::wstring& path,std::uint64_t limit=LogLimit){
    const auto open=[&](const std::wstring& candidate){return !candidate.empty()&&Rotate(candidate,limit)?
        CreateFileW(candidate.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr):INVALID_HANDLE_VALUE;};
    HANDLE file=open(path);if(file!=INVALID_HANDLE_VALUE)return file;
    auto fallback=LegacyFallback(path);file=open(fallback);if(file!=INVALID_HANDLE_VALUE)path=std::move(fallback);return file;
}
inline bool Maintain(HANDLE& file,std::uint64_t limit=LogLimit){
    if(!file||file==INVALID_HANDLE_VALUE)return false;LARGE_INTEGER size{};
    if(!GetFileSizeEx(file,&size))return false;if(std::uint64_t(size.QuadPart)<limit)return true;
    wchar_t path[32768]{};const DWORD length=GetFinalPathNameByHandleW(file,path,32768,FILE_NAME_NORMALIZED);
    if(!length||length>=32768)return false;
    CloseHandle(file);file=INVALID_HANDLE_VALUE;
    std::wstring location(path,length);file=OpenLogHandle(location,limit);
    return file!=INVALID_HANDLE_VALUE;
}
inline bool StatusPaths(const std::wstring& directory,const std::wstring& name,std::wstring& path,std::wstring& temporary){
    path=File(directory,name);temporary=path.empty()?std::wstring{}:path+L".tmp";
    return !path.empty()&&temporary.size()<=PathLimit;
}
inline FILE* OpenStatus(const std::wstring& directory,const std::wstring& name,std::wstring& path,std::wstring& temporary){
    if(!StatusPaths(directory,name,path,temporary))return nullptr;
    if(FILE* file=_wfopen(temporary.c_str(),L"wb"))return file;
    const auto fallback=Join(directory,name);if(fallback.empty()||fallback==path)return nullptr;
    path=fallback;temporary=path+L".tmp";
    return temporary.size()<=PathLimit?_wfopen(temporary.c_str(),L"wb"):nullptr;
}
inline bool PublishStatus(const std::wstring& temporary,const std::wstring& path){
    if(temporary.empty()||path.empty())return false;
    if(MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
    const auto fallback=LegacyFallback(path),temp=fallback+L".tmp";
    return !fallback.empty()&&temp.size()<=PathLimit&&MoveFileExW(temporary.c_str(),temp.c_str(),MOVEFILE_REPLACE_EXISTING)&&
        MoveFileExW(temp.c_str(),fallback.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
}
}
