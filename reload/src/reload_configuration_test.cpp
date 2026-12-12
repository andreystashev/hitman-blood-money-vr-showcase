#include "reload_configuration.hpp"
#include "../../src/pocket_config.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cwchar>
int main(){
    wchar_t folder[MAX_PATH]{},path[MAX_PATH]{};assert(GetTempPathW(MAX_PATH,folder)&&GetTempFileNameW(folder,L"vrc",0,path));
    const char text[]="[Reload]\r\nNativeMagazines=1\r\nNativeAutomaticMagazines=1\r\nNativeWeaponParts=1\r\n[Weapon_33]\r\nSlidePullMeters=0.08\r\n";
    const auto write=[&](const void* data,DWORD count){HANDLE f=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);assert(f!=INVALID_HANDLE_VALUE);
        DWORD n=0;assert(WriteFile(f,data,count,&n,nullptr)&&n==count);CloseHandle(f);WritePrivateProfileStringW(nullptr,nullptr,nullptr,path);};
    ReloadConfiguration::Settings s;write(text,sizeof(text)-1);assert(ReloadConfiguration::Load(path,s)&&s.magazines&&s.automatics&&s.parts);
    unsigned char bom[sizeof(text)+3]{0xEF,0xBB,0xBF};std::memcpy(bom+3,text,sizeof(text)-1);write(bom,sizeof(text)+2);
    assert(!GetPrivateProfileIntW(L"Reload",L"NativeMagazines",0,path)); // Reproduce the actual shipped .98 failure.
    assert(!ReloadConfiguration::Load(path,s)&&!s.magazines&&!s.automatics&&!s.parts);
    wchar_t wide[512]{0xFEFF};for(unsigned i=0;i<sizeof(text);++i)wide[i+1]=text[i];
    write(wide,DWORD((sizeof(text)+1)*sizeof(wchar_t)));assert(ReloadConfiguration::Load(path,s)&&s.magazines&&s.automatics&&s.parts);
    write(text,sizeof(text)-1);assert(ReloadConfiguration::Load(path,s)&&s.magazines&&s.automatics&&s.parts);
    wchar_t travel[32]{};GetPrivateProfileStringW(L"Weapon_33",L"SlidePullMeters",L"",travel,32,path);assert(!std::wcscmp(travel,L"0.08"));
    // A reachable storage volume must never become a matching 44 cm HUD ball.
    const char chest[]="[Interaction]\r\nSharedPouch=0\r\nSidePouches=0\r\nPocketReleaseStorage=0\r\nChestStorageConfirmation=1\r\nChestStorageRadiusMeters=0.22\r\n";
    write(chest,sizeof(chest)-1);auto pocket=PocketZones::Load(path);
    assert(pocket.enabled&&pocket.confirmation&&std::fabs(pocket.radius-.22f)<.001f&&std::fabs(pocket.markerRadius-.055f)<.001f);
    struct Vec {float x=0,y=0,z=0;};struct Head {Vec position{0,1.7f,0},forward{0,0,1};} head;
    auto hand=PocketZones::Center(head,pocket,0);hand.x+=.18f;
    assert(PocketZones::Contact(head,hand,pocket)>=0); // Outside the marker, still inside the actual pocket.
    assert(WritePrivateProfileStringW(L"Interaction",L"ChestStorageMarkerRadiusMeters",L"0.03",path));pocket=PocketZones::Load(path);
    assert(std::fabs(pocket.markerRadius-.03f)<.001f&&PocketZones::Contact(head,hand,pocket)>=0);
    assert(WritePrivateProfileStringW(L"Interaction",L"ChestStorageUpMeters",L"5",path));pocket=PocketZones::Load(path);
    assert(PocketZones::Valid(pocket)&&std::fabs(pocket.markerRadius-.055f)<.001f&&PocketZones::Contact(head,hand,pocket)>=0);
    const char sides[]="[Interaction]\r\nSharedPouch=0\r\nChestStorageRadiusMeters=0.35\r\nChestStorageForwardMeters=0.5\r\n";
    write(sides,sizeof(sides)-1);pocket=PocketZones::Load(path);
    assert(pocket.sidePouches&&!pocket.confirmation&&std::fabs(pocket.radius-.20f)<.001f&&pocket.right>.25f&&pocket.forward<.1f);
    for(unsigned side=0;side<2;++side){auto at=PocketZones::Center(head,pocket,side);at.y+=.17f;
        assert(PocketZones::Contact(head,at,pocket)==int(side));}
    assert(WritePrivateProfileStringW(L"Interaction",L"PocketReleaseStorage",L"0",path));pocket=PocketZones::Load(path);
    assert(pocket.confirmation&&pocket.sidePouches&&std::fabs(pocket.radius-.20f)<.001f);
    assert(WritePrivateProfileStringW(L"Interaction",L"PocketReleaseStorage",L"1",path));pocket=PocketZones::Load(path);
    assert(!pocket.confirmation&&pocket.sidePouches&&std::fabs(pocket.radius-.20f)<.001f);
    // Existing side/chest values must not reintroduce two slots into the
    // default shared pouch. Both hands address one center and one radius.
    const char shared[]="[Interaction]\r\nSidePouches=0\r\nChestStorageSideMeters=0.3\r\nChestStorageRadiusMeters=0.35\r\n";
    write(shared,sizeof(shared)-1);pocket=PocketZones::Load(path);
    assert(pocket.enabled&&pocket.sharedPouch&&pocket.sidePouches&&!pocket.confirmation&&pocket.hints&&PocketZones::Count(pocket)==1);
    assert(std::fabs(pocket.right)<.001f&&std::fabs(pocket.up+.62f)<.001f&&std::fabs(pocket.forward-.16f)<.001f&&std::fabs(pocket.radius-.14f)<.001f);
    for(float yaw:{0.f,.7f,2.2f}){head.forward={std::sin(yaw),0,std::cos(yaw)};
        const auto left=PocketZones::Center(head,pocket,0),right=PocketZones::Center(head,pocket,1);
        assert(left.x==right.x&&left.y==right.y&&left.z==right.z);
        assert(std::fabs(left.x-head.position.x-head.forward.x*.16f)<.001f&&std::fabs(left.y-1.08f)<.001f&&std::fabs(left.z-head.position.z-head.forward.z*.16f)<.001f);
        for(float side:{-1.f,1.f}){auto palm=left;palm.x+=side*.13f;
            assert(PocketZones::Contact(head,palm,pocket)==0&&PocketZones::Nearest(head,palm,pocket)==0);
            palm=left;palm.y+=.20f;
            assert(PocketZones::Contact(head,palm,pocket)<0&&PocketZones::Contact(head,palm,PocketZones::Supply(pocket))<0);}}
    assert(WritePrivateProfileStringW(L"Interaction",L"SharedPouchRightMeters",L"-0.13",path));
    assert(WritePrivateProfileStringW(L"Interaction",L"SharedPouchHints",L"0",path));pocket=PocketZones::Load(path);
    assert(PocketZones::Valid(pocket)&&!pocket.hints&&std::fabs(pocket.right+.13f)<.001f);
    assert(WritePrivateProfileStringW(L"Interaction",L"SharedPouchUpMeters",L"5",path));pocket=PocketZones::Load(path);
    assert(PocketZones::Valid(pocket)&&pocket.sharedPouch&&!pocket.hints&&PocketZones::Count(pocket)==1);
    assert(std::fabs(pocket.right)<.001f&&std::fabs(pocket.up+.62f)<.001f&&std::fabs(pocket.radius-.14f)<.001f);
    assert(DeleteFileW(path)&&!ReloadConfiguration::Load(path,s));std::puts("Reload configuration: real Windows INI reads, UTF-8 BOM regression, ANSI/UTF-16 and profile settings PASS");
}
