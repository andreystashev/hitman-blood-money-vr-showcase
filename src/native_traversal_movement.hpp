#pragma once
#include "game_address.hpp"
#include "gameplay_camera.hpp"
#include <cstdint>
#include <cstring>

// A locked console/observer camera is shared by clothes changes, switches,
// key cards and traversal. Only an owned ZPlayer traversal movement may arm
// the exit-neutral gate; camera ownership alone cannot establish that intent.
namespace NativeTraversalMovement {
// ZPlayer::ZHM3MOVEMENTS. Keep the native movement identity shared by camera,
// controls and the exit policy; a locked camera is not a movement type.
enum class Kind : unsigned {
    None=0,Ledge=10,WallHug=11,ClimbOnto=12,Obstacle=13,Window=14,
    PullUp=15,Ladder=17,Pipe=18,Balcony=23,
    Hatch=32,RailDisposal=33,PickLock=34,ChangeClothes=35,Fence=36,UseKeyCard=37,ElectricalPanel=38,RifleCase=39 // Render classifications.
};
enum class CameraAction {None,Hatch,ElevatorStrangle,RailDisposal,Balcony};
inline Kind PersonalPose(GameplayCamera::PersonalAction action){
    using Action=GameplayCamera::PersonalAction;
    switch(action){
    case Action::PickLock:return Kind::PickLock;
    case Action::ChangeClothes:return Kind::ChangeClothes;
    case Action::UseKeyCard:return Kind::UseKeyCard;
    case Action::ElectricalPanel:return Kind::ElectricalPanel;
    default:return Kind::None;
    }
}
template<class Reader> CameraAction ClassifyCameraAction(std::uintptr_t exe,std::uintptr_t player,
        std::uintptr_t action,std::uint32_t id,Reader read){
    std::uintptr_t expected=0;CameraAction kind=CameraAction::None;
    switch(id){
    // 602B1D constructs ClimbHatch, 5F6045 constructs StartStrangleInElev.
    case 0x10000014u:expected=GameAddress::At(exe,0x392604);kind=CameraAction::Hatch;break;
    case 0x10000032u:expected=GameAddress::At(exe,0x392E9C);kind=CameraAction::ElevatorStrangle;break;
    case 0x10000009u:expected=GameAddress::At(exe,0x3922DC);kind=CameraAction::RailDisposal;break;
    case 0x1000001Bu:expected=GameAddress::At(exe,0x39275C);kind=CameraAction::Balcony;break;
    default:return CameraAction::None;
    }
    std::uintptr_t table=0,owner=0;
    if(!expected||!read(action,table)||table!=expected||!read(action+0x0C,owner)||owner!=player)return CameraAction::None;
    if(kind==CameraAction::RailDisposal){
        // DropDeadBody +1C selects its destination. Slot 4 uses the
        // player's rail (+138C); containers retain their established view.
        unsigned destination=0;
        if(!read(action+0x1C,destination)||destination!=4)return CameraAction::None;
    }
    return kind;
}
template<class Reader> CameraAction ReadCameraAction(std::uintptr_t exe,std::uintptr_t player,Reader read,
        std::uintptr_t* ownedAction=nullptr){
    if(ownedAction)*ownedAction=0;
    std::uintptr_t manager=0,action=0;std::uint32_t id=0;
    if(!player||!read(player+0x17C,manager)||!manager||!read(manager+4,action)||!action||!read(action+4,id))return CameraAction::None;
    const auto kind=ClassifyCameraAction(exe,player,action,id,read);
    if(ownedAction&&kind!=CameraAction::None)*ownedAction=action;
    return kind;
}
template<class Reader> bool VerifiedHatchClipLayout(std::uintptr_t exe,Reader read){
    // Verify the native setup threshold, route flag and completed marker.
    constexpr unsigned char setup[]{0x8A,0x46,0x28,0x3C,0x02,0x7E,0x5A,0x3C,0xFF,0x74,0x56,0x8A,0x46,0x29,0x84,0xC0};
    constexpr unsigned char completed[]{0xC6,0x46,0x28,0xFF};
    unsigned char actualSetup[sizeof(setup)]{},actualCompleted[sizeof(completed)]{};
    return read(GameAddress::At(exe,0x20A732),actualSetup)&&!std::memcmp(actualSetup,setup,sizeof(setup))&&
        read(GameAddress::At(exe,0x20A78E),actualCompleted)&&!std::memcmp(actualCompleted,completed,sizeof(completed));
}
template<class Reader> bool HatchClipActive(std::uintptr_t action,Reader read){
    unsigned char phase[2]{};
    if(!action||!read(action+0x28,phase))return false;
    // The cabin route starts its clip elsewhere. Its counter continues
    // incrementing after setup and stops at FF.
    return (phase[1]==0&&phase[0]==0xFF)||(phase[1]==1&&phase[0]>2);
}
template<class Reader> bool ContainerDisposal(std::uintptr_t exe,std::uintptr_t player,std::uintptr_t action,
                                             std::uint32_t id,Reader read){
    if(!player||!action||id!=0x10000009u)return false;
    const auto expected=GameAddress::At(exe,0x3922DC);
    std::uintptr_t table=0,owner=0;unsigned destination=0;
    return expected&&read(action,table)&&table==expected&&read(action+0x0C,owner)&&owner==player&&
        read(action+0x1C,destination)&&(destination==2||destination==3||destination==6);
}
inline Kind ActionPose(CameraAction action){
    if(action==CameraAction::Hatch)return Kind::Hatch;
    if(action==CameraAction::RailDisposal)return Kind::RailDisposal;
    if(action==CameraAction::Balcony)return Kind::Balcony;
    return Kind::None;
}
inline bool ActionPose(Kind kind){return kind==Kind::Hatch||kind==Kind::RailDisposal;}
inline bool Lateral(Kind kind){return kind==Kind::Ledge||kind==Kind::WallHug;}
inline bool Continuous(Kind kind){return Lateral(kind)||kind==Kind::Ladder||kind==Kind::Pipe||kind==Kind::Fence;}
inline Kind Control(Kind actual,Kind rendered,bool ordinary){
    // A renderer can retain its exit blend after native walking has resumed.
    // Only an intermediate camera handoff may borrow that movement identity.
    if(actual!=Kind::None)return actual;
    return !ordinary&&Continuous(rendered)?rendered:Kind::None;
}
inline bool PipeTransition(unsigned phase){return phase>=1&&phase<=4;}
struct PipeGuide {
    std::uintptr_t object=0;
    float normal[3]{},bottom[3]{},top[3]{};
};
// Pipe setup at 625AEE reads the same global guide as ledge and wall-hug
// movement. Resolve the operand from the loaded executable's mapped code.
template<class Reader> std::uintptr_t GuideSlot(std::uintptr_t exe,Reader read){
    unsigned char code[10]{};
    const auto move=GameAddress::At(exe,0x225AEE);
    constexpr unsigned char suffix[]{0xD9,0x40,0x7C,0x8B,0x48};
    std::uint32_t address=0;
    if(!move||!read(move,code)||code[0]!=0xA1||std::memcmp(code+5,suffix,sizeof(suffix)))return 0;
    std::memcpy(&address,code+1,sizeof(address));
    return address>=exe&&address-exe<0x800000?address:0;
}
template<class Reader> std::uintptr_t GuideOfType(std::uintptr_t exe,std::uintptr_t slot,unsigned expected,Reader read){
    std::uintptr_t object=0,table=0;unsigned type=0;
    return slot&&read(slot,object)&&object&&read(object,table)&&
        table>=exe+0x340000&&table<exe+0x420000&&read(object+0x88,type)&&type==expected?object:0;
}
template<class Reader> PipeGuide ReadPipeGuide(std::uintptr_t exe,std::uintptr_t slot,Reader read){
    PipeGuide guide{};
    guide.object=GuideOfType(exe,slot,7,read);
    if(!guide.object||
       !read(guide.object+0x10,guide.normal)||!read(guide.object+0x6C,guide.bottom)||
       !read(guide.object+0x78,guide.top))return {};
    return guide;
}
template<class Reader> bool ReadLateralAxis(std::uintptr_t exe,std::uintptr_t slot,Kind kind,Reader read,float (&out)[3]){
    if(!Lateral(kind))return false;
    const auto guide=GuideOfType(exe,slot,kind==Kind::WallHug?1u:0u,read);
    return guide&&read(guide+0x28,out);
}
inline bool FenceTransition(unsigned phase){return phase==6||phase==9||(phase>=11&&phase<=13);}
inline bool AnimatedCameraSample(Kind kind,unsigned phase){
    return kind!=Kind::None&&kind!=Kind::Hatch&&(!Continuous(kind)||(kind==Kind::Pipe&&PipeTransition(phase))||
        (kind==Kind::Fence&&FenceTransition(phase)));
}
// ZHM3MovementClimbDrainPipe uses one movement for mount, continuous climb
// and dismount. Its state drives PipeMount/RoofToPipe (1/2), PipeToRoof /
// PipeToLedge (3/4), attached/up/down (5/6/7), lean (8) and fall (9).
template<class Reader> unsigned PipePhase(std::uintptr_t player,Kind kind,Reader read){
    std::uintptr_t active=0,owned=0,owner=0;unsigned phase=0;
    if(kind!=Kind::Pipe||!player||!read(player+0x654,active)||!active||
       !read(player+0x5D0+4*static_cast<unsigned>(Kind::Pipe),owned)||active!=owned||
       !read(active+0x38,owner)||owner!=player||!read(active+0x4EC,phase)||phase>9)return 0;
    return phase;
}
// Slot 10 owns both ledges and fences. The constructor at 619C80 and
// serializer at 628C40 identify the same +4F4 field. OnStart enters 12
// before the regular fence phases handled by 622480 (5 through 11).
template<class Reader> unsigned FencePhase(std::uintptr_t player,std::uintptr_t active,Reader read){
    std::uintptr_t owner=0;unsigned slot=0,phase=0;
    return active&&read(active+0x38,owner)&&owner==player&&read(active+0x44,slot)&&slot==10&&
        read(active+0x4F4,phase)&&phase>=5&&phase<=13?phase:0;
}
template<class Reader> bool FenceApproach(std::uintptr_t player,Reader read){
    // The mount clip already runs in the owned ground movement (slot 3)
    // before the active slot changes to the fence. The fence has phase 9.
    std::uintptr_t active=0,ground=0,fence=0,owner=0;
    unsigned slot=0;
    return read(player+0x654,active)&&active&&read(player+0x5D0+3*4,ground)&&ground==active&&
        read(ground+0x38,owner)&&owner==player&&read(ground+0x44,slot)&&slot==3&&
        read(player+0x5D0+10*4,fence)&&FencePhase(player,fence,read)==9;
}
template<class Reader> unsigned AnimationPhase(std::uintptr_t player,Kind kind,Reader read){
    if(kind!=Kind::Fence)return PipePhase(player,kind,read);
    std::uintptr_t active=0,owned=0;
    return player&&read(player+0x654,active)&&read(player+0x5D0+4*static_cast<unsigned>(Kind::Ledge),owned)&&
        active==owned?FencePhase(player,active,read):0;
}
template<class Reader> Kind Read(std::uintptr_t exe,std::uintptr_t player,Reader read){
    std::uintptr_t table=0,active=0;
    if(!player||!read(player,table)||table!=GameAddress::At(exe,0x390E8C)||
       !read(player+0x654,active)||!active)return Kind::None;
    // ZPlayer::m_Movements[32] at 5D0; current movement at 654. Use the
    // native per-player object identity, not a guessed action id or timer.
    constexpr Kind types[]{Kind::Ledge,Kind::WallHug,Kind::ClimbOnto,Kind::Obstacle,Kind::Window,
        Kind::PullUp,Kind::Ladder,Kind::Pipe,Kind::Balcony};
    const auto classify=[&](Kind kind){return kind==Kind::Ledge&&FencePhase(player,active,read)?Kind::Fence:kind;};
    if constexpr(sizeof(std::uintptr_t)==4){
        std::uintptr_t owned[32]{};
        if(read(player+0x5D0,owned)){
            for(const auto type:types)if(owned[static_cast<unsigned>(type)]==active)return classify(type);
            return Kind::None;
        }
    }
    for(Kind type:types){std::uintptr_t owned=0;
        if(read(player+0x5D0+4*static_cast<unsigned>(type),owned)&&owned==active)return classify(type);
    }
    return Kind::None;
}
template<class Reader> bool Owns(std::uintptr_t exe,std::uintptr_t player,Reader read){
    return Read(exe,player,read)!=Kind::None;
}
}
