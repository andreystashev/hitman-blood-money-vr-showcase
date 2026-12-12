#define HANDS_SCOPE_TEST
#include "hands_scope.cpp"
#include "../../src/optic_render.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <memory>

namespace HandsAim {
unsigned scopedAimPublishes=0;Ray scopedAim{};
bool PublishScopeAim(uintptr_t,uintptr_t,unsigned,const Ray& ray,unsigned long){++scopedAimPublishes;scopedAim=ray;return true;}
}

namespace {
void Require(bool value,const char* message) {
    if(!value) {std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}
}
template<class T> void Put(void* target,unsigned offset,const T& value) {
    std::memcpy(static_cast<unsigned char*>(target)+offset,&value,sizeof(value));
}
template<class T> T Get(const void* source,unsigned offset) {
    T result{};std::memcpy(&result,static_cast<const unsigned char*>(source)+offset,sizeof(result));return result;
}
void Pointer(void* target,unsigned offset,const void* object) {
    Put(target,offset,reinterpret_cast<std::uintptr_t>(object));
}
bool Close(float a,float b) {return std::isfinite(a)&&std::isfinite(b)&&std::fabs(a-b)<.0001f;}

struct Fixture {
    unsigned char* image=nullptr;
    std::array<unsigned char,0x6980> data{};
    std::array<unsigned char,0x1500> player{},replacementPlayer{};
    std::array<unsigned char,0x150> camera{};
    std::array<unsigned char,0x400> gui{};
    std::array<unsigned char,0x320> modifier{};
    std::array<unsigned char,0x230> console{},ragdoll{};
    std::array<unsigned char,0xBC> system{};
    std::array<unsigned char,0xBD> nativeEngine{};
    std::array<unsigned char,0x90> topWindow{};
    std::array<unsigned char,8> geometry{},menu{};
    std::array<unsigned char,0x84> scope{};
    std::array<unsigned char,4> firstPerson{},thirdPerson{},eventStrategy{};
    std::array<unsigned char,0x128> weapon{},otherWeapon{};
    std::array<unsigned char,0x180> weaponTemplate{};
    std::array<std::uintptr_t,308> actorTable{};
    std::array<std::uintptr_t,158> weaponTable{};
    std::array<std::uintptr_t,173> templateTable{};
    Hands::TrackingFrame tracking{};
    HandsGame::Context context{};
    Hands::Pose reference{};
    unsigned pushes=0,pops=0;
    bool scoped=true,firearm=true,rawMatches=true,pushSucceeds=true;
    bool rightPresent=true,useOtherWeapon=false,leftPresent=false;
    Fixture();
    ~Fixture(){VirtualFree(image,0,MEM_RELEASE);}
    std::uintptr_t Camera()const{return reinterpret_cast<std::uintptr_t>(camera.data());}
    void Publish();
    void Tick(BOOL vr=TRUE) {HandsScope::Update(Camera(),vr);}
    void Mode(int mode,int previous=0) {
        Put(camera.data(),0xD0,mode);Put(camera.data(),0xD4,previous);
        Pointer(camera.data(),0x98,mode==3?scope.data():mode==1?thirdPerson.data():
            mode==2?firstPerson.data():eventStrategy.data());
    }
    void Windows(unsigned long count,unsigned char pauses=0) {
        Put(gui.data(),0x31C,count);Put(topWindow.data(),0x8E,pauses);
        if(count<=32)Pointer(gui.data(),0x320+4*count,topWindow.data());
    }
}* current=nullptr;

void* __fastcall Right(void* actor,void*) {
    Require(actor==current->player.data()||actor==current->replacementPlayer.data(),"only current player queried");
    return current->rightPresent?(current->useOtherWeapon?current->otherWeapon.data():current->weapon.data()):nullptr;
}
void* __fastcall RawRight(void* actor,void*) {
    if(!current->rawMatches)return current->otherWeapon.data();
    return Right(actor,nullptr);
}
void* __fastcall Left(void*,void*){return current->leftPresent?current->otherWeapon.data():nullptr;}
void* __fastcall Template(void* weapon,void*) {
    Require(weapon==current->weapon.data()||weapon==current->otherWeapon.data(),"template query belongs to held weapon");
    return current->weaponTemplate.data();
}
bool __fastcall HasScope(void* object,void*) {
    Require(object==current->weaponTemplate.data(),"native scope query uses weapon template");return current->scoped;
}
bool __fastcall CanFire(void* object,void*) {
    Require(object==current->weaponTemplate.data(),"native firearm query uses weapon template");return current->firearm;
}
void __fastcall Push(void* camera,void*,int mode) {
    Require(camera==current->camera.data()&&(mode==3||mode==9),"native push receives current camera and optical mode");
    const int previous=Get<int>(camera,0xD4);
    Put(camera,0xE0,Get<int>(camera,0xDC));Put(camera,0xDC,Get<int>(camera,0xD8));
    Put(camera,0xD8,previous);
    ++current->pushes;
    if(mode==9&&!HandsScope::RightBinocularTransition(reinterpret_cast<std::uintptr_t>(camera),true))Put(camera,0xCC,Get<unsigned>(current->player.data(),0x328));
    if(current->pushSucceeds)current->Mode(mode,Get<int>(camera,0xD0));
}
void __fastcall Pop(void* camera,void*,int mode) {
    Require(camera==current->camera.data()&&mode==0,"native pop receives current camera and restore argument");
    Require(Get<int>(camera,0xD0)==3||Get<int>(camera,0xD0)==9||
        (Get<int>(camera,0xD0)==2&&HandsScope::reloadExit.camera==current->Camera()),"only a checked optic/reload stack can be unwound");
    const bool binoc=Get<int>(camera,0xD0)==9;
    ++current->pops;current->Mode(Get<int>(camera,0xD4),Get<int>(camera,0xD8));
    if(HandsScope::resolveItem&&binoc&&!HandsScope::RightBinocularTransition(reinterpret_cast<std::uintptr_t>(camera),false)){Put(current->player.data(),0x328,Get<unsigned>(camera,0xCC));Put(camera,0xCC,0u);}
    Put(camera,0xD8,Get<int>(camera,0xDC));Put(camera,0xDC,Get<int>(camera,0xE0));Put(camera,0xE0,0);
}
unsigned replacedModes=0;
void __fastcall Replace(void* camera,void*,int mode){
    Require(camera==current->camera.data()&&mode==2,"native reload replacement restores ordinary first-person strategy");
    ++replacedModes;current->Mode(2,Get<int>(camera,0xD4));
}

Fixture::Fixture() {
    current=this;
    image=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x440000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    Require(image!=nullptr,"synthetic executable memory allocation");
    HandsScope::executable=reinterpret_cast<std::uintptr_t>(image);
    HandsScope::configuration={};HandsScope::configuration.enterDelayMs=0;HandsScope::configuration.exitDelayMs=0;
    HandsScope::baseConfiguration=HandsScope::configuration;
    HandsScope::scopeRayReader=nullptr;
    HandsScope::engine=HandsScopeLogic::Engine(HandsScope::configuration);
    HandsScope::input={};HandsScope::renderView={};HandsScope::installed=true;HandsScope::enabled=true;
    HandsScope::ClearBinocular();HandsScope::resolveItem=nullptr;HandsScope::attachItem=nullptr;HandsScope::binocularItemType=nullptr;
    HandsScope::binocularDenied=false;HandsScope::binocularRightHooks=true;
    HandsScope::leftScopeHooks=true;HandsScope::ownedHand=Hands::Right;
    HandsScope::emptyExitSafe=true;HandsScope::zoomNeutral=false;HandsScope::zoomRepeatAt=0;HandsScope::binocularExitDown=false;
    HandsScope::Forget();HandsScope::waitForLower=false;HandsScope::eligible=false;HandsScope::desired=false;
    HandsScope::reloadExit={};replacedModes=0;
    HandsScope::entered=0;HandsScope::exited=0;HandsScope::rejected=0;
    HandsScope::pushMode=reinterpret_cast<HandsScope::PushMode>(reinterpret_cast<std::uintptr_t>(&Push));
    HandsScope::popMode=reinterpret_cast<HandsScope::PushMode>(reinterpret_cast<std::uintptr_t>(&Pop));
    Pointer(image,0x42083C,data.data());Pointer(image,0x420820,system.data());
    Pointer(data.data(),0xA40,player.data());Pointer(data.data(),0xA1C,menu.data());
    Pointer(data.data(),0x6978,geometry.data());Pointer(menu.data(),4,gui.data());
    Pointer(system.data(),0xB8,nativeEngine.data());Pointer(geometry.data(),4,firstPerson.data());
    Pointer(player.data(),0,actorTable.data());Pointer(replacementPlayer.data(),0,actorTable.data());
    Pointer(player.data(),0xB50,camera.data());Pointer(replacementPlayer.data(),0xB50,camera.data());
    Pointer(player.data(),0x84,modifier.data());Pointer(replacementPlayer.data(),0x84,modifier.data());
    Put(player.data(),0x104D,static_cast<unsigned char>(1));
    Put(replacementPlayer.data(),0x104D,static_cast<unsigned char>(1));
    Pointer(camera.data(),0,image+0x38D99C);Put(camera.data(),0x21,static_cast<unsigned char>(5));
    Put(camera.data(),0xC4,static_cast<unsigned char>(1));Pointer(camera.data(),0x24,geometry.data());
    Pointer(camera.data(),0x9C,scope.data());Pointer(camera.data(),0xA0,firstPerson.data());
    Pointer(camera.data(),0xA4,thirdPerson.data());Pointer(camera.data(),0xBC,console.data());
    Pointer(scope.data(),0,image+0x38EB50);
    Pointer(weapon.data(),0,weaponTable.data());Pointer(otherWeapon.data(),0,weaponTable.data());
    Put(weapon.data(),0x94,8);Put(otherWeapon.data(),0x94,8);
    Pointer(weaponTemplate.data(),0,templateTable.data());
    actorTable[304]=actorTable[306]=reinterpret_cast<std::uintptr_t>(&Left);
    actorTable[307]=reinterpret_cast<std::uintptr_t>(&Right);actorTable[305]=reinterpret_cast<std::uintptr_t>(&RawRight);
    weaponTable[157]=reinterpret_cast<std::uintptr_t>(&Template);
    templateTable[172]=reinterpret_cast<std::uintptr_t>(&HasScope);templateTable[170]=reinterpret_cast<std::uintptr_t>(&CanFire);
    Mode(2);
    constexpr float identity[9]={1,0,0,0,1,0,0,0,1};
    constexpr float body[9]={0,0,1,0,1,0,1,0,0};
    std::memcpy(reference.rotation,identity,sizeof(identity));
    std::memcpy(tracking.head.rotation,identity,sizeof(identity));
    std::memcpy(tracking.hands[Hands::Right].pose.rotation,identity,sizeof(identity));
    std::memcpy(context.bodyBasis,body,sizeof(body));
    context.player=reinterpret_cast<std::uintptr_t>(player.data());
    context.headPosition[0]=100;context.headPosition[1]=170;context.headPosition[2]=250;
    tracking.head.position[1]=1.7f;
    tracking.hands[Hands::Right].pose.position[0]=.032f;
    tracking.hands[Hands::Right].pose.position[1]=1.62f;
    tracking.hands[Hands::Right].pose.position[2]=-.08f;
    tracking.head.orientationValid=tracking.head.positionValid=true;
    tracking.hands[Hands::Right].pose.orientationValid=tracking.hands[Hands::Right].pose.positionValid=true;
    tracking.present=tracking.mounted=true;
    Publish();
}
void Fixture::Publish() {
    const DWORD now=GetTickCount();tracking.tick=now;tracking.head.tick=now;
    tracking.hands[Hands::Right].pose.tick=now;tracking.hands[Hands::Left].pose.tick=now;
    HandsScope::PublishTracking(tracking,true);HandsScope::PublishContext(context,reference,100,0,0);
}
CameraScope::View ScopeView(unsigned line) {
    CameraScope::View view{};
    if(!HandsScope::ReadView(&view)) {
        const auto s=HandsScope::Snapshot();
        std::fprintf(stderr,"Scope view at line %u: reason=%s owned=%d eligible=%d desired=%d mode=%d distance=%.3f angle=%.1f\n",
            line,s.blockReason,s.owned,s.eligible,s.desired,s.cameraMode,s.eyeDistanceMeters,s.alignmentDegrees);
        Require(false,"owned scope publishes a fresh optical view");
    }
    return view;
}
#define View() ScopeView(__LINE__)
void Enter(Fixture& f) {
    f.Tick();Require(f.pushes==1&&f.pops==0&&HandsScope::Snapshot().owned,"raising scoped weapon enters once");
    Require(Get<int>(f.camera.data(),0xD0)==3&&Get<int>(f.camera.data(),0xD4)==2,"native scope retains previous first-person mode");
}

void* __fastcall EmptyNativeInventory(void*,void*){return nullptr;}
void LeftScopeNativeGetterRegression(){
    const auto previousKind=GameAddress::SelectedKind();const auto previousBase=GameAddress::SelectedBase();
    for(const auto& profile:GameProfile::Profiles){
        GameAddress::Select(GameProfile::Kind::Legacy,0);
        auto f=std::make_unique<Fixture>();f->rightPresent=false;f->leftPresent=true;
        f->tracking.hands[Hands::Left]=f->tracking.hands[Hands::Right];f->Publish();Enter(*f);
        GameAddress::Select(profile.kind,HandsScope::executable);
        std::printf("Left scope getter regression: %s\n",profile.name);
        DWORD protection=0;Require(VirtualProtect(f->image,0x440000,PAGE_EXECUTE_READWRITE,&protection)!=FALSE,"executable synthetic native scope fixture");
        const unsigned char raw[]{0x81,0xC1,0x48,3,0,0,0x8B,1,0xFF,0x60,0x0C};
        const unsigned char gun[]{0x8B,0x81,0x48,3,0,0,0x81,0xC1,0x48,3,0,0};
        const auto rawAt=GameAddress::At(HandsScope::executable,0x11C140);
        const auto gunAt=GameAddress::At(HandsScope::executable,0x11DBF0);
        std::memcpy(reinterpret_cast<void*>(rawAt),raw,sizeof(raw));std::memcpy(reinterpret_cast<void*>(gunAt),gun,sizeof(gun));
        constexpr unsigned char noRightGun[]{0x33,0xC0,0xC3};
        std::memcpy(reinterpret_cast<void*>(gunAt+sizeof(gun)),noRightGun,sizeof(noRightGun));
        const unsigned char call[]{0x8B,0x11,0xFF,0x92,0xC4,4,0,0,0xC3};
        for(const auto site:HandsScope::kScopeItemCallers){
            const auto returned=GameAddress::At(HandsScope::executable,site);
            Require(returned>HandsScope::executable+sizeof(call),"every supported profile maps the exact native scope return site");
            std::memcpy(reinterpret_cast<void*>(returned-8),call,sizeof(call));
        }
        auto* unrelated=f->image+0x300000;std::memcpy(unrelated,call,sizeof(call));
        const auto sightReturn=GameAddress::At(HandsScope::executable,0x23284E);
        Require(sightReturn>HandsScope::executable+sizeof(call),"profile maps the native weapon sight return site");
        constexpr unsigned char gunCall[]{0x8B,0x11,0xFF,0x92,0xCC,4,0,0,0xC3};
        std::memcpy(reinterpret_cast<void*>(sightReturn-8),gunCall,sizeof(gunCall));
        std::array<std::uintptr_t,4> inventoryTable{};inventoryTable[3]=reinterpret_cast<std::uintptr_t>(&EmptyNativeInventory);
        Pointer(f->player.data(),0x348,inventoryTable.data());f->actorTable[305]=rawAt;f->actorTable[307]=gunAt;
        Require(MH_Initialize()==MH_OK,"native getter regression initializes MinHook");
        auto* instruction=reinterpret_cast<unsigned char*>(GameAddress::At(HandsScope::executable,0x1E5FCB)-6);
        instruction[2]^=1;
        Require(!HandsScope::InstallLeftScope(),"changed native virtual slot must reject left optics before hooking either getter");
        instruction[2]^=1;
        Require(HandsScope::InstallLeftScope(),"native left optics installs signature-checked getter trampolines for each supported address map");
        FlushInstructionCache(GetCurrentProcess(),f->image,0x440000);
        using NativeCall=void*(__thiscall*)(void*);
        for(const auto site:HandsScope::kScopeItemCallers){
            const auto returned=GameAddress::At(HandsScope::executable,site);
            const auto result=reinterpret_cast<NativeCall>(returned-8)(f->player.data());
            Require(result==f->otherWeapon.data(),"all real native scope callsites receive the left firearm while left scope owns the camera");
        }
        Require(!reinterpret_cast<NativeCall>(unrelated)(f->player.data()),"unrelated native caller still sees the real right inventory");
        const auto observe=reinterpret_cast<NativeCall>(sightReturn-8);
        NativeSightWeapon::query={f->context.player,sightReturn,reinterpret_cast<std::uintptr_t>(f->otherWeapon.data())};
        Require(NativeSightWeapon::scopeGetterInstalled&&observe(f->player.data())==f->otherWeapon.data(),
            "the already installed scope getter serves the exact native sight query");
        Require(!observe(f->player.data()),"the NPC firearm override is consumed once by its exact caller");
        NativeSightWeapon::query={};
        HandsScope::ownedHand=Hands::Right;
        Require(!reinterpret_cast<NativeCall>(GameAddress::At(HandsScope::executable,0x1E5E43)-8)(f->player.data()),"right-owned scope never redirects native getters to the left gun");
        HandsScope::Forget();
        Require(!reinterpret_cast<NativeCall>(GameAddress::At(HandsScope::executable,0x1E5E43)-8)(f->player.data()),"native M4 lookup returns original right inventory after VR scope ownership ends");
        MH_DisableHook(reinterpret_cast<void*>(rawAt));MH_DisableHook(reinterpret_cast<void*>(gunAt));
        MH_RemoveHook(reinterpret_cast<void*>(rawAt));MH_RemoveHook(reinterpret_cast<void*>(gunAt));
        Require(MH_Uninitialize()==MH_OK,"native getter fixture removes its own hooks");
        NativeSightWeapon::scopeGetterInstalled=false;
    }
    GameAddress::Select(previousKind,previousBase);
}
void LeftScopeAndForcedExit(){
    auto left=std::make_unique<Fixture>();left->rightPresent=false;left->leftPresent=true;
    left->tracking.hands[Hands::Left]=left->tracking.hands[Hands::Right];
    left->tracking.hands[Hands::Left].pose.position[0]=-.032f;
    left->tracking.hands[Hands::Right].pose.position[2]=-.8f;
    left->Publish();Enter(*left);
    Require(HandsScope::ownedHand==Hands::Left,"left-only scoped firearm owns left controller optics");
    Require(HandsScope::LeftScopeItem(left->context.player,HandsScope::executable+0x1E0100,false)==
        reinterpret_cast<std::uintptr_t>(left->otherWeapon.data()),"only native scope code reads the left raw item as its optic");
    Require(!HandsScope::LeftScopeItem(left->context.player,HandsScope::executable+0x200000,false),"inventory and other callers keep real right-hand ownership");
    const auto first=View();
    left->Mode(7,3);Require(!HandsScope::LeftScopeItem(left->context.player,HandsScope::executable+0x1E0100,false),"scripted takeover cannot redirect ordinary camera item queries");
    left->Mode(3,2);
    left->tracking.hands[Hands::Left].pose.position[2]=-.8f;left->Publish();left->Tick();
    Require(left->pops==1&&!HandsScope::owned,"lowering left controller exits scope independently of right hand");
    (void)first;
    auto dual=std::make_unique<Fixture>();dual->leftPresent=true;
    dual->tracking.hands[Hands::Left]=dual->tracking.hands[Hands::Right];
    dual->tracking.hands[Hands::Right].pose.position[2]=-.8f;dual->Publish();Enter(*dual);
    Require(HandsScope::ownedHand==Hands::Left,"when both guns are scoped the one raised to the eye wins");
    dual->leftPresent=false;dual->Tick();Require(dual->pops==1&&!HandsScope::owned,"dropping left scoped gun exits without transferring zoom to right gun");
    auto action=std::make_unique<Fixture>();Enter(*action);
    std::array<unsigned char,8> manager{},task{};Pointer(action->player.data(),0x17C,manager.data());
    Pointer(manager.data(),4,task.data());Put(task.data(),4,std::uint32_t(0x10000004));action->Tick();
    Require(action->pops==1,"live player action cancels scope even if retained pose is still near the eye");
    auto reload=std::make_unique<Fixture>();Enter(*reload);
    Put(reload->weapon.data(),0xA1,std::uint8_t(1));reload->Tick();
    Require(reload->pops==1&&!HandsScope::owned,"live reload immediately exits even without new animation context");
    Put(reload->weapon.data(),0xA1,std::uint8_t(0));reload->Tick();
    Require(reload->pushes==1,"reload cannot immediately reopen scope before lowering");
    {
        auto replaced=std::make_unique<Fixture>();Enter(*replaced);
        const auto base=HandsScope::executable;
        Require(HandsScope::ReloadReplacement(replaced->Camera(),2,base+0x1FBDC6)==2,"native reload replaces scope with ordinary mode");
        replaced->Mode(2,2);Put(replaced->weapon.data(),0xA1,std::uint8_t(1));
        HandsScope::resolveItem=+[](unsigned ref)->void*{return ref==1?current->weapon.data():nullptr;};
        Put(replaced->player.data(),0x3A8,1u);replaced->Tick();
        Require(replaced->pops==1&&Get<int>(replaced->camera.data(),0xD4)==0&&!HandsScope::owned,
            "reload replacing mode before VR tick still unwinds the original saved camera");
        Require(HandsScope::ReloadReplacement(replaced->Camera(),3,base+0x209B9C)==2,"native completion cannot restore the cancelled scope");
        Require(HandsScope::ReloadReplacement(replaced->Camera(),3,base+0x123456)==3,"unrelated camera setters retain native behavior");
        Put(replaced->weapon.data(),0xA1,std::uint8_t(0));replaced->Publish();replaced->Tick();
        Require(replaced->pushes==1,"completed reload stays ordinary until weapon lowered");
        replaced->tracking.hands[Hands::Right].pose.position[2]=-.8f;replaced->Publish();replaced->Tick();
        Require(!HandsScope::waitForLower&&!HandsScope::reloadExit.camera,"lowering releases reload cancellation latch");
        replaced->tracking.hands[Hands::Right].pose.position[2]=-.08f;replaced->Publish();replaced->Tick();
        Require(replaced->pushes==2,"fresh raise after reload enters a scope that remains VR-owned");
    }
    auto chamber=std::make_unique<Fixture>();Enter(*chamber);Put(chamber->weapon.data(),0xA2,std::uint8_t(1));chamber->Tick();
    Require(chamber->pops==1,"chambering exits scope immediately");
    for(unsigned hand:{Hands::Left,Hands::Right}){
        auto automatic=std::make_unique<Fixture>();
        if(hand==Hands::Left){automatic->rightPresent=false;automatic->leftPresent=true;
            automatic->tracking.hands[Hands::Left]=automatic->tracking.hands[Hands::Right];automatic->Publish();}
        Enter(*automatic);auto* weapon=hand==Hands::Left?automatic->otherWeapon.data():automatic->weapon.data();
        Put(weapon,0x4C,32);automatic->Tick();
        Require(automatic->pops==1&&!HandsScope::owned,"initial reload state exits either hand's scope before A1/action publication");
        Put(weapon,0x94,8);Put(weapon,0x4C,1);automatic->Publish();automatic->Tick();
        Require(automatic->pushes==1,"finishing automatic reload cannot reopen the optic while the controller stays raised");
    }
    for(bool immersiveReload:{false,true})for(unsigned hand:{Hands::Left,Hands::Right}){
        auto physical=std::make_unique<Fixture>();
        HandsScope::optionsReader=immersiveReload?+[]{VROptions::State s{};s.immersiveReload=1;return s;}:OptionsBridge::Current;
        if(hand==Hands::Left){physical->rightPresent=false;physical->leftPresent=true;
            physical->tracking.hands[Hands::Left]=physical->tracking.hands[Hands::Right];physical->Publish();}
        auto* gun=hand==Hands::Left?physical->otherWeapon.data():physical->weapon.data();
        Put(gun,0x94,0);Enter(*physical);View();
        Require(!physical->pops&&HandsScope::owned,"either empty optic remains usable with button or physical reload enabled");
        physical->tracking.hands[hand].pose.position[2]=-.8f;physical->Publish();physical->Tick();
        Require(physical->pops==1&&!HandsScope::owned,"empty weapon still exits when player lowers it");
        physical->tracking.hands[hand].pose.position[2]=-.08f;physical->Publish();physical->Tick();
        Require(physical->pushes==2&&HandsScope::owned,"empty optic can be raised again without obtaining ammunition");
        Put(gun,0xA1,std::uint8_t(1));physical->Tick();
        Require(physical->pops==2&&!HandsScope::owned,"real reload exits an empty optic independently of ammo count");
        HandsScope::optionsReader=OptionsBridge::Current;
    }
    auto stacked=std::make_unique<Fixture>();Enter(*stacked);Put(stacked->camera.data(),0xD4,1);stacked->Tick();
    Require(stacked->pops==1&&!HandsScope::owned,"changed normal predecessor unwinds scope instead of trapping native mode 3");
    auto corrupt=std::make_unique<Fixture>();Enter(*corrupt);Put(corrupt->camera.data(),0xD4,0);corrupt->Tick();
    Require(corrupt->pops==0,"missing predecessor cannot call native PopMode with invalid mode zero");
    auto native=std::make_unique<Fixture>();native->Mode(3,2);native->rightPresent=false;native->Tick();
    Require(native->pops==1,"orphaned native scope exits when weapon has already been dropped");
    auto invalid=std::make_unique<Fixture>();Enter(*invalid);
    HandsScope::resolveItem=+[](unsigned ref)->void*{return ref==1?current->weapon.data():nullptr;};
    Put(invalid->player.data(),0x3A8,1u);Put(invalid->weapon.data(),0xA1,std::uint8_t(1));
    Pointer(invalid->camera.data(),0xBC,nullptr);invalid->Tick();
    Require(invalid->pops==1&&!HandsScope::owned,"reload exits owned scope even when native scope input context is already invalid");
    HandsScope::resolveItem=nullptr;
}
void TransitionAndView() {
    auto f=std::make_unique<Fixture>();Enter(*f);
    const auto view=View();
    Require(Close(view.basis[0],0)&&Close(view.basis[1],0)&&Close(view.basis[2],1),"scope looks along controller muzzle direction");
    Require(Close(view.basis[3],0)&&Close(view.basis[4],1)&&Close(view.basis[5],0),"scope up follows controller up");
    Require(Close(view.basis[6],1)&&Close(view.basis[7],0)&&Close(view.basis[8],0),"scope right avoids horizontal optical mirroring");
    Require(Close(static_cast<float>(HandsMath::Detail::Determinant(view.basis)),-1),"scope retains Glacier basis handedness");
    Require(Close(view.position[0],103.2f)&&Close(view.position[1],170)&&Close(view.position[2],260),"optic origin uses physical hand and actor head in game units");
    CameraScope::View incompatible{};incompatible.version=0;
    Require(!HandsScope::ReadView(nullptr)&&!HandsScope::ReadView(&incompatible),"scope bridge rejects invalid view ABI");
    f->Tick();Require(f->pushes==1,"holding scope near eye does not repeat native entry");
    f->tracking.hands[Hands::Right].pose.position[2]=-.8f;f->Publish();f->Tick();
    Require(f->pops==1&&!HandsScope::Snapshot().owned&&Get<int>(f->camera.data(),0xD0)==2,"lowering weapon restores original first-person camera");
    CameraScope::View cleared{};Require(!HandsScope::ReadView(&cleared),"scope exit clears render override");
    f->Tick();Require(f->pops==1,"lowered weapon does not repeat native exit");
    f->Mode(1);f->tracking.hands[Hands::Right].pose.position[2]=-.08f;f->Publish();f->Tick();
    Require(Get<int>(f->camera.data(),0xD4)==1,"native previous third-person mode is also preserved");
    f->tracking.hands[Hands::Right].pose.position[2]=-.8f;f->Publish();f->Tick();
    Require(Get<int>(f->camera.data(),0xD0)==1,"scope pop restores whichever normal mode it entered from");
    f->Mode(2,1);f->tracking.hands[Hands::Right].pose.position[2]=-.08f;f->Publish();f->Tick();
    Require(HandsScope::Snapshot().owned&&Get<int>(f->camera.data(),0xD8)==1,"scope preserves native third-person predecessor");
    f->Tick();Require(HandsScope::Snapshot().owned,"owned scope accepts its exact saved deeper entry");
    f->tracking.hands[Hands::Right].pose.position[2]=-.8f;f->Publish();f->Tick();
    Require(Get<int>(f->camera.data(),0xD0)==2&&Get<int>(f->camera.data(),0xD4)==1,"scope restores the complete normal stack");
}
void EntryGuards() {
    auto reject=[](auto change,const char* message) {
        auto f=std::make_unique<Fixture>();change(*f);f->Tick();
        Require(f->pushes==0&&f->pops==0&&!HandsScope::Snapshot().owned,message);
    };
    reject([](Fixture& f){f.scoped=false;},"unscoped weapons cannot zoom by physical proximity");
    reject([](Fixture& f){f.firearm=false;},"scoped-looking melee objects cannot enter native firearm scope");
    reject([](Fixture& f){f.rawMatches=false;},"raw right item must match verified held firearm");
    reject([](Fixture& f){f.rightPresent=false;},"left-only or holstered weapons cannot drive native right-hand optics");
    reject([](Fixture& f){Put(f.camera.data(),0x21,static_cast<unsigned char>(4));},"camera must finish native activation before entry");
    reject([](Fixture& f){Put(f.camera.data(),0xC4,static_cast<unsigned char>(0));},"inactive camera strategy cannot enter scope");
    reject([](Fixture& f){Pointer(f.camera.data(),0x98,f.eventStrategy.data());},"unexpected native strategy rejects scope entry");
    reject([](Fixture& f){Put(f.camera.data(),0xD4,7);},"scope cannot replace a scripted camera stack");
    reject([](Fixture& f){Put(f.camera.data(),0xD8,7);},"scope cannot replace a deeper native camera stack");
    reject([](Fixture& f){Put(f.player.data(),0xB70,static_cast<unsigned char>(1));},"native reload resume marker blocks a new scope gesture");
    reject([](Fixture& f){Put(f.player.data(),0xFF5,static_cast<unsigned char>(1));},"forced third-person action forbids proximity entry");
    reject([](Fixture& f){Put(f.player.data(),0x104D,static_cast<unsigned char>(0));},"disabled native camera toggles forbid entry");
    reject([](Fixture& f){Put(f.player.data(),0x88,static_cast<unsigned char>(1));},"cutscenes cannot trigger proximity entry");
    reject([](Fixture& f){Pointer(f.modifier.data(),0x308,f.ragdoll.data());Put(f.ragdoll.data(),0x21B,static_cast<unsigned char>(1));},"ragdoll blocks proximity scope");
    reject([](Fixture& f){f.Windows(1);},"ordinary non-pausing GUI still blocks scope entry");
    reject([](Fixture& f){Pointer(f.scope.data(),0,nullptr);},"unsupported scope strategy refuses native activation");
    reject([](Fixture& f){Pointer(f.camera.data(),0xBC,nullptr);},"missing native scope input console cannot be initialized");
    reject([](Fixture& f){f.tracking.hands[Hands::Right].pose.position[0]=.5f;f.Publish();},"gun near temple cannot satisfy optical cone");
    reject([](Fixture& f){f.tracking.hands[Hands::Right].pose.position[2]=.08f;f.Publish();},"scope behind head does not activate");
}
void TrackingAndGameplayLoss() {
    auto exit=[](auto change,const char* message) {
        auto f=std::make_unique<Fixture>();Enter(*f);change(*f);f->Tick();
        Require(f->pops==1&&!HandsScope::Snapshot().owned,message);
        CameraScope::View view{};Require(!HandsScope::ReadView(&view),"invalid tracking or gameplay clears scope view");
    };
    exit([](Fixture& f){f.tracking.head.positionValid=false;f.Publish();},"head tracking loss immediately exits owned scope");
    exit([](Fixture& f){f.tracking.hands[Hands::Right].pose.orientationValid=false;f.Publish();},"controller tracking loss immediately exits owned scope");
    exit([](Fixture& f){f.tracking.mounted=false;f.Publish();},"unmounted headset exits owned scope");
    exit([](Fixture& f){f.tracking.present=false;f.Publish();},"absent headset exits owned scope");
    exit([](Fixture& f){HandsScope::PublishTracking(f.tracking,false);},"focus or worker input gate loss exits owned scope");
    exit([](Fixture&){HandsScope::input.tracking.head.tick=GetTickCount()-101;},"old head pose cannot keep scope active");
    exit([](Fixture&){HandsScope::enabled=false;},"disabling immersive scopes restores owned native camera");
    exit([](Fixture& f){Put(f.nativeEngine.data(),0xBC,static_cast<unsigned char>(1));},"engine pause restores owned native scope");
    exit([](Fixture& f){Put(f.player.data(),0x88,static_cast<unsigned char>(1));},"cutscene transition exits owned scope safely");
    auto f=std::make_unique<Fixture>();Enter(*f);f->Tick(FALSE);
    Require(f->pops==1&&!HandsScope::Snapshot().owned,"turning VR off exits owned scope on native update thread");
}
void ScopeOverlay() {
    auto f=std::make_unique<Fixture>();Enter(*f);f->Windows(1);f->Tick();
    Require(f->pops==0&&HandsScope::Snapshot().eligible&&HandsScope::Snapshot().owned,"scope's non-pausing optical GUI preserves hands and scope eligibility");
    Require(HandsScopeUI::OpticalOverlay(reinterpret_cast<std::uintptr_t>(f->player.data()),reinterpret_cast<std::uintptr_t>(f->gui.data()),1),"shared gameplay gate recognizes native non-pausing optical UI");
    f->Windows(1,1);f->Tick();Require(f->pops==1,"pausing GUI above scope restores native camera");
    auto overflow=std::make_unique<Fixture>();Enter(*overflow);overflow->Windows(33);overflow->Tick();
    Require(overflow->pops==1,"invalid optical GUI count fails closed");
    auto unreadable=std::make_unique<Fixture>();Enter(*unreadable);unreadable->Windows(1);
    Pointer(unreadable->gui.data(),0x324,nullptr);unreadable->Tick();
    Require(unreadable->pops==1,"unreadable optical GUI top window fails closed");
}
void NativeOwnership() {
    auto manual=std::make_unique<Fixture>();manual->Mode(3,2);manual->Tick();
    Require(manual->pushes==0&&manual->pops==0&&HandsScope::Snapshot().owned,"a verified native scope near the eye joins the common physical lifecycle without another push");
    manual->tracking.hands[Hands::Right].pose.position[2]=-.8f;manual->Publish();manual->Tick();
    Require(manual->pops==1&&!HandsScope::owned,"adopted native scope exits when its actual hand moves away");
    auto changed=std::make_unique<Fixture>();Enter(*changed);changed->useOtherWeapon=true;changed->Tick();
    Require(changed->pops==1&&!HandsScope::Snapshot().owned,"held weapon replacement releases old proximity scope");
    auto swapped=std::make_unique<Fixture>();Enter(*swapped);Pointer(swapped->data.data(),0xA40,swapped->replacementPlayer.data());swapped->Tick();
    Require(swapped->pops==0&&!HandsScope::Snapshot().owned,"changed player never causes a pop through old ownership");
    auto interrupted=std::make_unique<Fixture>();Enter(*interrupted);
    interrupted->Mode(7,3);Put(interrupted->camera.data(),0xD8,2);interrupted->Tick();
    Require(interrupted->pops==0,"scripted camera above own scope cannot be popped by proximity logic");
    CameraScope::View hidden{};Require(!HandsScope::ReadView(&hidden),"interrupted scope render override is suspended");
    interrupted->Mode(3,2);Put(interrupted->camera.data(),0xD8,0);interrupted->Publish();interrupted->Tick();
    Require(HandsScope::Snapshot().owned&&interrupted->pushes==1,"own scope survives a temporary native stacked takeover");
    (void)View();
    auto npc=std::make_unique<Fixture>();Enter(*npc);
    std::array<unsigned char,0x150> unrelatedCamera{};
    HandsScope::Update(reinterpret_cast<std::uintptr_t>(unrelatedCamera.data()),TRUE);
    Require(npc->pops==0&&HandsScope::Snapshot().owned,"non-player camera update cannot steal or unwind owned scope");
    auto failure=std::make_unique<Fixture>();failure->pushSucceeds=false;failure->Tick();
    Require(failure->pushes==1&&!HandsScope::Snapshot().owned&&HandsScope::Snapshot().rejected==1,"failed native scope entry is reported without claiming ownership");
    auto holstered=std::make_unique<Fixture>();Enter(*holstered);holstered->rightPresent=false;holstered->Tick();
    Require(holstered->pops==1&&!HandsScope::Snapshot().owned,"safe native null-item cleanup exits immediately after holstering");
    CameraScope::View suspended{};
    Require(!HandsScope::ReadView(&suspended),"scope view is suppressed while native cleanup prerequisites are absent");
    holstered->tracking.hands[Hands::Right].pose.position[2]=-.8f;holstered->Publish();holstered->Tick();
    Require(holstered->pops==1,"lowered hand does not repeat completed holster cleanup");
    holstered->rightPresent=true;holstered->Publish();holstered->Tick();
    Require(holstered->pops==1&&!HandsScope::Snapshot().owned&&Get<int>(holstered->camera.data(),0xD0)==2,
        "returning raw item does not re-enter or repeat completed scope cleanup");
}
void ManualCancellation() {
    auto f=std::make_unique<Fixture>();Enter(*f);f->Mode(2);f->Tick();f->Tick();
    Require(f->pushes==1&&f->pops==0&&!HandsScope::Snapshot().owned,"manual cancellation latches while physical gun remains raised");
    f->tracking.hands[Hands::Right].pose.position[2]=-.8f;f->Publish();f->Tick();
    f->tracking.hands[Hands::Right].pose.position[2]=-.08f;f->Publish();f->Tick();
    Require(f->pushes==2&&HandsScope::Snapshot().owned,"lowering and raising rearms physical scope after manual cancellation");
    auto trackingLoss=std::make_unique<Fixture>();Enter(*trackingLoss);trackingLoss->Mode(2);trackingLoss->Tick();
    trackingLoss->tracking.head.positionValid=false;trackingLoss->Publish();trackingLoss->Tick();
    trackingLoss->tracking.head.positionValid=true;trackingLoss->Publish();trackingLoss->Tick();
    Require(trackingLoss->pushes==1&&!HandsScope::Snapshot().owned,
        "tracking loss and recovery cannot erase manual cancellation while gun remains raised");
    HandsScope::PublishTracking(trackingLoss->tracking,false);trackingLoss->Tick();
    trackingLoss->Publish();trackingLoss->Tick();
    Require(trackingLoss->pushes==1&&!HandsScope::Snapshot().owned,
        "focus gate loss and recovery cannot erase manual cancellation while gun remains raised");
    trackingLoss->tracking.hands[Hands::Right].pose.position[2]=-.8f;trackingLoss->Publish();trackingLoss->Tick();
    trackingLoss->tracking.hands[Hands::Right].pose.position[2]=-.08f;trackingLoss->Publish();trackingLoss->Tick();
    Require(trackingLoss->pushes==2&&HandsScope::Snapshot().owned,
        "fresh measured lowering rearms cancelled scope after tracking or focus interruptions");
}
void ControllerRotationAndStaleView() {
    auto f=std::make_unique<Fixture>();Enter(*f);
    constexpr float roll[9]={0,-1,0,1,0,0,0,0,1};
    std::memcpy(f->tracking.hands[Hands::Right].pose.rotation,roll,sizeof(roll));
    // Moving the controller compensates its rotated optic's +Y offset.
    f->tracking.hands[Hands::Right].pose.position[0]=.112f;
    f->tracking.hands[Hands::Right].pose.position[1]=1.7f;f->Publish();f->Tick();
    const auto rolled=View();
    Require(Close(rolled.basis[3],0)&&Close(rolled.basis[4],1)&&Close(rolled.basis[5],0),"controller roll leaves optical world horizon upright");
    Require(Close(static_cast<float>(HandsMath::Detail::Determinant(rolled.basis)),-1),"controller roll keeps the reflected Glacier camera frame");
    HandsScope::renderView.tick=GetTickCount()-101;CameraScope::View stale{};
    Require(!HandsScope::ReadView(&stale),"renderer cannot consume stale physical scope view");
    f->context.bodyBasis[0]=2;f->Publish();f->Tick();CameraScope::View invalid{};
    Require(!HandsScope::ReadView(&invalid),"invalid animation body basis never reaches rendered optic");
}
void FinalSupportedGunFrame() {
    constexpr float rawAway[9]={0,0,1,0,1,0,-1,0,0};
    constexpr float forward[3]={0,0,1},up[3]={0,1,0};
    auto corrected=std::make_unique<Fixture>();
    std::memcpy(corrected->tracking.hands[Hands::Right].pose.rotation,rawAway,sizeof(rawAway));
    corrected->Publish();
    HandsScope::PublishContext(corrected->context,corrected->reference,100,0,0,&corrected->tracking,forward,up);
    Require(HandsScope::input.gunFrameValid,"final supported barrel frame maps to a proper tracking rotation");
    Enter(*corrected);
    const auto view=View();
    for(int axis=0;axis<3;++axis) {
        Require(Close(view.basis[axis],forward[axis]),"optic follows final supported projectile direction despite raw controller aiming away");
        Require(Close(view.basis[3+axis],up[axis]),"optic follows final supported projectile up despite raw controller aiming away");
    }
    Require(Close(static_cast<float>(HandsMath::Detail::Determinant(view.basis)),-1),
        "corrected barrel view retains reflected Glacier basis");
    constexpr float sideways[3]={1,0,0};
    auto noAlignment=std::make_unique<Fixture>();
    HandsScope::PublishContext(noAlignment->context,noAlignment->reference,100,0,0,&noAlignment->tracking,sideways,up);
    noAlignment->Tick();
    Require(HandsScope::input.gunFrameValid&&noAlignment->pushes==0,
        "final supported barrel aiming away rejects entry even when raw controller points toward head gaze");
    constexpr float rolledUp[3]={-1,0,0};
    auto rolled=std::make_unique<Fixture>();
    std::memcpy(rolled->tracking.hands[Hands::Right].pose.rotation,rawAway,sizeof(rawAway));
    rolled->tracking.hands[Hands::Right].pose.position[0]=.112f;
    rolled->tracking.hands[Hands::Right].pose.position[1]=1.7f;rolled->Publish();
    HandsScope::PublishContext(rolled->context,rolled->reference,100,0,0,&rolled->tracking,forward,rolledUp);
    Enter(*rolled);const auto rolledView=View();
    for(int axis=0;axis<3;++axis) {
        Require(Close(rolledView.basis[axis],forward[axis]),"supported barrel roll preserves final forward ray");
        Require(Close(rolledView.basis[3+axis],up[axis]),"weapon roll leaves the optical world horizon level");
    }
    Require(Close(static_cast<float>(HandsMath::Detail::Determinant(rolledView.basis)),-1),
        "rolled supported frame remains reflected without horizontal optical mirror");
    Require(Close(rolledView.position[0],103.2f)&&Close(rolledView.position[1],170)&&Close(rolledView.position[2],260),
        "supported gun optic offset follows final barrel roll instead of raw controller axes");
    auto fallback=std::make_unique<Fixture>();constexpr float scaledForward[3]={0,0,2};
    HandsScope::PublishContext(fallback->context,fallback->reference,100,0,0,&fallback->tracking,scaledForward,up);
    Require(!HandsScope::input.gunFrameValid,"invalid scaled final frame is rejected before physical gesture evaluation");
    Enter(*fallback);const auto fallbackView=View();
    Require(Close(fallbackView.basis[2],1)&&Close(static_cast<float>(HandsMath::Detail::Determinant(fallbackView.basis)),-1),
        "invalid final frame falls back to valid raw controller optics without publishing scaled camera axes");
    auto stale=std::make_unique<Fixture>();
    stale->tracking.hands[Hands::Right].pose.tick=GetTickCount()-101;
    HandsScope::PublishContext(stale->context,stale->reference,100,0,0,&stale->tracking,forward,up);
    stale->Tick();Require(stale->pushes==0,"stale captured supported barrel pose cannot trigger physical scope");
}
}

void DiagnosticFailureHistory() {
    auto f=std::make_unique<Fixture>();HandsScope::enabled=false;f->Tick();
    auto status=HandsScope::Snapshot();
    Require(std::strcmp(status.blockReason,"disabled")==0&&status.eyeDistanceMeters>0&&status.updates>0,
        "a disabled scope records the measured approach rather than unexplained zero metrics");
    HandsScope::enabled=true;f->scoped=false;f->Tick();status=HandsScope::Snapshot();
    Require(std::strcmp(status.blockReason,"weapon_has_no_scope")==0,
        "the failed native capability query has an actionable diagnostic reason");
    Put(f->camera.data(),0x21,static_cast<unsigned char>(4));f->Tick();status=HandsScope::Snapshot();
    Require(status.contextRejected>0&&std::strcmp(status.blockReason,"camera_not_ready")==0,
        "failed camera validation leaves a diagnostic count after the headset is removed");
}

VROptions::State ButtonOptics(){VROptions::State state{};state.immersiveScope=0;return state;}
void ButtonScopeMode(){
    auto f=std::make_unique<Fixture>();
    HandsScope::optionsReader=ButtonOptics;
    HandsScope::manualWanted=false;HandsScope::scopeButtonArmed=false;HandsScope::scopeButtonDown=false;
    f->tracking.hands[Hands::Right].inputValid=true;
    f->tracking.hands[Hands::Right].pose.position[2]=-.7f;f->Publish();f->Tick();
    Require(f->pushes==0,"button mode does not auto-enter when a gesture is present");
    f->tracking.hands[Hands::Right].stick[1]=1;f->Publish();f->Tick();
    Require(f->pushes==1&&HandsScope::owned,"stick-up enters the native scope without an eye proximity gesture");
    f->Publish();f->Tick();Require(f->pushes==1,"held scope stick cannot reopen/toggle every frame");
    f->tracking.hands[Hands::Right].stick[1]=0;f->Publish();f->Tick();
    f->tracking.hands[Hands::Right].stick[1]=1;f->Publish();f->Tick();
    Require(f->pops==1&&!HandsScope::owned,"second intentional stick-up restores the original camera mode");
    f->tracking.hands[Hands::Right].stick[1]=0;f->Publish();f->Tick();
    f->tracking.hands[Hands::Right].stick[1]=1;f->Publish();f->Tick();
    f->tracking.head.orientationValid=false;f->Publish();f->Tick();
    Require(f->pops==2&&!HandsScope::owned,"button scope exits on invalid head tracking instead of publishing a stale view");
    HandsScope::optionsReader=OptionsBridge::Current;HandsScope::lastImmersive=true;
}
void ImmersiveGestureOnly() {
    auto f=std::make_unique<Fixture>();f->tracking.hands[Hands::Right].inputValid=true;
    f->tracking.hands[Hands::Right].pose.position[2]=-.7f;f->Publish();f->Tick();
    Require(!HandsScope::owned,"lowered optic stays unscoped in immersive mode");
    f->tracking.hands[Hands::Right].stick[1]=1;f->Publish();f->Tick();
    Require(!HandsScope::owned,"immersive mode never enters scope from the stick while the optic is lowered");
    f->tracking.hands[Hands::Right].stick[1]=0;f->Publish();f->Tick();
    f->tracking.hands[Hands::Right].stick[1]=1;f->Publish();f->Tick();
    Require(!HandsScope::owned&&f->pops==0,"repeated stick edges have no scope action in immersive mode");
    f->tracking.hands[Hands::Right].pose.position[2]=-.08f;f->Publish();f->Tick();
    Require(HandsScope::owned&&f->pushes==1,"bringing the optic back to the eye enters without any new button edge");
}

int wheelSteps=0;
void Wheel(int delta){wheelSteps+=delta/120;}
void NativeOpticControls(){
    auto f=std::make_unique<Fixture>();f->tracking.hands[Hands::Right].inputValid=true;
    HandsScope::wheelSink=Wheel;wheelSteps=0;Enter(*f);f->Publish();f->Tick();
    f->tracking.hands[Hands::Right].stick[1]=1;f->Publish();f->Tick();
    Require(wheelSteps==1&&HandsScope::owned,"forward stick zooms an already active scope without toggling it");
    f->Tick();Require(wheelSteps==1,"held zoom is rate limited");
    f->tracking.hands[Hands::Right].stick[1]=0;f->Publish();f->Tick();
    f->tracking.hands[Hands::Right].stick[1]=-1;f->Publish();f->Tick();
    Require(wheelSteps==0,"backward stick sends native zoom-out");
    f->tracking.hands[Hands::Right].pose.position[2]=-.8f;f->Publish();f->Tick();
    Pointer(f->camera.data(),0xB8,f->eventStrategy.data());f->Mode(9,2);
    f->actorTable[304]=reinterpret_cast<std::uintptr_t>(&RawRight);
    Pointer(f->weapon.data(),0x84,f->gui.data());
    f->tracking.hands[Hands::Right].stick[1]=0;f->Publish();f->Tick();
    f->tracking.hands[Hands::Right].stick[1]=1;f->Publish();f->Tick();
    Require(wheelSteps==1,"native binocular zoom remains controllable without firearm scope eligibility");
    f->tracking.hands[Hands::Right].buttons=2;f->Publish();f->Tick();
    Require(Get<int>(f->camera.data(),0xD0)==2&&f->pops==2,"B exits the validated native binocular item/camera");
    HandsScope::wheelSink=HandsScope::NativeWheel;
}
void LiveOpticMotion(){
    auto f=std::make_unique<Fixture>();constexpr float forward[3]{0,0,1},up[3]{0,1,0};
    f->tracking.hands[Hands::Left]=f->tracking.hands[Hands::Right];
    f->tracking.hands[Hands::Left].grip=1;f->tracking.hands[Hands::Left].inputValid=true;
    f->tracking.hands[Hands::Left].pose.position[2]-=.4f;
    f->tracking.hands[Hands::Left].grip=f->tracking.hands[Hands::Right].grip=1;f->Publish();
    HandsScope::PublishContext(f->context,f->reference,100,0,0,&f->tracking,forward,up,true);
    Enter(*f);const auto first=View();
    HandsScope::input.contextTick=GetTickCount()-500;
    f->tracking.hands[Hands::Left].pose.position[0]+=.15f;
    f->tracking.hands[Hands::Left].pose.tick=f->tracking.hands[Hands::Right].pose.tick=f->tracking.head.tick=GetTickCount();
    HandsScope::PublishTracking(f->tracking,true);f->Tick();const auto moved=View();
    float delta=0;for(int i=0;i<9;++i)delta+=std::fabs(first.basis[i]-moved.basis[i]);
    Require(HandsScope::owned&&delta>.1f,"live supporting hand steers optics while native animation callbacks are suspended");
    f->tracking.hands[Hands::Left].grip=0;HandsScope::PublishTracking(f->tracking,true);f->Tick();
    const auto released=View();Require(Close(released.basis[2],first.basis[2]),"releasing foregrip restores primary-controller optical direction");
}
bool ExactScopeRay(uintptr_t player,uintptr_t weapon,HandsAim::Ray& ray){
    Require(player==current->context.player&&weapon==reinterpret_cast<uintptr_t>(current->weapon.data()),"optic reader receives the exact held firearm");
    ray={{120,182,275},{0,0,1},true};return true;
}
void ExactProjectileOptic(){
    auto f=std::make_unique<Fixture>();HandsScope::scopeRayReader=ExactScopeRay;Enter(*f);const auto view=View();
    Require(Close(view.position[0],120)&&Close(view.position[1],182)&&Close(view.position[2],275),
        "centred scope reticle uses the physical projectile origin instead of an estimated optic height");
    for(float distance:{100.f,1000.f,5000.f}){
        const float hit[3]{120,182,275+distance};float side=0,up=0;
        for(int i=0;i<3;++i){side+=(hit[i]-view.position[i])*view.basis[6+i];up+=(hit[i]-view.position[i])*view.basis[3+i];}
        Require(Close(side,0)&&Close(up,0),"physical projectile centre stays on scope centre at nearby and distant targets");
    }
}
bool scopeRayAvailable=true;
bool CoherentScopeRay(uintptr_t player,uintptr_t weapon,HandsAim::Ray& ray){
    if(!scopeRayAvailable)return false;return ExactScopeRay(player,weapon,ray);
}
void CapturedShotTracksLiveSniper(){
    auto f=std::make_unique<Fixture>();HandsScope::scopeRayReader=CoherentScopeRay;scopeRayAvailable=true;
    f->Mode(3,2);f->Publish();f->Tick();const auto first=View();
    // Keep the same animation context and cached projectile ray while Touch
    // supplies a newer controller rotation, as native sniper zoom can do.
    // Stay inside the physical exit cone: looking ninety degrees away from
    // the weapon now correctly exits native and VR-entered optics alike.
    const float yaw[9]{.9396926f,0,-.3420201f,0,1,0,.3420201f,0,.9396926f};
    std::memcpy(f->tracking.hands[Hands::Right].pose.rotation,yaw,sizeof(yaw));
    f->tracking.hands[Hands::Right].pose.tick=f->tracking.head.tick=GetTickCount();
    HandsScope::PublishTracking(f->tracking,true);f->Tick();const auto live=View();
    float delta=0;for(int i=0;i<9;++i)delta+=std::fabs(first.basis[i]-live.basis[i]);
    Require(delta>.5f,"a still-fresh cached sniper projectile ray cannot freeze live hand navigation");
    Require(Close(live.basis[4],1)&&Close(live.basis[3],0)&&Close(live.basis[5],0),"sniper yaw preserves world vertical");
    Require(Close(live.position[0],120)&&Close(live.position[1],182)&&Close(live.position[2],275),"live aim keeps the physical muzzle as optical origin");
    for(int step=-180;step<=180;step+=5){
        const float angle=step*.01745329252f,c=std::cos(angle),q=std::sin(angle);
        const float roll[9]{c,-q,0,q,c,0,0,0,1};
        std::memcpy(f->tracking.hands[Hands::Right].pose.rotation,roll,sizeof(roll));
        // Roll around the optic, not around a stationary grip below it, so
        // the scope remains physically at the eye throughout the sweep.
        f->tracking.hands[Hands::Right].pose.position[0]=.032f-roll[1]*.08f;
        f->tracking.hands[Hands::Right].pose.position[1]=1.7f-roll[4]*.08f;
        f->tracking.hands[Hands::Right].pose.tick=f->tracking.head.tick=GetTickCount();
        HandsScope::PublishTracking(f->tracking,true);f->Tick();const auto rolled=View();
        for(int i=0;i<9;++i)Require(Close(rolled.basis[i],first.basis[i]),"full physical roll sweep leaves sniper view upright and on the same target");
    }
    scopeRayAvailable=false;HandsScope::PublishTracking(f->tracking,true);f->Tick();const auto expired=View();
    for(int i=0;i<9;++i)Require(Close(expired.basis[i],first.basis[i]),"captured ray expiry cannot jump the upright sniper view");
    for(int i=0;i<3;++i)Require(Close(expired.position[i],first.position[i]),"suspended animation keeps the same physical muzzle after ray freshness expires");
    scopeRayAvailable=true;
    // The foregrip also steers the cached shot immediately, even without
    // another native animation evaluation or HandsAim::Publish.
    f->tracking.hands[Hands::Right].pose.rotation[0]=f->tracking.hands[Hands::Right].pose.rotation[4]=1;
    f->tracking.hands[Hands::Right].pose.rotation[1]=f->tracking.hands[Hands::Right].pose.rotation[3]=0;
    f->tracking.hands[Hands::Right].pose.position[0]=.032f;
    f->tracking.hands[Hands::Right].pose.position[1]=1.62f;
    f->tracking.hands[Hands::Right].grip=1;
    f->tracking.hands[Hands::Left]=f->tracking.hands[Hands::Right];f->tracking.hands[Hands::Left].pose.position[2]-=.4f;
    f->Publish();const float forward[3]{0,0,1},up[3]{0,1,0};
    HandsScope::PublishContext(f->context,f->reference,100,0,0,&f->tracking,forward,up,true);
    f->Tick();const auto supported=View();
    f->tracking.hands[Hands::Left].pose.position[0]+=.15f;
    f->tracking.hands[Hands::Left].pose.tick=f->tracking.hands[Hands::Right].pose.tick=f->tracking.head.tick=GetTickCount();
    HandsScope::PublishTracking(f->tracking,true);f->Tick();const auto supportMoved=View();
    delta=0;for(int i=0;i<9;++i)delta+=std::fabs(supportMoved.basis[i]-supported.basis[i]);
    Require(delta>.1f,"foregrip moves a still-fresh cached projectile view without an animation callback");
    scopeRayAvailable=false;HandsScope::PublishContext(f->context,f->reference,100,0,0);
    HandsScope::input.contextTick+=1;f->Tick();const auto changed=View();
    Require(!Close(changed.position[0],120),"a changed animation context cannot reuse the previous captured muzzle");
    f->Windows(1,1);f->Tick();Require(!HandsScope::scopeRayCache.weapon,"real menus clear captured optical state");
    scopeRayAvailable=true;
}
void NativeOpticMotion(){
    auto f=std::make_unique<Fixture>();f->Mode(3,2);
    f->Publish();f->Tick();const auto first=View();
    const float rotation[9]{.9396926f,0,-.3420201f,0,1,0,.3420201f,0,.9396926f};
    std::memcpy(f->tracking.hands[Hands::Right].pose.rotation,rotation,sizeof(rotation));f->Publish();f->Tick();
    const auto moved=View();float delta=0;for(int i=0;i<9;++i)delta+=std::fabs(first.basis[i]-moved.basis[i]);
    Require(delta>.1f&&f->pushes==0&&f->pops==0&&HandsScope::owned,"native zoom is adopted without an extra push and follows valid physical aim");
    f->Windows(1,1);f->Tick();CameraScope::View cleared{};
    Require(!HandsScope::ReadView(&cleared),"native zoom pauses its render override for a real menu");
}
void LateNativeRestoreUsesPhysicalIntent(){
    for(unsigned gate=0;gate<4;++gate){
        auto inactive=std::make_unique<Fixture>();inactive->Mode(3,2);
        if(gate==0)HandsScope::enabled=false;
        if(gate==1)HandsScope::PublishTracking(inactive->tracking,false);
        if(gate==2)Pointer(inactive->data.data(),0xA40,inactive->replacementPlayer.data());
        inactive->Tick(gate==3?FALSE:TRUE);
        Require(!HandsScope::owned&&!inactive->pushes&&!inactive->pops,
            "disabled VR, inactive hands and foreign players retain their unowned native scope");
    }
    for(unsigned hand:{Hands::Left,Hands::Right}){
        auto f=std::make_unique<Fixture>();
        if(hand==Hands::Left){f->rightPresent=false;f->leftPresent=true;f->tracking.hands[hand]=f->tracking.hands[Hands::Right];f->Publish();}
        Enter(*f);auto* gun=hand==Hands::Left?f->otherWeapon.data():f->weapon.data();
        // Reproduce the observed failure without granting a synthetic setter
        // callback: native reload switches mode before the next camera tick.
        f->Mode(2);Put(gun,0xA1,std::uint8_t(1));Put(f->player.data(),0x104D,std::uint8_t(0));
        f->tracking.hands[hand].pose.position[2]=-.8f;f->Publish();f->Tick();
        Require(!HandsScope::owned,"native reload can end VR stack ownership before a tick");
        Put(gun,0xA1,std::uint8_t(0));Put(f->player.data(),0x104D,std::uint8_t(1));f->Publish();f->Tick();
        // A late native restore after the lower latch has cleared still has
        // to obey physical intent, regardless of its call site/provenance.
        f->Mode(3,2);f->Publish();const auto before=f->pops;f->Tick();CameraScope::View view{};
        Require(f->pops==before+1&&Get<int>(f->camera.data(),0xD0)==2&&!HandsScope::ReadView(&view),
            "late native scope outside the eye exits without dropping the weapon");
        f->tracking.hands[hand].pose.position[2]=-.08f;f->Publish();f->Tick();
        Require(HandsScope::owned&&f->pushes==2,"fresh physical raise can enter normally after recovery");
        f->tracking.hands[hand].pose.position[2]=-.8f;f->Publish();f->Tick();
        Require(!HandsScope::owned&&Get<int>(f->camera.data(),0xD0)==2,"recovered optic retains a working physical exit");
    }
    auto stale=std::make_unique<Fixture>();stale->Mode(3,2);
    stale->tracking.head.positionValid=false;stale->Publish();stale->Tick();
    Require(!HandsScope::owned&&stale->pops==1,"an unowned optical mode cannot bypass tracking validity");
}
void ScopedNativeReloadLifecycle(){
    for(int type:{4,30,31,32,33})for(unsigned hand:{Hands::Left,Hands::Right}){
        auto f=std::make_unique<Fixture>();Put(f->weaponTemplate.data(),0x160,type);
        if(hand==Hands::Left){f->rightPresent=false;f->leftPresent=true;
            f->tracking.hands[Hands::Left]=f->tracking.hands[Hands::Right];f->Publish();}
        auto* gun=hand==Hands::Left?f->otherWeapon.data():f->weapon.data();
        if(type!=33)Pointer(gun,0x124,f->geometry.data());
        Enter(*f);
        Require(OpticRender::MagnifiedView(Get<unsigned>(f->camera.data(),0xD0)),"active native mode selects optical rendering");
        std::uint32_t scopedItem=0;
        const auto scopedGeometry=HandsScope::ScopedRifleGeometry(&scopedItem);
        Require(scopedItem==reinterpret_cast<std::uintptr_t>(gun)&&
            scopedGeometry==(type==33?0u:reinterpret_cast<std::uintptr_t>(f->geometry.data())),
            "the active firearm supplies its own item and optional child mesh for either scope hand");
        // Reproduce actual ReloadStart: SET B70, replace 3 with 2, then
        // clear 104D. B70 must survive until native ReloadEnd restores 104D.
        Put(f->player.data(),0xB70,std::uint8_t(1));
        const int ordinary=HandsScope::ReloadReplacement(f->Camera(),2,HandsScope::executable+0x1FBDC6);
        Replace(f->camera.data(),nullptr,ordinary);Put(f->player.data(),0x104D,std::uint8_t(0));
        Put(gun,0xA1,std::uint8_t(1));
        HandsScope::resolveItem=+[](unsigned ref)->void*{return ref==1?(current->rightPresent?current->weapon.data():current->otherWeapon.data()):nullptr;};
        Put(f->player.data(),hand==Hands::Left?0x328:0x3A8,1u);f->Tick();
        CameraScope::View cleared{};
        Require(!HandsScope::ReadView(&cleared)&&!HandsScope::owned&&Get<int>(f->camera.data(),0xD0)==2,
            "native reload returns to ordinary camera without publishing an optical view");
        Require(!HandsScope::ScopedRifleGeometry(&scopedItem)&&!scopedItem,
            "returning to normal gameplay clears the scope-only model selection");
        Require(!OpticRender::MagnifiedView(Get<unsigned>(f->camera.data(),0xD0))&&
            Get<std::uint8_t>(f->player.data(),0xB70)==1&&!Get<std::uint8_t>(f->player.data(),0x104D),
            "VR cleanup preserves native resume marker and busy state until ReloadEnd");
        f->tracking.hands[hand].pose.position[2]=-.8f;f->Publish();f->Tick();
        Require(Get<std::uint8_t>(f->player.data(),0xB70)==1&&HandsScope::reloadExit.camera==f->Camera(),
            "lowering during reload cannot clear its pending native cancellation");
        f->tracking.hands[hand].pose.position[2]=-.08f;f->Publish();
        // Actual ReloadEnd clears B70 before calling ReplaceMode(3), then
        // restores 104D. Redirect only this exact completion to mode2.
        Require(Get<std::uint8_t>(f->player.data(),0xB70)==1,"native completion still owns its resume branch");
        Put(f->player.data(),0xB70,std::uint8_t(0));
        const int restored=HandsScope::ReloadReplacement(f->Camera(),3,HandsScope::executable+0x209B9C);
        Require(restored==2,"native completion never resurrects the cancelled scope");
        Replace(f->camera.data(),nullptr,restored);Put(f->player.data(),0x104D,std::uint8_t(1));
        Put(gun,0xA1,std::uint8_t(0));Put(gun,0x94,0);f->Publish();f->Tick();
        Require(replacedModes==2&&Get<int>(f->camera.data(),0xD0)==2&&!HandsScope::ReadView(&cleared)&&f->pushes==1,
            "completed reload retains normal view while weapon stays raised, including zero reserve");
        f->tracking.hands[hand].pose.position[2]=-.8f;f->Publish();f->Tick();
        f->tracking.hands[hand].pose.position[2]=-.08f;f->Publish();f->Tick();
        Require(HandsScope::owned&&f->pushes==2,"fresh raise after reload reopens even an empty optic normally");
    }
    auto marker=std::make_unique<Fixture>();Put(marker->player.data(),0xB70,std::uint8_t(1));
    Put(marker->player.data(),0x104D,std::uint8_t(0));marker->Publish();marker->Tick();
    CameraScope::View cleared{};
    Require(!HandsScope::ReadView(&cleared)&&!marker->pushes&&Get<std::uint8_t>(marker->player.data(),0xB70)==1,
        "unowned native reload marker never creates a fake optical view or loses native completion state");
}
unsigned binocShows=0,binocAttaches=0;
int binocularFixtureType=0x10A;
int __cdecl BinocType(void*){return binocularFixtureType;}
void* __cdecl ResolveBinoc(unsigned ref){return ref==1?current->weapon.data():nullptr;}
void* __fastcall RightBinoc(void* player,void*){return Get<unsigned>(player,0x3A8)==1?current->weapon.data():nullptr;}
void* __fastcall LeftBinoc(void* player,void*){return Get<unsigned>(player,0x328)==1?current->weapon.data():nullptr;}
unsigned __attribute__((thiscall)) AttachBinoc(void* player,unsigned ref){Require(ref==1,"reattach exact binocular ref");Put(player,0x328,ref);++binocAttaches;return ref;}
void __fastcall ShowBinoc(void*,void*){++binocShows;}
void PhysicalBinocular(){
    auto f=std::make_unique<Fixture>();const auto base=reinterpret_cast<std::uintptr_t>(f->image);
    HandsScope::resolveItem=ResolveBinoc;HandsScope::attachItem=AttachBinoc;
    HandsScope::binocularItemType=BinocType;
    HandsScope::physicalBinocular=true;binocShows=binocAttaches=0;
    Pointer(f->weapon.data(),0,f->image+0x39801C);Pointer(f->image+0x39801C,0x5C,reinterpret_cast<void*>(&ShowBinoc));
    Pointer(f->weapon.data(),0x84,f->gui.data());Pointer(f->gui.data(),0,f->image+0x39E594);
    Put(f->weapon.data(),0x58,7u);Put(f->player.data(),0x328,1u);f->actorTable[304]=reinterpret_cast<std::uintptr_t>(&LeftBinoc);
    Pointer(f->camera.data(),0xB8,f->eventStrategy.data());f->Mode(9,2);
    f->tracking.hands[Hands::Left]=f->tracking.hands[Hands::Right];
    f->tracking.hands[Hands::Left].grip=1;f->tracking.hands[Hands::Left].inputValid=true;
    f->Publish();f->Tick(FALSE);
    Require(f->pops==0&&binocAttaches==0,"inactive VR leaves native binocular selection untouched");
    f->Publish();HandsScope::PublishTracking(f->tracking,false,true);f->Tick();
    Require(Get<int>(f->camera.data(),0xD0)==2&&Get<unsigned>(f->player.data(),0x328)==1&&binocShows==1&&binocAttaches==1,
        "native binocular selection returns the same visible inventory model to the physical left hand");
    f->Publish();f->Tick();Require(f->pushes==0,"selecting binocular near the face waits for an intentional lower and raise");
    f->tracking.hands[Hands::Left].pose.position[2]=-.8f;f->Publish();f->Tick();
    const float sideGrip[9]{0,0,1,0,1,0,-1,0,0};
    std::memcpy(f->tracking.hands[Hands::Left].pose.rotation,sideGrip,sizeof(sideGrip));
    std::array<unsigned char,0x9DA> hostage{};
    std::array<std::uintptr_t,73> hostageTable{};
    Pointer(hostage.data(),0,hostageTable.data());Pointer(hostageTable.data(),0x120,f->image+0xE7770);
    Put(hostage.data(),0x9D9,static_cast<unsigned char>(4));
    Pointer(f->player.data(),0x1050,hostage.data());
    f->Mode(1,2);
    f->tracking.hands[Hands::Left].pose.position[2]=-.30f;f->Publish();f->Tick();
    Require(Get<int>(f->camera.data(),0xD0)==1&&f->pushes==0,"raising binocular during the native pair keeps the shield camera");
    Put(f->player.data(),0x1050,0u);f->Mode(2,1);f->Publish();f->Tick();
    Require(Get<int>(f->camera.data(),0xD0)==2&&f->pushes==0,"release does not raise binocular still held at the eye");
    f->tracking.hands[Hands::Left].pose.position[2]=-.8f;f->Publish();f->Tick();
    f->tracking.hands[Hands::Left].pose.position[2]=-.30f;f->Publish();f->Tick();
    Require(Get<int>(f->camera.data(),0xD0)==9&&f->pushes==1,"binocular enters before the model intersects the face");
    auto centered=View();
    Require(std::fabs(centered.position[0]-HandsScope::input.head[0])<.01f&&
        std::fabs(centered.position[1]-HandsScope::input.head[1])<.01f&&
        std::fabs(centered.position[2]-HandsScope::input.head[2])<.01f,
        "head-view binocular ignores firearm optic offsets and the stale selected hand");
    f->tracking.hands[Hands::Left].pose.position[2]=-.8f;f->Publish();f->Tick();
    Require(Get<int>(f->camera.data(),0xD0)==2&&binocAttaches==1&&binocShows==2&&Get<unsigned>(f->player.data(),0x328)==1,
        "lowering binocular exits zoom and preserves its exact physical model without spawning copies");
    f->tracking.hands[Hands::Left].pose.position[2]=-.08f;f->tracking.hands[Hands::Left].grip=0;f->Publish();f->Tick();
    Require(Get<int>(f->camera.data(),0xD0)==2,"near-eye binocular never activates without grip");
    Put(f->player.data(),0x328,0u);f->Tick();Require(!HandsScope::binocularRef,"actual binocular release is never reversed by retention");
    (void)base;
}
void RightPhysicalBinocular(){
    auto f=std::make_unique<Fixture>();
    HandsScope::resolveItem=ResolveBinoc;HandsScope::attachItem=AttachBinoc;
    HandsScope::binocularItemType=BinocType;
    Pointer(f->weapon.data(),0,f->image+0x39801C);Pointer(f->image+0x39801C,0x5C,reinterpret_cast<void*>(&ShowBinoc));
    Pointer(f->weapon.data(),0x84,f->gui.data());Pointer(f->gui.data(),0,f->image+0x39E594);
    Put(f->weapon.data(),0x58,7u);Put(f->player.data(),0x3A8,1u);Put(f->player.data(),0x328,99u);
    f->actorTable[304]=reinterpret_cast<std::uintptr_t>(&LeftBinoc);
    f->actorTable[305]=reinterpret_cast<std::uintptr_t>(&RightBinoc);
    Pointer(f->camera.data(),0xB8,f->eventStrategy.data());
    f->tracking.hands[Hands::Right].grip=1;f->tracking.hands[Hands::Right].inputValid=true;
    binocularFixtureType=ItemPolicy::Painkillers;
    for(const float distance:{-.8f,-.08f}){
        f->tracking.hands[Hands::Right].pose.position[2]=distance;f->Publish();f->Tick();
    }
    Require(!HandsScope::binocularRef&&Get<int>(f->camera.data(),0xD0)==2,
        "medicine sharing the native binocular event cannot claim the optical gesture");
    binocularFixtureType=0x10A;
    f->tracking.hands[Hands::Right].pose.position[2]=-.8f;f->Publish();f->Tick();
    Require(HandsScope::binocularRef==1&&HandsScope::binocularHand==Hands::Right,"right-hand binocular adopted with unrelated left item intact");
    Require(!HandsScope::binocularWait,"adoption while lowered arms binocular eye gesture");
    f->tracking.hands[Hands::Right].pose.position[2]=-.08f;f->Publish();f->Tick();
    Require(Get<int>(f->camera.data(),0xD0)==9&&f->pushes==1,"right-hand binocular raises into native view");View();
    Require(Get<unsigned>(f->player.data(),0x328)==99&&Get<unsigned>(f->player.data(),0x3A8)==1&&Get<unsigned>(f->camera.data(),0xCC)==0,
        "right viewing never takes native ownership of either hand or previous-item restore ref");
    Require(Get<unsigned char>(f->gui.data(),0xF4)==1,"right viewing marks the retained binocular event active");
    f->tracking.hands[Hands::Right].buttons=2;f->Publish();f->Tick();
    Require(Get<int>(f->camera.data(),0xD0)==2,"B cancels right-hand binocular view without requiring a native left binocular");
    f->tracking.hands[Hands::Right].buttons=0;f->tracking.hands[Hands::Right].pose.position[2]=-.8f;f->Publish();f->Tick();
    f->tracking.hands[Hands::Right].pose.position[2]=-.08f;f->Publish();f->Tick();
    Require(Get<int>(f->camera.data(),0xD0)==9,"lower and raise rearms binocular after manual cancellation");
    f->tracking.hands[Hands::Right].grip=0;f->Publish();f->Tick();
    Require(Get<int>(f->camera.data(),0xD0)==2&&Get<unsigned char>(f->gui.data(),0xF4)==0,
        "right grip release exits native viewing and clears event before actual drop");
    Require(Get<unsigned>(f->player.data(),0x328)==99&&Get<unsigned>(f->player.data(),0x3A8)==1,"view exit preserves exact hand refs");
    Put(f->player.data(),0x3A8,0u);f->Tick();Require(!HandsScope::binocularRef,"right drop is never resurrected");
}
void VerticalOpticBasis(){
    float basis[9]{};const float f[3]{0,1,0};
    Require(OpticViewMath::Level(f,basis)&&Close(static_cast<float>(HandsMath::Detail::Determinant(basis)),-1),
        "looking straight up retains a finite orthonormal optical camera");
    const float zero[3]{};Require(!OpticViewMath::Level(zero,basis),"invalid zero aim cannot publish an optic view");
}
void PerHandReadinessAndWeaponRearm(){
    auto f=std::make_unique<Fixture>();f->leftPresent=true;
    f->tracking.hands[Hands::Left]=f->tracking.hands[Hands::Right];f->Publish();
    Put(f->otherWeapon.data(),0x94,0);HandsScope::Native native{};
    Require(HandsScope::Context(f->Camera(),native,Hands::Left)&&native.capable&&native.hand==Hands::Left,
        "an empty preferred left optic remains available even when the right firearm is loaded");
    Put(f->otherWeapon.data(),0x94,8);Put(f->otherWeapon.data(),0xA1,std::uint8_t(1));native={};
    Require(HandsScope::Context(f->Camera(),native,Hands::Left)&&native.capable&&native.hand==Hands::Right,
        "reloading offhand cannot mask a ready optic in the other hand");
    f->leftPresent=false;f->Publish();f->Tick();Require(HandsScope::owned,"ready firearm enters");
    f->Mode(2);f->Tick();Require(!HandsScope::owned&&HandsScope::waitForLower,"manual cancellation latches same weapon");
    f->rightPresent=false;f->Publish();f->Tick();
    Require(HandsScope::waitForLower,"a temporary missing native slot cannot clear the same-weapon cancellation latch");
    f->rightPresent=true;Put(f->weaponTemplate.data(),0x160,33);f->Publish();f->Tick();
    Require(HandsScope::owned,"reused address with a new weapon type does not inherit the old cancellation latch");
    f->Mode(2);f->Tick();Require(HandsScope::waitForLower,"same new type still retains its own manual cancellation latch");
    f->useOtherWeapon=true;Put(f->otherWeapon.data(),0xA1,std::uint8_t(0));f->Publish();f->Tick();
    Require(HandsScope::owned&&HandsScope::ownedWeapon==reinterpret_cast<std::uintptr_t>(f->otherWeapon.data()),
        "a different gun does not inherit another weapon's lower-to-rearm latch");
}

void ProfileRefreshesWhenTemplateTypeChanges(){
    auto f=std::make_unique<Fixture>();wchar_t folder[MAX_PATH]{},path[MAX_PATH]{};
    Require(GetTempPathW(MAX_PATH,folder)&&GetTempFileNameW(folder,L"vrs",0,path),"scope profile fixture path");
    WritePrivateProfileStringW(L"Scope_4",L"OpticOffsetUpCentimeters",L"8",path);
    WritePrivateProfileStringW(L"Scope_33",L"OpticOffsetUpCentimeters",L"18",path);
    lstrcpynW(HandsScope::scopeConfigPath,path,MAX_PATH);HandsScope::profileWeapon=0;
    Put(f->weaponTemplate.data(),0x160,4);f->Publish();f->Tick();
    Require(HandsScope::profileType==4&&Close(HandsScope::configuration.opticOffsetUpMeters,.08f),"first template profile loaded");
    Put(f->weaponTemplate.data(),0x160,33);f->Publish();f->Tick();
    Require(HandsScope::profileType==33&&Close(HandsScope::configuration.opticOffsetUpMeters,.18f),
        "reused native weapon address cannot retain a different template optic profile");
    HandsScope::scopeConfigPath[0]=0;DeleteFileW(path);
}

void ScopedFiringFreshness(){
    auto f=std::make_unique<Fixture>();const auto before=HandsAim::scopedAimPublishes;
    Enter(*f);Require(HandsAim::scopedAimPublishes>before,"owned optics publish a fresh tracked firing ray");
    const auto view=View();
    for(unsigned a=0;a<3;++a)Require(Close(HandsAim::scopedAim.direction[a],view.basis[a]),"firing refresh follows the displayed optic direction");
    HandsScope::input.contextTick=GetTickCount()-500;
    f->tracking.head.tick=f->tracking.hands[Hands::Right].pose.tick=GetTickCount();
    HandsScope::PublishTracking(f->tracking,true);const auto beforeStall=HandsAim::scopedAimPublishes;f->Tick();
    Require(HandsAim::scopedAimPublishes>beforeStall,"fresh tracked optics keep firing available when animation publication stalls");
    f->tracking.hands[Hands::Right].pose.tick=GetTickCount()-101;
    HandsScope::PublishTracking(f->tracking,true);const auto beforeLoss=HandsAim::scopedAimPublishes;f->Tick();
    Require(HandsAim::scopedAimPublishes==beforeLoss,"lost controller tracking never renews firearm freshness");
    auto manual=std::make_unique<Fixture>();manual->Mode(3,2);manual->Publish();const auto beforeManual=HandsAim::scopedAimPublishes;manual->Tick();
    Require(HandsScope::owned&&HandsAim::scopedAimPublishes>beforeManual,"a native scope renews aim only after adoption by fresh physical intent");
    auto orphan=std::make_unique<Fixture>();orphan->Mode(3,2);orphan->tracking.hands[Hands::Right].pose.position[2]=-.8f;
    orphan->Publish();const auto beforeOrphan=HandsAim::scopedAimPublishes;orphan->Tick();
    Require(!HandsScope::owned&&HandsAim::scopedAimPublishes==beforeOrphan,"an unwanted native restore never renews firearm freshness");
}
int main() {
    ScopedFiringFreshness();
    ProfileRefreshesWhenTemplateTypeChanges();PerHandReadinessAndWeaponRearm();
    {
        auto f=std::make_unique<Fixture>();f->Mode(2,2);Put(f->camera.data(),0xD8,1);Put(f->camera.data(),0xDC,1);
        Put(f->camera.data(),0xE4,1);
        f->Publish();f->Tick();Require(HandsScope::owned&&f->pushes==1,"ordinary camera predecessors and live E4=1 do not block immersive scope");
        f->tracking.hands[Hands::Right].pose.position[2]=-.8f;f->Publish();f->Tick();
        Require(f->pops==1&&Get<int>(f->camera.data(),0xD0)==2&&Get<int>(f->camera.data(),0xD4)==2&&
            Get<int>(f->camera.data(),0xD8)==1&&Get<int>(f->camera.data(),0xDC)==1&&Get<int>(f->camera.data(),0xE0)==0,
            "scope preserves the full normal stack across native push/pop");
        Require(Get<int>(f->camera.data(),0xE4)==1,"scope push/pop never overwrites the adjacent E4 field");
    }
    LeftScopeNativeGetterRegression();LeftScopeAndForcedExit();TransitionAndView();EntryGuards();TrackingAndGameplayLoss();ScopeOverlay();NativeOwnership();
    ManualCancellation();ControllerRotationAndStaleView();FinalSupportedGunFrame();
    DiagnosticFailureHistory();ButtonScopeMode();ImmersiveGestureOnly();
    NativeOpticControls();
    LiveOpticMotion();ExactProjectileOptic();CapturedShotTracksLiveSniper();NativeOpticMotion();LateNativeRestoreUsesPhysicalIntent();ScopedNativeReloadLifecycle();PhysicalBinocular();RightPhysicalBinocular();VerticalOpticBasis();
    std::puts("Immersive scope native adapter, ownership, gameplay/UI gates and optical view fixture tests passed.");
}
