#pragma once
#include "game_address.hpp"
#include <cstdint>

// Held items are separate owner-draw geometry, not parts of the FPS suit.
// Their entries need not set RE_WANT_VIEW_NOTIFY (0x200), so 476B30 can
// submit them without calling the player's WantViewPrimHide hook at all.
// Filter their per-view instance list without changing item visibility,
// attachment, inventory ownership, or the shared primitive resources.
namespace InventoryWeaponVisibility {
constexpr std::uintptr_t CollectRva=0x76b30;
constexpr unsigned char CollectSignature[]{0x83,0xec,0x08,0x56,0x57,0x8b,0x7c,0x24,0x18,0x8b,0xf1};

// Read-only equivalent of 462C10. Normal REFs include an allocation ID;
// compressed REFs contain a locator offset. Bounds-check both before reading.
template<class Reader> std::uintptr_t Locator(std::uintptr_t exe,std::uint32_t ref,Reader read){
    std::uintptr_t buffer=0,pool=0,entries=0,ids=0;
    std::uint32_t stride=0,capacity=0,index=0;
    if(!ref||!read(GameAddress::At(exe,0x4ba0c0),buffer)||!buffer||!read(buffer+0xc,pool)||!pool||
       !read(pool+4,stride)||stride!=0x70||!read(pool+8,capacity)||!capacity||capacity>1000000||
       !read(pool+0xc,entries)||!entries)return 0;
    if(ref&0x40000000u){index=(ref&0x3fffffffu)/0x70u;if(index>=capacity)return 0;}
    else{
        const auto value=ref-1u,id=value/capacity;index=value%capacity;std::int16_t actual=-1;
        if(id>0x7fffu||!read(pool+0x10,ids)||!ids||!read(ids+index*2,actual)||actual<0||unsigned(actual)!=id)return 0;
    }
    const auto locator=entries+std::uintptr_t(index)*stride;
    return locator>=entries?locator:0;
}
template<class Reader> bool HeldEntry(std::uintptr_t exe,std::uintptr_t entry,std::uintptr_t view,Reader read){
    // 4B2343 passes SRenderEntryNotifyInfo to 476B30. +10 is the
    // mirror flag, +11 the first-person flag used by WantViewPrimHide.
    // The native inventory preview instead uses 4769E0 through 4B24C4
    // with first-person=false. Auxiliary/mirror views must stay native.
    unsigned char mirror=1,firstPerson=0;
    std::uintptr_t table=0,getBase=0,locator=0,data=0,player=0,playerBase=0;
    if(!view||!read(view+0x10,mirror)||mirror||!read(view+0x11,firstPerson)||firstPerson!=1||
       !entry||!read(entry,table)||!table||!read(table+0x28,getBase)||getBase!=GameAddress::At(exe,0x767b0)||
       !read(entry+0x8c,locator)||!locator||!read(GameAddress::At(exe,0x42083c),data)||!data||
       !read(data+0xa40,player)||!player||!read(player+4,playerBase)||!playerBase)return false;
    std::uintptr_t held[2]{};
    for(unsigned h=0;h<2;++h){
        const auto hand=player+(h?0x348u:0x2c8u);unsigned char active=0;std::uint32_t ref=0,owner=0;
        std::uintptr_t item=0,back=0;
        if(read(hand+0x64,active)&&active==1&&read(hand+0x60,ref)&&
           (held[h]=Locator(exe,ref,read))&&read(held[h]+0x60,item)&&item&&
           read(item+4,back)&&back==held[h]&&read(item+0x58,owner)&&Locator(exe,owner,read)==playerBase)continue;
        held[h]=0;
    }
    if(!held[0]&&!held[1])return false;
    // The silencer, scope and upgrade meshes can be child base-geoms.
    // Never walk down from the player, or include unrelated attached objects.
    for(unsigned n=0;locator&&n<16;++n){
        if(locator==held[0]||locator==held[1])return true;
        std::uintptr_t parent=0;if(!read(locator+0x50,parent)||parent==locator)return false;locator=parent;
    }
    return false;
}
using Active=bool (*)();
struct Stats {unsigned long queries,rejected;};
bool Install(std::uintptr_t exe,Active);
int MirrorPass(); // -1 outside the native per-view collector
Stats Snapshot();
}
