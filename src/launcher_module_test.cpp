#define wmain LauncherEntryNotInvoked
#include "launcher.cpp"
#undef wmain
#include <cassert>
#include <map>

namespace {
struct StartupMemory {
    std::map<std::uintptr_t,unsigned char> bytes;
    std::uintptr_t unreadable=0;unsigned reads=0;
    static constexpr DWORD Wrapper=0x12000000,Device=0x13000000,Table=0x14000000;
    const GameProfile::Kind kind=GameProfile::Kind::SteamPacked;
    std::uintptr_t Slot()const{return LauncherReadiness::ImageBase+GameAddress::Translate(kind,LauncherReadiness::RendererSlotRva);}
    template<class T>void Put(std::uintptr_t address,const T& value){
        const auto* source=reinterpret_cast<const unsigned char*>(&value);
        for(std::size_t i=0;i<sizeof(value);++i)bytes[address+i]=source[i];
    }
    bool Read(std::uintptr_t address,void* output,std::size_t size){
        ++reads;auto* destination=static_cast<unsigned char*>(output);
        for(std::size_t i=0;i<size;++i){
            const auto found=bytes.find(address+i);
            if(address+i==unreadable||found==bytes.end())return false;
            destination[i]=found->second;
        }
        return true;
    }
    auto Reader(){return [this](auto address,void* output,std::size_t size){return Read(address,output,size);};}
    void Complete(){
        Put(Slot(),Wrapper);Put(Wrapper+4,Device);Put(Device,Table);
        const DWORD methods[]{0x15000000,0x15000010,0x15000020};Put(Table,methods);
        for(const auto address:methods)Put(address,static_cast<unsigned char>(0xC3));
    }
};

bool StartupReadinessChecks(){
    using namespace LauncherReadiness;StartupMemory memory;Failure failure{};
    const auto probe=[&](bool window=true){return Probe(memory.kind,memory.Reader(),window,&failure);};
    // The executable may already have passed immutable ABI verification while
    // its first window/device is still being constructed. Never load DLLs then.
    assert(!probe(false)&&!std::strcmp(failure.reason,"game_window_not_ready")&&memory.reads==0);
    assert(!probe()&&!std::strcmp(failure.reason,"renderer_slot_unreadable"));
    memory.Put(memory.Slot(),DWORD(0));assert(!probe()&&!std::strcmp(failure.reason,"renderer_wrapper_unavailable"));
    memory.Put(memory.Slot(),StartupMemory::Wrapper);assert(!probe()&&!std::strcmp(failure.reason,"renderer_device_unreadable"));
    memory.Put(StartupMemory::Wrapper+4,DWORD(0));assert(!probe()&&!std::strcmp(failure.reason,"renderer_device_unavailable"));
    memory.Put(StartupMemory::Wrapper+4,StartupMemory::Device);assert(!probe()&&!std::strcmp(failure.reason,"device_vtable_unreadable"));
    memory.Put(StartupMemory::Device,DWORD(0));assert(!probe()&&!std::strcmp(failure.reason,"device_vtable_unavailable"));
    memory.Put(StartupMemory::Device,StartupMemory::Table);assert(!probe()&&!std::strcmp(failure.reason,"device_vtable_unreadable"));
    const DWORD methods[]{0x15000000,0x15000010,0x15000020};memory.Put(StartupMemory::Table,methods);
    assert(!probe()&&!std::strcmp(failure.reason,"device_method_unreadable"));
    memory.Complete();assert(probe()&&!std::strcmp(failure.reason,"ready"));
    memory.unreadable=methods[1];assert(!probe()&&!std::strcmp(failure.reason,"device_method_unreadable"));memory.unreadable=0;
    memory.Put(StartupMemory::Device,DWORD(0xFFFFFFFC));assert(!probe()&&!std::strcmp(failure.reason,"device_vtable_unavailable"));memory.Complete();
    assert(!Probe(GameProfile::Kind::Unknown,memory.Reader(),true,&failure)&&!std::strcmp(failure.reason,"renderer_slot_unmapped"));

    DWORD tick=0;unsigned pauses=0;
    auto clock=[&](){return tick;};auto alive=[](){return true;};auto window=[](){return true;};
    auto pause=[&](DWORD milliseconds){assert(milliseconds&&milliseconds<=25);tick+=milliseconds;++pauses;};
    assert(Poll(memory.kind,0,memory.Reader(),window,clock,alive,pause,&failure)&&pauses==0);
    memory.Put(StartupMemory::Wrapper+4,DWORD(0));
    assert(!Poll(memory.kind,55,memory.Reader(),window,clock,alive,pause,&failure));
    assert(tick==55&&pauses==3&&!failure.exited&&!std::strcmp(failure.reason,"renderer_device_unavailable"));
    memory.Complete();tick=0;pauses=0;
    assert(!Poll(memory.kind,55,memory.Reader(),[](){return false;},clock,alive,pause,&failure));
    assert(tick==55&&pauses==3&&!std::strcmp(failure.reason,"game_window_not_ready"));
    tick=0;pauses=0;const auto reads=memory.reads;
    assert(!Poll(memory.kind,100,memory.Reader(),window,clock,[](){return false;},pause,&failure));
    assert(failure.exited&&memory.reads==reads&&!pauses);
    memory.Put(StartupMemory::Wrapper+4,DWORD(0));
    assert(!Poll(memory.kind,100,memory.Reader(),window,clock,[&](){return tick<25;},pause,&failure));
    assert(tick==25&&pauses==1&&failure.exited&&!std::strcmp(failure.reason,"process_exited"));
    tick=0;pauses=0;
    const auto createDevice=[&](DWORD milliseconds){pause(milliseconds);if(tick>=50)memory.Complete();};
    assert(Poll(memory.kind,100,memory.Reader(),[&](){return tick>=75;},clock,alive,createDevice,&failure));
    assert(tick==75&&pauses==3&&!failure.exited);
    memory.Put(StartupMemory::Wrapper+4,DWORD(0));tick=0xFFFFFFF0u;pauses=0;
    const auto wrapCreate=[&](DWORD milliseconds){pause(milliseconds);if(pauses==2)memory.Complete();};
    assert(Poll(memory.kind,55,memory.Reader(),window,clock,alive,wrapCreate,&failure));
    assert(tick==34&&pauses==2&&!failure.exited);
    return true;
}

void LoaderReadinessChecks(){
    DWORD tick=0;unsigned probes=0;
    const auto clock=[&](){return tick;};
    const auto pause=[&](DWORD ms){assert(ms>0&&ms<=25);tick+=ms;};
    const auto alive=[](){return true;};
    const DWORD states[]{ERROR_PARTIAL_COPY,ERROR_BAD_LENGTH,ERROR_NO_MORE_FILES,ERROR_NOT_READY,ERROR_SUCCESS};
    assert(WaitForModules(5000,[&](){return states[probes++];},alive,clock,pause)==ERROR_SUCCESS);
    assert(probes==5&&tick==100);
    tick=probes=0;
    assert(WaitForModules(5000,[&]()->DWORD{++probes;return ERROR_ACCESS_DENIED;},alive,clock,pause)==ERROR_ACCESS_DENIED);
    assert(probes==1&&tick==0);
    tick=probes=0;
    const auto pending=[&]()->DWORD{++probes;return ERROR_PARTIAL_COPY;};
    assert(WaitForModules(54,pending,alive,clock,pause)==ERROR_PARTIAL_COPY&&probes==4&&tick==54);
    tick=probes=0;
    assert(WaitForModules(54,pending,[&](){return tick<25;},clock,pause)==ERROR_PROCESS_ABORTED&&probes==1);
}
}

bool SteamSelectionChecks() {
    using SteamLaunch::Candidate;
    using SteamLaunch::State;
    const std::wstring expected=L"D:\\ExampleSteam\\steamapps\\common\\Hitman Blood Money\\HitmanBloodMoney.exe";
    const FILETIME started{200,1},fresh{201,1},stale{199,1};
    const auto waiting=SteamLaunch::Select({},expected,started);
    if(waiting.state!=State::Waiting||waiting.pid)return false;
    const Candidate correct{42,expected,fresh};
    const auto selected=SteamLaunch::Select({correct},expected,started);
    if(selected.state!=State::Ready||selected.pid!=42)return false;
    auto alternate=correct;alternate.path=L"\\\\?\\d:/ExampleSteam/steamapps/common/Hitman Blood Money/HitmanBloodMoney.exe";
    if(SteamLaunch::Select({alternate},expected,started).state!=State::Ready)return false;
    auto old=correct;old.created=stale;
    if(SteamLaunch::Select({old},expected,started).state!=State::Rejected)return false;
    auto foreign=correct;foreign.path=L"D:\\OtherInstall\\HitmanBloodMoney.exe";
    if(SteamLaunch::Select({foreign},expected,started).state!=State::Rejected)return false;
    auto second=correct;second.pid=43;
    if(SteamLaunch::Select({correct,second},expected,started).state!=State::Rejected)return false;
    if(SteamLaunch::Select({correct,foreign},expected,started).state!=State::Rejected)return false;
    if(SteamLaunch::Select({correct,old},expected,started).state!=State::Rejected)return false;
    auto invalid=correct;invalid.pid=0;
    return SteamLaunch::Select({invalid},expected,started).state==State::Rejected;
}

bool DirectSelectionChecks() {
    using SteamLaunch::Candidate;
    using SteamLaunch::State;
    const std::wstring expected=L"D:\\ExampleRetail\\BloodMoney\\HitmanBloodMoney.exe";
    const FILETIME started{200,1},fresh{201,1},stale{199,1};
    const Candidate bootstrap{41,expected,fresh},child{42,expected,fresh};
    if(DirectLaunch::Select({},expected,started).state!=State::Waiting)return false;
    // Parent/child overlap must WAIT, never inject into an arbitrary PID.
    const auto overlap=DirectLaunch::Select({bootstrap,child},expected,started);
    if(overlap.state!=State::Waiting||overlap.pid)return false;
    const auto ready=DirectLaunch::Select({child},expected,started);
    if(ready.state!=State::Ready||ready.pid!=42)return false;
    auto old=child;old.created=stale;
    if(DirectLaunch::Select({old},expected,started).state!=State::Rejected)return false;
    auto foreign=child;foreign.path=L"D:\\OtherInstall\\HitmanBloodMoney.exe";
    if(DirectLaunch::Select({child,foreign},expected,started).state!=State::Rejected)return false;
    auto invalid=child;invalid.pid=0;
    return DirectLaunch::Select({invalid},expected,started).state==State::Rejected;
}

int wmain(int argc,wchar_t** argv) {
    if(argc!=3)return 1;
    if(!SteamSelectionChecks())return 10;
    if(!DirectSelectionChecks())return 11;
    if(!StartupReadinessChecks())return 12;
    LoaderReadinessChecks();
    const DWORD pid=GetCurrentProcessId();
    const std::wstring expected=argv[1],other=argv[2];
    const auto inspect=[&](){
        ModuleRequest request(expected);
        assert(InspectModules(pid,&request,1)==ERROR_SUCCESS);
        return request.existing;
    };
    if(inspect()!=ExistingModule::Missing)return 2;
    HMODULE first=LoadLibraryW(expected.c_str());
    if(!first)return 3;
    if(inspect()!=ExistingModule::SamePath){FreeLibrary(first);return 4;}
    HMODULE second=LoadLibraryW(other.c_str());
    if(!second){FreeLibrary(first);return 5;}
    const bool rejected=inspect()==ExistingModule::OtherPath;
    FreeLibrary(second);
    const bool recovered=inspect()==ExistingModule::SamePath;
    FreeLibrary(first);
    const bool missing=inspect()==ExistingModule::Missing;
    const bool passed=rejected&&recovered&&missing;
    std::puts(passed?"Native launcher Steam identity, loader and device startup readiness, and duplicate-module tests passed."
        :"Native launcher duplicate-module tests failed.");
    return passed?0:6;
}
