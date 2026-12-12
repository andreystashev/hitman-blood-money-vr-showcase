#pragma once
#include <windows.h>
#include <cstdint>
// Independent pointer-free bridge; no changes to existing camera/outline IPC.
namespace VRContextUI {
constexpr unsigned PickupMenuSerialMask=0x80000000u;
constexpr std::uint32_t Version=15;
enum class Action:std::uint32_t {None,PickupWeapon,PickupItem,Collect,Drag,Clothes,Hide,ReloadRight,MoveRightForReload,Release,Support,Open,Close,Use,Talk,Stow,TakeMagazine,Climb,RackSlide,StoreWeapon,GrabShield,Count};
enum class Key:std::uint32_t {Default,X,Y,Grip,A,GripA,GripX,ReleaseGrip};
struct Hint {
    std::uint32_t ref=0;Action primary=Action::None,secondary=Action::None;float position[3]{};std::uint32_t outlined=0;
    // Native captions are copied, never pointers into Glacier widgets.
    wchar_t caption[2][160]{};Key key[2]{};
    // For a Grip or reload instruction, nativeOwner 1/2 identifies the eligible hand.
    std::uint32_t nativeCommand=0,nativeOwner=0,nativeEvent=0;
};
struct Wrist {float basis[9]{},position[3]{};std::uint32_t valid=0;};
struct Item {int type=-1,ammo=-1,reserve=-1;wchar_t name[64]{};};
constexpr unsigned VisibleActions=7;
constexpr unsigned MaxActions=97; // Stock rows plus the expanded root's quick weapon row.
struct Menu {
    std::uint32_t open=0,serial=0,total=0,selected=0,first=0,count=0;
    // Row zero stays visible. If first is nonzero, row one starts at that entry.
    wchar_t caption[VisibleActions][160]{};
    unsigned Entry(unsigned row)const{return first&&row?first+row-1:row;}
    int SelectedRow()const{
        for(unsigned row=0;row<count&&row<VisibleActions;++row)if(Entry(row)==selected&&selected<total)return int(row);
        return -1;
    }
};
enum class PouchState:std::uint32_t {Idle,Contact,Ready,Stored,Refused};
struct PouchCard {float position[3]{};std::uint32_t valid=0,hovered=0;wchar_t itemName[64]{};PouchState state=PouchState::Idle;};
struct WeaponCard {float position[3]{};std::uint32_t valid=0;int ammo=-1,reserve=-1;wchar_t reloadHint[96]{};};
struct Frame {
    std::uint32_t bytes=sizeof(Frame),version=Version,tick=0,enabled=0;
    std::uint32_t wristHUD=0,contextHints=1,vitalsValid=0;
    // Information and action list are revealed together by a held Y gesture.
    std::uint32_t reveal=0;
    float units=100,health=0,alarm=0;
    Wrist wrist[2]{};Hint hint{};
    Item item[2]{};
    int pdaHand=-1;std::uint32_t pdaPreview=0;
    Wrist pdaWorld{};std::uint32_t pdaLocation=0,pdaStowReady=0;
    std::uint32_t inventoryOpen=0,holsterMask=0; // item[hand].name describes the holster when this bit is set.
    std::uint32_t wireValid=0;float wire[2][3]{};
    Hint nativeHint{};
    Menu menu{};
    Wrist pouch{};std::uint32_t pouchNearMask=0;
    PouchCard sidePouch[2]{};WeaponCard weaponAmmo[2]{};
    std::uint32_t carrierRef=0;float carrierPosition[3]{};
};
using Read=BOOL(__cdecl*)(Frame*);
static_assert(sizeof(Frame)==4980,"VR context UI bridge");
}
