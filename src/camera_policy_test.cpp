#include "camera_policy.cpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>

namespace {
unsigned bonesCalls=0;int bonesPass=-1;
void __cdecl MockBones(int pass){++bonesCalls;bonesPass=pass;}
unsigned renderCalls=0;
void __cdecl MockBoneRender(int pass,CameraBones::Convert next){
    ++renderCalls;next(pass);
}
void __cdecl OtherBoneRender(int,CameraBones::Convert){}
unsigned nativeCalls=0,updateCalls=0;
bool eligible=true;
void* lastTickCamera=nullptr;
unsigned requiredUpdateCount=0;
bool initializeOnTick=false,reenterOnSet=false;
int tickMode=-1;
void __attribute__((thiscall)) MockSetter(void* camera,int mode) {
    assert(CameraPolicy::NativeTransitionInProgress());
    assert(updateCalls>=requiredUpdateCount);
    ++nativeCalls;
    if(reenterOnSet){
        reenterOnSet=false;const auto before=nativeCalls;
        UpdateHook(camera,nullptr);
        assert(nativeCalls==before); // A callback during SetMode cannot force recursively.
    }
    auto* bytes=static_cast<unsigned char*>(camera);
    std::memcpy(bytes+0xD0,&mode,sizeof(mode));
    if(mode==1||mode==2)std::memcpy(bytes+0x98,bytes+(mode==1?0xA4:0xA0),sizeof(void*));
}
void __attribute__((thiscall)) MockUpdate(void* camera) {
    lastTickCamera=camera;++updateCalls;
    auto* bytes=static_cast<unsigned char*>(camera);
    if(initializeOnTick){
        initializeOnTick=false;bytes[0x21]=kReadyStatus;bytes[0xC4]=1;
        std::memcpy(bytes+0x98,bytes+0xA4,sizeof(void*));
    }
    if(tickMode>=0){std::memcpy(bytes+0xD0,&tickMode,sizeof(tickMode));tickMode=-1;}
}
bool __attribute__((thiscall)) MockEligible(void*) {return eligible;}
void Put(std::uintptr_t address,std::uintptr_t value) {std::memcpy(reinterpret_cast<void*>(address),&value,sizeof(value));}
void Mode(std::uintptr_t camera,int value) {
    std::memcpy(reinterpret_cast<void*>(camera+0xD0),&value,sizeof(value));
    if(value==1||value==2)std::memcpy(reinterpret_cast<void*>(camera+0x98),reinterpret_cast<void*>(camera+(value==1?0xA4:0xA0)),sizeof(void*));
}
int Mode(std::uintptr_t camera) {int value=0;std::memcpy(&value,reinterpret_cast<void*>(camera+0xD0),sizeof(value));return value;}
unsigned scopeCalls=0;
std::uintptr_t expectedScopeCamera=0;
BOOL expectedScopeEnabled=FALSE;
int expectedScopeMode=-1,scopeSetMode=-1;
bool scopeReenter=false;
void __cdecl MockScopeUpdate(std::uintptr_t camera,BOOL vrEnabled) {
    assert(camera==expectedScopeCamera&&vrEnabled==expectedScopeEnabled);
    assert(updateCalls>=requiredUpdateCount&&Mode(camera)==expectedScopeMode);
    assert(CameraPolicy::NativeTransitionInProgress());
    ++scopeCalls;
    const auto beforeScope=scopeCalls,beforeNative=nativeCalls;
    const auto beforeForced=forced.load();
    if(scopeReenter){
        scopeReenter=false;const auto beforeUpdate=updateCalls;
        UpdateHook(reinterpret_cast<void*>(camera),nullptr);
        assert(updateCalls==beforeUpdate+1&&scopeCalls==beforeScope&&nativeCalls==beforeNative&&forced==beforeForced);
    }
    if(scopeSetMode>=0)SetterHook(reinterpret_cast<void*>(camera),nullptr,scopeSetMode);
    assert(scopeCalls==beforeScope); // Native setters may tick without repeating the callback.
}
unsigned transitionCalls=0;
std::uintptr_t expectedTransitionCamera=0,expectedTransitionCaller=0;
int expectedTransitionMode=0,replacementTransitionMode=0;
bool transitionReenter=false;
int __cdecl MockScopeTransition(std::uintptr_t camera,int mode,std::uintptr_t caller) {
    assert(camera==expectedTransitionCamera&&mode==expectedTransitionMode&&caller==expectedTransitionCaller);
    assert(CameraPolicy::NativeTransitionInProgress());
    ++transitionCalls;
    if(transitionReenter){
        transitionReenter=false;const auto beforeNative=nativeCalls,beforeScope=scopeCalls;
        UpdateHook(reinterpret_cast<void*>(camera),nullptr);
        assert(nativeCalls==beforeNative&&scopeCalls==beforeScope);
    }
    return replacementTransitionMode;
}
int __cdecl OtherScopeTransition(std::uintptr_t,int mode,std::uintptr_t){return mode;}
}

int main() {
    // Dedicated test buffers: no calls or writes into the actual game process.
    auto* executable=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x421000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    assert(executable);const auto base=reinterpret_cast<std::uintptr_t>(executable);
    unsigned char dataStorage[0x6A00]{},hitmanStorage[0x1500]{},cameraStorage[0x150]{},secondCameraStorage[0x150]{};
    unsigned char geometryStorage[0x200]{},menuStorage[0x10]{},guiStorage[0x400]{},systemStorage[0x200]{},engineStorage[0x200]{};
    const auto data=reinterpret_cast<std::uintptr_t>(dataStorage),hitman=reinterpret_cast<std::uintptr_t>(hitmanStorage);
    const auto camera=reinterpret_cast<std::uintptr_t>(cameraStorage),secondCamera=reinterpret_cast<std::uintptr_t>(secondCameraStorage);
    const auto geometry=reinterpret_cast<std::uintptr_t>(geometryStorage),menu=reinterpret_cast<std::uintptr_t>(menuStorage);
    const auto gui=reinterpret_cast<std::uintptr_t>(guiStorage),system=reinterpret_cast<std::uintptr_t>(systemStorage);
    const auto engine=reinterpret_cast<std::uintptr_t>(engineStorage);
    assert(!CameraPolicy::Install(base)); // Unsupported entries fail before hook creation.
    assert(!CameraPolicy::RegisterBoneRender(CameraBones::Version,MockBoneRender));
    assert(!CameraPolicy::RegisterScopeTransition(CameraScopeTransition::Version,MockScopeTransition));
    std::memcpy(executable+kFirstPersonBonesRva,kFirstPersonBonesSignature,sizeof(kFirstPersonBonesSignature));
    std::memcpy(executable+kUpdateRva,kUpdateSignature,sizeof(kUpdateSignature));
    std::memcpy(executable+kSetterRva,kSetterSignature,sizeof(kSetterSignature));
    std::memcpy(executable+kCanFirstPersonRva,kCanFirstPersonSignature,sizeof(kCanFirstPersonSignature));
    std::memcpy(executable+kManualToggleReturnRva-7,kToggleSignature,sizeof(kToggleSignature));
    assert(MH_Initialize()==MH_OK);assert(CameraPolicy::Install(base));
    // Exercise the real MinHook trampoline for the new tick's exact first eight
    // bytes, including its relative CALL to the base camera tick. Replace only
    // that test function's body after the relocated prefix with POP ESI / RET.
    // The base tick's test entry forwards to MockUpdate with ECX unchanged.
    auto* baseTick=executable+0x192F50;baseTick[0]=0xE9;
    const auto baseDisplacement=static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(&MockUpdate)-(base+0x192F50+5));
    std::memcpy(baseTick+1,&baseDisplacement,sizeof(baseDisplacement));
    executable[kUpdateRva+8]=0x5E;executable[kUpdateRva+9]=0xC3;
    FlushInstructionCache(GetCurrentProcess(),executable,0x421000);
    originalSetMode=MockSetter;canFirstPerson=MockEligible;
    Put(base+0x42083C,data);Put(base+0x420820,system);Put(system+0xB8,engine);
    Put(data+0xA40,hitman);Put(hitman+0xB50,camera);Put(data+0x6978,geometry);
    Put(data+0xA1C,menu);Put(menu+4,gui);
    Put(geometry+4,geometry+0x40);
    for(auto candidate:{camera,secondCamera}){
        Put(candidate,base+kControllerVtableRva);Put(candidate+0x24,geometry);
        Put(candidate+0xA0,geometry+0x80);Put(candidate+0xA4,geometry+0xC0);Mode(candidate,1);
        reinterpret_cast<unsigned char*>(candidate)[0x21]=kReadyStatus;
        reinterpret_cast<unsigned char*>(candidate)[0xC4]=1;
    }
    // Requiem: pose buffer exists before its bone-ID lookup is available.
    // Enter through the installed cdecl detour, then restore native processing.
    unsigned char modelStorage[0x300]{},lookupStorage[4]{0,1,2,3};
    const auto model=reinterpret_cast<std::uintptr_t>(modelStorage);
    Put(data+0xA20,hitman);Put(hitman+0x6C,model);Put(model+0x294,geometry);
    originalFirstPersonBones=MockBones;
    const auto convert=reinterpret_cast<FirstPersonBones>(executable+kFirstPersonBonesRva);
    convert(1);assert(bonesCalls==0);
    Put(model+0xC,1);convert(0);assert(bonesCalls==0); // Unreadable lookup.
    Put(model+0xC,reinterpret_cast<std::uintptr_t>(lookupStorage));
    convert(1);assert(bonesCalls==1&&bonesPass==1);
    convert(0);assert(bonesCalls==2&&bonesPass==0);
    Put(model+0x294,0);Put(model+0xC,0);
    convert(0);assert(bonesCalls==3); // Preserve native no-pose early return.
    Put(data+0xA20,0);convert(1);assert(bonesCalls==4);
    assert(!CameraPolicy::RegisterBoneRender(CameraBones::Version+1,MockBoneRender));
    assert(!CameraPolicy::RegisterBoneRender(CameraBones::Version,nullptr));
    assert(CameraPolicy::RegisterBoneRender(CameraBones::Version,MockBoneRender));
    assert(CameraPolicy::RegisterBoneRender(CameraBones::Version,MockBoneRender));
    assert(!CameraPolicy::RegisterBoneRender(CameraBones::Version,OtherBoneRender));
    Put(data+0xA20,hitman);Put(model+0x294,geometry);Put(model+0xC,0);
    convert(0);assert(bonesCalls==4&&renderCalls==0); // Requiem guard precedes the mirror callback.
    Put(model+0xC,reinterpret_cast<std::uintptr_t>(lookupStorage));
    convert(1);assert(bonesCalls==5&&renderCalls==1&&bonesPass==1);
    Put(model+0xC,0);GuardedFirstPersonBones(0);assert(bonesCalls==5); // Temporary conversions retain guards.
    Put(model+0xC,reinterpret_cast<std::uintptr_t>(lookupStorage));
    CameraPolicy::SetVrEnabled(true);CameraPolicy::SetScopeUpdate(MockScopeUpdate);Mode(camera,3);
    const auto beforeScopedBones=bonesCalls,beforeScopedRender=renderCalls;
    for(unsigned recoil=0;recoil<12;++recoil){convert(recoil%2);GuardedFirstPersonBones(recoil%2);}
    assert(bonesCalls==beforeScopedBones&&renderCalls==beforeScopedRender&&Mode(camera)==3);
    // Both the outer callback and its native continuation defer conversion.
    // No mode pop/replace, recoil state or native firing state is changed.
    Mode(camera,2);convert(1);
    assert(bonesCalls==beforeScopedBones+1&&renderCalls==beforeScopedRender+1);
    Mode(camera,3);CameraPolicy::SetVrEnabled(false);convert(0);
    assert(bonesCalls==beforeScopedBones+2); // Ordinary non-VR scopes retain native processing.
    CameraPolicy::SetScopeUpdate(nullptr);Mode(camera,1);
    Put(model+0x294,0);Put(data+0xA20,0);
    unsigned char requiemLevel[0x680]{};const auto level=reinterpret_cast<std::uintptr_t>(requiemLevel);
    Put(data+0xA48,level);Put(level,base+0x3B074C);hitmanStorage[0x104D]=1;
    UpdateHook(reinterpret_cast<void*>(camera),nullptr);
    assert(Mode(camera)==1&&nativeCalls==0); // Never force the funeral/get-up camera to first person.
    const float maximum=190,health=1,motion[3]{10,20,30};
    std::memcpy(hitmanStorage+0xFA8,&maximum,sizeof(maximum));std::memcpy(hitmanStorage+0xFA4,&health,sizeof(health));
    std::memcpy(hitmanStorage+0x79C,motion,sizeof(motion));
    assert(CameraPolicy::RequestRequiemWake());
    float hp=0;std::memcpy(&hp,hitmanStorage+0xFA4,sizeof(hp));assert(hp==1); // Worker queues only.
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);
    std::memcpy(&hp,hitmanStorage+0xFA4,sizeof(hp));assert(hp==1); // Auxiliary tick cannot consume request.
    UpdateHook(reinterpret_cast<void*>(camera),nullptr);
    std::memcpy(&hp,hitmanStorage+0xFA4,sizeof(hp));assert(hp==190); // Game tick applies once.
    requiemLevel[0x5E5]=1;assert(!CameraPolicy::RequestRequiemWake());
    requiemLevel[0x5E5]=0;engineStorage[0xBC]=1;assert(!CameraPolicy::RequestRequiemWake());engineStorage[0xBC]=0;
    Put(data+0xA48,0);
    hitmanStorage[0x104D]=1;
    // A corpse can retain an eligible FPS controller. Never reacquire it.
    unsigned char deathModifier[0x310]{},deathRagdoll[0x220]{};
    Put(hitman+0x84,reinterpret_cast<std::uintptr_t>(deathModifier));
    Put(reinterpret_cast<std::uintptr_t>(deathModifier)+0x308,reinterpret_cast<std::uintptr_t>(deathRagdoll));
    float deadHealth=0;std::memcpy(hitmanStorage+0xFA4,&deadHealth,sizeof(deadHealth));deathRagdoll[0x21B]=1;
    UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(Mode(camera)==1&&nativeCalls==0);
    deathRagdoll[0x21B]=0;Put(hitman+0x84,0);
    // Invoke the installed detour through its actual x86 game-style thiscall.
    reinterpret_cast<UpdateCamera>(executable+kUpdateRva)(reinterpret_cast<void*>(camera));
    assert(Mode(camera)==1&&nativeCalls==0&&lastTickCamera==reinterpret_cast<void*>(camera));
    CameraPolicy::SetVrEnabled(true);
    // Mission initialization/removal cannot enter native SetMode cleanup.
    for(unsigned char status:{0,1,2,3,4,6,7}){
        cameraStorage[0x21]=status;UpdateHook(reinterpret_cast<void*>(camera),nullptr);
        assert(Mode(camera)==1&&nativeCalls==0);
    }
    cameraStorage[0x21]=kReadyStatus;
    Put(camera+0x98,0);UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(nativeCalls==0);
    Put(camera+0x98,geometry+0x80);UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(nativeCalls==0);
    Mode(camera,1);cameraStorage[0xC4]=0;UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(nativeCalls==0);
    cameraStorage[0xC4]=1;Put(geometry+4,0);UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(nativeCalls==0);
    Put(geometry+4,geometry+0x40);
    // Native tick finishes activation before policy reads readiness and forces.
    cameraStorage[0x21]=4;cameraStorage[0xC4]=0;Put(camera+0x98,0);
    initializeOnTick=true;requiredUpdateCount=updateCalls+1;reenterOnSet=true;
    UpdateHook(reinterpret_cast<void*>(camera),nullptr);requiredUpdateCount=0;
    assert(Mode(camera)==2&&nativeCalls==1&&forced==1&&!CameraPolicy::NativeTransitionInProgress());
    UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(nativeCalls==1);
    // Execute an x86 method-call stub with precisely the real toggle return RVA.
    auto* call=executable+kManualToggleReturnRva-7;call[0]=0x6A;call[1]=1;call[2]=0xE8;
    const auto displacement=static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(&SetterHook)-(base+kManualToggleReturnRva));
    std::memcpy(call+3,&displacement,sizeof(displacement));call[7]=0xC3;
    FlushInstructionCache(GetCurrentProcess(),call,8);
    using ManualCall=void (__attribute__((thiscall)) *)(void*);
    reinterpret_cast<ManualCall>(call)(reinterpret_cast<void*>(camera));
    assert(Mode(camera)==2&&nativeCalls==1&&blocked==1);
    // An internal scripted setter at another caller remains available.
    SetterHook(reinterpret_cast<void*>(camera),nullptr,7);assert(Mode(camera)==7&&nativeCalls==2);
    UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(Mode(camera)==7&&nativeCalls==2);
    Mode(camera,1);Put(camera+0xD4,2);UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(Mode(camera)==1);
    Put(camera+0xD4,0);hitmanStorage[0xFF5]=1;UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(Mode(camera)==1);
    hitmanStorage[0xFF5]=0;hitmanStorage[0x104D]=0;UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(Mode(camera)==1);
    hitmanStorage[0x104D]=1;hitmanStorage[0xB70]=1;UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(Mode(camera)==1);
    hitmanStorage[0xB70]=0;Put(gui+0x31C,1);UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(Mode(camera)==1);
    Put(gui+0x31C,0);engineStorage[0xBC]=1;UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(Mode(camera)==1);
    engineStorage[0xBC]=0;eligible=false;UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(Mode(camera)==1);
    eligible=true;UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(Mode(camera)==2);
    // A native tick's scripted takeover is observed after the original returns.
    Mode(camera,1);tickMode=7;const auto beforeTakeover=nativeCalls;
    UpdateHook(reinterpret_cast<void*>(camera),nullptr);assert(Mode(camera)==7&&nativeCalls==beforeTakeover);
    // Same player, replacement controller must acquire fresh restoration ownership.
    Put(hitman+0xB50,secondCamera);UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==2);
    CameraPolicy::SetVrEnabled(false);
    Mode(secondCamera,3);UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==3);
    Mode(secondCamera,2);UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==1&&restored==1);
    // An already-native first-person camera is not changed when VR is disabled.
    Mode(secondCamera,2);CameraPolicy::SetVrEnabled(true);UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);
    CameraPolicy::SetVrEnabled(false);UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==2&&restored==1);
    // Native callbacks remain under engine control even at the manual caller.
    CameraPolicy::SetVrEnabled(true);
    const auto beforeNestedSetter=nativeCalls;
    const auto beforeNestedBlocked=blocked.load();
    ++transitionDepth;reinterpret_cast<ManualCall>(call)(reinterpret_cast<void*>(secondCamera));--transitionDepth;
    assert(Mode(secondCamera)==1&&nativeCalls==beforeNestedSetter+1&&blocked==beforeNestedBlocked);
    CameraPolicy::SetVrEnabled(false);
    // The hands callback uses the native tick's completed camera state and
    // enters scope before normal first-person policy examines that state.
    ownedController=ownedHitman=0;Mode(secondCamera,1);
    CameraPolicy::SetScopeUpdate(&MockScopeUpdate);CameraPolicy::SetVrEnabled(true);
    expectedScopeCamera=secondCamera;expectedScopeEnabled=TRUE;expectedScopeMode=2;scopeSetMode=3;
    tickMode=2;scopeReenter=true;reenterOnSet=true;requiredUpdateCount=updateCalls+1;
    const auto beforeScopeNative=nativeCalls;
    const auto beforeScopeForced=forced.load();
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);requiredUpdateCount=0;
    assert(scopeCalls==1&&Mode(secondCamera)==3&&nativeCalls==beforeScopeNative+1&&forced==beforeScopeForced);
    assert(!CameraPolicy::NativeTransitionInProgress());
    // Disable still dispatches FALSE, allowing the backend to release its
    // native scope; the camera policy does not reacquire first-person ownership.
    CameraPolicy::SetVrEnabled(false);expectedScopeEnabled=FALSE;expectedScopeMode=3;scopeSetMode=1;
    requiredUpdateCount=updateCalls+1;
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);requiredUpdateCount=0;
    assert(scopeCalls==2&&Mode(secondCamera)==1&&nativeCalls==beforeScopeNative+2&&forced==beforeScopeForced);
    const auto beforeTransitionUpdates=updateCalls;
    ++transitionDepth;UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);--transitionDepth;
    assert(updateCalls==beforeTransitionUpdates+1&&scopeCalls==2&&!CameraPolicy::NativeTransitionInProgress());
    CameraPolicy::SetScopeUpdate(nullptr);
    CameraPolicy::SetVrEnabled(true);UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);
    assert(Mode(secondCamera)==2&&scopeCalls==2&&forced==beforeScopeForced+1);
    CameraPolicy::SetVrEnabled(false);UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==1);
    CameraPolicy::SetFullBody(true);CameraPolicy::SetVrEnabled(true);
    eligible=false; // Rejecting entry to first person must not block its exit.
    Mode(secondCamera,2);UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==1);
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==1);
    eligible=true;
    CameraPolicy::SetVrEnabled(false);UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==2);
    CameraPolicy::SetVrEnabled(true);Mode(secondCamera,7);const auto scriptCalls=nativeCalls;
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==7&&nativeCalls==scriptCalls);
    CameraPolicy::SetFullBody(false);CameraPolicy::SetVrEnabled(false);
    CameraPolicy::SetScopeUpdate(nullptr);ownedController=ownedHitman=0;
    CameraPolicy::SetVrEnabled(true);Mode(secondCamera,1);hitmanStorage[0xFF5]=1;eligible=false;
    const auto nativeActionCalls=nativeCalls;
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(nativeCalls==nativeActionCalls);
    // A forced native action owns its mode for the entire animation. In
    // particular clothes change asserts that native IsFirstPerson is false.
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==1&&nativeCalls==nativeActionCalls);
    Mode(secondCamera,1);hitmanStorage[0x88]=1;UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);
    assert(Mode(secondCamera)==1&&nativeCalls==nativeActionCalls);hitmanStorage[0x88]=0;
    Mode(secondCamera,7);UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==7);
    const auto actionStrategy=reinterpret_cast<std::uintptr_t>(secondCameraStorage)+0x120;
    std::memcpy(secondCameraStorage+0xA8,&actionStrategy,sizeof(actionStrategy));
    std::memcpy(secondCameraStorage+0x98,&actionStrategy,sizeof(actionStrategy));Mode(secondCamera,4);
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==4&&nativeCalls==nativeActionCalls);
    Mode(secondCamera,1);secondCameraStorage[0x21]=4;UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==1);
    secondCameraStorage[0x21]=5;hitmanStorage[0xFF5]=0;eligible=true;
    unsigned char activeManager[8]{},activeAction[0x10]{};
    Put(hitman+0x17C,reinterpret_cast<std::uintptr_t>(activeManager));
    Put(reinterpret_cast<std::uintptr_t>(activeManager)+4,reinterpret_cast<std::uintptr_t>(activeAction));
    Put(reinterpret_cast<std::uintptr_t>(activeAction),base+0x39275C);
    Put(reinterpret_cast<std::uintptr_t>(activeAction)+0xC,hitman);
    const auto activeCalls=nativeCalls;
    eligible=false; // The native CanFirstPerson contract, FF5 and toggle guards own eligibility.
    for(unsigned id:{0x10000002u,0x10000005u,0x1000000Fu}){
        Put(reinterpret_cast<std::uintptr_t>(activeAction)+4,id);
        for(unsigned n=0;n<10;++n)UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);
        assert(Mode(secondCamera)==1&&nativeCalls==activeCalls);
    }
    eligible=true;Put(reinterpret_cast<std::uintptr_t>(activeAction)+4,6u);
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==2);
    // A residual generic action object must not pin the camera in console mode
    // once the native game explicitly permits first person again.
    Put(hitman+0x17C,0);
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==2);
    // A list/pause leaves VR requested; it must not restore third person.
    const auto listCalls=nativeCalls;Put(gui+0x31C,1);engineStorage[0xBC]=1;
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==2&&nativeCalls==listCalls);
    Put(gui+0x31C,0);engineStorage[0xBC]=0;
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==2&&nativeCalls==listCalls);
    // Native mode takeover relinquishes our restoration ownership, so turning
    // VR off during an action cannot restore an obsolete mode or first person.
    Mode(secondCamera,1);hitmanStorage[0xFF5]=1;
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(!ownedController&&nativeCalls==listCalls);
    CameraPolicy::SetVrEnabled(false);UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);
    assert(Mode(secondCamera)==1&&nativeCalls==listCalls);
    // Only a previously observed shield lease can restore observation mode.
    CameraPolicy::SetVrEnabled(true);eligible=true;Put(engine+0x90,geometry);Put(gui+0x31C,0);
    unsigned char shieldVictim[0xA00]{},shieldTable[0x124]{},actionManager[8]{};
    Put(hitman+0x17C,reinterpret_cast<std::uintptr_t>(actionManager));Put(hitman+0x1050,reinterpret_cast<std::uintptr_t>(shieldVictim));
    Put(reinterpret_cast<std::uintptr_t>(shieldVictim),reinterpret_cast<std::uintptr_t>(shieldTable));
    Put(reinterpret_cast<std::uintptr_t>(shieldTable)+0x120,base+0xE7770);shieldVictim[0x9D9]=4;
    Put(hitman+0xB64,0x2000);Mode(secondCamera,4);Put(secondCamera+0x98,actionStrategy);hitmanStorage[0xFF5]=1;
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==4&&shieldPlayer==hitman);
    Put(hitman+0x1050,0);Put(hitman+0xB64,0);shieldVictim[0x9D9]=0;
    UpdateHook(reinterpret_cast<void*>(secondCamera),nullptr);assert(Mode(secondCamera)==2&&!hitmanStorage[0xFF5]);
    assert(updateCalls>0&&!CameraPolicy::NativeTransitionInProgress());
    // Install/register through the real single MinHook owner, then enter the
    // native setter at its patched EXE address. Directly invoking the scope
    // policy alone misses a competing-hook installation failure in a real game.
    assert(!CameraPolicy::RegisterScopeTransition(CameraScopeTransition::Version+1,MockScopeTransition));
    assert(!CameraPolicy::RegisterScopeTransition(CameraScopeTransition::Version,nullptr));
    unsigned char setterHook[8]{};std::memcpy(setterHook,executable+kSetterRva,sizeof(setterHook));
    assert(setterHook[0]==0xE9);
    assert(CameraPolicy::RegisterScopeTransition(CameraScopeTransition::Version,MockScopeTransition));
    assert(CameraPolicy::RegisterScopeTransition(CameraScopeTransition::Version,MockScopeTransition));
    assert(!CameraPolicy::RegisterScopeTransition(CameraScopeTransition::Version,OtherScopeTransition));
    assert(!std::memcmp(setterHook,executable+kSetterRva,sizeof(setterHook)));
    auto* nativeCall=executable+0x300100;
    nativeCall[0]=0x6A;nativeCall[1]=3;nativeCall[2]=0xE8;
    const auto setterDisplacement=static_cast<std::int32_t>((base+kSetterRva)-(base+0x300107));
    std::memcpy(nativeCall+3,&setterDisplacement,sizeof(setterDisplacement));nativeCall[7]=0xC3;
    FlushInstructionCache(GetCurrentProcess(),nativeCall,8);
    expectedTransitionCamera=secondCamera;expectedTransitionCaller=base+0x300107;
    expectedTransitionMode=3;replacementTransitionMode=2;transitionReenter=true;reenterOnSet=true;
    Mode(secondCamera,2);const auto beforeFilteredNative=nativeCalls;
    reinterpret_cast<ManualCall>(nativeCall)(reinterpret_cast<void*>(secondCamera));
    assert(Mode(secondCamera)==2&&transitionCalls==1&&nativeCalls==beforeFilteredNative+1);
    assert(!CameraPolicy::NativeTransitionInProgress());
    // Scripted/non-optical modes pass through. Internal CameraPolicy changes
    // bypass the external-native filter and cannot masquerade as reload calls.
    nativeCall[1]=7;expectedTransitionMode=replacementTransitionMode=7;
    FlushInstructionCache(GetCurrentProcess(),nativeCall,8);
    reinterpret_cast<ManualCall>(nativeCall)(reinterpret_cast<void*>(secondCamera));
    assert(Mode(secondCamera)==7&&transitionCalls==2&&nativeCalls==beforeFilteredNative+2);
    NativeSetMode(reinterpret_cast<void*>(secondCamera),1);
    assert(Mode(secondCamera)==1&&transitionCalls==2&&!CameraPolicy::NativeTransitionInProgress());
    assert(MH_Uninitialize()==MH_OK);VirtualFree(executable,0,MEM_RELEASE);
    std::printf("Camera policy x86 ABI, load/unload readiness, original-tick/scope order, scope disable cleanup, reentrancy, toggle caller, script/stack preservation, restoration and controller replacement: PASS (%u updates).\n",updateCalls);
    return 0;
}
