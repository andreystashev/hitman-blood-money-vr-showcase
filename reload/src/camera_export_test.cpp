#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include "camera_reload.hpp"
#include "inventory_observer.hpp"
#include "stereo_pose_bridge.hpp"

#include "camera_bones.hpp"
void __cdecl BoneRender(int pass,CameraBones::Convert next){next(pass);}
int wmain(int argc,wchar_t** argv) {
    if(argc!=2)return 1;
    const auto module=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if(!module){std::printf("Camera export fixture load error=%lu\n",GetLastError());return 2;}
    using ReadBackend=unsigned(__cdecl*)();
    const auto backend=reinterpret_cast<ReadBackend>(GetProcAddress(module,"BloodMoneyCamera_GetVRBackend"));
    // An unsupported fixture cannot choose or start a runtime; Hands must wait.
    if(!backend||backend()!=0)return 16;
    const auto read=reinterpret_cast<CameraReload::ReadView>(GetProcAddress(module,"BloodMoneyCamera_GetRenderView"));
    if(!read||read(nullptr))return 3;
    CameraReload::View invalid{};invalid.bytes--;invalid.valid=77;
    if(read(&invalid)||invalid.valid!=77)return 4;
    invalid={};invalid.version++;invalid.valid=78;
    if(read(&invalid)||invalid.valid!=78)return 5;
    CameraReload::View empty{};
    if(read(&empty)||empty.bytes!=sizeof(empty)||empty.version!=CameraReload::Version||empty.valid)return 6;
    const auto inventory=reinterpret_cast<InventoryObserver::Register>(GetProcAddress(module,"BloodMoneyCamera_RegisterInventoryObserver"));
    if(!inventory||inventory(InventoryObserver::Version+1,nullptr,nullptr)||inventory(InventoryObserver::Version,nullptr,nullptr))return 7;
    const auto stereo=reinterpret_cast<StereoPoseBridge::Read>(GetProcAddress(module,"BloodMoneyCamera_GetStereoPose"));
    if(!stereo||stereo(nullptr))return 7;
    StereoPoseBridge::State pair{};pair.version++;if(stereo(&pair))return 8;
    pair={};pair.bytes--;if(stereo(&pair))return 9;
    pair={};if(!stereo(&pair)||pair.bytes!=sizeof(pair)||pair.version!=StereoPoseBridge::Version||pair.enabled)return 10;

    const auto bones=reinterpret_cast<CameraBones::Register>(GetProcAddress(module,"BloodMoneyCamera_RegisterBoneRender"));
    if(!bones||bones(CameraBones::Version+1,BoneRender)||bones(CameraBones::Version,nullptr))return 11;
    if(bones(CameraBones::Version,BoneRender))return 12; // Unsupported fixture cannot own native hooks.
    using ActionInput=BOOL(__cdecl*)(std::uint32_t,std::uint32_t);
    const auto actionInput=reinterpret_cast<ActionInput>(GetProcAddress(module,"BloodMoneyCamera_ActionViewInput"));
    if(!actionInput||actionInput(2,0)||actionInput(1,2)||actionInput(1,1))return 13; // No supported active player action in this fixture.
    const auto align=reinterpret_cast<ActionInput>(GetProcAddress(module,"BloodMoneyCamera_AlignHeading"));
    if(!align||align(0,0)||align(1,2))return 14; // No player/scene/VR lease; no reference mutation.
    using ObserverYaw=BOOL(__cdecl*)(std::uint32_t,std::uint32_t,std::uint32_t,float*);
    const auto observer=reinterpret_cast<ObserverYaw>(GetProcAddress(module,"BloodMoneyCamera_GetObserverYaw"));float yaw=99;
    if(!observer||observer(0,0,0,nullptr)||observer(1,2,3,&yaw)||yaw!=99)return 15;
    std::puts("Camera render-view export: x86 ABI, size/version rejection and unavailable-frame result passed.");
    // This fixture EXE cannot pass the game's hash guard. Keep the DLL loaded
    // until process exit, respecting the camera's no-manual-unload contract.
    return 0;
}
