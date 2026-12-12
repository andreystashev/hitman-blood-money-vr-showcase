#include "../../src/game_address.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include "../../src/native_hostage_action.hpp"
#include "../../src/native_sight_weapon.hpp"
#include "../../interaction/src/item_policy.hpp"
#include "hands_scope.hpp"
#include "hands_scope_logic.hpp"
#include "hands_scope_ui.hpp"
#include "hands_aim.hpp"
#include "optic_view_math.hpp"
#include "camera_scope.hpp"
#include "../../src/camera_scope_transition.hpp"
#include "options_bridge.hpp"
#include <MinHook.h>
#include <atomic>
#include <cstring>
#include <cmath>
#include <algorithm>

static_assert(sizeof(void*)==4,"Native Blood Money scopes require x86");
namespace HandsScope {
namespace {
constexpr std::uintptr_t kPush=0x1E0DC0,kPop=0x1E0E20;
constexpr std::uintptr_t kControllerTable=0x38D99C,kScopeTable=0x38EB50;
using PushMode=void (__thiscall*)(void*,int);
using GetObject=void* (__thiscall*)(void*);
using QueryBool=bool (__thiscall*)(void*);
std::uintptr_t executable=0;
PushMode pushMode=nullptr,popMode=nullptr;
HandsScopeLogic::Config configuration{};
HandsScopeLogic::Engine engine{};
using OptionsReader=VROptions::State(*)();
OptionsReader optionsReader=OptionsBridge::Current;
std::atomic<bool> installed{false},enabled{false},owned{false},eligible{false},desired{false};
std::atomic<float> eyeDistance{0},alignment{0};
std::atomic<unsigned long> entered{0},exited{0},rejected{0};
std::atomic<unsigned long> updates{0},contextRejected{0},eligibleTicks{0};
std::atomic<const char*> blockReason{"not_started"};
std::atomic<int> cameraMode{0};
std::atomic<int> reportedWeaponType{-1};std::atomic<unsigned> reportedHand{Hands::Right};std::atomic<bool> reportedCapable{false};
SRWLOCK inputLock=SRWLOCK_INIT,viewLock=SRWLOCK_INIT;
struct Input {
    Hands::TrackingFrame tracking{};
    bool allowed=false;
    bool selectionAllowed=false;
    std::uintptr_t player=0;
    float body[9]{},head[3]{},reference[9]{},scale=100;
    DWORD contextTick=0;
    unsigned hand=Hands::Right;
    Hands::Pose leftGunController{};bool leftGunFrameValid=false;
    Hands::Pose gunController{};
    bool gunFrameValid=false;
    bool supported=false;
    Hands::TrackingFrame captured{};
} input;
CameraScope::View renderView{};
std::uint32_t scopedRifle[2]{};
struct ScopeRayCache {
    uintptr_t player=0,weapon=0;DWORD contextTick=0;HandsAim::Ray ray{};
} scopeRayCache;
std::uintptr_t ownedCamera=0,ownedPlayer=0,ownedWeapon=0;
unsigned ownedHand=Hands::Right;
bool leftScopeHooks=false;
thread_local std::uintptr_t transitionPlayer=0;
thread_local unsigned transitionHand=Hands::Right;
int ownedStack[4]{},lastStack[6]{};
std::atomic<int> reportedStack[6]{};
// A manual cancellation while the gun stays raised must not reopen the scope.
bool waitForLower=false;
struct ReloadExit {std::uintptr_t camera=0,player=0,weapon=0;unsigned hand=Hands::Right;} reloadExit;
bool manualWanted=false,scopeButtonArmed=false,scopeButtonDown=false,lastImmersive=true;
wchar_t scopeConfigPath[MAX_PATH]{};
HandsScopeLogic::Config baseConfiguration{};
std::uintptr_t profileWeapon=0,profilePlayer=0;int profileType=-1;
std::uintptr_t gestureCamera=0,gesturePlayer=0,gestureWeapon=0;unsigned gestureHand=Hands::Right;int gestureType=-1;
bool emptyExitSafe=false,binocularExitDown=false;
DWORD zoomRepeatAt=0;
bool zoomNeutral=false;
using ResolveItem=void*(__cdecl*)(unsigned);
using AttachItem=unsigned(__thiscall*)(void*,unsigned);
using ItemType=int(__cdecl*)(void*);
ResolveItem resolveItem=nullptr;
AttachItem attachItem=nullptr;
ItemType binocularItemType=nullptr;
unsigned binocularRef=0,binocularOwner=0;
std::uintptr_t binocularObject=0,binocularPlayer=0,binocularCamera=0;
bool binocularView=false,binocularWait=false,physicalBinocular=true,binocularDenied=false;
HandsScopeLogic::Engine binocularEngine{};
int binocularHand=Hands::Left;
bool binocularRightHooks=false;
float binocularEnterDistance=.34f,binocularExitDistance=.42f;
void NativeWheel(int delta){
    INPUT event{};event.type=INPUT_MOUSE;event.mi.dwFlags=MOUSEEVENTF_WHEEL;
    event.mi.mouseData=static_cast<DWORD>(delta);event.mi.dwExtraInfo=0x484D5652;
    SendInput(1,&event,sizeof(event));
}
using WheelSink=void(*)(int);
WheelSink wheelSink=NativeWheel;

template<class T> bool Read(std::uintptr_t address,T& value) {
    return HandsScopeUI::Read(address,value);
}
bool Signature(std::uintptr_t rva,const unsigned char* bytes,SIZE_T count) {
    unsigned char actual[32]{};
    return count<=sizeof(actual)&&HandsScopeUI::Read(GameAddress::At(executable,rva),actual,count)&&
        GameSignature::Match(rva,actual,bytes,count);
}
bool AllowEmptyScopeExit(){
    // Native cleanup has an existing null-item branch that skips ShowItem.
    // Its debug INT3 blocks that safe branch after holster/drop in VR.
    const unsigned char expected[]{0xcc,0xeb,0x0b};
    if(!Signature(0x1DFAE9,expected,sizeof(expected)))return false;
    auto* at=reinterpret_cast<unsigned char*>(GameAddress::At(executable,0x1DFAE9));DWORD old=0;
    if(!VirtualProtect(at,1,PAGE_EXECUTE_READWRITE,&old))return false;
    *at=0x90;FlushInstructionCache(GetCurrentProcess(),at,1);
    DWORD ignored=0;VirtualProtect(at,1,old,&ignored);return true;
}
bool Virtual(std::uintptr_t object,unsigned slot,std::uintptr_t& method) {
    std::uintptr_t table=0;
    if(!Read(object,table)||!table||!Read(table+4*slot,method))return false;
#if defined(HANDS_SCOPE_TEST)
    MEMORY_BASIC_INFORMATION page{};
    return VirtualQuery(reinterpret_cast<void*>(method),&page,sizeof(page))&&page.State==MEM_COMMIT;
#else
    return table>=GameAddress::At(executable,0x350000)&&table<GameAddress::At(executable,0x430000)&&
        method>=GameAddress::At(executable,0x1000)&&method<GameAddress::At(executable,0x352000);
#endif
}
GetObject originalRawRight=nullptr,originalGunRight=nullptr;
// Scope strategy has its own update/zoom methods outside SetCameraMode.
// Dump 14748 stops at 5E5E62 because 5E5E3D queried an empty right slot.
constexpr std::uintptr_t kScopeItemCallers[]{0x1E5E43,0x1E5FCB,0x1E6048,0x1E6176,0x1E61F7};
bool ScopeItemCallsite(std::uintptr_t returnRva){
    // These exact call [edx+0x4C4] bytes contain no image-relative operands.
    // Some verified Steam/Retail instruction ranges start at the RETURN site,
    // so translating returnRva-6 or asking its signature table rejects a valid
    // caller. Anchor to the explicitly mapped return and check the real six
    // bytes before it. Never relax a signature or infer a new image RVA.
    constexpr unsigned char call[]{0xFF,0x92,0xC4,4,0,0};
    unsigned char actual[sizeof(call)]{};
    const auto returned=GameAddress::At(executable,returnRva);
    return returned>=executable+sizeof(call)&&
        HandsScopeUI::Read(returned-sizeof(call),actual,sizeof(actual))&&
        !std::memcmp(actual,call,sizeof(call));
}
bool LeftScopeCaller(std::uintptr_t player,std::uintptr_t caller){
    bool scopeCaller=caller>=GameAddress::At(executable,0x1DF000)&&caller<GameAddress::At(executable,0x1E1000);
    for(const auto rva:kScopeItemCallers)scopeCaller|=caller==GameAddress::At(executable,rva);
    if(!scopeCaller)return false;
    if(transitionHand==Hands::Left&&player==transitionPlayer)return true;
    int mode=0;
    return owned.load()&&ownedHand==Hands::Left&&player==ownedPlayer&&
        Read(ownedCamera+0xD0,mode)&&mode==3;
}
std::uintptr_t LeftScopeItem(std::uintptr_t player,std::uintptr_t caller,bool gun){
    if(!LeftScopeCaller(player,caller))return 0;
    std::uintptr_t getter=0;
    return Virtual(player,gun?306:304,getter)?reinterpret_cast<std::uintptr_t>(
        reinterpret_cast<GetObject>(getter)(reinterpret_cast<void*>(player))):0;
}
[[maybe_unused]] void* __fastcall RawRightScopeHook(void* player,void*){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto object=reinterpret_cast<std::uintptr_t>(player);
    return LeftScopeCaller(object,caller)?reinterpret_cast<void*>(LeftScopeItem(object,caller,false)):originalRawRight(player);
}
[[maybe_unused]] void* __fastcall GunRightScopeHook(void* player,void*){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto object=reinterpret_cast<std::uintptr_t>(player);
    if(const auto weapon=NativeSightWeapon::Take(object,caller))return reinterpret_cast<void*>(weapon);
    return LeftScopeCaller(object,caller)?reinterpret_cast<void*>(LeftScopeItem(object,caller,true)):originalGunRight(player);
}
bool InstallLeftScope(){
    const unsigned char raw[]{0x81,0xC1,0x48,3,0,0,0x8B,1,0xFF,0x60,0x0C};
    const unsigned char gun[]{0x8B,0x81,0x48,3,0,0,0x81,0xC1,0x48,3,0,0};
    if(!Signature(0x11C140,raw,sizeof(raw))||!Signature(0x11DBF0,gun,sizeof(gun)))return false;
    for(const auto rva:kScopeItemCallers)if(!ScopeItemCallsite(rva))return false;
    auto* rawAt=reinterpret_cast<void*>(GameAddress::At(executable,0x11C140));
    auto* gunAt=reinterpret_cast<void*>(GameAddress::At(executable,0x11DBF0));
    if(MH_CreateHook(rawAt,reinterpret_cast<void*>(&RawRightScopeHook),reinterpret_cast<void**>(&originalRawRight))!=MH_OK)return false;
    if(MH_CreateHook(gunAt,reinterpret_cast<void*>(&GunRightScopeHook),reinterpret_cast<void**>(&originalGunRight))!=MH_OK){MH_RemoveHook(rawAt);return false;}
    if(MH_EnableHook(rawAt)==MH_OK&&MH_EnableHook(gunAt)==MH_OK){
        NativeSightWeapon::scopeGetterInstalled.store(true,std::memory_order_release);
        return true;
    }
    MH_DisableHook(rawAt);MH_DisableHook(gunAt);MH_RemoveHook(rawAt);MH_RemoveHook(gunAt);return false;
}
struct Native {
    std::uintptr_t player=0,weapon=0,rawItem=0,strategy=0;
    int mode=0,weaponType=-1;
    unsigned hand=Hands::Right;
    bool gameplay=false,normal=false,scope=false,capable=false,stackChanged=false;
    const char* reason="camera_not_ready";
};
bool Context(std::uintptr_t camera,Native& out,unsigned preferred=Hands::Right) {
    std::uintptr_t data=0,current=0,table=0,geometry=0,activeGeometry=0,baseGeom=0;
    unsigned char status=0,activated=0,reloadResume=0;
    if(!Read(GameAddress::At(executable,0x42083C),data)||!data||!Read(data+0xA40,out.player)||!out.player||
       !Read(out.player+0xB50,current)||current!=camera||
       !Read(camera,table)||table!=GameAddress::At(executable,kControllerTable)||
       !Read(camera+0x21,status)||status!=5||!Read(camera+0xC4,activated)||!activated||
       !Read(camera+0x24,geometry)||!geometry||!Read(data+0x6978,activeGeometry)||geometry!=activeGeometry||
       !Read(geometry+4,baseGeom)||!baseGeom||!Read(camera+0xD0,out.mode)||
       !Read(camera+0x98,out.strategy)||!out.strategy||!Read(out.player+0xB70,reloadResume))return false;
    std::uintptr_t expected=0,scope=0,scopeTable=0,scopeInput=0;
    unsigned char inputState[0x224]{};
    out.reason="scope_strategy";
    if(!Read(camera+0x9C,scope)||!scope||!Read(scope,scopeTable)||scopeTable!=GameAddress::At(executable,kScopeTable))return false;
    // Native scope setup writes input+0x190 and later reads +0x1DC/+0x220.
    // A camera in mid-initialization must never enter that path.
    out.reason="scope_input";
    if(!Read(camera+0xBC,scopeInput)||!scopeInput||
        !HandsScopeUI::Read(scopeInput,inputState,sizeof(inputState)))return false;
    out.scope=out.mode==3&&out.strategy==scope;
    out.normal=(out.mode==1||out.mode==2)&&
        Read(camera+(out.mode==1?0xA4:0xA0),expected)&&expected&&expected==out.strategy;
    // Native first-person transitions can leave several ordinary 1/2 modes
    // on the stack. Preserve them exactly, with room for one native push.
    out.reason="mode_stack";
    for(unsigned i=0;i<6;++i){if(!Read(camera+0xD0+i*4,lastStack[i]))return false;reportedStack[i]=lastStack[i];}
    // PushMode shifts only D0..E0 and never writes E4. PopMode reads E4
    // into E0, then unconditionally zeros E0. The live camera commonly has
    // E4=1; it is not a sixth predecessor that our push could discard.
    // Keep reporting it for diagnostics, but validate the saved slots only.
    if(out.scope&&owned.load()&&camera==ownedCamera){
        for(unsigned i=0;i<4;++i)if(lastStack[1+i]!=ownedStack[i])out.stackChanged=true;
        if(out.stackChanged)for(unsigned i=1;i<5;++i)
            if(lastStack[i]!=0&&lastStack[i]!=1&&lastStack[i]!=2)return false;
    }else {
        bool empty=false;
        for(unsigned i=1;i<5;++i){
            const int mode=lastStack[i];
            if(!mode)empty=true;
            else if(empty||(mode!=1&&mode!=2))return false;
        }
        if(!out.scope&&lastStack[4])return false; // Push discards E0.
    }
    if(out.scope&&lastStack[1]!=1&&lastStack[1]!=2)return false;
    std::uintptr_t sys=0,nativeEngine=0,menu=0,gui=0,modifier=0,ragdoll=0;
    unsigned long windows=0;unsigned char paused=1,cutscene=1,ragdollActive=0,forced=1,toggle=0;
    out.gameplay=Read(GameAddress::At(executable,0x420820),sys)&&sys&&Read(sys+GameLayout::SystemEngineOffset(),nativeEngine)&&nativeEngine&&
        Read(nativeEngine+0xBC,paused)&&!paused&&Read(data+0xA1C,menu)&&menu&&
        Read(menu+4,gui)&&gui&&Read(gui+0x31C,windows)&&
        (!windows||HandsScopeUI::OpticalOverlay(out.player,gui,windows))&&
        Read(out.player+0x88,cutscene)&&!cutscene&&Read(out.player+0x84,modifier)&&modifier&&
        Read(modifier+0x308,ragdoll)&&(!ragdoll||(Read(ragdoll+0x21B,ragdollActive)&&!ragdollActive))&&
        Read(out.player+0xFF5,forced)&&!forced&&Read(out.player+0x104D,toggle)&&toggle;
    // Retain the owning hand until exit; never silently transfer an open
    // scope to another gun. Otherwise prefer the hand closest to the eyes.
    const unsigned first=owned.load()?ownedHand:preferred;
    Native firstCandidate=out;
    for(unsigned attempt=0;attempt<2;++attempt){
        if(owned.load()&&attempt)break;
        if(attempt&&out.weapon)firstCandidate=out;
        out.hand=attempt?1-first:first;
        if(out.hand==Hands::Left&&!leftScopeHooks)continue;
        std::uintptr_t getRight=0,getRaw=0,getTemplate=0,hasScope=0,canFire=0;
        out.weapon=out.rawItem=0;out.capable=false;out.reason="weapon_query";
        if(!Virtual(out.player,out.hand==Hands::Right?307:306,getRight)||
           !Virtual(out.player,out.hand==Hands::Right?305:304,getRaw))continue;
#if !defined(HANDS_SCOPE_TEST)
        if(getRight!=GameAddress::At(executable,(out.hand==Hands::Right?0x11DBF0:0x11DC30))||
           getRaw!=GameAddress::At(executable,(out.hand==Hands::Right?0x11C140:0x11C130)))continue;
#endif
        out.rawItem=reinterpret_cast<std::uintptr_t>(reinterpret_cast<GetObject>(getRaw)(reinterpret_cast<void*>(out.player)));
        out.weapon=reinterpret_cast<std::uintptr_t>(reinterpret_cast<GetObject>(getRight)(reinterpret_cast<void*>(out.player)));
        out.reason=!out.weapon?"no_scoped_weapon":"weapon_template";
        if(!out.weapon||out.rawItem!=out.weapon||!Virtual(out.weapon,157,getTemplate))continue;
        const auto weaponTemplate=reinterpret_cast<std::uintptr_t>(reinterpret_cast<GetObject>(getTemplate)(reinterpret_cast<void*>(out.weapon)));
        if(!weaponTemplate||!Virtual(weaponTemplate,172,hasScope)||!Virtual(weaponTemplate,170,canFire))continue;
#if !defined(HANDS_SCOPE_TEST)
        if((hasScope!=GameAddress::At(executable,0x10F440)&&hasScope!=GameAddress::At(executable,0x24A000)&&hasScope!=GameAddress::At(executable,0x24A740))||canFire!=GameAddress::At(executable,0x10F450))continue;
#endif
        Read(weaponTemplate+0x160,out.weaponType);
        out.capable=reinterpret_cast<QueryBool>(hasScope)(reinterpret_cast<void*>(weaponTemplate))&&
            reinterpret_cast<QueryBool>(canFire)(reinterpret_cast<void*>(weaponTemplate));
        out.reason=out.capable?"ready":"weapon_has_no_scope";
        if(out.capable){
            std::uint8_t reload=0,chamber=0;std::uint32_t state=0;
            if(!Read(out.weapon+0xA1,reload)||!Read(out.weapon+0xA2,chamber)||reload||chamber){out.capable=false;out.reason="reload_or_action";}
            else if(!Read(out.weapon+0x4C,state)||(state&(32u|64u))){out.capable=false;out.reason="reload_state";}
        }
        if(out.capable)break;
    }
    if(!out.weapon&&firstCandidate.weapon)out=firstCandidate;
    // Player action gates both hands, but weapon reload/action state belongs
    // to the selected hand and must be considered before accepting a candidate.
    std::uintptr_t manager=0,action=0;std::uint32_t id=0;
    const bool busy=!Read(out.player+0x17C,manager)||(manager&&(!Read(manager+4,action)||
        (action&&(!Read(action+4,id)||id!=0))));
    if(busy){out.capable=false;out.reason="reload_or_action";}
    if(reloadResume){out.capable=false;out.reason="native_reload_resume";}
    if(out.stackChanged){out.capable=false;out.reason="scope_stack_changed";}

    return true;
}
void ClearView() {
    scopeRayCache={};
    AcquireSRWLockExclusive(&viewLock);renderView={};scopedRifle[0]=scopedRifle[1]=0;ReleaseSRWLockExclusive(&viewLock);
}
void Forget() {
    owned=false;ownedCamera=ownedPlayer=ownedWeapon=0;ClearView();
}
int ReloadReplacement(std::uintptr_t camera,int mode,std::uintptr_t caller){
    // B70 is the native reload resume marker, not a rendered fake optic.
    // Keep it intact: ReloadEnd clears it and restores player+104D.
    // Native ReloadStart replaces mode 3 with 2 without popping its saved
    // predecessor. Native action completion later restores 3 unconditionally.
    // Cancel that restoration only for this exact VR-owned reload/camera.
    if(caller==GameAddress::At(executable,0x1FBDC6)&&mode==2&&owned.load()&&camera==ownedCamera){
        reloadExit={ownedCamera,ownedPlayer,ownedWeapon,ownedHand};waitForLower=true;
    }
    if(caller==GameAddress::At(executable,0x209B9C)&&mode==3&&reloadExit.camera==camera&&enabled.load()){
        std::uintptr_t data=0,player=0,controller=0;
        if(Read(GameAddress::At(executable,0x42083C),data)&&data&&Read(data+0xA40,player)&&player==reloadExit.player&&
           Read(player+0xB50,controller)&&controller==camera){waitForLower=true;return 2;}
    }
    return mode;
}
BOOL __cdecl ReadView(CameraScope::View* output) {
    if(!output||output->bytes!=sizeof(*output)||output->version!=CameraScope::Version)return FALSE;
    AcquireSRWLockShared(&viewLock);const auto result=renderView;ReleaseSRWLockShared(&viewLock);
    *output=result;
    return result.valid&&GetTickCount()-result.tick<=100?TRUE:FALSE;
}
bool Fresh(const Hands::Pose& pose,DWORD now) {
    return pose.orientationValid&&pose.positionValid&&now-pose.tick<=100;
}
HandsScopeLogic::Pose Pose(const Hands::Pose& pose,DWORD now) {
    HandsScopeLogic::Pose result{};
    std::memcpy(result.rotation,pose.rotation,sizeof(result.rotation));
    std::memcpy(result.position,pose.position,sizeof(result.position));result.valid=Fresh(pose,now);
    return result;
}
Hands::Pose LiveGun(const Input& source,DWORD now){
    const auto& raw=source.tracking.hands[source.hand].pose;
    if(!source.gunFrameValid||!Fresh(raw,now))return raw;
    Hands::Pose result=raw;float delta[9]{};
    const auto& before=source.captured.hands[source.hand].pose;
    for(int i=0;i<3;++i)for(int j=0;j<3;++j)for(int k=0;k<3;++k)
        delta[i*3+j]+=raw.rotation[i*3+k]*before.rotation[j*3+k];
    for(int i=0;i<3;++i)for(int j=0;j<3;++j){result.rotation[i*3+j]=0;
        for(int k=0;k<3;++k)result.rotation[i*3+j]+=delta[i*3+k]*source.gunController.rotation[k*3+j];}
    const auto& left=source.tracking.hands[1-source.hand];
    if(source.supported&&Fresh(left.pose,now)&&left.grip>=.28f&&source.tracking.hands[source.hand].grip>=.28f){
        float a[3]{},b[3]{},al=0,bl=0;
        for(int i=0;i<3;++i){
            for(int k=0;k<3;++k)a[i]+=delta[i*3+k]*(source.captured.hands[1-source.hand].pose.position[k]-before.position[k]);
            b[i]=left.pose.position[i]-raw.position[i];al+=a[i]*a[i];bl+=b[i]*b[i];
        }
        if(al>.0064f&&bl>.0064f){
            float dot=0;for(int i=0;i<3;++i){a[i]/=std::sqrt(al);b[i]/=std::sqrt(bl);dot+=a[i]*b[i];}
            const float v[3]{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
            const float skew[9]{0,-v[2],v[1],v[2],0,-v[0],-v[1],v[0],0};
            if(dot>-.99f){float correction[9]{},next[9]{};
                for(int i=0;i<3;++i)for(int j=0;j<3;++j){correction[i*3+j]=(i==j?1.f:0.f)+skew[i*3+j];
                    for(int k=0;k<3;++k)correction[i*3+j]+=skew[i*3+k]*skew[k*3+j]/(1+dot);}
                for(int i=0;i<3;++i)for(int j=0;j<3;++j)for(int k=0;k<3;++k)next[i*3+j]+=correction[i*3+k]*result.rotation[k*3+j];
                std::memcpy(result.rotation,next,sizeof(next));
            }
        }
    }
    if(!HandsMath::Detail::Orthonormal(result.rotation,true))return raw;
    return result;
}
using ScopeRayReader=bool(*)(uintptr_t,uintptr_t,HandsAim::Ray&);
#if defined(HANDS_SCOPE_TEST)
ScopeRayReader scopeRayReader=nullptr;
#else
ScopeRayReader scopeRayReader=HandsAim::ReadScopeRay;
#endif
void PublishView(const Input& source,DWORD now,std::uintptr_t weapon=0,bool headView=false) {
    CameraScope::View view{};
    const auto controller=LiveGun(source,now);
    HandsMath::Transform transform{};
    std::memcpy(transform.rotation,controller.rotation,sizeof(transform.rotation));
    std::memcpy(transform.position,controller.position,sizeof(transform.position));
    float forward[3]{},up[3]{};double mapping[9]{};
    if(!source.contextTick||!Fresh(controller,now)||!HandsMath::ControllerAim(source.body,source.reference,transform,forward,up)||
        !HandsMath::TrackingToWorld(source.body,source.reference,mapping)) {ClearView();return;}
    HandsAim::Ray shot{};bool exact=weapon&&scopeRayReader&&scopeRayReader(source.player,weapon,shot)&&shot.active&&
        HandsMath::Detail::Finite(shot.origin,3)&&HandsMath::Detail::Finite(shot.direction,3);
    if(exact)scopeRayCache={source.player,weapon,source.contextTick,shot};
    else if(weapon&&scopeRayCache.player==source.player&&scopeRayCache.weapon==weapon&&
            scopeRayCache.contextTick==source.contextTick&&scopeRayCache.ray.active){
        // Only a suspended, unchanged animation context may reuse its muzzle
        // line. Live tracking still supplies all movement and freshness gates.
        // This cache never feeds FireRound or grants firing-input freshness.
        shot=scopeRayCache.ray;exact=true;
    }else scopeRayCache={};
    if(exact){
        const auto& captured=source.gunFrameValid?source.gunController:source.captured.hands[source.hand].pose;
        // ReadScopeRay belongs to the last animation evaluation. In native
        // sniper zoom that evaluation can stop while fresh tracking continues.
        // Rotate that exact shot line by the live gun delta instead of freezing
        // the picture until the cached ray expires, then switching aim sources.
        if(!HandsMath::Detail::Orthonormal(captured.rotation,true)||
           !OpticViewMath::Follow(shot.direction,captured.rotation,controller.rotation,mapping,forward)){
            ClearView();return;
        }
    }
    if(!OpticViewMath::Level(forward,view.basis)){ClearView();return;}
    for(int axis=0;axis<3;++axis) {
        double point=source.head[axis];
        for(int component=0;component<3;++component) {
            const double offset=controller.position[component]-source.captured.head.position[component]+
                (headView?0:configuration.opticOffsetUpMeters)*controller.rotation[component*3+1]-
                (headView?0:configuration.opticOffsetForwardMeters)*controller.rotation[component*3+2];
            point+=source.scale*mapping[axis*3+component]*offset;
        }
        if(!HandsMath::Detail::ToFloat(point,view.position[axis])) {ClearView();return;}
        // Full-view optics have a centred native reticle. Its centre must lie
        // on the same line as the physical projectile, at every target depth.
        if(exact)view.position[axis]=shot.origin[axis];
    }
    view.tick=now;view.valid=1;
    std::uintptr_t rifleGeometry=0;
    // Only an owned firearm scope passes a weapon here. Binoculars publish
    // their head view separately. Stock rifles may draw from the item root.
    const bool scopedFirearm=!headView&&weapon&&owned.load()&&ownedWeapon==weapon&&
        ownedPlayer==source.player&&ownedHand==source.hand;
    if(scopedFirearm&&!Read(weapon+0x124,rifleGeometry))rifleGeometry=0;
    AcquireSRWLockExclusive(&viewLock);
    renderView=view;
    scopedRifle[0]=static_cast<std::uint32_t>(rifleGeometry);
    scopedRifle[1]=scopedFirearm?static_cast<std::uint32_t>(weapon):0u;
    ReleaseSRWLockExclusive(&viewLock);
    if(weapon&&owned.load()&&ownedPlayer==source.player&&ownedWeapon==weapon&&ownedHand==source.hand&&
       source.allowed&&source.tracking.present&&source.tracking.mounted&&Fresh(source.tracking.head,now)&&
       Fresh(source.tracking.hands[source.hand].pose,now)){
        HandsAim::Ray live{};std::memcpy(live.origin,view.position,12);std::memcpy(live.direction,view.basis,12);live.active=true;
        const auto age=std::max(now-source.tracking.head.tick,now-source.tracking.hands[source.hand].pose.tick);
        HandsAim::PublishScopeAim(source.player,weapon,source.hand,live,now-age);
    }
}
void OpticControls(std::uintptr_t camera,const Input& source,DWORD now,BOOL vrEnabled){
    std::uintptr_t data=0,player=0,current=0,table=0,strategy=0,expected=0,sys=0,game=0,menu=0,gui=0;
    int mode=0;unsigned char paused=1;unsigned long windows=1;
    const auto& hand=source.tracking.hands[Hands::Right];
    bool valid=vrEnabled&&source.tracking.present&&source.tracking.mounted&&hand.inputValid&&
        Fresh(source.tracking.head,now)&&Fresh(hand.pose,now)&&
        Read(GameAddress::At(executable,0x42083C),data)&&data&&Read(data+0xA40,player)&&player&&
        Read(player+0xB50,current)&&current==camera&&Read(camera,table)&&table==GameAddress::At(executable,kControllerTable)&&
        Read(camera+0xD0,mode)&&(mode==3||mode==9)&&Read(camera+0x98,strategy)&&
        Read(camera+(mode==3?0x9C:0xB8),expected)&&expected&&expected==strategy&&
        Read(GameAddress::At(executable,0x420820),sys)&&sys&&Read(sys+GameLayout::SystemEngineOffset(),game)&&game&&Read(game+0xBC,paused)&&!paused&&
        Read(data+0xA1C,menu)&&menu&&Read(menu+4,gui)&&gui&&Read(gui+0x31C,windows)&&
        (!windows||HandsScopeUI::OpticalOverlay(player,gui,windows));
#if !defined(HANDS_SCOPE_TEST)
    DWORD foreground=0;GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
    valid=valid&&foreground==GetCurrentProcessId();
#endif
    if(!valid){zoomNeutral=false;zoomRepeatAt=0;binocularExitDown=false;return;}
    if(std::fabs(hand.stick[1])<.25f){zoomNeutral=true;zoomRepeatAt=0;}
    if(zoomNeutral&&std::isfinite(hand.stick[1])&&std::fabs(hand.stick[1])>.6f&&
        (!zoomRepeatAt||static_cast<LONG>(now-zoomRepeatAt)>=0)){
        wheelSink(hand.stick[1]>0?120:-120);zoomRepeatAt=now+250;
    }
    const bool exit=(hand.buttons&2u)!=0;
    if(mode==9&&exit&&!binocularExitDown){
        // Mode9 cleanup dereferences the native left binocular item/event.
        // Validate those prerequisites; native PopMode owns the whole exit.
        std::uintptr_t getter=0,component=0;
        if(Virtual(player,binocularView&&binocularHand==Hands::Right&&binocularRightHooks?305:304,getter)){
            const auto item=reinterpret_cast<std::uintptr_t>(reinterpret_cast<GetObject>(getter)(reinterpret_cast<void*>(player)));
            unsigned char state=0;
            if(item&&Read(item+0x84,component)&&component&&Read(component+0xF4,state))popMode(reinterpret_cast<void*>(camera),0);
        }
    }
    binocularExitDown=exit;
}
void ClearBinocular(){
    binocularRef=binocularOwner=0;binocularObject=binocularPlayer=binocularCamera=0;
    binocularView=binocularWait=false;binocularHand=Hands::Left;binocularEngine.Reset();
}
bool KeepBinocular(std::uintptr_t player){
    unsigned owner=0,left=0;
    if(!resolveItem||!attachItem||reinterpret_cast<std::uintptr_t>(resolveItem(binocularRef))!=binocularObject||
       !Read(binocularObject+0x58,owner)||owner!=binocularOwner||!Read(player+(binocularHand==Hands::Left?0x328:0x3A8),left)||(left&&left!=binocularRef))return false;
    // PushMode(9) remembers the currently carried binocular in +CC. Its exit
    // can therefore restore the exact item itself: that is success, not loss.
    if(!left&&binocularHand==Hands::Right)return false;
    if(!left)attachItem(reinterpret_cast<void*>(player),binocularRef);
    if(!Read(player+(binocularHand==Hands::Left?0x328:0x3A8),left)||left!=binocularRef)return false;
    std::uintptr_t show=0;
    if(!Virtual(binocularObject,0x5C/4,show))return false;
    reinterpret_cast<void(__thiscall*)(void*)>(show)(reinterpret_cast<void*>(binocularObject));
    return true;
}
// Native mode 9 assumes a left-hand inventory item. For an already physical
// right-hand binocular retain its ownership and bypass only the native item
// hide/place/restore blocks; camera, zoom and UI setup still run normally.
bool RightBinocularTransition(std::uintptr_t camera,bool entering){
    if(!binocularRightHooks||binocularHand!=Hands::Right||camera!=binocularCamera||
       !binocularRef||!binocularView||!resolveItem||
       reinterpret_cast<std::uintptr_t>(resolveItem(binocularRef))!=binocularObject)return false;
    unsigned ref=0;std::uintptr_t event=0,table=0;
    if(entering&&(!Read(binocularPlayer+0x3A8,ref)||ref!=binocularRef))return false;
    if(!Read(binocularObject+0x84,event)||!event||!Read(event,table)||table!=GameAddress::At(executable,0x39E594))return false;
    const unsigned char active=entering?1:0;
    SIZE_T written=0;
    if(!WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(event+0xF4),&active,1,&written)||written!=1)return false;
    return true;
}
#if !defined(HANDS_SCOPE_TEST)
extern "C" {
void* binocularEnterOriginal=nullptr;
void* binocularExitOriginal=nullptr;
void* binocularEnterResume=nullptr;
void* binocularExitResume=nullptr;
bool __cdecl BinocularEntering(std::uintptr_t camera){return RightBinocularTransition(camera,true);}
bool __cdecl BinocularExiting(std::uintptr_t camera){return RightBinocularTransition(camera,false);}
__attribute__((naked)) void BinocularEnterHook(){
    __asm__ volatile("pushfl; pushal; pushl %esi; call _BinocularEntering; addl $4,%esp; testb %al,%al; jz 1f; popal; popfl; jmp *_binocularEnterResume; 1: popal; popfl; jmp *_binocularEnterOriginal;");
}
__attribute__((naked)) void BinocularExitHook(){
    __asm__ volatile("pushfl; pushal; pushl %esi; call _BinocularExiting; addl $4,%esp; testb %al,%al; jz 1f; popal; popfl; jmp *_binocularExitResume; 1: popal; popfl; jmp *_binocularExitOriginal;");
}
}
bool InstallRightBinocular(){
    const unsigned char entry[]{0x8B,0x0D,0x3C,0x08,0x82,0};
    const unsigned char exit[]{0x8B,0x15,0x3C,0x08,0x82,0};
    const unsigned char entryEnd[]{0xA1,0x3C,0x08,0x82,0,0x8B,0x88,0x4C,0x0A,0,0};
    const unsigned char exitEnd[]{0xA1,0x3C,0x08,0x82,0,0x8B,0x88,0x4C,0x0A,0,0};
    if(!Signature(0x1E072D,entry,sizeof(entry))||!Signature(0x1DFC29,exit,sizeof(exit))||
       !Signature(0x1E0805,entryEnd,sizeof(entryEnd))||!Signature(0x1DFCEC,exitEnd,sizeof(exitEnd)))return false;
    binocularEnterResume=reinterpret_cast<void*>(GameAddress::At(executable,0x1E0805));
    binocularExitResume=reinterpret_cast<void*>(GameAddress::At(executable,0x1DFCEC));
    const auto a=reinterpret_cast<void*>(GameAddress::At(executable,0x1E072D)),b=reinterpret_cast<void*>(GameAddress::At(executable,0x1DFC29));
    if(MH_CreateHook(a,reinterpret_cast<void*>(&BinocularEnterHook),&binocularEnterOriginal)!=MH_OK)return false;
    if(MH_CreateHook(b,reinterpret_cast<void*>(&BinocularExitHook),&binocularExitOriginal)!=MH_OK){MH_RemoveHook(a);return false;}
    if(MH_EnableHook(a)==MH_OK&&MH_EnableHook(b)==MH_OK)return true;
    MH_DisableHook(a);MH_DisableHook(b);MH_RemoveHook(a);MH_RemoveHook(b);return false;
}
#endif
bool UpdateBinocular(std::uintptr_t camera,const Input& source,DWORD now,BOOL vrEnabled){
    std::uintptr_t data=0,player=0,current=0,table=0,strategy=0,expected=0,getLeft=0,item=0,event=0,eventTable=0;
    int mode=0;unsigned ref=0,owner=0;int candidateHand=Hands::Left;
    if(!Read(GameAddress::At(executable,0x42083C),data)||!data||!Read(data+0xA40,player)||!player||
       !Read(player+0xB50,current)||current!=camera||!Read(camera,table)||table!=GameAddress::At(executable,kControllerTable)||
       !Read(camera+0xD0,mode))return false;
    if(mode!=2&&mode!=1&&mode!=9)return false;
    bool binoc=false;
    for(int hand=Hands::Left;hand<=Hands::Right&&!binoc;++hand){
        if(hand==Hands::Right&&!binocularRightHooks)continue;
        if(!Virtual(player,hand==Hands::Left?304:305,getLeft))continue;
        item=reinterpret_cast<std::uintptr_t>(reinterpret_cast<GetObject>(getLeft)(reinterpret_cast<void*>(player)));
        binoc=item&&Read(item,table)&&table==GameAddress::At(executable,0x39801C)&&Read(item+0x84,event)&&event&&
            Read(event,eventTable)&&eventTable==GameAddress::At(executable,0x39E594)&&Read(player+(hand==Hands::Left?0x328:0x3A8),ref)&&ref&&
            Read(item+0x58,owner)&&owner&&binocularItemType&&ItemPolicy::Binocular(binocularItemType(reinterpret_cast<void*>(item)));
        if(binoc)candidateHand=hand;
    }
    if(!binoc)item=0;
    if(mode==9&&(!Read(camera+0x98,strategy)||!Read(camera+0xB8,expected)||strategy!=expected))return false;
    if(binocularRef&&(player!=binocularPlayer||camera!=binocularCamera||!resolveItem||
       reinterpret_cast<std::uintptr_t>(resolveItem(binocularRef))!=binocularObject))ClearBinocular();
    if(binocularView&&mode!=9){
        binocularView=false;binocularWait=true;binocularEngine.Reset();
        if(!item&&!KeepBinocular(player)){ClearBinocular();return false;}
        item=binocularObject;ref=binocularRef;
    }
    std::uintptr_t sys=0,nativeEngine=0;unsigned char paused=1;
    const bool running=Read(GameAddress::At(executable,0x420820),sys)&&sys&&Read(sys+GameLayout::SystemEngineOffset(),nativeEngine)&&nativeEngine&&Read(nativeEngine+0xBC,paused)&&!paused;
    const bool selection=enabled.load()&&running&&vrEnabled&&(source.allowed||source.selectionAllowed)&&source.tracking.present&&source.tracking.mounted&&
        Fresh(source.tracking.head,now)&&source.player==player&&source.contextTick;
    const bool hostage=NativeHostageAction::Owns(executable,player,[](auto address,auto& value){return Read(address,value);});
    const bool live=selection&&source.allowed&&!hostage;
    if(selection&&!hostage&&binoc&&!binocularRef&&physicalBinocular&&!binocularDenied&&resolveItem&&attachItem){
        unsigned previous=0;if(mode!=9||(Read(camera+0xCC,previous)&&(!previous||previous==ref))){
            binocularRef=ref;binocularObject=item;binocularOwner=owner;binocularPlayer=player;binocularCamera=camera;binocularHand=candidateHand;
            if(mode==9)popMode(reinterpret_cast<void*>(camera),0);
            if(!KeepBinocular(player)){binocularDenied=true;ClearBinocular();ClearView();return true;}
            Read(camera+0xD0,mode);
            auto proximity=baseConfiguration;proximity.sphericalProximity=true;
            proximity.enterDistanceMeters=binocularEnterDistance;proximity.exitDistanceMeters=binocularExitDistance;
            proximity.enterVerticalMeters=.14f;proximity.exitVerticalMeters=.18f;
            proximity.opticOffsetUpMeters=proximity.opticOffsetForwardMeters=0;
            binocularEngine=HandsScopeLogic::Engine(proximity);
            binocularWait=true; // Selection must first show the carried model.
        }
    }
    if(binocularRef){
        unsigned left=0,right=0;if(!Read(player+0x328,left)||!Read(player+0x3A8,right)){ClearBinocular();ClearView();return false;}
        if(left==binocularRef)binocularHand=Hands::Left;
        else if(right==binocularRef&&binocularRightHooks)binocularHand=Hands::Right;
        else {ClearBinocular();ClearView();return false;}
        const auto& hand=source.tracking.hands[binocularHand];
        const bool gripping=hand.inputValid&&Fresh(hand.pose,now)&&std::isfinite(hand.grip)&&hand.grip>=.45f&&hand.grip<=1.05f;
        HandsScopeLogic::Sample sample{};sample.weapon=binocularObject;sample.allowed=live&&gripping;
        sample.head=Pose(source.tracking.head,now);sample.controller=Pose(hand.pose,now);
        // The generic binocular model's grip axis differs from a firearm.
        // Eye proximity must not require aiming the Touch controller's -Z.
        std::memcpy(sample.controller.rotation,sample.head.rotation,sizeof(sample.controller.rotation));
        bool want=binocularEngine.Tick(sample,now);
        const auto evaluation=binocularEngine.LastEvaluation();
        if(hostage){
            binocularWait=true;
        }else if(binocularWait){
            if(evaluation.valid&&!evaluation.stay)binocularWait=false;binocularEngine.Reset();want=false;}
        if(mode==9&&!want){
            popMode(reinterpret_cast<void*>(camera),0);binocularView=false;
            if(!KeepBinocular(player)){ClearBinocular();ClearView();return true;}
            Read(camera+0xD0,mode);
        }else if(mode!=9&&want){binocularView=true;pushMode(reinterpret_cast<void*>(camera),9);Read(camera+0xD0,mode);binocularView=mode==9;}
        if(mode==9&&live){Input head=source;head.gunFrameValid=false;head.hand=Hands::Right;head.supported=false;head.tracking.hands[Hands::Right].pose=source.tracking.head;PublishView(head,now,0,true);}
        else ClearView();
        cameraMode=mode;blockReason=mode==9?"binocular_physical_view":"binocular_physical_hand";
        if(evaluation.valid){eyeDistance=evaluation.eyes[evaluation.closestEye].eyeDistanceMeters;alignment=evaluation.angleDegrees;}
        if(mode!=9)blockReason=hostage?"binocular_hostage":!selection?"binocular_tracking_blocked":!source.allowed?"binocular_inventory_open":
            !gripping?"binocular_grip_up":binocularWait?"binocular_lower_once":"binocular_outside_eye_zone";
        return true;
    }
    if(mode==9){
        // If the item cannot be retained, preserve native viewing and at least
        // make its image follow the live headset instead of a stale mouse aim.
        Input head=source;head.gunFrameValid=false;head.hand=Hands::Right;head.supported=false;head.tracking.hands[Hands::Right].pose=source.tracking.head;
        if(live)PublishView(head,now,0,true);else ClearView();
        cameraMode=mode;blockReason="binocular_head_view";return true;
    }
    return false;
}
void __cdecl Update(std::uintptr_t camera,BOOL vrEnabled) {
    if(!installed.load())return;
    ++updates;
    const DWORD now=GetTickCount();
    Input source{};AcquireSRWLockShared(&inputLock);source=input;ReleaseSRWLockShared(&inputLock);
    OpticControls(camera,source,now,vrEnabled);
    // Reload can invalidate the normal scope input/animation context before
    // Context() can inspect it. Exit our verified top mode independently.
    if(owned.load()&&camera==ownedCamera&&popMode){
        std::uintptr_t data=0,player=0,strategy=0,scope=0;int mode=0,previous=0;
        std::uint32_t ref=0,state=0;std::uint8_t reload=0,chamber=0;
        if(Read(GameAddress::At(executable,0x42083C),data)&&data&&Read(data+0xA40,player)&&player==ownedPlayer&&
           Read(player+0xB50,strategy)&&strategy==camera&&Read(camera+0xD0,mode)&&(mode==1||mode==2||mode==3)&&
           (mode==3||(reloadExit.camera==camera&&reloadExit.player==player&&reloadExit.weapon==ownedWeapon))&&
           Read(camera+0xD4,previous)&&(previous==1||previous==2)&&
           Read(camera+0x98,strategy)&&Read(camera+(mode==3?0x9C:mode==2?0xA0:0xA4),scope)&&strategy&&strategy==scope&&
           Read(player+(ownedHand==Hands::Right?0x3A8:0x328),ref)&&ref&&resolveItem){
            const auto item=reinterpret_cast<std::uintptr_t>(resolveItem(ref));
            if(item==ownedWeapon&&Read(item+0xA1,reload)&&Read(item+0xA2,chamber)&&
               Read(item+0x4C,state)&&(reload||chamber||(state&(32u|64u)))){
                reloadExit={ownedCamera,ownedPlayer,ownedWeapon,ownedHand};
                transitionPlayer=ownedPlayer;transitionHand=ownedHand;
                popMode(reinterpret_cast<void*>(camera),0);transitionPlayer=0;transitionHand=Hands::Right;
                ++exited;Forget();engine.Reset();
                waitForLower=true;desired=false;eligible=false;blockReason="reload_scope_exit";return;
            }
        }
    }
    if(UpdateBinocular(camera,source,now,vrEnabled))return;
    unsigned preferred=Hands::Right;
    if(owned.load())preferred=ownedHand;
    else if(Fresh(source.tracking.hands[Hands::Left].pose,now)){
        float distance[2]{};
        for(unsigned h=0;h<2;++h)for(unsigned a=0;a<3;++a){const float d=source.tracking.hands[h].pose.position[a]-source.tracking.head.position[a];distance[h]+=d*d;}
        if(!Fresh(source.tracking.hands[source.hand].pose,now)||distance[0]<distance[1])preferred=Hands::Left;
    }
    Native native{};const bool contextValid=Context(camera,native,preferred);
    reportedWeaponType=native.weaponType;reportedHand=native.hand;reportedCapable=native.capable;
    source.hand=native.hand;
    if(source.hand==Hands::Left){source.gunController=source.leftGunController;source.gunFrameValid=source.leftGunFrameValid;source.supported=false;}
    // Measure a fresh gesture even when a native/configuration gate blocks
    // activation. Otherwise failed attempts vanish into misleading zeroes.
    HandsScopeLogic::Sample measured{};
    measured.head=Pose(source.tracking.head,now);
    measured.controller=Pose(LiveGun(source,now),now);
    measured.weapon=1;measured.allowed=true;
    const auto geometry=HandsScopeLogic::Evaluate(configuration,measured);
    eyeDistance=geometry.closestEye>=0?geometry.eyes[geometry.closestEye].eyeDistanceMeters:0;
    alignment=std::isfinite(geometry.angleDegrees)?geometry.angleDegrees:0;
    if(!contextValid) {
        ++contextRejected;blockReason=native.reason;cameraMode=native.mode;
        engine.Reset();desired=false;eligible=false;
        // Never call PopMode through a stale camera or an interrupted stack.
        if(camera==ownedCamera&&native.player!=ownedPlayer)Forget();
        else ClearView();
        return;
    }
    cameraMode=native.mode;
    // A manual-exit latch belongs to one exact held optic, not the next gun
    // or the next mission. Keep stack ownership until normal unwind below.
    if(!owned.load()&&(gestureCamera!=camera||gesturePlayer!=native.player||(native.weapon&&(gestureWeapon!=native.weapon||gestureHand!=native.hand||gestureType!=native.weaponType)))){
        waitForLower=false;engine.Reset();manualWanted=false;
    }
    if(native.weapon||gesturePlayer!=native.player||gestureCamera!=camera){gestureCamera=camera;gesturePlayer=native.player;gestureWeapon=native.weapon;gestureHand=native.hand;gestureType=native.weaponType;}
    if(owned.load()&&(ownedCamera!=camera||ownedPlayer!=native.player)){Forget();engine.Reset();waitForLower=false;}
    if(owned.load()&&!native.scope) {const bool same=ownedPlayer==native.player&&(!native.weapon||ownedWeapon==native.weapon)&&ownedHand==native.hand;Forget();engine.Reset();waitForLower=same;}
    if(reloadExit.camera&&(reloadExit.camera!=camera||reloadExit.player!=native.player||
       (native.weapon&&reloadExit.weapon!=native.weapon)))reloadExit={};
    if(reloadExit.camera==camera&&waitForLower){
        // Run the cancellation latch BEFORE accepting an unowned native optic.
        // A late native restore must never trap the camera outside VR ownership.
        if(native.scope&&(native.rawItem||emptyExitSafe)){
            transitionPlayer=reloadExit.player;transitionHand=reloadExit.hand;
            popMode(reinterpret_cast<void*>(camera),0);transitionPlayer=0;transitionHand=Hands::Right;++exited;
            ClearView();engine.Reset();desired=false;eligible=false;blockReason="reload_late_scope_exit";return;
        }
        if(geometry.valid&&!geometry.stay&&native.capable){waitForLower=false;reloadExit={};}
        else {ClearView();engine.Reset();desired=false;eligible=false;blockReason="reload_lower_weapon";return;}
    }
    HandsScopeLogic::Sample sample{};
    sample.head=Pose(source.tracking.head,now);
    sample.controller=Pose(LiveGun(source,now),now);
    sample.weapon=native.weapon;
    sample.allowed=enabled.load()&&vrEnabled&&source.allowed&&source.tracking.present&&source.tracking.mounted&&
        source.player==native.player&&source.contextTick&&
        (now-source.contextTick<=100||(native.scope&&owned.load()))&&native.gameplay&&native.capable&&
        (owned.load()||!source.gunFrameValid||Fresh(source.captured.hands[source.hand].pose,now))&&
        !(source.tracking.hands[Hands::Left].buttons&0x300u)&&
        (native.normal||native.scope);
    eligible=sample.allowed;
    if(sample.allowed)++eligibleTicks;
    blockReason=!enabled.load()?"disabled":!vrEnabled?"vr_inactive":!source.allowed?"hands_inactive":
        !source.tracking.present||!source.tracking.mounted?"headset_not_worn":
        !sample.head.valid||!sample.controller.valid?"tracking_stale":
        source.player!=native.player||now-source.contextTick>100?"animation_context_stale":
        !native.gameplay?"gameplay_blocked":!native.capable?native.reason:
        !sample.allowed?"native_camera_mode":!geometry.valid?"invalid_pose":
        geometry.angleDegrees>configuration.enterAngleDegrees?"look_along_barrel":
        geometry.distanceMeters>configuration.enterDistanceMeters?"too_far":
        !geometry.enter?"eye_outside_optic":"hold_near_eye";
    if(scopeConfigPath[0]&&(profileWeapon!=native.weapon||profilePlayer!=native.player||profileType!=native.weaponType)) {
        configuration=baseConfiguration;wchar_t section[40];swprintf(section,40,L"Scope_%d",native.weaponType);
        const int up=GetPrivateProfileIntW(section,L"OpticOffsetUpCentimeters",int(configuration.opticOffsetUpMeters*100),scopeConfigPath);
        const int forward=GetPrivateProfileIntW(section,L"OpticOffsetForwardCentimeters",int(configuration.opticOffsetForwardMeters*100),scopeConfigPath);
        if(up>=-30&&up<=30)configuration.opticOffsetUpMeters=up/100.f;
        if(forward>=-30&&forward<=50)configuration.opticOffsetForwardMeters=forward/100.f;
        engine=HandsScopeLogic::Engine(configuration);profileWeapon=native.weapon;profilePlayer=native.player;profileType=native.weaponType;
    }
    const bool immersive=optionsReader().immersiveScope!=0;
    if(immersive!=lastImmersive){manualWanted=false;scopeButtonArmed=false;scopeButtonDown=false;engine.Reset();lastImmersive=immersive;}
    const auto& hand=source.tracking.hands[source.hand];
    const bool selecting=(source.tracking.hands[Hands::Left].buttons&0x300u)!=0;
    if(immersive){manualWanted=false;scopeButtonArmed=false;scopeButtonDown=false;}
    else if(!source.allowed||!hand.inputValid||now-hand.pose.tick>100) {manualWanted=false;scopeButtonArmed=false;scopeButtonDown=false;}
    else if(selecting){scopeButtonArmed=false;scopeButtonDown=false;}
    else {
        if(std::fabs(hand.stick[1])<.25f){scopeButtonArmed=true;scopeButtonDown=false;}
        if(scopeButtonArmed&&hand.stick[1]>.75f&&!scopeButtonDown){
            manualWanted=!manualWanted;
            scopeButtonDown=true;
        }
    }
    bool want=immersive?engine.Tick(sample,now):(manualWanted&&sample.allowed&&geometry.valid);
    if(!immersive){
        if(!sample.allowed||!geometry.valid)manualWanted=false;
        else blockReason=want?"manual_scope":"stick_up_to_scope";
    }
    if(waitForLower&&immersive) {
        blockReason="lower_after_manual_exit";
        if(geometry.valid&&!geometry.stay)waitForLower=false;
        engine.Reset();want=false;
    }
    if(owned.load()&&want)blockReason="active";
    desired=want;
    const bool managed=enabled.load()&&vrEnabled&&source.allowed&&source.player==native.player;
    const auto transition=HandsScopeLogic::DecideTransition(native.scope,owned.load(),want,managed);
    if(transition==HandsScopeLogic::Transition::Exit&&!owned.load()){
        // Context() has verified the current player's exact scope strategy and
        // an ordinary predecessor. Recover a late native restore using the
        // same physical intent as an optic entered by VR, without a new push.
        if(!native.rawItem&&!emptyExitSafe){ClearView();engine.Reset();desired=false;return;}
        transitionPlayer=native.player;transitionHand=native.hand;
        popMode(reinterpret_cast<void*>(camera),0);transitionPlayer=0;transitionHand=Hands::Right;
        ++exited;ClearView();engine.Reset();desired=false;eligible=false;blockReason="native_scope_intent_exit";return;
    }
    if(owned.load()&&(!want||ownedWeapon!=native.weapon)) {
        // Only unwind the exact created/adopted optical stack. Scripted
        // takeovers and other players retain their native camera transitions.
        if(native.scope&&camera==ownedCamera&&native.player==ownedPlayer) {
            // With the validated null-item branch enabled, holster/drop can
            // unwind immediately. If that patch failed, retain the old gate.
            if(!native.rawItem&&!emptyExitSafe) {ClearView();engine.Reset();desired=false;return;}
            popMode(reinterpret_cast<void*>(camera),0);++exited;
        }
        const bool latch=ownedPlayer==native.player&&(!native.weapon||ownedWeapon==native.weapon)&&ownedHand==native.hand&&(!sample.allowed||native.stackChanged);
        Forget();engine.Reset();desired=false;waitForLower=latch;return;
    }
    if(transition==HandsScopeLogic::Transition::Adopt){
        ownedCamera=camera;ownedPlayer=native.player;ownedWeapon=native.weapon;ownedHand=native.hand;
        std::memcpy(ownedStack,lastStack+1,sizeof(ownedStack));owned=true;blockReason="native_scope_adopted";
    }
    if(transition==HandsScopeLogic::Transition::Enter&&native.normal) {
        const int expectedStack[4]={native.mode,lastStack[1],lastStack[2],lastStack[3]};
        transitionPlayer=native.player;transitionHand=native.hand;
        pushMode(reinterpret_cast<void*>(camera),3);
        transitionPlayer=0;transitionHand=Hands::Right;
        int mode=0,previous=0;std::uintptr_t strategy=0,expected=0;
        if(Read(camera+0xD0,mode)&&mode==3&&Read(camera+0xD4,previous)&&previous==native.mode&&
           Read(camera+0x98,strategy)&&Read(camera+0x9C,expected)&&strategy==expected) {
            ownedCamera=camera;ownedPlayer=native.player;ownedWeapon=native.weapon;ownedHand=native.hand;owned=true;++entered;
            std::memcpy(ownedStack,expectedStack,sizeof(ownedStack));
        } else {++rejected;engine.Reset();desired=false;}
    }
    if(owned.load()&&sample.allowed)PublishView(source,now,native.weapon);else ClearView();
}
float Centimeters(const wchar_t* path,const wchar_t* key,int fallback,int minimum,int maximum) {
    const int value=GetPrivateProfileIntW(L"Scope",key,fallback,path);
    return (value>=minimum&&value<=maximum?value:fallback)/100.f;
}
}

bool Install(std::uintptr_t exeBase,const wchar_t* path) {
    if(installed.load())return executable==exeBase;
    executable=exeBase;
    constexpr unsigned char pushSignature[]={0x56,0x8B,0xF1,0xE8,0xB8,0xEC,0xFF,0xFF,0x8B,0x8E,0xD8,0,0,0};
    constexpr unsigned char popSignature[]={0x8B,0x44,0x24,4,0x83,0xEC,0x30,0x85,0xC0,0x56,0x8B,0xF1};
    constexpr unsigned char scopeSignature[]={0x8A,0x81,0xE2,0,0,0,0xC3};
    constexpr unsigned char fireSignature[]={0x8A,0x81,0xE0,0,0,0,0xC3};
    constexpr unsigned char normalScope[]={0x8B,0x81,0x78,1,0,0,0x85,0xC0,0x0F,0x95,0xC0,0xC3};
    constexpr unsigned char customScope[]={0x8B,0x81,0xB0,1,0,0,0x85,0xC0,0x75,0x0C,0xF6,0x81,0xBC,1,0,0,4,0x75,3,0x32,0xC0,0xC3,0xB0,1,0xC3};
    if(!exeBase||!Signature(kPush,pushSignature,sizeof(pushSignature))||!Signature(kPop,popSignature,sizeof(popSignature))||
        !Signature(0x10F440,scopeSignature,sizeof(scopeSignature))||!Signature(0x10F450,fireSignature,sizeof(fireSignature))||
        !Signature(0x24A000,normalScope,sizeof(normalScope))||!Signature(0x24A740,customScope,sizeof(customScope)))return false;
    configuration.sphericalProximity=GetPrivateProfileIntW(L"Scope",L"ActivationSphere",1,path)!=0;
    configuration.enterDistanceMeters=Centimeters(path,L"EnterDistanceCentimeters",30,3,60);
    configuration.exitDistanceMeters=Centimeters(path,L"ExitDistanceCentimeters",40,3,90);
    if(configuration.exitDistanceMeters<configuration.enterDistanceMeters)
        configuration.exitDistanceMeters=configuration.enterDistanceMeters+.09f;
    configuration.enterVerticalMeters=Centimeters(path,L"EnterVerticalCentimeters",11,3,40);
    configuration.exitVerticalMeters=Centimeters(path,L"ExitVerticalCentimeters",18,3,50);
    if(configuration.exitVerticalMeters<configuration.enterVerticalMeters)configuration.exitVerticalMeters=configuration.enterVerticalMeters;
    configuration.eyeReliefMeters=Centimeters(path,L"EyeReliefCentimeters",6,1,20);
    configuration.opticOffsetUpMeters=Centimeters(path,L"OpticOffsetUpCentimeters",8,-30,30);
    configuration.opticOffsetForwardMeters=Centimeters(path,L"OpticOffsetForwardCentimeters",0,-30,50);
    configuration.enterLateralToleranceMeters=Centimeters(path,L"EnterLateralToleranceCentimeters",8,0,20);
    configuration.exitLateralToleranceMeters=Centimeters(path,L"ExitLateralToleranceCentimeters",11,0,25);
    if(configuration.exitLateralToleranceMeters<configuration.enterLateralToleranceMeters)
        configuration.exitLateralToleranceMeters=configuration.enterLateralToleranceMeters;
    configuration.facePenetrationToleranceMeters=Centimeters(path,L"FacePenetrationToleranceCentimeters",3,0,5);
    const int enterAngle=GetPrivateProfileIntW(L"Scope",L"EnterAngleDegrees",30,path);
    const int exitAngle=GetPrivateProfileIntW(L"Scope",L"ExitAngleDegrees",45,path);
    configuration.enterAngleDegrees=enterAngle>=5&&enterAngle<=45?float(enterAngle):20.f;
    configuration.exitAngleDegrees=exitAngle>=configuration.enterAngleDegrees&&exitAngle<=85?float(exitAngle):
        configuration.enterAngleDegrees+10.f;
    configuration.enterDelayMs=GetPrivateProfileIntW(L"Scope",L"EnterDelayMilliseconds",120,path);
    configuration.exitDelayMs=GetPrivateProfileIntW(L"Scope",L"ExitDelayMilliseconds",180,path);
    if(configuration.enterDelayMs>2000)configuration.enterDelayMs=120;
    if(configuration.exitDelayMs>2000)configuration.exitDelayMs=180;
    baseConfiguration=configuration;wcsncpy(scopeConfigPath,path,MAX_PATH-1);
    engine=HandsScopeLogic::Engine(configuration);
    pushMode=reinterpret_cast<PushMode>(GameAddress::At(exeBase,kPush));popMode=reinterpret_cast<PushMode>(GameAddress::At(exeBase,kPop));
    auto module=GetModuleHandleW(L"BloodMoneyCamera.dll");
    auto bridge=module?reinterpret_cast<CameraScope::RegisterUpdate>(
        GetProcAddress(module,"BloodMoneyCamera_RegisterScopeUpdate")):nullptr;
    auto transitions=module?reinterpret_cast<CameraScopeTransition::Register>(
        GetProcAddress(module,"BloodMoneyCamera_RegisterScopeTransition")):nullptr;
    // CameraPolicy owns this native setter. A second MinHook detour here used
    // to fail its signature check silently, leaving reload cancellation idle.
    if(!transitions||!transitions(CameraScopeTransition::Version,ReloadReplacement)||
       !bridge||!bridge(CameraScope::Version,Update,ReadView))return false;
    emptyExitSafe=AllowEmptyScopeExit();
    leftScopeHooks=InstallLeftScope();
    const unsigned char resolvePrefix[]{0xA1,0xC0,0xA0,0x8B,0,0x85,0xC0,0x75,1};
    const unsigned char attachPrefix[]{0x53,0x8B,0x5C,0x24,8,0x56,0x57,0x53,0x8B,0xF1};
    const unsigned char itemTypePrefix[]{0x56,0x8B,0x74,0x24,0x08,0x85,0xF6,0x0F,0x84,0xB8,0,0,0,0x8B,0x06};
    if(Signature(0x2186E0,itemTypePrefix,sizeof(itemTypePrefix)))
        binocularItemType=reinterpret_cast<ItemType>(GameAddress::At(exeBase,0x2186E0));
    if(Signature(0xE5BE0,resolvePrefix,sizeof(resolvePrefix))&&Signature(0x200760,attachPrefix,sizeof(attachPrefix))){
        resolveItem=reinterpret_cast<ResolveItem>(GameAddress::At(exeBase,0xE5BE0));attachItem=reinterpret_cast<AttachItem>(GameAddress::At(exeBase,0x200760));
    }
    #if !defined(HANDS_SCOPE_TEST)
    binocularRightHooks=InstallRightBinocular();
#endif
    const auto binocularDistance=[&](const wchar_t* key,float fallback){
        wchar_t text[32]{};GetPrivateProfileStringW(L"Scope",key,L"",text,32,path);wchar_t* end=nullptr;
        const float value=std::wcstof(text,&end)*.01f;
        return end!=text&&!*end&&std::isfinite(value)&&value>=.15f&&value<=.6f?value:fallback;
    };
    binocularEnterDistance=binocularDistance(L"BinocularEnterDistanceCm",.34f);
    binocularExitDistance=std::max(binocularEnterDistance+.04f,binocularDistance(L"BinocularExitDistanceCm",.42f));
    physicalBinocular=GetPrivateProfileIntW(L"Scope",L"PhysicalBinocular",1,path)!=0;
    enabled=GetPrivateProfileIntW(L"Scope",L"Enabled",1,path)!=0;
    installed=true;return true;
}
void PublishTracking(const Hands::TrackingFrame& frame,bool allowed,bool selectionAllowed) {
    AcquireSRWLockExclusive(&inputLock);input.tracking=frame;input.allowed=allowed;input.selectionAllowed=selectionAllowed;ReleaseSRWLockExclusive(&inputLock);
}
void PublishContext(const HandsGame::Context& context,const Hands::Pose& reference,
                    float scale,float headOffsetUp,float headOffsetForward,
                    const Hands::TrackingFrame* captured,const float* gunForward,const float* gunUp,bool supported,const float* leftForward,const float* leftUp) {
    AcquireSRWLockExclusive(&inputLock);
    input.player=context.player;input.contextTick=GetTickCount();input.scale=scale;
    std::memcpy(input.body,context.bodyBasis,sizeof(input.body));
    std::memcpy(input.reference,reference.rotation,sizeof(input.reference));
    for(int axis=0;axis<3;++axis)input.head[axis]=context.headPosition[axis]+scale*(
        headOffsetUp*context.bodyBasis[3+axis]+headOffsetForward*context.bodyBasis[axis]);
    input.gunFrameValid=input.leftGunFrameValid=false;
    input.supported=supported;input.captured=captured?*captured:input.tracking;
    double mapping[9]{};
    if(captured&&HandsMath::TrackingToWorld(context.bodyBasis,reference.rotation,mapping)){
        for(unsigned h=0;h<2;++h){
            const auto* forward=h==Hands::Right?gunForward:leftForward;
            const auto* up=h==Hands::Right?gunUp:leftUp;
            if(!forward||!up||!HandsMath::Detail::Finite(forward,3)||!HandsMath::Detail::Finite(up,3))continue;
            auto& controller=h==Hands::Right?input.gunController:input.leftGunController;
            auto& valid=h==Hands::Right?input.gunFrameValid:input.leftGunFrameValid;
            controller=captured->hands[h].pose;
            const float right[3]{up[1]*forward[2]-up[2]*forward[1],up[2]*forward[0]-up[0]*forward[2],up[0]*forward[1]-up[1]*forward[0]};
            for(int axis=0;axis<3;++axis)for(int column=0;column<3;++column){
                double value=0;for(int world=0;world<3;++world)value+=mapping[world*3+axis]*(column==0?right[world]:column==1?up[world]:-forward[world]);
                controller.rotation[axis*3+column]=static_cast<float>(value);
            }
            valid=HandsMath::Detail::Orthonormal(controller.rotation,true);
        }
    }
    ReleaseSRWLockExclusive(&inputLock);
}
std::uint32_t ScopedRifleGeometry(std::uint32_t* item){
    AcquireSRWLockShared(&viewLock);
    const bool active=renderView.valid&&GetTickCount()-renderView.tick<=100;
    const auto geometry=active?scopedRifle[0]:0;
    if(item)*item=active?scopedRifle[1]:0;
    ReleaseSRWLockShared(&viewLock);
    return geometry;
}
Stats Snapshot() {
    return {installed.load(),enabled.load(),owned.load(),eligible.load(),desired.load(),
        eyeDistance.load(),alignment.load(),entered.load(),exited.load(),rejected.load(),
        blockReason.load(),updates.load(),contextRejected.load(),eligibleTicks.load(),cameraMode.load(),
        {reportedStack[0].load(),reportedStack[1].load(),reportedStack[2].load(),reportedStack[3].load(),reportedStack[4].load(),reportedStack[5].load()},
        reportedWeaponType.load(),reportedHand.load(),reportedCapable.load()};
}
}
