#include "hands_input_ipc.hpp"
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <memory>

namespace {
struct Resources {
    HANDLE game=nullptr,mapping=nullptr;
    HandsInputIPC::SharedInput* shared=nullptr;
    ~Resources() {
        if(shared)UnmapViewOfFile(shared);
        if(mapping)CloseHandle(mapping);
        if(game)CloseHandle(game);
    }
};
class TestSink final:public HandsInput::Sink {
    bool held[HandsInput::MouseMiddle+1]{};
public:
    bool Ready()const override{return true;}
    bool PhysicalDown(HandsInput::Code)const override{return false;}
    bool Emit(const HandsInput::Event& event)override {
        INPUT ignored{};if(!HandsInput::EncodeEvent(event,ignored))return false;
        if(event.kind==HandsInput::Event::Kind::Digital)held[event.code]=event.down;
        return true; // Deliberately never calls SendInput or installs hooks.
    }
    uint32_t OwnedCount()const {
        uint32_t result=0;for(bool down:held)if(down)++result;return result;
    }
};
bool ParsePid(const wchar_t* text,DWORD& pid) {
    if(!text||!*text)return false;
    for(const wchar_t* character=text;*character;++character)
        if(*character<L'0'||*character>L'9')return false;
    errno=0;
    wchar_t* end=nullptr;const unsigned long value=std::wcstoul(text,&end,10);
    if(errno==ERANGE||end==text||*end||!value)return false;
    pid=static_cast<DWORD>(value);return true;
}
bool Claim(HandsInputIPC::SharedInput& shared,DWORD pid) {
    const LONG previous=InterlockedCompareExchange(&shared.hostPid,static_cast<LONG>(pid),0);
    if(!previous||static_cast<DWORD>(previous)==pid)return true;
    HANDLE other=OpenProcess(SYNCHRONIZE,FALSE,static_cast<DWORD>(previous));
    bool exited=false;
    if(other) {exited=WaitForSingleObject(other,0)==WAIT_OBJECT_0;CloseHandle(other);}
    else exited=GetLastError()==ERROR_INVALID_PARAMETER;
    return exited&&InterlockedCompareExchange(&shared.hostPid,static_cast<LONG>(pid),previous)==previous;
}
HandsInputIPC::StatsPayload Status(const HandsInput::Engine& engine,const HandsInput::Win32Sink* native,
    const TestSink* test,HandsInputIPC::ExitReason exit,uint32_t frameTick,uint32_t releaseCount) {
    HandsInputIPC::StatsPayload out{};const auto& stats=engine.Status();
    out.events=stats.events;out.failures=stats.failures;out.gatedTicks=stats.gatedTicks;
    out.mouseSteps=stats.mouseSteps;out.releasesPreservingPhysical=stats.releasesPreservingPhysical;
    for(unsigned i=0;i<2;++i)if(stats.armed[i])out.armedMask|=1u<<i;
    for(unsigned i=0;i<HandsInput::ActionCount;++i)if(stats.held[i])out.heldMask|=1u<<i;
    out.inputReady=exit==HandsInputIPC::ExitReason::Running && (test||(native&&native->Ready()));
    out.nativeError=native?native->Error():0;out.exitReason=static_cast<uint32_t>(exit);
    out.releaseCount=releaseCount;out.testOwnedCount=test?test->OwnedCount():0;
    out.activeFrameTick=frameTick;out.reserved[0]=GetCurrentProcessId();
    out.reserved[1]=stats.menuHeldMask;out.reserved[2]=stats.menuActive?1:0;return out;
}
int Serve(DWORD gamePid,bool testing) {
    Resources resources;
    resources.game=OpenProcess(SYNCHRONIZE,FALSE,gamePid);
    if(!resources.game)return 2;
    wchar_t name[96]{};if(!HandsInputIPC::MappingName(gamePid,name,96))return 2;
    resources.mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
    if(!resources.mapping)return 2;
    resources.shared=static_cast<HandsInputIPC::SharedInput*>(MapViewOfFile(resources.mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(HandsInputIPC::SharedInput)));
    if(!resources.shared||!HandsInputIPC::Compatible(*resources.shared,gamePid))return 2;
    auto& shared=*resources.shared;const DWORD helperPid=GetCurrentProcessId();
    if(!Claim(shared,helperPid))return 3;
    // The previous helper can have died during an odd seqlock write. It is
    // proven absent before this claim; only the new owner repairs its stream.
    InterlockedExchange(&shared.statsSequence,0);
    HandsInputIPC::StatsPayload starting{};starting.reserved[0]=helperPid;
    HandsInputIPC::PublishStats(shared,starting,GetTickCount());

    HandsInput::Config config{};
    if(!testing) {
        wchar_t ini[MAX_PATH]{};const DWORD chars=GetModuleFileNameW(nullptr,ini,MAX_PATH);
        if(chars&&chars<MAX_PATH) {
            if(wchar_t* separator=std::wcsrchr(ini,L'\\')) {
                const size_t offset=static_cast<size_t>(separator-ini)+1;
                if(offset+10<MAX_PATH)std::wcscpy(ini+offset,L"hands.ini");
                else ini[0]=0;
            } else ini[0]=0;
        } else ini[0]=0;
        HandsInput::LoadConfig(ini,config);
    }
    // The game sends the live smooth-turn axis. Native snap already owns its
    // steps in the game and must remain switchable while this helper is alive.
    config.nativeSnapTurn=false;
    config.snapTurn=false;
    // The input owner is separate from the game so process/crash notification
    // arrives while this engine and its hooks are still alive to release holds.
    HandsInput::Win32Sink native(gamePid);TestSink test;
    if(!testing)native.Initialize();
    HandsInput::Sink& sink=testing?static_cast<HandsInput::Sink&>(test):static_cast<HandsInput::Sink&>(native);
    HandsInput::Engine engine(sink,config);
    HandsInputIPC::ExitReason exit=HandsInputIPC::ExitReason::Running;
    uint32_t frameTick=0;
    HandsInputIPC::FramePayload cached{};bool hasCached=false;
    for(;;) {
        if(WaitForSingleObject(resources.game,0)!=WAIT_TIMEOUT) {exit=HandsInputIPC::ExitReason::GameGone;break;}
        if(!HandsInputIPC::Compatible(shared,gamePid)) {exit=HandsInputIPC::ExitReason::InvalidMapping;break;}
        if(static_cast<DWORD>(InterlockedCompareExchange(&shared.hostPid,0,0))!=helperPid) {exit=HandsInputIPC::ExitReason::ClaimLost;break;}
        if(InterlockedCompareExchange(&shared.shutdown,0,0)) {exit=HandsInputIPC::ExitReason::Shutdown;break;}
        HandsInputIPC::FramePayload sample{};const bool stable=HandsInputIPC::ReadFrame(shared,sample);
        if(stable) {cached=sample;hasCached=true;}
        else if(hasCached)sample=cached;
        const DWORD heartbeat=static_cast<DWORD>(InterlockedCompareExchange(&shared.producerHeartbeatTick,0,0));
        // Read time after both shared snapshots; a producer can advance its tick
        // while we read, and an earlier timestamp would underflow on subtraction.
        const DWORD now=GetTickCount();
        if(now-heartbeat>HandsInputIPC::ProducerTimeoutMs) {exit=HandsInputIPC::ExitReason::ProducerStale;break;}
        HandsInput::Gates gates=HandsInputIPC::Gates(sample);
        // A torn read is not tracking loss. Keep the last stable snapshot with
        // its original pose/frame timestamps; Engine still releases at 100 ms.
        // Stable invalid/disabled samples immediately replace this cache.
        if(!hasCached)gates={};
        if(!testing) {
            DWORD focused=0;GetWindowThreadProcessId(GetForegroundWindow(),&focused);
            gates.focused=gates.focused&&focused==gamePid;
        }
        engine.Tick(sample.frame,gates,now);frameTick=sample.frame.tick;
        HandsInputIPC::PublishStats(shared,Status(engine,testing?nullptr:&native,testing?&test:nullptr,
            exit,frameTick,0),GetTickCount());
        Sleep(5);
    }
    engine.ReleaseAll();
    // Failed native release remains owned, so retry while hooks/messages are
    // still available. Do not send blanket key-up events for user-held keys.
    for(unsigned attempt=0;attempt<3;++attempt) {sink.Poll();engine.ReleaseAll();Sleep(5);}
    HandsInputIPC::PublishStats(shared,Status(engine,testing?nullptr:&native,testing?&test:nullptr,
        exit,frameTick,1),GetTickCount());
    InterlockedCompareExchange(&shared.hostPid,0,static_cast<LONG>(helperPid));
    return 0;
}
}
int wmain(int argc,wchar_t** argv) {
    if(argc==2&&!std::wcscmp(argv[1],L"--help")) {
        std::puts("TouchInput.exe --serve GAMEPID: separate physical Touch keyboard/mouse input owner.");return 0;
    }
    if(argc==2&&!std::wcscmp(argv[1],L"--test-child")) {
        // Only the offline lifecycle fixture launches this inert process.
        for(;;)Sleep(1000);
    }
    DWORD gamePid=0;
    if((argc!=3&&argc!=4)||std::wcscmp(argv[1],L"--serve")||!ParsePid(argv[2],gamePid)||
        (argc==4&&std::wcscmp(argv[3],L"--test-sink")))return 64;
    return Serve(gamePid,argc==4);
}
