#pragma once
#include <windows.h>
namespace PhysicalMeleeSettings {
struct State {bool weapons=false,punches=false,gunButt=false;};
inline State Load(const wchar_t* path){
    return {GetPrivateProfileIntW(L"Interaction",L"PhysicalMelee",0,path)!=0,
        GetPrivateProfileIntW(L"Interaction",L"PhysicalPunches",0,path)!=0,
        GetPrivateProfileIntW(L"Interaction",L"PhysicalGunButt",0,path)!=0};
}
}
