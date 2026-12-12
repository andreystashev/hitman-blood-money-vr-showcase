// Both production orchestrators run together. Only native item/ammo adapters
// are fixtures. Ownership resolves through real LoadLibrary/GetProcAddress,
// and reload consumes the actual filtered Hands input IPC used by TouchInput.
#define main InteractionFixtureEntryNotInvoked
#include "interaction_runtime_test.cpp"
#undef main
#include "../../reload/src/reload_dll.cpp"
#include <cassert>
#include <string>

namespace ReloadGame {
namespace {Stats fixtureStats{};unsigned manualNotices=0;}
bool Install(std::uintptr_t,FrameFn,CommitFn,void*,KnownMagazineFn,RecycleFn){return false;}
bool ReturnCartridges(std::uintptr_t,std::uint32_t,int){return false;}
bool RegisterHandsTick(std::uint32_t,PlayerTick::Callback){return false;}
void SetEnabled(bool value){fixtureStats.managed=value;}
void SetTestMagazineSupply(bool){}
void SetAutoReload(bool){}
bool AuthorizeManualReload(std::uint32_t version,std::uintptr_t player,std::uint32_t ref){
    if(version!=1||player!=FixtureNative::context.player||ref!=FixtureNative::context.hand[Hands::Right].ref||!ref)return false;
    ++manualNotices;return true;
}
void SetButtonReload(bool,InteractionBridge::ReadState){}
bool SetMagazinePresent(bool){return true;}
bool RequestNativeReload(const Context&){return false;}
bool RequestDualReload(std::uintptr_t,std::uint32_t,unsigned){return false;}
Stats Snapshot(){return fixtureStats;}
const char* AvailabilityName(Availability){return "ready";}
}
namespace {
BOOL __cdecl HandsOwner(InteractionBridge::State* out){return InteractionRuntime::ReadOwnership(out)?TRUE:FALSE;}
BOOL __cdecl Reference(CameraHands::Reference* out){
    if(!out||out->bytes!=sizeof(*out)||out->version!=CameraHands::Version)return FALSE;
    *out={};out->ready=1;out->rotation[0]=out->rotation[4]=out->rotation[8]=1;return TRUE;
}
struct Together {
    Fixture hands;
    ReloadGame::Context gun{};
    HandsInputIPC::SharedInput* ipc;
    explicit Together(HandsInputIPC::SharedInput* value):ipc(value){
        nativeLongGunReload=false; // Exercise the retained manual profile integration explicitly.
        logicConfig={};wellOffset={0,-.06f,-.02f};slideOffset={0,.035f,.02f};
        enabled=true;debugMode=false;engine=ReloadLogic::Engine(logicConfig);session={};
        neutralRequired=true;gripDown=false;lastGripReady=0;frameSerial=0;lastCallbackTime=0;
        acquiredGeneration=acquiredWeapon=0;interactionOwned=interactionCandidates=interactionTick=0;
        profileWeapon=profileGeneration=0;
        readReference=Reference;
        hands.Pick(Right,9010);
        gun.generation=FixtureNative::context.generation;gun.weaponId=9010;
        gun.player=hands.pose.player;gun.weapon=0x900000;gun.supported=gun.gameplay=true;
        gun.count=8;gun.reserve=30;gun.capacity=8;gun.chamber=true;gun.weaponType=2;
        gun.availability=ReloadGame::Availability::Ready;
        for(auto* tm:{&gun.bodyWorld,&gun.headWorld,&gun.weaponWorld}){
            std::memcpy(tm->basis,Glacier,sizeof(Glacier));tm->valid=true;
        }
        gun.headWorld.position[1]=170;gun.weaponWorld.position[0]=20;
        gun.weaponWorld.position[1]=150;gun.weaponWorld.position[2]=40;
        Reload();Reload();
    }
    void Reload(){
        hands.Stamp();InteractionRuntime::Observe(hands.raw,hands.enabled,hands.focused,hands.calibrated,hands.calibration);
        auto filtered=hands.raw;
        InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        HandsInputIPC::PublishFrame(*ipc,filtered,{hands.enabled,hands.focused,FixtureNative::context.gameplay},GetTickCount());
        ReloadLogic::AmmoCommand command{};OnFrame(gun,command,nullptr);
        if(command.valid){
            Check(command.expectedCount==gun.count&&command.expectedReserve==gun.reserve&&command.expectedChamber==gun.chamber,"reload uses current native ammo transaction");
            Check(gun.count+gun.reserve==command.count+command.reserve,"combined runtime preserves loaded plus reserve ammo");
            gun.count=command.count;gun.reserve=command.reserve;gun.chamber=command.chamber;OnCommit(command.id,true,nullptr);
        }
    }
    void Step(bool reloadFirst=true){if(reloadFirst)Reload();hands.Step();if(!reloadFirst)Reload();}
    void LeftAt(float x,float y,float z){
        hands.raw.hands[Left].pose.position[0]=x;hands.raw.hands[Left].pose.position[1]=y;
        hands.raw.hands[Left].pose.position[2]=-z;
        hands.pose.wrist[Left].position[0]=x*100;hands.pose.wrist[Left].position[1]=170+y*100;
        hands.pose.wrist[Left].position[2]=z*100;
    }
    void Eject(){hands.raw.hands[Right].buttons=1;Step();hands.raw.hands[Right].buttons=0;Step();
        Check(!session.logic.magInserted&&gun.count==1&&gun.reserve==37,"A eject works while grip owns the right pistol");}
    InteractionBridge::State ReloadOwner(){InteractionBridge::State out{};
        Check(BloodMoneyReload_GetInteractionState(&out),"real reload ownership export is compatible");return out;}
};
void ReloadWinsAtPouch(HandsInputIPC::SharedInput* ipc,bool reloadFirst){
    Together f(ipc);f.Eject();f.LeftAt(-.23f,-.32f,.08f);f.Step();f.Step();
    f.hands.Add(9020,Left);
    Check(f.ReloadOwner().candidateMask==1,"fresh pouch region reserves the offhand before a grip edge");
    f.hands.raw.hands[Left].grip=1;f.Step(reloadFirst);f.Step(reloadFirst);
    Check(session.logic.holdingMagazine&&f.ReloadOwner().ownedMask==1,"left grip acquires the procedural magazine");
    Check(!FixtureNative::context.hand[Left].ref&&f.hands.Owners().ownedMask==2,"same grip cannot also pick up a native item");
    Check(!InteractionRuntime::Snapshot().grabAllowed[Left],"hands diagnoses the reload ownership block");
    f.hands.raw.hands[Left].trigger=f.hands.raw.hands[Right].trigger=1;f.Step(reloadFirst);
    Check(f.hands.Fire()==2,"magazine hand cannot fire; right-hand pistol retains independent trigger dispatch");
    f.hands.raw.hands[Left].trigger=f.hands.raw.hands[Right].trigger=0;f.Step(reloadFirst);
    const auto before=FixtureNative::commands.size();
    f.hands.focused=false;f.Step();
    Check(session.logic.paused&&f.ReloadOwner().ownedMask==1&&FixtureNative::commands.size()==before,"focus loss retains the magazine without item mutation");
    f.hands.focused=true;f.Step();f.Step();
    Check(session.logic.holdingMagazine&&f.ReloadOwner().ownedMask==1&&f.gun.count==1,
        "focus recovery resumes the same magazine hold without inserting it");
    f.hands.raw.hands[Left].grip=0;f.Step();f.Step();
    Check(!session.logic.holdingMagazine&&!f.ReloadOwner().ownedMask&&!FixtureNative::context.hand[Left].ref,
        "the first confirmed Grip release frees magazine ownership without phantom item acquisition");
    // Move outside reload regions and deliberately pick up the real item.
    f.LeftAt(-.5f,-.1f,.5f);
    auto& item=FixtureNative::context.candidates[FixtureNative::context.candidateCount-1];
    std::memcpy(item.world.position,f.hands.pose.wrist[Left].position,sizeof(item.world.position));
    f.Step();f.Step();f.hands.raw.hands[Left].grip=1;f.Step();f.Step();
    Check(FixtureNative::context.hand[Left].ref==9020&&f.hands.Owners().ownedMask==3,"after leaving pouch a new grip cycle can hold a native item");
    Check(!session.logic.holdingMagazine&&!f.ReloadOwner().ownedMask,"native item ownership excludes reload acquisition");
}
void ItemWinsBeforePouch(HandsInputIPC::SharedInput* ipc){
    Together f(ipc);f.Eject();f.hands.Add(9030,Left);f.hands.raw.hands[Left].grip=1;f.Step(false);f.Step();
    Check(FixtureNative::context.hand[Left].ref==9030,"item outside reload regions is acquired first");
    f.LeftAt(-.23f,-.32f,.08f);f.Step();f.Step();
    Check(!session.logic.holdingMagazine&&session.logic.paused&&!f.ReloadOwner().candidateMask,"occupied left hand cannot take a magazine at the pouch");
    f.hands.focused=false;f.Step();f.hands.focused=true;f.Step();
    Check(FixtureNative::context.hand[Left].ref==9030&&!session.logic.holdingMagazine,"focus recovery preserves the native item owner");
}
void ButtonFallbackLeavesHandFree(HandsInputIPC::SharedInput* ipc,bool reloadFirst){
    Together f(ipc);f.Eject();logicConfig.testButtonInsert=true;
    f.LeftAt(-.5f,-.1f,.5f);f.Step(reloadFirst);f.Step(reloadFirst);
    Check(!f.ReloadOwner().ownedMask,"test insertion with an empty well does not own an empty hand");
    f.hands.Add(9050,Left);f.hands.raw.hands[Left].grip=1;
    f.Step(reloadFirst);f.Step(reloadFirst);
    Check(FixtureNative::context.hand[Left].ref==9050,"native pickup remains available after eject with button fallback enabled");
    Check(!f.ReloadOwner().ownedMask,"a picked-up native item does not leave phantom reload ownership");
    f.hands.raw.hands[Left].grip=0;f.Step(reloadFirst);f.Step(reloadFirst);
    Check(!FixtureNative::context.hand[Left].ref,"native item still releases after eject with button fallback enabled");
}
void DirectPouchEntry(HandsInputIPC::SharedInput* ipc){
    Together f(ipc);f.Eject();
    f.LeftAt(-.23f,-.32f,.08f);f.hands.Add(9040,Left);
    f.hands.raw.hands[Left].grip=1;f.Step(false);f.Step(false);
    Check(session.logic.holdingMagazine&&!FixtureNative::context.hand[Left].ref,
        "entering pouch with grab in the same frame reserves it before native pickup, without a hover frame");
}
void PhysicalRackAndGripFrame(HandsInputIPC::SharedInput* ipc,bool reloadFirst){
    Together f(ipc);f.gun.weaponRef=9010;
    f.gun.slideWorld=f.gun.weaponWorld;f.gun.slideWorld.position[0]=90000; // Unrelated legacy geometry.
    f.gun.count=0;f.gun.chamber=false;f.Step();f.Step();
    debugMode=true;Queue(ReloadLogic::DebugAction::Eject);f.Step();f.Step();
    Queue(ReloadLogic::DebugAction::TakeMagazine);f.Step();
    Queue(ReloadLogic::DebugAction::InsertMagazine);f.Step();f.Step();debugMode=false;f.Step();f.Step();
    Check(session.logic.canCycle&&!f.gun.chamber,"empty physical reload waits for an actual rack");
    const auto slide=session.visual.slide;
    Check(Near(slide.center[0],35)&&Near(slide.center[1],143.5f)&&Near(slide.center[2],42),
        "slide follows the solved wrist's verified barrel axes, ignoring an unrelated native locator");
    f.LeftAt(.35f,-.265f,.42f);f.hands.raw.hands[Left].grip=1;
    f.Step(reloadFirst);f.Step(reloadFirst);
    Check(session.logic.state==ReloadLogic::State::HoldingSlide&&!session.logic.paused,
        "grab beside pistol acquires slide instead of a receiving weapon grip in either callback order");
    Check(InteractionRuntime::Snapshot().owner[Left]==static_cast<unsigned>(InteractionLogic::State::Empty),
        "slide reservation leaves no native secondary grip owner");
    f.LeftAt(.35f,-.265f,.34f);f.Step(reloadFirst);f.Step(reloadFirst);
    Check(session.logic.slidePulled&&!f.gun.chamber,"weapon-relative backward motion latches a real slide pull");
    f.hands.raw.hands[Left].grip=0;f.Step(reloadFirst);f.Step(reloadFirst);
    Check(f.gun.chamber&&f.gun.count==8&&f.gun.reserve==22,"release chambers exactly one reserved round");
    f.hands.raw.hands[Right].grip=0;f.Step(false);
    // The released rack hand is still beside the pistol. Allow the existing
    // 100 ms receiving-hand grace; a fast isolated fixture must not depend on
    // CPU load from unrelated tests to let that grace expire.
    for(unsigned i=0;i<13&&FixtureNative::context.hand[Right].ref;++i){Sleep(10);f.Step(false);}
    Check(!FixtureNative::context.hand[Right].ref&&FixtureNative::commands.back().kind==InteractionGame::Kind::Drop,
        "primary grab release still drops the pistol after physical reload");
}
void LeftGunRawGrab(HandsInputIPC::SharedInput* ipc){
    Together f(ipc);
    FixtureNative::context.hand[Left]=FixtureNative::context.hand[Right];FixtureNative::context.hand[Right]={};
    f.hands.pose.weaponGrip[Left]=true;f.hands.raw.hands[Left].grip=1;f.hands.raw.hands[Right].grip=0;
    f.gun.weaponHand=Left;++f.gun.generation;f.Step(false);f.Step(false);
    f.hands.raw.hands[Left].buttons=0x100;f.Step(false);f.Step(false);
    auto physicalControls=f.hands.raw;InteractionRuntime::FilterInput(physicalControls,false,GetTickCount());
    Check((physicalControls.hands[Left].buttons&0x100)==0,"active physical left reload consumes X instead of opening the native body/action list");
    f.hands.raw.hands[Left].buttons=0;f.Step(false);
    Check(!session.logic.magInserted&&f.gun.count==1,"left X ejects the magazine of the actual left-hand pistol");
    auto& right=f.hands.raw.hands[Right];right.pose.position[0]=.23f;right.pose.position[1]=-.32f;right.pose.position[2]=-.08f;
    f.hands.pose.wrist[Right].position[0]=23;f.hands.pose.wrist[Right].position[1]=138;f.hands.pose.wrist[Right].position[2]=8;
    right.grip=1;f.Step(false);f.Step(false);
    Check(session.logic.holdingMagazine&&f.ReloadOwner().ownedMask==2&&!FixtureNative::context.hand[Right].ref,
        "physical right grab takes magazine despite disabled keyboard holster binding");
    enabled=false;f.Reload();auto controls=f.hands.raw;controls.hands[Left].buttons=0x100;
    InteractionRuntime::FilterInput(controls,false,GetTickCount());
    Check((controls.hands[Left].buttons&0x100)==0,"disabling physical reload keeps X on direct actions rather than reopening the old list");
}
void LooseAmmoWinsAtPouch(HandsInputIPC::SharedInput* ipc,int type,bool reloadFirst){
    Together f(ipc);f.gun.weaponType=type;f.gun.operation=type==26?1:2;
    f.gun.count=2;f.gun.capacity=6;f.gun.reserve=4;++f.gun.generation;f.Step();f.Step();
    if(ReloadProfiles::TubeLoading(type))
        Check(session.logic.canTakeAmmo&&!session.logic.actionOpen,"tube can supply a shell before the A gesture");
    if(type==17||ReloadProfiles::BreakAction(type)){
        f.hands.raw.hands[Right].buttons=1;f.Step(reloadFirst);f.Step(reloadFirst);
        f.hands.raw.hands[Right].buttons=0;f.Step(reloadFirst);
        Check(session.logic.actionOpen&&f.gun.count==2&&f.gun.reserve==4&&!f.gun.chamber,
            "one A gesture opens cylinder or shell loading without refunding live rounds");
    }
    f.LeftAt(-.23f,-.32f,.08f);f.Step();f.Step();f.hands.Add(9020,Left);
    Check(f.ReloadOwner().candidateMask==1,"loose cartridge pouch reserves the free offhand");
    f.hands.raw.hands[Left].grip=1;f.Step(reloadFirst);f.Step(reloadFirst);
    Check(session.logic.heldMagRounds==1&&f.ReloadOwner().ownedMask==1,"loose round owns the offhand");
    Check(!FixtureNative::context.hand[Left].ref,"loose cartridge cannot simultaneously pick up an item");
    const int total=f.gun.count+f.gun.reserve;f.hands.raw.hands[Left].grip=0;f.Step(reloadFirst);f.Step(reloadFirst);
    Check(!session.logic.holdingMagazine&&f.gun.count+f.gun.reserve==total,"releasing loose cartridge returns reservation without ammo loss");
}
}
int main(int argc,char** argv){
    Check(argc==2,"ownership DLL fixture directory supplied");
    Check(InteractionFixtureEntryNotInvoked()==0,"existing interaction runtime acceptance checks");
    const std::string path=argv[1];
    const auto hm=LoadLibraryA((path+"/BloodMoneyHands.dll").c_str());
    const auto rm=LoadLibraryA((path+"/BloodMoneyReload.dll").c_str());
    Check(hm&&rm,"load both local ownership ABI modules");
    using SetReader=void (__cdecl*)(InteractionBridge::ReadState);
    const auto setHands=reinterpret_cast<SetReader>(GetProcAddress(hm,"SetReader"));
    const auto setReload=reinterpret_cast<SetReader>(GetProcAddress(rm,"SetReader"));
    Check(setHands&&setReload,"fixture setters exported");setHands(HandsOwner);setReload(BloodMoneyReload_GetInteractionState);
    using Authorize=BOOL(__cdecl*)(std::uint32_t,std::uintptr_t,std::uint32_t);
    using SetAuthorizer=void(__cdecl*)(Authorize);
    const auto setAuthorizer=reinterpret_cast<SetAuthorizer>(GetProcAddress(rm,"SetManualReloadAuthorizer"));
    const auto authorize=reinterpret_cast<Authorize>(GetProcAddress(rm,"BloodMoneyReload_AuthorizeManualReload"));
    Check(setAuthorizer&&authorize,"optional manual reload ABI is exported by the fixture module");
    Check(!authorize(1,123,456),"unconnected manual reload fixture cannot authorize anything");
    setAuthorizer(BloodMoneyReload_AuthorizeManualReload);
    const auto manualBefore=ReloadGame::manualNotices;
    enabled=false;NativeReloadWithoutAimAtPouch();
    Check(ReloadGame::manualNotices==manualBefore+2,
        "real filtered A-release gestures cross LoadLibrary/GetProcAddress into the reload notice wrapper once each");
    wchar_t name[96]{};Check(HandsInputIPC::MappingName(GetCurrentProcessId(),name,96),"input mapping name");
    HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(HandsInputIPC::SharedInput),name);
    Check(mapping&&GetLastError()!=ERROR_ALREADY_EXISTS,"own fresh actual input IPC mapping");
    auto* ipc=static_cast<HandsInputIPC::SharedInput*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(HandsInputIPC::SharedInput)));
    Check(ipc!=nullptr,"map actual input IPC");HandsInputIPC::Initialize(*ipc,GetCurrentProcessId(),GetTickCount());
    ReloadWinsAtPouch(ipc,true);ReloadWinsAtPouch(ipc,false);ItemWinsBeforePouch(ipc);
    ButtonFallbackLeavesHandFree(ipc,true);ButtonFallbackLeavesHandFree(ipc,false);
    DirectPouchEntry(ipc);PhysicalRackAndGripFrame(ipc,true);PhysicalRackAndGripFrame(ipc,false);LeftGunRawGrab(ipc);
    for(int type:{17,26}){LooseAmmoWinsAtPouch(ipc,type,true);LooseAmmoWinsAtPouch(ipc,type,false);}
    if(inputShared)UnmapViewOfFile(inputShared);if(inputMapping)CloseHandle(inputMapping);
    UnmapViewOfFile(ipc);CloseHandle(mapping);FreeLibrary(rm);FreeLibrary(hm);
    std::printf("Unified VR interaction/reload: %d checks PASS; real ownership exports, filtered IPC, both callback orders, A eject, conflicting grip, focus pause/rearm and ammo conservation.\n",FixtureNative::assertions);
}
