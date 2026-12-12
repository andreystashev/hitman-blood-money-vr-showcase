#pragma once
#include "game_address.hpp"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <initializer_list>

// Read-only view of the game's already validated and formatted context menu.
// 66D5A0 copies {event, owner, command} from HMControl+0C/10/14 into each
// 40-byte row. The first widget contains the localized, item-expanded UTF-8
// caption at +A0. Do not maintain a second verb/type dictionary here.
namespace NativeContextActions {
constexpr unsigned CaptionSize=160,MaxRows=46;
enum class Key:std::uint32_t {None,X,Y};
struct Entry {
    std::uintptr_t owner=0,event=0;
    std::uint32_t command=0;Key key=Key::None;
    wchar_t caption[CaptionSize]{};
    std::uintptr_t menu=0;std::uint32_t aux=0,source=0;
};
inline bool Placeholder(const wchar_t* text){
    while(*text==L' '||*text==L'\t'||*text==L'\r'||*text==L'\n'||*text==0xFEFF)++text;
    // 617650 fills dynamic HMControl labels with the singular literal
    // LocalizedInZAction (793B8C), not "LocalizedZActions".
    return _wcsnicmp(text,L"localizedinzaction",18)==0||
        _wcsnicmp(text,L"localizedzaction",16)==0||_wcsnicmp(text,L"localized/zaction",17)==0;
}
template<class Read> bool String(std::uintptr_t at,Read read,wchar_t (&out)[CaptionSize],bool* placeholder=nullptr){
    if(placeholder)*placeholder=false;
    out[0]=0;if(!at)return false;char text[CaptionSize*4]{};unsigned length=0;
    while(length<sizeof(text)-1){
        char chunk[16]{};
        if(!read(at+length,chunk)){
            // A short string may end immediately before an unmapped page.
            if(!read(at+length,chunk[0]))return false;
            text[length++]=chunk[0];if(!chunk[0])break;continue;
        }
        for(char c:chunk){if(length==sizeof(text))return false;text[length++]=c;if(!c)break;}
        if(!text[length-1])break;
    }
    if(!length||text[length-1]||length==1)return false;
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,out,CaptionSize)<=1)return false;
    // Native unresolved localization keys are not user-facing action names.
    if(Placeholder(out)){if(placeholder)*placeholder=true;out[0]=0;return false;}
    return true;
}
// Read-only counterpart of HMControl::GetActionText (6167E0 / 6171B0).
// Dynamic commands use THIS row's ZAction+6C -> localized text at +0C.
// The HMControl string table deliberately contains only a placeholder there.
template<class Read> bool EventCaption(std::uintptr_t exe,std::uintptr_t player,std::uintptr_t event,
                                       unsigned command,Read read,wchar_t (&out)[CaptionSize]){
    out[0]=0;std::uintptr_t table=0,text=0;unsigned count=0;unsigned char kind=1;
    return player&&event&&command>=8&&command<=54&&
        read(player+0x81C,table)&&table==GameAddress::At(exe,0x390E5C)&&read(player+0x850,count)&&count<=61&&command<count&&
        read(GameAddress::At(exe,0x2171FC)+command-8,kind)&&kind==0&&read(event+0x6C,text)&&text&&String(text+0x0C,read,out);
}
// Labels cannot veto an independently validated available action. Some body
// containers have no ZAction text at all; use a UI caption for these known
// commands only. The caller must retain the native availability/target checks.
inline bool FallbackCaption(unsigned command,wchar_t (&out)[CaptionSize]){
    const wchar_t* caption=nullptr;
    switch(command){
    case 16:case 17:caption=L"CHANGE CLOTHES";break;
    case 32:caption=L"CLIMB THE HATCH";break;
    case 37:case 38:case 39:case 45:caption=L"HIDE BODY";break;
    case 58:caption=L"DROP BODY OVER RAILING";break;
    default:return false;
    }
    lstrcpynW(out,caption,CaptionSize);return true;
}
template<class Read> bool Caption(std::uintptr_t exe,std::uintptr_t player,std::uintptr_t event,unsigned command,
                                  std::uintptr_t formatted,Read read,wchar_t (&out)[CaptionSize]){
    bool placeholder=false;
    if(String(formatted,read,out,&placeholder))return true;
    return EventCaption(exe,player,event,command,read,out)||(placeholder&&FallbackCaption(command,out));
}
// The stock alternatives builder deliberately omits the selected action.
// Its caption must also work before a desktop widget has ever been drawn.
// Availability is validated separately by the native command mapper.
template<class Read> bool SelectedCaption(std::uintptr_t exe,std::uintptr_t player,std::uintptr_t event,
                                          unsigned command,Read read,wchar_t (&out)[CaptionSize]){
    out[0]=0;std::uintptr_t table=0,text=0;unsigned count=0;unsigned char kind=1;
    if(!player||command<2||command>60||!read(player+0x81C,table)||table!=GameAddress::At(exe,0x390E5C)||
       !read(player+0x850,count)||count>61||command>=count)return false;
    if(command>=8&&command<=54){
        if(!read(GameAddress::At(exe,0x2171FC)+command-8,kind))return false;
        if(!kind)return EventCaption(exe,player,event,command,read,out)||FallbackCaption(command,out);
    }
    return (read(player+0x854+command*12,text)&&String(text,read,out))||FallbackCaption(command,out);
}
template<class Read> bool Current(std::uintptr_t exe,std::uintptr_t player,Read read,Entry& out){
    out={};std::uintptr_t data=0,live=0,osd=0,table=0,owner=0,event=0;
    std::uint32_t command=0,count=0;
    if(!player||!read(GameAddress::At(exe,0x42083C),data)||!data||!read(data+0xA40,live)||live!=player||
       !read(player+0x81C,table)||table!=GameAddress::At(exe,0x390E5C)||
       !read(player+0x828,command)||command<2||!read(player+0x850,count)||count>61||command>=count||
       !read(player+0x82C,owner)||!owner||!read(player+0x830,event)||
       !read(data+0xA4C,osd)||!osd||!read(osd,table)||table!=GameAddress::At(exe,0x39FFE4))return false;
    // The VR body lease replaces desktop dragging. Never advertise its
    // ordinary "Drag body" command as another way of acquiring that lease.
    unsigned type=0;std::uintptr_t actionTable=0,range=0;
    if(event&&read(event,actionTable)&&actionTable&&read(actionTable+0x90,range)&&range==GameAddress::At(exe,0x12B5E0)&&
       read(event+0x30,type)&&type==9)return false;
    struct Menu {unsigned offset,table;Key key;unsigned source;};
    for(const auto menu:{Menu{0x1E8,0x3A13B4,Key::X,0},Menu{0x1C0,0x3A12D4,Key::Y,1},Menu{0x1FC,0x3A0F74,Key::Y,2}}){
        std::uintptr_t object=0;unsigned rows=0;
        if(!read(osd+menu.offset,object)||!object||!read(object,table)||table!=GameAddress::At(exe,menu.table)||
           !read(object+0x60,rows)||rows>MaxRows)continue;
        for(unsigned i=0;i<rows;++i){std::uint32_t row[10]{};
            if(!read(object+0x64+i*40,row)||row[8]!=command||row[7]!=owner||row[6]!=event||!row[0]||
               !read(row[0],table)||table!=GameAddress::At(exe,0x37E55C))continue;
            std::uintptr_t text=0;Entry next{};
            if(!read(row[0]+0xA0,text)||!Caption(exe,player,event,command,text,read,next.caption))continue;
            next.owner=owner;next.event=event;next.command=command;next.key=menu.key;next.menu=object;next.source=menu.source;
            next.aux=command==0x29||command==0x2A?row[9]:0;out=next;return true;
        }
    }
    return false; // Stale rows, CANCEL, and a different target cannot supply a caption.
}
inline bool Same(const Entry& a,const Entry& b){return a.owner&&a.owner==b.owner&&a.event==b.event&&a.command==b.command&&a.key==b.key;}
template<class Read> bool PickupIsAction(std::uintptr_t exe,const Entry& entry,Read read){
    unsigned type=0;std::uintptr_t table=0,fn=0,owner=0;
    return entry.source==1&&entry.event&&read(entry.event,table)&&read(table+0x90,fn)&&fn==GameAddress::At(exe,0x12B5E0)&&
        read(entry.event+0x30,type)&&type==4&&read(entry.event+0x24,owner)&&owner==entry.owner;
}
template<class Read> bool PhysicalPickup(std::uintptr_t exe,const Entry& entry,Read read){
    unsigned type=~0u;std::uintptr_t table=0,fn=0;
    return entry.event&&read(entry.event,table)&&read(table+0x90,fn)&&fn==GameAddress::At(exe,0x12B5E0)&&read(entry.event+0x30,type)&&type==0;
}
// Both native context lists use 40-byte rows. Container contents are a
// different class (32-byte rows at +34), and must never be read as this array.
template<class Read> unsigned Rows(std::uintptr_t exe,std::uintptr_t osd,Read read,Entry* out,unsigned capacity,bool includePickups=true,bool onlyPickups=false){
    unsigned used=0;Entry cancel{};
    struct Menu {unsigned offset,table,source;};
    for(const auto m:{Menu{0x1E8,0x3A13B4,0},Menu{0x1C0,0x3A12D4,1}}){
        if(m.source==0&&onlyPickups)continue;
        if(m.source==1&&!includePickups)continue; // Y owns the item list, including clothes.
        std::uintptr_t object=0,table=0;unsigned count=0;
        if(!read(osd+m.offset,object)||!object||!read(object,table)||table!=GameAddress::At(exe,m.table)||
           !read(object+0x60,count)||count>MaxRows)continue;
        for(unsigned i=0;i<count;++i){std::uint32_t row[10]{};Entry entry{};std::uintptr_t text=0;
            if(!read(object+0x64+i*40,row)||!row[8]||row[8]>60||!row[0]||
               !read(row[0],table)||table!=GameAddress::At(exe,0x37E55C)||!read(row[0]+0xA0,text))continue;
            bool placeholder=false;
            if(!String(text,read,entry.caption,&placeholder)){
                std::uintptr_t data=0,player=0;
                if(!read(GameAddress::At(exe,0x42083C),data)||!data||!read(data+0xA40,player)||
                   !(EventCaption(exe,player,row[6],row[8],read,entry.caption)||(placeholder&&FallbackCaption(row[8],entry.caption))))continue;
            }
            entry.owner=row[7];entry.event=row[6];entry.command=row[8];entry.menu=object;entry.source=m.source;entry.key=Key::X;
            // The event dispatcher consumes only command/owner/event. Native
            // rows leave the final word incidental for these commands; live
            // door rows differed there despite describing the exact same action.
            if(!includePickups&&PhysicalPickup(exe,entry,read))continue;
            if(!includePickups&&(entry.command==16||entry.command==17))continue;
            entry.aux=entry.command==0x29||entry.command==0x2A?row[9]:0;
            if(entry.command==1){cancel=entry;continue;}
            unsigned type=0;std::uintptr_t fn=0;
            if(entry.event&&read(entry.event,table)&&read(table+0x90,fn)&&fn==GameAddress::At(exe,0x12B5E0)&&
               read(entry.event+0x30,type)&&type==9)continue; // Immersive dragging owns this action.
            bool duplicate=false;for(unsigned j=0;j<used;++j)if(out[j].owner==entry.owner&&out[j].event==entry.event&&out[j].command==entry.command&&out[j].aux==entry.aux)duplicate=true;
            if(!duplicate&&used+1<capacity)out[used++]=entry;
        }
    }
    if(used&&used<capacity&&cancel.caption[0])out[used++]=cancel;
    return used;
}
// VR-only reach/traversal can be available before the desktop-facing menu.
// For native mapper's constant leaves, read its command id and the player's
// localized label table. Conditional and item-formatted commands must use
// Current() instead; never approximate them with a generic English verb.
template<class Read> bool SimpleCaption(std::uintptr_t exe,std::uintptr_t player,unsigned type,Read read,Entry& out){
    out={};if(type>42)return false;std::uintptr_t table=0,leaf=0,text=0;unsigned count=0;
    if(!read(player+0x81C,table)||table!=GameAddress::At(exe,0x390E5C)||!read(GameAddress::At(exe,0x21759C)+type*4,leaf)||
       leaf<GameAddress::At(exe,0x21730A)||leaf>=GameAddress::At(exe,0x217590))return false;
    unsigned char code[12]{};unsigned command=0;
    if(!read(leaf,code)||code[0]!=0xB8||code[5]!=0x5F||code[6]!=0x83||code[7]!=0xC4||code[8]!=8||code[9]!=0xC2||code[10]!=12||code[11])return false;
    std::memcpy(&command,code+1,4);
    if(!command||!read(player+0x850,count)||count>61||command>=count)return false;
    if(command>=8&&command<=54){unsigned char dynamic=0;
        if(!read(GameAddress::At(exe,0x2171FC)+command-8,dynamic)||dynamic!=1)return false;}
    if(!read(player+0x854+command*12,text)||!String(text,read,out.caption))return false;
    out.command=command;out.key=Key::X;return true;
}
}
