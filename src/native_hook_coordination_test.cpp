#include <windows.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "MinHook.h"
#include "camera_policy.hpp"
#include "../hands/src/hands_game.hpp"
#include "../hands/src/hands_aim.hpp"

// Startup never evaluates weapon poses; gameplay IK has its separate fixture.
bool HandsAim::WeaponGrip(uintptr_t,unsigned,float*,float*,uintptr_t*,unsigned*,float*,float*,std::uint32_t*,float*,HandsAim::ForegripModel*,float*,int*){return false;}
bool HandsAim::ReadReloadAnimation(uintptr_t,bool& active){active=false;return false;}

namespace {
bool Target(const HandsGame::Context&,HandsMath::Transform[2],bool[2],void*){return false;}
BOOL __cdecl Register(std::uint32_t version,CameraBones::Render render){
    return CameraPolicy::RegisterBoneRender(version,render)?TRUE:FALSE;
}
int __cdecl ScopeTransition(std::uintptr_t,int mode,std::uintptr_t){return mode;}
int __cdecl CompetingScopeTransition(std::uintptr_t,int mode,std::uintptr_t){return mode;}
}

int main(int argc,char** argv){
    assert(argc==2);const bool handsFirst=!std::strcmp(argv[1],"hands-first");
    auto* code=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x5C0000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    assert(code);const auto base=reinterpret_cast<std::uintptr_t>(code);
    auto* dos=reinterpret_cast<IMAGE_DOS_HEADER*>(code);dos->e_magic=IMAGE_DOS_SIGNATURE;dos->e_lfanew=0x100;
    auto* nt=reinterpret_cast<IMAGE_NT_HEADERS32*>(code+dos->e_lfanew);
    nt->Signature=IMAGE_NT_SIGNATURE;nt->FileHeader.Machine=IMAGE_FILE_MACHINE_I386;
    nt->FileHeader.TimeDateStamp=0x4492B845;nt->OptionalHeader.SizeOfImage=0x5C0000;
    nt->OptionalHeader.Magic=IMAGE_NT_OPTIONAL_HDR32_MAGIC;nt->OptionalHeader.ImageBase=0x400000;
    struct Entry {unsigned rva;std::initializer_list<unsigned char> bytes;};
    for(const auto entry:{
        Entry{0x18E150,{0x81,0xEC,0x50,1,0,0,0x8B,0xC1,0x55,0x8B,0xA8,0x98,2,0,0}},
        Entry{0x18BBC0,{0x51,0x53,0x8B,0xD9,0x8B,0x83,0x94,2,0,0,0x8D,0x48,0x30,0x55,0x8B,0xD1}},
        Entry{0x325E0,{0x53,0x56,0x57,0x8B,0x7C,0x24,0x10,0x8B,0xF1,0x8D,0x5F,0x18}},
        Entry{0x6E280,{0xA1,0x50,0xBE,0x8E,0,0x81,0xEC,0x84,0,0,0,0x83,0xF8,0xFF}},
        Entry{0xB0AF0,{0x6A,0xFF,0x68,0x14,0xE5,0x72,0,0x64,0xA1,0,0,0,0}},
        Entry{0x684B0,{0xA1,0x20,8,0x82,0,0x8B,0x88,0x7C,9,0,0,0x8B,0x11,0xFF,0x62,0x20}},
        Entry{0x74530,{0x81,0xEC,0x7C,1,0,0,0x53,0x55,0x56,0x57}},
        Entry{0x1DF0F0,{0x56,0x8B,0xF1,0xE8,0x58,0x3E,0xFB,0xFF,0xD9,0x86,0x48,1,0,0,0xD8,0x1D,0xE8,0x66,0x75,0}},
        Entry{0x1E0F30,{0x56,0x8B,0xF1,0xE8,0x48,0xEB,0xFF,0xFF,0x8B,0x44,0x24,8,0x8B,0xCE,0x89,0x86,0xD0,0,0,0,0xE8,0x17,0xF3,0xFF,0xFF,0x5E,0xC2,4,0}},
        Entry{0x1ED340,{0xA1,0xB4,0x19,0x80,0,0x85,0xC0,0x56,0x8B,0xF1}},
        Entry{0x204FED-7,{0x6A,1,0xE8,0x43,0xBF,0xFD,0xFF,0x33,0xDB,0x5D}}
    })std::memcpy(code+entry.rva,entry.bytes.begin(),entry.bytes.size());
    assert(MH_Initialize()==MH_OK);
    HandsGame::ConfigureTrackedHands(true);
    HandsGame::ConfigureMirrorArmReach(!handsFirst);
    if(handsFirst){
        assert(HandsGame::Install(base,Target,nullptr));
        assert(!CameraPolicy::RegisterScopeTransition(CameraScopeTransition::Version,ScopeTransition));
        assert(code[0x6E280]==0xA1); // Hands must never claim the camera's entry.
        assert(!HandsGame::ConnectMirrorHooks(Register)); // Camera still starting.
        assert(code[0x6E280]==0xA1&&code[0xB0AF0]==0x6A); // No stranded detour.
        assert(CameraPolicy::Install(base));
    }else{
        assert(CameraPolicy::Install(base));
        assert(HandsGame::Install(base,Target,nullptr));
    }
    assert(code[0x6E280]==0xE9); // Exactly one camera-owned bone hook.
    assert(code[0x1E0F30]==0xE9); // Exactly one camera-owned mode setter.
    unsigned char setterHook[14]{};std::memcpy(setterHook,code+0x1E0F30,sizeof(setterHook));
    assert(CameraPolicy::RegisterScopeTransition(CameraScopeTransition::Version,ScopeTransition));
    assert(CameraPolicy::RegisterScopeTransition(CameraScopeTransition::Version,ScopeTransition));
    assert(!CameraPolicy::RegisterScopeTransition(CameraScopeTransition::Version,CompetingScopeTransition));
    assert(!std::memcmp(setterHook,code+0x1E0F30,sizeof(setterHook)));
    unsigned char cameraHook[14]{};std::memcpy(cameraHook,code+0x6E280,sizeof(cameraHook));
    assert(HandsGame::ConnectMirrorHooks(Register));
    assert(HandsGame::Snapshot().mirrorHooksReady&&CameraPolicy::Snapshot().installed);
    assert(code[0xB0AF0]==(handsFirst?0x6A:0xE9));
    assert(!std::memcmp(cameraHook,code+0x6E280,sizeof(cameraHook)));
    assert(HandsGame::ConnectMirrorHooks(Register)); // Repeated worker retries are safe.
    assert(CameraPolicy::Install(base));
    assert(MH_Uninitialize()==MH_OK);
    assert(code[0x6E280]==0xA1&&code[0xB0AF0]==0x6A&&code[0x1E0F30]==0x56);
    VirtualFree(code,0,MEM_RELEASE);
    std::printf("Camera/hands native hook coordination passed: %s.\n",argv[1]);
}
