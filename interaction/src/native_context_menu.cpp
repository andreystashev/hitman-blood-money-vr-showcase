#include "../../src/runtime_paths.hpp"
#define WIN32_LEAN_AND_MEAN
#include "../../src/game_address.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include <windows.h>
#include "native_context_menu.hpp"
#include "melee_audio.hpp"
#include "../../src/native_closet.hpp"
#include "../../src/native_hostage_action.hpp"
#include "native_body_disposal.hpp"
#include "body_grab.hpp"
#include "interaction_game.hpp"
#include "item_policy.hpp"
#include "../../src/item_caption.hpp"
#include "../../src/native_context_actions.hpp"
#include "../../src/context_menu_logic.hpp"
#include "../../src/game_ui.hpp"
#include "MinHook.h"
#include <atomic>
#include <cstring>
#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <string>

namespace NativeContextMenu {namespace {
using Entry=NativeContextActions::Entry;
using VoidFn=void(__thiscall*)(void*);
using DrawFn=void(__thiscall*)(void*,unsigned,unsigned,unsigned,unsigned);
using DispatchFn=bool(__thiscall*)(void*);
using EventFn=void(__thiscall*)(void*,void*);
using WindowFn=bool(__thiscall*)(void*,bool,bool,void*);
using FilterFn=bool(__thiscall*)(void*,void*);
std::atomic<bool> mapRequested{false};
std::atomic<bool> briefingRequested{false};
std::uintptr_t exe=0;VoidFn originalTick=nullptr;DrawFn originalDraw=nullptr,originalContainerDraw=nullptr;
VoidFn originalRefresh=nullptr;
FilterFn originalFilter=nullptr;bool rebuildingActions=false;
const char* failure="Context menu: not initialized.";
SRWLOCK lock=SRWLOCK_INIT;ContextMenuLogic::Input observed{};VRContextUI::Menu published{};
unsigned observedEpoch=0,consumedEpoch=0;bool observedVrPresentation=false;int observedHand=0;
bool quickOffered=false,quickHighlighted=false;
bool utilityOffered=false;
unsigned consumedGripMask=0,lastValidGripDown=0;
ContextMenuLogic::GripSample observedGrip{};
struct Ring {
    struct Draw {unsigned index=0,hand=0;std::uint32_t tick=0;bool pending=false;};
    InteractionGame::QuickInventory inventory{};
    Draw draw{};
    std::vector<unsigned> visible;
    std::uint32_t taken[2]{},submittedAt[2]{},returns[2]{};
    std::uint32_t serial=0,repeatTick=0;
    unsigned selected=0,readyMask=0;
    int direction=0;
    bool open=false,confirm=false,valid=false,whileHolding=false;
} ring;
struct RingFocus {
    std::uintptr_t player=0;
    std::uint64_t scene=0;
    std::uint32_t selected=0,recent=0,returning=0;
} ringFocus;
std::atomic<bool> ringActive{false};
std::atomic<bool> active{false},expandedActive{false};ContextMenuLogic::State state;
VRContextUI::Hint tapAction{},publishedPrimary{},offeredPrimary{};
std::atomic<bool> movementCancel{false};
float openedPosition[3]{};bool openedPositionValid=false;
Entry entries[96]{};unsigned count=0,serial=0;
std::atomic<bool> closetExitRequested{false};
std::uintptr_t hero=0,scene=0,osdOwned=0,container=0;std::uint32_t body=0;bool serviceBusy=false;
Entry primaryCaption{};std::uintptr_t primaryPlayer=0,primaryScene=0,primaryOSD=0;
std::wstring tracePath;unsigned suppressedSerial=0;
struct HandAction {std::uintptr_t player=0,root=0;std::uint32_t playerRef=0,tick=0;std::uint64_t generation=0;
    BodyDisposal::Target target{};Entry entry{};} offered,pointed;
template<class T> bool ReadAt(std::uintptr_t at,T& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);}
template<class T> bool Write(std::uintptr_t at,const T& value){SIZE_T n=0;return at&&WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);}
const auto reader=[](auto at,auto& value){return ReadAt(at,value);};
void OpenTrace(){
    const auto file=RuntimePaths::ModuleFile(reinterpret_cast<const void*>(&Initialize));
    tracePath=file.empty()?std::wstring{}:RuntimePaths::TraceFromFile(file,L"native-actions.log");
}
void Trace(const char* phase,const Entry* entry=nullptr,int result=-1){
    if(tracePath.empty())return;
    FILE* file=RuntimePaths::OpenLog(tracePath);if(!file)return;
    Entry selected{};
    if(!entry&&state.selected>=unsigned(state.quick)&&state.selected-unsigned(state.quick)<count)
        entry=entries+state.selected-unsigned(state.quick);
    if(entry)selected=*entry;
    std::fprintf(file,"tick=%lu pid=%lu thread=%lu phase=%s serial=%u source=%u command=%u owner=%08lX event=%08lX aux=%08lX player=%08lX scene=%08lX osd=%08lX container=%08lX result=%d\n",
        GetTickCount(),GetCurrentProcessId(),GetCurrentThreadId(),phase,serial,selected.source,selected.command,
        static_cast<unsigned long>(selected.owner),static_cast<unsigned long>(selected.event),static_cast<unsigned long>(selected.aux),
        static_cast<unsigned long>(hero),static_cast<unsigned long>(scene),static_cast<unsigned long>(osdOwned),static_cast<unsigned long>(container),result);
    std::fclose(file); // Persist the before-call receipt if the native callback crashes.
}
bool WorldPosition(std::uintptr_t actor,float (&point)[3]){
    std::uintptr_t geometry=0,visited[32]{};unsigned depth=0;point[0]=point[1]=point[2]=0;
    if(!ReadAt(actor+4,geometry)||!geometry)return false;
    while(geometry){
        if(depth==32)return false;
        for(unsigned i=0;i<depth;++i)if(visited[i]==geometry)return false;
        visited[depth++]=geometry;float matrix[9]{},translation[3]{},next[3]{};std::uintptr_t parent=0;
        if(!ReadAt(geometry,matrix)||!ReadAt(geometry+0x24,translation)||!ReadAt(geometry+0x50,parent))return false;
        for(unsigned a=0;a<3;++a)next[a]=point[0]*matrix[6+a]+point[1]*matrix[3+a]+point[2]*matrix[a]+translation[a];
        for(float value:next)if(!std::isfinite(value))return false;
        std::memcpy(point,next,sizeof(next));geometry=parent;
    }
    return true;
}
bool Identity(std::uintptr_t& player,std::uintptr_t& root,std::uintptr_t& osd,bool opening,bool wheel=false){
    const auto ui=GameUI::Read(exe,reader);const auto policy=GameUI::Decide(ui);
    std::uintptr_t system=0,engine=0,table=0,data=0;
    player=ui.player;
    return player&&(opening?policy.nativeListsAllowed:policy.nativeInventoryAllowed)&&(wheel||!ui.inventoryWindow)&&
        ReadAt(GameAddress::At(exe,0x420820),system)&&system&&ReadAt(system+GameLayout::SystemEngineOffset(),engine)&&engine&&ReadAt(engine+0x90,root)&&root&&
        ReadAt(GameAddress::At(exe,0x42083C),data)&&data&&ReadAt(data+0xA4C,osd)&&osd&&ReadAt(osd,table)&&table==GameAddress::At(exe,0x39FFE4)&&
        ReadAt(player+0x81C,table)&&table==GameAddress::At(exe,0x390E5C);
}
bool MatchesList(void* object,std::uintptr_t osd,bool includePickup){
    const auto matches=[&](unsigned offset,unsigned expected){std::uintptr_t menu=0,table=0;
        return ReadAt(osd+offset,menu)&&menu==reinterpret_cast<std::uintptr_t>(object)&&ReadAt(menu,table)&&table==GameAddress::At(exe,expected);};
    return matches(0x1E8,0x3A13B4)||(includePickup&&matches(0x1C0,0x3A12D4));
}
bool OwnsList(void* object,bool includePickup=false){
    if(!active.load()||!hero||!scene||!osdOwned)return false;
    ContextMenuLogic::Input input{};AcquireSRWLockShared(&lock);input=observed;ReleaseSRWLockShared(&lock);
    if(!input.enabled||GetTickCount()-input.tick>150)return false;
    std::uintptr_t player=0,root=0,osd=0;
    if(!Identity(player,root,osd,false)||player!=hero||root!=scene||osd!=osdOwned)return false;
    return MatchesList(object,osd,includePickup);
}
bool Selected(std::uintptr_t player,const Entry& entry){
    unsigned command=0;std::uintptr_t owner=0,event=0;
    return entry.command>1&&(entry.source==0||NativeContextActions::PickupIsAction(exe,entry,reader))&&ReadAt(player+0x828,command)&&ReadAt(player+0x82C,owner)&&ReadAt(player+0x830,event)&&
        command==entry.command&&owner==entry.owner&&event==entry.event;
}
void CachePrimary(std::uintptr_t player,std::uintptr_t root,std::uintptr_t osd){
    Entry formatted{};
    bool found=NativeContextActions::Current(exe,player,reader,formatted)&&
        (formatted.source==0||NativeContextActions::PickupIsAction(exe,formatted,reader));
    if(!found){
        // The native alternatives list excludes this primary event. Dynamic
        // mission actions need not have had a desktop text widget yet.
        Entry selected{};unsigned type=0;unsigned char flags=0;std::uintptr_t table=0;
        using Map=unsigned(__thiscall*)(void*,unsigned,void*,bool);
        if(ReadAt(player+0x81C,table)&&table==GameAddress::At(exe,0x390E5C)&&
           ReadAt(player+0x828,selected.command)&&selected.command>=2&&selected.command<=60&&
           ReadAt(player+0x82C,selected.owner)&&selected.owner&&ReadAt(player+0x830,selected.event)&&selected.event&&
           ReadAt(selected.event+0x30,type)&&type!=0&&type!=9&&
           ReadAt(selected.event+0x48,flags)&&!(flags&7)&&
           reinterpret_cast<Map>(GameAddress::At(exe,0x2172F0))(reinterpret_cast<void*>(player+0x81C),type,reinterpret_cast<void*>(selected.event),false)==selected.command&&
           NativeContextActions::SelectedCaption(exe,player,selected.event,selected.command,reader,selected.caption)){
            selected.key=NativeContextActions::Key::X;formatted=selected;found=true;
        }
    }
    if(found){
        primaryCaption=formatted;primaryPlayer=player;primaryScene=root;primaryOSD=osd;
    }else if(primaryPlayer!=player||primaryScene!=root||primaryOSD!=osd||!Selected(player,primaryCaption)){
        primaryCaption={};primaryPlayer=primaryScene=primaryOSD=0;
    }
}
std::uintptr_t MapObject(){
    std::uintptr_t data=0,map=0,table=0,window=0,open=0,close=0;
    return ReadAt(GameAddress::At(exe,0x42083C),data)&&ReadAt(data+0xA54,map)&&map&&ReadAt(map,table)&&table==GameAddress::At(exe,0x3A08E4)&&
        ReadAt(table+0xCC,open)&&open==GameAddress::At(exe,0x263BB0)&&ReadAt(table+0xD0,close)&&close==GameAddress::At(exe,0x263BE0)&&
        ReadAt(map+0x24,window)&&window?map:0;
}
bool BriefingAvailable(){
    std::uintptr_t data=0,table=0,load=0;
    // BriefingControl is embedded in this EXE's game data, not a pointer.
    return ReadAt(GameAddress::At(exe,0x42083C),data)&&data&&ReadAt(data+0x68F8,table)&&table==GameAddress::At(exe,0x3B09F4)&&
        ReadAt(table,load)&&load==GameAddress::At(exe,0x2CEC20);
}
constexpr int RifleFlightcase=96, RifleContainer=114;
bool SniperSuitcase(int type){return type==61||type==195;}
bool RifleCase(int type){return type==RifleFlightcase||type==RifleContainer||type==195;}
bool AnimatedRifleCase(int boxType,int itemType){
    if(itemType==4)return SniperSuitcase(boxType);
    return RifleCase(boxType)&&(itemType==6||(itemType>=22&&itemType<=31));
}
const wchar_t* CaseItemName(unsigned hand,int type){
    struct Name {int type=0;wchar_t text[64]{};};
    static Name names[2];
    auto& name=names[hand];
    if(name.type!=type){name.type=type;ItemCaption::Get(exe,type,name.text,reader);}
    return name.text;
}
std::uintptr_t ResolveItem(unsigned ref){
    using Resolve=std::uintptr_t(__cdecl*)(unsigned);
    const auto resolve=reinterpret_cast<Resolve>(GameAddress::At(exe,0xE5BE0));
    return ref&&resolve?resolve(ref):0;
}
int ItemType(std::uintptr_t object){
    using Type=int(__cdecl*)(void*);
    const auto type=reinterpret_cast<Type>(GameAddress::At(exe,0x2186E0));
    return object&&type?type(reinterpret_cast<void*>(object)):0;
}
int CaseType(std::uintptr_t object){
    std::uintptr_t table=0,method=0;
    return ReadAt(object,table)&&table&&ReadAt(table+0x2C8,method)&&method&&method==GameAddress::At(exe,0x24B970)?ItemType(object):0;
}
std::uintptr_t HeldCase(std::uintptr_t player,unsigned hand,unsigned& ref,int* itemType=nullptr){
    ref=0;unsigned playerRef=0,owner=0;
    if(hand>1||!ReadAt(player+0xB74,playerRef)||!playerRef||!ReadAt(player+(hand?0x3A8:0x328),ref)||!ref)return 0;
    const auto object=ResolveItem(ref);
    if(!object||!ReadAt(object+0x58,owner)||owner!=playerRef)return 0;
    const int type=CaseType(object);
    if(itemType)*itemType=type;
    return type>0?object:0;
}
bool HeldCaseRifle(std::uintptr_t player,unsigned caseHand,unsigned& rifleRef){
    rifleRef=0;unsigned playerRef=0,owner=0;std::uintptr_t table=0;
    if(caseHand>1||!ReadAt(player+0xB74,playerRef)||!playerRef||
       !ReadAt(player+(caseHand?0x328:0x3A8),rifleRef)||!rifleRef)return false;
    const auto rifle=ResolveItem(rifleRef);
    return rifle&&ReadAt(rifle,table)&&table>=GameAddress::At(exe,0x350000)&&table<GameAddress::At(exe,0x420000)&&
        ReadAt(rifle+0x58,owner)&&owner==playerRef&&
        ItemType(rifle)==4;
}
std::uintptr_t SoleCaseItem(std::uintptr_t box){
    // ZItemContainer::m_containedItems is the REFTAB pointer at +8C.
    std::uintptr_t inventory=0,block=0,tail=0,next=0,table=0;unsigned count=0,words=0,used=0,ref=0;
    if(!ReadAt(box+0x8C,inventory)||!inventory||!ReadAt(inventory+0x14,count)||count!=1||
       !ReadAt(inventory+0x18,words)||words!=1||!ReadAt(inventory+4,block)||!block||
       !ReadAt(inventory+8,tail)||tail!=block||!ReadAt(block+4,next)||next||
       !ReadAt(block+8,used)||used!=1||!ReadAt(block+0x10,ref))return 0;
    const auto item=ResolveItem(ref);
    return item&&item!=box&&ReadAt(item,table)&&table>=GameAddress::At(exe,0x350000)&&
        table<GameAddress::At(exe,0x420000)&&ItemType(item)>0?item:0;
}
std::uintptr_t HeldPackItem(std::uintptr_t player,unsigned hand,std::uintptr_t box,bool rifle){
    std::uintptr_t table=0,method=0,contents=0;
    unsigned playerRef=0,owner=0,ref=0,count=0;
    if(!ReadAt(box+0x8C,contents)||!contents||!ReadAt(contents+0x14,count)||(rifle&&count)||
       !ReadAt(player+0xB74,playerRef)||!ReadAt(player+(hand?0x328:0x3A8),ref))return 0;
    const auto item=ResolveItem(ref);
    if(!item||item==box||!ReadAt(item+0x58,owner)||owner!=playerRef||
       (rifle&&!ItemPolicy::Firearm(ItemType(item))))return 0;
    // This is the predicate used by the stock "Place" contents builder.
    using CanStore=bool(__thiscall*)(void*,void*);
    if(!ReadAt(box,table)||!table||!ReadAt(table+0x2C4,method)||!method||method!=GameAddress::At(exe,0x24D700)||
       !reinterpret_cast<CanStore>(method)(reinterpret_cast<void*>(box),reinterpret_cast<void*>(item)))return 0;
    return item;
}
bool CaseAction(std::uintptr_t player,unsigned hand,Entry& entry){
    unsigned ref=0;int type=0;
    const auto box=HeldCase(player,hand,ref,&type);
    if(!box)return false;
    entry={};entry.source=7;entry.command=0x25;entry.owner=box;entry.aux=hand;entry.menu=ref;
    const auto stored=SoleCaseItem(box);
    if(!stored&&SniperSuitcase(type)){
        unsigned rifleRef=0;
        if(HeldCaseRifle(player,hand,rifleRef)){
            entry.source=10;entry.event=rifleRef;
            lstrcpynW(entry.caption,L"PACK RIFLE INTO SUITCASE",NativeContextActions::CaptionSize);
            return true;
        }
    }
    if(!stored&&RifleCase(type)){
        if(const auto item=HeldPackItem(player,hand,box,true)){
            entry.source=10;entry.command=0x23;entry.event=item;
            lstrcpynW(entry.caption,L"PACK WEAPON INTO CASE",NativeContextActions::CaptionSize);
            return true;
        }
    }
    if(stored){
        entry.source=13;entry.event=stored;
        const int itemType=ItemType(stored);
        const auto name=CaseItemName(hand,itemType);
        if(*name)
            std::swprintf(entry.caption,NativeContextActions::CaptionSize,L"RETRIEVE %ls",name);
        else lstrcpynW(entry.caption,AnimatedRifleCase(type,itemType)?L"RETRIEVE RIFLE":L"RETRIEVE ITEM",NativeContextActions::CaptionSize);
    }else{
        std::uintptr_t contents=0;unsigned items=0;
        if(ReadAt(box+0x8C,contents)&&ReadAt(contents+0x14,items)&&!items)return false;
        std::swprintf(entry.caption,NativeContextActions::CaptionSize,L"RETRIEVE FROM SUITCASE (%ls hand)",hand?L"RIGHT":L"LEFT");
    }
    return true;
}
bool HeldContainerPlace(std::uintptr_t player,unsigned hand,Entry& entry){
    unsigned ref=0;int type=0;
    const auto box=HeldCase(player,hand,ref,&type);
    if(!box||RifleCase(type)||SniperSuitcase(type))return false;
    const auto item=HeldPackItem(player,hand,box,false);
    if(!item)return false;
    entry={};entry.source=14;entry.command=0x23;entry.owner=box;entry.event=item;
    entry.aux=hand;entry.menu=ref;
    const auto name=CaseItemName(hand,ItemType(item));
    if(*name)std::swprintf(entry.caption,NativeContextActions::CaptionSize,L"PLACE %ls",name);
    else lstrcpynW(entry.caption,L"PLACE ITEM",NativeContextActions::CaptionSize);
    return true;
}
unsigned ContainerVerb(const Entry& row){
    if(row.source==10||row.command==0x23||row.command==0x29)return 0x23;
    if(row.command==0x25||row.command==0x2A)return 0x25;
    return 0;
}
std::uintptr_t TransferContainer(const Entry& row){
    if(!ContainerVerb(row))return 0;
    if(CaseType(row.owner))return row.owner;
    std::uintptr_t table=0,inRange=0,eventOwner=0;
    if(ReadAt(row.event,table)&&ReadAt(table+0x90,inRange)&&inRange==GameAddress::At(exe,0x12B5E0)&&
       ReadAt(row.event+0x24,eventOwner)&&CaseType(eventOwner))return eventOwner;
    return 0;
}
unsigned TransferPriority(const Entry& row){
    if(row.source==10||row.source==13)return 2;
    if(row.command==0x23||row.command==0x25)return 1;
    return 0;
}
bool SameContainerAction(const Entry& a,const Entry& b){
    const auto box=TransferContainer(a);
    return box&&box==TransferContainer(b)&&ContainerVerb(a)==ContainerVerb(b)&&
        (TransferPriority(a)||TransferPriority(b)||(a.aux&&a.aux==b.aux));
}
void MergeContainerActions(){
    for(unsigned i=0;i<count;++i){
        if(!ContainerVerb(entries[i]))continue;
        for(unsigned j=i+1;j<count;){
            if(!SameContainerAction(entries[i],entries[j])){++j;continue;}
            const bool replace=TransferPriority(entries[j])>TransferPriority(entries[i]);
            if(replace)entries[i]=entries[j];
            std::move(entries+j+1,entries+count,entries+j);--count;
            if(replace)j=i+1;
        }
    }
}
bool SameCaseRetrieval(const Entry& direct,const Entry& row){
    if(direct.source!=13||(row.command!=0x25&&row.command!=0x2A)||
       (row.source>1&&row.source!=4))return false;
    // The stock root menu has both Retrieve Item (opens contents) and
    // Retrieve (uses an explicit item). Keep separate verified containers.
    if(row.owner==direct.owner||row.owner==direct.event)return true;
    if(const auto box=TransferContainer(row))return box==direct.owner||SoleCaseItem(box)==direct.event;
    if(row.event==direct.owner||row.event==direct.event||row.aux==direct.event)return true;
    // A root Retrieve Item without a real container is the stock chooser
    // proxy. An authored direct Retrieve can target an unrelated prop.
    if(row.command==0x25)return true;
    std::uintptr_t table=0,inRange=0,eventOwner=0;
    return ReadAt(row.event,table)&&ReadAt(table+0x90,inRange)&&inRange==GameAddress::At(exe,0x12B5E0)&&
        ReadAt(row.event+0x24,eventOwner)&&(eventOwner==direct.owner||eventOwner==direct.event);
}
Entry HintAction(const VRContextUI::Hint& hint){
    Entry row{};row.command=hint.nativeCommand;row.owner=hint.nativeOwner;row.event=hint.nativeEvent;return row;
}
bool SelectedClosetExit(std::uintptr_t player,Entry& entry){
    std::uintptr_t data=0;
    const unsigned exit=ReadAt(GameAddress::At(exe,0x42083C),data)?NativeCloset::ExitCommand(exe,data,player,reader):0;
    if(!exit)return false;
    entry={};entry.source=11;entry.command=exit;
    if(!ReadAt(player+0x82C,entry.owner)||!entry.owner||!ReadAt(player+0x830,entry.event))return false;
    lstrcpynW(entry.caption,exit==51?L"STOP LOOKING THROUGH KEYHOLE":L"EXIT CLOSET",NativeContextActions::CaptionSize);
    return true;
}
void AppendPersonalActions(std::uintptr_t player){
    Entry exit{};
    if(count<94&&SelectedClosetExit(player,exit)){
        auto* found=std::find_if(entries,entries+count,[&](const Entry& row){return row.command==exit.command;});
        if(found==entries+count)++count;
        *found=exit;
        std::rotate(entries,found,found+1);
    }
    // A ceiling hatch need not be the desktop camera's selected action.
    // Discover it from the bounded traversal cache and retain native mission
    // availability. Opening X is the explicit traversal intent.
    float eye[3]{};BodyDisposal::Target hatch{};Entry hatchLabel{};
    if(count<94&&WorldPosition(player,eye)){
        // House of Cards anchors the roof hatch ~400 cm above the player
        // root. A 150+200 cm eye search excluded it despite native permission.
        // Centre this hatch-only query higher; Nearby still calls InRange.
        eye[1]+=250.f;
        bool found=BodyDisposal::Nearby(player,eye,hatch,200.f,32)&&BodyDisposal::Caption(player,hatch,hatchLabel);
        // A stock-selected hatch can be absent from the budgeted scene cache
        // and its desktop widget can be suppressed by manual traversal.
        if(!found)found=BodyDisposal::ContextHint(player,eye,200.f,hatch,hatchLabel)&&hatch.nativeAction==32&&hatchLabel.command==32;
        if(found){
            bool duplicate=false;for(unsigned i=0;i<count;++i)if(entries[i].event==hatch.event&&entries[i].owner==hatchLabel.owner)duplicate=true;
            if(!duplicate){auto& entry=entries[count++];entry=hatchLabel;entry.source=8;entry.menu=hatch.ref;entry.aux=32;}
        }
    }
    for(unsigned h=0;h<2&&count<94;++h){
        Entry entry{};
        if(CaseAction(player,h,entry)){
            const auto sameCaseAction=[&](const Entry& row){
                return SameContainerAction(entry,row)||SameCaseRetrieval(entry,row);
            };
            auto* duplicate=std::find_if(entries,entries+count,sameCaseAction);
            if(duplicate!=entries+count){
                *duplicate=entry;
                count=unsigned(std::remove_if(duplicate+1,entries+count,sameCaseAction)-entries);
            }else entries[count++]=entry;
        }
        // A world action can disappear once the container is picked up.
        // Fill that slot only when stock validation accepts the held item.
        if(count<94&&HeldContainerPlace(player,h,entry)&&std::none_of(entries,entries+count,[&](const Entry& row){
            return SameContainerAction(entry,row);
        }))entries[count++]=entry;
    }
}
void AppendUtilityActions(){
    if(!utilityOffered)return;
    if(MapObject()&&count<94){auto& entry=entries[count++];entry={};entry.source=6;entry.command=61;lstrcpynW(entry.caption,L"MAP",NativeContextActions::CaptionSize);}
    if(BriefingAvailable()&&count<95){auto& entry=entries[count++];entry={};entry.source=9;entry.command=62;lstrcpynW(entry.caption,L"BRIEFING",NativeContextActions::CaptionSize);}
}
void AppendCrouchedDoorOpen(std::uintptr_t player){
    for(unsigned i=0;i<count&&count<95;++i){const auto keyhole=entries[i];if(keyhole.command!=15||!keyhole.owner||!keyhole.event)continue;
        bool listed=false;for(unsigned j=0;j<count;++j)
            if(entries[j].owner==keyhole.owner&&entries[j].event==keyhole.event&&entries[j].command==2)listed=true;
        if(listed)continue;
        BodyDisposal::Target door{};Entry open{};
        if(!BodyDisposal::CrouchedDoorOpen(player,keyhole.owner,keyhole.event,door)||
           !NativeContextActions::SelectedCaption(exe,player,keyhole.event,2,reader,open.caption))continue;
        open.owner=keyhole.owner;open.event=keyhole.event;open.command=2;open.key=NativeContextActions::Key::X;
        open.source=12;open.menu=door.ref;
        std::move_backward(entries+i+1,entries+count,entries+count+1);entries[i+1]=open;++count;++i;
    }
}
void Publish(){VRContextUI::Menu out{};
    AcquireSRWLockExclusive(&lock);
    const bool quickSelected=state.QuickSelected()&&ring.open;
    if(quickSelected!=quickHighlighted){
        if(!quickSelected)consumedGripMask|=lastValidGripDown;
        quickHighlighted=quickSelected;
    }
    if(state.Visible()){
        out.open=1;out.serial=serial;out.total=state.EntryCount();out.selected=state.selected;
        constexpr auto capacity=VRContextUI::VisibleActions;
        if(out.total>capacity&&state.selected>=capacity-1)
            out.first=std::min(state.selected-2,out.total-(capacity-1));
        out.count=std::min(out.total,capacity);
        for(unsigned i=0;i<out.count;++i){
            const unsigned entry=out.Entry(i);
            if(state.quick&&!entry)lstrcpynW(out.caption[i],L"INVENTORY",NativeContextActions::CaptionSize);
            else std::memcpy(out.caption[i],entries[entry-unsigned(state.quick)].caption,sizeof(out.caption[i]));
        }
    }
    published=out;publishedPrimary=state.open&&!state.expanded?tapAction:VRContextUI::Hint{};
    ReleaseSRWLockExclusive(&lock);
    active=state.open;expandedActive=state.Visible()&&!ringActive.load();
}
void UpdateRingRows(){
    const auto previous=ring.visible.empty()?ringFocus.selected:ring.inventory.entries[ring.visible[ring.selected]].item.ref;
    auto selected=ring.selected;
    auto recent=ring.inventory.entries.size();
    const auto available=[&](const VRInventoryUI::Item& item){
        return item.ref&&item.ref!=ring.inventory.held[0]&&item.ref!=ring.inventory.held[1];
    };
    // Keep every native coin receipt. Only the representative is visible,
    // so another coin can be taken immediately after drawing or dropping one.
    std::size_t coin=ring.inventory.entries.size();
    const auto preferredCoin=ringFocus.returning?ringFocus.returning:previous;
    for(std::size_t i=0;i<ring.inventory.entries.size();++i){
        const auto& item=ring.inventory.entries[i].item;
        if(item.type==ItemPolicy::Coin&&available(item)){
            if(coin==ring.inventory.entries.size())coin=i;
            if(item.ref==preferredCoin){coin=i;break;}
        }
    }
    ring.visible.clear();
    for(unsigned i=0;i<ring.inventory.entries.size();++i){
        const auto& item=ring.inventory.entries[i].item;
        const auto ref=item.ref;
        if(!available(item)||(item.type==ItemPolicy::Coin&&i!=coin))continue;
        if(ref==ringFocus.returning){
            ringFocus.recent=ringFocus.selected=ref;
            ringFocus.returning=0;
            recent=ring.visible.size();
        }else if(ref==ringFocus.recent&&!ringFocus.returning)recent=ring.visible.size();
        if(ref==previous)selected=unsigned(ring.visible.size());
        ring.visible.push_back(i);
    }
    if(recent<ring.visible.size()){
        if(ring.inventory.entries[ring.visible[recent]].item.ref==ringFocus.selected)selected=unsigned(recent);
        std::rotate(ring.visible.begin(),ring.visible.begin()+recent,ring.visible.begin()+recent+1);
        if(selected==recent)selected=0;
        else if(selected<recent)++selected;
    }
    ring.selected=ring.visible.empty()?0:std::min(selected,unsigned(ring.visible.size()-1));
}
void BeginRing(std::uintptr_t player,bool whileHolding=false){
    InteractionGame::QuickInventory inventory{};
    if(!whileHolding)InteractionGame::PrepareBriefingPhone(player);
    InteractionGame::ReadQuickInventory(player,inventory);
    if(inventory.player!=player)return;
    if(inventory.entries.empty())return;
    AcquireSRWLockExclusive(&lock);
    if(ringFocus.player!=player||ringFocus.scene!=inventory.sceneEpoch)
        ringFocus={player,inventory.sceneEpoch};
    ring={};
    ring.open=ring.valid=true;ring.whileHolding=whileHolding;
    ring.serial=serial;ring.inventory=std::move(inventory);
    ring.readyMask=observedGrip.valid&~observedGrip.down;
    UpdateRingRows();
    ringActive=true;
    ReleaseSRWLockExclusive(&lock);
}
void EndRing(){
    AcquireSRWLockExclusive(&lock);
    ring.open=ring.confirm=false;
    ringActive=false;
    ReleaseSRWLockExclusive(&lock);
}
void Close(bool nativeSafe);
void BeginQuickRing(std::uintptr_t player,std::uintptr_t root,std::uintptr_t osd,bool whileHolding){
    hero=player;scene=root;osdOwned=osd;count=0;body=0;tapAction={};pointed={};openedPositionValid=false;
    ++serial;state.BeginQuick();BeginRing(player,whileHolding);
    if(!ringActive.load())Close(false);
}
void DrawFromRing(std::uintptr_t player){
    unsigned held[2]{};
    if(!ReadAt(player+0x328,held[0])||!ReadAt(player+0x3A8,held[1]))return;
    const auto now=GetTickCount();
    AcquireSRWLockExclusive(&lock);
    auto& inventory=ring.inventory;
    if(held[0]!=inventory.held[0]||held[1]!=inventory.held[1]){
        const auto visit=ring.serial;
        ReleaseSRWLockExclusive(&lock);
        InteractionGame::QuickInventory updated{};
        InteractionGame::ReadQuickInventory(player,updated);
        AcquireSRWLockExclusive(&lock);
        if(!ring.open||ring.serial!=visit||updated.player!=player||updated.sceneEpoch!=inventory.sceneEpoch){
            ReleaseSRWLockExclusive(&lock);return;
        }
        // Re-read the committed rows and stock reserve after a transfer. An
        // overflow or a replacement at the shoulder can delete a different row.
        const auto previous=ring.visible.empty()?0:inventory.entries[ring.visible[ring.selected]].item.ref;
        if(previous)ringFocus.selected=previous;
        ring.visible.clear();ring.draw={};inventory=std::move(updated);
        if(ringFocus.returning&&std::none_of(inventory.entries.begin(),inventory.entries.end(),[&](const auto& row){
            return row.item.ref==ringFocus.returning;
        }))ringFocus.returning=0;
        UpdateRingRows();
        std::copy_n(inventory.held,2,held);
    }
    unsigned putMask=0;
    for(unsigned h=0;h<2;++h){
        const unsigned bit=1u<<h;
        if(ring.submittedAt[h]&&(held[h]==ring.taken[h]||now-ring.submittedAt[h]>2000))ring.submittedAt[h]=0;
        if(!ring.submittedAt[h]&&ring.taken[h]!=held[h])ring.taken[h]=0;
        if(!ring.returns[h])continue;
        if(ring.returns[h]==held[h]&&!(observedGrip.blocked&bit))putMask|=bit;
        else if(!ring.submittedAt[h]||ring.returns[h]!=ring.taken[h])ring.returns[h]=0;
    }
    const auto request=ring.draw;
    if(!putMask)ring.draw={};
    const unsigned blocked=inventory.blockedMask|observedGrip.blocked;
    const bool live=ring.valid;
    const bool valid=live&&request.pending&&now-request.tick<=200&&
        (observedGrip.valid&observedGrip.down&(1u<<request.hand));
    ReleaseSRWLockExclusive(&lock);
    if(!live)return;
    if(putMask){
        for(unsigned h=0;h<2;++h)if(putMask&(1u<<h))held[h]=0;
        if(InteractionGame::QueueQuickInventory(player,inventory,held,putMask,putMask)){
            AcquireSRWLockExclusive(&lock);
            for(unsigned h=0;h<2;++h)if(putMask&(1u<<h)){
                ringFocus.returning=ring.returns[h];ring.returns[h]=0;
            }
            ReleaseSRWLockExclusive(&lock);
            for(unsigned h=0;h<2;++h)if(putMask&(1u<<h))MeleeAudio::PlayInventoryCue(h,MeleeAudio::InventoryCue::Store);
        }
        return;
    }
    if(!valid)return;
    const auto& selected=inventory.entries[request.index].item;
    const auto ref=selected.ref;
    const auto hand=request.hand,other=1-hand;
    if(held[hand]==ref)return;
    held[hand]=ref;
    unsigned changed=1u<<hand;
    if(held[other]==ref){held[other]=0;changed|=1u<<other;}
    const bool accepted=ref&&!(changed&blocked)&&InteractionGame::QueueQuickInventory(player,inventory,held,changed);
    if(accepted){
        AcquireSRWLockExclusive(&lock);
        ring.taken[hand]=ref;ring.submittedAt[hand]=now;
        if(!inventory.entries[request.index].dropsToWorld&&((observedGrip.valid&~observedGrip.down)&(1u<<hand)))ring.returns[hand]=ref;
        ReleaseSRWLockExclusive(&lock);
    }
    MeleeAudio::PlayInventoryCue(hand,accepted?MeleeAudio::InventoryCue::Take:MeleeAudio::InventoryCue::Denied);
}
void CloseContainer(){
    if(container){Trace("container-close-before");reinterpret_cast<WindowFn>(GameAddress::At(exe,0x260E50))(reinterpret_cast<void*>(osdOwned),false,true,nullptr);Trace("container-close-after");
        std::uintptr_t action=0;if(ReadAt(osdOwned+0x1E8,action)&&action)Write(action+0x808,std::uintptr_t(0));}
    container=0;
}
void Close(bool nativeSafe){if(ringActive.load())EndRing();if(nativeSafe)CloseContainer();else container=0;state.open=false;count=0;body=0;tapAction={};hero=scene=osdOwned=0;openedPositionValid=false;Publish();}
bool __fastcall Filter(void* menu,void*,void* candidate){
    const bool excluded=originalFilter(menu,candidate);
    if(!excluded||!rebuildingActions||!candidate)return excluded;
    // 66BF30 builds alternatives to the current action. Its D8 filter skips
    // the exact HMControl+0C/+14 selection because desktop 66D5A0 retains
    // that first row. A complete VR rebuild must retain this action too.
    // Its early type exclusions also include doors (2/3), not just pickups.
    // Revalidate the selected event through HMControl's native mapper instead
    // of reusing that alternatives-only type filter.
    std::uintptr_t data=0,player=0,event=0,table=0;unsigned command=0,type=0;unsigned char flags=0;
    const auto object=reinterpret_cast<std::uintptr_t>(candidate);
    if(!ReadAt(GameAddress::At(exe,0x42083C),data)||!ReadAt(data+0xA40,player)||!player||
       !ReadAt(player+0x81C,table)||table!=GameAddress::At(exe,0x390E5C)||
       !ReadAt(player+0x830,event)||event!=object||!ReadAt(player+0x828,command)||command<2||command>60||
       !ReadAt(object+0x30,type)||!ReadAt(object+0x48,flags)||(flags&7))return true;
    using Map=unsigned(__thiscall*)(void*,unsigned,void*,bool);
    const auto mapped=reinterpret_cast<Map>(GameAddress::At(exe,0x2172F0))(reinterpret_cast<void*>(player+0x81C),type,candidate,false);
    return mapped!=command||(type!=4&&(mapped==16||mapped==17));
}
bool ClearRows(std::uintptr_t menu){
    unsigned rows=0;std::uintptr_t data=0,manager=0,gui=0;
    if(!ReadAt(menu+0x60,rows)||rows>NativeContextActions::MaxRows||
       !ReadAt(GameAddress::At(exe,0x42083C),data)||!ReadAt(data+0xA1C,manager)||!ReadAt(manager+4,gui)||!gui)return false;
    // The desktop refresh also changes presentation and player selection.
    // Reuse just its verified widget cleanup, then the native row builder.
    using Remove=void(__thiscall*)(void*,void*);
    for(unsigned i=0;i<rows;++i)for(unsigned j=0;j<2;++j){std::uintptr_t widget=0,table=0,fn=0;
        if(!ReadAt(menu+0x64+i*40+j*4,widget))return false;if(!widget)continue;
        if(!ReadAt(widget,table)||table<GameAddress::At(exe,0x340000)||table>=GameAddress::At(exe,0x410000)||(j==0&&table!=GameAddress::At(exe,0x37E55C))||!ReadAt(table+0x248,fn)||fn<=exe||fn>=GameAddress::At(exe,0x340000))return false;
        reinterpret_cast<VoidFn>(fn)(reinterpret_cast<void*>(widget));
        reinterpret_cast<Remove>(GameAddress::At(exe,0x164F80))(reinterpret_cast<void*>(gui+0x3C),reinterpret_cast<void*>(widget));
    }
    return Write(menu+0x60,0u);
}
void Refresh(std::uintptr_t osd){
    struct Preview {bool old=BodyDisposal::SetMenuPreview(true);~Preview(){BodyDisposal::SetMenuPreview(old);}} preview;
    // Rebuild only the requested native list; acquisition still uses physical ownership.
    for(const auto offset:{0x1E8u,0x1C0u}){std::uintptr_t menu=0,table=0,fn=0;
        const auto expected=offset==0x1E8?0x3A13B4u:0x3A12D4u;
        const auto builder=offset==0x1E8?0x26BF30u:0x26DA80u;
        if(ReadAt(osd+offset,menu)&&menu&&ReadAt(menu,table)&&table==GameAddress::At(exe,expected)&&
           ReadAt(table+0xD4,fn)&&fn==GameAddress::At(exe,builder)&&ClearRows(menu)){
            struct Rebuild {Rebuild(){rebuildingActions=true;}~Rebuild(){rebuildingActions=false;}} rebuilding;
            reinterpret_cast<VoidFn>(fn)(reinterpret_cast<void*>(menu));
        }
    }
}
void ExpandStorage(std::uintptr_t player){
    for(unsigned i=0;i<count&&count<94;++i){const auto base=entries[i];if(base.command!=47||base.source==5||!base.event)continue;
        Entry choices[2]{};unsigned used=0;
        for(unsigned hand=0;hand<2;++hand)if(BodyDisposal::StorageAvailable(player,base.event,hand)){
            unsigned ref=0;if(!ReadAt(player+(hand?0x3A8:0x328),ref)||!ref)continue;
            auto& next=choices[used++];next=base;next.source=5;next.aux=hand;next.menu=ref;
            std::swprintf(next.caption,NativeContextActions::CaptionSize,L"%.140ls (%ls hand)",base.caption,hand?L"RIGHT":L"LEFT");
        }
        if(!used)continue;
        if(used==2){std::move_backward(entries+i+1,entries+count,entries+count+1);++count;}
        for(unsigned c=0;c<used;++c)entries[i+c]=choices[c];i+=used-1;
    }
}
void AppendCancel(std::uintptr_t player){
    Entry cancel{};cancel.command=1;std::uintptr_t text=0;
    // Keep exactly one final native-style cancellation row, including a
    // container which supplied its own caption. No second controller button.
    for(unsigned i=0;i<count;)if(entries[i].command==1){cancel=entries[i];std::move(entries+i+1,entries+count,entries+i);--count;}else ++i;
    if(ReadAt(player+0x854+12,text))NativeContextActions::String(text,reader,cancel.caption);
    if(!cancel.caption[0])lstrcpynW(cancel.caption,L"CANCEL",NativeContextActions::CaptionSize);
    if(count<96)entries[count++]=cancel;
}
bool DirectPickup(const Entry& entry){
    return entry.command>1&&((entry.source==1&&!NativeContextActions::PickupIsAction(exe,entry,reader))||
        (entry.source==0&&NativeContextActions::PhysicalPickup(exe,entry,reader)));
}
bool GripOnlyPickup(const Entry& entry){
    return (DirectPickup(entry)||(entry.source==0&&(entry.command==16||entry.command==17)))&&
        InteractionGame::GripOnlyWorldPickup(entry.owner);
}
unsigned WorldRows(std::uintptr_t osd,Entry (&rows)[96]){
    const auto size=NativeContextActions::Rows(exe,osd,reader,rows,96);
    return unsigned(std::remove_if(rows,rows+size,GripOnlyPickup)-rows);
}
bool Begin(std::uintptr_t player,std::uintptr_t root,std::uintptr_t osd,bool withQuick){
    // 66BF30 enumerates alternatives, which need not contain the currently
    // selected event. Retain its already formatted native row before cleanup.
    CachePrimary(player,root,osd);const auto primary=primaryCaption;
    const bool current=primaryPlayer==player&&primaryScene==root&&primaryOSD==osd&&Selected(player,primary);
    Refresh(osd);count=WorldRows(osd,entries);
    const bool actionPrimary=!NativeContextActions::PhysicalPickup(exe,primary,reader)&&
        primary.command!=16&&primary.command!=17;
    if(current&&actionPrimary&&!GripOnlyPickup(primary)&&count<95){bool present=false;
        for(unsigned i=0;i<count;++i)if(entries[i].command==primary.command&&entries[i].owner==primary.owner&&entries[i].event==primary.event)present=true;
        if(!present){std::move_backward(entries,entries+count,entries+count+1);entries[0]=primary;++count;}}
    // Desktop keeps the selected action in row zero. The full builder may
    // encounter it after alternatives; Y release must still confirm that
    // same native target by default, not an unrelated nearby action.
    Entry selected{};
    if(ReadAt(player+0x828,selected.command)&&ReadAt(player+0x82C,selected.owner)&&ReadAt(player+0x830,selected.event))
        for(unsigned i=1;i<count;++i)if(entries[i].command==selected.command&&entries[i].owner==selected.owner&&entries[i].event==selected.event){
            std::rotate(entries,entries+i,entries+i+1);break;}
    HandAction hand{};VRContextUI::Hint preview{};
    AcquireSRWLockShared(&lock);hand=offered;preview=offeredPrimary;ReleaseSRWLockShared(&lock);pointed={};
    if(hand.player==player&&hand.root==root&&GetTickCount()-hand.tick<=150&&
       BodyDisposal::TargetAvailable(player,hand.playerRef,hand.target)){
        // aux is the native selected-item pointer for direct Place/Take.
        // The event type already lives in hand.target.nativeAction; replacing
        // aux with it loses the invitation in Flatline (type 7, command 29).
        auto entry=hand.entry;entry.source=4;entry.menu=0;
        unsigned duplicate=count;for(unsigned i=0;i<count;++i)if(entries[i].owner==entry.owner&&entries[i].event==entry.event&&entries[i].command==entry.command){duplicate=i;break;}
        if(duplicate<count){entries[duplicate]=entry;std::rotate(entries,entries+duplicate,entries+duplicate+1);pointed=hand;}
        else if(count<95){std::move_backward(entries,entries+count,entries+count+1);entries[0]=entry;++count;pointed=hand;}
    }
    // A physical body pin intentionally never enters stock dragging. Add
    // only the game's currently valid disposal command and localized label.
    const auto held=BodyGrab::Snapshot();
    for(unsigned h=0;h<2;++h)if(held.ownedMask&(1u<<h)){Entry disposal{};
        if(BodyDisposal::MenuAction(player,held.actorRefs[h],disposal)&&count<95){
            count=unsigned(std::remove_if(entries,entries+count,[&](const Entry& entry){
                return entry.command==disposal.command&&entry.owner==disposal.owner;
            })-entries);
            std::move_backward(entries,entries+count,entries+count+1);
            entries[0]=disposal;++count;body=held.actorRefs[h];pointed={};break;}}
    // An empty native action list must still visibly open and offer Cancel;
    // it must never silently fail or execute a stale nearby target.
    ExpandStorage(player);AppendPersonalActions(player);MergeContainerActions();AppendCrouchedDoorOpen(player);
    for(unsigned i=0;i<count;++i)if(entries[i].owner&&(entries[i].command==2||entries[i].command==3)){
        const auto& first=entries[i];
        count=unsigned(std::remove_if(entries+i+1,entries+count,[&](const Entry& entry){
            return entry.owner==first.owner&&entry.command==first.command&&!_wcsicmp(entry.caption,first.caption);
        })-entries);
    }
    tapAction={};
    auto* closet=std::find_if(entries,entries+count,[](const Entry& row){return row.source==11;});
    if(closet!=entries+count&&ClosetExitHint(player,tapAction))std::rotate(entries,closet,closet+1);
    else if(hand.player==player&&hand.root==root&&GetTickCount()-hand.tick<=150&&preview.ref){
        const auto receipt=HintAction(preview);
        for(unsigned i=0;i<count;++i){
            const auto& row=entries[i];
            const bool exact=row.command==receipt.command&&row.owner==receipt.owner&&row.event==receipt.event;
            const bool containerMatch=SameContainerAction(row,receipt);
            if(!exact&&!containerMatch&&!SameCaseRetrieval(row,receipt))continue;
            // A Grip-only item never enters entries. For a hand- or
            // body-specific row prefer the exact localized visible caption.
            if(row.source==5&&std::wcscmp(row.caption,preview.caption[0]))continue;
            std::rotate(entries,entries+i,entries+i+1);
            tapAction=preview;
            if(entries[0].source==13||containerMatch){
                tapAction.nativeCommand=entries[0].command;
                tapAction.nativeOwner=entries[0].owner;
                tapAction.nativeEvent=entries[0].event;
                tapAction.ref=entries[0].event?entries[0].event:entries[0].owner;
                std::memcpy(tapAction.caption[0],entries[0].caption,sizeof(entries[0].caption));
            }else std::memcpy(entries[0].caption,preview.caption[0],sizeof(entries[0].caption));
            break;
        }
    }
    AppendCancel(player);utilityOffered=InteractionGame::BriefingPhoneAllowsUtilities(player);AppendUtilityActions();
    hero=player;scene=root;osdOwned=osd;openedPositionValid=WorldPosition(player,openedPosition);
    ++serial;state.Begin(count,withQuick);Publish();return true;
}
unsigned ContainerRows(Entry* output,unsigned capacity){unsigned total=0;std::uintptr_t table=0;
    if(!container||!ReadAt(container,table)||table!=GameAddress::At(exe,0x3A0F74)||!ReadAt(container+0x30,total)||total>46)return 0;
    unsigned used=0;for(unsigned i=0;i<total&&used<capacity;++i){unsigned row[8]{};std::uintptr_t text=0;Entry next{};
        if(!ReadAt(container+0x34+i*32,row)||!row[0]||!ReadAt(row[0],table)||table!=GameAddress::At(exe,0x37E55C)||
           !ReadAt(row[0]+0xA0,text)||!NativeContextActions::String(text,reader,next.caption)||!row[5]||row[5]>60)continue;
        next.menu=container;next.command=row[5];next.owner=row[6];next.aux=row[7];next.source=2;
        const auto sameItem=[&](const Entry& existing){
            return next.aux&&existing.owner==next.owner&&existing.command==next.command&&existing.aux==next.aux;
        };
        if(std::none_of(output,output+used,sameItem))output[used++]=next;
    }
    return used;
}
bool Validate(const Entry& entry){
    if(GripOnlyPickup(entry))return false;
    if(entry.source==10||entry.source==13||entry.source==14){
        Entry live{};
        const bool available=entry.source==14?HeldContainerPlace(hero,unsigned(entry.aux),live):CaseAction(hero,unsigned(entry.aux),live);
        return available&&live.source==entry.source&&live.command==entry.command&&
            live.menu==entry.menu&&live.owner==entry.owner&&live.event==entry.event;
    }
    if(entry.source==12){unsigned ref=0;BodyDisposal::Target target{};
        return entry.command==2&&ReadAt(hero+0xB74,ref)&&ref&&
            BodyDisposal::CrouchedDoorOpen(hero,entry.owner,entry.event,target)&&target.ref==entry.menu&&
            BodyDisposal::TargetAvailable(hero,ref,target);}
    if(entry.source==11){std::uintptr_t data=0;auto selected=entry;selected.source=0;return (entry.command==51||entry.command==52)&&ReadAt(GameAddress::At(exe,0x42083C),data)&&
        NativeCloset::Owns(exe,data,hero,reader,entry.command)&&Selected(hero,selected);}
    if(entry.source==8){unsigned ref=0;BodyDisposal::Target target{};target.ref=entry.menu;target.event=entry.event;target.nativeAction=target.action=32;
        return entry.command==32&&ReadAt(hero+0xB74,ref)&&ref&&BodyDisposal::TargetAvailable(hero,ref,target);}
    if(entry.source==6)return entry.command==61&&MapObject()&&InteractionGame::BriefingPhoneAllowsUtilities(hero);
    if(entry.source==9)return entry.command==62&&BriefingAvailable()&&InteractionGame::BriefingPhoneAllowsUtilities(hero);
    if(entry.source==7){unsigned ref=0;return entry.command==0x25&&HeldCase(hero,unsigned(entry.aux),ref)==entry.owner&&ref==entry.menu;}
    if(entry.source==5){std::uintptr_t owner=0;unsigned ref=0;return entry.aux<2&&
        ReadAt(hero+(entry.aux?0x3A8:0x328),ref)&&ref&&ref==entry.menu&&ReadAt(entry.event+0x24,owner)&&owner==entry.owner&&
        BodyDisposal::StorageAvailable(hero,entry.event,entry.aux);}
    if(entry.source==3)return BodyGrab::IsBodyHeld(hero,body,GetTickCount())&&BodyDisposal::Available(hero,body);
    if(entry.source==4){HandAction live{};AcquireSRWLockShared(&lock);live=offered;ReleaseSRWLockShared(&lock);
        return pointed.player==hero&&pointed.root==scene&&live.player==hero&&live.root==scene&&live.generation==pointed.generation&&
            GetTickCount()-live.tick<=150&&entry.owner==pointed.entry.owner&&entry.event==pointed.entry.event&&entry.command==pointed.entry.command&&
            entry.aux==pointed.entry.aux&&entry.aux==live.entry.aux&&
            BodyDisposal::TargetAvailable(hero,pointed.playerRef,pointed.target);}
    // The native selection receipt remains authoritative when the alternatives
    // builder removed its widget. A changed tuple cannot reuse a frozen caption.
    if(!container&&!DirectPickup(entry)&&entry.command!=0x29&&entry.command!=0x2A&&Selected(hero,entry))return true;
    Entry live[96]{};unsigned size=0;
    if(container)size=ContainerRows(live,96);else {Refresh(osdOwned);size=WorldRows(osdOwned,live);}
    for(unsigned i=0;i<size;++i)if(live[i].menu==entry.menu&&live[i].source==entry.source&&live[i].owner==entry.owner&&
        live[i].event==entry.event&&live[i].command==entry.command&&live[i].aux==entry.aux)return true;
    return false;
}
bool CaseHandsReady(std::uintptr_t player,std::uintptr_t box,std::uintptr_t rifle,bool pack){
    for(const auto offset:{0x328u,0x3A8u}){
        unsigned ref=0;if(!ReadAt(player+offset,ref))return false;
        if(!ref)continue;
        const auto held=ResolveItem(ref);
        if(held!=box&&!(pack&&held==rifle))return false;
    }
    return true;
}
void AnimateHeldCase(std::uintptr_t box,std::uintptr_t item,bool pack){
    const auto player=hero;
    if(!CaseHandsReady(player,box,item,pack)){
        MeleeAudio::PlayInventoryCue(1,MeleeAudio::InventoryCue::Denied);Close(true);return;
    }
    InteractionGame::TrackCaseTransfer(player,box,item,pack);
    Trace(pack?"case-pack":"case-unpack");Close(true);
    // The native flag selects packing. Both actions use the stock animation's
    // case placement and weapon attachment regardless of the initial VR hand.
    using CaseAnimation=void(__thiscall*)(void*,void*,void*,bool);
    reinterpret_cast<CaseAnimation>(GameAddress::At(exe,0x202600))(reinterpret_cast<void*>(player),
        reinterpret_cast<void*>(box),reinterpret_cast<void*>(item),pack);
}
void Commit(Entry entry,bool tap=false){
    Trace("select",&entry);
    if(entry.command==1||!Validate(entry)){Trace("selection-cancelled",&entry);Close(true);return;}
    if(entry.source==12){unsigned ref=0;ReadAt(hero+0xB74,ref);BodyDisposal::Target target{};
        target.ref=entry.menu;target.event=entry.event;target.action=2;target.nativeAction=BodyDisposal::CrouchedDoorOpenAction;
        BodyDisposal::UseTarget(hero,ref,target);Close(true);return;}
    const auto transferBox=TransferContainer(entry);
    const int caseType=transferBox?CaseType(transferBox):0;
    if((entry.source==13||(entry.source==10&&entry.command==0x23))&&
       AnimatedRifleCase(caseType,ItemType(entry.event))){
        AnimateHeldCase(entry.owner,entry.event,entry.source==10);return;
    }
    if(entry.source==10&&entry.command==0x25){
        const auto player=hero,caseObject=entry.owner;
        const auto rifle=ResolveItem(unsigned(entry.event));
        if(!rifle||!CaseHandsReady(player,caseObject,rifle,true)){Close(true);return;}
        InteractionGame::TrackCaseTransfer(player,caseObject,rifle,true);
        Close(true);
        // Native UseItem independently checks the held rifle and container,
        // then starts packing. Do not fabricate inventory or ownership writes.
        using Use=void(__thiscall*)(void*,void*);
        reinterpret_cast<Use>(GameAddress::At(exe,0x203EF0))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(caseObject));return;
    }
    if(entry.source==10||entry.source==13||entry.source==14){
        // Stock Place/Take consumes the exact {case,item} tuple already
        // verified above, just as it would after selecting a native contents row.
        entry.source=2;entry.aux=entry.event;entry.event=0;
    }
    if(entry.source==6){Close(true);mapRequested=true;return;}
    if(entry.source==9){Close(true);briefingRequested=true;return;}
    if(entry.source==2&&entry.command==0x25&&(RifleCase(caseType)||SniperSuitcase(caseType))){
        unsigned hand=0;
        for(;hand<2;++hand){unsigned ref=0;if(HeldCase(hero,hand,ref)==entry.owner)break;}
        if(hand<2){std::uintptr_t table=0,method=0;
            const auto item=std::uintptr_t(entry.aux);
            if(ReadAt(item,table)&&ReadAt(table+0x2C8,method)&&method>=GameAddress::At(exe,0x1000)&&method<GameAddress::At(exe,0x350000)&&
               AnimatedRifleCase(caseType,ItemType(item))){
                AnimateHeldCase(entry.owner,item,false);return;
            }
        }
    }
    if(entry.source==8){unsigned ref=0;ReadAt(hero+0xB74,ref);BodyDisposal::Target target{};
        target.ref=entry.menu;target.event=entry.event;target.nativeAction=target.action=32;
        BodyDisposal::UseTarget(hero,ref,target);Close(true);return;}
    if(entry.source==5){Trace("storage-hand-before",&entry);const bool used=BodyDisposal::StoreWeapon(hero,entry.event,entry.aux);
        Trace("storage-hand-after",&entry,used);Close(true);return;}
    if(entry.source==4&&entry.command!=0x23&&entry.command!=0x25&&entry.command!=0x29&&entry.command!=0x2A){
        Trace("hand-action-before",&entry);const bool used=BodyDisposal::UseTarget(hero,pointed.playerRef,pointed.target);Trace("hand-action-after",&entry,used);Close(true);return;}
    if(entry.source==3){Trace("body-action-before",&entry);const bool used=BodyGrab::Dispose(hero,body);Trace("body-action-after",&entry,used);Close(true);return;}
    if(DirectPickup(entry)){int hand=0;AcquireSRWLockShared(&lock);hand=observedHand;ReleaseSRWLockShared(&lock);
        Trace("physical-pickup-before",&entry);
        const bool queued=InteractionGame::QueueMenuPickup(hero,entry.owner,entry.event,hand);
        Trace("physical-pickup-after",&entry,queued);Close(true);return;
    }
    if(entry.source!=2&&(entry.command==0x23||entry.command==0x25)){
        const auto open=reinterpret_cast<WindowFn>(GameAddress::At(exe,0x260E50));
        Trace("container-open-before",&entry);
        const auto target=transferBox?transferBox:entry.owner;
        const bool opened=open(reinterpret_cast<void*>(osdOwned),true,entry.command==0x23,reinterpret_cast<void*>(target));
        Trace("container-open-after",&entry,opened);
        if(opened&&ReadAt(osdOwned+0x1FC,container)&&container){
            std::uintptr_t action=0;if(ReadAt(osdOwned+0x1E8,action)&&action)Write(action+0x808,entry.event);
            // The native contents builder runs on its UI tick, without raw
            // E/Space presses or desktop input-manager latch bits.
            Trace("contents-build-before",&entry);reinterpret_cast<VoidFn>(GameAddress::At(exe,0x26D3F0))(reinterpret_cast<void*>(container));Trace("contents-build-after",&entry);
            count=ContainerRows(entries,96);
            if(tap||caseType>0){
                const Entry* only=nullptr;
                const Entry* named=nullptr;
                unsigned choices=0,matches=0;
                for(unsigned i=0;i<count;++i){
                    const auto& row=entries[i];
                    if(row.command!=entry.command||row.owner!=target||!row.aux)continue;
                    only=&row;++choices;
                    if(!_wcsicmp(row.caption,entry.caption)){named=&row;++matches;}
                }
                if(choices==1||(tap&&matches==1)){
                    Commit(choices==1?*only:*named);return;
                }
                if(caseType>0&&!choices){Close(true);return;}
            }
            AppendCancel(hero);++serial;state.BeginSubmenu(count);
            // The container now owns the target. Its native contents list
            // remains available when opening it suppresses gameplay hand
            // hover; do not expire the original 150-ms pointing sample.
            pointed={};Publish();Trace("submenu-open");return;
        }
        Close(true);return;
    }
    // 66CF00 emits 23/25 in 32-byte container rows. Only root ActionMenu
    // commands open the chooser; selecting a contents row dispatches the
    // already selected {container,item} tuple through HMControl+2C/+30.
    const bool extra=entry.source==2||entry.command==0x29||entry.command==0x2A;
    if(extra&&(!entry.owner||!entry.aux)){Trace("missing-selected-item",&entry);Close(true);return;}
    if(!Write(hero+0x828,entry.command)||!Write(hero+0x830,extra?std::uintptr_t(0):entry.event)||
       !Write(hero+0x82C,extra?std::uintptr_t(0):entry.owner)){Close(true);return;}
    if(extra&&(!Write(hero+0x848,entry.owner)||!Write(hero+0x84C,entry.aux))){Close(true);return;}
    struct Explicit {bool old=BodyDisposal::SetExplicitUse(true);~Explicit(){BodyDisposal::SetExplicitUse(old);}} explicitSelection;
    Trace("dispatch-before",&entry);
    const bool dispatched=reinterpret_cast<DispatchFn>(GameAddress::At(exe,0x216280))(reinterpret_cast<void*>(hero+0x81C));
    Trace("dispatch-after",&entry,dispatched);
    if(dispatched&&caseType>0&&entry.command==0x25)InteractionGame::TrackCaseTake(hero,entry.aux);
    if(!dispatched&&!extra&&entry.event){const bool used=BodyDisposal::ExecuteEventFallback(hero,entry.owner,entry.event,entry.command);
        Trace("verified-event-fallback",&entry,used);}
    Close(true);
}
struct ActionReceipt {std::uintptr_t player=0,root=0,osd=0,owner=0,event=0;unsigned command=0;} refreshed;
void RefreshHover(std::uintptr_t player,std::uintptr_t root,std::uintptr_t osd){
    CachePrimary(player,root,osd);
    ActionReceipt next{player,root,osd};
    if(!ReadAt(player+0x828,next.command)||next.command<2||next.command>60||
       !ReadAt(player+0x82C,next.owner)||!next.owner||!ReadAt(player+0x830,next.event)){refreshed={};return;}
    if(refreshed.player==player&&refreshed.root==root&&refreshed.osd==osd&&refreshed.owner==next.owner&&
       refreshed.event==next.event&&refreshed.command==next.command)return;
    Refresh(osd);refreshed=next;
}
void Service(){
    if(serviceBusy)return;serviceBusy=true;
    struct Guard {~Guard(){serviceBusy=false;}} guard;
    ContextMenuLogic::Input input{};
    unsigned epoch=0;bool withQuick=false,quickOpen=false,quickConfirm=false,quickValid=false,restraining=false,heldRing=false;
    AcquireSRWLockShared(&lock);
    input=observed;epoch=observedEpoch;withQuick=quickOffered;
    quickOpen=ring.open&&ring.serial==serial;quickConfirm=ring.confirm;quickValid=ring.valid;
    restraining=(observedGrip.restrained&3u)!=0;heldRing=ring.whileHolding;
    ReleaseSRWLockShared(&lock);
    input.enabled=input.enabled&&GetTickCount()-input.tick<=150;
    if(state.QuickSelected()&&quickOpen){
        std::uintptr_t player=0,root=0,osd=0;
        const bool identity=Identity(player,root,osd,false,true)&&player==hero&&root==scene&&osd==osdOwned;
        const bool valid=quickValid&&input.enabled&&!input.cancel&&epoch==consumedEpoch&&identity&&
            (!heldRing||(restraining&&NativeHostageAction::Owns(exe,player,reader)));
        if(valid&&(input.down||quickConfirm))DrawFromRing(player);
        if(!state.open)return;
        if(valid&&input.down)return;
        if(!valid||!quickConfirm)
            Trace("wheel-cancel",nullptr,(!input.enabled?1:0)|(input.cancel?2:0)|(epoch!=consumedEpoch?4:0)|(!identity?8:0)|(!quickConfirm?16:0));
        EndRing();
        Close(false);
        state.held=input.down;state.armed=input.enabled&&!input.down;
        consumedEpoch=epoch;
        return;
    }
    std::uintptr_t player=0,root=0,osd=0;const bool identity=Identity(player,root,osd,!state.open);
    const bool same=identity&&player==hero&&root==scene&&osd==osdOwned;
    const bool quickOnly=identity&&restraining&&NativeHostageAction::Owns(exe,player,reader);
    if(closetExitRequested.exchange(false)&&identity){std::uintptr_t data=0;
        if(ReadAt(GameAddress::At(exe,0x42083C),data)&&NativeCloset::Observation(exe,data,player,reader)){
            if(state.open)Close(true);
            reinterpret_cast<DispatchFn>(GameAddress::At(exe,0x216280))(reinterpret_cast<void*>(player+0x81C));return;
        }
    }
    // A paused UI thread can miss the disabled worker sample entirely.
    // Returning focus must still cancel the old choice before accepting Y.
    if(epoch!=consumedEpoch){consumedEpoch=epoch;if(state.open)Close(same);state={};return;}
    if(state.open&&!same){Close(false);state={};return;}
    if(state.open&&!container){
        const bool allows=InteractionGame::BriefingPhoneAllowsUtilities(player);
        if(allows!=utilityOffered){
            utilityOffered=allows;
            if(allows)AppendUtilityActions();
            else count=unsigned(std::remove_if(entries,entries+count,[](const Entry& entry){return entry.source==6||entry.source==9;})-entries);
            state.count=count;
            if(state.selected>=state.EntryCount())state.selected=unsigned(state.quick);
        }
    }
    if(state.open&&openedPositionValid){float current[3]{};
        if(!WorldPosition(player,current)||std::hypot(current[0]-openedPosition[0],current[2]-openedPosition[2])>50.f){
            Close(same);state={};return;}}
    if(state.open&&pointed.player){HandAction live{};AcquireSRWLockShared(&lock);live=offered;ReleaseSRWLockShared(&lock);
        if(live.player!=hero||live.root!=scene||live.generation!=pointed.generation||GetTickCount()-live.tick>150||
           !BodyDisposal::TargetAvailable(hero,pointed.playerRef,pointed.target)){Close(same);state={};return;}}
    input.enabled=input.enabled&&identity;
    // Populate localized hover labels when the native action target changes,
    // without rebuilding widgets every frame or opening the desktop HUD.
    if(input.enabled&&!state.open&&!quickOnly)RefreshHover(player,root,osd);
    const bool visible=state.Visible();
    const bool wasQuick=state.QuickSelected();
    const auto event=state.Tick(input);
    if(event==ContextMenuLogic::Event::Open&&!state.open){
        if(quickOnly)BeginQuickRing(player,root,osd,true);
        else Begin(player,root,osd,withQuick);
    }
    else if(event==ContextMenuLogic::Event::Tap){
        if(!quickOnly&&tapAction.ref&&count)Commit(entries[0],true);else Close(same);
    }else if(event==ContextMenuLogic::Event::Confirm){
        if(!quickOnly&&state.selected>=unsigned(state.quick)&&state.selected<state.EntryCount())
            Commit(entries[state.selected-unsigned(state.quick)]);
        else Close(same);
    }
    else if(event==ContextMenuLogic::Event::Cancel)Close(same);
    if(!visible&&state.Visible()&&!container)Trace("menu-open");
    if(state.QuickSelected()&&!wasQuick&&!ringActive.load())BeginRing(player);
    Publish();
}
void __fastcall Tick(void* object,void*){
    // Desktop Tick retargets HMControl from the camera and updates presentation.
    // ActionMenu and PickupMenu share this base Tick. Both retarget the same
    // HMControl, so the exact owned OSD's two desktop lists must yield.
    if(!OwnsList(object,true))originalTick(object);Service();
}
bool VRPresentation(){
    AcquireSRWLockShared(&lock);
    const bool vr=observedVrPresentation&&GetTickCount()-observed.tick<=150;
    ReleaseSRWLockShared(&lock);
    return vr;
}
void __fastcall DesktopRefresh(void* object,void*){
    // 66D5A0's collapsed-Place probe builds and evaluates a temporary
    // desktop widget even while hidden. VR already builds the real rows
    // through 66BF30 and reads the selected native action.
    std::uintptr_t player=0,root=0,osd=0;
    if(OwnsList(object)||(VRPresentation()&&Identity(player,root,osd,false)&&MatchesList(object,osd,false))){
        if(suppressedSerial!=serial){suppressedSerial=serial;Trace("legacy-refresh-blocked");}
        return;
    }
    originalRefresh(object);
}
void __fastcall Draw(void* object,void*,unsigned a,unsigned b,unsigned c,unsigned d){
    // Authored actions can temporarily disable inventory input while the
    // same live OSD is still drawn. Its desktop rows stay hidden in VR.
    std::uintptr_t data=0,osd=0,table=0;
    if(VRPresentation()&&ReadAt(GameAddress::At(exe,0x42083C),data)&&data&&
       ReadAt(data+0xA4C,osd)&&ReadAt(osd,table)&&table==GameAddress::At(exe,0x39FFE4)&&MatchesList(object,osd,true))return;
    if(OwnsList(object,true))return;
    originalDraw(object,a,b,c,d);
}
void __fastcall ContainerDraw(void* object,void*,unsigned a,unsigned b,unsigned c,unsigned d){
    const auto drawn=reinterpret_cast<std::uintptr_t>(object);
    if(active.load()&&container==drawn)return;
    std::uintptr_t player=0,root=0,osd=0,list=0;
    if(VRPresentation()&&Identity(player,root,osd,false)&&ReadAt(osd+0x1FC,list)&&drawn==list){
        unsigned ref=0;
        if(HeldCase(player,0,ref)||HeldCase(player,1,ref))return;
    }
    originalContainerDraw(object,a,b,c,d);
}
bool Prefix(unsigned rva,const unsigned char* expected,unsigned size){unsigned char found[16]{};SIZE_T n=0;
    return size<=sizeof(found)&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(GameAddress::At(exe,rva)),found,size,&n)&&n==size&&GameSignature::Match(rva,found,expected,size);}
}
void Observe(bool enabled,bool down,bool cancelMovement,float stick,std::uint32_t tick,int hand,bool vrPresentation,
             const ContextMenuLogic::GripSample* grip,bool yValid){
    // A missing controller packet does not release Y. Service expires the
    // last sample without dispatching anything if tracking stays lost.
    unsigned cues[2]{};AcquireSRWLockExclusive(&lock);
    if(enabled&&!yValid){ReleaseSRWLockExclusive(&lock);return;}
    if(!enabled&&observed.enabled)++observedEpoch;
    quickOffered=grip!=nullptr;
    observedGrip=grip?*grip:ContextMenuLogic::GripSample{};
    observedGrip.blocked|=observedGrip.restrained;
    if(observedGrip.restrained)cancelMovement=false;
    const unsigned pressed=observedGrip.down&observedGrip.valid&~lastValidGripDown;
    const unsigned released=~observedGrip.down&observedGrip.valid&lastValidGripDown;
    lastValidGripDown=(lastValidGripDown&~observedGrip.valid)|(observedGrip.down&observedGrip.valid);
    consumedGripMask&=~(observedGrip.valid&~observedGrip.down);
    if(ring.open){
        cancelMovement=false; // Left-stick locomotion remains live with the wrist display.
        if(!enabled||!observed.enabled||tick-observed.tick>150||(ring.confirm&&down))ring.valid=false;
        if(ring.valid&&!ring.confirm&&(down||observed.down)){
            const float axis=observedGrip.scroll;
            const float threshold=ring.direction?.35f:.65f;
            const int direction=axis>threshold?1:axis<-threshold?-1:0;
            const auto total=unsigned(ring.visible.size());
            if(down&&total>1&&direction&&(direction!=ring.direction||std::int32_t(tick-ring.repeatTick)>=0)){
                cues[0]|=1u<<unsigned(MeleeAudio::InventoryCue::Scroll);
                ring.selected=(ring.selected+total+direction)%total;
                ringFocus.selected=ring.inventory.entries[ring.visible[ring.selected]].item.ref;
                ring.repeatTick=tick+(direction!=ring.direction?350u:150u);
            }
            ring.direction=direction;
            const unsigned blocked=observedGrip.blocked|ring.inventory.blockedMask;
            const auto index=total?ring.visible[ring.selected]:0u;
            const auto itemFlags=total?ring.inventory.entries[index].item.flags:0u;
            if(total&&!ringFocus.selected)ringFocus.selected=ring.inventory.entries[index].item.ref;
            const bool equippable=(itemFlags&VRInventoryUI::Equippable)!=0;
            const auto readyPress=pressed&ring.readyMask;
            for(unsigned h=0;h<2;++h){
                const unsigned bit=1u<<h;
                if((released&bit)&&!(observedGrip.blocked&bit)){
                    const auto held=ring.taken[h]?ring.taken[h]:ring.inventory.held[h];
                    const auto end=ring.inventory.entries.end();
                    const auto item=held?std::find_if(ring.inventory.entries.begin(),end,[&](const auto& row){return row.item.ref==held;}):end;
                    if(item!=end&&!item->dropsToWorld&&(item->item.flags&VRInventoryUI::Equippable))ring.returns[h]=held;
                }
                if(!(readyPress&bit)||!total)continue;
                if((blocked&bit)||!equippable)cues[h]|=1u<<unsigned(MeleeAudio::InventoryCue::Denied);
                else if(!ring.draw.pending)ring.draw={index,h,tick,true};
            }
            if(ring.draw.pending&&(released&(1u<<ring.draw.hand)))ring.draw={};
            ring.readyMask=observedGrip.valid&~observedGrip.down;
            ring.confirm=!down&&observed.down;
        }
    }
    observed={enabled,down,cancelMovement,stick,tick};
    movementCancel=cancelMovement;observedHand=hand;observedVrPresentation=vrPresentation;ReleaseSRWLockExclusive(&lock);
    for(unsigned h=0;h<2;++h)for(unsigned cue=0;cue<unsigned(MeleeAudio::InventoryCue::Count);++cue)
        if(cues[h]&(1u<<cue))MeleeAudio::PlayInventoryCue(h,static_cast<MeleeAudio::InventoryCue>(cue));
}
void Offer(std::uintptr_t player,std::uint32_t playerRef,std::uint64_t generation,
           const BodyDisposal::Target* target,const Entry* entry,std::uint32_t tick,const VRContextUI::Hint* primary){
    HandAction next{};std::uintptr_t system=0,engine=0,root=0;
    // No game dispatch here: only the frame's exact native owner/event/command
    // and current scene identity are copied for the UI-thread receipt.
    if(player&&playerRef&&generation&&ReadAt(GameAddress::At(exe,0x420820),system)&&ReadAt(system+GameLayout::SystemEngineOffset(),engine)&&ReadAt(engine+0x90,root)&&root){
        next.player=player;next.playerRef=playerRef;next.generation=generation;next.root=root;next.tick=tick;
        if(target&&entry&&target->ref&&entry->owner&&entry->command>1&&entry->caption[0]){next.target=*target;next.entry=*entry;}
    }
    AcquireSRWLockExclusive(&lock);offered=next;offeredPrimary=primary?*primary:VRContextUI::Hint{};ReleaseSRWLockExclusive(&lock);
}
bool Active(){return expandedActive.load()&&!movementCancel.load();}
GripClaim ClaimedGrips(){
    AcquireSRWLockShared(&lock);
    const bool selected=quickHighlighted&&GetTickCount()-observed.tick<=150;
    const GripClaim claim{selected,selected?3u:consumedGripMask};
    ReleaseSRWLockShared(&lock);return claim;
}
bool QuickInventoryActive(){
    if(!ringActive.load())return false;
    AcquireSRWLockShared(&lock);
    const bool valid=ring.open&&observed.enabled&&GetTickCount()-observed.tick<=150;
    ReleaseSRWLockShared(&lock);return valid;
}
bool ReadQuickInventory(VRQuickInventory::Frame* frame){
    if(!ringActive.load()||!frame||frame->bytes!=sizeof(*frame)||frame->version!=VRQuickInventory::Version)return false;
    *frame={};
    AcquireSRWLockShared(&lock);
    if(ring.open&&observed.enabled&&GetTickCount()-observed.tick<=150){
        frame->open=1;frame->tick=observed.tick;frame->serial=ring.serial;frame->total=unsigned(ring.visible.size());
        frame->count=std::min(frame->total,VRQuickInventory::Capacity);
        if(frame->total>frame->count)frame->first=(ring.selected+frame->total-frame->count/2)%frame->total;
        if(frame->total)frame->selected=(ring.selected+frame->total-frame->first)%frame->total;
        frame->blockedMask=ring.inventory.blockedMask|observedGrip.blocked;
        for(unsigned h=0;h<2;++h){
            frame->equipped[h]=frame->pending[h]=ring.inventory.held[h];
        }
        for(unsigned i=0;i<frame->count;++i)frame->entries[i]=ring.inventory.entries[ring.visible[(frame->first+i)%frame->total]].item;
    }
    ReleaseSRWLockShared(&lock);
    return frame->open!=0;
}
bool ReadQuickInventoryAmmo(std::uint32_t serial,std::uint32_t ref,VRQuickInventory::Ammo& ammo){
    ammo={};
    if(!ref||!ringActive.load())return false;
    AcquireSRWLockShared(&lock);
    if(ring.open&&ring.serial==serial&&ring.selected<ring.visible.size()){
        const auto& row=ring.inventory.entries[ring.visible[ring.selected]];
        if(row.item.ref==ref&&(row.item.flags&VRInventoryUI::Firearm))ammo={row.loaded,row.reserve};
    }
    ReleaseSRWLockShared(&lock);
    return ammo.Valid();
}
bool RifleCaseHint(std::uintptr_t player,VRContextUI::Hint& hint,const VRContextUI::Hint* pending){
    if(!exe)return false;
    for(unsigned h=0;h<2;++h){
        Entry entry{};
        const bool caseHint=CaseAction(player,h,entry)&&(entry.source==13||entry.source==10);
        if(!caseHint&&!HeldContainerPlace(player,h,entry))continue;
        if(pending){
            const auto current=HintAction(*pending);
            if((current.command!=entry.command||current.owner!=entry.owner)&&
               !SameContainerAction(entry,current)&&!SameCaseRetrieval(entry,current))continue;
        }
        hint={};hint.ref=static_cast<std::uint32_t>(entry.event);hint.primary=VRContextUI::Action::Use;hint.key[0]=VRContextUI::Key::Y;
        hint.nativeCommand=entry.command;hint.nativeOwner=static_cast<std::uint32_t>(entry.owner);
        hint.nativeEvent=static_cast<std::uint32_t>(entry.event);
        std::memcpy(hint.caption[0],entry.caption,sizeof(entry.caption));
        return true;
    }
    return false;
}
bool ClosetExitHint(std::uintptr_t player,VRContextUI::Hint& hint){
    if(!exe)return false;
    Entry exit{};
    if(!SelectedClosetExit(player,exit))return false;
    hint={};hint.ref=static_cast<std::uint32_t>(exit.owner);
    hint.primary=VRContextUI::Action::Use;hint.key[0]=VRContextUI::Key::Y;
    hint.nativeCommand=exit.command;hint.nativeOwner=hint.ref;hint.nativeEvent=static_cast<std::uint32_t>(exit.event);
    std::memcpy(hint.caption[0],exit.caption,sizeof(exit.caption));
    return true;
}
void RequestClosetExit(){closetExitRequested=true;}
bool ConsumeMapRequest(){return mapRequested.exchange(false);}
bool ConsumeBriefingRequest(){return briefingRequested.exchange(false);}
void Pump(){if(exe&&originalTick)Service();}
bool Read(VRContextUI::Menu& output,VRContextUI::Hint* pendingPrimary){
    AcquireSRWLockShared(&lock);
    const bool valid=observed.enabled&&!observed.cancel&&GetTickCount()-observed.tick<=150;
    output=valid?published:VRContextUI::Menu{};
    if(pendingPrimary)*pendingPrimary=valid?publishedPrimary:VRContextUI::Hint{};
    ReleaseSRWLockShared(&lock);
    return output.open;
}
const char* Failure(){return failure;}
bool Initialize(std::uintptr_t executable){
    if(exe)return exe==executable&&originalTick&&originalDraw&&originalContainerDraw&&originalFilter&&originalRefresh;exe=executable;
    const unsigned char tick[]{0x56,0x8b,0xf1,0x8a,0x86,0xa0,7,0,0};
    const unsigned char draw[]{0x83,0xec,0x58,0x53,0x8b,0xd9,0x8a,0x43,0x4b};
    const unsigned char dispatch[]{0x53,0x56,0x8b,0xf1,0x8b,0x46,0x0c};
    const unsigned char window[]{0x53,0x8a,0x5c,0x24,8,0x84,0xdb};
    const unsigned char remove[]{0x56,0x8b,0x74,0x24,8,0x85,0xf6,0x57,0x8b,0xf9};
    const unsigned char filter[]{0x56,0x8b,0x74,0x24,8,0x85,0xf6};
    const unsigned char mapper[]{0x8b,0x44,0x24,4,0x83,0xec,8,0x83,0xf8,0x2a};
    const unsigned char containerDraw[]{0x83,0xec,0x50,0x55,0x8b,0xe9,0x8a,0x85,0x20,6,0,0};
    const unsigned char refresh[]{0x6a,0xff,0x68,0xe8,0x67,0x73,0};
    const unsigned char unpack[]{0x53,0x8a,0x5c,0x24,0x10,0x84,0xdb,0x56,0x57};
    if(!Prefix(0x202600,unpack,sizeof(unpack))){failure="Context menu: suitcase native signature mismatch.";exe=0;return false;}
    const unsigned char useItem[]{0x81,0xec,0x80,0,0,0,0x56,0x8b,0xf1};
    if(!Prefix(0x203EF0,useItem,sizeof(useItem))||!Prefix(0x26D5A0,refresh,sizeof(refresh))||!Prefix(0x26B610,filter,sizeof(filter))||!Prefix(0x2172F0,mapper,sizeof(mapper))||!Prefix(0x164F80,remove,sizeof(remove))||!Prefix(0x26B9F0,tick,sizeof(tick))||!Prefix(0x26B130,draw,sizeof(draw))||!Prefix(0x26B840,containerDraw,sizeof(containerDraw))||!Prefix(0x216280,dispatch,sizeof(dispatch))||!Prefix(0x260E50,window,sizeof(window))){failure="Context menu: native signature mismatch.";exe=0;return false;}
    struct Hook{unsigned rva;void* detour;void** original;};
    const Hook hooks[]{{0x26B9F0,reinterpret_cast<void*>(&Tick),reinterpret_cast<void**>(&originalTick)},
        {0x26B130,reinterpret_cast<void*>(&Draw),reinterpret_cast<void**>(&originalDraw)},
        {0x26B840,reinterpret_cast<void*>(&ContainerDraw),reinterpret_cast<void**>(&originalContainerDraw)},
        {0x26B610,reinterpret_cast<void*>(&Filter),reinterpret_cast<void**>(&originalFilter)},
        {0x26D5A0,reinterpret_cast<void*>(&DesktopRefresh),reinterpret_cast<void**>(&originalRefresh)}};
    unsigned created=0,enabled=0;
    for(const auto& h:hooks){if(MH_CreateHook(reinterpret_cast<void*>(GameAddress::At(exe,h.rva)),h.detour,h.original)!=MH_OK)break;++created;}
    if(created==5)for(const auto& h:hooks){if(MH_EnableHook(reinterpret_cast<void*>(GameAddress::At(exe,h.rva)))!=MH_OK)break;++enabled;}
    if(enabled!=5){for(unsigned i=0;i<created;++i){MH_DisableHook(reinterpret_cast<void*>(GameAddress::At(exe,hooks[i].rva)));MH_RemoveHook(reinterpret_cast<void*>(GameAddress::At(exe,hooks[i].rva)));}exe=0;failure="Context menu: hook installation failed.";return false;}
    OpenTrace();Trace("initialized");
    failure="Context menu: native lists ready.";return true;
}
}
