#pragma once
#include "launcher_settings_model.hpp"
#include "installed_launch_plan.hpp"
#include "profile.hpp"
#include "renderer_identity.hpp"

namespace LauncherConnection {
enum class Mode {Auto,Meta,VDXR,SteamVR,OpenXR};
using RuntimeLocator=std::wstring(*)(Mode);
inline const wchar_t* Name(Mode mode){
    switch(mode){case Mode::Auto:return L"Auto";case Mode::Meta:return L"Meta";case Mode::VDXR:return L"VDXR";
        case Mode::SteamVR:return L"SteamVR";case Mode::OpenXR:return L"OpenXR";}return L"Invalid";
}
struct Snapshot {std::wstring path;std::string bytes;bool exists=false;};
struct Settings {
    std::wstring game;Mode mode=Mode::Auto;std::wstring runtimeJson;
    std::wstring originalGame,originalRuntimeJson;Mode originalMode=Mode::Auto;
    RendererIdentity::Kind renderer=RendererIdentity::Kind::Original,originalRenderer=RendererIdentity::Kind::Original;
    std::array<Snapshot,2> snapshots{};bool loaded=false;
};
struct GameStatus {
    enum class Kind {Missing,Unreadable,Unsupported,Supported};
    Kind kind=Kind::Missing;std::wstring game,sha256,profile,message;bool supported=false;
};
namespace Detail {
inline bool Fail(std::wstring& error,const wchar_t* text){error=text;return false;}
inline bool Regular(const std::wstring& path){const DWORD a=GetFileAttributesW(path.c_str());return a!=INVALID_FILE_ATTRIBUTES&&!(a&FILE_ATTRIBUTE_DIRECTORY);}
inline std::wstring Full(const std::wstring& path){
    wchar_t result[32768]{};const DWORD n=GetFullPathNameW(path.c_str(),32768,result,nullptr);return n&&n<32768?std::wstring(result,n):std::wstring{};
}
inline std::wstring Join(std::wstring folder,const std::wstring& name){if(!folder.empty()&&folder.back()!=L'\\'&&folder.back()!=L'/')folder+=L'\\';return folder+name;}
inline std::wstring Parent(const std::wstring& path){const auto slash=path.find_last_of(L"\\/");return slash==std::wstring::npos?L"":path.substr(0,slash+1);}
inline bool Read(const std::wstring& path,std::string& bytes,std::wstring& error){
    LauncherSettings::Detail::Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    return (file&&LauncherSettings::Detail::Read(file.value,bytes,error))||Fail(error,L"Could not read the selected settings/runtime file.");
}
inline std::wstring Wide(const char* text){std::wstring result;for(;text&&*text;++text)result+=wchar_t(static_cast<unsigned char>(*text));return result;}
inline Mode ParseMode(const std::wstring& text,bool& valid){
    for(auto mode:{Mode::Auto,Mode::Meta,Mode::VDXR,Mode::SteamVR,Mode::OpenXR})if(!_wcsicmp(text.c_str(),Name(mode))){valid=true;return mode;}
    valid=false;return Mode::Auto;
}
struct Key {const wchar_t* section;const wchar_t* name;};
inline constexpr Key LauncherKeys[]{{L"Game",L"Exe"},{L"Launcher",L"Connection"},{L"Launcher",L"Renderer"}};
inline constexpr Key VRKeys[]{{L"VR",L"Backend"},{L"VR",L"OpenXRRuntimeJson"},{nullptr,nullptr}};
struct Ini {
    LauncherSettings::Detail::Document document;
    std::array<std::wstring,3> values{};std::array<bool,3> found{};
    std::array<LauncherSettings::Detail::Slot,3> slots{};
    std::map<std::wstring,std::size_t> ends;
};
inline bool ParseIni(const std::string& bytes,const Key (&keys)[3],Ini& ini,std::wstring& error){
    if(!LauncherSettings::Detail::Decode(bytes,ini.document,error))return false;
    const auto& text=ini.document.text;std::wstring section;
    const auto lower=LauncherSettings::Detail::Lower;
    const auto trim=LauncherSettings::Detail::Trim;
    const auto managed=[&](const std::wstring& name){for(const auto& key:keys)if(key.section&&lower(key.section)==name)return true;return false;};
    bool anySection=false;
    for(std::size_t begin=0;begin<text.size();){
        auto end=text.find_first_of(L"\r\n",begin);if(end==std::wstring::npos)end=text.size();auto next=end;
        if(next<text.size()&&text[next++]==L'\r'&&next<text.size()&&text[next]==L'\n')++next;
        auto first=begin;while(first<end&&LauncherSettings::Detail::Space(text[first]))++first;
        if(first<end&&text[first]!=L';'&&text[first]!=L'#'){
            if(text[first]==L'['){
                const auto close=text.find(L']',first+1);if(close==std::wstring::npos||close>=end)return Fail(error,L"A connection INI has an incomplete section.");
                auto rest=close+1;while(rest<end&&LauncherSettings::Detail::Space(text[rest]))++rest;
                if(rest<end&&text[rest]!=L';'&&text[rest]!=L'#')return Fail(error,L"A connection INI has an invalid section.");
                if(managed(section))ini.ends[section]=begin;
                section=lower(trim(text.substr(first+1,close-first-1)));anySection=true;
                if(section.empty()||section.find(L'[')!=std::wstring::npos)return Fail(error,L"A connection INI has an invalid section name.");
                if(managed(section)){
                    if(ini.ends.count(section))return Fail(error,L"A connection INI repeats a managed section.");
                    ini.ends[section]=text.size();
                }
            }else{
                const auto equals=text.find(L'=',first);if(section.empty()||equals==std::wstring::npos||equals>=end)return Fail(error,L"A connection INI has an invalid key=value line.");
                const auto name=lower(trim(text.substr(first,equals-first)));if(name.empty())return Fail(error,L"A connection INI has an empty key.");
                for(std::size_t i=0;i<3;++i)if(keys[i].section&&section==lower(keys[i].section)&&name==lower(keys[i].name)){
                    if(ini.found[i])return Fail(error,L"A connection INI repeats a managed key.");
                    auto at=equals+1;while(at<end&&LauncherSettings::Detail::Space(text[at]))++at;
                    auto last=end;while(last>at&&LauncherSettings::Detail::Space(text[last-1]))--last;
                    ini.found[i]=true;ini.slots[i]={at,last-at};ini.values[i]=text.substr(at,last-at);
                }
            }
        }
        begin=next;
    }
    if(managed(section))ini.ends[section]=text.size();
    return anySection||Fail(error,L"A connection INI has no sections.");
}
inline bool PatchIni(Ini& ini,const Key (&keys)[3],const std::array<std::wstring,3>& values,std::string& bytes,std::wstring& error){
    struct Edit {std::size_t at,length;std::wstring value;};std::vector<Edit> edits;
    std::map<std::size_t,std::wstring> additions;std::map<std::wstring,std::wstring> sections;
    for(std::size_t i=0;i<3;++i)if(keys[i].section&&(!ini.found[i]||ini.values[i]!=values[i])){
        // Existing packages default to their previous renderer without adding
        // a new preference while saving an unrelated connection change.
        if(!ini.found[i]&&!_wcsicmp(keys[i].name,L"Renderer")&&values[i]==L"Original")continue;
        if(ini.found[i])edits.push_back({ini.slots[i].at,ini.slots[i].length,values[i]});
        else{
            const auto section=LauncherSettings::Detail::Lower(keys[i].section);const auto line=std::wstring(keys[i].name)+L"="+values[i]+ini.document.eol;
            const auto at=ini.ends.find(section);if(at!=ini.ends.end())additions[at->second]+=line;else sections[section]+=line;
        }
    }
    for(const auto& section:sections)additions[ini.document.text.size()]+=L"["+section.first+L"]"+ini.document.eol+section.second;
    for(auto& insertion:additions){if(insertion.first&&ini.document.text[insertion.first-1]!=L'\r'&&ini.document.text[insertion.first-1]!=L'\n')insertion.second=ini.document.eol+insertion.second;
        edits.push_back({insertion.first,0,insertion.second});}
    std::sort(edits.begin(),edits.end(),[](const auto& a,const auto& b){return a.at>b.at;});
    for(const auto& edit:edits)ini.document.text.replace(edit.at,edit.length,edit.value);
    return LauncherSettings::Detail::Encode(ini.document,bytes,error);
}
// Small bounded JSON reader: validate the whole document and select exactly
// runtime.library_path. No runtime library is loaded during inspection.
struct Json {
    const std::wstring& text;std::size_t at=0;std::wstring library;bool runtimeSeen=false,librarySeen=false;
    explicit Json(const std::wstring& value):text(value){}
    void Space(){while(at<text.size()&&(text[at]==L' '||text[at]==L'\t'||text[at]==L'\r'||text[at]==L'\n'))++at;}
    bool String(std::wstring& out){
        if(at==text.size()||text[at++]!=L'"')return false;
        while(at<text.size()){
            wchar_t c=text[at++];if(c==L'"')return true;if(c<32)return false;
            if(c==L'\\'){
                if(at==text.size())return false;c=text[at++];
                if(c==L'u'){
                    unsigned value=0;for(unsigned i=0;i<4;++i){if(at==text.size())return false;const auto h=text[at++];
                        const unsigned digit=h>=L'0'&&h<=L'9'?unsigned(h-L'0'):h>=L'a'&&h<=L'f'?unsigned(h-L'a'+10):h>=L'A'&&h<=L'F'?unsigned(h-L'A'+10):16;
                        if(digit==16)return false;value=value*16+digit;}c=wchar_t(value);
                }else if(c==L'b')c=L'\b';else if(c==L'f')c=L'\f';else if(c==L'n')c=L'\n';else if(c==L'r')c=L'\r';else if(c==L't')c=L'\t';
                else if(c!=L'"'&&c!=L'\\'&&c!=L'/')return false;
            }
            out+=c;
        }return false;
    }
    bool Value(unsigned depth,const std::wstring& context=L""){
        if(depth>32)return false;Space();if(at==text.size())return false;
        if(text[at]==L'{'){
            ++at;Space();if(at<text.size()&&text[at]==L'}'){++at;return true;}
            for(;;){std::wstring key;Space();if(!String(key))return false;Space();if(at==text.size()||text[at++]!=L':')return false;Space();
                if(context==L"root"&&key==L"runtime"){
                    if(runtimeSeen||at==text.size()||text[at]!=L'{')return false;runtimeSeen=true;if(!Value(depth+1,L"runtime"))return false;
                }else if(context==L"runtime"&&key==L"library_path"){
                    if(librarySeen||!String(library))return false;librarySeen=true;
                }else if(!Value(depth+1))return false;
                Space();if(at==text.size())return false;const auto c=text[at++];if(c==L'}')return true;if(c!=L',')return false;
            }
        }
        if(text[at]==L'['){++at;Space();if(at<text.size()&&text[at]==L']'){++at;return true;}for(;;){if(!Value(depth+1))return false;Space();if(at==text.size())return false;const auto c=text[at++];if(c==L']')return true;if(c!=L',')return false;}}
        if(text[at]==L'"'){std::wstring ignored;return String(ignored);}
        for(const auto* literal:{L"true",L"false",L"null"}){const auto count=std::wcslen(literal);if(text.compare(at,count,literal)==0){at+=count;return true;}}
        if(text[at]==L'-')++at;if(at==text.size())return false;
        if(text[at]==L'0')++at;else{if(text[at]<L'1'||text[at]>L'9')return false;while(at<text.size()&&text[at]>=L'0'&&text[at]<=L'9')++at;}
        if(at<text.size()&&text[at]==L'.'){++at;const auto start=at;while(at<text.size()&&text[at]>=L'0'&&text[at]<=L'9')++at;if(start==at)return false;}
        if(at<text.size()&&(text[at]==L'e'||text[at]==L'E')){++at;if(at<text.size()&&(text[at]==L'+'||text[at]==L'-'))++at;const auto start=at;while(at<text.size()&&text[at]>=L'0'&&text[at]<=L'9')++at;if(start==at)return false;}
        return true;
    }
    bool Parse(){Space();if(at==text.size()||text[at]!=L'{'||!Value(0,L"root"))return false;Space();return at==text.size()&&runtimeSeen&&librarySeen&&!library.empty();}
};
inline std::wstring Environment(const wchar_t* name){wchar_t value[32768]{};const DWORD n=GetEnvironmentVariableW(name,value,32768);return n&&n<32768?std::wstring(value,n):std::wstring{};}
inline std::wstring Registry(HKEY root,const wchar_t* key,const wchar_t* name,REGSAM view=0){
    HKEY opened=nullptr;if(RegOpenKeyExW(root,key,0,KEY_QUERY_VALUE|view,&opened)!=ERROR_SUCCESS)return {};
    wchar_t value[32768]{};DWORD bytes=sizeof(value);const auto status=RegGetValueW(opened,nullptr,name,RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,nullptr,value,&bytes);RegCloseKey(opened);
    return status==ERROR_SUCCESS?std::wstring(value):std::wstring{};
}
}
inline bool NormalizeGame(const std::wstring& input,std::wstring& game,std::wstring& error){
    error.clear();game.clear();auto path=InstalledLaunch::Trim(input);
    if(!InstalledLaunch::AbsolutePath(path))return Detail::Fail(error,L"Enter an absolute game folder or unquoted HitmanBloodMoney.exe path.");
    const auto attributes=GetFileAttributesW(path.c_str());if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY))path=Detail::Join(path,L"HitmanBloodMoney.exe");
    path=Detail::Full(path);
    if(!InstalledLaunch::GamePath(path)||!Detail::Regular(path))return Detail::Fail(error,L"HitmanBloodMoney.exe was not found at the selected path.");
    game=path;return true;
}
inline GameStatus InspectDigest(const char* digest){
    GameStatus status;status.kind=GameStatus::Kind::Unsupported;status.sha256=Detail::Wide(digest);
    if(const auto* profile=GameProfile::IdentifyDigest(digest)){status.kind=GameStatus::Kind::Supported;status.supported=true;status.profile=Detail::Wide(profile->name);
        status.message=L"Supported game version: "+status.profile+L"\r\nSHA-256: "+status.sha256;}
    else status.message=L"Unsupported game executable. Launching remains blocked.\r\nSHA-256: "+status.sha256;
    return status;
}
inline GameStatus InspectGame(const std::wstring& input){
    GameStatus status;std::wstring error,game;
    if(!NormalizeGame(input,game,error)){status.message=error;return status;}
    char hash[65]{};
    if(!HashFile(game.c_str(),hash)){status.kind=GameStatus::Kind::Unreadable;status.game=game;status.message=L"Cannot read the game executable to verify its version.";return status;}
    status=InspectDigest(hash);status.game=game;return status;
}
inline bool ValidateRuntime(const std::wstring& requested,std::wstring& error){
    error.clear();if(!InstalledLaunch::AbsolutePath(requested)||requested.size()<5||_wcsicmp(requested.substr(requested.size()-5).c_str(),L".json"))
        return Detail::Fail(error,L"Choose an absolute path to an OpenXR runtime JSON manifest.");
    std::string bytes;if(!Detail::Read(requested,bytes,error))return false;
    LauncherSettings::Detail::Document document;if(!LauncherSettings::Detail::Decode(bytes,document,error))return false;
    Detail::Json json{document.text};if(!json.Parse())return Detail::Fail(error,L"The manifest must contain valid JSON with runtime.library_path.");
    auto library=json.library;for(auto c:library)if(c<32||c==L'"'||c==L'%'||c==L'*'||c==L'?'||c==L'|')return Detail::Fail(error,L"The runtime library path is invalid.");
    if(!InstalledLaunch::AbsolutePath(library))library=Detail::Join(Detail::Parent(requested),library);library=Detail::Full(library);
    LauncherSettings::Detail::Handle file(CreateFileW(library.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(!file)return Detail::Fail(error,L"The runtime library named by the manifest is missing or unreadable.");
    IMAGE_DOS_HEADER dos{};DWORD read=0;if(!ReadFile(file.value,&dos,sizeof(dos),&read,nullptr)||read!=sizeof(dos)||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<64||dos.e_lfanew>4*1024*1024)
        return Detail::Fail(error,L"The selected runtime library is not a valid Windows PE library.");
    LARGE_INTEGER offset{};offset.QuadPart=dos.e_lfanew;IMAGE_NT_HEADERS64 nt{};
    if(!SetFilePointerEx(file.value,offset,nullptr,FILE_BEGIN)||!ReadFile(file.value,&nt,sizeof(nt),&read,nullptr)||read!=sizeof(nt)||
       nt.Signature!=IMAGE_NT_SIGNATURE||nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||nt.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC)
        return Detail::Fail(error,L"The VR host requires a 64-bit x64 OpenXR runtime. Choose its 64-bit manifest.");
    return true;
}
inline std::wstring DiscoverRuntime(Mode mode){
    std::vector<std::wstring> candidates;
    const auto active=Detail::Registry(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Khronos\\OpenXR\\1",L"ActiveRuntime",KEY_WOW64_64KEY);
    const auto lower=LauncherSettings::Detail::Lower;
    if(!active.empty()&&(mode==Mode::OpenXR||(mode==Mode::VDXR&&lower(active).find(L"virtualdesktop")!=std::wstring::npos)||(mode==Mode::SteamVR&&lower(active).find(L"steamvr")!=std::wstring::npos)))candidates.push_back(active);
    if(mode==Mode::VDXR)for(const auto* variable:{L"ProgramW6432",L"ProgramFiles",L"ProgramFiles(x86)"}){
        const auto base=Detail::Environment(variable);if(!base.empty())candidates.push_back(Detail::Join(base,L"Virtual Desktop Streamer\\OpenXR\\virtualdesktop-openxr.json"));
    }
    if(mode==Mode::SteamVR){
        std::vector<std::wstring> roots;
        for(auto root:{Detail::Registry(HKEY_CURRENT_USER,L"SOFTWARE\\Valve\\Steam",L"SteamPath"),Detail::Registry(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Valve\\Steam",L"InstallPath",KEY_WOW64_32KEY),Detail::Join(Detail::Environment(L"ProgramFiles(x86)"),L"Steam")})if(!root.empty())roots.push_back(root);
        const auto initial=roots;
        for(const auto& root:initial){
            std::string bytes;std::wstring error;if(!Detail::Read(Detail::Join(root,L"steamapps\\libraryfolders.vdf"),bytes,error))continue;
            LauncherSettings::Detail::Document document;if(!LauncherSettings::Detail::Decode(bytes,document,error))continue;
            const auto& text=document.text;std::size_t at=0;
            while((at=text.find(L"\"path\"",at))!=std::wstring::npos){at+=6;while(at<text.size()&&(text[at]==L' '||text[at]==L'\t'||text[at]==L'\r'||text[at]==L'\n'))++at;
                Detail::Json token{text};token.at=at;std::wstring library;if(token.String(library)&&InstalledLaunch::AbsolutePath(library))roots.push_back(library);at=token.at>at?token.at:at+1;
            }
        }
        for(const auto& root:roots)candidates.push_back(Detail::Join(root,L"steamapps\\common\\SteamVR\\steamxr_win64.json"));
    }
    if(mode==Mode::OpenXR){const auto env=Detail::Environment(L"XR_RUNTIME_JSON");if(!env.empty())candidates.insert(candidates.begin(),env);}
    for(const auto& candidate:candidates){std::wstring error;if(ValidateRuntime(candidate,error))return Detail::Full(candidate);}return {};
}
inline bool Load(const std::wstring& folder,Settings& settings,std::wstring& error){
    error.clear();settings=Settings{};Settings next;
    const std::array<const wchar_t*,2> names{{L"launcher.ini",L"vr.ini"}};std::array<Detail::Ini,2> parsed;
    for(std::size_t n=0;n<2;++n){
        auto& snapshot=next.snapshots[n];snapshot.path=Detail::Full(Detail::Join(folder,names[n]));if(snapshot.path.empty())return Detail::Fail(error,L"The mod folder is invalid.");
        const auto attributes=GetFileAttributesW(snapshot.path.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES&&GetLastError()==ERROR_FILE_NOT_FOUND&&n==0)continue;
        if(!Detail::Read(snapshot.path,snapshot.bytes,error))return false;snapshot.exists=true;
        if(!Detail::ParseIni(snapshot.bytes,n==0?Detail::LauncherKeys:Detail::VRKeys,parsed[n],error))return false;
    }
    if(parsed[0].found[0])next.game=parsed[0].values[0];
    else for(const auto& candidate:{Detail::Join(folder,L"HitmanBloodMoney.exe"),Detail::Join(folder,L"..\\HitmanBloodMoney.exe")})if(Detail::Regular(candidate)){next.game=Detail::Full(candidate);break;}
    next.runtimeJson=parsed[1].values[1];bool valid=true;
    if(parsed[1].found[0]&&_wcsicmp(parsed[1].values[0].c_str(),L"Auto")&&_wcsicmp(parsed[1].values[0].c_str(),L"Meta")&&_wcsicmp(parsed[1].values[0].c_str(),L"OpenXR"))
        return Detail::Fail(error,L"An unknown VR backend is configured. Correct vr.ini before editing.");
    if(parsed[0].found[1])next.mode=Detail::ParseMode(parsed[0].values[1],valid);
    else if(parsed[1].found[0]){
        if(!_wcsicmp(parsed[1].values[0].c_str(),L"Meta"))next.mode=Mode::Meta;
        else if(!_wcsicmp(parsed[1].values[0].c_str(),L"OpenXR"))next.mode=Mode::OpenXR;
        else valid=!_wcsicmp(parsed[1].values[0].c_str(),L"Auto");
    }
    if(!valid)return Detail::Fail(error,L"An unknown connection/backend is configured. Correct the INI before editing.");
    if(parsed[0].found[2]){
        next.renderer=RendererIdentity::Parse(parsed[0].values[2].c_str());
        if(next.renderer==RendererIdentity::Kind::Unknown)return Detail::Fail(error,L"Unknown game renderer. Select a renderer in Blood Money VR settings.");
    }
    next.originalRenderer=next.renderer;next.originalGame=next.game;next.originalMode=next.mode;next.originalRuntimeJson=next.runtimeJson;next.loaded=true;settings=std::move(next);return true;
}
inline bool UnchangedOnDisk(const std::wstring& folder,const Settings& settings,std::wstring& error){
    error.clear();if(!settings.loaded)return Detail::Fail(error,L"Load connection settings before saving.");
    const std::array<const wchar_t*,2> names{{L"launcher.ini",L"vr.ini"}};
    for(std::size_t n=0;n<2;++n){
        const auto& snapshot=settings.snapshots[n];const auto path=Detail::Full(Detail::Join(folder,names[n]));
        if(path.empty()||_wcsicmp(path.c_str(),snapshot.path.c_str()))return Detail::Fail(error,L"Connection settings were loaded from a different mod package.");
        const bool exists=GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES;
        if(exists!=snapshot.exists)return Detail::Fail(error,L"Connection INIs changed after this window opened. Reload before saving.");
        if(exists){std::string bytes;if(!Detail::Read(path,bytes,error))return false;if(bytes!=snapshot.bytes)return Detail::Fail(error,L"Connection INIs changed after this window opened. Reload before saving.");}
    }return true;
}
inline bool Save(const std::wstring& folder,const Settings& settings,std::wstring& error,RuntimeLocator locate=DiscoverRuntime){
    error.clear();if(!UnchangedOnDisk(folder,settings,error))return false;
    const bool unchanged=settings.game==settings.originalGame&&settings.mode==settings.originalMode&&settings.runtimeJson==settings.originalRuntimeJson;
    bool preserveConnection=false;
    if(unchanged&&(settings.mode==Mode::Auto||settings.mode==Mode::Meta||(settings.mode==Mode::OpenXR&&settings.runtimeJson.empty()))){
        Detail::Ini current;if(!Detail::ParseIni(settings.snapshots[1].bytes,Detail::VRKeys,current,error))return false;
        const auto backend=current.found[0]?current.values[0]:L"Auto";
        const auto expected=settings.mode==Mode::Meta?L"Meta":settings.mode==Mode::Auto?L"Auto":L"OpenXR";
        // An absent runtime key deliberately preserves XR_RUNTIME_JSON from
        // the launch environment. Do not replace it with an explicit empty
        // key merely because normal startup rechecks a consistent connection.
        preserveConnection=!_wcsicmp(backend.c_str(),expected);
        if(preserveConnection&&settings.renderer==settings.originalRenderer)return true;
    }
    // A setup update can retain launcher.ini while restoring vr.ini defaults.
    // Reconcile the saved mode even when no editor fields have changed; the
    // staged byte comparison below keeps a consistent configuration untouched.
    std::wstring game;if(!NormalizeGame(settings.game,game,error))return false;
    auto runtime=settings.runtimeJson;
    if(settings.mode==Mode::Auto||settings.mode==Mode::Meta)runtime.clear();
    else if(settings.mode==Mode::VDXR||settings.mode==Mode::SteamVR){if(runtime.empty()&&locate)runtime=locate(settings.mode);if(runtime.empty())return Detail::Fail(error,L"The selected OpenXR runtime was not found. Install its PC software or choose its 64-bit JSON manifest.");}
    if(settings.mode!=Mode::Auto&&settings.mode!=Mode::Meta&&settings.mode!=Mode::VDXR&&settings.mode!=Mode::SteamVR&&settings.mode!=Mode::OpenXR)return Detail::Fail(error,L"The selected connection mode is invalid.");
    if(!runtime.empty()&&!ValidateRuntime(runtime,error))return false;
    if(settings.renderer==RendererIdentity::Kind::Unknown)return Detail::Fail(error,L"The selected game renderer is invalid.");
    const std::array<std::array<std::wstring,3>,2> values{{{{game,Name(settings.mode),RendererIdentity::Name(settings.renderer)}},{{settings.mode==Mode::Meta?L"Meta":settings.mode==Mode::Auto?L"Auto":L"OpenXR",runtime,L""}}}};
    struct Change {std::wstring path,temp,backup;std::string bytes;bool exists=false,changed=false,replaced=false;};std::array<Change,2> changes;
    struct Handles {std::array<HANDLE,2> files{{INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE}};~Handles(){for(auto f:files)if(f!=INVALID_HANDLE_VALUE)CloseHandle(f);}} handles;
    for(std::size_t n=0;n<2;++n){
        const auto& snapshot=settings.snapshots[n];auto& change=changes[n];change.path=snapshot.path;change.exists=snapshot.exists;Detail::Ini ini;
        if(snapshot.exists){
            handles.files[n]=CreateFileW(snapshot.path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(handles.files[n]==INVALID_HANDLE_VALUE)return Detail::Fail(error,L"Could not lock the connection INI for saving.");
            std::string current;if(!LauncherSettings::Detail::Read(handles.files[n],current,error))return false;
            if(current!=snapshot.bytes)return Detail::Fail(error,L"The connection INIs changed before saving. Reload the settings.");
            if(!Detail::ParseIni(current,n==0?Detail::LauncherKeys:Detail::VRKeys,ini,error))return false;
        }
        if(n==1&&preserveConnection)change.bytes=snapshot.bytes;
        else if(!Detail::PatchIni(ini,n==0?Detail::LauncherKeys:Detail::VRKeys,values[n],change.bytes,error))return false;
        change.changed=!snapshot.exists||change.bytes!=snapshot.bytes;
        if(change.changed&&snapshot.exists&&(GetFileAttributesW(change.path.c_str())&FILE_ATTRIBUTE_READONLY))return Detail::Fail(error,L"A connection INI is read-only. No settings were changed.");
    }
    const auto cleanup=[&](){for(const auto& change:changes){if(!change.temp.empty())DeleteFileW(change.temp.c_str());if(!change.backup.empty())DeleteFileW(change.backup.c_str());}};
    for(auto& change:changes)if(change.changed){
        HANDLE file=INVALID_HANDLE_VALUE;
        for(unsigned attempt=0;attempt<32;++attempt){change.temp=change.path+L".connection-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(attempt)+L".tmp";
            file=CreateFileW(change.temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(file!=INVALID_HANDLE_VALUE||GetLastError()!=ERROR_FILE_EXISTS)break;}
        if(file==INVALID_HANDLE_VALUE){change.temp.clear();cleanup();return Detail::Fail(error,L"Could not stage connection settings beside the INIs.");}
        DWORD written=0;const bool ok=WriteFile(file,change.bytes.data(),static_cast<DWORD>(change.bytes.size()),&written,nullptr)&&written==change.bytes.size()&&FlushFileBuffers(file);const bool closed=CloseHandle(file)!=FALSE;
        if(!ok||!closed){cleanup();return Detail::Fail(error,L"Could not write staged connection settings. Originals were preserved.");}if(change.exists)change.backup=change.temp+L".bak";
    }
    for(std::size_t n=0;n<2;++n){auto& change=changes[n];if(!change.changed)continue;
        const bool replaced=change.exists?ReplaceFileW(change.path.c_str(),change.temp.c_str(),change.backup.c_str(),0,nullptr,nullptr)!=FALSE:MoveFileExW(change.temp.c_str(),change.path.c_str(),MOVEFILE_WRITE_THROUGH)!=FALSE;
        if(!replaced){bool restored=true;for(auto& previous:changes)if(previous.replaced){
                const bool ok=previous.exists?ReplaceFileW(previous.path.c_str(),previous.backup.c_str(),nullptr,0,nullptr,nullptr)!=FALSE:DeleteFileW(previous.path.c_str())!=FALSE;
                if(!ok){restored=false;previous.backup.clear();}}
            cleanup();return Detail::Fail(error,restored?L"Could not save the connection INIs. Original settings were restored.":L"Saving failed; a .tmp.bak recovery copy remains beside the connection INIs.");}
        change.replaced=true;if(handles.files[n]!=INVALID_HANDLE_VALUE){CloseHandle(handles.files[n]);handles.files[n]=INVALID_HANDLE_VALUE;}
    }
    cleanup();return true;
}
}
