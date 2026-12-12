#include "performance_log.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <cstdio>
namespace fs=std::filesystem;
namespace {
void Write(const fs::path& path,const std::string& text){std::ofstream out(path,std::ios::binary);out<<text;assert(out.good());}
std::string Read(const fs::path& path){std::ifstream in(path,std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};}
}
int main(){
    using namespace PerformanceLog;
    for(const std::string bytes:{"{}","{\"nested\":{\"pid\":77}}","{\"pid\":77,\"x\":}","{\"pid\":77} trailing","{\"pid\":77,\"pid\":78}","{\"pid\":-77}","{\"pid\":77.0}","{\"pid\":077}","{\"pid\":18446744073709551616}"}){
        std::uint64_t value=0;assert(!Json(bytes).Unsigned("pid",value));
    }
    const std::string spaced="{\n \"pid\":77, \"label\":\"space and \\\"quote\\\"\", \"v\":[true,null,-2.5e-3]}\n";
    std::uint64_t value=0;assert(Json(spaced).Unsigned("pid",value)&&value==77);
    assert(Compact(spaced).find('\n')==std::string::npos&&Compact(spaced).find("space and")!=std::string::npos);
    wchar_t parent[MAX_PATH]{},unique[MAX_PATH]{};assert(GetTempPathW(MAX_PATH,parent));
    assert(GetTempFileNameW(parent,L"bml",0,unique)&&DeleteFileW(unique)&&CreateDirectoryW(unique,nullptr));
    const fs::path root=unique;fs::create_directory(root/L"logs");
    Write(root/L"mod.ini","[Diagnostics]\nPerformanceLogging=0\n");
    Recorder recorder;recorder.Tick(root.wstring(),77);assert(recorder.Path().empty());
    const auto camera="{\"pid\":77,\"updatedTick\":"+std::to_string(GetTickCount())+",\"captureHz\":72}";
    Write(root/L"logs"/L"camera-status.json",camera);
    Write(root/L"logs"/L"BloodMoneyVR-status.json","{\n\"gamePid\":77,\"renderMode\":\"scene\"\n}");
    Write(root/L"logs"/L"hands-status.json","{\"pid\":88,\"updatedTick\":1}");
    Write(root/L"launcher.ini","[Launcher]\nRenderer=DXVK\n");
    const auto nativeD3D=LoadLibraryExW(L"d3d9.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);assert(nativeD3D);
    Write(root/L"mod.ini","[Diagnostics]\nPerformanceLogging=1\n");recorder.Tick(root.wstring(),77);
    const fs::path first=recorder.Path();const auto bytes=Read(first);
    assert(bytes.find("\"configuredRenderer\":\"DXVK\"")!=std::string::npos&&bytes.find("\"camera\":{\"pid\":77")!=std::string::npos);
    assert(bytes.find("\"renderer\":\"Original\"")!=std::string::npos); // actual loaded module wins over an edited INI
    assert(bytes.find("\"gameExe\":")!=std::string::npos&&bytes.find("\"gameExeSha256\":")!=std::string::npos&&bytes.find("\"gameProfile\":")!=std::string::npos);
    assert(bytes.find("\"meta\":{\"gamePid\":77")!=std::string::npos&&bytes.find("\"hands\":null")!=std::string::npos);
    assert(std::count(bytes.begin(),bytes.end(),'\n')==2); // exactly two JSONL records
    recorder.Tick(root.wstring(),77);assert(Read(first)==bytes); // sample interval
    Write(root/L"mod.ini","[Diagnostics]\nPerformanceLogging=0\n");recorder.Tick(root.wstring(),77);
    const auto closed=Read(first);assert(closed.find("\"reason\":\"disabled\"")!=std::string::npos);
    Write(root/L"launcher.ini","[Launcher]\nRenderer=Original\n");Write(root/L"mod.ini","[Diagnostics]\nPerformanceLogging=1\n");
    recorder.Tick(root.wstring(),77);const fs::path second=recorder.Path();assert(second!=first&&Read(first)==closed);
    assert(Read(second).find("\"configuredRenderer\":\"Original\"")!=std::string::npos);
    Write(root/L"mod.ini","[Diagnostics]\nPerformanceLogging=0\n");recorder.Tick(root.wstring(),77);
    Write(root/L"logs"/L"camera-status.json","{\"pid\":77,\"updatedTick\":1}");
    assert(Snapshot(root.wstring(),L"camera-status.json","pid",77,10000,true)=="null");
    // Bound disk growth without truncating past sessions or reopening forever.
    Write(root/L"mod.ini","[Diagnostics]\nPerformanceLogging=1\nPerformanceMaxMegabytes=1\n");
    const auto start=GetTickCount64();
    for(unsigned i=0;i<24;++i){
        const auto now=start+i*1000;
        Write(root/L"logs"/L"camera-status.json","{\"pid\":77,\"updatedTick\":"+std::to_string(DWORD(now))+",\"padding\":\""+std::string(60000,'x')+"\"}");
        recorder.Tick(root.wstring(),77,now);
    }
    const fs::path bounded=recorder.Path();const auto boundedBytes=Read(bounded);
    assert(boundedBytes.find("\"reason\":\"size_limit\"")!=std::string::npos&&boundedBytes.size()<1024*1024+128);
    recorder.Tick(root.wstring(),77,start+25000);assert(Read(bounded)==boundedBytes);
    assert(Read(first)==closed);
    Write(root/L"logs"/L"camera-status.json","{\"pid\":77,\"updatedTick\":10000,\"x\":}");
    assert(Snapshot(root.wstring(),L"camera-status.json","pid",77,10000,true)=="null");
    // Cleanup is restricted to the unique fixture directory we created above.
    assert(FreeLibrary(nativeD3D));
    assert(root.parent_path()==(fs::path(parent)/L"fixture").parent_path()&&root.filename().wstring().find(L"bml")==0);fs::remove_all(root);
    std::puts("Performance logging: disabled, per-session renderer identity, PID/freshness/JSON validation, compact JSONL, rate limit and live toggle PASS.");
}
