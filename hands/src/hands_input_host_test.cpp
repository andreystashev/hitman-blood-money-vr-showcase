#include "hands_input_ipc.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <stdexcept>

namespace {
int assertions=0;
void Check(bool pass,const char* text) {
    ++assertions;if(!pass)throw std::runtime_error(std::string(text)+" (Win32 "+std::to_string(GetLastError())+")");
}
bool Launch(const wchar_t* exe,const std::wstring& arguments,PROCESS_INFORMATION& process) {
    std::wstring command=L"\""+std::wstring(exe)+L"\" "+arguments;
    STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;
    return CreateProcessW(exe,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process)!=FALSE;
}
void CloseProcess(PROCESS_INFORMATION& process) {
    if(process.hProcess) {
        // These are only this test's inert fixtures or --test-sink helpers.
        if(WaitForSingleObject(process.hProcess,0)==WAIT_TIMEOUT) {
            TerminateProcess(process.hProcess,77);WaitForSingleObject(process.hProcess,1000);
        }
        CloseHandle(process.hProcess);
    }
    if(process.hThread)CloseHandle(process.hThread);process={};
}
struct Fixture {
    const wchar_t* executable;
    PROCESS_INFORMATION game{},host{};
    HANDLE mapping=nullptr;
    HandsInputIPC::SharedInput* shared=nullptr;
    explicit Fixture(const wchar_t* exe,bool odd=false):executable(exe) {
        try {
        Check(Launch(exe,L"--test-child",game),"inert game process launched");
        wchar_t name[96]{};Check(HandsInputIPC::MappingName(game.dwProcessId,name,96),"mapping name");
        mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(HandsInputIPC::SharedInput),name);
        Check(mapping&&GetLastError()!=ERROR_ALREADY_EXISTS,"fresh input mapping allocated");
        shared=static_cast<HandsInputIPC::SharedInput*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(HandsInputIPC::SharedInput)));
        Check(shared!=nullptr,"input mapping opened");HandsInputIPC::Initialize(*shared,game.dwProcessId,GetTickCount());
        if(odd) {shared->statsSequence=1;shared->stats.events=0xffffffff;}
        Publish(false);
        const std::wstring args=L"--serve "+std::to_wstring(game.dwProcessId)+L" --test-sink";
        Check(Launch(exe,args,host),"input helper with mock-only sink launched");
        Check(WaitStatus(false),"neutral input arms both hands through actual helper process");
        } catch(...) {Close();throw;}
    }
    ~Fixture() {Close();}
    void Close() {
        if(shared)InterlockedExchange(&shared->shutdown,1);
        if(host.hProcess)WaitForSingleObject(host.hProcess,2000);
        CloseProcess(host);CloseProcess(game);
        if(shared)UnmapViewOfFile(shared);if(mapping)CloseHandle(mapping);
        shared=nullptr;mapping=nullptr;
    }
    void Publish(bool held,bool staleFrame=false,bool menu=false,bool wake=false) {
        const DWORD now=GetTickCount(),stamp=staleFrame?now-200:now;
        Hands::TrackingFrame frame{};frame.tick=stamp;frame.present=frame.mounted=true;
        frame.head.tick=stamp;frame.head.orientationValid=frame.head.positionValid=true;
        for(auto& hand:frame.hands) {
            hand.inputValid=hand.pose.orientationValid=hand.pose.positionValid=true;hand.pose.tick=stamp;
        }
        if(held) {frame.hands[0].stick[1]=1;frame.hands[1].trigger=1;}
        HandsInput::Gates gates{true,true,!menu&&!wake,menu,wake};gates.requiemWake=wake;
        HandsInputIPC::PublishFrame(*shared,frame,gates,now);
    }
    bool WaitMode(bool menu,bool held,bool blocked=false) {
        const DWORD start=GetTickCount();
        while(GetTickCount()-start<2000) {
            Publish(held,false,menu);HandsInputIPC::StatsPayload stats{};
            if(HandsInputIPC::ReadStats(*shared,stats)&&stats.reserved[0]==host.dwProcessId&&stats.inputReady&&
                stats.reserved[2]==(menu?1u:0u)&&stats.armedMask==(blocked?0u:3u)&&
                stats.testOwnedCount==((held&&!blocked)?2u:0u)&&
                stats.heldMask==(!menu&&held&&!blocked?17u:0u)&&
                stats.reserved[1]==(menu&&held&&!blocked?65u:0u))return true;
            if(WaitForSingleObject(host.hProcess,0)!=WAIT_TIMEOUT)return false;
            Sleep(5);
        }
        return false;
    }
    bool WaitStatus(bool held,bool staleFrame=false) {
        const DWORD start=GetTickCount();
        while(GetTickCount()-start<2000) {
            Publish(held,staleFrame);HandsInputIPC::StatsPayload stats{};
            if(HandsInputIPC::ReadStats(*shared,stats)&&stats.reserved[0]==host.dwProcessId&&stats.inputReady &&
                (held&&!staleFrame ? stats.testOwnedCount==2&&stats.heldMask==17 :
                    stats.testOwnedCount==0&&stats.heldMask==0&&
                    (staleFrame?stats.armedMask==0:stats.armedMask==3)))return true;
            if(WaitForSingleObject(host.hProcess,0)!=WAIT_TIMEOUT)return false;
            Sleep(5);
        }
        return false;
    }
    bool WaitWake(bool held){
        const DWORD start=GetTickCount();
        while(GetTickCount()-start<2000){
            Publish(held,false,false,true);HandsInputIPC::StatsPayload stats{};
            if(HandsInputIPC::ReadStats(*shared,stats)&&GetTickCount()-start>=30&&
               static_cast<std::int32_t>(stats.activeFrameTick-start)>=20&&stats.inputReady&&stats.armedMask==3&&
               stats.heldMask==0&&stats.reserved[1]==0&&stats.testOwnedCount==0)return true;
            Sleep(5);
        }
        return false;
    }
    void Press() {Check(WaitStatus(true),"mock helper owns W and LMB after tracked controller press");}
    void Contention() {
        HandsInputIPC::StatsPayload stats{};bool observed=false;DWORD sourceTick=0;
        for(unsigned attempt=0;attempt<3&&!observed;++attempt){
            Press();const LONG before=InterlockedCompareExchange(&shared->hostHeartbeatTick,0,0);
            InterlockedIncrement(&shared->producerSequence); // Interrupted producer write, odd sequence.
            const DWORD start=GetTickCount();
            while(GetTickCount()-start<80){
                const auto beat=InterlockedCompareExchange(&shared->hostHeartbeatTick,0,0);
                if(beat!=before&&HandsInputIPC::ReadStats(*shared,stats)&&GetTickCount()-stats.activeFrameTick<100){
                    Check(stats.heldMask==17&&stats.testOwnedCount==2&&stats.armedMask==3,
                        "a helper tick during fresh seqlock contention preserves held input and arming");
                    sourceTick=stats.activeFrameTick;observed=true;break;
                }
                Sleep(1);
            }
            if(!observed){InterlockedIncrement(&shared->producerSequence);Check(WaitStatus(false),"neutral recovery after scheduler missed the fresh contention window");}
        }
        Check(observed,"helper must run inside a fresh cached-frame window");
        const DWORD expiryStart=GetTickCount();bool expired=false;
        while(GetTickCount()-expiryStart<1000){
            // Keep the producer alive without making its torn sample readable.
            InterlockedExchange(&shared->producerHeartbeatTick,static_cast<LONG>(GetTickCount()));
            if(HandsInputIPC::ReadStats(*shared,stats)&&GetTickCount()-sourceTick>100&&
                stats.activeFrameTick==sourceTick&&stats.heldMask==0&&stats.testOwnedCount==0&&stats.armedMask==0&&stats.inputReady){expired=true;break;}
            Sleep(1);
        }
        Check(expired,"cached frame cannot extend tracking validity: held inputs release after 100 ms");
        Check(WaitForSingleObject(host.hProcess,0)==WAIT_TIMEOUT,"contention frame timeout does not kill live helper");
        InterlockedIncrement(&shared->producerSequence); // Producer resumes an even stream.
        Check(WaitStatus(false),"neutral sample re-arms after cached frame ages out");
        Press();
    }
    void Exit(HandsInputIPC::ExitReason expected) {
        Check(WaitForSingleObject(host.hProcess,3000)==WAIT_OBJECT_0,"input owner exits promptly");
        DWORD code=99;GetExitCodeProcess(host.hProcess,&code);Check(code==0,"input helper exits successfully");
        HandsInputIPC::StatsPayload stats{};Check(HandsInputIPC::ReadStats(*shared,stats),"final helper status readable after process exit");
        Check(stats.reserved[0]==host.dwProcessId,"final status identity matches this helper process");
        Check(stats.exitReason==static_cast<uint32_t>(expected),"helper reports specific exit condition");
        Check(stats.releaseCount==1&&stats.testOwnedCount==0&&stats.heldMask==0&&stats.armedMask==0&&!stats.inputReady,
            "helper releases its own input before writing final exit status");
        Check(stats.reserved[1]==0&&stats.reserved[2]==0,"helper exit also releases menu keys/click and clears menu mode");
        Check(shared->hostPid==0,"exited helper releases IPC producer claim");
    }
};
void WireChecks() {
    HandsInputIPC::SharedInput shared{};const DWORD pid=1234;
    HandsInputIPC::Initialize(shared,pid,77);Check(HandsInputIPC::Compatible(shared,pid),"input wire magic/version/size/pid compatible");
    Check(!HandsInputIPC::Compatible(shared,pid+1),"wrong PID rejected");
    Hands::TrackingFrame frame{};frame.tick=77;frame.hands[1].buttons=0x1234;
    HandsInputIPC::PublishFrame(shared,frame,{true,false,true},78);
    HandsInputIPC::FramePayload copy{};Check(HandsInputIPC::ReadFrame(shared,copy)&&copy.frame.hands[1].buttons==0x1234&&
        copy.gates==(HandsInputIPC::Enabled|HandsInputIPC::Gameplay|HandsInputIPC::SuppressNativeInventory)&&shared.producerHeartbeatTick==78,"frame seqlock and fixed gate mask round trip");
    HandsInputIPC::PublishFrame(shared,frame,{true,true,false,true},79);
    Check(HandsInputIPC::ReadFrame(shared,copy)&&copy.gates==(HandsInputIPC::Enabled|HandsInputIPC::Focused|HandsInputIPC::Menu|HandsInputIPC::SuppressNativeInventory)&&
        HandsInputIPC::Gates(copy).menu&&!HandsInputIPC::Gates(copy).gameplay,"menu gate round trips without changing pointer-free wire layout/version");
    HandsInput::Gates body{true,true,true};body.bodyTurn=-.45f;body.bodyPitch=.2f;body.physicalCrouch=true;body.nativeThrow=true;
    HandsInputIPC::PublishFrame(shared,frame,body,80);
    Check(HandsInputIPC::ReadFrame(shared,copy)&&HandsInputIPC::Gates(copy).bodyTurn==-.45f&&HandsInputIPC::Gates(copy).bodyPitch==.2f&&HandsInputIPC::Gates(copy).physicalCrouch&&HandsInputIPC::Gates(copy).nativeThrow,
        "native heading command survives the x86/x64 wire without altering stick axes");
    body.nativeContextPickup=true;HandsInputIPC::PublishFrame(shared,frame,body,81);
    Check(HandsInputIPC::ReadFrame(shared,copy)&&HandsInputIPC::Gates(copy).nativeContextPickup,
        "validated native context pickup permission survives the helper wire");
    body.map=true;HandsInputIPC::PublishFrame(shared,frame,body,82);
    Check(HandsInputIPC::ReadFrame(shared,copy)&&HandsInputIPC::Gates(copy).map,
        "dedicated map control mode survives the x86/x64 helper wire");
    const auto version=shared.version;shared.version=version-1;
    Check(!HandsInputIPC::Compatible(shared,pid),"older helper wire cannot interpret body follow payload");shared.version=version;
    InterlockedIncrement(&shared.producerSequence);Check(!HandsInputIPC::ReadFrame(shared,copy)&&copy.gates==0,"odd producer sequence rejects torn frame");
    HandsInputIPC::StatsPayload stats{},out{};stats.events=88;HandsInputIPC::PublishStats(shared,stats,79);
    Check(HandsInputIPC::ReadStatus(shared,out)&&out.events==88&&shared.hostHeartbeatTick==79,"status seqlock round trip");
    InterlockedIncrement(&shared.statsSequence);Check(!HandsInputIPC::ReadStats(shared,out)&&out.events==0,"odd status sequence rejects torn counters");
    wchar_t name[96]{};Check(!HandsInputIPC::MappingName(0,name,96),"zero PID mapping rejected");
}
void InvalidCli(const wchar_t* executable) {
    const wchar_t* invalid[]{L"0",L"-42",L"+42",L"4294967296",L"\" 42\"",L"42x"};
    for(const wchar_t* argument:invalid) {
        PROCESS_INFORMATION helper{};
        Check(Launch(executable,L"--serve "+std::wstring(argument)+L" --test-sink",helper),"invalid-CLI mock-only helper launched");
        Check(WaitForSingleObject(helper.hProcess,2000)==WAIT_OBJECT_0,"invalid CLI exits promptly");
        DWORD code=0;GetExitCodeProcess(helper.hProcess,&code);Check(code==64,"zero/negative/signed/overflow/whitespace/trailing PID rejected");
        CloseProcess(helper);
    }
}
}
int wmain(int argc,wchar_t** argv) {
    // The heartbeat gate must survive the actual pointer-free wire encoder.
    HandsInputIPC::SharedInput wake{};HandsInputIPC::Initialize(wake,42,1);
    HandsInput::Gates wakeGates{};wakeGates.enabled=wakeGates.focused=wakeGates.requiemWake=true;
    HandsInputIPC::PublishFrame(wake,{},wakeGates,2);HandsInputIPC::FramePayload payload{};
    if(!HandsInputIPC::ReadFrame(wake,payload)||!HandsInputIPC::Gates(payload).requiemWake||
       HandsInputIPC::Gates(payload).gameplay)return 1;

    if(argc!=2)return 64;
    try {
        { Fixture wake(argv[1]);
          Check(wake.WaitWake(false),"actual helper arms Requiem separately from gameplay");
          Check(wake.WaitWake(true),"actual helper suppresses movement and fire during native button wake");
          Check(wake.WaitWake(false),"actual helper remains neutral after stick release"); }

    WireChecks();InvalidCli(argv[1]);
    {
        Fixture fixture(argv[1]);fixture.Press();
        Check(fixture.WaitMode(true,true,true),"actual helper enters menu, releases W/LMB, and requires neutral held controls");
        Check(fixture.WaitMode(true,false),"actual helper neutral arms menu independently of gameplay");
        Check(fixture.WaitMode(true,true),"actual helper publishes menu arrows/click while gameplay held mask remains empty");
        Check(fixture.WaitMode(false,true,true),"actual helper exits menu without converting a held click into fire or stick into walk");
        Check(fixture.WaitMode(false,false),"actual helper neutral re-arms gameplay after closing menu");
        Check(fixture.WaitMode(true,false),"actual helper re-enters menu from neutral");
        Check(fixture.WaitMode(true,true),"actual helper owns menu controls before shutdown");
        InterlockedExchange(&fixture.shared->shutdown,1);fixture.Exit(HandsInputIPC::ExitReason::Shutdown);
    }
    {
        Fixture fixture(argv[1]);fixture.Press();fixture.Contention();
        Check(fixture.WaitStatus(true,true),"fresh producer heartbeat with stale frame releases controls while helper stays alive");
        fixture.Publish(false);Check(fixture.WaitStatus(false),"fresh neutral frame re-arms after data loss");fixture.Press();
        InterlockedExchange(&fixture.shared->shutdown,1);fixture.Exit(HandsInputIPC::ExitReason::Shutdown);
    }
    {
        Fixture fixture(argv[1],true);fixture.Press();
        Check(TerminateProcess(fixture.game.hProcess,42)!=FALSE,"only test-owned inert game terminated to simulate crash");
        Check(WaitForSingleObject(fixture.game.hProcess,1000)==WAIT_OBJECT_0,"fixture game gone");
        fixture.Exit(HandsInputIPC::ExitReason::GameGone);
    }
    {
        Fixture fixture(argv[1]);fixture.Press();
        // Stop all game publications. The live helper must release controls and
        // exit on its own when the real producer heartbeat ages out.
        fixture.Exit(HandsInputIPC::ExitReason::ProducerStale);
        Check(WaitForSingleObject(fixture.game.hProcess,0)==WAIT_TIMEOUT,"stale-producer exit does not terminate game");
    }
    std::printf("Hands input host lifecycle tests PASS (%d assertions; mock sink, no OS input).\n",assertions);return 0;
    } catch(const std::exception& error) {std::fprintf(stderr,"FAIL: %s\n",error.what());return 1;}
}
