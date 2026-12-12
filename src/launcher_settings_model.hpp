#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <array>
#include <cwchar>
#include <iterator>
#include <map>
#include <string>
#include <vector>

// Category metadata keeps experimental gameplay changes separate from preferences.
namespace LauncherSettings {
struct Option {
    const wchar_t* section;const wchar_t* key;const wchar_t* label;
    const wchar_t* help;bool fallback;
    bool experimental=false;const wchar_t* file=L"mod.ini";const wchar_t* linkedKey=nullptr;
};
inline constexpr Option Options[]{
    {L"Features",L"AutoReload",L"Automatic reload",L"Reload an empty magazine automatically when reserve ammunition is available.",
     true},
    {L"Features",L"RecoverThrownBlades",L"Recover embedded blades",L"Allow grip pickup of recoverable blades embedded by a throw. Ordinary ground pickup is unchanged.",
     false},
    {L"Features",L"NativeMeleeFinishers",L"Melee attacks by trigger",L"Allow the original close-combat action from the trigger. This does not enable physical punches.",
     true},
    {L"Features",L"InventoryEquipAnimations",L"Weapon equip animations",L"Play original put-away/draw animations after choosing an inventory item.",
     false},
    {L"Features",L"PhysicalCrouch",L"Physical crouching",L"Crouch by lowering your headset. Disable to crouch only with B. Head movement stays tracked.",
     true},
    {L"Controls",L"SprintToggle",L"Toggle sprint",L"One left-stick click toggles sprint. Disable to sprint only while holding the click.",
     true},
    {L"UI",L"WristControlHints",L"Controller help",L"Show controller help when looking at a raised, turned palm.",
     true},
    {L"UI",L"ContextActionHints",L"Nearby action hints",L"Preview available nearby actions without holding X/Y.",
     true},
    {L"UI",L"ContextHints",L"Interaction labels",L"Show a contextual label beside the selected item, body or weapon.",
     true},
    {L"UI",L"PickupOutline",L"Pickup outline",L"Outline the item available to the free hand. Custom outline size and opacity are preserved.",
     false},
    {L"Interaction",L"PhysicalPunches",L"Punch knockouts",L"Empty hand + grip: head hits knock out; body hits deal small nonlethal damage and accumulate a knockout.",
     false,true,L"hands.ini",L"PunchKnockout"},
    {L"Interaction",L"PhysicalMelee",L"Physical melee weapons",L"Damage from physical swings with knives and blunt tools.",
     false,true,L"hands.ini"},
    {L"Interaction",L"PhysicalGunButt",L"Gun butt strikes",L"Physical firearm strikes: head hits knock out; body hits deal small nonlethal damage and accumulate a knockout.",
     false,true,L"hands.ini"},
    {L"Features",L"ThrownItemHits",L"Thrown object hits",L"Guns, mines, magazines and props: head hits knock out; body hits deal small nonlethal damage and accumulate a knockout. Blade throws retain native behavior.",
     false,true},
    {L"Controls",L"SnapTurn",L"Snap turn",L"Turn the shared VR view in fixed steps with the right stick. Set SnapTurnDegrees in hands.ini [Input]; release the stick to turn again. Restart the mod after changing this option.",
     false},
    {L"Features",L"ImmersiveReload",L"Physical reload",L"Enable experimental physical magazine, cartridge and weapon mechanism interactions. Support varies by weapon. Restart the mod after changing this option.",
     true},
    {L"Features",L"ShowCrosshair",L"Native crosshair",L"Show the equipped weapon's original aiming reticle in VR.",
     false},
    {L"Interaction",L"HostageGrab",L"Human shield grab",L"Grab nearby characters from behind with a VR controller. The setting applies during play.",
     true,true,L"hands.ini"},
};
using Values=std::array<bool,std::size(Options)>;
inline constexpr const wchar_t* Files[]{L"mod.ini",L"hands.ini"};
struct Snapshot {std::string bytes;std::wstring path;};
struct State {
    Values values{},originalValues{};
    std::array<Snapshot,std::size(Files)> files{};
    bool loaded=false;
};
namespace Detail {
inline bool Fail(std::wstring& error,const wchar_t* message){error=message;return false;}
struct Handle {
    HANDLE value=INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE h):value(h){}
    ~Handle(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;
    explicit operator bool()const{return value!=INVALID_HANDLE_VALUE;}
};
inline std::wstring Path(const std::wstring& folder,const wchar_t* name){
    if(folder.empty())return {};
    const auto file=folder+(folder.back()==L'\\'||folder.back()==L'/'?L"":L"\\")+name;
    wchar_t path[32768]{};const DWORD count=GetFullPathNameW(file.c_str(),32768,path,nullptr);
    return count&&count<32768?std::wstring(path,count):std::wstring{};
}
inline bool Read(HANDLE file,std::string& bytes,std::wstring& error){
    LARGE_INTEGER size{};
    if(!GetFileSizeEx(file,&size)||size.QuadPart<=0||size.QuadPart>4*1024*1024)
        return Fail(error,L"A settings INI is empty, too large, or cannot be read.");
    bytes.resize(static_cast<std::size_t>(size.QuadPart));DWORD count=0;
    if(!ReadFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&count,nullptr)||count!=bytes.size())
        return Fail(error,L"Could not read the whole settings INI. No settings were changed.");
    return true;
}
enum class Encoding {Utf8,Utf8Bom,Utf16LE};
struct Slot {std::size_t at=std::wstring::npos,length=0;};
struct Document {
    std::wstring text,eol=L"\r\n";Encoding encoding=Encoding::Utf8;Values values{};
    std::array<Slot,std::size(Options)> slots{};
    std::array<Slot,std::size(Options)> linkedSlots{};
    std::map<std::wstring,std::size_t> ends;
};
inline std::wstring Lower(std::wstring value){
    for(auto& c:value)if(c>=L'A'&&c<=L'Z')c+=L'a'-L'A';return value;
}
inline bool Space(wchar_t c){return c==L' '||c==L'\t';}
inline std::wstring Trim(const std::wstring& text){
    const auto first=text.find_first_not_of(L" \t"),last=text.find_last_not_of(L" \t");
    return first==std::wstring::npos?std::wstring{}:text.substr(first,last-first+1);
}
inline bool Decode(const std::string& bytes,Document& doc,std::wstring& error){
    if(bytes.size()>=2&&static_cast<unsigned char>(bytes[0])==0xff&&static_cast<unsigned char>(bytes[1])==0xfe){
        doc.encoding=Encoding::Utf16LE;
        if(bytes.size()%2)return Fail(error,L"mod.ini has incomplete UTF-16 text.");
        for(std::size_t i=2;i<bytes.size();i+=2)
            doc.text+=wchar_t(static_cast<unsigned char>(bytes[i])|(unsigned(static_cast<unsigned char>(bytes[i+1]))<<8));
        for(std::size_t i=0;i<doc.text.size();++i){
            const auto c=doc.text[i];
            if(c>=0xd800&&c<=0xdbff){
                if(++i==doc.text.size()||doc.text[i]<0xdc00||doc.text[i]>0xdfff)
                    return Fail(error,L"mod.ini contains invalid UTF-16 text.");
            }else if(c>=0xdc00&&c<=0xdfff)return Fail(error,L"mod.ini contains invalid UTF-16 text.");
        }
    }else{
        const bool bom=bytes.compare(0,3,"\xef\xbb\xbf")==0;doc.encoding=bom?Encoding::Utf8Bom:Encoding::Utf8;
        const auto offset=bom?3u:0u;const int size=static_cast<int>(bytes.size()-offset);
        const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data()+offset,size,nullptr,0);
        if(!count)return Fail(error,L"mod.ini must contain ASCII, UTF-8 or UTF-16 LE text.");
        doc.text.resize(static_cast<std::size_t>(count));
        if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data()+offset,size,doc.text.data(),count))
            return Fail(error,L"Could not decode mod.ini.");
    }
    for(auto c:doc.text)if(c==0||(c<32&&c!=L'\r'&&c!=L'\n'&&c!=L'\t'))
        return Fail(error,L"mod.ini contains binary data or invalid control characters.");
    const auto first=doc.text.find_first_of(L"\r\n");
    if(first!=std::wstring::npos)doc.eol=doc.text[first]==L'\r'&&first+1<doc.text.size()&&doc.text[first+1]==L'\n'?L"\r\n":doc.text.substr(first,1);
    return true;
}
inline bool Parse(const std::string& bytes,const wchar_t* file,Document& doc,std::wstring& error){
    if(!Decode(bytes,doc,error))return false;
    Values primary{},linked{};
    for(std::size_t i=0;i<std::size(Options);++i){primary[i]=Options[i].fallback;linked[i]=Options[i].linkedKey?true:Options[i].fallback;}
    std::wstring section;bool recognized=false,legacySeated=false,sawLegacySeated=false,legacyThrows=false;
    const auto managed=[&](const std::wstring& name){
        for(const auto& option:Options)if(!_wcsicmp(option.file,file)&&Lower(option.section)==name)return true;return false;
    };
    for(std::size_t begin=0;begin<doc.text.size();){
        auto end=doc.text.find_first_of(L"\r\n",begin);if(end==std::wstring::npos)end=doc.text.size();
        auto next=end;if(next<doc.text.size()){
            if(doc.text[next++]==L'\r'&&next<doc.text.size()&&doc.text[next]==L'\n')++next;
        }
        std::size_t first=begin;while(first<end&&Space(doc.text[first]))++first;
        if(first<end&&doc.text[first]!=L';'&&doc.text[first]!=L'#'){
            if(doc.text[first]==L'['){
                const auto close=doc.text.find(L']',first+1);
                if(close==std::wstring::npos||close>=end)return Fail(error,L"mod.ini has an incomplete section header.");
                auto rest=close+1;while(rest<end&&Space(doc.text[rest]))++rest;
                if(rest<end&&doc.text[rest]!=L';'&&doc.text[rest]!=L'#')return Fail(error,L"mod.ini has an invalid section header.");
                if(managed(section))doc.ends[section]=begin;
                section=Lower(Trim(doc.text.substr(first+1,close-first-1)));
                if(section.empty()||section.find(L'[')!=std::wstring::npos)return Fail(error,L"mod.ini has an invalid section name.");
                if(managed(section)){
                    if(doc.ends.count(section))return Fail(error,L"mod.ini repeats a settings section. Resolve the ambiguity before editing.");
                    recognized=true;doc.ends[section]=doc.text.size();
                }
            }else{
                const auto equals=doc.text.find(L'=',first);
                if(section.empty()||equals==std::wstring::npos||equals>=end||Trim(doc.text.substr(first,equals-first)).empty())
                    return Fail(error,L"mod.ini contains a line that is not a key=value setting.");
                const auto key=Lower(Trim(doc.text.substr(first,equals-first)));
                if(!_wcsicmp(file,L"mod.ini")&&section==L"features"&&(key==L"thrownitemdamage"||key==L"thrownitemknockout"))
                    legacyThrows|=std::wcstol(doc.text.c_str()+equals+1,nullptr,10)!=0;
                // Preserve old seated-only packages, but explicit PhysicalCrouch
                // now owns this preference and is never overridden by SeatedMode.
                if(!_wcsicmp(file,L"mod.ini")&&section==L"camera"&&key==L"seatedmode"&&!sawLegacySeated){
                    legacySeated=std::wcstol(doc.text.c_str()+equals+1,nullptr,10)!=0;sawLegacySeated=true;recognized=true;
                }
                for(std::size_t i=0;i<std::size(Options);++i)if(!_wcsicmp(Options[i].file,file)&&section==Lower(Options[i].section)&&
                    (key==Lower(Options[i].key)||(Options[i].linkedKey&&key==Lower(Options[i].linkedKey)))){
                    const bool secondary=key!=Lower(Options[i].key);auto& slot=secondary?doc.linkedSlots[i]:doc.slots[i];
                    if(slot.at!=std::wstring::npos)return Fail(error,L"mod.ini repeats a managed setting. Resolve the duplicate before editing.");
                    auto at=equals+1;while(at<end&&Space(doc.text[at]))++at;
                    auto last=at;bool negative=false;if(last<end&&(doc.text[last]==L'+'||doc.text[last]==L'-'))negative=doc.text[last++]==L'-';
                    const auto digits=last;unsigned long long value=0;
                    while(last<end&&doc.text[last]>=L'0'&&doc.text[last]<=L'9'){
                        value=value*10+unsigned(doc.text[last++]-L'0');
                        if(value>(negative?2147483648ull:2147483647ull))return Fail(error,L"mod.ini has an out-of-range setting value.");
                    }
                    auto tail=last;while(tail<end&&Space(doc.text[tail]))++tail;
                    if(last==digits||(tail<end&&doc.text[tail]!=L';'&&doc.text[tail]!=L'#'))
                        return Fail(error,L"mod.ini has an invalid numeric value for a managed setting.");
                    slot={at,last-at};(secondary?linked[i]:primary[i])=value!=0;
                }
            }
        }
        begin=next;
    }
    if(managed(section))doc.ends[section]=doc.text.size();
    for(std::size_t i=0;i<std::size(Options);++i){
        if(!_wcsicmp(file,L"mod.ini")&&!_wcsicmp(Options[i].key,L"PhysicalCrouch")&&doc.slots[i].at==std::wstring::npos)
            primary[i]=!legacySeated;
        if(!_wcsicmp(file,L"mod.ini")&&!_wcsicmp(Options[i].key,L"ThrownItemHits")&&doc.slots[i].at==std::wstring::npos)
            primary[i]=legacyThrows;
        doc.values[i]=primary[i]&&(!Options[i].linkedKey||linked[i]);
    }
    return recognized||Fail(error,L"A settings INI has no recognized mod settings sections.");
}
inline bool Encode(const Document& doc,std::string& bytes,std::wstring& error){
    if(doc.encoding==Encoding::Utf16LE){
        bytes="\xff\xfe";
        for(auto c:doc.text){bytes+=char(c&0xff);bytes+=char((unsigned(c)>>8)&0xff);}return true;
    }
    const int size=static_cast<int>(doc.text.size());
    const int count=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,doc.text.data(),size,nullptr,0,nullptr,nullptr);
    if(!count)return Fail(error,L"Could not encode the updated settings.");
    const std::size_t offset=doc.encoding==Encoding::Utf8Bom?3u:0u;
    bytes=offset?"\xef\xbb\xbf":"";bytes.resize(offset+static_cast<std::size_t>(count));
    return WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,doc.text.data(),size,bytes.data()+offset,count,nullptr,nullptr)!=0||
        Fail(error,L"Could not encode the updated settings.");
}
inline bool Patch(Document& doc,const wchar_t* file,const State& state,std::string& bytes,std::wstring& error){
    struct Edit {std::size_t at,length;std::wstring text;};std::vector<Edit> edits;
    std::map<std::size_t,std::wstring> insertions;std::map<std::wstring,std::wstring> newSections;
    for(std::size_t i=0;i<std::size(Options);++i)if(!_wcsicmp(Options[i].file,file)&&state.values[i]!=state.originalValues[i]){
        const auto& option=Options[i];const std::wstring digit=state.values[i]?L"1":L"0";
        const auto patchKey=[&](const wchar_t* key,const Slot& slot){
            if(slot.at!=std::wstring::npos){edits.push_back({slot.at,slot.length,digit});return;}
            const auto section=Lower(option.section);
            const auto actualLine=std::wstring(key)+L"="+digit+doc.eol;
            const auto end=doc.ends.find(section);
            if(end!=doc.ends.end())insertions[end->second]+=actualLine;
            else newSections[section]+=actualLine;
        };
        patchKey(option.key,doc.slots[i]);if(option.linkedKey)patchKey(option.linkedKey,doc.linkedSlots[i]);
    }
    for(const auto& section:newSections)insertions[doc.text.size()]+=L"["+section.first+L"]"+doc.eol+section.second;
    for(auto& insertion:insertions){
        if(insertion.first&&doc.text[insertion.first-1]!=L'\r'&&doc.text[insertion.first-1]!=L'\n')insertion.second=doc.eol+insertion.second;
        edits.push_back({insertion.first,0,insertion.second});
    }
    std::sort(edits.begin(),edits.end(),[](const auto& a,const auto& b){return a.at>b.at;});
    for(const auto& edit:edits)doc.text.replace(edit.at,edit.length,edit.text);
    return Encode(doc,bytes,error);
}
}
inline bool Load(const std::wstring& folder,State& state,std::wstring& error){
    error.clear();state=State{};State next;
    for(std::size_t n=0;n<std::size(Files);++n){
        const auto path=Detail::Path(folder,Files[n]);
        if(path.empty())return Detail::Fail(error,L"The mod settings folder is invalid.");
        Detail::Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!file){error=std::wstring(L"Could not open the existing ")+Files[n]+L". Select a complete installed mod package.";return false;}
        Detail::Document doc;std::string bytes;
        if(!Detail::Read(file.value,bytes,error)||!Detail::Parse(bytes,Files[n],doc,error)){error=std::wstring(Files[n])+L": "+error;return false;}
        for(std::size_t i=0;i<std::size(Options);++i)if(!_wcsicmp(Options[i].file,Files[n]))next.values[i]=doc.values[i];
        next.files[n]={std::move(bytes),path};
    }
    next.originalValues=next.values;next.loaded=true;state=std::move(next);return true;
}
// Save is optimistic: callers reload after success before another edit. A stale
// window cannot overwrite changes made by a second settings editor or updater.
inline bool Save(const std::wstring& folder,const State& state,std::wstring& error){
    error.clear();
    if(!state.loaded)return Detail::Fail(error,L"Load the settings from this mod folder before saving.");
    for(std::size_t n=0;n<std::size(Files);++n){
        const auto path=Detail::Path(folder,Files[n]);
        if(path.empty()||_wcsicmp(path.c_str(),state.files[n].path.c_str()))return Detail::Fail(error,L"Load the settings from this mod folder before saving.");
    }
    if(state.values==state.originalValues)return true;
    struct Change {std::wstring path,temp,backup;std::string updated;bool changed=false,replaced=false;};
    std::array<Change,std::size(Files)> changes{};
    struct OpenFiles {
        std::array<HANDLE,std::size(Files)> values{};
        OpenFiles(){values.fill(INVALID_HANDLE_VALUE);}
        ~OpenFiles(){for(auto h:values)if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
    } opened;
    // Compare both complete snapshots, and block in-place writers while staging.
    for(std::size_t n=0;n<std::size(Files);++n){
        auto& change=changes[n];change.path=state.files[n].path;
        opened.values[n]=CreateFileW(change.path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(opened.values[n]==INVALID_HANDLE_VALUE)return Detail::Fail(error,L"Could not open the settings for saving. Check permissions and close other editors.");
        std::string current;if(!Detail::Read(opened.values[n],current,error))return false;
        if(current!=state.files[n].bytes){error=std::wstring(Files[n])+L" changed after this window opened. Reload the settings before saving.";return false;}
        for(std::size_t i=0;i<std::size(Options);++i)if(!_wcsicmp(Options[i].file,Files[n])&&state.values[i]!=state.originalValues[i])change.changed=true;
        if(change.changed){Detail::Document doc;
            const DWORD attributes=GetFileAttributesW(change.path.c_str());
            if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_READONLY))
                return Detail::Fail(error,L"A settings INI is read-only or unavailable. No settings were changed.");
            if(!Detail::Parse(current,Files[n],doc,error)||!Detail::Patch(doc,Files[n],state,change.updated,error))return false;
        }
    }
    const auto cleanup=[&](){for(const auto& change:changes){if(!change.temp.empty())DeleteFileW(change.temp.c_str());if(!change.backup.empty())DeleteFileW(change.backup.c_str());}};
    // All output is durable before the first original is replaced. ReplaceFile
    // creates backups so a later failure can restore files already committed.
    for(std::size_t n=0;n<std::size(Files);++n)if(changes[n].changed){
        auto& change=changes[n];HANDLE output=INVALID_HANDLE_VALUE;
        for(unsigned attempt=0;attempt<32;++attempt){
            change.temp=change.path+L".settings-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(attempt)+L".tmp";
            output=CreateFileW(change.temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(output!=INVALID_HANDLE_VALUE||GetLastError()!=ERROR_FILE_EXISTS)break;
        }
        if(output==INVALID_HANDLE_VALUE){change.temp.clear();cleanup();return Detail::Fail(error,L"Could not create a temporary settings file beside the INIs.");}
        DWORD count=0;const bool written=WriteFile(output,change.updated.data(),static_cast<DWORD>(change.updated.size()),&count,nullptr)&&count==change.updated.size()&&FlushFileBuffers(output);
        const bool closed=CloseHandle(output)!=FALSE;
        if(!written||!closed){cleanup();return Detail::Fail(error,L"Could not write the new settings. The original INIs were preserved.");}
        change.backup=change.temp+L".bak";
    }
    for(std::size_t n=0;n<std::size(Files);++n)if(changes[n].changed){
        auto& change=changes[n];
        if(!ReplaceFileW(change.path.c_str(),change.temp.c_str(),change.backup.c_str(),0,nullptr,nullptr)){
            bool restored=true;
            for(auto& previous:changes)if(previous.replaced&&!ReplaceFileW(previous.path.c_str(),previous.backup.c_str(),nullptr,0,nullptr,nullptr)){
                restored=false;previous.backup.clear(); // Preserve the recovery copy for manual restoration.
            }
            cleanup();return Detail::Fail(error,restored?L"Could not replace a settings INI. The original settings were restored.":
                L"Saving failed and automatic restoration was incomplete. A .tmp.bak recovery copy remains beside the INIs.");
        }
        change.replaced=true;
        // This handle now names the backup. Release it before a later rollback
        // needs to open that backup as the replacement file with write access.
        CloseHandle(opened.values[n]);opened.values[n]=INVALID_HANDLE_VALUE;
    }
    cleanup();
    return true;
}
}
