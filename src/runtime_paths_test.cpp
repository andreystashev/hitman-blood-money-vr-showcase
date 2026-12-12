#include "runtime_paths.hpp"
#include <cassert>
#include <string>

namespace {
void Write(const std::wstring& path,const std::string& bytes){FILE* file=_wfopen(path.c_str(),L"wb");assert(file);
    assert(std::fwrite(bytes.data(),1,bytes.size(),file)==bytes.size());std::fclose(file);}
std::string Read(const std::wstring& path){FILE* file=_wfopen(path.c_str(),L"rb");assert(file);std::string bytes;char chunk[256];
    for(std::size_t count;(count=std::fread(chunk,1,sizeof(chunk),file))!=0;)bytes.append(chunk,count);std::fclose(file);return bytes;}
}
int main(){
    wchar_t temp[32768]{},unique[MAX_PATH]{};assert(GetTempPathW(32768,temp)&&GetTempFileNameW(temp,L"vrp",0,unique));
    assert(DeleteFileW(unique)&&CreateDirectoryW(unique,nullptr));
    const auto folder=std::wstring(unique)+L"\\\u043f\u0430\u043f\u043a\u0430",logs=RuntimePaths::Join(folder,L"logs");assert(CreateDirectoryW(folder.c_str(),nullptr));
    assert(!RuntimePaths::Name(L"../outside.log")&&!RuntimePaths::Name(L"a\\b.log")&&!RuntimePaths::Name(L"a:stream"));
    assert(RuntimePaths::File(std::wstring(32700,L'x'),L"hands.log").empty());
    const auto legacy=RuntimePaths::Join(folder,L"hands-status.json");Write(legacy,"legacy");
    const auto status=RuntimePaths::File(folder,L"hands-status.json");assert(status==RuntimePaths::Join(logs,L"hands-status.json"));
    const auto candidates=RuntimePaths::ReadCandidates(folder,L"hands-status.json");assert(candidates.size()==2&&candidates[0]==status&&candidates[1]==legacy);
    assert(!RuntimePaths::Regular(status)&&RuntimePaths::Regular(legacy));
    std::wstring published,temporary;assert(RuntimePaths::StatusPaths(folder,L"hands-status.json",published,temporary));
    Write(status,"{\"pid\":123,\"phase\":\"starting\"}");Write(temporary,"{\"pid\":123");
    assert(Read(status)=="{\"pid\":123,\"phase\":\"starting\"}"); // Readers never see the incomplete update.
    Write(temporary,"{\"pid\":123,\"phase\":\"running\"}");assert(RuntimePaths::PublishStatus(temporary,status));
    assert(Read(status)=="{\"pid\":123,\"phase\":\"running\"}"&&Read(legacy)=="legacy");
    // A real directory may still reject a write (ACL or exclusive open). Test
    // actual Windows sharing denial without changing any user's permissions.
    HANDLE locked=CreateFileW(temporary.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);assert(locked!=INVALID_HANDLE_VALUE);
    std::wstring recovered,recoveredTemporary;FILE* fallbackStatus=RuntimePaths::OpenStatus(folder,L"hands-status.json",recovered,recoveredTemporary);
    assert(fallbackStatus&&recovered==legacy);std::fputs("root fallback",fallbackStatus);std::fclose(fallbackStatus);
    assert(RuntimePaths::PublishStatus(recoveredTemporary,recovered)&&Read(legacy)=="root fallback");CloseHandle(locked);assert(DeleteFileW(temporary.c_str()));
    const auto blockedLog=RuntimePaths::File(folder,L"blocked.log"),fallbackLog=RuntimePaths::Join(folder,L"blocked.log");
    locked=CreateFileW(blockedLog.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);assert(locked!=INVALID_HANDLE_VALUE);
    FILE* fallbackFile=RuntimePaths::OpenLog(blockedLog);assert(fallbackFile);std::fputs("fallback log",fallbackFile);std::fclose(fallbackFile);
    assert(Read(fallbackLog)=="fallback log");CloseHandle(locked);assert(DeleteFileW(blockedLog.c_str())&&DeleteFileW(fallbackLog.c_str()));
    const auto path=RuntimePaths::File(folder,L"runtime.log");FILE* file=RuntimePaths::OpenLog(path,64);assert(file);
    for(char value:{'a','b','c'}){const std::string text(64,value);assert(std::fwrite(text.data(),1,text.size(),file)==text.size());assert(RuntimePaths::Maintain(file,64));}
    assert(std::fwrite("d",1,1,file)==1);std::fclose(file);
    assert(Read(path)=="d"&&Read(path+L".1")==std::string(64,'c')&&Read(path+L".2")==std::string(64,'b'));
    assert(!RuntimePaths::Regular(path+L".3"));
    // Append opens at the existing end; an old partial log contributes to the
    // live size limit instead of allowing another whole limit to be written.
    Write(path,std::string(63,'e'));file=RuntimePaths::OpenLog(path,64);assert(file);
    assert(std::fwrite("f",1,1,file)==1&&RuntimePaths::Maintain(file,64));std::fclose(file);
    assert(Read(path).empty()&&Read(path+L".1")==std::string(63,'e')+"f");
    // Desktop launchers use native append handles. Their stdout pipe must not
    // let an inherited child disk handle continue growing a rotated file.
    const auto native=RuntimePaths::File(folder,L"native.log");HANDLE handle=CreateFileW(native.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,0,nullptr);
    assert(handle!=INVALID_HANDLE_VALUE);DWORD written=0;const std::string nativeBytes(64,'n');
    assert(WriteFile(handle,nativeBytes.data(),64,&written,nullptr)&&written==64&&RuntimePaths::Maintain(handle,64));CloseHandle(handle);
    assert(Read(native).empty()&&Read(native+L".1")==nativeBytes);
    // If logs is a regular file, use only the package root fallback. Never
    // create a directory elsewhere, remove the blocking file or migrate data.
    const auto fallbackFolder=RuntimePaths::Join(unique,L"fallback");assert(CreateDirectoryW(fallbackFolder.c_str(),nullptr));
    const auto blocker=RuntimePaths::Join(fallbackFolder,L"logs");Write(blocker,"keep");
    const auto fallback=RuntimePaths::File(fallbackFolder,L"reload-status.json");assert(fallback==RuntimePaths::Join(fallbackFolder,L"reload-status.json"));
    Write(fallback,"ready");assert(Read(blocker)=="keep");
    // Verbose traces are opt-in; absence of a trace file never disables the
    // gameplay subsystem. Environment changes affect this fixture only.
    wchar_t prior[32768]{};const DWORD priorSize=GetEnvironmentVariableW(L"BLOODMONEY_VR_VERBOSE",prior,32768);
    SetEnvironmentVariableW(L"BLOODMONEY_VR_VERBOSE",nullptr);assert(!RuntimePaths::Verbose(folder));
    assert(RuntimePaths::TraceFromFile(RuntimePaths::Join(folder,L"hands.ini"),L"debug.log").empty());
    const auto ini=RuntimePaths::Join(folder,L"mod.ini");assert(WritePrivateProfileStringW(L"Diagnostics",L"VerboseTraces",L"1",ini.c_str()));
    assert(RuntimePaths::Verbose(folder)&&!RuntimePaths::TraceFromFile(RuntimePaths::Join(folder,L"hands.ini"),L"debug.log").empty());
    SetEnvironmentVariableW(L"BLOODMONEY_VR_VERBOSE",priorSize&&priorSize<32768?prior:nullptr);
    for(const auto& entry:{status,legacy,path,path+L".1",path+L".2",native,native+L".1",ini})assert(DeleteFileW(entry.c_str()));
    assert(RemoveDirectoryW(logs.c_str())&&RemoveDirectoryW(folder.c_str()));
    assert(DeleteFileW(fallback.c_str())&&DeleteFileW(blocker.c_str())&&RemoveDirectoryW(fallbackFolder.c_str())&&RemoveDirectoryW(unique));
    std::puts("Runtime paths: atomic local status, legacy fallback, bounded logs and opt-in traces PASS");
}
