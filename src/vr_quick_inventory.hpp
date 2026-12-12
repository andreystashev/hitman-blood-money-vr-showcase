#pragma once
#include "vr_inventory_ui.hpp"
#include <cwchar>

namespace VRQuickInventory {
constexpr std::uint32_t Version=1;
constexpr unsigned Capacity=24;
struct Frame {
    std::uint32_t bytes=sizeof(Frame),version=Version,tick=0,open=0,serial=0;
    // Selected indexes the visible entries. For a larger inventory this is
    // a circular window; entry i has native index (first+i)%total.
    std::uint32_t count=0,selected=0,first=0,total=0;
    std::uint32_t equipped[2]{},pending[2]{},blockedMask=0,changedMask=0;
    VRInventoryUI::Item entries[Capacity]{};
};
using Read=BOOL(__cdecl*)(Frame*);
struct Ammo {
    int loaded=-1,reserve=-1;
    bool Valid()const{return loaded>=0&&reserve>=0;}
};
using ReadAmmo=BOOL(__cdecl*)(std::uint32_t serial,std::uint32_t ref,Ammo*);
inline bool CanGrab(const Frame& frame){
    return frame.count<=Capacity&&frame.selected<frame.count&&(frame.blockedMask&3u)!=3u&&
           (frame.entries[frame.selected].flags&(VRInventoryUI::Equippable|VRInventoryUI::SelfUse|VRInventoryUI::Briefing))!=0;
}
template<std::size_t N> void Caption(const Frame& frame,wchar_t (&label)[N],Ammo ammo={}){
    label[0]=0;
    if(frame.count>Capacity||frame.selected>=frame.count)return;
    const auto& item=frame.entries[frame.selected];
    if(!item.name[0])return;
    const bool left=frame.equipped[0]==item.ref;
    const bool right=frame.equipped[1]==item.ref;
    const wchar_t* hand=left&&right?L"  [L/R]":left?L"  [L]":right?L"  [R]":L"";
    if((item.flags&VRInventoryUI::Firearm)&&ammo.Valid())
        std::swprintf(label,N,L"%.63ls%ls   %d/%d",item.name,hand,ammo.loaded,ammo.reserve);
    else std::swprintf(label,N,L"%.63ls%ls",item.name,hand);
}
static_assert(sizeof(Frame)==3420,"Quick inventory ring bridge");
}
