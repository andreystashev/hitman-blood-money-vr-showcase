#include "meta_runtime.hpp"
#include <cassert>
#include <cstdio>
#include <map>

int main(int argc,char** argv){
    using namespace MetaRuntime;assert(argc==2||argc==3);
    unsigned read32=0,read64=0;
    const auto directories=Discover([](const wchar_t* key)->std::wstring{
        return !_wcsicmp(key,L"OculusBase")?L" \"E:\\Meta with spaces\\\" ":L"";
    },[&](const wchar_t*,const wchar_t* value,REGSAM view)->std::wstring{
        if(!_wcsicmp(value,L"ImagePath"))return L"\"G:\\Meta service\\OVRServiceLauncher.exe\" -service";
        if(view==KEY_WOW64_32KEY){++read32;return L"F:\\Installed Meta";}
        ++read64;return L"f:/Installed Meta/"; // Same path in the other registry view.
    });
    assert(read32==1&&read64==1&&directories.size()==4);
    assert(directories[0]==L"E:\\Meta with spaces\\Support\\oculus-runtime");
    assert(directories[1]==L"F:\\Installed Meta\\Support\\oculus-runtime");
    assert(directories[2]==L"G:\\Meta service");
    assert(ServiceDirectory(L"F:\\With spaces\\OVRServiceLauncher.exe -service")==L"F:\\With spaces");
    assert(Normalize(L"relative\\Oculus").empty());
    assert(Normalize(L"\"D:/Meta/\"")==L"D:\\Meta");
    // Both architectures discover both registry views, even when the first is empty.
    const auto only64=Discover([](const wchar_t*){return std::wstring{};},
        [](const wchar_t*,const wchar_t* value,REGSAM view){return !_wcsicmp(value,L"Base")&&view==KEY_WOW64_64KEY?std::wstring(L"Z:\\Meta64 registry"):std::wstring{};});
    assert(only64[0]==L"Z:\\Meta64 registry\\Support\\oculus-runtime");

    const auto failed=TryLoad({L"E:\\Existing",L"C:\\Missing default"},false,
        [](const std::wstring& p){return p.rfind(L"E:",0)==0;},
        [](const std::wstring&)->HMODULE{return nullptr;},[]{return DWORD(ERROR_MOD_NOT_FOUND);});
    assert(!failed.module&&failed.fileFound&&failed.error==126);
    assert(failed.path==L"E:\\Existing\\LibOVRRT32_1.dll");
    assert(failed.message.find("DLL exists")!=std::string::npos&&failed.message.find("dependency")!=std::string::npos);
    assert(failed.message.find("[missing]")!=std::string::npos);

    wchar_t temp[MAX_PATH]{},root[MAX_PATH]{};
    assert(GetTempPathW(MAX_PATH,temp)&&GetTempFileNameW(temp,L"mrt",0,root));
    assert(DeleteFileW(root)&&CreateDirectoryW(root,nullptr));
    const auto alternate=std::wstring(root)+L"\\Meta \u0422\u0435\u0441\u0442 with spaces";
    assert(CreateDirectoryW(alternate.c_str(),nullptr));
    const auto target=alternate+L"\\"+Filename(sizeof(void*)==8);
    const auto count=MultiByteToWideChar(CP_UTF8,0,argv[1],-1,nullptr,0);assert(count>0);
    std::wstring fixture(count,L'\0');assert(MultiByteToWideChar(CP_UTF8,0,argv[1],-1,fixture.data(),count));
    assert(CopyFileW(fixture.c_str(),target.c_str(),TRUE));
    const auto missing=std::wstring(root)+L"\\uninstalled default";
    auto native=[](const std::wstring& p){return LoadLibraryExW(p.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);};
    const auto loaded=TryLoad({missing,alternate},sizeof(void*)==8,Exists,native,[]{return GetLastError();});
    assert(loaded.module&&loaded.error==0&&loaded.path==target);
    using Probe=int(*)();const auto probe=reinterpret_cast<Probe>(GetProcAddress(loaded.module,"MetaRuntimeFixture"));
    assert(probe&&probe()==169);assert(FreeLibrary(loaded.module));
    // The old single-path search fails for this very same working DLL.
    const auto old=TryLoad({missing},sizeof(void*)==8,Exists,native,[]{return GetLastError();});
    assert(!old.module&&!old.fileFound&&old.error==ERROR_MOD_NOT_FOUND);
    assert(DeleteFileW(target.c_str())&&RemoveDirectoryW(alternate.c_str())&&RemoveDirectoryW(root));
    std::puts("Meta runtime: registry views, discovery, dependency diagnostics and non-default Unicode DLL load PASS.");
    if(argc==3){
        assert(std::string(argv[2])=="--installed");
        const auto runtime=Load();std::puts(runtime.message.c_str());
        assert(runtime.module&&runtime.error==0);assert(FreeLibrary(runtime.module));
        std::puts("Installed Meta DLL load PASS (no session or compositor started).");
    }
}
