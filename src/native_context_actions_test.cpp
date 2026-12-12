#include "native_context_actions.hpp"
#include <cassert>
#include <cstdio>
#include <cwchar>
#include <map>
#include <string>
namespace {
std::map<std::uintptr_t,unsigned char> memory;
template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);for(unsigned i=0;i<sizeof(value);++i)memory[at+i]=p[i];}
template<class T>bool Read(std::uintptr_t at,T& out){auto* p=reinterpret_cast<unsigned char*>(&out);for(unsigned i=0;i<sizeof(out);++i){auto it=memory.find(at+i);if(it==memory.end())return false;p[i]=it->second;}return true;}
void Text(std::uintptr_t at,const char* s){for(unsigned i=0;;++i){memory[at+i]=s[i];if(!s[i])break;}}
}
int main(){
    using namespace NativeContextActions;
    {
        const auto read=[](auto at,auto& v){return Read(at,v);};wchar_t out[CaptionSize]{};
        Text(0x99000,"LocalizedZActions/ChangeClothes");assert(!String(0x99000,read,out)&&!out[0]);
        Text(0x99000,"localizedzactions");assert(!String(0x99000,read,out));
        for(const auto* text:{"LocalizedInZAction","localizedinzaction","  LocalizedInZAction","LocalizedZAction","Localized/ZAction/Hide"}){
            Text(0x99000,text);assert(!String(0x99000,read,out)&&!out[0]);}
        Text(0x99000,"CHANGE CLOTHES");assert(String(0x99000,read,out));
    }
    const std::uintptr_t exe=0x400000,data=0x10000,player=0x20000,osd=0x30000,menu=0x40000,widget=0x50000,text=0x60000,owner=0x70000,event=0x80000;
    Put(exe+0x42083C,data);Put(data+0xA40,player);Put(data+0xA4C,osd);Put(osd,exe+0x39FFE4);
    Put(player+0x81C,exe+0x390E5C);Put(player+0x828,28u);Put(player+0x82C,owner);Put(player+0x830,event);Put(player+0x850,60u);
    Put(osd+0x1E8,menu);Put(menu,exe+0x3A13B4);Put(menu+0x60,2u);
    std::uint32_t row[10]{};row[0]=widget;row[6]=event;row[7]=owner;row[8]=28;Put(menu+0x64,row);
    std::uint32_t cancelled[10]{};cancelled[8]=1;Put(menu+0x8C,cancelled);
    Put(widget,exe+0x37E55C);Put(widget+0xA0,text);Text(text,"CLOSE LID");
    const auto read=[](auto at,auto& v){return Read(at,v);};Entry result{};
    assert(Current(exe,player,read,result)&&result.key==Key::X&&!std::wcscmp(result.caption,L"CLOSE LID"));
    assert(result.owner==owner&&result.event==event&&result.command==28);
    // The real EXE's dynamic label is a marker; the exact event supplies the
    // actual clothes / container text. No command or ownership is rewritten.
    const std::uintptr_t localized=0xA0000;
    Put(player+0x828,17u);row[8]=17;Put(menu+0x64,row);
    Put(event+0x6C,localized);Text(localized+0x0C,"CHANGE CLOTHES: SUIT");
    Put(exe+0x2171FC+17-8,static_cast<unsigned char>(0));Text(text,"LocalizedInZAction");
    assert(Current(exe,player,read,result)&&!std::wcscmp(result.caption,L"CHANGE CLOTHES: SUIT")&&result.event==event);
    Entry dynamicRows[8]{};assert(Rows(exe,osd,read,dynamicRows,8)==1&&!std::wcscmp(dynamicRows[0].caption,L"CHANGE CLOTHES: SUIT"));
    Text(localized+0x0C,"HIDE BODY IN CONTAINER");
    for(unsigned command:{37u,38u,39u}){
        Put(player+0x828,command);row[8]=command;Put(menu+0x64,row);
        Put(exe+0x2171FC+command-8,static_cast<unsigned char>(0));
        assert(Current(exe,player,read,result)&&!std::wcscmp(result.caption,L"HIDE BODY IN CONTAINER"));
    }
    Put(event+0x6C,std::uintptr_t(0));
    assert(Current(exe,player,read,result)&&!std::wcscmp(result.caption,L"HIDE BODY"));
    assert(Rows(exe,osd,read,dynamicRows,8)==1&&dynamicRows[0].event==event&&dynamicRows[0].command==39);
    Put(player+0x828,28u);row[8]=28;Put(menu+0x64,row);
    Put(event+0x6C,localized);Put(exe+0x2171FC+28-8,static_cast<unsigned char>(1));
    assert(!Current(exe,player,read,result)); // Static commands cannot borrow an unrelated event label.
    Text(text,"CLOSE LID");
    // Command kind is opaque. New mission commands need no English dictionary.
    for(unsigned command:{3u,8u,27u,39u,55u,59u}){
        Put(player+0x828,command);row[8]=command;Put(menu+0x64,row);Text(text,"POUR GASOLINE ON GRILL");
        assert(Current(exe,player,read,result)&&result.command==command&&!std::wcscmp(result.caption,L"POUR GASOLINE ON GRILL"));
    }
    Put(player+0x828,28u);row[8]=28;Put(menu+0x64,row);Text(text,"OPEN LID");
    assert(Current(exe,player,read,result)&&!std::wcscmp(result.caption,L"OPEN LID"));
    Put(menu+0x60,0u);assert(!Current(exe,player,read,result)&&!result.caption[0]);Put(menu+0x60,2u);
    row[7]=owner+4;Put(menu+0x64,row);assert(!Current(exe,player,read,result));row[7]=owner;Put(menu+0x64,row);
    Put(widget,exe+1);assert(!Current(exe,player,read,result));Put(widget,exe+0x37E55C);
    Put(menu+0x60,MaxRows+1);assert(!Current(exe,player,read,result));Put(menu+0x60,2u);
    Put(data+0xA40,player+4);assert(!Current(exe,player,read,result));Put(data+0xA40,player);
    // Ordinary event rows leave their last native word incidental. Different
    // values must neither duplicate the same door option nor invalidate it.
    std::uint32_t duplicate[10]{};std::memcpy(duplicate,row,sizeof(row));row[9]=0x12345678;duplicate[9]=0x87654321;Put(menu+0x64,row);Put(menu+0x8C,duplicate);
    assert(Current(exe,player,read,result)&&result.aux==0&&result.menu==menu&&result.source==0);
    Entry choices[8]{};assert(Rows(exe,osd,read,choices,8,false)==1&&choices[0].aux==0);
    // The same word IS meaningful to container's native store/retrieve path.
    row[8]=duplicate[8]=0x29;Put(menu+0x64,row);Put(menu+0x8C,duplicate);
    assert(Rows(exe,osd,read,choices,8,false)==2&&choices[0].aux!=choices[1].aux);
    row[8]=28;row[9]=0;Put(menu+0x64,row);Put(menu+0x8C,cancelled);
    // Pickup captures the game's expanded item name and correct native key.
    Put(osd+0x1E8,std::uintptr_t(0));Put(osd+0x1C0,menu);Put(menu,exe+0x3A12D4);
    Text(text,"PICK UP SILVERBALLER .45");assert(Current(exe,player,read,result)&&result.key==Key::Y&&!std::wcscmp(result.caption,L"PICK UP SILVERBALLER .45"));
    Text(text,"\xD0\x92\xD0\xAB\xD0\x9A\xD0\x9B\xD0\xAE\xD0\xA7\xD0\x98\xD0\xA2\xD0\xAC \xD0\xA1\xD0\x92\xD0\x95\xD0\xA2");
    assert(Current(exe,player,read,result)&&!std::wcscmp(result.caption,L"\u0412\u042b\u041a\u041b\u042e\u0427\u0418\u0422\u042c \u0421\u0412\u0415\u0422"));
    Text(text,"\xFF");assert(!Current(exe,player,read,result));
    const std::uintptr_t leaf=exe+0x2173E2;Put(exe+0x21759C+13*4,leaf);
    const unsigned char constant[12]{0xB8,21,0,0,0,0x5F,0x83,0xC4,8,0xC2,12,0};Put(leaf,constant);
    Put(exe+0x2171FC+21-8,static_cast<unsigned char>(1));Put(player+0x854+21*12,text);Text(text,"CLIMB LADDER");
    assert(SimpleCaption(exe,player,13,read,result)&&result.command==21&&!std::wcscmp(result.caption,L"CLIMB LADDER"));
    Put(exe+0x2171FC+21-8,static_cast<unsigned char>(0));assert(!SimpleCaption(exe,player,13,read,result));
    Put(exe+0x2171FC+21-8,static_cast<unsigned char>(1));Put(leaf,static_cast<unsigned char>(0xE8));assert(!SimpleCaption(exe,player,13,read,result));
    Text(text,"PICK UP KNIFE");Put(event,exe+0x390000);Put(exe+0x390090,exe+0x12B5E0);Put(event+0x30,9u);
    assert(!Current(exe,player,read,result));
    Put(event+0x30,0u);Put(osd+0x1E8,menu);Put(osd+0x1C0,std::uintptr_t(0));Put(menu,exe+0x3A13B4);
    row[8]=11;row[6]=event;row[7]=owner;Put(menu+0x64,row);Put(menu+0x8C,cancelled);
    assert(Rows(exe,osd,read,choices,8,false)==0); // Ammo/item shortcut to the pickup menu is not an action.
    assert(Rows(exe,osd,read,choices,8,true)==1); // This fixture's cancel row has no widget; the menu appends it.
    // A valid clothes ZAction belongs to Y even when the native lists both
    // advertise it. Other commands (including body disposal) remain in X.
    const std::uintptr_t items=0xB0000;
    Put(osd+0x1C0,items);Put(items,exe+0x3A12D4);Put(items+0x60,1u);
    row[8]=17;Put(menu+0x64,row);Put(items+0x64,row);
    Put(event+0x30,4u);Put(event+0x24,owner);Text(text,"CHANGE CLOTHES: SUIT");
    assert(Rows(exe,osd,read,choices,8,false)==0);
    assert(Rows(exe,osd,read,choices,8,true,true)==1&&choices[0].source==1&&choices[0].command==17);
    row[8]=39;Text(text,"HIDE BODY");Put(menu+0x64,row);
    assert(Rows(exe,osd,read,choices,8,false)==1&&choices[0].command==39);
    // Scripted mission captions remain available before any desktop widget
    // exists, and when that widget has an empty dynamic string.
    Put(player+0x828,44u);row[8]=44;Put(menu+0x64,row);
    Put(exe+0x2171FC+44-8,static_cast<unsigned char>(0));
    Put(event+0x6C,localized);Text(localized+0x0C,"POUR GASOLINE ON GRILL");Text(text,"");
    assert(Current(exe,player,read,result)&&!std::wcscmp(result.caption,L"POUR GASOLINE ON GRILL"));
    assert(Rows(exe,osd,read,choices,8,false)==1&&!std::wcscmp(choices[0].caption,result.caption));
    Put(menu+0x60,0u);wchar_t selected[CaptionSize]{};
    assert(SelectedCaption(exe,player,event,44,read,selected)&&!std::wcscmp(selected,L"POUR GASOLINE ON GRILL"));
    Put(exe+0x2171FC+28-8,static_cast<unsigned char>(1));
    assert(!SelectedCaption(exe,player,event,28,read,selected)); // No borrowing dynamic text for a static verb.
    Put(player+0x854+28*12,text);Text(text,"CLOSE LID");
    assert(SelectedCaption(exe,player,event,28,read,selected)&&!std::wcscmp(selected,L"CLOSE LID"));
    std::puts("Native context captions: exact live tuple, arbitrary commands, localized item names, X/Y, stale/foreign/cancel guards PASS");
}
