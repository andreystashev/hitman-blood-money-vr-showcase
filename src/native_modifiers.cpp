#include "native_modifiers.hpp"
#include "game_address.hpp"
#include "game_signature.hpp"
#include "game_ui.hpp"
#include "vr_settings.hpp"
#include <MinHook.h>
#include <cstring>
#include <string>
#include <string_view>

namespace NativeModifiers { namespace {
using namespace VRModifiers;
using Parse=bool(__thiscall*)(void*,char*,int,int);
using Get=int(__thiscall*)(void*,const char*,int);
using Set=void(__thiscall*)(void*,const char*,int,int);
using Available=bool(__thiscall*)(void*,const char*,int);
using Bounds=bool(__thiscall*)(void*,const char*,int*,int*);
using Lookup=void*(__thiscall*)(void*,const char*);
using ReadMenus=void(__thiscall*)(void*,const char* const*);
using Click=void(__thiscall*)(void*,int,int,void*);
Parse parse{};
Get get{};
Set set{};
Available available{};
Bounds bounds{};
Lookup lookup{};
ReadMenus readMenus{};
Click clickCheckbox{};
std::uintptr_t executable=0;
void (*report)(const char*)=nullptr;
thread_local bool parsing=false;

struct Menu {
    const char* file;
    const char* root;
    const char* options;
    const char* modifiers;
    const char* controls;
    const char* interfacePage;
    const char* actions;
    const char* restart;
    bool frontend;
};
constexpr Menu front{"frontend.xml","MainMenu","BMVRFrontendOptions","BMVRFrontModifiers",
                     "BMVRFrontControls","BMVRFrontInterface","BMVRFrontActions","BMVRFrontRestart",true};
constexpr Menu pause{"ingame.xml","IngameMenu","BMVRIngameOptions","BMVRModifiers",
                     "BMVRControls","BMVRInterface","BMVRActions","BMVRRestart",false};
thread_local const Menu* loading=nullptr;

template<class T> bool Read(std::uintptr_t address,T& value){
    SIZE_T copied=0;
    return address&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),&value,sizeof(value),&copied)&&copied==sizeof(value);
}
template<std::size_t N> bool MenuEntry(std::uintptr_t exe,std::uintptr_t rva,const unsigned char (&expected)[N]){
    unsigned char actual[N]{};
    if(!Read(GameAddress::At(exe,rva),actual))return false;
    return GameAddress::IsSteam()?GameSignature::Match(rva,actual,expected,N):!std::memcmp(actual,expected,N);
}

const Menu* ActiveMenu(void* self){
    std::uintptr_t gui=0,top=0;
    unsigned depth=0;
    char name[64]{};
    if(Read(reinterpret_cast<std::uintptr_t>(self)+4,gui)&&gui&&Read(gui+0x31C,depth)&&depth&&depth<=GameUI::MaxWindows&&
       Read(gui+0x320+4*depth,top)&&top&&Read(top+4,name)&&std::memchr(name,0,sizeof(name))){
        if(std::strcmp(name,front.root)==0)return &front;
        if(std::strcmp(name,pause.root)==0)return &pause;
    }
    const bool hasFront=lookup(self,front.root)!=nullptr,hasPause=lookup(self,pause.root)!=nullptr;
    if(hasFront!=hasPause)return hasFront?&front:&pause;
    std::uintptr_t data=0,player=0;
    if(hasFront&&Read(GameAddress::At(executable,0x42083C),data)&&data&&Read(data+0xA40,player))
        return player?&pause:&front;
    return nullptr;
}

constexpr char prefix[]="BMVR_";
Index Modifier(const char* name){
    if(!name||std::strncmp(name,prefix,sizeof(prefix)-1)!=0)return Count;
    const char* digit=name+sizeof(prefix)-1;
    if(*digit<'0'||*digit>'9')return Count;
    unsigned index=unsigned(*digit++-'0');
    if(index&&*digit>='0'&&*digit<='9')index=index*10+unsigned(*digit++-'0');
    return !*digit&&index<Count?Index(index):Count;
}

bool IsModifierCheckbox(void* self){
    // The native option name is a string range shared by GetValue and SetValue.
    struct {std::uintptr_t begin,end;} option{};
    char key[sizeof(prefix)+2]{};
    if(!Read(reinterpret_cast<std::uintptr_t>(self)+0x84,option)||!option.begin||option.end<option.begin)return false;
    const auto length=option.end-option.begin;
    if(length<sizeof(prefix)||length>=sizeof(key))return false;
    SIZE_T copied=0;
    return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(option.begin),key,length,&copied)&&
        copied==length&&Modifier(key)!=Count;
}
void __fastcall ClickCheckbox(void* self,void*,int event,int parameter,void* gui){
    constexpr int left=125,right=126;
    if((event==left||event==right)&&IsModifierCheckbox(self))return;
    clickCheckbox(self,event,parameter,gui);
}
void* QueueCheckboxFilter(std::uintptr_t exe){
    const auto click=GameAddress::At(exe,0x161520);
    const auto value=GameAddress::At(exe,0x160AF0);
    // These instructions and the option field offsets are shared by both menu implementations.
    constexpr unsigned char clickEntry[]{0x8B,0x44,0x24,0x04,0x83,0xC0,0x83,0x83,0xF8,0x0C,0x56,0x8B,0xF1};
    constexpr unsigned char valueEntry[]{0x8B,0xC1,0x8B,0x88,0x88,0,0,0,0x2B,0x88,0x84,0,0,0};
    unsigned char clickBytes[sizeof(clickEntry)]{},valueBytes[sizeof(valueEntry)]{};
    if(!Read(click,clickBytes)||std::memcmp(clickBytes,clickEntry,sizeof(clickEntry))||
       !Read(value,valueBytes)||std::memcmp(valueBytes,valueEntry,sizeof(valueEntry)))return nullptr;
    auto* entry=reinterpret_cast<void*>(click);
    if(MH_CreateHook(entry,reinterpret_cast<void*>(&ClickCheckbox),reinterpret_cast<void**>(&clickCheckbox))!=MH_OK)return nullptr;
    if(MH_QueueEnableHook(entry)==MH_OK)return entry;
    MH_RemoveHook(entry);
    return nullptr;
}

struct Row {Index option;const char* caption;};
constexpr Row controls[]={
    {ImmersiveReload,"PHYSICAL RELOAD"},
    {PhysicalCrouch,"PHYSICAL CROUCH"},{SnapTurn,"SNAP TURN"},
    {InventoryEquipAnimations,"EQUIP ANIMATIONS"}
};
constexpr Row interfaceRows[]={
    {ContextActionHints,"NEARBY ACTIONS"},{ContextHints,"INTERACTION LABELS"},{PickupOutline,"PICKUP OUTLINE"},
    {NativeCrosshair,"NATIVE CROSSHAIR"}
};
constexpr Row actions[]={
    {RecoverThrownBlades,"RECOVER BLADES"},{NativeMeleeFinishers,"TRIGGER MELEE"},{ThrownItemHits,"THROWN OBJECT HITS"},
    {HostageGrab,"HUMAN SHIELD GRAB"}
};
constexpr Row restart[]={
    {SprintToggle,"TOGGLE SPRINT"},{PhysicalPunches,"PUNCH KNOCKOUTS"},
    {PhysicalMelee,"PHYSICAL MELEE"},{PhysicalGunButt,"GUN BUTT STRIKES"}
};
void Open(std::string& xml,const char* caption,const char* window){
    xml+="<GuiElement Type=\"OpenWindow\" Template=\"LeftPosX\" Text=\"%";
    xml+=caption;xml+="\" Window=\"";xml+=window;xml+="\" />\n";
}
void Page(std::string& xml,const char* title,const char* window,bool frontend){
    xml+="<Window Name=\"";xml+=window;xml+="\" Template=\"Window\">\n";
    xml+="<GuiElement Template=\"HeaderElement\" Text=\"";xml+=title;xml+="\" />\n";
    if(frontend)xml+="<GuiElement Template=\"Top\" />\n";
}
void Finish(std::string& xml){
    xml+="<GuiElement Template=\"Legend2\" />\n</Window>\n";
}
template<std::size_t size>
void Checkboxes(std::string& xml,const char* title,const char* window,const Row (&rows)[size],bool frontend){
    Page(xml,title,window,frontend);
    for(const auto& row:rows){
        xml+="<GuiElement Template=\"CheckBoxTemplate\" Option=\"";xml+=prefix;xml+=std::to_string(row.option);
        xml+="\" Text=\"";xml+=row.caption;xml+="\" />\n";
    }
    Finish(xml);
}
void Pages(std::string& xml,const Menu& menu){
    Page(xml,"VR MODIFIERS",menu.modifiers,menu.frontend);
    Open(xml,"CONTROLS",menu.controls);
    Open(xml,"INTERFACE",menu.interfacePage);
    Open(xml,"ACTIONS",menu.actions);
    Open(xml,"AFTER RESTART",menu.restart);
    Finish(xml);
    Checkboxes(xml,"CONTROLS",menu.controls,controls,menu.frontend);
    Checkboxes(xml,"INTERFACE",menu.interfacePage,interfaceRows,menu.frontend);
    Checkboxes(xml,"ACTIONS",menu.actions,actions,menu.frontend);
    Checkboxes(xml,"AFTER RESTART",menu.restart,restart,menu.frontend);
}

std::string Supplement(std::string_view base,const Menu& menu){
    std::string root="<Window Name=\"";root+=menu.root;root+='\"';
    const auto options=base.find("<Window Name=\"OptionMenu\"");
    const auto footer=base.find("<GuiElement Template=\"Legend2\"",options);
    const auto endOptions=base.find("</Window>",options);
    if(footer>=endOptions||endOptions>=base.rfind("</Windows>")||base.find(root)==base.npos)return {};
    constexpr std::string_view pcTag="<Platform PC=\"True\">";
    std::string_view templates;
    for(auto pc=base.find(pcTag);pc<options;){
        const auto endPC=base.find("</Platform>",pc);
        if(endPC>=options)break;
        const auto block=base.substr(pc+pcTag.size(),endPC-pc-pcTag.size());
        if(block.find("<Template Name=\"Window\"")!=block.npos&&
           block.find("<Template Name=\"HeaderElement\"")!=block.npos){
            templates=block;
            break;
        }
        pc=base.find(pcTag,endPC);
    }
    const auto checkbox=base.find("<Template Name=\"CheckBoxTemplate\"");
    const auto checkboxEnd=base.find("/>",checkbox);
    if(templates.empty()||checkbox>=checkboxEnd||checkboxEnd==base.npos)return {};
    std::string fragment="<Windows>\n";
    // Templates are parser-local. Keep the retail PC layout and reuse the
    // checkbox graphics already registered by the original menu.
    for(std::size_t pos=0;(pos=templates.find("<Template ",pos))!=templates.npos;){
        const auto tagEnd=templates.find('>',pos);
        if(tagEnd==templates.npos)return {};
        auto end=tagEnd+1;
        if(templates[tagEnd-1]!='/'){
            end=templates.find("</Template>",end);
            if(end==templates.npos)return {};
            end+=sizeof("</Template>")-1;
        }
        fragment.append(templates.substr(pos,end-pos));fragment+='\n';pos=end;
    }
    fragment.append(base.substr(checkbox,checkboxEnd+2-checkbox));
    std::string parent(base.substr(options,footer-options));
    const auto header=parent.find("<GuiElement Template=\"Header\" />");
    if(header==parent.npos)return {};
    parent.replace(header,sizeof("<GuiElement Template=\"Header\" />")-1,
        menu.frontend?"<GuiElement Template=\"HeaderElement\" Text=\"OPTIONS\" /><GuiElement Template=\"Top\" />":
                 "<GuiElement Template=\"HeaderElement\" Text=\"OPTIONS\" /><GuiElement Template=\"MoveCursor\" />");
    const auto name=parent.find("Name=\"OptionMenu\"");
    parent.replace(name+sizeof("Name=\"")-1,sizeof("OptionMenu")-1,menu.options);
    fragment+=parent;
    Open(fragment,"VR MODIFIERS",menu.modifiers);
    fragment.append(base.substr(footer,endOptions+sizeof("</Window>")-1-footer));
    Pages(fragment,menu);
    fragment+="</Windows>";
    return fragment;
}

bool __fastcall ParseMenu(void* self,void*,char* buffer,int size,int flags){
    // 563650 is the game's assembled menu XML reader. Other users of the
    // parser, including mission/script data, keep their original buffers.
    if(reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))==GameAddress::At(executable,0x16377C)&&
       buffer&&size>0&&size<=256*1024&&(VRSettings::ModifierMask()&Ready)){
        try{
            const std::string_view base(buffer,static_cast<unsigned>(size));
            if(loading){
                auto xml=Supplement(base,*loading);
                if(xml.empty()){
                    if(report)report("Native Options: supplemental XML layout was not recognized.");
                    return false;
                }
                return parse(self,xml.data(),static_cast<int>(xml.size()),flags);
            }
            const auto options=base.find("<Window Name=\"OptionMenu\"");
            const auto footer=base.find("<GuiElement Template=\"Legend2\"",options);
            const auto endOptions=base.find("</Window>",options);
            const auto end=base.rfind("</Windows>");
            if(footer<endOptions&&endOptions<end&&base.find("Name=\"CheckBoxTemplate\"")!=base.npos){
                const Menu* menu=nullptr;
                if(base.find("<Window Name=\"MainMenu\"")!=base.npos)menu=&front;
                else if(base.find("<Window Name=\"IngameMenu\"")!=base.npos)menu=&pause;
                if(menu&&base.find(menu->modifiers)==base.npos){
                    std::string xml(base.substr(0,footer));
                    Open(xml,"VR MODIFIERS",menu->modifiers);
                    xml.append(base.substr(footer,end-footer));
                    Pages(xml,*menu);
                    xml.append(base.substr(end));
                    parsing=true;
                    const bool result=parse(self,xml.data(),static_cast<int>(xml.size()),flags);
                    parsing=false;
                    if(result&&report)report(menu->frontend?"Native Options: main menu VR entries parsed.":"Native Options: pause menu VR entries parsed.");
                    return result;
                }
            }
        }catch(...){}
        if(loading)return false;
    }
    return parse(self,buffer,size,flags);
}
void* __fastcall LookupWindow(void* self,void*,const char* name){
    auto* native=lookup(self,name);
    if(!native||parsing||loading||!name||std::strcmp(name,"OptionMenu")!=0||
       !(VRSettings::ModifierMask()&Ready))return native;
    const auto* menu=ActiveMenu(self);
    if(!menu)return native;
    if(auto* custom=lookup(self,menu->options))return custom;
    if(lookup(self,menu->modifiers))return native;
    // The active menu owns its own Options window and pages. The registry
    // can contain both front-end and pause definitions during startup.
    unsigned count=0;
    if(!Read(reinterpret_cast<std::uintptr_t>(self)+0x2008,count)||!count||count>1000)return native;
    loading=menu;
    const char* names[]{menu->file,nullptr};
    readMenus(self,names);
    loading=nullptr;
    if(auto* custom=lookup(self,menu->options)){
        if(report)report(menu->frontend?"Native Options: main menu VR Modifiers loaded.":"Native Options: pause menu VR Modifiers loaded.");
        return custom;
    }
    if(report)report(menu->frontend?"Native Options: main menu VR Modifiers unavailable.":"Native Options: pause menu VR Modifiers unavailable.");
    return native;
}
int __fastcall GetOption(void* self,void*,const char* name,int fallback){
    const auto option=Modifier(name);
    return option==Count?get(self,name,fallback):int(Enabled(VRSettings::ModifierMask(),option,fallback!=0));
}
void __fastcall SetOption(void* self,void*,const char* name,int value,int flags){
    const auto option=Modifier(name);
    if(option==Count)set(self,name,value,flags);
    else VRSettings::SetModifier(option,value!=0);
}
bool __fastcall OptionAvailable(void* self,void*,const char* name,int fallback){
    return Modifier(name)!=Count||available(self,name,fallback);
}
bool __fastcall OptionBounds(void* self,void*,const char* name,int* low,int* high){
    if(Modifier(name)==Count)return bounds(self,name,low,high);
    if(!low||!high)return false;
    *low=0;*high=1;return true;
}
}

bool Install(std::uintptr_t exe,void (*log)(const char*)){
    if(!(VRSettings::ModifierMask()&Ready))return false;
    struct Hook {std::uintptr_t rva;unsigned char prologue[5];void* hook;void** original;};
    Hook hooks[]{
        {0x295570,{0x56,0x57,0x8B,0x7C,0x24},reinterpret_cast<void*>(&GetOption),reinterpret_cast<void**>(&get)},
        {0x295DD0,{0x53,0x8B,0x5C,0x24,0x08},reinterpret_cast<void*>(&SetOption),reinterpret_cast<void**>(&set)},
        {0x2952F0,{0x83,0xEC,0x08,0x56,0x57},reinterpret_cast<void*>(&OptionAvailable),reinterpret_cast<void**>(&available)},
        {0x294A90,{0xA1,0x20,0x08,0x82,0x00},reinterpret_cast<void*>(&OptionBounds),reinterpret_cast<void**>(&bounds)},
        {0x30760,{0x8B,0x44,0x24,0x04,0x56},reinterpret_cast<void*>(&ParseMenu),reinterpret_cast<void**>(&parse)},
        // ZOpenWindow resolves window objects (category 1) through this wrapper.
        {0x164720,{0x8B,0x44,0x24,0x04,0x6A},reinterpret_cast<void*>(&LookupWindow),reinterpret_cast<void**>(&lookup)}
    };
    for(const auto& hook:hooks)if(!MenuEntry(exe,hook.rva,hook.prologue))return false;
    constexpr unsigned char readEntry[]{0x6A,0xFF,0x68};
    if(!MenuEntry(exe,0x164A40,readEntry))return false;
    readMenus=reinterpret_cast<ReadMenus>(GameAddress::At(exe,0x164A40));
    executable=exe;report=log;
    unsigned created=0;
    for(const auto& h:hooks){
        const auto address=reinterpret_cast<void*>(GameAddress::At(exe,h.rva));
        if(MH_CreateHook(address,h.hook,h.original)!=MH_OK)break;
        ++created;
    }
    if(created==std::size(hooks)){
        bool queued=true;
        for(const auto& h:hooks)
            if(MH_QueueEnableHook(reinterpret_cast<void*>(GameAddress::At(exe,h.rva)))!=MH_OK){queued=false;break;}
        auto* checkbox=queued?QueueCheckboxFilter(exe):nullptr;
        if(queued&&MH_ApplyQueued()==MH_OK){
            if(!checkbox&&report)report("Native Options: checkbox input filter unavailable for this build.");
            return true;
        }
        if(checkbox)MH_RemoveHook(checkbox);
    }
    for(unsigned i=0;i<created;++i)MH_RemoveHook(reinterpret_cast<void*>(GameAddress::At(exe,hooks[i].rva)));
    return false;
}
}
