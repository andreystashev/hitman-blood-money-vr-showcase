#include "reload_dll.cpp"
#include <cassert>
#include <initializer_list>

namespace ReloadGame {
namespace {bool visible=true;Stats statistics{};unsigned manualNotices=0;std::uintptr_t manualPlayer=0;std::uint32_t manualRef=0;}
bool Install(std::uintptr_t,FrameFn,CommitFn,void*,KnownMagazineFn,RecycleFn){return false;}
bool ReturnCartridges(std::uintptr_t,std::uint32_t,int){return false;}
bool RegisterHandsTick(std::uint32_t,PlayerTick::Callback){return false;}
void SetEnabled(bool value){statistics.managed=value;}
void SetTestMagazineSupply(bool){}
void SetAutoReload(bool){}
bool AuthorizeManualReload(std::uint32_t version,std::uintptr_t player,std::uint32_t ref){
    if(version!=1||!player||!ref)return false;
    ++manualNotices;manualPlayer=player;manualRef=ref;return true;
}
bool SetMagazinePresent(bool value){visible=value;return true;}
bool RequestNativeReload(const Context&){return false;}
bool RequestDualReload(std::uintptr_t,std::uint32_t,unsigned){return false;}
Stats Snapshot(){return statistics;}
const char* AvailabilityName(Availability){return "ready";}
}
namespace {
bool casingWall=false;
bool TestWorldRay(std::uintptr_t player,const float* eye,const float* point){assert(player==100&&eye[1]==170&&point[0]>0);return !casingWall;}
bool referenceReady=true;
BOOL __cdecl TestReference(CameraHands::Reference* output) {
    if(!output||output->bytes!=sizeof(*output)||output->version!=CameraHands::Version)return FALSE;
    *output={};output->bytes=sizeof(*output);output->version=CameraHands::Version;output->ready=referenceReady;
    output->rotation[0]=output->rotation[4]=output->rotation[8]=1;
    return referenceReady?TRUE:FALSE;
}
}

int main() {
    {
        using namespace ReloadGrip;
        Pose left{},right=left;right.up=ReloadGrip::Scale(right.up,-1);
        const Vec3 length{0,1,0},normal{0,0,1};
        float leftBasis[9]{},rightBasis[9]{};
        MagazineModelBasis(left,length,normal,false,leftBasis);
        MagazineModelBasis(right,length,normal,true,rightBasis);
        for(unsigned i=0;i<9;++i)assert(std::fabs(leftBasis[i]-rightBasis[i])<.0001f);
        float otherFace[9]{};MagazineModelBasis(left,length,normal,true,otherFace);
        const auto first=MagazineFacing(leftBasis,{1,0,0},{1,0,0},left.forward);
        const auto opposite=MagazineFacing(otherFace,{1,0,0},{1,0,0},left.forward);
        assert(std::fabs(first)>.95f&&std::fabs(first+opposite)<.001f);

        ReloadGame::Transform target{};
        target.valid=true;target.basis[2]=target.basis[4]=target.basis[6]=1;target.position[0]=80;
        auto start=target;start.position[0]=-3;start.position[1]=-6;start.position[2]=2;
        const auto axis=Unit({.26f,1,0});
        const auto pose=SeatMagazine(target,start,axis,.62f);
        const auto offset=LocalPosition(target,{pose.position[0],pose.position[1],pose.position[2]});
        assert(offset.x<0&&offset.y<0&&std::fabs(offset.x-.26f*offset.y)<.0001f&&std::fabs(offset.z)<.0001f);
        assert(SeatMagazine(target,start,axis,1).position[0]==80);

        std::int16_t single[ReloadAudio::Count]{},pair[ReloadAudio::CartridgePairCount]{};
        ReloadAudio::GenerateMechanical(single,ReloadAudio::Effect::Cartridge);
        ReloadAudio::GenerateMechanical(pair,ReloadAudio::Effect::CartridgePair);
        const auto peak=[](const auto& samples,unsigned from,unsigned to){int value=0;
            for(unsigned i=from;i<to;++i)value=std::max(value,std::abs(int(samples[i])));return value;};
        constexpr unsigned second=ReloadAudio::Rate*ReloadAudio::CartridgeIntervalMs/1000;
        assert(peak(pair,0,250)>500&&peak(pair,1100,second-1)<100&&peak(pair,second,second+220)>500);
        assert(peak(single,second,ReloadAudio::Count)<100);
    }
    {
        SceneAmmoBridge::Wrist wrist{{0,0,1,0,1,0,1,0,0},{-111.2f,-4.2f,6.4f},1};
        const ReloadGrip::Vec3 palmRig{.081f,-.012f,.021f};
        NativeMagazine::Model box{};
        box.center[0]=3;box.center[1]=-1;box.center[2]=2;
        box.halfExtents[0]=6;box.halfExtents[1]=4;box.halfExtents[2]=1.5f;
        box.feedOffset[0]=6;box.gripNormal[2]=-1;
        const auto frame=SceneWrist(wrist);
        for(unsigned hand:{0u,1u}){
            const auto pose=ScenePackGrip(wrist,hand,box,palmRig);
            assert(pose.valid&&HandsMath::Detail::Orthonormal(pose.basis,false));
            const auto contact=ReloadGrip::LocalPosition(frame,{pose.position[0],pose.position[1],pose.position[2]});
            assert(std::fabs(contact.x-palmRig.x*unitsPerMeter)<.003f);
            assert(std::fabs(contact.y-palmRig.y*unitsPerMeter)<.003f);
            assert(std::fabs(contact.z-box.halfExtents[2]-(palmRig.z+ReloadGrip::MagazinePalmClearance)*unitsPerMeter)<.003f);
            assert(std::fabs(pose.basis[2]+1.f)<.001f);
        }
    }
    // Exercise the exported notice through the real DLL wrapper. Native
    // identity/lifetime/single-use validation is covered by reload.game.
    assert(!BloodMoneyReload_AuthorizeManualReload(2,123,456)&&
           !BloodMoneyReload_AuthorizeManualReload(1,0,456)&&
           !BloodMoneyReload_AuthorizeManualReload(1,123,0));
    assert(!ReloadGame::manualNotices);
    assert(BloodMoneyReload_AuthorizeManualReload(1,123,456));
    assert(ReloadGame::manualNotices==1&&ReloadGame::manualPlayer==123&&ReloadGame::manualRef==456);
    {
        // Hands can now draw a stored weapon with grip alone. Reload must
        // leave that same hand free instead of creating a magazine as well.
        const auto saved=logicConfig;
        for(bool sharedPocket:{false,true})for(unsigned hand=0;hand<2;++hand){
            auto& pockets=logicConfig.pockets;pockets={};
            pockets.enabled=pockets.hints=pockets.sidePouches=true;pockets.sharedPouch=sharedPocket;
            pockets.right=sharedPocket?0.f:.24f;pockets.up=-.62f;pockets.forward=.10f;pockets.radius=.18f;
            SceneAmmoBridge::Frame scene{};scene.gameplay=scene.pocketFrame.valid=true;
            scene.pocketFrame.position[1]=1.7f;scene.pocketFrame.basis[2]=scene.pocketFrame.basis[4]=scene.pocketFrame.basis[6]=1;
            const unsigned mask=1u<<hand;scene.freeHands=scene.drawHands=scene.gripMask=mask;
            Pose frame{};frame.position={0,1.7f,0};const auto center=PocketZones::Center(frame,pockets,hand);
            auto& wrist=scene.wrist[hand];wrist.valid=true;wrist.basis[2]=wrist.basis[4]=wrist.basis[6]=1;
            wrist.position[0]=center.x-.04f;wrist.position[1]=center.y;wrist.position[2]=center.z-.018f;
            assert(PouchDrawRequested(scene,true,hand,pockets,0));
            ReloadLogic::Config config{};config.pockets=pockets;config.physicalMagazines=true;
            ReloadLogic::Engine local(config);ReloadLogic::Input input{};
            input.frameId=1;input.timeMs=10;input.trackingValid=true;input.pocketFrame=frame;input.pocketFrameValid=true;
            input.offhand.position=input.storageHand=center;input.storageHandValid=true;
            input.magWell.position={20,20,20};input.slideGrip.position={30,30,30};
            ReloadLogic::Snapshot ammo{};ammo.valid=ammo.supported=ammo.gameplay=true;ammo.generation=1;ammo.weaponId=42;
            ammo.nativeCount=1;ammo.chambered=true;ammo.capacity=7;ammo.reserve=14;
            local.Tick(ammo,input);input.gripDown=true;++input.frameId;input.timeMs+=10;
            input.supplyBlocked=PouchDrawRequested(scene,true,hand,pockets,0);
            assert(!local.Tick(ammo,input).holdingMagazine);
            Session card{};ReloadLogic::Output output{};output.canTakeAmmo=true;
            ContextCards(card,scene,true,output,hand,0);
            assert(card.contextUI.hint.primary==VRContextUI::Action::PickupItem&&card.contextUI.hint.key[0]==VRContextUI::Key::Grip);
            assert(card.contextUI.hint.secondary==VRContextUI::Action::None);
            scene.freeHands=scene.drawHands=0;scene.stowableHands=mask;
            ContextCards(card,scene,true,output,hand,mask);
            assert(card.contextUI.hint.primary==VRContextUI::Action::Stow&&card.contextUI.hint.key[0]==VRContextUI::Key::ReleaseGrip);
            scene.freeHands=scene.drawHands=mask;scene.stowableHands=0;
            assert(!PouchDrawRequested(scene,false,hand,pockets,0));
            scene.preferredPickupHands=mask;assert(!PouchDrawRequested(scene,true,hand,pockets,0));
            ContextCards(card,scene,true,output,hand,0);assert(!card.contextUI.hint.ref);
            scene.preferredPickupHands=0;scene.gripMask=0;assert(!PouchDrawRequested(scene,true,hand,pockets,0));
            scene.gripMask=mask;scene.freeHands=0;assert(!PouchDrawRequested(scene,true,hand,pockets,0));
            scene.freeHands=mask;scene.drawHands=0;assert(!PouchDrawRequested(scene,true,hand,pockets,0));
            scene.drawHands=mask;wrist.position[0]+=1;assert(!PouchDrawRequested(scene,true,hand,pockets,0));wrist.position[0]-=1;
            pockets.confirmation=true;assert(!PouchDrawRequested(scene,true,hand,pockets,0));
            assert(PouchDrawRequested(scene,true,hand,pockets,hand?1u:0x100u));
            ContextCards(card,scene,true,output,hand,0);
            assert(card.contextUI.hint.key[0]==(hand?VRContextUI::Key::GripA:VRContextUI::Key::GripX));
        }
        logicConfig=saved;
    }
    {
        HandsInputIPC::SharedInput shared{};
        const auto now=GetTickCount();
        HandsInputIPC::Initialize(shared,GetCurrentProcessId(),now);
        shared.sample.gates=HandsInputIPC::Enabled|HandsInputIPC::Focused|HandsInputIPC::Gameplay;
        auto& frame=shared.sample.frame;
        frame.present=frame.mounted=frame.head.positionValid=frame.head.orientationValid=true;
        frame.tick=frame.head.tick=now;
        const auto saved=inputShared;
        inputShared=&shared;
        for(unsigned offhand:{0u,1u}){
            frame.hands[1-offhand]={};
            auto& hand=frame.hands[offhand];
            hand.inputValid=hand.pose.positionValid=hand.pose.orientationValid=true;
            hand.pose.tick=now;
            Hands::TrackingFrame tracked{};
            assert(ReadInput(tracked,offhand)&&!ReadInput(tracked,1-offhand));
        }
        inputShared=saved;
    }
    {
        const auto saved=session;const bool enabledBefore=enabled.load(),magazinesBefore=nativeMagazines,casingsBefore=nativeShotCasings;
        enabled=true;nativeMagazines=true;nativeShotCasings=false;ReloadGame::SetEnabled(true);
        session={};session.tick=GetTickCount();session.native.player=123;session.native.weapon=456;session.native.weaponType=19;
        session.native.supported=true;session.logic.valid=true;session.logic.paused=false;
        session.native.gameplay=true;session.heldMagazineObject=0x1234;session.heldMagazineRenderObject=0x5678;
        std::uint32_t opaqueObjects[2]{};
        assert(!BloodMoneyReload_GetOpaqueMagazineObjects(nullptr));
        assert(BloodMoneyReload_GetOpaqueMagazineObjects(opaqueObjects)&&opaqueObjects[0]==0x1234&&opaqueObjects[1]==0x5678);
        assert(BloodMoneyReload_GetOpaqueMagazine()==0x1234);
        session.tick=GetTickCount()-201;
        assert(!BloodMoneyReload_GetOpaqueMagazineObjects(opaqueObjects)&&!opaqueObjects[0]&&!opaqueObjects[1]);
        session.tick=GetTickCount();
        assert(BloodMoneyReload_SuppressShotCasing(123,456));assert(!BloodMoneyReload_SuppressShotCasing(123,457));
        nativeShotCasings=true;assert(BloodMoneyReload_SuppressShotCasing(123,456)); // Cylinder keeps cases, regardless of effect setting.
        session.native.weaponType=5;session.native.operation=4;
        assert(!NativeShotOwnsCasings(session.native)&&BloodMoneyReload_SuppressShotCasing(123,456));
        shotCasingClaims={};
        for(const int type:{2,4,7,11,12,14,23,26,28,29,30}){
            session.native.weaponType=type;session.native.operation=2;
            assert(!NativeShotOwnsCasings(session.native));
            assert(BloodMoneyReload_SuppressShotCasing(123,456));
        }
        for(const int type:{7,26}){
            shotCasingClaims={};session.native.weaponType=type;
            assert(BloodMoneyReload_SuppressShotCasing(123,456)); // Skip the extra particle.
            auto tick=session.native;tick.observedShots=2;
            assert(shotCasingClaims.Consume(tick,GetTickCount())==0); // The native world pool owns both shots.
        }
        session.native.weaponType=31;
        for(bool setting:{false,true}){
            nativeShotCasings=setting;
            shotCasingClaims={};
            assert(NativeShotOwnsCasings(session.native)&&!BloodMoneyReload_SuppressShotCasing(123,456));
            auto shot=session.native;shot.observedShots=1;
            assert(shotCasingClaims.Consume(shot,GetTickCount())==0);
        }
        session.native.weaponType=22;assert(!BloodMoneyReload_SuppressShotCasing(123,456));
        session.native.weaponType=23;session.native.operation=1;assert(BloodMoneyReload_SuppressShotCasing(123,456));
        session.tick=GetTickCount()-201;assert(!BloodMoneyReload_SuppressShotCasing(123,456));
        shotCasingClaims={};
        session=saved;enabled=enabledBefore;nativeMagazines=magazinesBefore;nativeShotCasings=casingsBefore;ReloadGame::SetEnabled(false);
    }
    {
        const auto saved=session;const bool enabledBefore=enabled.load(),modeBefore=logicConfig.holdMechanismMode;
        enabled=true;logicConfig.holdMechanismMode=true;session={};session.tick=GetTickCount();
        session.native.player=123;session.native.weaponHand=1;session.native.supported=session.logic.valid=true;
        session.logic.paused=false;session.logic.state=ReloadLogic::State::HoldingSlide;
        assert(BloodMoneyReload_MechanismHands(123)==1&&!BloodMoneyReload_MechanismHands(124));
        session.native.weaponHand=0;assert(BloodMoneyReload_MechanismHands(123)==2);
        session.logic.state=ReloadLogic::State::HoldingMagazine;assert(!BloodMoneyReload_MechanismHands(123));
        session.logic.state=ReloadLogic::State::HoldingSlide;logicConfig.holdMechanismMode=false;assert(BloodMoneyReload_MechanismHands(123)==2);
        logicConfig.holdMechanismMode=true;session.logic.paused=true;assert(!BloodMoneyReload_MechanismHands(123));
        session.logic.paused=false;session.tick=GetTickCount()-101;assert(!BloodMoneyReload_MechanismHands(123));
        session=saved;enabled=enabledBefore;logicConfig.holdMechanismMode=modeBefore;
    }
    {
        for(int type:{2,17,34,35,36})assert(ReloadProfiles::CartridgeFamily(type)==0);
        for(int type:{6,23,25,30,31})assert(ReloadProfiles::CartridgeFamily(type)==1);
        for(int type:{7,26})assert(ReloadProfiles::CartridgeFamily(type)==2);
        WeaponParts::Definition bounds[3]{};
        WeaponParts::Bone rest[3]{};
        WeaponParts::Model receiver{};
        receiver.count=3;receiver.frame=1;receiver.slide=2;
        receiver.definitions=reinterpret_cast<std::uintptr_t>(bounds);
        receiver.rest=reinterpret_cast<std::uintptr_t>(rest);
        const float basis[]{0,0,1,0,1,0,1,0,0};
        for(unsigned i:{1u,2u}){
            std::memcpy(rest[i].basis,basis,sizeof(basis));
            bounds[i].size[0]=2;bounds[i].size[1]=3;bounds[i].size[2]=4;
        }
        rest[2].position[1]=2;
        NativeInterior::Box liner{};
        const auto read=[](auto address,auto& data){return ReadPart(address,data);};
        assert(NativeInterior::ReceiverShape(receiver,read,liner)&&liner.visible&&!liner.followsSlide&&liner.backWall);
        assert(liner.center[1]-liner.half[1]>=-1&&liner.center[1]+liner.half[1]<=3);
        bounds[1].size[2]=65;
        bounds[2].size[2]=8.6f;
        assert(NativeInterior::ReceiverShape(receiver,read,liner)&&liner.half[2]>7&&liner.half[0]<.1f);
        rest[2].position[1]=12;
        assert(!NativeInterior::ReceiverShape(receiver,read,liner));

        receiver.loading=2;
        bounds[1].size[1]=10;
        rest[2].position[1]=3;
        rest[2].position[2]=-9;
        assert(NativeInterior::ShellPortShape(receiver,read,liner)&&liner.visible&&!liner.followsSlide);
        assert(liner.center[1]==5&&liner.center[2]==-8&&liner.half[2]==6);
        rest[2].position[1]=12;
        assert(!NativeInterior::ShellPortShape(receiver,read,liner));
    }
    {
        // Retail rifle axes in Z/Y/X storage, with the bolt pivot at the
        // side of the receiver and the carrier extending along the barrel.
        WeaponParts::Definition d[3]{};
        WeaponParts::Bone rest[3]{};
        WeaponParts::Model rifle{};
        rifle.count=3;rifle.frame=1;rifle.slide=2;
        rifle.definitions=reinterpret_cast<std::uintptr_t>(d);
        rifle.rest=reinterpret_cast<std::uintptr_t>(rest);
        const float basis[]{1,0,0,0,1,0,0,0,-1},barrel[]{1,0,0};
        for(unsigned index:{1u,2u})std::memcpy(rest[index].basis,basis,sizeof(basis));
        d[1].size[0]=2.6f;d[1].size[1]=11.f;d[1].size[2]=30.f;
        d[2].center[2]=10.52f;d[2].size[0]=1.58f;d[2].size[1]=1.4f;d[2].size[2]=9.1f;
        rest[2].position[0]=28.11f;rest[2].position[1]=9.73f;rest[2].position[2]=-2.56f;
        const auto read=[](auto address,auto& value){return ReadPart(address,value);};
        NativeReloadContact::Handle handle{};
        assert(NativeReloadContact::SideHandle(rifle,read,barrel,true,handle));
        assert(std::fabs(handle.point.x-28.11f)<.01f&&handle.point.z<-4.f&&handle.outward.z<-.99f&&handle.pull.x<-.99f);
        rest[2].position[2]=2.99f;d[2].center[2]=-4.10f;
        assert(NativeReloadContact::SideHandle(rifle,read,barrel,false,handle));
        assert(handle.point.z>4.f&&handle.outward.z>.99f&&std::fabs(handle.point.x-24.01f)<.01f);
        assert(NativeReloadContact::TopSlide(rifle,read,barrel,handle));
        assert(handle.point.x<24.01f&&handle.point.y>rest[2].position[1]+1.f&&handle.pull.x<-.99f);
    }
    {
        // A quarter-turn in the carried clip is corrected before the dock
        // and the same point on the clip remains against the palm.
        ReloadGame::Transform held{},receiver{};
        held.valid=receiver.valid=true;
        const float from[]{1,0,0,0,1,0,0,0,-1},to[]{0,0,1,0,1,0,1,0,0};
        std::memcpy(held.basis,from,sizeof(from));std::memcpy(receiver.basis,to,sizeof(to));
        const ReloadLogic::Vec3 palm{1,2,3};
        const auto clipPoint=ReloadGrip::LocalPosition(held,palm);
        assert(ReloadGrip::BasisAlignment(ReloadGrip::AlignMagazineApproach(held,receiver,palm,.27f,1).basis,from)>2.99f);
        const auto approach=ReloadGrip::AlignMagazineApproach(held,receiver,palm,.16f,1);
        const auto aligned=ReloadGrip::AlignMagazineApproach(held,receiver,palm,.08f,1);
        const auto pinned=ReloadGrip::WorldPosition(aligned,clipPoint);
        assert(ReloadGrip::BasisAlignment(approach.basis,to)>1.5f&&ReloadGrip::BasisAlignment(aligned.basis,to)>2.99f);
        assert(std::fabs(pinned.x-palm.x)<.001f&&std::fabs(pinned.y-palm.y)<.001f&&std::fabs(pinned.z-palm.z)<.001f);
    }
    {
        ReloadGame::Context context{};context.barrelValid=true;context.barrelLocal[0]=1;
        ReloadGame::Transform root{};root.valid=true;root.basis[0]=root.basis[4]=root.basis[8]=1;
        const auto port=EjectionPort(context,nullptr,root);const auto flight=CasingFlight::Launch(port.basis,7);
        // +X authored muzzle maps to +Z in the world. Ejection is away from the receiver side.
        assert(flight.velocity.x>2.7f*std::fabs(flight.velocity.z)&&flight.velocity.y>0);
    }
    {
        // The visible charging-handle region includes its authored mesh center
        // and the rendered weapon transform, not only its attachment pivot.
        WeaponParts::Definition d[2]{};WeaponParts::Bone rest[2]{};
        const float basis[]{0,0,1,0,1,0,1,0,0};std::memcpy(rest[1].basis,basis,36);
        for(unsigned a=0;a<3;++a){d[1].center[a]=float(a+2);d[1].size[a]=float(a+1);rest[1].position[a]=float((a+1)*10);}
        WeaponParts::Model part{};part.count=2;part.definitions=reinterpret_cast<std::uintptr_t>(d);part.rest=reinterpret_cast<std::uintptr_t>(rest);
        ReloadGame::Transform root{};root.valid=true;std::memcpy(root.basis,basis,36);root.position[0]=100;root.position[1]=200;root.position[2]=300;
        ReloadVisual::Box box{};assert(PartBox(part,1,root,box)&&box.visible);
        assert(box.center[0]==112&&box.center[1]==223&&box.center[2]==334&&box.halfExtents[2]==3);
        assert(!PartBox(part,2,root,box));
        // A reload-specific contour is no longer sent to the camera.
        PickupOutlineBridge::Frame outline{};outline.enabled=1;
        assert(!BloodMoneyReload_GetPickupOutline(&outline)&&!outline.enabled);

        SceneAmmoBridge::Frame scene;scene.gameplay=scene.pocketFrame.valid=true;scene.pocketFrame.basis[2]=scene.pocketFrame.basis[4]=scene.pocketFrame.basis[6]=1;
        scene.pocketFrame.position[1]=1.7f;scene.freeHands=scene.drawHands=scene.gripMask=3;
        logicConfig.pockets.enabled=logicConfig.pockets.sharedPouch=logicConfig.pockets.hints=logicConfig.pockets.confirmation=true;
        logicConfig.pockets.right=0;logicConfig.pockets.up=-.62f;logicConfig.pockets.forward=.24f;logicConfig.pockets.radius=.14f;
        for(auto& w:scene.wrist){w.valid=1;std::memcpy(w.basis,basis,36);w.position[0]=-.04f;w.position[1]=1.08f;w.position[2]=.222f;}
        ReloadVisual::VisualState visual;ReloadLogic::Output output;SharedPouchVisual(visual,scene,true,output,0,0,false);
        assert(visual.sidePouches[0].visible&&!visual.pocketLabels[0].text[0]&&!visual.pocketLabels[1].text[0]);
        assert(PouchDrawRequested(scene,true,0,logicConfig.pockets,0x100u)&&PouchDrawRequested(scene,true,1,logicConfig.pockets,1u));
        assert(!PouchDrawRequested(scene,false,1,logicConfig.pockets,1u));
        // Confirmation/draw arbitration applies equally to two side pockets.
        logicConfig.pockets.sharedPouch=false;logicConfig.pockets.right=0;logicConfig.pockets.up=-.62f;logicConfig.pockets.forward=.24f;
        assert(PouchDrawRequested(scene,true,0,logicConfig.pockets,0x100u));
        scene.gripMask=0;assert(!PouchDrawRequested(scene,true,0,logicConfig.pockets,0x100u));scene.gripMask=3;
        logicConfig.pockets.sharedPouch=true;
        scene.drawHands=0;visual={};SharedPouchVisual(visual,scene,true,output,0,0,false);
        assert(!PouchDrawRequested(scene,true,1,logicConfig.pockets,1u));
        assert(!visual.pocketLabels[0].text[0]&&!visual.pocketLabels[1].text[0]);
        scene.drawHands=3;Session card;card.tick=GetTickCount();
        ContextCards(card,scene,true,output,0,0);
        assert(card.contextUI.hint.primary==VRContextUI::Action::PickupItem&&card.contextUI.hint.key[0]==VRContextUI::Key::GripX);
        assert(card.contextUI.nativeHint.key[0]==VRContextUI::Key::GripA&&!card.visual.pocketLabels[0].text[0]);
        sceneHeld.ref=500;sceneHeld.ammoType=2;sceneHeldHand=1;Pose palm{};palm.position={0,1,0};
        ContextCards(card,scene,true,output,0,0,&palm);
        assert(!card.contextUI.hint.ref&&!card.contextUI.nativeHint.ref);
        sceneHeld={};
        output.holdingMagazine=output.magazineLatched=true;ContextCards(card,scene,true,output,0,0,&palm);
        assert(card.contextUI.hint.key[0]==VRContextUI::Key::ReleaseGrip);
        ContextCards(card,scene,false,output,0,0,&palm);assert(!card.contextUI.enabled);
        output.holdingMagazine=output.magazineLatched=false;output.canCycle=true;
        logicConfig.pockets.enabled=false;
        ContextCards(card,scene,true,output,0,0,&palm,-1,&palm);
        assert(!card.contextUI.hint.ref); // Contact alone cannot prompt for a rack.
        output.shellLoading=true;ContextCards(card,scene,true,output,0,0,&palm,-1,&palm);
        assert(!card.contextUI.hint.ref); // Opening instructions await dry fire.
        card.native.weaponHand=0;
        output.actionOpen=true;ContextCards(card,scene,true,output,0,0,&palm,-1,&palm);
        assert(card.contextUI.hint.key[0]==VRContextUI::Key::X&&!std::wcscmp(card.contextUI.hint.caption[0],L"Close action"));
        logicConfig={};
    }
    {
        for(unsigned hand=0;hand<2;++hand){
            HeldAmmoAction::Button button;
            assert(!button.Update(31,hand,true,true)); // A/X held through pickup is inert.
            assert(!button.Update(31,hand,true,false));assert(button.Update(31,hand,true,true));
            assert(!button.Update(31,hand,true,true));
            assert(!button.Update(31,hand,false,false));assert(!button.Update(31,hand,true,true));
            button.Update(31,hand,true,false);assert(button.Update(31,hand,true,true));
            assert(!button.Update(33,hand,true,true)); // Cannot collect the next item with the held key.
            button.Update(33,hand,true,false);assert(!button.Update(33,1-hand,true,true));
        }
        HeldAmmoAction::GripRelease release;
        using Release=HeldAmmoAction::Release;
        bool behind=false;
        const auto shoulder=[&]{return behind;};
        release.PickedUp(100);
        assert(release.Update(99,true,0,shoulder)==Release::Held&&release.Update(100,true,0,shoulder)==Release::Held);
        assert(release.Update(101,false,0,shoulder)==Release::Held&&release.Update(108,true,.84f,shoulder)==Release::Held);
        assert(release.Update(110,true,.25f,shoulder)==Release::World);
        behind=true;
        assert(release.Update(111,true,0,shoulder)==Release::World); // The release location sticks.
        release.PickedUp(112);
        assert(release.Update(111,true,0,shoulder)==Release::Held&&release.Update(114,true,.8f,shoulder)==Release::Held);
        assert(release.Update(116,true,.25f,shoulder)==Release::Stow);
        behind=false;
        assert(release.Update(117,false,0,shoulder)==Release::Stow); // Retrying collection may outlive tracking.
        struct Model {unsigned ref=0;};Model held{91};int rounds=12,adds=0,forgets=0;
        auto collect=[&](unsigned ref){assert(ref==91);++adds;return true;};
        auto forget=[&](unsigned ref){assert(ref==91);++forgets;};
        assert(!HeldAmmoAction::CollectScene(held,rounds,[](const Model&){return false;},collect,forget));
        assert(held.ref==91&&rounds==12&&!adds&&!forgets);
        assert(!HeldAmmoAction::CollectScene(held,rounds,[](const Model&){return true;},[](unsigned){return false;},forget));
        assert(held.ref==91&&rounds==12&&!forgets);
        assert(HeldAmmoAction::CollectScene(held,rounds,[](const Model&){return true;},collect,forget));
        assert(!held.ref&&!rounds&&adds==1&&forgets==1);
        assert(!HeldAmmoAction::CollectScene(held,rounds,[](const Model&){return true;},collect,forget)&&adds==1);
    }
    {
        // Raw controller targets can reach a pouch while the solved/rendered
        // hand is elsewhere. Both hands must use the displayed palm for the
        // contact and the magazine, including when that wrist is rotated.
        ReloadLogic::Config c;c.physicalMagazines=true;
        c.pockets.enabled=c.pockets.sharedPouch=c.pockets.confirmation=c.pockets.sidePouches=true;
        c.pockets.right=0;c.pockets.up=-.46f;c.pockets.forward=.38f;c.pockets.radius=.18f;
        NativeMagazine::Model clip{};clip.weaponPart=true;clip.feedOffset[1]=6.3f;clip.gripNormal[2]=1;
        c.magazineTipOffset=MagazineTipOffset(clip);
        auto close=[](Vec3 a,Vec3 b){assert(std::fabs(a.x-b.x)<.0001f&&std::fabs(a.y-b.y)<.0001f&&std::fabs(a.z-b.z)<.0001f);};
        for(unsigned h=0;h<2;++h)for(float yaw:{0.f,.8f,-1.9f}){
            ReloadLogic::Input input;input.frameId=1;input.timeMs=10;input.trackingValid=true;
            input.head.position={8,1.7f,-4};input.head.forward={std::sin(yaw),0,std::cos(yaw)};
            input.pocketFrame=input.head;input.pocketFrameValid=true;
            input.magWell.position={20,20,20};input.slideGrip.position={30,30,30};
            const auto center=PocketZones::Center(input.pocketFrame,c.pockets,0);
            const auto raw=Add(center,Vec3{.6f,.3f,-.4f});input.offhand.position=input.storageHand=raw;input.storageHandValid=true;
            SceneAmmoBridge::Frame scene;scene.gameplay=true;auto& w=scene.wrist[h];w.valid=true;
            const float cy=std::cos(yaw),sy=std::sin(yaw),basis[]{cy,0,-sy,0,1,0,-sy,0,-cy};
            std::memcpy(w.basis,basis,36);
            const float at[]{center.x,center.y,center.z};
            for(unsigned a=0;a<3;++a)w.position[a]=at[a]-w.basis[6+a]*.04f-w.basis[a]*.018f;
            assert(VisibleHandInput(input,scene,true,h));
            const auto displayed=ReloadGrip::Palm(w.basis,w.position,h);
            close(input.offhand.position,displayed.position);close(input.storageHand,displayed.position);
            close(input.offhand.forward,displayed.forward);close(input.offhand.up,displayed.up);
            close(input.magazineHand.position,displayed.position);close(input.magazineHand.forward,displayed.forward);
            assert(PocketZones::Contact(input.pocketFrame,input.storageHand,c.pockets)==0);
            assert(PocketZones::Contact(input.pocketFrame,raw,c.pockets)<0);
            ReloadLogic::Snapshot ammo;ammo.generation=1;ammo.weaponId=42;ammo.valid=ammo.supported=ammo.gameplay=true;
            ammo.nativeCount=1;ammo.chambered=true;ammo.capacity=7;ammo.reserve=14;
            ReloadLogic::Engine local(c);auto output=local.Tick(ammo,input);assert(!output.paused&&!output.holdingMagazine);
            input.gripDown=true;++input.frameId;input.timeMs+=10;output=local.Tick(ammo,input);
            assert(output.holdingMagazine&&output.heldMagRounds==7);
            const auto held=HandMagazinePose(output.magazineTip,&clip);
            close({held.position[0]/unitsPerMeter,held.position[1]/unitsPerMeter,held.position[2]/unitsPerMeter},displayed.position);
            // Conversely, a raw target inside the pouch cannot draw a spare
            // when the actual hand is still outside its visible/contact zone.
            input.gripDown=false;input.offhand.position=input.storageHand=center;
            w.position[0]+=.6f;assert(VisibleHandInput(input,scene,true,h));
            assert(PocketZones::Contact(input.pocketFrame,input.storageHand,c.pockets)<0);
            ReloadLogic::Engine outside(c);++input.frameId;input.timeMs+=10;outside.Tick(ammo,input);
            input.gripDown=true;++input.frameId;input.timeMs+=10;assert(!outside.Tick(ammo,input).holdingMagazine);
            Pose unused;assert(!SolvedPalm(scene,false,h,unused));scene.gameplay=false;
            assert(!VisibleHandInput(input,scene,true,h)&&!input.trackingValid&&outside.Tick(ammo,input).paused);
            scene.gameplay=true;w.valid=false;
            assert(!VisibleHandInput(input,scene,true,h));w.valid=true;std::memset(w.basis,0,36);
            assert(!VisibleHandInput(input,scene,true,h));
        }
    }
    {
        const Vec3 up{0,1,0},barrel{0,0,1};
        const auto neutral=ReloadGrip::PistolFeed(up,barrel,{},up);
        assert(neutral.y>.95f&&neutral.z>.25f&&neutral.x==0);
        const auto lateral=ReloadGrip::PistolFeed(up,barrel,{.25f,.97f,0},up);
        assert(ReloadGrip::Dot(neutral,lateral)>.999f);
        const auto authored=ReloadGrip::PistolFeed(up,barrel,{.01f,.98f,.19f},up);
        const auto tiltedShaft=ReloadGrip::PistolFeed(up,barrel,up,{0,.98f,.19f});
        assert(authored.x==0&&authored.z>.18f&&authored.z<.20f);
        assert(ReloadGrip::Dot(authored,tiltedShaft)>.999f);
        const auto turned=ReloadGrip::PistolFeed(up,{-1,0,0});
        assert(turned.x<-.25f&&turned.y>.95f&&turned.z==0);
    }
    {
        // One pouch, two independent hand prompts. A visual near-marker must
        // not promise collection outside the actual contact radius.
        PocketZones::Config c;c.enabled=c.sharedPouch=c.confirmation=true;c.right=0;c.up=-.46f;c.forward=.38f;c.radius=.18f;
        Pose head{};head.position.y=1.7f;const auto center=PocketZones::Center(head,c,0);
        SceneAmmoBridge::Frame scene;scene.gameplay=true;scene.freeHands=1;scene.stowableHands=2;
        const float basis[]{0,0,1,0,1,0,1,0,0};
        for(auto& w:scene.wrist){w.valid=1;std::memcpy(w.basis,basis,36);w.position[0]=center.x-.04f;w.position[1]=center.y;w.position[2]=center.z-.018f;}
        ReloadLogic::Output out{};out.valid=out.canTakeAmmo=true;ReloadVisual::VisualState visual{};
        SharedPouchLabels(visual,scene,true,head,c,out,0,2,false);
        assert(!visual.pocketLabels[0].text[0]&&!visual.pocketLabels[1].text[0]&&visual.sidePouches[0].color==0xB060E9A5);
        scene.wrist[0].position[0]+=.19f;
        SharedPouchLabels(visual,scene,true,head,c,out,0,2,false);
        assert(!visual.pocketLabels[0].text[0]&&!visual.pocketLabels[1].text[0]&&visual.sidePouches[0].color==0xB060E9A5);
    }
    {ReloadLogic::Input grip;grip.trackingValid=grip.gripDown=grip.gripPressed=grip.magReleasePressed=true;
        ArbitrateSupport(grip,true,false,.8f);assert(supportGripBlocked&&!grip.gripDown&&grip.trackingValid&&grip.magReleasePressed);
        grip.gripDown=true;ArbitrateSupport(grip,false,false,.8f);assert(!grip.gripDown); // Still-held support cannot jump to the bolt.
        grip.gripDown=true;ArbitrateSupport(grip,true,false,.8f,true);
        assert(!supportGripBlocked&&grip.gripDown); // Actual pouch contact takes a free hand back from support without a new grip edge.
        ArbitrateSupport(grip,true,false,.8f);assert(supportGripBlocked&&!grip.gripDown);
        ArbitrateSupport(grip,false,false,0);assert(!supportGripBlocked);
        grip.gripDown=true;ArbitrateSupport(grip,true,true,.8f);assert(grip.gripDown&&!supportGripBlocked); // An existing reload lease keeps priority.
    }

    {
        WeaponParts::Definition definitions[7]{};WeaponParts::Bone bind[7]{};
        // Captured Silverballer axes: authored barrel is +model-X and the
        // ejection side is -model-Z, independent of controller forward.
        const float frame[9]{1,0,0,0,1,0,0,0,-1};
        std::memcpy(bind[1].basis,frame,sizeof(frame));bind[4]=bind[1];
        bind[4].position[0]=16.58f;bind[4].position[1]=6.45f;
        auto& d=definitions[4];d.center[1]=2.53f;d.center[2]=.425f;
        d.size[0]=1.494f;d.size[1]=2.534f;d.size[2]=11.466f;
        WeaponParts::Model part{};part.frame=1;part.slide=4;part.definitions=reinterpret_cast<std::uintptr_t>(definitions);part.rest=reinterpret_cast<std::uintptr_t>(bind);
        auto read=[](std::uintptr_t at,auto& value){return ReadPart(at,value);};
        NativeInterior::Box liner{};WeaponParts::Bone port{};
        assert(NativeInterior::Shape(part,read,liner)&&liner.half[2]<3&&liner.half[0]<d.size[0]*.6f&&liner.half[1]<d.size[1]*.4f);
        assert(liner.center[0]>14&&liner.center[0]<16&&liner.center[1]>9.5f&&liner.center[2]<-.3f);
        assert(NativeInterior::Ejection(part,read,port)&&port.basis[8]==-1);
        ReloadGame::Context gun;gun.weaponType=33;ReloadGame::Transform root;root.valid=true;
        const float worldBasis[]{0,0,1,0,1,0,1,0,0};std::memcpy(root.basis,worldBasis,36);root.position[0]=100;
        part.feed[0]=2;part.feed[1]=4;part.feed[2]=8;
        const auto chamber=EjectionPort(gun,&part,root);bind[4].position[0]+=900;
        const auto racked=EjectionPort(gun,&part,root);assert(chamber.position[0]==racked.position[0]&&chamber.position[1]==racked.position[1]&&chamber.position[2]==racked.position[2]);
        bind[4].position[0]-=900; // Handle motion cannot move either the live-round or spent-casing origin.
        float centre[3]{};WeaponParts::Vector(d.center,frame,centre);
        assert(port.position[2]<centre[2]-1.5f); // Emits outside the right wall, never from controller-left.
    }
    {
        // Execute the installed x86 hook and its trampoline with both stack
        // arguments. Unrelated physics bodies must still reach the original.
        auto* image=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x175000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));assert(image);
        const unsigned char code[]{0x83,0xEC,0x1C,0x8A,0x44,0x24,0x24,0x84,0xC0,0x55,0x8B,0x6C,0x24,0x24,0x56,0x57,0x8B,0xF9,
            0xB8,13,0,0,0,0x5F,0x5E,0x5D,0x83,0xC4,0x1C,0xC2,8,0};
        std::memcpy(image+0x174900,code,sizeof(code));FlushInstructionCache(GetCurrentProcess(),image,0x175000);
        const auto mh=MH_Initialize();assert(mh==MH_OK||mh==MH_ERROR_ALREADY_INITIALIZED);
        assert(NativeMagazinePhysics::Install(reinterpret_cast<std::uintptr_t>(image)));
        unsigned char unrelated[0x28]{};float vertices[24]{};vertices[0]=123;
        const auto get=reinterpret_cast<NativeMagazinePhysics::GetVertices>(image+0x174900);
        assert(get(unrelated,vertices,false)==13&&get(unrelated,vertices,true)==13&&vertices[0]==123);
        assert(MH_DisableHook(image+0x174900)==MH_OK);assert(MH_RemoveHook(image+0x174900)==MH_OK);
        NativeMagazine::SetPhysicsBridgeReady(false);NativeMagazinePhysics::original=nullptr;VirtualFree(image,0,MEM_RELEASE);
    }
    // The test proxy is independent of native mesh visibility and hint flags.
    testMagazineProxy=true;ReloadLogic::Output proxy{};proxy.valid=true;proxy.paused=false;proxy.holdingMagazine=true;proxy.heldMagRounds=7;
    proxy.magazineTip.position={1,2,3};ReloadVisual::VisualState proxyVisual{};
    TestMagazineVisual(proxyVisual,proxy,nullptr);assert(proxyVisual.enabled&&proxyVisual.magazine.visible&&!proxyVisual.showHints);
    assert(proxyVisual.magazine.loaded&&proxyVisual.magazine.halfExtents[0]>0&&proxyVisual.magazine.center[2]<300);
    proxy.paused=true;proxyVisual={};TestMagazineVisual(proxyVisual,proxy,nullptr);assert(!proxyVisual.enabled&&!proxyVisual.magazine.visible);
    testMagazineProxy=false;
    // Native mode must expose the next action even when there is no spare
    // ammo/model at the pouch. It must never draw the legacy fake magazine.
    ReloadLogic::Output hintState{};hintState.valid=true;hintState.paused=false;
    ReloadLogic::Input hintInput{};hintInput.offhand.position={2,0,0};
    hintState.magInserted=false;hintState.reserve=0;
    auto hints=NativeHints(hintState,hintInput,GetTickCount());
    assert(hints.enabled&&hints.labels[0].prompt==ReloadVisual::Prompt::NoReserve&&!hints.magazineWell.visible);
    assert(!hints.magazine.visible&&!hints.pouchMagazine.visible&&!hints.pouch.visible);
    hintState.reserve=7;hints=NativeHints(hintState,hintInput,GetTickCount());
    assert(!hints.pouch.visible&&hints.labels[0].prompt==ReloadVisual::Prompt::Take);
    hintState.holdingMagazine=true;hints=NativeHints(hintState,hintInput,GetTickCount());
    assert(hints.labels[0].prompt==ReloadVisual::Prompt::Insert&&!hints.pouch.visible);
    logicConfig.testButtonInsert=true;
    hints=NativeHints(hintState,hintInput,GetTickCount());assert(hints.labels[0].prompt==ReloadVisual::Prompt::ButtonInsert);
    hintState.holdingMagazine=false;hints=NativeHints(hintState,hintInput,GetTickCount());
    assert(hints.labels[0].prompt==ReloadVisual::Prompt::Take); // Empty hand needs a magazine, not insertion.
    assert(NativeHints({},hintInput,GetTickCount()).labels[0].prompt==ReloadVisual::Prompt::None);
    hintState.paused=true;hints=NativeHints(hintState,hintInput,GetTickCount());
    assert(!hints.enabled&&hints.labels[0].prompt==ReloadVisual::Prompt::None);
    hintState.paused=false;logicConfig.testButtonInsert=false;
    hintState.holdingMagazine=false;hintState.magInserted=true;hintState.canCycle=true;hintState.magRounds=7;
    hints=NativeHints(hintState,hintInput,GetTickCount());
    assert(hints.enabled&&!hints.slide.visible&&hints.labels[0].prompt==ReloadVisual::Prompt::Rack);
    reloadPrompts=false;testAmmoLabels=false;hints=NativeHints(hintState,hintInput,GetTickCount());assert(!hints.enabled);testAmmoLabels=true;
    reloadPrompts=true;hintState.paused=true;assert(!NativeHints(hintState,hintInput,GetTickCount()).enabled);
    hintState.paused=false;hintState.chamberRounds=1;hintState.state=ReloadLogic::State::Ready;
    logicConfig.reloadSlidePriority=true;hints=NativeHints(hintState,hintInput,GetTickCount());
    assert(!hints.slide.visible&&hints.labels[0].prompt!=ReloadVisual::Prompt::Rack);
    logicConfig.reloadSlidePriority=false;
    hintState.state=ReloadLogic::State::HoldingSlide;hintState.slideTravel=.05f;hintState.slidePulled=true;
    hints=NativeHints(hintState,hintInput,GetTickCount());assert(!hints.slideGuide.visible&&!hints.slide.visible);
    nativeWeaponParts=true;
    {
        // Rigid weapons use per-submesh render matrices, even when no
        // Animation::ModelSpaceBones pass runs for the weapon.
        unsigned char entry[0xB4]{},base[0x70]{},instance[0x18]{},object[0x10]{},primitive[0x40]{},ctx[0x180]{};
        auto pointer=[](void* p,unsigned at,std::uintptr_t v){std::memcpy(static_cast<unsigned char*>(p)+at,&v,4);};
        pointer(entry,0x8C,reinterpret_cast<std::uintptr_t>(base));pointer(base,0x60,100);
        pointer(instance,4,reinterpret_cast<std::uintptr_t>(object));pointer(object,8,reinterpret_cast<std::uintptr_t>(primitive)|0x80000000u);
        pointer(primitive,0x3C,4);
        WeaponParts::Bone root{};root.basis[2]=root.basis[4]=root.basis[6]=1;root.position[0]=-11000;
        std::memcpy(entry+0x48,&root,48);std::memcpy(ctx+0x2C,&root,48);
        NativeWeaponRender::State r{};r.active=true;r.ground=100;r.slide=4;r.longSlide=6;r.tick=GetTickCount();r.delta[0][2]=-3;
        NativeWeaponRender::Publish(r);const auto serial=NativeWeaponRender::slideDraws.load();
        assert(NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),reinterpret_cast<std::uintptr_t>(instance)));
        WeaponParts::Bone moved{};std::memcpy(&moved,ctx+0x2C,48);assert(moved.position[2]==-3&&moved.position[0]==-11000&&NativeWeaponRender::slideDraws==serial+1);
        r.tick=GetTickCount()-200;NativeWeaponRender::Publish(r);assert(!NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),reinterpret_cast<std::uintptr_t>(instance)));
        r.tick=GetTickCount();NativeWeaponRender::Publish(r);pointer(primitive,0x3C,1);
        assert(!NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),reinterpret_cast<std::uintptr_t>(instance))); // frame stays fixed
        r.magazineMask=1u<<9;r.magazineShift[0]=-3.6f;pointer(primitive,0x3C,9);std::memcpy(ctx+0x2C,&root,48);
        NativeWeaponRender::Publish(r);assert(NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),reinterpret_cast<std::uintptr_t>(instance)));
        std::memcpy(&moved,ctx+0x2C,48);assert(std::fabs(moved.position[0]-root.position[0]+3.6f)<.002f&&moved.position[1]==root.position[1]);
        r.active=false;std::memcpy(ctx+0x2C,&root,48);NativeWeaponRender::Publish(r);
        assert(NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),reinterpret_cast<std::uintptr_t>(instance)));
        std::memcpy(&moved,ctx+0x2C,48);assert(std::fabs(moved.position[0]-root.position[0]+3.6f)<.002f);
        // Rigid vertices already contain bind placement. Leave the original
        // native context untouched, even after the pistol is released.
        r.active=false;r.magazines[0]=100;
        NativeWeaponRender::Publish(r);unsigned char originalContext[sizeof(ctx)];std::memcpy(originalContext,ctx,sizeof(ctx));
        assert(NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),reinterpret_cast<std::uintptr_t>(instance)));
        assert(!std::memcmp(originalContext,ctx,sizeof(ctx)));
        // The first eye may see a queued object from the preceding step.
        // Preserve the submesh offset while using the final held world root.
        unsigned char payload[0x10]{};
        pointer(payload,4,reinterpret_cast<std::uintptr_t>(base));
        pointer(base,0x60,reinterpret_cast<std::uintptr_t>(payload));
        auto current=root;current.position[0]+=5;current.position[2]=9;
        std::memcpy(base,&current,sizeof(current));
        auto authored=root;authored.position[1]+=2;
        std::memcpy(ctx+0x2C,&authored,sizeof(authored));
        r.heldMagazine=reinterpret_cast<std::uintptr_t>(payload);r.tick=GetTickCount();
        NativeWeaponRender::Publish(r);
        assert(NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),reinterpret_cast<std::uintptr_t>(instance)));
        std::memcpy(&moved,ctx+0x2C,sizeof(moved));
        assert(moved.position[0]==current.position[0]&&moved.position[1]==2&&moved.position[2]==9);
        std::memcpy(ctx+0x2C,&authored,sizeof(authored));
        r.seatingMagazine=r.heldMagazine;r.heldMagazine=0;
        NativeWeaponRender::Publish(r);
        assert(NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),reinterpret_cast<std::uintptr_t>(instance)));
        std::memcpy(&moved,ctx+0x2C,sizeof(moved));
        assert(moved.position[0]==current.position[0]&&moved.position[1]==2&&moved.position[2]==9);
        NativeWeaponRender::Publish({});
        const auto payloadAddress=reinterpret_cast<std::uintptr_t>(payload);
        NativeWeaponRender::PublishScenePickup(payloadAddress+8,payloadAddress);
        WeaponParts::Bone eyePose[2]{};
        for(unsigned eye=0;eye<2;++eye){
            // Left eye was queued before the hand moved, right after it moved.
            auto queued=eye?current:root;
            auto mesh=queued;mesh.position[1]+=2;
            std::memcpy(entry+0x48,&queued,sizeof(queued));
            std::memcpy(ctx+0x2C,&mesh,sizeof(mesh));
            assert(NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),0,false,true));
            std::memcpy(&eyePose[eye],ctx+0x2C,sizeof(WeaponParts::Bone));
        }
        assert(!std::memcmp(&eyePose[0],&eyePose[1],sizeof(WeaponParts::Bone))&&eyePose[0].position[0]==current.position[0]);
        NativeWeaponRender::PublishScenePickup(0,0);
        assert(!NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),0,false,true));
        NativeWeaponRender::PublishProps(payloadAddress,0);
        assert(NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),0));
        NativeWeaponRender::PublishProps(0,0);
        NativeWeaponRender::PublishCartridges({payloadAddress,0,0,0});
        for(unsigned eye=0;eye<2;++eye){
            const auto queued=eye?current:root;
            auto mesh=queued;mesh.position[1]+=2;
            std::memcpy(entry+0x48,&queued,sizeof(queued));
            std::memcpy(ctx+0x2C,&mesh,sizeof(mesh));
            // Static and rigid cartridge templates share the same finalized root.
            assert(NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),0,false,eye==0));
            std::memcpy(&eyePose[eye],ctx+0x2C,sizeof(WeaponParts::Bone));
        }
        assert(!std::memcmp(&eyePose[0],&eyePose[1],sizeof(WeaponParts::Bone)));
        NativeWeaponRender::PublishCartridges({});
        assert(!NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),0));
        std::memcpy(entry+0x48,&root,sizeof(root));
        pointer(base,0x60,100);
        // The native cylinder and every child use the same authored hinge
        // transform; vertex placement rotates around the closed pivot.
        r={};r.active=true;r.tick=GetTickCount();r.ground=100;r.mechanismTransform=true;r.mechanismMask=1u<<4;
        r.mechanismClosed.basis[2]=r.mechanismClosed.basis[4]=r.mechanismClosed.basis[6]=1;
        const float q[]{0,0,.70710678f,.70710678f};NativeReloadAnimation::QuaternionBasis(q,r.mechanismPose.basis);
        pointer(primitive,0x3C,4);auto start=root;start.position[0]+=1;std::memcpy(ctx+0x2C,&start,48);
        NativeWeaponRender::Publish(r);assert(NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),reinterpret_cast<std::uintptr_t>(instance)));
        std::memcpy(&moved,ctx+0x2C,48);assert(std::fabs(moved.position[0]-root.position[0])<.002f&&std::fabs(moved.position[1]-1)<.002f);
        r.mechanismBindPose=true;start.position[0]+=80;std::memcpy(ctx+0x2C,&start,48);
        NativeWeaponRender::Publish(r);assert(NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),reinterpret_cast<std::uintptr_t>(instance)));
        std::memcpy(&moved,ctx+0x2C,48);assert(std::fabs(moved.position[0]-root.position[0])<.002f&&std::fabs(moved.position[1])<.002f);
        r={};r.active=true;r.tick=GetTickCount();r.ground=100;r.slide=4;
        NativeWeaponRender::Publish(r);assert(!NativeWeaponRender::renderTick.load());
        assert(!NativeWeaponRender::Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(ctx),reinterpret_cast<std::uintptr_t>(instance)));
        NativeWeaponRender::Publish({});
        // Native feed geometry is offset from the mesh pivot. At a fully
        // seated tip the clone root coincides with the original weapon root.
        NativeMagazine::Model clip{};clip.weaponPart=true;clip.center[0]=9;clip.center[1]=-4;clip.feedOffset[1]=11;
        Pose tip{};tip.position={0,.11f,0};tip.forward={0,1,0};tip.up={0,0,1};
        const auto centered=MagazinePose(tip,&clip);assert(std::fabs(centered.position[1])<.001f);
        NativeMagazine::Model full{};full.weaponPart=full.fullEffect=true;full.center[2]=8.7088f;full.feedOffset[1]=6.29f;
        auto fullFeed=tip;fullFeed.position={0,.0629f,0};const auto fullHeld=MagazinePose(fullFeed,&full);
        assert(std::fabs(fullHeld.position[1])<.001f);
        ReloadGame::Transform weaponBasis{};weaponBasis.valid=true;
        weaponBasis.basis[2]=weaponBasis.basis[4]=weaponBasis.basis[6]=1;
        const auto straight=ReceiverMagazinePose(fullFeed,&full,&weaponBasis);
        assert(straight.basis[2]==1&&straight.basis[6]==1&&std::fabs(straight.position[1])<.001f);
        full.receiverQuarterTurn=true;
        const auto turned=ReceiverMagazinePose(fullFeed,&full,&weaponBasis);
        const auto wristLocal=ReloadGrip::RelativeTo(turned,weaponBasis);
        const auto wrist=ReloadGrip::InFrame(turned,wristLocal);
        assert(!std::memcmp(wrist.basis,weaponBasis.basis,36));
        assert(turned.basis[0]==1&&turned.basis[8]==-1&&std::fabs(turned.position[1])<.001f);
        for(float length:{6.3f,11.5f}){clip.feedOffset[0]=.31f;clip.feedOffset[1]=length;clip.feedOffset[2]=-.27f;
            Pose hand{};hand.position={-103,1.5f,4};hand.forward={0,.8f,.6f};hand.up={1,0,0};
            const auto offset=MagazineTipOffset(clip);Pose feed=hand;feed.position=Local(offset,hand);
            const auto held=HandMagazinePose(feed,&clip);
            assert(std::fabs(held.position[0]-hand.position.x*100)<.002f&&std::fabs(held.position[1]-150)<.002f&&std::fabs(held.position[2]-400)<.002f);
            Pose gun{{-103,1.5f,4},{.6f,0,.8f},{0,1,0}};float gunBasis[9]{};
            Store(gunBasis,gun.forward);Store(gunBasis+3,gun.up);Store(gunBasis+6,Cross(gun.up,gun.forward));
            float fullFeed[3]{},worldFeed[3]{},worldCenter[3]{};
            for(unsigned a=0;a<3;++a)fullFeed[a]=clip.center[a]+clip.feedOffset[a];
            WeaponParts::Vector(fullFeed,gunBasis,worldFeed);Pose socket=gun;
            socket.forward=gun.up;socket.up=gun.forward;
            socket.position={gun.position.x+worldFeed[0]/100,gun.position.y+worldFeed[1]/100,gun.position.z+worldFeed[2]/100};
            const auto seated=MagazinePose(socket,&clip);WeaponParts::Vector(clip.center,seated.basis,worldCenter);
            assert(std::fabs(seated.position[0]-worldCenter[0]-gun.position.x*100)<.002f&&std::fabs(seated.position[2]-worldCenter[2]-400)<.002f);
        }
        clip.pairedMagazine=true;clip.feedOffset[0]=0;clip.feedOffset[1]=9;clip.feedOffset[2]=-1.8f;
        clip.alternateFeedOffset[0]=0;clip.alternateFeedOffset[1]=9;clip.alternateFeedOffset[2]=1.8f;
        Pose palm{{1,1.4f,2},{0,.8f,.6f},{1,0,0}},feed=palm;
        feed.position=Local(MagazineTipOffset(clip),palm);const auto held=HandMagazinePose(feed,&clip);
        const auto alternate=Local(MagazineTipOffset(clip,false,true),palm);float actual[3]{};
        WeaponParts::Vector(clip.alternateFeedOffset,held.basis,actual);
        for(unsigned a=0;a<3;++a)assert(std::fabs(actual[a]+held.position[a]-(&alternate.x)[a]*unitsPerMeter)<.002f);
        const auto side1=MagazineSide(clip,1);const auto seated0=MagazinePose(tip,&clip),seated1=MagazinePose(tip,&side1);
        float zero[3]{},one[3]{};WeaponParts::Vector(clip.feedOffset,seated0.basis,zero);WeaponParts::Vector(side1.feedOffset,seated1.basis,one);
        for(unsigned a=0;a<3;++a)assert(std::fabs(zero[a]+seated0.position[a]-one[a]-seated1.position[a])<.002f);
    }
    {
        ReloadVisual::VisualState visual{};ReloadLogic::Output ammo{};ReloadLogic::Input input{};
        ammo.valid=true;ammo.paused=false;ammo.magRounds=4;ammo.magCapacity=8;ammo.chamberRounds=1;ammo.reserve=16;
        input.magWell.forward={0,1,0};input.magWell.up={0,0,1};
        AmmoHints(visual,ammo,input);assert(std::wcsstr(visual.ammoLabels[0].text,L"MAG 4/8 | CHAMBER 1"));
        assert(std::wcsstr(visual.ammoLabels[1].text,L"WEAPON 5 | RESERVE 16 | TOTAL 21"));
        assert(visual.ammoLabels[0].center[0]<-20); // Outside the weapon silhouette.
        testAmmoLabels=false;visual={};AmmoHints(visual,ammo,input);assert(!visual.ammoLabels[0].text[0]);testAmmoLabels=true;
        PhysicalMagazines::Entry e{};e.capacity=14;e.rounds=14;e.replacement=true;ReloadGame::Transform p{};p.valid=true;
        MagazineAmmoLabel(visual.ammoLabels[2],e,p);assert(!std::wcscmp(visual.ammoLabels[2].text,L"NEW 14/14"));
        e.replacement=false;e.rounds=0;MagazineAmmoLabel(visual.ammoLabels[2],e,p);assert(!std::wcscmp(visual.ammoLabels[2].text,L"REMOVED 0/14"));
    }
    {
        std::int16_t click[ReloadAudio::Count]{};ReloadAudio::Generate(click);unsigned audible=0;long long start=0,end=0;
        for(unsigned i=0;i<ReloadAudio::Count;++i){if(std::abs(int(click[i]))>200)++audible;
            if(i<200)start+=std::abs(int(click[i]));if(i>ReloadAudio::Count-200)end+=std::abs(int(click[i]));}
        assert(audible>100&&start>end*10); // Mechanical attack followed by a decaying tail.
        ReloadAudio::volume=0;assert(!ReloadAudio::PlayInsert());
    }
    {
        Pose palm{{0,1,0},{0,1,0},{0,0,1}};
        NativeMagazine::Model clip{};clip.gripNormal[0]=1;clip.halfExtents[0]=1.4f;clip.feedOffset[1]=6.3f;
        auto wrist=ReloadGame::Transform{};
        wrist.valid=true;wrist.basis[2]=wrist.basis[4]=wrist.basis[6]=1;
        const auto anchor=ReloadGrip::MagazinePalmCenter(wrist,100);
        assert(std::fabs(anchor.x-7.5f)<.001f);
        const Vec3 forearm{.342020f,0,.939693f};
        ReloadGrip::RelaxMagazineWrist(wrist,forearm,100);
        const auto fixed=ReloadGrip::MagazinePalmCenter(wrist,100);
        const Vec3 fingers{wrist.basis[6],wrist.basis[7],wrist.basis[8]},normal{wrist.basis[0],wrist.basis[1],wrist.basis[2]};
        assert(std::fabs(std::atan2(ReloadGrip::Dot(forearm,normal),ReloadGrip::Dot(forearm,fingers))-.872665f)<.001f);
        assert(std::hypot(fixed.x-anchor.x,fixed.z-anchor.z)<.001f);
        const auto small=MagazinePalmContact(palm,clip);clip.halfExtents[0]=2.8f;clip.feedOffset[1]=11.5f;
        assert(std::fabs(small.position.x-(ReloadGrip::DefaultMagazinePalm.x-.04f))<.001f);
        const auto large=MagazinePalmContact(palm,clip);
        assert(std::fabs(small.position.z-.016f)<.001f&&large.position.z>small.position.z&&large.position.y<small.position.y);
        palm.up.z=-1;palm.forward.y=-1;
        const auto mirrored=MagazinePalmContact(palm,clip);
        assert(std::fabs(mirrored.position.z+large.position.z)<.001f&&std::fabs(mirrored.position.y+large.position.y-2)<.001f);
        for(float sign:{-1.f,1.f}){
            const auto face=ReloadGrip::ContactFace({1,0,0},{0,1,0},2,4,{10,8,10},{0,0,sign},12,.5f);
            assert(face.outward.z==sign&&face.point.z==sign*4.5f);
            assert(face.point.y==0&&std::fabs(face.point.x-.7f)<.001f);
        }
    }
    {
        ReloadLogic::Config c;c.magazineGripOffset={0,.035f,.025f};c.magazineGripPitchDegrees=-12;c.magazineGripRollDegrees=25;
        for(float length:{6.3f,11.5f}){
            Pose wrist{{-103,1.5f,4},{0,1,0},{0,0,1}};
            const auto palm=ReloadGrip::Magazine(wrist,c);
            NativeMagazine::Model clip{};clip.weaponPart=clip.fullEffect=true;clip.feedOffset[1]=length;
            auto tip=palm;tip.position=Local(MagazineTipOffset(clip),palm);auto pose=HandMagazinePose(tip,&clip);
            assert(std::fabs(pose.position[0]-palm.position.x*100)<.001f&&std::fabs(pose.position[1]-palm.position.y*100)<.001f&&std::fabs(pose.position[2]-palm.position.z*100)<.001f);
            assert(std::fabs(ReloadGrip::Dot(palm.up,palm.forward))<.0001f);
        }
        // Both native hand rigs point fingers +X and palm +Z, with mirrored
        // thumbs. Follow the solved wrist rather than an unclamped controller.
        const float basis[]{1,0,0,0,1,0,0,0,-1},position[]{-103,1.5f,4};
        for(unsigned side=0;side<2;++side){const auto palm=ReloadGrip::Palm(basis,position,side);
            assert(std::fabs(palm.position.x+102.982f)<.0001f&&std::fabs(palm.position.z-3.96f)<.0001f);
            assert(palm.forward.y==(side?1.f:-1.f)&&palm.up.x==1);}
        Pose well{{0,0,0},{0,1,0},{0,0,1}},tip=well;tip.up={0,0,-1};tip.position={.04f,-.01f,0};
        const auto guided=ReloadGrip::Guide(tip,well,.12f,75);
        assert(guided.position.x<tip.position.x&&guided.position.x>0);
        assert(std::fabs(ReloadGrip::Dot(guided.up,guided.forward))<.0001f&&ReloadGrip::Dot(guided.up,guided.up)>.999f);
        tip.position={0,-.01f,0};auto aligned=ReloadGrip::Guide(tip,well,.12f,75);
        assert(aligned.up.z==-1&&aligned.position.y==tip.position.y);
        tip.forward={0,-1,0};aligned=ReloadGrip::Guide(tip,well,.12f,75);assert(aligned.forward.y==-1); // No help for upside-down insertion.
        ReloadAudio::ManualSlide sound;
        assert(!sound.Tick(1,1,true,false,0));assert(!sound.Tick(1,1,true,true,0));
        assert(sound.Tick(1,1,true,true,.3f)==1);assert(!sound.Tick(1,1,true,true,1));
        assert(!sound.Tick(1,1,true,true,.7f));assert(sound.Tick(1,1,true,true,.05f)==2);assert(!sound.Tick(1,1,true,false,0));
        sound.Tick(1,1,true,true,.4f);assert(!sound.Tick(1,1,false,false,0));assert(!sound.Tick(1,1,true,false,0));
        sound.Tick(1,1,true,true,.4f);assert(!sound.Tick(2,1,true,false,0)); // Weapon switch cannot sound a slide return.
        assert(!sound.Tick(2,1,true,false,0));sound.Tick(2,1,true,true,.3f);assert(sound.Tick(2,1,true,false,0)==2);
        sound.Tick(2,1,true,true,1);
        for(unsigned n=0;n<12;++n){assert(!sound.Tick(2,1,false,true,1));assert(!sound.Tick(2,1,true,true,1));assert(!sound.Tick(2,1,true,true,1));}
        assert(sound.Tick(2,1,true,false,0)==2); // An open air rifle cannot click again after every tracking gap.
        std::int16_t back[ReloadAudio::Count]{},front[ReloadAudio::Count]{};
        ReloadAudio::GenerateSlide(back,false);ReloadAudio::GenerateSlide(front,true);
        assert(std::memcmp(back,front,sizeof(back))!=0);ReloadAudio::slideVolume=0;
        assert(!ReloadAudio::Play(ReloadAudio::Effect::SlideBack)&&!ReloadAudio::Play(ReloadAudio::Effect::SlideForward));
    }
    nativeWeaponParts=false;
    nativeLongGunReload=false; // Explicit physical/manual profile regression mode.
    const auto unavailableVisual=Visual({},ReloadLogic::Input{},GetTickCount());
    assert(!unavailableVisual.enabled&&!unavailableVisual.magazineWell.visible&&!unavailableVisual.magazine.visible);
    readReference=TestReference;
    wchar_t name[96];assert(HandsInputIPC::MappingName(GetCurrentProcessId(),name,96));
    HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(HandsInputIPC::SharedInput),name);
    assert(mapping&&GetLastError()!=ERROR_ALREADY_EXISTS);
    auto* shared=static_cast<HandsInputIPC::SharedInput*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(HandsInputIPC::SharedInput)));
    assert(shared);HandsInputIPC::Initialize(*shared,GetCurrentProcessId(),GetTickCount());
    ReloadGame::Context context{};context.generation=1;context.weaponId=42;context.player=100;context.weapon=200;
    context.count=8;context.reserve=30;context.capacity=8;context.chamber=true;context.gameplay=context.supported=true;
    context.weaponType=2;context.availability=ReloadGame::Availability::Ready;
    for(auto* transform:{&context.bodyWorld,&context.headWorld,&context.weaponWorld,&context.wristWorld[0],&context.wristWorld[1]}){
        transform->valid=true;transform->basis[2]=transform->basis[4]=transform->basis[6]=1;
    }
    context.headWorld.position[1]=170;
    context.wristWorld[0].valid=false; // Physical poses must not depend on animation wrists.
    context.weaponWorld.position[0]=20;context.weaponWorld.position[1]=150;context.weaponWorld.position[2]=40;
    Hands::TrackingFrame tracking{};tracking.present=tracking.mounted=true;
    tracking.head.rotation[0]=tracking.head.rotation[4]=tracking.head.rotation[8]=1;
    for(auto& hand:tracking.hands)hand.pose.rotation[0]=hand.pose.rotation[4]=hand.pose.rotation[8]=1;
    {
        // Point at a distant magazine using -Z, without rotating the +Y
        // insertion axis or breaking physical seating. Both hands map alike.
        const int originalHand=context.weaponHand;const int originalAxis=magazineAxis;
        magazineAxis=1;
        for(int hand=0;hand<2;++hand){
            context.weaponHand=1-hand;Pose mapped{};Vec3 ray{};
            assert(PhysicalPose(tracking,context,mapped,nullptr,&ray));
            assert(mapped.forward.y>.999f&&std::fabs(mapped.forward.z)<.001f);
            assert(ray.z>.999f&&std::fabs(ray.y)<.001f);
            const Vec3 target{mapped.position.x,mapped.position.y,mapped.position.z+1.1f};
            assert(InteractionFocus::Score(mapped.position,ray,target,1.25f)>=0);
            assert(InteractionFocus::Score(mapped.position,mapped.forward,target,1.25f)<0);
        }
        context.weaponHand=originalHand;magazineAxis=originalAxis;
        Pose mapped{};Vec3 stale{0,0,1};referenceReady=false;
        assert(!PhysicalPose(tracking,context,mapped,nullptr,&stale)&&stale.z==0);
        referenceReady=true;
    }
    bool publishGameplay=true;
    auto tick=[&](bool apply=true){
        const DWORD now=GetTickCount();tracking.tick=now;tracking.head.tick=now;
        tracking.head.positionValid=tracking.head.orientationValid=true;
        for(auto& hand:tracking.hands){hand.pose.tick=now;hand.pose.positionValid=hand.pose.orientationValid=hand.inputValid=true;}
        HandsInputIPC::PublishFrame(*shared,tracking,{true,true,publishGameplay},now);
        ReloadLogic::AmmoCommand command{};const bool managed=OnFrame(context,command,nullptr);
        if(command.valid){
            assert(command.expectedCount==context.count&&command.expectedReserve==context.reserve&&command.expectedChamber==context.chamber);
            assert(context.count+context.reserve==command.count+command.reserve);
            if(apply){context.count=command.count;context.reserve=command.reserve;context.chamber=command.chamber;}
            OnCommit(command.id,apply,nullptr);
        }
        return managed;
    };
    assert(tick());tick();
    assert(ReloadGame::visible);
    tracking.hands[1].buttons=1;tick();assert(context.count==1&&context.reserve==37&&context.chamber);
    assert(!ReloadGame::visible);
    logicConfig.testButtonInsert=true; // The empty well must not claim a hand.
    tracking.hands[1].buttons=0;tick();
    InteractionBridge::State ownership{};assert(BloodMoneyReload_GetInteractionState(&ownership));
    assert(!session.logic.magInserted&&!session.logic.holdingMagazine&&ownership.ownedMask==0);
    logicConfig.testButtonInsert=false;
    assert(session.visual.detached[0].visible&&session.visual.detached[0].loaded&&nextFalling==1);
    const float ejectedHeight=session.visual.detached[0].center[1];
    ReloadVisual::VisualState later{};FallingVisual(later,falling[0].born+100);
    assert(later.detached[0].visible&&later.detached[0].center[1]<ejectedHeight);
    later={};FallingVisual(later,falling[0].born+2600);assert(!later.detached[0].visible);
    tracking.hands[1].buttons=0;tick();
    assert(nextFalling==1&&session.visual.pouchMagazine.visible);
    tracking.hands[0].pose.position[0]=-.23f;tracking.hands[0].pose.position[1]=-.32f;tracking.hands[0].pose.position[2]=-.08f;
    tracking.hands[0].grip=.8f;tick();assert(session.logic.holdingMagazine&&session.logic.heldMagRounds==8&&context.reserve==37);
    assert(session.visual.magazine.visible&&!session.visual.pouchMagazine.visible);
    // Real Touch up-axis -> magazine axis; the tip moves 4 cm up the well.
    tracking.hands[0].pose.position[0]=.20f;tracking.hands[0].pose.position[1]=-.33f;tracking.hands[0].pose.position[2]=-.38f;tick();
    tracking.hands[0].pose.position[1]=-.29f;tick();tracking.hands[0].grip=0;tick();
    assert(context.count==9&&context.reserve==29&&context.chamber);tick();assert(session.logic.magInserted);
    assert(std::fabs(session.visual.magazine.halfExtents[0]-4.5f)<0.0001f);
    // Preserve confirmed visuals after a failed native commit.
    const auto beforeRejected=nextFalling;
    tracking.hands[1].buttons=1;tick(false);assert(context.count==9&&context.reserve==29&&!session.visual.enabled);
    assert(nextFalling==beforeRejected); // Rejected native ejection never spawns a ghost magazine.
    tracking.hands[1].buttons=0;tick();
    // Tracking pause/rearm with a 0.60 grip is not a neutral release.
    shared->sample.gates=0;ReloadLogic::AmmoCommand ignored{};OnFrame(context,ignored,nullptr);assert(session.logic.paused);
    tracking.hands[0].grip=.6f;tick();assert(neutralRequired&&session.logic.paused);
    tracking.hands[0].grip=0;tick();assert(!neutralRequired);tick();
    referenceReady=false;tick();assert(session.logic.paused);
    referenceReady=true;tick();tick();assert(!session.logic.paused);
    // A callback gap receives a paused tick and discards queued debug gestures.
    debugMode=true;Queue(ReloadLogic::DebugAction::Eject);lastCallbackTime=GetTickCount64()-151;
    tick();assert(session.logic.paused&&context.count==9&&queueRead==queueWrite);
    tick();assert(context.count==9);
    // Explicit offline actions work without a Touch frame, keeping ammo exact.
    publishGameplay=false;
    Queue(ReloadLogic::DebugAction::Eject);tick();tick();assert(context.count==1&&context.reserve==37);
    context.count=0;context.chamber=false;tick(); // Consume the last chambered shot.
    Queue(ReloadLogic::DebugAction::TakeMagazine);tick();
    Queue(ReloadLogic::DebugAction::InsertMagazine);tick();tick();assert(context.count==8&&context.reserve==29&&!context.chamber);
    Queue(ReloadLogic::DebugAction::PullSlide);tick();assert(!context.chamber);
    Queue(ReloadLogic::DebugAction::ReleaseSlide);tick();assert(context.chamber&&context.count==8&&context.reserve==29);
    // Full physical empty reload and slide pull, independent of native wrist animation.
    debugMode=false;publishGameplay=true;tick();tick();
    context.count=0;context.chamber=false;tick();
    tracking.hands[1].buttons=1;tick();tracking.hands[1].buttons=0;tick();
    assert(!session.logic.magInserted&&context.reserve==29);
    tracking.hands[0].pose.position[0]=-.23f;tracking.hands[0].pose.position[1]=-.32f;tracking.hands[0].pose.position[2]=-.08f;
    tracking.hands[0].grip=.8f;tick();assert(session.logic.holdingMagazine);
    tracking.hands[0].pose.position[0]=.20f;tracking.hands[0].pose.position[1]=-.33f;tracking.hands[0].pose.position[2]=-.38f;tick();
    tracking.hands[0].pose.position[1]=-.29f;tick();tracking.hands[0].grip=0;tick();tick();
    assert(context.count==8&&context.reserve==21&&!context.chamber);
    tracking.hands[0].pose.position[1]=-.165f;tracking.hands[0].pose.position[2]=-.42f;
    tracking.hands[0].grip=.8f;tick();assert(session.logic.state==ReloadLogic::State::HoldingSlide&&!session.logic.slidePulled);
    tracking.hands[0].pose.position[2]=-.34f;tick();assert(session.logic.slidePulled&&!context.chamber);
    tracking.hands[0].grip=0;tick();assert(context.chamber&&context.count==8&&context.reserve==21);
    context.weaponId=99;context.weapon=201;++context.generation;context.count=8;context.chamber=false;
    tracking.hands[0].grip=0;tracking.hands[1].buttons=0;
    assert(!tick());assert(acquiredWeapon!=99); // Pickup retains native first-round chambering.
    context.chamber=true;assert(tick());assert(acquiredWeapon==99);
    debugMode=true;publishGameplay=false;tracking.hands[0].grip=0;tracking.hands[1].buttons=0;
    context.weaponType=17;context.operation=2;context.count=2;context.capacity=6;context.reserve=5;context.chamber=true;++context.generation;
    tick();Queue(ReloadLogic::DebugAction::Eject);tick();tick();
    assert(session.logic.actionOpen&&context.count==2&&context.reserve==5&&!context.chamber&&ReloadGame::visible);
    Queue(ReloadLogic::DebugAction::TakeMagazine);tick();assert(session.logic.heldMagRounds==1);
    Queue(ReloadLogic::DebugAction::InsertMagazine);tick();tick();assert(context.count==3&&context.reserve==4&&!context.chamber);
    Queue(ReloadLogic::DebugAction::Eject);tick();tick();assert(context.chamber&&!session.logic.actionOpen);
    debugMode=false;publishGameplay=true;
    const auto savedBeltSupply=baseLogicConfig.beltAmmoSupply;
    baseLogicConfig.beltAmmoSupply=true;
    tracking.head.position[1]=1.7f;
    for(int hand:{0,1}){
        context.weaponHand=hand;context.count=2;context.reserve=5;context.chamber=true;++context.generation;
        tick();tick();
        auto& loadingHand=tracking.hands[1-hand];
        loadingHand.pose.position[0]=hand?-.30f:.30f;
        loadingHand.pose.position[1]=.82f;loadingHand.pose.position[2]=.03f;
        loadingHand.grip=.8f;tick();assert(!session.logic.holdingMagazine);
        loadingHand.grip=0;tick();
        tracking.hands[hand].buttons=ReloadButton::Mask(hand);tick();
        tracking.hands[hand].buttons=0;tick();
        assert(session.logic.actionOpen&&session.logic.canTakeAmmo);
        loadingHand.grip=.8f;tick();assert(session.logic.holdingMagazine);
        loadingHand.grip=0;tick();assert(!session.logic.holdingMagazine);
    }
    tracking.head.position[1]=0;context.weaponHand=1;
    baseLogicConfig.beltAmmoSupply=savedBeltSupply;
    debugMode=true;publishGameplay=false;
    context.weaponType=26;context.operation=1;context.count=0;context.capacity=5;context.reserve=3;context.chamber=false;++context.generation;
    tick();Queue(ReloadLogic::DebugAction::Eject);tick();tick();assert(session.logic.actionOpen&&session.logic.shellLoading);
    Queue(ReloadLogic::DebugAction::TakeMagazine);tick();Queue(ReloadLogic::DebugAction::InsertMagazine);tick();tick();
    assert(context.count==1&&context.reserve==2&&!context.chamber&&ReloadGame::visible);
    Queue(ReloadLogic::DebugAction::TakeMagazine);tick();Queue(ReloadLogic::DebugAction::InsertMagazine);tick();tick();
    assert(context.count==2&&context.reserve==1&&!context.chamber);
    Queue(ReloadLogic::DebugAction::Eject);tick();tick();assert(context.chamber&&!session.logic.actionOpen);
    --context.count;context.chamber=false;tick();tick();assert(session.logic.fireAllowed&&context.chamber&&!session.logic.canCycle&&context.count==1&&context.reserve==1);
    // Use the owning controller button in the production adapter, in either hand.
    // Holding the button remains one opening gesture, and no foregrip zone is borrowed.
    debugMode=false;publishGameplay=true;
    for(int type:{26,7})for(int hand:{0,1}){
        context.weaponType=type;context.weaponHand=hand;context.count=2;context.reserve=3;context.chamber=true;++context.generation;
        for(auto& tracked:tracking.hands){tracked.grip=0;tracked.buttons=0;}tick();tick();
        tracking.hands[1-hand].buttons=ReloadButton::Mask(1-hand);tick();assert(!session.logic.actionOpen);
        tracking.hands[1-hand].buttons=0;tick();
        tracking.hands[hand].buttons=ReloadButton::Mask(hand);tick();assert(session.logic.actionOpen&&!context.chamber&&!session.mechanismEligible);
        tick();assert(session.logic.actionOpen);tracking.hands[hand].buttons=0;tick();assert(session.logic.actionOpen);
        tracking.hands[1-hand].grip=.8f;tick();
        tracking.hands[hand].buttons=ReloadButton::Mask(hand);tick();assert(!session.logic.actionOpen&&context.chamber);
        tracking.hands[hand].buttons=0;tick();--context.count;context.chamber=false;tick();tick();
        assert(context.count==1&&context.reserve==3&&context.chamber&&session.logic.fireAllowed&&session.logic.state!=ReloadLogic::State::HoldingSlide);
    }
    baseLogicConfig.reloadSlidePriority=true;
    for(int type:{4,28,29,30,31})for(int hand:{0,1}){
        context.weaponType=type;context.weaponHand=hand;context.weaponRef=42;
        context.operation=type==30?2:1;context.count=1;context.chamber=true;++context.generation;
        for(auto& tracked:tracking.hands){tracked.grip=0;tracked.buttons=0;}
        tick();tick();
        assert(session.logic.armed&&!session.mechanismEligible&&!BloodMoneyReload_BlockForegrip(100,42));
        context.count=0;context.chamber=false;tick();
        assert(session.mechanismEligible&&BloodMoneyReload_BlockForegrip(100,42));
        assert(!BloodMoneyReload_BlockForegrip(101,42)&&!BloodMoneyReload_BlockForegrip(100,43));
        context.count=1;context.chamber=true;tick();
        assert(!session.mechanismEligible&&!BloodMoneyReload_BlockForegrip(100,42));
    }
    debugMode=true;publishGameplay=false;context.weaponHand=1;
    // Loaded manual guns can be acquired after a weapon switch without the
    // vanilla engine chambering them first and bypassing the physical cycle.
    context.weaponType=31;context.operation=1;context.chamber=false;++context.generation;tick();assert(session.logic.valid&&!session.logic.fireAllowed);
    Queue(ReloadLogic::DebugAction::Eject);context.weaponType=2;context.operation=2;context.chamber=true;++context.generation;
    tick();assert(session.logic.magInserted&&context.count==1); // Old weapon's queued action was discarded.
    nativeLongGunReload=true;context.weaponType=6;++context.generation;
    assert(!tick()&&!session.logic.valid&&session.native.weaponType==6); // Default rifles never retain the physical reload claim.
    nativeAutomaticMagazines=true;nativeMagazines=true;context.weaponType=33;++context.generation;
    assert(!tick()&&!session.logic.valid&&!nativeReady); // Invalid native mesh must keep the safe per-model fallback.
    nativeMagazines=false;nativeLongGunReload=false;debugMode=true;
    for(int type:{32,33,34,35,36}){
        context.weaponType=type;context.operation=4;context.capacity=30;context.count=0;context.reserve=60;context.chamber=false;++context.generation;
        tick();Queue(ReloadLogic::DebugAction::Eject);tick();tick();
        Queue(ReloadLogic::DebugAction::TakeMagazine);tick();Queue(ReloadLogic::DebugAction::InsertMagazine);tick();tick();
        assert(context.count==30&&context.reserve==30&&!context.chamber);
        Queue(ReloadLogic::DebugAction::PullSlide);tick();Queue(ReloadLogic::DebugAction::ReleaseSlide);tick();
        assert(context.chamber&&context.count==30&&context.reserve==30);
    }
    // The game-thread dual request supplies the owning hand and receiver.
    // Neither a free hand nor a fresh interaction pose is needed for ejection.
    debugMode=false;publishGameplay=false;context.weaponType=2;context.operation=2;
    context.capacity=8;context.dualMagazineEject=true;
    for(int hand:{0,1}){
        context.weaponHand=hand;context.weaponId=400+hand;++context.generation;
        context.count=8;context.reserve=24;context.chamber=true;
        assert(tick()&&context.count==1&&context.reserve==31&&context.chamber);
        assert(!session.logic.magInserted&&!session.logic.holdingMagazine&&!ReloadGame::visible);
    }
    context.dualMagazineEject=false;publishGameplay=true;
    // World debris is independent of supported weapon/tracking/reload ownership.
    nativeMagazines=true;SceneAmmoBridge::Frame scene;scene.gameplay=scene.head.valid=true;scene.head.position[1]=1.7f;
    ReloadGame::Context empty;empty.player=100;empty.gameplay=true;empty.weapon=0;empty.weaponType=6;empty.supported=false;
    spentCasings.Clear();looseRounds.Clear();roundVisibility={};
    ReloadGame::Transform port{};port.valid=true;
    Store(port.position,{1,1,2},unitsPerMeter);
    Store(port.basis,{1,0,0});
    Store(port.basis+3,{0,1,0});
    Store(port.basis+6,{0,0,-1});
    EjectCasings(empty,port,1,100);
    ReloadVisual::VisualState debris;WorldRoundVisual(debris,empty,scene,true,100,TestWorldRay);assert(debris.enabled&&debris.looseCasings[0].visible);
    assert(ReloadGrip::Dot(Axis(debris.looseCasings[0].basis,0),Axis(port.basis,0))>.999f);
    const auto velocity=spentCasings.entries[0].velocity;
    const float outward=ReloadGrip::Dot(velocity,Axis(port.basis,2));
    assert(outward>1.34f&&ReloadGrip::Dot(velocity,Axis(port.basis,0))<-.90f);
    casingWall=true;debris={};WorldRoundVisual(debris,empty,scene,true,160,TestWorldRay);assert(!debris.looseCasings[0].visible&&spentCasings.serial==1);
    casingWall=false;empty.weapon=777;debris={};WorldRoundVisual(debris,empty,scene,true,220,TestWorldRay);assert(debris.looseCasings[0].visible&&spentCasings.serial==1);
    empty.gameplay=false;debris={};WorldRoundVisual(debris,empty,scene,true,280,TestWorldRay);assert(!debris.enabled);
    enabled=false;assert(!tick());
    UnmapViewOfFile(shared);CloseHandle(mapping);
    if(inputShared)UnmapViewOfFile(inputShared);if(inputMapping)CloseHandle(inputMapping);
    std::puts("Reload runtime IPC/physical Touch pose/button integration passed: tactical/empty reload, real slide motion, ammo, rejected visuals, camera-reference recovery, fresh-neutral, callback gap and offline gestures.");
    return 0;
}
