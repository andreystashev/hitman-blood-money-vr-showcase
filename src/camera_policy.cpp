#include "game_address.hpp"
#include "game_layout.hpp"
#include "game_signature.hpp"
#include "camera_policy.hpp"
#include "requiem.hpp"
#include "game_ui.hpp"
#include "hostage_recovery.hpp"
#include "body_action_visibility.hpp"
#include <windows.h>
#include <atomic>
#include <cstring>
#include "MinHook.h"

static_assert(sizeof(void*)==4,"Blood Money camera policy must be x86");
namespace {
// Verified from the same original EXE used by the parent SHA256 guard.
// ZHM3Camera's decompilation header is offset by four bytes in this region;
// the original instructions, not that header, establish the offsets below.
// ZHM3Camera vtable+0x6C is the per-frame tick. The superficially similar
// 0x5E0D10 method only refreshes a mode/position on selected transitions.
constexpr std::uintptr_t kFirstPersonBonesRva=0x6E280;
constexpr unsigned char kFirstPersonBonesSignature[]={0xA1,0x50,0xBE,0x8E,0x00,0x81,0xEC,0x84,0,0,0};
constexpr std::uintptr_t kUpdateRva=0x1DF0F0;
constexpr std::uintptr_t kSetterRva=0x1E0F30;
constexpr std::uintptr_t kCanFirstPersonRva=0x1ED340;
constexpr std::uintptr_t kManualToggleReturnRva=0x204FED;
constexpr std::uintptr_t kControllerVtableRva=0x38D99C;
constexpr unsigned char kReadyStatus=5;
constexpr unsigned char kUpdateSignature[]={
    0x56,0x8B,0xF1,0xE8,0x58,0x3E,0xFB,0xFF,
    0xD9,0x86,0x48,0x01,0,0,0xD8,0x1D,0xE8,0x66,0x75,0};
constexpr unsigned char kSetterSignature[]={
    0x56,0x8B,0xF1,0xE8,0x48,0xEB,0xFF,0xFF,0x8B,0x44,0x24,0x08,
    0x8B,0xCE,0x89,0x86,0xD0,0,0,0,0xE8,0x17,0xF3,0xFF,0xFF,
    0x5E,0xC2,0x04,0};
constexpr unsigned char kCanFirstPersonSignature[]={
    0xA1,0xB4,0x19,0x80,0,0x85,0xC0,0x56,0x8B,0xF1};
constexpr unsigned char kToggleSignature[]={
    0x6A,0x01,0xE8,0x43,0xBF,0xFD,0xFF,0x33,0xDB,0x5D};
using UpdateCamera=void (__thiscall*)(void*);
using SetMode=void (__thiscall*)(void*,int);
using CanFirstPerson=bool (__thiscall*)(void*);
using FirstPersonBones=void (__cdecl*)(int);
FirstPersonBones originalFirstPersonBones=nullptr;
std::atomic<CameraBones::Render> boneRender{nullptr};
std::atomic<std::uintptr_t> wakePlayer{0};
std::atomic<DWORD> wakeRequestedAt{0};
UpdateCamera originalUpdate=nullptr;
SetMode originalSetMode=nullptr;
CanFirstPerson canFirstPerson=nullptr;
std::uintptr_t installedBase=0;
std::atomic<bool> installed{false},requested{false},firstPerson{false};
std::atomic<bool> fullBody{false};
std::atomic<CameraScope::Update> scopeUpdate{nullptr};
std::atomic<CameraScopeTransition::Filter> scopeTransition{nullptr};
std::atomic<int> lastMode{-1};
std::atomic<unsigned long> updates{0},forced{0},blocked{0},restored{0},skipped{0};
// These are touched only by the engine's camera update callback. The worker
// changes requested, never calls a camera function or writes engine fields.
std::uintptr_t ownedController=0,ownedHitman=0;
int originalMode=1;
std::uintptr_t shieldPlayer=0,shieldController=0,shieldScene=0;
thread_local unsigned transitionDepth=0;
struct NativeTransitionGuard {
    NativeTransitionGuard(){++transitionDepth;}
    ~NativeTransitionGuard(){--transitionDepth;}
};
void NativeSetMode(void* camera,int mode) {
    NativeTransitionGuard guard;
    originalSetMode(camera,mode);
}

bool Read(std::uintptr_t address,void* output,SIZE_T size) {
    SIZE_T got=0;
    return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),
        output,size,&got)&&got==size;
}
bool Signature(std::uintptr_t address,const unsigned char* expected,SIZE_T size) {
    unsigned char actual[64]{};
    return size<=sizeof(actual)&&Read(address,actual,size)&&GameSignature::MatchAddress(address,actual,expected,size);
}

// M13/Requiem dump 13796: native 46E2E5 dereferences model+0xC
// while the funeral model has no bone lookup. Native only checks +0x294.
// Defer the whole conversion, including its static pass-state write, so the
// original retries when the skeleton is ready. Never fabricate bone indices.
bool BonesReady() {
    std::uintptr_t data=0,actor=0,model=0,bones=0,lookup=0;
    if(!Read(GameAddress::At(installedBase,0x42083C),&data,sizeof(data))||!data||
       !Read(data+0xA20,&actor,sizeof(actor)))return false;
    // Scoped recoil can render repeatedly without another skeletal evaluation.
    // 46E280 is a destructive FPS/world conversion (including Spine2 qpul),
    // not a draw-only query. Do not keep converting that suspended pose while
    // VR owns the scope. Leave its transition state untouched so normal native
    // conversion resumes on scope exit; firing and ammunition stay independent.
    if(requested.load()&&scopeUpdate.load()&&actor){
        std::uintptr_t player=0,camera=0,table=0;int mode=0;
        if(Read(data+0xA40,&player,sizeof(player))&&player==actor&&
           Read(player+0xB50,&camera,sizeof(camera))&&camera&&
           Read(camera,&table,sizeof(table))&&table==GameAddress::At(installedBase,kControllerVtableRva)&&
           Read(camera+0xD0,&mode,sizeof(mode))&&mode==3)return false;
    }
    if(actor) {
        if(!Read(actor+0x6C,&model,sizeof(model))||!model||
           !Read(model+0x294,&bones,sizeof(bones)))return false;
        if(bones) {
            unsigned char indices[4]{};
            if(!Read(model+0xC,&lookup,sizeof(lookup))||!lookup||
               !Read(lookup,indices,sizeof(indices)))return false;
        }
    }
    return true;
}
void __cdecl GuardedFirstPersonBones(int pass) {
    if(BonesReady())originalFirstPersonBones(pass);
}
void __cdecl FirstPersonBonesHook(int pass) {
    if(!BonesReady())return;
    if(const auto render=boneRender.load())render(pass,GuardedFirstPersonBones);
    else originalFirstPersonBones(pass);
}

bool MenuActive(std::uintptr_t gameData) {
    // Same verified GUI-window-stack and pause chain used by camera.cpp.
    std::uintptr_t menu=0,gui=0,system=0,engine=0;
    unsigned windows=0;unsigned char paused=0;
    if(Read(gameData+0xA1C,&menu,sizeof(menu))&&menu&&Read(menu+4,&gui,sizeof(gui))&&gui&&
        Read(gui+0x31C,&windows,sizeof(windows))&&windows>0&&windows<=32)return true;
    if(Read(GameAddress::At(installedBase,0x420820),&system,sizeof(system))&&system&&
        Read(system+GameLayout::SystemEngineOffset(),&engine,sizeof(engine))&&engine&&
        Read(engine+0xBC,&paused,sizeof(paused))&&paused)return true;
    return false;
}

struct Context {
    std::uintptr_t hitman=0;
    int mode=-1;
    bool nativeForced=false;
};
bool GameplayContext(void* camera,Context& out) {
    const auto controller=reinterpret_cast<std::uintptr_t>(camera);
    std::uintptr_t data=0,player=0,playerController=0,vtable=0,geometry=0,activeGeometry=0,firstPersonCamera=0;
    std::uintptr_t currentStrategy=0,expectedStrategy=0,baseGeom=0;
    int stackedMode=-1;unsigned char forcedThirdPerson=0,toggleAllowed=0,fakeScope=0,status=0,activated=0;
    if(!Read(GameAddress::At(installedBase,0x42083C),&data,sizeof(data))||!data||
        !Read(data+0xA40,&player,sizeof(player))||!player||
        !Read(player+0xB50,&playerController,sizeof(playerController))||playerController!=controller||
        !Read(controller,&vtable,sizeof(vtable))||vtable!=GameAddress::At(installedBase,kControllerVtableRva)||
        !Read(controller+0x24,&geometry,sizeof(geometry))||!geometry||
        !Read(data+0x6978,&activeGeometry,sizeof(activeGeometry))||geometry!=activeGeometry||
        !Read(controller+0xD0,&out.mode,sizeof(out.mode)))return false;
    out.hitman=player;
    if(BodyActionVisibility::Dead(installedBase,data,player,[](std::uintptr_t at,auto& value){return Read(at,&value,sizeof(value));}))return false;
    if(Requiem::Read(installedBase,data,[](std::uintptr_t at,auto& value){return Read(at,&value,sizeof(value));})!=Requiem::Phase::None)return false;
    if(!Read(player+0xFF5,&forcedThirdPerson,sizeof(forcedThirdPerson)))return false;
    out.nativeForced=forcedThirdPerson!=0;
    lastMode=out.mode;firstPerson=out.mode==2;
    // Never re-enter native first person during authored actions. In the
    // supported EXE clothes change (5F65C0) asserts !IsFirstPerson at 5F65D0;
    // all three 2026-10-13 user dumps stopped at that assertion. Their VR view
    // is provided by the render transform, without changing engine strategy.
    if(out.nativeForced||(out.mode!=1&&out.mode!=2)||MenuActive(data)||
        // ChangeStatus (VA0x4E0DA0) advances +0x21 to 5 only AFTER PostInit2.
        // SetMode's cleanup assumes a fully activated current camera strategy.
        !Read(controller+0x21,&status,sizeof(status))||status!=kReadyStatus||
        !Read(controller+0xC4,&activated,sizeof(activated))||!activated||
        !Read(controller+0x98,&currentStrategy,sizeof(currentStrategy))||!currentStrategy||
        !Read(controller+(out.mode==1?0xA4:0xA0),&expectedStrategy,sizeof(expectedStrategy))||
        currentStrategy!=expectedStrategy||
        !Read(geometry+4,&baseGeom,sizeof(baseGeom))||!baseGeom||
        !Read(player+0xB70,&fakeScope,sizeof(fakeScope))||fakeScope||
        !Read(controller+0xD4,&stackedMode,sizeof(stackedMode))||
        stackedMode!=0||
        !Read(player+0x104D,&toggleAllowed,sizeof(toggleAllowed))||!toggleAllowed||
        !Read(controller+0xA0,&firstPersonCamera,sizeof(firstPersonCamera))||!firstPersonCamera)return false;
    return true;
}

void RecoverShieldCamera(void* camera){
    const auto read=[](std::uintptr_t at,auto& value){return Read(at,&value,sizeof(value));};
    std::uintptr_t data=0,player=0,controller=0,sys=0,engine=0,scene=0;int mode=-1;
    if(!requested||fullBody||!read(GameAddress::At(installedBase,0x42083C),data)||!data||!read(data+0xA40,player)||!player||
       !read(player+0xB50,controller)||controller!=reinterpret_cast<std::uintptr_t>(camera)||
       !read(GameAddress::At(installedBase,0x420820),sys)||!sys||!read(sys+GameLayout::SystemEngineOffset(),engine)||!engine||!read(engine+0x90,scene)||!scene)return;
    if(NativeHostageAction::Owns(installedBase,player,read)){shieldPlayer=player;shieldController=controller;shieldScene=scene;return;}
    if(player!=shieldPlayer||controller!=shieldController||scene!=shieldScene){shieldPlayer=shieldController=shieldScene=0;return;}
    if(MenuActive(data)||!HostageRecovery::Released(installedBase,player,read)||!read(controller+0xD0,mode))return;
    HostageRecovery::ClearForced(installedBase,player,read,[](std::uintptr_t at,const auto& value){SIZE_T n=0;
        return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);});
    if(mode==4){std::uintptr_t current=0,observation=0;unsigned char active=0;
        if(read(controller+0xC4,active)&&active&&read(controller+0x98,current)&&current&&
           read(controller+0xA8,observation)&&current==observation)NativeSetMode(camera,1);
    }
    if(mode==2)shieldPlayer=shieldController=shieldScene=0;
}

void __fastcall UpdateHook(void* camera,void*) {
    ++updates;
    // Keep the engine's normal tick and any initialization it performs first.
    // The old PostInit2 detour tried to change mode before camera activation,
    // causing the two recorded mission-loading crashes inside SetMode cleanup.
    originalUpdate(camera);
    if(CameraPolicy::NativeTransitionInProgress())return;
    if(auto target=wakePlayer.load()){
        const auto read=[](std::uintptr_t at,auto& value){return Read(at,&value,sizeof(value));};
        const auto screen=GameUI::Read(installedBase,read);std::uintptr_t owner=0;
        if(GetTickCount()-wakeRequestedAt.load()>1000||screen.player!=target||!GameUI::Decide(screen).requiemWake){
            wakePlayer.compare_exchange_strong(target,0);
        }else if(read(target+0xB50,owner)&&owner==reinterpret_cast<std::uintptr_t>(camera)&&
                 wakePlayer.compare_exchange_strong(target,0)){
            // Auxiliary camera ticks must not consume the player's request.
            Requiem::Wake(installedBase,screen.data,target,read,[](std::uintptr_t at,const auto& value){
                SIZE_T copied=0;return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),
                    &value,sizeof(value),&copied)&&copied==sizeof(value);
            });
        }
    }
    if(const auto update=scopeUpdate.load()) {
        // Scope mode setters can recursively tick the camera and read its
        // transforms. Keep those reads native and skip recursive policy work.
        NativeTransitionGuard guard;
        update(reinterpret_cast<std::uintptr_t>(camera),requested.load()?TRUE:FALSE);
    }
    RecoverShieldCamera(camera);
    Context context{};
    const bool gameplay=GameplayContext(camera,context);
    const auto controller=reinterpret_cast<std::uintptr_t>(camera);
    if(context.nativeForced){ownedController=ownedHitman=0;return;}
    if(ownedController&&context.hitman&&
        (context.hitman!=ownedHitman||controller!=ownedController)){ownedController=ownedHitman=0;}
    if(gameplay){
        if(requested.load()){
            const int desiredMode=fullBody.load()?1:2;
            // Native CanFirstPerson authorizes entering mode 2. It must not
            // block returning to the full-body mode 1 when that entry is
            // temporarily unavailable (the scripted/readiness guards above
            // still own all authored camera transitions).
            if(context.mode!=desiredMode&&(desiredMode==1||canFirstPerson(reinterpret_cast<void*>(context.hitman)))){
                NativeSetMode(camera,desiredMode);
                int resultingMode=-1;
                if(Read(controller+0xD0,&resultingMode,sizeof(resultingMode))&&resultingMode==desiredMode){
                    if(!ownedController){ownedController=controller;ownedHitman=context.hitman;originalMode=context.mode;}
                    ++forced;lastMode=desiredMode;firstPerson=desiredMode==2;
                }
            }
        }else if(controller==ownedController&&context.hitman==ownedHitman){
            if(context.mode!=originalMode){NativeSetMode(camera,originalMode);++restored;lastMode=originalMode;firstPerson=originalMode==2;}
            ownedController=ownedHitman=0;
        }
    }else if(requested.load())++skipped;
}

__attribute__((noinline)) void __fastcall SetterHook(void* camera,void*,int mode) {
    // Only the verified ordinary first/third-person keyboard toggle is blocked.
    // Internal mode setters remain available to scripted actions and zoom views.
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(!CameraPolicy::NativeTransitionInProgress()&&requested.load()&&!fullBody.load()&&mode==1&&caller==GameAddress::At(installedBase,kManualToggleReturnRva)){
        Context context{};
        if(GameplayContext(camera,context)&&context.mode==2){++blocked;return;}
    }
    // Keep the native caller intact across the module boundary. A separate
    // hands detour would fail its original-byte check after this hook exists.
    // Scope cleanup may itself tick the camera, so guard the filter as well as
    // the native setter against re-entering per-frame camera enforcement.
    NativeTransitionGuard guard;
    if(const auto filter=scopeTransition.load())
        mode=filter(reinterpret_cast<std::uintptr_t>(camera),mode,caller);
    NativeSetMode(camera,mode);
}
}

namespace CameraPolicy {
bool Install(std::uintptr_t exeBase) {
    if(installed.load())return installedBase==exeBase;
    if(!exeBase||!Signature(GameAddress::At(exeBase,kFirstPersonBonesRva),kFirstPersonBonesSignature,sizeof(kFirstPersonBonesSignature))||
        !Signature(GameAddress::At(exeBase,kUpdateRva),kUpdateSignature,sizeof(kUpdateSignature))||
        !Signature(GameAddress::At(exeBase,kSetterRva),kSetterSignature,sizeof(kSetterSignature))||
        !Signature(GameAddress::At(exeBase,kCanFirstPersonRva),kCanFirstPersonSignature,sizeof(kCanFirstPersonSignature))||
        !Signature(GameAddress::At(exeBase,kManualToggleReturnRva)-7,kToggleSignature,sizeof(kToggleSignature)))return false;
    void* updateTarget=reinterpret_cast<void*>(GameAddress::At(exeBase,kUpdateRva));
    void* setterTarget=reinterpret_cast<void*>(GameAddress::At(exeBase,kSetterRva));
    void* bonesTarget=reinterpret_cast<void*>(GameAddress::At(exeBase,kFirstPersonBonesRva));
    bool bonesCreated=false,bonesEnabled=false;
    bool updateCreated=false,setterCreated=false,updateEnabled=false,setterEnabled=false;
    auto rollback=[&] {
        if(bonesEnabled)MH_DisableHook(bonesTarget);
        if(bonesCreated)MH_RemoveHook(bonesTarget);
        originalFirstPersonBones=nullptr;
        if(updateEnabled)MH_DisableHook(updateTarget);
        if(setterEnabled)MH_DisableHook(setterTarget);
        if(updateCreated)MH_RemoveHook(updateTarget);
        if(setterCreated)MH_RemoveHook(setterTarget);
        installedBase=0;canFirstPerson=nullptr;
    };
    if(MH_CreateHook(updateTarget,reinterpret_cast<void*>(&UpdateHook),reinterpret_cast<void**>(&originalUpdate))!=MH_OK)return false;
    updateCreated=true;
    if(MH_CreateHook(setterTarget,reinterpret_cast<void*>(&SetterHook),reinterpret_cast<void**>(&originalSetMode))!=MH_OK){rollback();return false;}
    setterCreated=true;installedBase=exeBase;
    if(MH_CreateHook(bonesTarget,reinterpret_cast<void*>(&FirstPersonBonesHook),
        reinterpret_cast<void**>(&originalFirstPersonBones))!=MH_OK){rollback();return false;}
    bonesCreated=true;
    if(MH_EnableHook(bonesTarget)!=MH_OK){rollback();return false;}bonesEnabled=true;
    canFirstPerson=reinterpret_cast<CanFirstPerson>(GameAddress::At(exeBase,kCanFirstPersonRva));
    if(MH_EnableHook(setterTarget)!=MH_OK){rollback();return false;}setterEnabled=true;
    if(MH_EnableHook(updateTarget)!=MH_OK){rollback();return false;}updateEnabled=true;
    installed=true;return true;
}
void SetVrEnabled(bool value) {requested=value&&installed.load();}
void SetFullBody(bool value) {fullBody=value;}
void SetScopeUpdate(CameraScope::Update update) {scopeUpdate=update;}
bool RegisterScopeTransition(std::uint32_t version,CameraScopeTransition::Filter filter) {
    if(version!=CameraScopeTransition::Version||!filter||!installed.load())return false;
    CameraScopeTransition::Filter expected=nullptr;
    return scopeTransition.compare_exchange_strong(expected,filter)||expected==filter;
}
bool RegisterBoneRender(std::uint32_t version,CameraBones::Render render) {
    if(version!=CameraBones::Version||!render||!installed.load())return false;
    CameraBones::Render expected=nullptr;
    return boneRender.compare_exchange_strong(expected,render)||expected==render;
}
bool NativeTransitionInProgress() {return transitionDepth!=0;}
bool RequestRequiemWake(){
    if(!installed.load())return false;
    const auto read=[](std::uintptr_t at,auto& value){return Read(at,&value,sizeof(value));};
    const auto screen=GameUI::Read(installedBase,read);
    if(!GameUI::Decide(screen).requiemWake)return false;
    wakeRequestedAt=GetTickCount();wakePlayer=screen.player;return true;
}
Stats Snapshot() {
    return {installed.load(),requested.load(),firstPerson.load(),lastMode.load(),
        updates.load(),forced.load(),blocked.load(),restored.load(),skipped.load()};
}
}
