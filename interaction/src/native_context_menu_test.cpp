#include "native_context_menu.cpp"
#include "../../src/gameplay_camera_fixture.hpp"
#include <cassert>
#include <cstdio>
namespace MeleeAudio {
unsigned denied[2]{};
void PlayInventoryCue(unsigned hand,InventoryCue cue){if(cue==InventoryCue::Denied)++denied[hand];}
}
namespace BodyGrab {bool held=false;unsigned disposals=0;
Stats Snapshot(){Stats out{};if(held){out.ownedMask=1;out.actorRefs[0]=555;}return out;}
bool IsBodyHeld(std::uintptr_t,unsigned ref,unsigned){return held&&ref==555;}
bool Dispose(std::uintptr_t,unsigned ref){if(!held||ref!=555)return false;++disposals;return true;}}
namespace BodyDisposal {
bool ExecuteEventFallback(std::uintptr_t,std::uintptr_t,std::uintptr_t,unsigned){return false;}
unsigned storageMask=0,storageCalls=0,storageHand=2;
bool StorageAvailable(std::uintptr_t,std::uintptr_t,unsigned hand){return hand<2&&(storageMask&(1u<<hand));}
bool StoreWeapon(std::uintptr_t,std::uintptr_t,unsigned hand){storageHand=hand;++storageCalls;return true;}
bool SetMenuPreview(bool){return false;}bool SetExplicitUse(bool){return false;}
bool handAvailable=true;unsigned handCalls=0;Target usedHand{};
bool doorAlternative=false;
bool CrouchedDoorOpen(std::uintptr_t,std::uintptr_t owner,std::uintptr_t event,Target& target){
    target={};if(!doorAlternative||owner!=0xabcd||event!=0x4567)return false;
    target.ref=123;target.event=event;target.action=2;target.nativeAction=CrouchedDoorOpenAction;return true;}
bool nearbyHatch=false,selectedHatch=false;
bool Nearby(std::uintptr_t,const float* point,Target& target,float radius,unsigned type,const float*){
    assert(radius==200&&type==32);target={};if(!nearbyHatch||std::fabs(point[1]-400.f)>radius)return false;target.ref=123;target.event=0x4567;target.nativeAction=target.action=32;return true;}
bool Caption(std::uintptr_t,const Target&,NativeContextActions::Entry& entry){entry={};entry.owner=0x9990;entry.event=0x4567;entry.command=32;lstrcpyW(entry.caption,L"CLIMB HATCH");return true;}
bool ContextHint(std::uintptr_t player,const float*,float,Target& target,NativeContextActions::Entry& entry){
    target={};entry={};if(!selectedHatch)return false;target.ref=123;target.event=0x4567;target.nativeAction=target.action=32;return Caption(player,target,entry);}
bool destinationAvailable=false;
bool MenuAction(std::uintptr_t,unsigned ref,NativeContextActions::Entry& out){
    if(!destinationAvailable||ref!=555)return false;out={};out.command=38;out.source=3;out.owner=0x9990;
    return NativeContextActions::FallbackCaption(38,out.caption);
}
bool Available(std::uintptr_t,unsigned ref){return destinationAvailable&&ref==555;}
bool TargetAvailable(std::uintptr_t,unsigned,const Target& target){return handAvailable&&target.ref==123&&target.event==0x4567&&
    (target.nativeAction!=CrouchedDoorOpenAction||doorAlternative);}
bool UseTarget(std::uintptr_t,unsigned,const Target& target){usedHand=target;++handCalls;return true;}
}
namespace InteractionGame {unsigned queuedPickups=0;int queuedHand=-1;
bool GripOnlyWorldPickup(std::uintptr_t object){return object==0x1240||object==0x1244;}
bool QueueMenuPickup(std::uintptr_t,std::uintptr_t,std::uintptr_t,int hand){++queuedPickups;queuedHand=hand;return true;}
std::uintptr_t trackedCaseItem=0;unsigned caseTracks=0;
void TrackCaseTake(std::uintptr_t,std::uintptr_t object,bool){trackedCaseItem=object;++caseTracks;}
void TrackCaseTransfer(std::uintptr_t,std::uintptr_t,std::uintptr_t object,bool pack){if(!pack){trackedCaseItem=object;++caseTracks;}}
unsigned quickQueued=0,quickChanged=0;
std::uint32_t phone=0;
void PrepareBriefingPhone(std::uintptr_t){}
bool BriefingPhoneAllowsUtilities(std::uintptr_t player){
    unsigned held[2]{};
    std::memcpy(held,reinterpret_cast<const void*>(player+0x328),sizeof(held[0]));
    std::memcpy(held+1,reinterpret_cast<const void*>(player+0x3A8),sizeof(held[1]));
    return !phone||held[0]==phone||held[1]==phone;
}
bool includeDoses=false,includePassive=false,includeCoins=false;
std::uint32_t quickRefs[2]{};
bool ReadQuickInventory(std::uintptr_t player,QuickInventory& out){
    out={};out.player=player;out.entries.resize(32);
    std::memcpy(&out.held[0],reinterpret_cast<const void*>(player+0x328),sizeof(out.held[0]));
    std::memcpy(&out.held[1],reinterpret_cast<const void*>(player+0x3A8),sizeof(out.held[1]));
    for(unsigned i=0;i<out.entries.size();++i){
        auto& item=out.entries[i].item;
        item.ref=100+i;item.type=2+i;item.flags=VRInventoryUI::Equippable|VRInventoryUI::Stowable;
    }
    out.entries[0].item.flags|=VRInventoryUI::Firearm;
    out.entries[0].loaded=7;out.entries[0].reserve=32;
    if(includeDoses)for(unsigned i=0;i<2;++i){
        auto& item=out.entries[i].item;
        item.flags=VRInventoryUI::SelfUse|VRInventoryUI::Equippable|VRInventoryUI::Stowable;
        item.type=i?0x10B:0x109;
    }
    if(includePassive){out.entries[0].item.flags=out.entries[1].item.flags=0;out.held[0]=101;out.blockedMask=1;}
    if(includeCoins){
        out.entries[0].item.type=out.entries[1].item.type=ItemPolicy::Coin;
        std::memcpy(&out.held[0],reinterpret_cast<const void*>(player+0x328),sizeof(out.held[0]));
    }
    if(phone){auto& item=out.entries.emplace_back().item;item.ref=phone;item.type=0xCC;
        item.flags=VRInventoryUI::Equippable|VRInventoryUI::Stowable|VRInventoryUI::Briefing;}
    return true;
}
bool ReadInventoryItem(std::uintptr_t,std::uint32_t ref,VRInventoryUI::Item& item){item.ref=ref;return (ref>=100&&ref<132)||(phone&&ref==phone);}
bool QueueQuickInventory(std::uintptr_t player,const QuickInventory& inventory,const std::uint32_t refs[2],unsigned changed,unsigned){
    assert(player==inventory.player&&NativeContextMenu::QuickInventoryActive());
    std::memcpy(reinterpret_cast<void*>(player+0x328),refs,sizeof(refs[0]));
    std::memcpy(reinterpret_cast<void*>(player+0x3A8),refs+1,sizeof(refs[1]));
    ++quickQueued;quickChanged=changed;quickRefs[0]=refs[0];quickRefs[1]=refs[1];return true;
}}
using namespace NativeContextMenu;
namespace {
unsigned char data[0x6980]{},player[0x1500]{},sys[0xC0]{},engine[0xC0]{},mod[0x310]{},manager[8]{},gui[0x330]{},osd[0x220]{};
unsigned char action[0x820]{},pickup[0x820]{},contents[0x660]{},widgets[6][0xB0]{};
const char* captions[]{"CHANGE CLOTHES: GUARD","CLOSE LID","PICK UP INVITATION","CANCEL","STORE M4","PISTOL AMMO"};
unsigned calls=0,events=0,draws=0,builders=0,opens=0,closes=0;bool dispatchResult=true;
unsigned legacyTicks=0,legacyRefreshes=0;bool legacyMutation=false;
unsigned wanted=0;std::uintptr_t wantedOwner=0,wantedEvent=0;unsigned wantedAux=0;
std::uintptr_t Ptr(void* p){return reinterpret_cast<std::uintptr_t>(p);}
template<class T>void Put(void* p,unsigned at,const T& value){std::memcpy(static_cast<unsigned char*>(p)+at,&value,sizeof(value));}
void Jump(unsigned rva,void* fn){unsigned char code[]{0xE9,0,0,0,0};unsigned relative=unsigned(Ptr(fn)-(exe+rva)-5);std::memcpy(code+1,&relative,4);std::memcpy(reinterpret_cast<void*>(exe+rva),code,5);}
unsigned char caseObject[0xD0]{},caseTable[0x2D0]{},caseRifle[0x100]{};unsigned mapOpens=0,caseUses=0,rifleCasePacks=0;void* expectedMap=nullptr;
unsigned char otherCase[0xD0]{};
int caseType=195,contentsType=4;
std::uintptr_t __cdecl ResolveHeld(unsigned ref){return ref==1001?Ptr(caseObject):ref==1002?Ptr(caseRifle):0;}
int __cdecl HeldType(void* object){
    assert(object==caseObject||object==caseRifle||object==otherCase);
    return object==otherCase?113:object==caseObject?caseType:contentsType;
}
void __thiscall ShowMap(void* object){assert(object==expectedMap&&!Active());++mapOpens;}
void __thiscall UseCase(void* object,void* item,void* rifle,bool pack){
    unsigned left=0,right=0;ReadAt(Ptr(player)+0x328,left);ReadAt(Ptr(player)+0x3A8,right);
    assert(object==player&&item==caseObject&&rifle==caseRifle&&(left==1001||right==1001)&&!Active());
    if(pack)++rifleCasePacks;else ++caseUses;
}
unsigned casePacks=0;
void __thiscall PackCase(void* object,void* item){assert(object==player&&item==caseObject&&!Active());++casePacks;}
bool caseStoreAllowed=true;
bool __thiscall CanPackCase(void* box,void* item){assert(box==caseObject&&item==caseRifle);return caseStoreAllowed;}
void __thiscall Noop(void*){}
unsigned sourceCounts[2]{3,2};
bool nativeAlternatives=false,omitCurrent=false;unsigned nativeCommand=2,mappedCommand=2;
unsigned char selectedAction[0x80]{};
void Row(void*,unsigned,unsigned,unsigned,std::uintptr_t,std::uintptr_t,unsigned);
bool __thiscall NativeFilter(void*,void* e){std::uintptr_t current=0;ReadAt(Ptr(player)+0x830,current);return current==Ptr(e);}
unsigned __thiscall MapAction(void* p,unsigned type,void* e,bool extra){
    assert(Ptr(p)==Ptr(player)+0x81C&&e==selectedAction&&!extra);unsigned expected=0;ReadAt(Ptr(e)+0x30,expected);assert(type==expected);return mappedCommand;}
void __thiscall CleanupWidget(void*){unsigned n=0;if(ReadAt(Ptr(action)+0x60,n)&&n)sourceCounts[0]=n;if(ReadAt(Ptr(pickup)+0x60,n)&&n)sourceCounts[1]=n;}
void __thiscall RemoveWidget(void* p,void*){assert(Ptr(p)==Ptr(gui)+0x3C);}
void __thiscall Builder(void* p){++builders;
    if(nativeAlternatives&&p==action){
        assert(p==action);Put(p,0x60,0u);
        if(!omitCurrent&&!Filter(p,nullptr,selectedAction)){
            Row(p,0,0,12,0x3214,0x9876,0);Row(p,1,1,nativeCommand,0x3210,Ptr(selectedAction),0);Put(p,0x60,2u);}return;
    }
    Put(p,0x60,sourceCounts[p==action?0:1]);}
void __thiscall LegacyRefresh(void*){assert(false&&"desktop presentation must never run for X menu");}
void __thiscall DesktopRefreshOriginal(void* p){++legacyRefreshes;if(legacyMutation&&p==action)Put(player,0x828,59u);}
void __thiscall DesktopTickOriginal(void* p){++legacyTicks;if(legacyMutation&&p==action)DesktopRefreshOriginal(p);}
void __thiscall DesktopDraw(void*,unsigned,unsigned,unsigned,unsigned){++draws;}
bool __thiscall Dispatch(void* p){assert(Ptr(p)==Ptr(player)+0x81C);unsigned command=0,aux=0;std::uintptr_t owner=0,event=0;
    assert(ReadAt(Ptr(player)+0x828,command)&&command==wanted);assert(ReadAt(Ptr(player)+0x82C,owner));assert(ReadAt(Ptr(player)+0x830,event));
    if(wanted==0x23||wanted==0x25||wanted==0x29||wanted==0x2A){assert(!owner&&!event);ReadAt(Ptr(player)+0x848,owner);ReadAt(Ptr(player)+0x84C,aux);assert(aux==wantedAux);}
    assert(owner==wantedOwner&&event==wantedEvent);++calls;return dispatchResult;}
void __thiscall Event(void* p,void* e){assert(p==player&&Ptr(e)==wantedEvent);++events;}
bool __thiscall Window(void* p,bool open,bool,void*){assert(p==osd);if(open){++opens;Put(contents,0x30,2u);}else ++closes;return true;}
void Row(void* object,unsigned index,unsigned caption,unsigned command,std::uintptr_t owner,std::uintptr_t event=0,unsigned aux=0){unsigned row[10]{};
    row[0]=unsigned(Ptr(widgets[caption]));row[6]=unsigned(event);row[7]=unsigned(owner);row[8]=command;row[9]=aux;Put(object,0x64+40*index,row);}
void Sample(bool down,bool cancel=false,float stick=0,bool enabled=true,const ContextMenuLogic::GripSample* grip=nullptr){
    Observe(enabled,down,cancel,stick,GetTickCount(),0,false,grip);Service();
}
void Expand(){assert(state.open);state.pressedAt=observed.tick-ContextMenuLogic::HoldMs;Service();}
void Open(){static unsigned attempt=0;++attempt;if(!nativeAlternatives)Put(player,0x828,0u);Sample(false);Sample(true);Expand();
    if(!Active()){std::uintptr_t who=0,root=0,osd=0;const auto ui=GameUI::Read(exe,reader);
        std::fprintf(stderr,"Open %u identity %d camera %d mode %d rows %u armed %d held %d\n",attempt,Identity(who,root,osd,true),int(ui.camera),int(GameUI::Decide(ui).mode),count,state.armed,state.held);}
    assert(Active());}
}
int main(){
    wchar_t temp[MAX_PATH]{},trace[MAX_PATH]{};assert(GetTempPathW(MAX_PATH,temp)&&GetTempFileNameW(temp,L"vrx",0,trace));tracePath=trace;
    exe=Ptr(VirtualAlloc(nullptr,0x5C0000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));assert(exe);
    Put(reinterpret_cast<void*>(exe),0x42083C,Ptr(data));Put(reinterpret_cast<void*>(exe),0x420820,Ptr(sys));
    Put(data,0xA40,Ptr(player));Put(data,0xA4C,Ptr(osd));Put(data,0xA1C,Ptr(manager));Put(manager,4,Ptr(gui));Put(player,0x84,Ptr(mod));
    Put(sys,0xB8,Ptr(engine));Put(engine,0x90,exe+0x200);Put(osd,0,exe+0x39FFE4);Put(player,0x81C,exe+0x390E5C);Put(player,0x850,60u);
    Put(player,0,exe+0x390000);Put(reinterpret_cast<void*>(exe),0x3903D0,exe+0x300000);Jump(0x300000,reinterpret_cast<void*>(&Event));
    Put(osd,0x1E8,Ptr(action));Put(osd,0x1C0,Ptr(pickup));Put(osd,0x1FC,Ptr(contents));
    Put(action,0,exe+0x3A13B4);Put(pickup,0,exe+0x3A12D4);Put(contents,0,exe+0x3A0F74);
    Put(reinterpret_cast<void*>(exe),0x3A1488,exe+0x26BF30);Put(reinterpret_cast<void*>(exe),0x3A13A8,exe+0x26DA80);
    Put(reinterpret_cast<void*>(exe),0x3A1490,exe+0x26D5A0);Put(reinterpret_cast<void*>(exe),0x3A13A4,exe+0x26AA70);
    Put(reinterpret_cast<void*>(exe),0x37E7A4,exe+0x300180);Jump(0x300180,reinterpret_cast<void*>(&CleanupWidget));Jump(0x164F80,reinterpret_cast<void*>(&RemoveWidget));
    Jump(0x26BF30,reinterpret_cast<void*>(&Builder));Jump(0x26DA80,reinterpret_cast<void*>(&Builder));
    Jump(0x26D5A0,reinterpret_cast<void*>(&LegacyRefresh));Jump(0x26AA70,reinterpret_cast<void*>(&LegacyRefresh));
    Jump(0x216280,reinterpret_cast<void*>(&Dispatch));Jump(0x260E50,reinterpret_cast<void*>(&Window));Jump(0x26D3F0,reinterpret_cast<void*>(&Noop));
    for(unsigned i=0;i<std::size(widgets);++i){Put(widgets[i],0,exe+0x37E55C);Put(widgets[i],0xA0,reinterpret_cast<std::uintptr_t>(captions[i]));}
    Row(action,0,0,12,0x1234,0x5678);Row(action,1,1,28,0x1238,0x5680);Row(action,2,3,1,0);
    Row(pickup,0,2,41,0x1240,0x5688);Row(pickup,1,3,1,0);Put(action,0x60,3u);Put(pickup,0x60,2u);
    GameplayCameraFixture camera;camera.Init(reinterpret_cast<void*>(exe),data,player);
    originalTick=DesktopTickOriginal;originalRefresh=DesktopRefreshOriginal;originalDraw=DesktopDraw;
    Observe(false,false,false,0,GetTickCount(),0,true);
    Draw(action,nullptr,0,0,0,0);Draw(pickup,nullptr,0,0,0,0);assert(!draws&&!Active());
    Put(player,0x81C,std::uintptr_t(0)); // Authored action temporarily disallows native lists.
    Draw(action,nullptr,0,0,0,0);assert(!draws);
    Put(player,0x81C,exe+0x390E5C);
    const auto beforeIdleRefresh=legacyRefreshes;
    DesktopRefresh(action,nullptr);assert(legacyRefreshes==beforeIdleRefresh);
    Observe(false,false,false,0,GetTickCount());
    DesktopRefresh(action,nullptr);assert(legacyRefreshes==beforeIdleRefresh+1);
    Draw(action,nullptr,0,0,0,0);assert(draws==1);draws=0;
    // Non-neutral startup cannot manufacture a press.
    Sample(true);assert(!Active());Open();VRContextUI::Menu menu{};assert(Read(menu)&&menu.total==3&&menu.selected==0);
    assert(!std::wcscmp(menu.caption[0],L"CHANGE CLOTHES: GUARD")&&!std::wcscmp(menu.caption[2],L"CANCEL"));
    Draw(action,nullptr,0,0,0,0);assert(!draws);Draw(player,nullptr,0,0,0,0);assert(draws==1);
    Sample(true,false,-1);assert(Read(menu)&&menu.selected==1);
    Sample(true,false,-1);assert(Read(menu)&&menu.selected==1); // No frame-rate-dependent repeat.
    wanted=28;wantedOwner=0x1238;wantedEvent=0x5680;Sample(false);assert(!Active()&&calls==1&&!events);
    // Selection text stays frozen while native proximity changes; committing
    // a stale row never executes another object's command.
    Open();Put(action,0x60,1u);Row(action,0,3,1,0);Sample(true);assert(Read(menu)&&menu.total==3);Sample(false);assert(calls==1);
    Row(action,0,0,12,0x1234,0x5678);Row(action,1,1,28,0x1238,0x5680);Row(action,2,3,1,0);Put(action,0x60,3u);
    Open();Sample(true);assert(Active());state.selected=2;Sample(false);assert(!Active()&&calls==1); // Y is not forwarded as a cancel control.
    Open();Observe(true,true,true,0,GetTickCount());assert(!Active()&&!Read(menu));Service();
    assert(!Active()&&calls==1);Sample(true);assert(!Active());Sample(false); // Walking cancels, never confirms or reopens a held X.
    Open();Sample(false,true);assert(!Active()&&calls==1);Sample(false); // Cancellation also wins over a simultaneous release.
    unsigned char geometry[0x60]{};float identity[9]{0,0,1,0,1,0,1,0,0};Put(geometry,0,identity);Put(player,4,Ptr(geometry));
    Open();float position[3]{60,0,0};Put(geometry,0x24,position);Sample(true);assert(!Active()&&calls==1);
    Sample(false);Put(player,4,std::uintptr_t(0)); // Physical movement also cancels the fixed world-space panel.
    Open();Sample(true,false,0,false);Sample(false);assert(!Active()&&calls==1);
    Open();Observe(false,true,false,0,GetTickCount());Observe(true,false,false,0,GetTickCount());Service();
    assert(!Active()&&calls==1); // Even if focus returns before the next UI tick, release cannot commit.
    Open();Put(engine,0x90,exe+0x300);Sample(false);assert(!Active()&&calls==1); // Scene receipt fails closed.
    Put(engine,0x90,exe+0x200);
    Open();state.selected=2;Sample(false);assert(events==0&&calls==1); // CANCEL; ordinary weapon pickup never enters the actions list.
    Put(action,0x60,0u);Open();assert(Read(menu)&&menu.total==3);state.selected=2;Sample(false); // Native builder also fills initially empty rows.
    Row(action,0,4,0x29,0x1250,0,77);Open();wanted=0x29;wantedOwner=0x1250;wantedEvent=0;wantedAux=77;Sample(false);assert(calls==2);
    Row(action,0,4,0x23,0x1260,0x5690);
    // Real 66CF00 row ABI: the submenu retains command23/25. The desktop
    // one-item shortcut uses29/2A only in its separate 40-byte action rows.
    unsigned inside[8]{};inside[0]=unsigned(Ptr(widgets[4]));inside[5]=0x23;inside[6]=0x1260;inside[7]=91;Put(contents,0x34,inside);
    inside[0]=unsigned(Ptr(widgets[3]));inside[5]=1;inside[6]=inside[7]=0;Put(contents,0x54,inside);
    Open();Sample(false);assert(Active()&&Read(menu)&&menu.total==2);
    const auto firstSubmenuSerial=menu.serial;assert(opens==1);
    Sample(false);Sample(false);assert(Active()&&calls==2&&opens==1); // Parent release cannot cascade.
    Sample(true);assert(Read(menu)&&menu.serial==firstSubmenuSerial&&opens==1);
    wanted=0x23;wantedOwner=0x1260;wantedAux=91;Sample(false);assert(calls==3&&closes==1&&!Active()&&opens==1);
    // Retrieval follows the same second press/release receipt, and moving
    // away cancels that second level without dispatching or reopening it.
    Row(action,0,4,0x25,0x1260,0x5690);inside[0]=unsigned(Ptr(widgets[4]));inside[5]=0x25;inside[6]=0x1260;inside[7]=92;Put(contents,0x34,inside);
    Open();Sample(false);assert(Active()&&opens==2);Sample(true);Sample(false,true);
    assert(!Active()&&calls==3&&closes==2&&opens==2);Sample(false);
    Open();Sample(false);assert(Active()&&opens==3);Sample(true);
    wanted=0x25;wantedOwner=0x1260;wantedAux=92;Sample(false);assert(!Active()&&calls==4&&closes==3&&opens==3);
    // Real 66BF30/D8 semantics: the alternative builder omits HMControl's
    // current door action. Clearing all rows and calling the old builder
    // therefore produced exactly the live .119 zero-row failure.
    nativeAlternatives=true;originalFilter=NativeFilter;Jump(0x2172F0,reinterpret_cast<void*>(&MapAction));
    Put(player,0x828,nativeCommand);Put(player,0x82C,std::uintptr_t(0x3210));Put(player,0x830,Ptr(selectedAction));
    Put(selectedAction,0x30,2u);Put(player,0x854+12,Ptr(const_cast<char*>(captions[3])));
    Builder(action);unsigned n=99;assert(ReadAt(Ptr(action)+0x60,n)&&n==0); // Native filter still excludes it outside a VR rebuild.
    Open();assert(Read(menu)&&menu.total==3&&!std::wcscmp(menu.caption[0],L"CLOSE LID"));
    wanted=2;wantedOwner=0x3210;wantedEvent=Ptr(selectedAction);Sample(false);assert(calls==5&&!Active());
    // Current action may be absent from native alternatives altogether.
    {
        char scriptText[80]{};std::memcpy(scriptText+12,"POUR GASOLINE ON GRILL",22);
        Put(selectedAction,0x30,44u);Put(selectedAction,0x6C,Ptr(scriptText));
        Put(player,0x828,44u);mappedCommand=44;
        Put(reinterpret_cast<void*>(exe),0x2171FC+44-8,static_cast<unsigned char>(0));
        omitCurrent=true;primaryCaption={};Put(action,0x60,0u);
        Open();assert(Read(menu)&&menu.total==2&&!std::wcscmp(menu.caption[0],L"POUR GASOLINE ON GRILL"));
        Sample(false,true);Sample(false); // Do not dispatch from this caption regression.
        Put(selectedAction,0x48,1u);primaryCaption={};Open();assert(Read(menu)&&menu.total==1);
        Sample(false);Put(selectedAction,0x48,0u);
        Put(selectedAction,0x30,2u);Put(selectedAction,0x6C,std::uintptr_t(0));Put(player,0x828,2u);mappedCommand=2;
    }
    omitCurrent=true;Row(action,0,1,2,0x3210,Ptr(selectedAction),0xdeadbeef);Put(action,0x60,1u);
    Open();assert(Read(menu)&&menu.total==2&&!std::wcscmp(menu.caption[0],L"CLOSE LID")&&!std::wcscmp(menu.caption[1],L"CANCEL"));
    Sample(false);assert(calls==6&&!Active());
    Row(action,0,1,2,0x3210,Ptr(selectedAction));Put(action,0x60,1u);
    Open();Put(player,0x830,std::uintptr_t(0x7777));Sample(false);assert(calls==6&&!Active());
    Put(player,0x828,0u);Put(action,0x60,0u);Open();assert(Read(menu)&&menu.total==1&&!std::wcscmp(menu.caption[0],L"CANCEL"));
    Sample(false);assert(calls==6&&!Active()); // Empty list still visibly opens.
    // VR controller points to a usable door while native camera hover is zero.
    // The exact displayed action must enter the same list and verified handler.
    BodyDisposal::Target door{};door.ref=123;door.event=0x4567;door.nativeAction=door.action=2;
    NativeContextActions::Entry label{};label.owner=0xabcd;label.event=door.event;label.command=2;lstrcpyW(label.caption,L"OPEN DOOR");
    Offer(Ptr(player),47,99,&door,&label,GetTickCount());Open();assert(Read(menu)&&menu.total==2&&!std::wcscmp(menu.caption[0],L"OPEN DOOR"));
    Sample(false);assert(BodyDisposal::handCalls==1&&BodyDisposal::usedHand.event==door.event&&calls==6&&!Active());
    Offer(Ptr(player),47,99,&door,&label,GetTickCount());Open();BodyDisposal::handAvailable=false;Sample(false);
    assert(BodyDisposal::handCalls==1&&!Active());BodyDisposal::handAvailable=true;
    Offer(Ptr(player),47,99,&door,&label,GetTickCount());Open();Offer(Ptr(player),47,100,&door,&label,GetTickCount());Sample(false);
    assert(BodyDisposal::handCalls==1&&!Active()); // Same address, a different scene generation.
    Offer(Ptr(player),47,100,&door,&label,GetTickCount()-151);Open();assert(Read(menu)&&menu.total==1);Sample(false);
    Offer(Ptr(player),47,100,nullptr,nullptr,GetTickCount());
    omitCurrent=false;Put(player,0x828,2u);Put(player,0x830,Ptr(selectedAction));
    rebuildingActions=true;
    Put(selectedAction,0x48,1u);assert(Filter(action,nullptr,selectedAction));Put(selectedAction,0x48,0u);
    for(unsigned type:{2u,3u,4u,10u,11u}){Put(selectedAction,0x30,type);assert(!Filter(action,nullptr,selectedAction));}
    Put(selectedAction,0x30,2u);mappedCommand=0;assert(Filter(action,nullptr,selectedAction));mappedCommand=17;assert(Filter(action,nullptr,selectedAction));
    mappedCommand=16;Put(player,0x828,16u);assert(Filter(action,nullptr,selectedAction));Put(player,0x828,2u);
    mappedCommand=2;assert(!Filter(action,nullptr,selectedAction));rebuildingActions=false;assert(Filter(action,nullptr,selectedAction));
    // Exercise the actual production detours, not just Refresh's safe builder.
    // InputManager independently calls ActionMenu+DC before the ordinary Tick.
    // Both desktop paths may overwrite HMControl while a VR list is open.
    Put(player,0x828,2u);Put(player,0x82C,std::uintptr_t(0x3210));Put(player,0x830,Ptr(selectedAction));
    Open();legacyMutation=true;unsigned beforeTick=legacyTicks,beforeRefresh=legacyRefreshes;
    DesktopRefresh(action,nullptr);Tick(action,nullptr);unsigned preserved=0;ReadAt(Ptr(player)+0x828,preserved);
    assert(Active()&&preserved==2&&legacyTicks==beforeTick&&legacyRefreshes==beforeRefresh);
    Tick(pickup,nullptr);assert(legacyRefreshes==beforeRefresh&&legacyTicks==beforeTick); // Shared base Tick also retargets the global hero.
    DesktopRefresh(pickup,nullptr);Tick(player,nullptr);assert(legacyRefreshes==beforeRefresh+1&&legacyTicks==beforeTick+1);
    // The exact same objects from a different scene are outside this lease.
    Put(engine,0x90,exe+0x300);DesktopRefresh(action,nullptr);Tick(action,nullptr);
    assert(!Active()&&legacyTicks==beforeTick+2&&legacyRefreshes==beforeRefresh+3);
    Put(engine,0x90,exe+0x200);legacyMutation=false;Sample(false);
    beforeTick=legacyTicks;beforeRefresh=legacyRefreshes;DesktopRefresh(action,nullptr);Tick(action,nullptr);
    assert(legacyTicks==beforeTick+1&&legacyRefreshes==beforeRefresh+1); // Closed desktop behavior is retained.
    // One list combines a door and a story pickup. Weapon and ammo
    // acquisitions are removed by native object type, regardless of their labels.
    nativeAlternatives=false;sourceCounts[0]=2;sourceCounts[1]=4;
    Row(action,0,1,28,0x1238,0x5680);Row(action,1,3,1,0);Put(action,0x60,2u);Put(player,0x828,0u);
    Row(pickup,0,2,16,0x8888,0x9999);Row(pickup,1,2,16,0x1240,0x9898);
    Row(pickup,2,5,16,0x1244,0x9888);Row(pickup,3,3,1,0);Put(pickup,0x60,4u);
    Observe(true,false,false,0,GetTickCount(),1);Service();
    Observe(true,true,false,0,GetTickCount(),1);Service();Expand();
    assert(Read(menu)&&menu.total==3&&!std::wcscmp(menu.caption[0],L"CLOSE LID")&&
        !std::wcscmp(menu.caption[1],L"PICK UP INVITATION")&&!std::wcscmp(menu.caption[2],L"CANCEL"));
    Sample(true,false,-1);
    Observe(true,false,false,0,GetTickCount(),1);Service();
    assert(!Active()&&InteractionGame::queuedPickups==1&&InteractionGame::queuedHand==1&&events==0);
    Put(selectedAction,0,exe+0x390000);Put(reinterpret_cast<void*>(exe),0x390090,exe+0x12B5E0);
    Put(selectedAction,0x30,4u);Put(selectedAction,0x24,std::uintptr_t(0x3210));
    char outfitText[64]{};std::memcpy(outfitText+12,"CHANGE CLOTHES: SUIT",20);
    Put(selectedAction,0x6C,Ptr(outfitText));Put(widgets[0],0xA0,Ptr(const_cast<char*>("LocalizedInZAction")));
    Put(reinterpret_cast<void*>(exe),0x2171FC+17-8,static_cast<unsigned char>(0));
    Row(pickup,0,0,17,0x3210,Ptr(selectedAction));Row(pickup,1,3,1,0);Put(pickup,0x60,2u);
    Row(action,0,3,1,0);Put(action,0x60,1u);sourceCounts[0]=1;sourceCounts[1]=2;
    // A localized disguise row uses the native dispatcher from the same menu.
    Put(player,0x828,17u);Put(player,0x82C,std::uintptr_t(0x3210));Put(player,0x830,Ptr(selectedAction));
    primaryCaption={};primaryCaption.command=17;primaryCaption.owner=0x3210;primaryCaption.event=Ptr(selectedAction);
    lstrcpyW(primaryCaption.caption,L"CHANGE CLOTHES: SUIT");primaryPlayer=Ptr(player);primaryScene=exe+0x200;primaryOSD=Ptr(osd);
    const unsigned clothesCalls=calls;
    Open();wanted=17;wantedOwner=0x3210;wantedEvent=Ptr(selectedAction);Sample(false);
    assert(!Active()&&calls==clothesCalls+1&&InteractionGame::queuedPickups==1&&events==0);
    dispatchResult=false;Open();Sample(false);
    assert(!Active()&&!events);dispatchResult=true;
    Open();
    assert(Read(menu)&&menu.total==2&&!std::wcscmp(menu.caption[0],L"CHANGE CLOTHES: SUIT"));
    Sample(true,true);assert(!Active());
    Put(widgets[0],0xA0,reinterpret_cast<std::uintptr_t>(captions[0]));Put(selectedAction,0x6C,std::uintptr_t(0));
    // A weapon storage command expands into explicit hand choices. A changed
    // item/availability cannot execute a stale selection from the other hand.
    Put(selectedAction,0x30,36u);Put(selectedAction,0x24,std::uintptr_t(0x3210));
    Row(action,0,4,47,0x3210,Ptr(selectedAction));sourceCounts[0]=1;sourceCounts[1]=1;Row(pickup,0,3,1,0);
    Put(player,0x828,47u);Put(player,0x82C,std::uintptr_t(0x3210));Put(player,0x830,Ptr(selectedAction));
    Put(player,0x328,101u);Put(player,0x3A8,202u);
    BodyDisposal::storageMask=3;Open();assert(Read(menu)&&menu.total==3&&std::wcsstr(menu.caption[0],L"LEFT hand")&&std::wcsstr(menu.caption[1],L"RIGHT hand"));
    Sample(false);assert(BodyDisposal::storageCalls==1&&BodyDisposal::storageHand==0);
    Open();Sample(true,false,-1);Sample(false);assert(BodyDisposal::storageCalls==2&&BodyDisposal::storageHand==1);
    Open();Put(player,0x328,303u);Sample(false);assert(BodyDisposal::storageCalls==2&&!Active());
    Open();BodyDisposal::storageMask=0;Sample(false);assert(BodyDisposal::storageCalls==2&&!Active());
    // Personal commands do not depend on a frontmost world action widget.
    BodyDisposal::storageMask=0;Put(player,0x328,0u);Put(player,0x3A8,0u);sourceCounts[0]=sourceCounts[1]=1;
    Row(action,0,3,1,0);Row(pickup,0,3,1,0);Put(player,0x828,0u);
    BodyGrab::held=true;BodyDisposal::destinationAvailable=true;
    Open();assert(Read(menu)&&menu.total==2&&!std::wcscmp(menu.caption[0],L"HIDE BODY"));
    Sample(false);assert(!Active()&&BodyGrab::disposals==1);
    Open();BodyDisposal::destinationAvailable=false;Sample(false);assert(!Active()&&BodyGrab::disposals==1);
    BodyGrab::held=false;
    unsigned char map[0x2C4]{};Put(data,0xA54,Ptr(map));Put(map,0,exe+0x3A08E4);Put(map,0x24,Ptr(widgets[0]));
    Put(reinterpret_cast<void*>(exe),0x3A08E4+0xCC,exe+0x263BB0);Put(reinterpret_cast<void*>(exe),0x3A08E4+0xD0,exe+0x263BE0);
    expectedMap=map;Jump(0x263BB0,reinterpret_cast<void*>(&ShowMap));
    Open();assert(Read(menu)&&menu.total==2&&!std::wcscmp(menu.caption[0],L"CANCEL")&&!std::wcscmp(menu.caption[1],L"MAP"));
    state.selected=1;Sample(false);assert(mapOpens==0&&!Active()&&ConsumeMapRequest()&&!ConsumeMapRequest());
    Open();state.selected=1;Put(data,0xA54,std::uintptr_t(0));Sample(false);assert(mapOpens==0&&!ConsumeMapRequest()); // Stale map object fails closed.
    Put(data,0x68F8,exe+0x3B09F4);Put(reinterpret_cast<void*>(exe),0x3B09F4,exe+0x2CEC20);
    Open();assert(Read(menu)&&menu.total==2&&!std::wcscmp(menu.caption[0],L"CANCEL")&&!std::wcscmp(menu.caption[1],L"BRIEFING"));
    state.selected=1;Sample(false);assert(!Active()&&ConsumeBriefingRequest()&&!ConsumeBriefingRequest());
    Open();state.selected=1;Put(data,0x68F8,std::uintptr_t(0));Sample(false);assert(!ConsumeBriefingRequest());
    Put(player,0xB74,500u);Put(player,0x328,1001u);Put(caseObject,0,Ptr(caseTable));Put(caseTable,0x2C8,exe+0x24B970);Put(caseObject,0x58,500u);
    Jump(0xE5BE0,reinterpret_cast<void*>(&ResolveHeld));Jump(0x2186E0,reinterpret_cast<void*>(&HeldType));Jump(0x202600,reinterpret_cast<void*>(&UseCase));
    Open();assert(Read(menu)&&menu.total==2&&std::wcsstr(menu.caption[0],L"SUITCASE (LEFT"));
    inside[5]=0x25;inside[6]=unsigned(Ptr(caseObject));inside[7]=unsigned(Ptr(caseRifle));Put(contents,0x34,inside);
    Put(caseRifle,0,Ptr(caseTable));
    const auto beforeCase=opens;Sample(false);assert(!Active()&&opens==beforeCase+1&&caseUses==1);
    Open();Put(player,0x328,0u);Sample(false);assert(opens==beforeCase+1&&caseUses==1&&!Active());
    Put(player,0x328,1001u);Put(player,0x3A8,1002u);Put(caseRifle,0,exe+0x3985CC);Put(caseRifle,0x58,500u);
    Jump(0x203EF0,reinterpret_cast<void*>(&PackCase));
    Open();assert(Read(menu)&&menu.total==2&&!std::wcscmp(menu.caption[0],L"PACK RIFLE INTO SUITCASE"));
    Sample(false);assert(!Active()&&casePacks==1);
    Open();Put(player,0x3A8,0u);Sample(false);assert(!Active()&&casePacks==1); // Changed held rifle invalidates frozen row.
    // A sole native row executes immediately even without a direct reference
    // table receipt. Ordinary items never use the rifle assembly animation.
    for(int type:{61,105,195})for(unsigned hand=0;hand<2;++hand){
        caseType=type;contentsType=ItemPolicy::Bomb;
        Put(player,0x328,hand==0?1001u:0u);Put(player,0x3A8,hand==1?1001u:0u);
        Put(caseRifle,0,Ptr(caseTable));
        Open();assert(Read(menu)&&menu.total==2&&std::wcsstr(menu.caption[0],hand?L"RIGHT":L"LEFT"));
        wanted=0x25;wantedOwner=Ptr(caseObject);wantedEvent=0;wantedAux=Ptr(caseRifle);
        const auto beforeRetrieve=calls,beforeAnimation=caseUses,beforeTrack=InteractionGame::caseTracks;
        Sample(false);assert(!Active()&&calls==beforeRetrieve+1&&caseUses==beforeAnimation&&
            InteractionGame::caseTracks==beforeTrack+1&&InteractionGame::trackedCaseItem==Ptr(caseRifle));
    }
    Put(player,0x328,1001u);Put(player,0x3A8,0u);
    caseType=96;Put(caseObject,0x58,501u);Open();assert(Read(menu)&&menu.total==1);Sample(false);
    Put(caseObject,0x58,500u);Put(caseTable,0x2C8,exe+0x24B974);Open();assert(Read(menu)&&menu.total==1);Sample(false);
    Put(caseTable,0x2C8,exe+0x24B970);caseType=0;Open();assert(Read(menu)&&menu.total==1);Sample(false);
    caseType=195;contentsType=4;
    unsigned char boxRefs[0x20]{},boxBlock[0x14]{};
    Put(caseObject,0x8C,Ptr(boxRefs));Put(boxRefs,4,Ptr(boxBlock));Put(boxRefs,8,Ptr(boxBlock));
    Put(boxRefs,0x14,1u);Put(boxRefs,0x18,1u);Put(boxBlock,8,1u);Put(boxBlock,0x10,1002u);
    Put(caseRifle,0,exe+0x3985CC);
    for(unsigned hand=0;hand<2;++hand){
        Put(player,0x328,hand==0?1001u:0u);Put(player,0x3A8,hand==1?1001u:0u);
        VRContextUI::Hint hint{};assert(RifleCaseHint(Ptr(player),hint)&&!std::wcscmp(hint.caption[0],L"RETRIEVE W2000"));
        Offer(Ptr(player),500,9,nullptr,nullptr,GetTickCount(),&hint);
        const auto before=caseUses,beforeOpen=opens;
        Sample(true);Sample(false);assert(!Active()&&caseUses==before+1&&opens==beforeOpen);
    }
    // Both mission rifle containers use the standard rifle extraction animation
    // and packing animation with the exact weapon.
    const char dragunovName[]="SniperRifle_Dragunov_01",fnName[]="Rifle_FN2000_01";
    Put(reinterpret_cast<void*>(exe),0x4031E0,30u);Put(reinterpret_cast<void*>(exe),0x4031E4,exe+0x403300);
    Put(reinterpret_cast<void*>(exe),0x4031E8,24u);Put(reinterpret_cast<void*>(exe),0x4031EC,exe+0x403340);
    std::memcpy(reinterpret_cast<void*>(exe+0x403300),dragunovName,sizeof(dragunovName));
    std::memcpy(reinterpret_cast<void*>(exe+0x403340),fnName,sizeof(fnName));
    Put(caseTable,0x2C4,exe+0x24D700);Jump(0x24D700,reinterpret_cast<void*>(&CanPackCase));
    for(int kind:{RifleFlightcase,RifleContainer})for(unsigned hand=0;hand<2;++hand){
        caseType=kind;contentsType=kind==RifleFlightcase?30:24;
        Put(boxRefs,0x14,1u);Put(player,0x328,hand==0?1001u:0u);Put(player,0x3A8,hand==1?1001u:0u);
        VRContextUI::Hint hint{};assert(RifleCaseHint(Ptr(player),hint)&&hint.nativeCommand==0x25);
        const auto name=kind==RifleFlightcase?L"RETRIEVE Dragunov":L"RETRIEVE FN2000";
        assert(!std::wcscmp(hint.caption[0],name));
        lstrcpynW(hint.caption[0],L"RETRIEVE ITEM",NativeContextActions::CaptionSize);
        Offer(Ptr(player),500,9,nullptr,nullptr,GetTickCount(),&hint);
        wanted=0x25;wantedOwner=Ptr(caseObject);wantedEvent=0;wantedAux=Ptr(caseRifle);
        const auto beforeUse=calls,beforeOpen=opens,beforeAnimation=caseUses,beforeTrack=InteractionGame::caseTracks;
        Sample(true);
        VRContextUI::Hint primary{};Read(menu,&primary);assert(!std::wcscmp(primary.caption[0],name));
        Sample(false);assert(!Active()&&calls==beforeUse&&opens==beforeOpen&&caseUses==beforeAnimation+1&&
            InteractionGame::caseTracks==beforeTrack+1&&InteractionGame::trackedCaseItem==Ptr(caseRifle));
        Put(player,hand==0?0x3A8:0x328,9111u);
        Open();Sample(false);
        assert(!Active()&&calls==beforeUse&&caseUses==beforeAnimation+1&&InteractionGame::caseTracks==beforeTrack+1);
        Put(boxRefs,0x14,0u);Put(player,hand==0?0x3A8:0x328,1002u);
        assert(RifleCaseHint(Ptr(player),hint)&&hint.nativeCommand==0x23);
        Offer(Ptr(player),500,9,nullptr,nullptr,GetTickCount(),&hint);
        wanted=0x23;wantedOwner=Ptr(caseObject);wantedEvent=0;wantedAux=Ptr(caseRifle);
        const auto beforePack=rifleCasePacks;
        Sample(true);Sample(false);assert(!Active()&&calls==beforeUse&&opens==beforeOpen&&rifleCasePacks==beforePack+1&&
            InteractionGame::caseTracks==beforeTrack+1);
        Open();caseStoreAllowed=false;Sample(false);
        assert(!Active()&&calls==beforeUse&&opens==beforeOpen&&rifleCasePacks==beforePack+1);
        caseStoreAllowed=true;
    }
    caseType=105;contentsType=ItemPolicy::Bomb;
    Put(boxRefs,0x14,1u);Put(player,0x328,1001u);Put(player,0x3A8,0u);
    Row(action,0,4,0x25,Ptr(caseObject),0x5690);
    Row(action,1,4,0x25,Ptr(player)+0x81C,0x5694); // Desktop chooser proxy.
    Row(action,2,4,0x2A,Ptr(caseObject),0x5694,Ptr(caseRifle)); // Native direct Retrieve.
    sourceCounts[0]=3;Put(action,0x60,3u);
    VRContextUI::Hint caseHint{};assert(RifleCaseHint(Ptr(player),caseHint)&&caseHint.nativeEvent==Ptr(caseRifle));
    auto nativeRetrieve=caseHint;nativeRetrieve.nativeCommand=0x2A;
    lstrcpynW(nativeRetrieve.caption[0],L"RETRIEVE ITEM",NativeContextActions::CaptionSize);
    assert(RifleCaseHint(Ptr(player),caseHint,&nativeRetrieve)&&caseHint.nativeCommand==0x25);
    Offer(Ptr(player),500,9,nullptr,nullptr,GetTickCount(),&nativeRetrieve);
    Open();assert(Read(menu)&&menu.total==2);
    wanted=0x25;wantedOwner=Ptr(caseObject);wantedEvent=0;wantedAux=Ptr(caseRifle);
    const auto beforeBriefcase=calls,beforeChooser=opens,beforeAssembly=caseUses;
    Sample(false);assert(!Active()&&calls==beforeBriefcase+1&&opens==beforeChooser&&caseUses==beforeAssembly);
    Put(otherCase,0,Ptr(caseTable));
    Offer(Ptr(player),500,9,nullptr,nullptr,GetTickCount());
    for(const int kind:{89,93,99,105,110,111,113})for(const bool held:{false,true}){
        caseType=kind;contentsType=held?ItemPolicy::Bomb:12;
        Put(player,0x328,held?1001u:0u);
        Put(boxRefs,0x14,held?1u:2u);
        // There can be multiple eligible direct Place rows before the native
        // chooser turns up. Keep both verbs and the separate nearby box.
        Row(action,0,4,0x29,Ptr(caseObject),0,Ptr(caseRifle));
        Row(action,1,4,0x29,Ptr(caseObject),0,0x1230);
        Row(action,2,4,0x23,Ptr(caseObject));
        Row(action,3,4,0x2A,Ptr(caseObject),0,Ptr(caseRifle));
        Row(action,4,4,0x25,Ptr(caseObject));
        Row(action,5,4,0x23,Ptr(otherCase));
        sourceCounts[0]=6;Put(action,0x60,6u);
        Open();assert(Read(menu)&&menu.total==4);
        assert(ContainerVerb(entries[0])==0x23&&TransferContainer(entries[0])==Ptr(caseObject));
        assert(ContainerVerb(entries[1])==0x25&&TransferContainer(entries[1])==Ptr(caseObject));
        assert(ContainerVerb(entries[2])==0x23&&TransferContainer(entries[2])==Ptr(otherCase));
        Sample(false,true);assert(!Active());
    }
    // Picking up the empty crate removes the native world Place prompt.
    // The held pistol is eligible only while the stock predicate agrees.
    caseType=111;contentsType=12;
    Put(boxRefs,0x14,0u);Put(player,0x328,1001u);Put(player,0x3A8,1002u);
    Put(caseRifle,0x58,500u);sourceCounts[0]=1;Put(action,0x60,1u);Row(action,0,3,1,0);
    assert(RifleCaseHint(Ptr(player),caseHint)&&caseHint.nativeCommand==0x23&&caseHint.nativeEvent==Ptr(caseRifle));
    Offer(Ptr(player),500,9,nullptr,nullptr,GetTickCount(),&caseHint);
    wanted=0x23;wantedOwner=Ptr(caseObject);wantedEvent=0;wantedAux=Ptr(caseRifle);
    const auto beforeHeldPlace=calls;
    Open();assert(Read(menu)&&menu.total==2&&entries[0].source==14);
    Sample(false);assert(!Active()&&calls==beforeHeldPlace+1);
    Open();caseStoreAllowed=false;Sample(false);caseStoreAllowed=true;
    assert(!Active()&&calls==beforeHeldPlace+1);
    sourceCounts[0]=1;Put(action,0x60,1u);Row(action,0,3,1,0);
    Offer(Ptr(player),500,9,nullptr,nullptr,GetTickCount());
    Put(player,0x3A8,0u);
    Put(player,0x328,0u);
    Put(player,0xB74,0u);
    // The hatch is not the current desktop command and has no native widget.
    unsigned char hatchGeometry[0x60]{};const float hatchBasis[]{0,0,1,0,1,0,1,0,0};Put(hatchGeometry,0,hatchBasis);Put(player,4,Ptr(hatchGeometry));
    BodyDisposal::nearbyHatch=true;Put(player,0xB74,500u);Open();
    assert(Read(menu)&&menu.total==2&&!std::wcscmp(menu.caption[0],L"CLIMB HATCH"));
    const auto hatchCalls=BodyDisposal::handCalls;Sample(false);assert(!Active()&&BodyDisposal::handCalls==hatchCalls+1&&BodyDisposal::usedHand.nativeAction==32);
    Open();BodyDisposal::handAvailable=false;Sample(false);assert(BodyDisposal::handCalls==hatchCalls+1&&!Active());
    BodyDisposal::handAvailable=true;BodyDisposal::nearbyHatch=false;
    BodyDisposal::selectedHatch=true;Open();assert(Read(menu)&&!std::wcscmp(menu.caption[0],L"CLIMB HATCH"));
    Sample(false);assert(!Active()&&BodyDisposal::handCalls==hatchCalls+2);BodyDisposal::selectedHatch=false;
    // Flatline: source-4 hand hint carries PLACE ADMISSION PAPER (29 hex),
    // native action type 7, and a DIFFERENT aux pointer to the selected item.
    // The generic event path has no item argument and asserts in native code.
    BodyDisposal::Target paperTarget{};paperTarget.ref=123;paperTarget.event=0x4567;
    paperTarget.nativeAction=paperTarget.action=7;
    Entry paper{};paper.owner=0x9990;paper.event=0x4567;paper.key=NativeContextActions::Key::X;
    lstrcpyW(paper.caption,L"PLACE ADMISSION PAPER");
    for(unsigned command:{0x29u,0x2Au}){
        paper.command=command;paper.aux=0x180040;
        Offer(Ptr(player),99,9,&paperTarget,&paper,GetTickCount());
        const auto before=calls,beforeHand=BodyDisposal::handCalls;
        Open();assert(Read(menu)&&!std::wcscmp(menu.caption[0],paper.caption));
        wanted=command;wantedOwner=paper.owner;wantedEvent=0;wantedAux=paper.aux;
        Sample(false);
        assert(!Active()&&calls==before+1&&BodyDisposal::handCalls==beforeHand);
    }
    // A different item arriving under the same action cannot reuse this row.
    Offer(Ptr(player),99,9,&paperTarget,&paper,GetTickCount());Open();
    const auto beforeChangedItem=calls;paper.aux+=4;
    Offer(Ptr(player),99,9,&paperTarget,&paper,GetTickCount());Sample(false);
    assert(!Active()&&calls==beforeChangedItem);
    // A missing item never reaches the native item-state assertion either.
    paper.aux=0;Offer(Ptr(player),99,9,&paperTarget,&paper,GetTickCount());Open();Sample(false);
    assert(!Active()&&calls==beforeChangedItem);
    Offer(0,0,0,nullptr,nullptr,GetTickCount());
    camera.Mode(5);Put(camera.controller,0xA8,Ptr(camera.strategy));
    Put(player,0x81C,exe+0x390E5C);player[0xFF5]=0;player[0x104D]=1;
    Put(player,0x828,52u);Put(player,0x82C,std::uintptr_t(0x1234));Put(player,0x830,std::uintptr_t(0));
    wanted=52;wantedOwner=0x1234;wantedEvent=0;const auto closetCalls=calls;
    RequestClosetExit();Service();assert(calls==closetCalls+1);
    Sample(false);Sample(true);Expand();assert(Read(menu)&&!std::wcscmp(menu.caption[0],L"EXIT CLOSET"));
    Sample(false);assert(!Active()&&calls==closetCalls+2);
    Put(player,0x828,51u);wanted=51;camera.Mode(4);
    assert(NativeCloset::ExitCommand(exe,Ptr(data),Ptr(player),reader)==51);
    RequestClosetExit();Service();assert(calls==closetCalls+3);
    Sample(false);Sample(true);Expand();assert(Read(menu)&&!std::wcscmp(menu.caption[0],L"STOP LOOKING THROUGH KEYHOLE"));
    Sample(false);assert(!Active()&&calls==closetCalls+4);
    camera.Mode(2);RequestClosetExit();Service();assert(calls==closetCalls+4);
    // Crouched door menu keeps Keyhole as the default and adds a separately
    // confirmed native Open beside it, without changing the player's stance.
    nativeAlternatives=false;sourceCounts[0]=1;sourceCounts[1]=0;BodyDisposal::handAvailable=true;
    BodyDisposal::doorAlternative=true;BodyDisposal::nearbyHatch=BodyDisposal::selectedHatch=false;
    Put(player,0xB74,47u);Put(player,0x328,0u);Put(player,0x3A8,0u);Put(player,0xB64,0x800u);
    Put(data,0xA54,std::uintptr_t(0));Put(data,0x68F8,std::uintptr_t(0));
    const char keyholeText[]="LOOK THROUGH KEYHOLE",openDoorText[]="OPEN DOOR";
    Put(widgets[1],0xA0,Ptr(const_cast<char*>(keyholeText)));Put(player,0x854+2*12,Ptr(const_cast<char*>(openDoorText)));
    Row(action,0,1,15,0xabcd,0x4567);Put(action,0x60,1u);Put(pickup,0x60,0u);
    const auto openBefore=BodyDisposal::handCalls;
    Open();assert(Read(menu)&&menu.total==3&&menu.selected==0&&!std::wcscmp(menu.caption[0],L"LOOK THROUGH KEYHOLE")&&!std::wcscmp(menu.caption[1],L"OPEN DOOR"));
    state.selected=1;Sample(false);assert(!Active()&&BodyDisposal::handCalls==openBefore+1&&BodyDisposal::usedHand.nativeAction==BodyDisposal::CrouchedDoorOpenAction);
    unsigned stance=0;ReadAt(Ptr(player)+0xB64,stance);assert(stance==0x800u);
    Open();state.selected=1;BodyDisposal::doorAlternative=false;Sample(false);assert(!Active()&&BodyDisposal::handCalls==openBefore+1);
    Open();assert(Read(menu)&&menu.total==2&&!std::wcscmp(menu.caption[0],L"LOOK THROUGH KEYHOLE"));Sample(false,true);Sample(false);
    BodyDisposal::doorAlternative=true;Open();wanted=15;wantedOwner=0xabcd;wantedEvent=0x4567;const auto keyholeBefore=calls;
    Sample(false);assert(!Active()&&calls==keyholeBefore+1&&BodyDisposal::handCalls==openBefore+1);
    // A visible Open is an alternative to the native keyhole primary. The
    // same advertised action is row zero on hold and the only tap target.
    VRContextUI::Hint preview{},pending{};
    preview.ref=123;preview.primary=VRContextUI::Action::Open;preview.key[0]=VRContextUI::Key::Y;
    preview.nativeCommand=2;preview.nativeOwner=0xabcd;preview.nativeEvent=0x4567;
    lstrcpyW(preview.caption[0],L"OPEN DOOR");
    Offer(Ptr(player),47,101,nullptr,nullptr,GetTickCount(),&preview);
    Sample(false);Sample(true,false,-1);
    assert(!Active()&&!Read(menu,&pending)&&pending.ref==123&&state.selected==0);
    Sample(false);assert(!Active()&&BodyDisposal::handCalls==openBefore+2&&calls==keyholeBefore+1);
    Offer(Ptr(player),47,101,nullptr,nullptr,GetTickCount(),&preview);
    Open();
    assert(Read(menu,&pending)&&!pending.ref&&!std::wcscmp(menu.caption[0],L"OPEN DOOR")&&
        !std::wcscmp(menu.caption[1],L"LOOK THROUGH KEYHOLE"));
    Sample(true,false,-1);Sample(false);
    assert(!Active()&&calls==keyholeBefore+2&&BodyDisposal::handCalls==openBefore+2);
    Offer(Ptr(player),47,101,nullptr,nullptr,GetTickCount());
    Sample(true);Sample(false);assert(!Active()&&calls==keyholeBefore+2&&BodyDisposal::handCalls==openBefore+2);
    // Quick weapon appears above the default action without hijacking a tap
    // or the usual hold-and-release. Moving up only selects the new row.
    ContextMenuLogic::GripSample quick{3,0};
    const auto quickSample=[&](bool down,float stick=0,bool moved=false){Sample(down,moved,stick,true,&quick);};
    const auto quickOpen=[&]{quickSample(false);quickSample(true);Expand();};
    quickOpen();
    assert(Read(menu)&&menu.total==4&&menu.selected==1&&
        !std::wcscmp(menu.caption[0],L"INVENTORY")&&!std::wcscmp(menu.caption[1],L"LOOK THROUGH KEYHOLE"));
    quickSample(false);
    assert(calls==keyholeBefore+3&&!QuickInventoryActive());
    quickOpen();quickSample(true,1.f);
    VRQuickInventory::Frame wheel{};
    assert(Read(menu)&&menu.selected==0&&QuickInventoryActive()&&!Active());
    assert(ReadQuickInventory(&wheel)&&wheel.count==24&&wheel.total==32&&wheel.selected==12&&
        wheel.entries[wheel.selected-1].ref==131&&wheel.entries[wheel.selected].ref==100&&wheel.entries[wheel.selected+1].ref==101);
    wchar_t selectedItem[96]{};
    lstrcpyW(wheel.entries[wheel.selected].name,L"Silverballer");
    VRQuickInventory::Ammo ammo{};
    assert(!ReadQuickInventoryAmmo(wheel.serial+1,100,ammo)&&!ammo.Valid());
    assert(ReadQuickInventoryAmmo(wheel.serial,100,ammo)&&ammo.loaded==7&&ammo.reserve==32);
    VRQuickInventory::Caption(wheel,selectedItem,ammo);
    assert(!std::wcscmp(selectedItem,L"Silverballer   7/32"));
    wheel.entries[wheel.selected].flags&=~VRInventoryUI::Firearm;
    VRQuickInventory::Caption(wheel,selectedItem,ammo);
    assert(!std::wcscmp(selectedItem,L"Silverballer"));
    Observe(true,false,false,0,GetTickCount(),0,false,&quick,false);
    Service();assert(QuickInventoryActive()&&!InteractionGame::quickQueued);
    assert(ClaimedGrips().selected&&ClaimedGrips().mask==3);
    quick.down=1;
    Observe(true,true,true,0,GetTickCount(),0,false,&quick);
    assert(!InteractionGame::quickQueued); // The worker only publishes a request.
    Service();quickSample(true,0,true); // Draw while Y stays down and locomotion remains live.
    assert(ReadQuickInventory(&wheel)&&wheel.equipped[0]==100&&wheel.total==31&&wheel.entries[wheel.selected].ref==101);
    assert(InteractionGame::quickQueued==1&&InteractionGame::quickChanged==1&&InteractionGame::quickRefs[0]==100);
    quick.scroll=-1;quickSample(true);
    assert(ReadQuickInventory(&wheel)&&wheel.first&&wheel.entries[wheel.selected].ref==131);
    quick.down=3;quick.scroll=0;quickSample(true);
    quickSample(true);
    assert(ReadQuickInventory(&wheel)&&wheel.equipped[1]==131&&wheel.total==30);
    assert(InteractionGame::quickQueued==2&&InteractionGame::quickChanged==2&&InteractionGame::quickRefs[0]==100&&InteractionGame::quickRefs[1]==131);
    quick.down=2;quickSample(true);quickSample(true);
    assert(ReadQuickInventory(&wheel)&&!wheel.equipped[0]&&wheel.equipped[1]==131&&wheel.total==31);
    assert(InteractionGame::quickQueued==3&&InteractionGame::quickChanged==1&&!InteractionGame::quickRefs[0]);
    assert(wheel.entries[wheel.selected].ref==100&&ring.inventory.entries[ring.visible[0]].item.ref==100);
    Observe(true,false,false,0,GetTickCount(),0,false,&quick);
    assert(InteractionGame::quickQueued==3&&calls==keyholeBefore+3);
    Service();
    assert(!ClaimedGrips().selected&&ClaimedGrips().mask==2&&!QuickInventoryActive());
    quickSample(false);assert(ClaimedGrips().mask==2&&InteractionGame::quickQueued==3);
    quick.down=0;quickSample(false);assert(!ClaimedGrips().mask);
    Put(player,0x3A8,0u);
    quickOpen();quickSample(true,1.f);
    assert(ReadQuickInventory(&wheel)&&wheel.entries[wheel.selected].ref==100);
    quick.scroll=1;quickSample(true);quick.scroll=0;quickSample(false);
    quickOpen();quickSample(true,1.f);
    assert(ReadQuickInventory(&wheel)&&wheel.entries[wheel.selected].ref==101);
    quick.scroll=-1;quickSample(true);quick.scroll=0;
    quick.down=1;Observe(true,true,false,0,GetTickCount(),0,false,&quick);
    quick.valid=0;Sample(true,false,0,false,&quick);
    assert(!Active()&&ClaimedGrips().mask==1&&!ClaimedGrips().selected&&!QuickInventoryActive());
    quick.valid=3;quickSample(true);
    assert(!Active()&&ClaimedGrips().mask==1);
    quick.down=0;quickSample(false);assert(!ClaimedGrips().mask);
    quickOpen();quickSample(true,1.f);quick.down=1;Observe(true,true,false,0,GetTickCount(),0,false,&quick);
    Put(engine,0x90,exe+0x300);quickSample(false);Put(engine,0x90,exe+0x200);
    assert(!QuickInventoryActive()&&InteractionGame::quickQueued==3); // Scene changed before the UI accepted the request.
    InteractionGame::includeDoses=true;
    quick.down=0;quick.scroll=0;quickSample(false);
    ringFocus.selected=100;
    quickOpen();quickSample(true,1.f);
    assert(ReadQuickInventory(&wheel)&&VRQuickInventory::CanGrab(wheel)&&wheel.entries[wheel.selected].type==0x109);
    quick.down=1;quickSample(true);quickSample(true);
    assert(ReadQuickInventory(&wheel)&&wheel.equipped[0]==100&&InteractionGame::quickQueued==4);
    quick.down=0;quickSample(true);quickSample(true);
    assert(ReadQuickInventory(&wheel)&&!wheel.equipped[0]&&wheel.entries[wheel.selected].type==0x109&&InteractionGame::quickQueued==5);
    quickSample(false);
    InteractionGame::includePassive=true;
    ringFocus.selected=100;
    Put(player,0x328,101u);
    const auto deniedBefore=MeleeAudio::denied[0];
    quickOpen();quickSample(true,1.f);
    assert(ReadQuickInventory(&wheel)&&!VRQuickInventory::CanGrab(wheel)&&wheel.pending[0]==101);
    quick.down=1;quickSample(true);quickSample(true);
    assert(MeleeAudio::denied[0]==deniedBefore+1);
    quick.down=0;quickSample(true);
    assert(ReadQuickInventory(&wheel)&&wheel.pending[0]==101&&!wheel.changedMask);
    quickSample(false);
    assert(InteractionGame::quickQueued==5);
    InteractionGame::includePassive=false;
    Put(player,0x328,0u);
    InteractionGame::includeDoses=false;
    Put(data,0x68F8,exe+0x3B09F4);InteractionGame::phone=189;ringFocus.selected=100;
    const auto utility=[]{return std::find_if(entries,entries+count,[](const auto& row){return row.source==9;});};
    quickOpen();assert(utility()==entries+count);
    quickSample(true,1.f);quick.scroll=-1;quickSample(true);
    assert(ReadQuickInventory(&wheel)&&VRQuickInventory::CanGrab(wheel)&&(wheel.entries[wheel.selected].flags&VRInventoryUI::Briefing));
    quick.down=1;quick.scroll=0;quickSample(true);quickSample(true);
    assert(QuickInventoryActive()&&ReadQuickInventory(&wheel)&&wheel.equipped[0]==189&&!ConsumeBriefingRequest()&&InteractionGame::quickQueued==6);
    quickSample(false);quickOpen();assert(utility()!=entries+count);
    state.selected=unsigned(utility()-entries)+unsigned(state.quick);quickSample(false);
    assert(ConsumeBriefingRequest());
    Put(player,0x328,0u);quick.down=0;quickOpen();assert(utility()==entries+count);quickSample(false);
    InteractionGame::phone=0;Put(data,0x68F8,std::uintptr_t(0));
    InteractionGame::includeCoins=true;ringFocus={Ptr(player),0,100};
    quickOpen();quickSample(true,1.f);
    assert(ReadQuickInventory(&wheel)&&wheel.total==31&&wheel.entries[wheel.selected].ref==100);
    quick.down=1;quickSample(true);quickSample(true);
    assert(ReadQuickInventory(&wheel)&&wheel.total==31&&wheel.equipped[0]==100&&wheel.entries[wheel.selected].ref==101);
    quick.down=0;quickSample(true);quickSample(true);
    assert(ReadQuickInventory(&wheel)&&wheel.total==31&&wheel.entries[wheel.selected].ref==100);
    quickSample(false);InteractionGame::includeCoins=false;
    quickSample(false,1.f); // A free stick without Y does not open the wheel.
    assert(!QuickInventoryActive()&&!Active());
    Put(action,0x60,1u);Put(pickup,0x60,0u);Put(player,0x828,0u);
    Row(action,0,4,0x23,0x1260,0x5690);
    inside[0]=unsigned(Ptr(widgets[4]));inside[5]=0x23;inside[6]=0x1260;inside[7]=91;Put(contents,0x34,inside);
    Put(contents,0x30,1u);
    VRContextUI::Hint place{};place.ref=123;place.primary=VRContextUI::Action::Use;place.key[0]=VRContextUI::Key::Y;
    place.nativeCommand=0x23;place.nativeOwner=0x1260;place.nativeEvent=0x5690;lstrcpyW(place.caption[0],L"PLACE ITEM");
    Offer(Ptr(player),99,9,nullptr,nullptr,GetTickCount(),&place);
    const auto beforePlace=calls,beforeOpen=opens,beforeClose=closes;
    wanted=0x23;wantedOwner=0x1260;wantedEvent=0;wantedAux=91;
    Sample(false);Sample(true);assert(!Active());Sample(false);
    assert(!Active()&&calls==beforePlace+1&&opens==beforeOpen+1&&closes==beforeClose+1);
    inside[0]=unsigned(Ptr(widgets[5]));inside[7]=92;Put(contents,0x54,inside);Put(contents,0x30,2u);
    Offer(Ptr(player),99,9,nullptr,nullptr,GetTickCount(),&place);
    Sample(false);Sample(true);Sample(false);
    assert(Active()&&calls==beforePlace+1); // Ambiguous choice remains visible.
    Sample(false,true);assert(!Active());
    FILE* record=_wfopen(tracePath.c_str(),L"rb");assert(record);std::string text;char chunk[4096]{};std::size_t size=0;
    while((size=std::fread(chunk,1,sizeof(chunk),record)))text.append(chunk,size);std::fclose(record);
    assert(text.find("phase=select")!=std::string::npos&&text.find("phase=dispatch-before")!=std::string::npos&&
        text.find("phase=dispatch-after")!=std::string::npos&&text.find("source=2 command=35 owner=00001260 event=00000000 aux=0000005B")!=std::string::npos&&
        text.find("phase=legacy-refresh-blocked")!=std::string::npos);
    DeleteFileW(tracePath.c_str());tracePath.clear();
    assert(builders>=4);VirtualFree(reinterpret_cast<void*>(exe),0,MEM_RELEASE);
    std::puts("Native context menu: real current-action exclusion/rebuild, disabled/pickup filter, exact door dispatch, alternatives, cancel, containers, focus/scene receipts PASS");
}
