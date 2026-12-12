#include "launcher_settings_model.hpp"
#include "vr_modifiers.hpp"
#include "mod_features.hpp"
#include "../interaction/src/physical_melee_settings.hpp"
#include <cassert>
#include <cstdio>
#include <filesystem>

namespace {
std::wstring folder,path,handsPath;
const std::string handsOriginal="; retained hand preferences\r\n[Interaction]\r\nPhysicalPunches=0\r\nPunchKnockout=0\r\nPhysicalMelee=0\r\nPhysicalGunButt=0\r\nCustomPhysics=2.5\r\n";
void Write(const std::wstring& file,const std::string& bytes){
    const auto handle=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);assert(handle!=INVALID_HANDLE_VALUE);
    DWORD count=0;assert(WriteFile(handle,bytes.data(),static_cast<DWORD>(bytes.size()),&count,nullptr)&&count==bytes.size());assert(CloseHandle(handle));
}
std::string Read(const std::wstring& file){
    const auto handle=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);assert(handle!=INVALID_HANDLE_VALUE);
    std::string bytes;std::wstring error;assert(LauncherSettings::Detail::Read(handle,bytes,error));assert(CloseHandle(handle));return bytes;
}
FILETIME Written(){WIN32_FILE_ATTRIBUTE_DATA data{};assert(GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data));return data.ftLastWriteTime;}
std::string Utf16(const std::wstring& text){std::string result="\xff\xfe";for(auto c:text){result+=char(c&255);result+=char((unsigned(c)>>8)&255);}return result;}
void FreshDefaults(const std::filesystem::path& modFolder,const std::filesystem::path& handsIni,bool pickupOutline){
    using namespace LauncherSettings;Detail::Document mod,hands;std::wstring error;
    assert(Detail::Parse(Read((modFolder/L"mod.ini").wstring()),L"mod.ini",mod,error));
    assert(Detail::Parse(Read(handsIni.wstring()),L"hands.ini",hands,error));
    for(std::size_t i=0;i<std::size(Options);++i){
        const auto& document=_wcsicmp(Options[i].file,L"hands.ini")==0?hands:mod;
        // Snap turning is opt-in and old release profiles predate its UI field.
        if(!_wcsicmp(Options[i].key,L"SnapTurn")){assert(!document.values[i]);continue;}
        const bool offByDefault=i==VRModifiers::PhysicalCrouch||i==VRModifiers::InventoryEquipAnimations||
            i==VRModifiers::NativeCrosshair||
            (i==VRModifiers::PickupOutline&&!pickupOutline);
        assert(document.slots[i].at!=std::wstring::npos);
        assert(document.values[i]==!offByDefault);
        if(Options[i].linkedKey)assert(document.linkedSlots[i].at!=std::wstring::npos);
    }
    const auto features=ModFeatures::Load(modFolder.wstring().c_str());
    const auto strikes=PhysicalMeleeSettings::Load(handsIni.wstring().c_str());
    assert(!features.physicalCrouch&&features.immersiveReload&&features.crouch);
    assert(features.autoReload&&features.recoverThrownBlades&&!features.inventoryEquipAnimations&&features.thrownItemHits);
    assert(strikes.weapons&&strikes.punches&&strikes.gunButt);
}
void RoundTrip(const std::string& before,const std::string& after){
    using namespace LauncherSettings;Write(path,before);Write(handsPath,handsOriginal);State state;std::wstring error;assert(Load(folder,state,error)&&error.empty());
    assert(!state.values[0]&&state.values[3]); // Package overrides must win over compiled fallbacks.
    const auto timestamp=Written();assert(Save(folder,state,error)&&Read(path)==before);const auto unchanged=Written();assert(CompareFileTime(&timestamp,&unchanged)==0);
    state.values[0]=true;assert(Save(folder,state,error)&&Read(path)==after&&Read(handsPath)==handsOriginal);
    State reloaded;assert(Load(folder,reloaded,error)&&reloaded.values[0]&&reloaded.values[3]);
    // The old window must not overwrite a successful save, even a second time.
    state.values[1]=true;assert(!Save(folder,state,error)&&!error.empty()&&Read(path)==after);
}
}
int main(){
    const auto repository=std::filesystem::u8path(__FILE__).parent_path().parent_path();
    assert(repository.is_absolute());
    FreshDefaults(repository,repository/L"hands"/L"hands.ini",true);
    const auto installProfile=repository/L"profiles"/L"dev-0.1.8.181";
    FreshDefaults(installProfile,installProfile/L"hands.ini",false);
    using namespace LauncherSettings;wchar_t temp[MAX_PATH]{},unique[MAX_PATH]{};assert(GetTempPathW(MAX_PATH,temp));
    assert(GetTempFileNameW(temp,L"lss",0,unique)&&DeleteFileW(unique)&&CreateDirectoryW(unique,nullptr));folder=unique;path=folder+L"\\mod.ini";handsPath=folder+L"\\hands.ini";
    const auto vr=folder+L"\\vr.ini";Write(vr,"[VR]\nBackend=OpenXR\nCustomRuntime=unchanged\n");
    const std::string before="; player preferences\r\n[Features]\r\n  AutoReload = 0 ; keep this comment\r\nInventoryEquipAnimations=1\r\nRecoverThrownBlades=0\r\nCustomGameplay=42\r\n[Camera]\r\nForwardOffsetMeters=0.23\r\n[Foreign]\r\nUnknown=hello=world\r\n[Foreign]\r\nMore=77\r\n";
    auto after=before;after.replace(after.find("AutoReload = 0"),14,"AutoReload = 1");RoundTrip(before,after);
    RoundTrip("\xef\xbb\xbf"+before+"; \u0440\u0443\u0441\u0441\u043a\u0438\u0439 \u043a\u043e\u043c\u043c\u0435\u043d\u0442\u0430\u0440\u0438\u0439\r\n","\xef\xbb\xbf"+after+"; \u0440\u0443\u0441\u0441\u043a\u0438\u0439 \u043a\u043e\u043c\u043c\u0435\u043d\u0442\u0430\u0440\u0438\u0439\r\n");
    const std::wstring wide=L"; \u043f\u043e\u043b\u044c\u0437\u043e\u0432\u0430\u0442\u0435\u043b\u044c\u0441\u043a\u0438\u0435 \u043d\u0430\u0441\u0442\u0440\u043e\u0439\u043a\u0438\r\n[Features]\r\nAutoReload=0\r\nInventoryEquipAnimations=1\r\n[Camera]\r\nForwardOffsetMeters=0.23\r\n";
    auto changed=wide;changed.replace(changed.find(L"AutoReload=0"),12,L"AutoReload=1");RoundTrip(Utf16(wide),Utf16(changed));
    // Missing keys/sections are added only when the corresponding UI choice changes.
    Write(path,"[Features]\nAutoReload=0\n; no trailing newline");State state;std::wstring error;assert(Load(folder,state,error));
    assert(!state.values[0]&&!state.values[1]&&state.values[2]&&!state.values[3]&&state.values[4]&&state.values[5]);
    state.values[1]=true;state.values[4]=false;state.values[5]=false;assert(Save(folder,state,error));
    const auto additions=Read(path);assert(additions.find("; no trailing newline\nRecoverThrownBlades=1\n")!=std::string::npos);
    assert(additions.find("PhysicalCrouch=0\n")!=std::string::npos&&additions.find("[controls]\nSprintToggle=0\n")!=std::string::npos);
    assert(additions.find("InventoryEquipAnimations")==std::string::npos&&additions.find("SeatedMode")==std::string::npos);
    assert(Load(folder,state,error)&&state.values[1]&&!state.values[4]&&!state.values[5]);
    assert(!ModFeatures::Load(folder.c_str()).physicalCrouch&&ModFeatures::Load(folder.c_str()).crouch);
    // The new preference agrees with the runtime, including legacy seated-only
    // packages. Changing it preserves calibration and foreign keys byte-for-byte.
    const std::string seated="[Features]\nAutoReload=1\n[Camera]\nSeatedMode=1\nForwardOffsetMeters=0.23\n";
    Write(path,seated);assert(Load(folder,state,error)&&!state.values[4]);
    assert(!ModFeatures::Load(folder.c_str()).physicalCrouch);
    state.values[4]=true;assert(Save(folder,state,error));
    const auto physicalCrouch=Read(path);assert(physicalCrouch=="[Features]\nAutoReload=1\nPhysicalCrouch=1\n[Camera]\nSeatedMode=1\nForwardOffsetMeters=0.23\n");
    assert(Load(folder,state,error)&&state.values[4]&&ModFeatures::Load(folder.c_str()).physicalCrouch);
    state.values[4]=false;assert(Save(folder,state,error));
    assert(Load(folder,state,error)&&!state.values[4]&&!ModFeatures::Load(folder.c_str()).physicalCrouch);
    Write(path,"[Camera]\nSeatedMode=1\n");assert(Load(folder,state,error)&&!state.values[4]);
    state.values[4]=true;assert(Save(folder,state,error));
    assert(Read(path)=="[Camera]\nSeatedMode=1\n[features]\nPhysicalCrouch=1\n");
    // Explicit values are case-insensitive, preserve CR-only lines and numeric bool spelling.
    Write(path,"[fEaTuReS]\raUtOrElOaD=-2\rInventoryEquipAnimations=+1\r");assert(Load(folder,state,error)&&state.values[0]&&state.values[3]);
    state.values[0]=false;assert(Save(folder,state,error)&&Read(path)=="[fEaTuReS]\raUtOrElOaD=0\rInventoryEquipAnimations=+1\r");
    // Any external edit, including an unrelated key, makes a changed save stale.
    Write(path,before);assert(Load(folder,state,error));state.values[0]=true;Write(path,before+"OtherUserSetting=19\r\n");const auto external=Read(path);
    assert(!Save(folder,state,error)&&!error.empty()&&Read(path)==external);
    // Cancelling and opening another package cannot apply a snapshot to that package.
    assert(Load(folder,state,error));assert(Save(folder,state,error)&&Read(path)==external);
    assert(!Save(folder+L"\\other",state,error)&&!error.empty());
    // Malformed/binary/ambiguous files fail closed and never acquire a saveable snapshot.
    std::string binary="[Features]\nAutoReload=0\n";binary.push_back('\0');binary+="binary";
    const std::vector<std::string> malformed{
        "", "not an ini", "; comments only\n", "[Unknown]\nValue=1\n", "[Features\nAutoReload=0\n", "[Features] trailing text\nAutoReload=0\n",
        "[Features]\nAutoReload=bad\n", "[Features]\nAutoReload=1oops\n", "[Features]\nAutoReload=2147483648\n",
        "[Features]\nAutoReload=1\nautoreload=0\n", "[Features]\nAutoReload=0\n[Features]\nRecoverThrownBlades=1\n",
        binary,"\xff\xfe\x5b", std::string("\xff\xfe\x00\xd8",4), "\xef\xbb\xbf\xff"};
    for(const auto& invalid:malformed){
        Write(path,invalid);assert(!Load(folder,state,error)&&!error.empty()&&!state.loaded);
        assert(!Save(folder,state,error)&&!error.empty());
        if(invalid.empty()){WIN32_FILE_ATTRIBUTE_DATA data{};assert(GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data)&&!data.nFileSizeLow&&!data.nFileSizeHigh);}
        else assert(Read(path)==invalid);
    }
    // A mixed punch configuration stays untouched unless the combined UI choice changes.
    Write(path,before);const std::string mixed="[Interaction]\nPhysicalPunches=1\nPunchKnockout=0\nPhysicalMelee=0\nPhysicalGunButt=0\nCustomPhysics=2.5\n";
    Write(handsPath,mixed);assert(Load(folder,state,error)&&!state.values[10]);state.values[0]=true;
    assert(Save(folder,state,error)&&Read(handsPath)==mixed);assert(Load(folder,state,error));
    state.values[10]=true;state.values[11]=true;const auto modBefore=Read(path);assert(Save(folder,state,error)&&Read(path)==modBefore);
    const auto physical=Read(handsPath);assert(physical.find("PhysicalPunches=1\nPunchKnockout=1\nPhysicalMelee=1\n")!=std::string::npos&&physical.find("CustomPhysics=2.5")!=std::string::npos);
    assert(Load(folder,state,error)&&state.values[10]&&state.values[11]&&!state.values[12]);state.values[10]=false;
    assert(Save(folder,state,error));const auto disabled=Read(handsPath);assert(disabled.find("PhysicalPunches=0\nPunchKnockout=0\n")!=std::string::npos);
    // The native PunchKnockout default is 1 when omitted; the primary punch default stays 0.
    Write(handsPath,"[Interaction]\nPhysicalPunches=1\n");assert(Load(folder,state,error)&&state.values[10]);state.values[10]=false;
    assert(Save(folder,state,error)&&Read(handsPath)=="[Interaction]\nPhysicalPunches=0\nPunchKnockout=0\n");
    // Conflicts in either snapshot prevent both changes from committing.
    Write(path,before);Write(handsPath,handsOriginal);assert(Load(folder,state,error));state.values[0]=state.values[10]=true;
    Write(handsPath,handsOriginal+"ExternalValue=8\r\n");const auto changedHands=Read(handsPath);
    assert(!Save(folder,state,error)&&!error.empty()&&Read(path)==before&&Read(handsPath)==changedHands);
    // Read-only files are rejected before either INI is replaced.
    Write(handsPath,handsOriginal);assert(Load(folder,state,error));state.values[0]=state.values[10]=true;
    assert(SetFileAttributesW(handsPath.c_str(),FILE_ATTRIBUTE_READONLY));
    assert(!Save(folder,state,error)&&!error.empty()&&Read(path)==before&&Read(handsPath)==handsOriginal);
    assert(SetFileAttributesW(handsPath.c_str(),FILE_ATTRIBUTE_NORMAL));
    // Allow reads but deny deletion: preflight/staging succeeds, then the second
    // atomic replacement fails and must restore the first INI from its backup.
    const auto secondLock=CreateFileW(handsPath.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    assert(secondLock!=INVALID_HANDLE_VALUE);
    assert(!Save(folder,state,error)&&!error.empty());assert(CloseHandle(secondLock));
    assert(Read(path)==before&&Read(handsPath)==handsOriginal);
    // Read-only destination and a locked file do not damage the original.
    Write(path,before);assert(Load(folder,state,error));state.values[0]=true;assert(SetFileAttributesW(path.c_str(),FILE_ATTRIBUTE_READONLY));
    assert(!Save(folder,state,error)&&!error.empty()&&Read(path)==before);assert(SetFileAttributesW(path.c_str(),FILE_ATTRIBUTE_NORMAL));
    const auto lock=CreateFileW(path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);assert(lock!=INVALID_HANDLE_VALUE);
    assert(!Load(folder,state,error)&&!error.empty());assert(CloseHandle(lock));assert(Read(path)==before);
    // One throw switch replaces the old independent damage/KO switches.
    // Legacy choices migrate as OR; an explicit unified choice wins.
    Write(path,before);Write(handsPath,handsOriginal);assert(Load(folder,state,error));
    assert(std::size(Options)==VRModifiers::Count&&Options[13].experimental&&!state.values[13]);state.values[13]=true;
    assert(Save(folder,state,error)&&Load(folder,state,error)&&state.values[13]);
    assert(ModFeatures::Load(folder.c_str()).thrownItemHits&&Read(handsPath)==handsOriginal);
    assert(!state.values[14]&&!ModFeatures::Load(folder.c_str()).snapTurn);
    state.values[14]=true;assert(Save(folder,state,error)&&Load(folder,state,error)&&state.values[14]&&ModFeatures::Load(folder.c_str()).snapTurn);
    state.values[14]=false;assert(Save(folder,state,error)&&Load(folder,state,error)&&!ModFeatures::Load(folder.c_str()).snapTurn);
    constexpr auto reload=VRModifiers::ImmersiveReload;
    assert(!Options[reload].experimental&&state.values[reload]&&ModFeatures::Load(folder.c_str()).immersiveReload);
    state.values[reload]=false;
    assert(Save(folder,state,error)&&Load(folder,state,error)&&!state.values[reload]&&!ModFeatures::Load(folder.c_str()).immersiveReload);
    state.values[reload]=true;
    assert(Save(folder,state,error)&&Load(folder,state,error)&&state.values[reload]&&ModFeatures::Load(folder.c_str()).immersiveReload);
    for(const auto* legacy:{"ThrownItemDamage=1\nThrownItemKnockout=0\n","ThrownItemDamage=0\nThrownItemKnockout=1\n"}){
        Write(path,std::string("[Features]\n")+legacy);assert(Load(folder,state,error)&&state.values[13]&&ModFeatures::Load(folder.c_str()).thrownItemHits);
        state.values[13]=false;assert(Save(folder,state,error)&&Load(folder,state,error)&&!state.values[13]&&!ModFeatures::Load(folder.c_str()).thrownItemHits);
        assert(Read(path).find(legacy)!=std::string::npos); // Old keys/comments remain intact.
    }
    const auto modBeforeGrab=Read(path),handsBeforeGrab=Read(handsPath);
    constexpr auto hostage=VRModifiers::HostageGrab;
    assert(Options[hostage].experimental&&state.values[hostage]);
    state.values[hostage]=false;
    assert(Save(folder,state,error)&&Load(folder,state,error)&&!state.values[hostage]);
    assert(Read(path)==modBeforeGrab&&Read(handsPath).find("HostageGrab=0")!=std::string::npos);
    state.values[hostage]=true;
    assert(Save(folder,state,error)&&Load(folder,state,error)&&state.values[hostage]);
    assert(Read(path)==modBeforeGrab&&Read(handsPath).find("HostageGrab=1")!=std::string::npos);
    assert(Read(path)==modBeforeGrab&&Read(handsPath)!=handsBeforeGrab);
    assert(DeleteFileW(handsPath.c_str()));assert(!Load(folder,state,error)&&!error.empty()&&!state.loaded);Write(handsPath,handsOriginal);
    assert(DeleteFileW(path.c_str()));assert(!Load(folder,state,error)&&!error.empty());assert(!Save(folder,state,error));
    const auto directory=folder+L"\\mod.ini";assert(CreateDirectoryW(directory.c_str(),nullptr));assert(!Load(folder,state,error));assert(RemoveDirectoryW(directory.c_str()));
    assert(Read(vr)=="[VR]\nBackend=OpenXR\nCustomRuntime=unchanged\n");assert(DeleteFileW(vr.c_str())&&DeleteFileW(handsPath.c_str()));
    WIN32_FIND_DATAW found{};const auto leftovers=FindFirstFileW((folder+L"\\*.settings-*").c_str(),&found);assert(leftovers==INVALID_HANDLE_VALUE);
    assert(RemoveDirectoryW(folder.c_str()));
    std::puts("Launcher settings: package overrides, byte-preserving ASCII/UTF-8/UTF-16 editing, no-op/cancel, linked punches, file isolation, stale edits, malformed INI and multi-file IO rollback PASS");
}
