#include "interaction_logic.hpp"
#include "../../src/interaction_focus.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace InteractionLogic {
namespace {
Vec3 Add(Vec3 a,Vec3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
Vec3 Sub(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vec3 Scale(Vec3 a,float s){return {a.x*s,a.y*s,a.z*s};}
float Dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
Vec3 Cross(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
bool Finite(Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
Vec3 Unit(Vec3 v){const float n=std::sqrt(Dot(v,v));return n>0?Scale(v,1/n):Vec3{};}
bool ValidPose(const Pose& p){
    if(!Finite(p.position)||!Finite(p.forward)||!Finite(p.up))return false;
    const float f=Dot(p.forward,p.forward),u=Dot(p.up,p.up);
    return f>0.5f&&f<1.5f&&u>0.5f&&u<1.5f&&
        std::fabs(Dot(Unit(p.forward),Unit(p.up)))<0.1f;
}
Vec3 LocalPoint(const Pose& p,Vec3 offset){
    return Add(p.position,Add(Scale(Unit(Cross(p.up,p.forward)),offset.x),
        Add(Scale(Unit(p.up),offset.y),Scale(Unit(p.forward),offset.z))));
}
bool Near(Vec3 a,Vec3 b,float radius){return Dot(Sub(a,b),Sub(a,b))<=radius*radius;}
float DistanceSquared(const Item& item,Vec3 point){
    Vec3 nearest=item.position;
    if(item.extended&&Finite(item.grabEnd)){
        if(item.gripSockets)return std::min(Dot(Sub(point,item.position),Sub(point,item.position)),
            Dot(Sub(point,item.grabEnd),Sub(point,item.grabEnd)));
        const auto axis=Sub(item.grabEnd,item.position);const float length=Dot(axis,axis);
        if(length>.000001f)nearest=Add(nearest,Scale(axis,std::clamp(Dot(Sub(point,nearest),axis)/length,0.f,1.f)));
    }
    return Dot(Sub(point,nearest),Sub(point,nearest));
}
float GripRadius(const Item& item,Vec3 point){
    if(item.gripSockets&&item.otherGripRadius>0&&
       Dot(Sub(point,item.grabEnd),Sub(point,item.grabEnd))<Dot(Sub(point,item.position),Sub(point,item.position)))return item.otherGripRadius;
    return item.gripRadius;
}
bool SameRefs(const Snapshot& s,const Command& c,bool after){
    for(int h=0;h<2;++h){
        const auto expected=after&&c.kind==CommandKind::Transfer?(h==c.hand?c.ref:0):
            after&&h==c.hand?(c.kind==CommandKind::Pickup?c.ref:0):c.expectedHandRef[h];
        if(s.hand[h].ref!=expected)return false;
    }
    return true;
}
bool Usable(const Snapshot& s){
    return s.valid&&s.generation&&s.playerId&&
        !(s.hand[0].ref&&s.hand[0].ref==s.hand[1].ref);
}
}

float ItemDistanceSquared(const Item& item,Vec3 point){return DistanceSquared(item,point);}

bool HeldForegripContact(const Item& item,Vec3 point,Vec3 aim,bool aimValid) {
    if(!item.ref||!item.twoHanded||item.preferredPrimary>=0||!item.extended||!item.gripSockets||
       !Finite(item.position)||!Finite(item.grabEnd)||!Finite(point))return false;
    const auto toOther=Sub(point,item.grabEnd),toOwner=Sub(point,item.position);
    const float configured=item.otherGripRadius>0?item.otherGripRadius:item.gripRadius;
    // At the edge of the assist region, a deliberate downward aim still
    // permits picking up a dropped item. Direct contact always wins.
    const bool reachingForForegrip=aimValid&&Finite(aim)&&Dot(aim,aim)>.01f&&Unit(aim).y>-.45f;
    const float radius=std::clamp(configured,0.f,reachingForForegrip?.22f:.12f);
    const float distance=Dot(toOther,toOther);
    return radius>0&&distance<=radius*radius&&distance<Dot(toOwner,toOwner);
}

Engine::Engine(const Config& config):config_(config){
    const auto radius=[](float v){return std::isfinite(v)&&v>0&&v<=2;};
    if(!radius(config_.pickupRadius)||!radius(config_.supportRadius)||
        !radius(config_.chestEnterRadius)||!radius(config_.chestExitRadius)||
        config_.chestExitRadius<config_.chestEnterRadius||!Finite(config_.chestOffset)||
        !config_.maxPoseAgeMs)config_=Config{};
}
void Engine::Reset(){
    hands_[0]={};hands_[1]={};queued_[0]={};queued_[1]={};
    pending_={};pendingItem_={};initialized_=awaitingObservation_=false;
    generation_=playerId_=calibration_=lastFrame_=observationFrame_=0;
    sceneGeneration_=0;interruptedRef_[0]=interruptedRef_[1]=0;
    // IDs survive lifecycle changes: late acknowledgements must never apply
    // an old operation to a new player, mission, or reused native reference.
}
void Engine::Initialize(const Snapshot& snapshot,const Input& input){
    Reset();initialized_=true;generation_=snapshot.generation;playerId_=snapshot.playerId;
    sceneGeneration_=snapshot.sceneGeneration?snapshot.sceneGeneration:snapshot.generation;
    confirmWasDown_=input.storageConfirm;
    confirmMaskWasDown_=input.storageConfirmMask;
    calibration_=input.calibrationGeneration;
    for(int h=0;h<2;++h)if(snapshot.hand[h].ref){
        hands_[h].item=snapshot.hand[h];hands_[h].state.state=State::Held;
        hands_[h].state.ref=snapshot.hand[h].ref;hands_[h].state.primaryHand=h;
    }
}
void Engine::PauseHand(int hand){
    hands_[hand].state.armed=false;hands_[hand].wasDown=false;
    hands_[hand].state.stowReady=false;queued_[hand]={};
    hands_[hand].storageExited=false;hands_[hand].storageSampleAt=hands_[hand].storageEnteredAt=0;
    hands_[hand].releaseRejected=false;
    hands_[hand].releaseFailures=0;hands_[hand].releaseFailureFrame=0;
}
void Engine::ClearSupport(std::uint32_t ref){
    for(int h=0;h<2;++h)if((hands_[h].state.state==State::Support||hands_[h].state.state==State::Receive)&&hands_[h].state.ref==ref){
        const bool armed=hands_[h].state.armed;
        hands_[h].state={};hands_[h].state.armed=armed;hands_[h].item={};queued_[h]={};
    }
}
void Engine::ClearOwnership(int hand){
    const auto oldRef=hands_[hand].state.ref;
    if(hands_[hand].state.state==State::Held)ClearSupport(oldRef);
    const bool armed=hands_[hand].state.armed;
    hands_[hand].state={};hands_[hand].state.armed=armed;hands_[hand].item={};queued_[hand]={};
    hands_[hand].storageExited=false;hands_[hand].storageSampleAt=hands_[hand].storageEnteredAt=0;
    hands_[hand].releaseRejected=false;
    hands_[hand].releaseFailures=0;hands_[hand].releaseFailureFrame=0;
}
void Engine::Reconcile(const Snapshot& snapshot){
    for(int h=0;h<2;++h){
        const auto& native=snapshot.hand[h];auto& hand=hands_[h];
        if(native.ref){
            if(hand.state.state!=State::Held||hand.state.ref!=native.ref){
                const bool completesPickup=pending_.valid&&(pending_.kind==CommandKind::Pickup||pending_.kind==CommandKind::Transfer)&&
                    pending_.hand==h&&pending_.ref==native.ref;
                const Intent queued=queued_[h];
                ClearOwnership(h);
                if(completesPickup)queued_[h]=queued;else PauseHand(h);
                hand.state.state=State::Held;hand.state.controlled=completesPickup;
                hand.state.ref=native.ref;hand.state.primaryHand=h;
            }
            hand.item=native;
        }else if(hand.state.state==State::Held)ClearOwnership(h);
    }
    for(int h=0;h<2;++h)if(hands_[h].state.state==State::Support||hands_[h].state.state==State::Receive){
        const int primary=hands_[h].state.primaryHand;
        if(primary<0||primary>1||hands_[primary].state.state!=State::Held||
            hands_[primary].state.ref!=hands_[h].state.ref)
            ClearOwnership(h);
    }
}
bool Engine::ObserveAcknowledged(const Snapshot& snapshot,std::uint64_t frame){
    if(!awaitingObservation_)return true;
    if(SameRefs(snapshot,pending_,true)){
        awaitingObservation_=false;pending_={};pendingItem_={};return true;
    }
    // A native pickup through another path can supersede a completed command
    // without ever publishing its promised hand ref. Do not freeze virtual
    // ownership indefinitely; after a short grace, reconcile real refs.
    if(SameRefs(snapshot,pending_,false)&&frame-observationFrame_<30)return false;
    // A different native result is authoritative (an external switch, loss or
    // pickup). Reconcile it and cancel intents which no longer own their ref.
    awaitingObservation_=false;pending_={};pendingItem_={};return true;
}
void Engine::UpdateStorage(int hand,const Input& input,bool chestValid){
    auto& held=hands_[hand];auto& state=held.state;
    if(!config_.chestStorageEnabled&&!config_.pockets.enabled){state.stowReady=false;held.storageEnteredAt=0;return;}
    const auto position=config_.pockets.enabled?StoragePoint(input,hand):input.hand[hand].position;
    const auto elapsed=input.sampleTimeMs>=held.storageSampleAt?input.sampleTimeMs-held.storageSampleAt:0;
    // Measure motion relative to the pocket, not the world: locomotion and
    // elevators move a resting hand and the belt together.
    Vec3 relative=position;
    if(config_.pockets.enabled){
        const auto& frame=StorageFrame(input);const auto p=frame.position;
        const float x=position.x-p.x,z=position.z-p.z;
        relative={x*frame.forward.z-z*frame.forward.x,position.y-p.y,x*frame.forward.x+z*frame.forward.z};
    }
    const Vec3 delta{relative.x-held.storagePosition.x,relative.y-held.storagePosition.y,relative.z-held.storagePosition.z};
    const float movement2=delta.x*delta.x+delta.y*delta.y+delta.z*delta.z;
    const float speed=config_.pockets.confirmation?.6f:config_.pockets.enabled?.8f:.35f;
    // GetTickCount can repeat across several pose callbacks. Accumulate a
    // short sample instead of treating sub-millimetre jitter as infinite speed.
    const auto interval=std::max(elapsed,std::uint64_t{8});
    const bool settled=held.storageSampleAt&&elapsed<=100&&
        movement2<=speed*speed*float(interval*interval)*.000001f;
    if(!held.storageSampleAt||elapsed>=8){held.storagePosition=relative;held.storageSampleAt=input.sampleTimeMs;}
    if(!chestValid||input.legacyStorageFull||state.state!=State::Held||!held.item.stowable){state.stowReady=false;held.storageEnteredAt=0;return;}
    const float radius=state.stowReady?config_.chestExitRadius:config_.chestEnterRadius;
    const auto center=LocalPoint(input.chest,config_.chestOffset);
    const bool inside=config_.pockets.enabled?PocketZones::Contact(StorageFrame(input),position,config_.pockets,state.stowReady?.035f:0)>=0:Near(position,center,radius);
    if(config_.pockets.confirmation){state.stowReady=PocketZones::Contact(StorageFrame(input),position,config_.pockets)>=0&&input.gripDown[hand];return;}
    const bool outside=config_.pockets.enabled?PocketZones::Contact(StorageFrame(input),position,config_.pockets,.035f)<0:!Near(position,center,config_.chestExitRadius);
    if(outside)held.storageExited=true;
    // Throwing through the holster volume must release into the world. Arm
    // storage after a brief steady contact. Confirmed mode still requires A.
    if(!held.storageExited||!settled||!inside){
        state.stowReady=false;held.storageEnteredAt=0;return;
    }
    if(!input.gripDown[hand]){if(!state.stowReady)held.storageEnteredAt=0;return;}
    if(!held.storageEnteredAt)held.storageEnteredAt=input.sampleTimeMs;
    state.stowReady=input.sampleTimeMs-held.storageEnteredAt>=(config_.pockets.confirmation?150u:config_.pockets.enabled?120u:250u);

}
std::uint32_t Engine::Preview(int hand,const Snapshot& snapshot,const Input& input)const{
    if(hand<0||hand>1||!initialized_||pending_.valid||awaitingObservation_||!snapshot.valid||!snapshot.gameplay||snapshot.busy||
       snapshot.generation!=generation_||snapshot.playerId!=playerId_||
       !input.enabled||!input.focused||!input.trackingValid||!input.handValid[hand]||
       input.poseAgeMs>config_.maxPoseAgeMs||input.calibrationGeneration!=calibration_)return 0;
    if(HeldForegripContact(hands_[1-hand].item,input.hand[hand].position,input.aim[hand],input.aimValid[hand])&&CanSupport(hand,input))return 0;
    Item result{};return Select(hand,snapshot,input,false,result)?result.ref:0;
}
bool Engine::Select(int hand,const Snapshot& snapshot,const Input& input,bool press,Item& item)const{
    if(!input.grabAllowed[hand]||hands_[hand].state.state!=State::Empty)return false;
    float best=std::numeric_limits<float>::max();
    bool found=false;
    for(std::size_t i=0;i<std::min(snapshot.candidateCount,MaxCandidates);++i){
        const auto& candidate=snapshot.candidates[i];
        if(!candidate.ref||!candidate.pickable||!Finite(candidate.position)||
            !(candidate.pickableHandsMask&(1u<<hand)))continue;
        bool reserved=false;
        for(int h=0;h<2;++h){
            reserved=reserved||(hands_[h].state.ref==candidate.ref)||
                (queued_[h].kind==CommandKind::Pickup&&queued_[h].item.ref==candidate.ref);
        }
        if(pending_.valid&&pending_.kind==CommandKind::Pickup&&pending_.ref==candidate.ref)reserved=true;
        if(reserved)continue;
        const auto point=config_.pockets.enabled&&candidate.stored?StoragePoint(input,hand):input.hand[hand].position;
        const float distance=DistanceSquared(candidate,point);
        const float reach=candidate.pickupRadius>0?candidate.pickupRadius:config_.pickupRadius;
        if(!candidate.weaponPickup&&distance>reach*reach)continue;
        if(candidate.stored&&!press)continue;
        if(candidate.stored&&config_.pockets.confirmation&&!(input.storageDrawMask&(1u<<hand)))continue;
        if(candidate.gripSockets&&candidate.pickupRadius<=0&&distance>GripRadius(candidate,point)*GripRadius(candidate,point))continue;
        const auto scoreAt=[&](Vec3 target){
            if(candidate.weaponPickup)return candidate.weaponPickupScore[hand];
            if(!candidate.stored&&candidate.pickupRadius>0)return InteractionFocus::AmmoScore(point,input.aim[hand],target,reach);
            return InteractionFocus::Score(point,input.aim[hand],target,reach,input.aimValid[hand]&&!candidate.stored);
        };
        float score=scoreAt(candidate.position);
        if(!candidate.weaponPickup&&candidate.extended&&candidate.gripSockets){
            const float end=scoreAt(candidate.grabEnd);
            if(end>=0&&(score<0||end<score))score=end;
        }
        if(!candidate.weaponPickup&&candidate.extended&&!candidate.gripSockets){
            const Vec3 delta=Sub(candidate.grabEnd,candidate.position);const float length=Dot(delta,delta);
            if(length>1e-8f){const float t=std::clamp(Dot(Sub(point,candidate.position),delta)/length,0.f,1.f);
                const auto closest=Add(candidate.position,Scale(delta,t));
                const float span=scoreAt(closest);
                if(span>=0&&(score<0||span<score))score=span;}
        }
        if(score<0)continue;
        if(found&&item.embedded&&!candidate.embedded)continue;
        if(found&&item.embedded==candidate.embedded&&score>best)continue;
        // Stable tie-breaking remains independent of candidate enumeration.
        if(found&&item.embedded==candidate.embedded&&score==best&&candidate.ref>=item.ref)continue;
        item=candidate;best=score;found=true;
    }
    return found;
}
bool ReceivesAtTriggerGrip(const Item& item,Vec3 position,float radius){
    return item.gripSockets&&Near(position,item.position,radius)&&
        Dot(Sub(position,item.position),Sub(position,item.position))<=
        Dot(Sub(position,item.grabEnd),Sub(position,item.grabEnd));
}
bool Engine::CanSupport(int hand,const Input& input) const {
    const int primary=1-hand;
    const auto& item=hands_[primary].item;
    const float radius=item.gripSockets?GripRadius(item,input.hand[hand].position):config_.supportRadius;
    return input.grabAllowed[hand]&&(!item.twoHanded||input.foregripAllowed[hand]||
           ReceivesAtTriggerGrip(item,input.hand[hand].position,radius))&&input.handValid[primary]&&
        ValidPose(input.hand[primary])&&input.gripDown[primary]&&
        hands_[hand].state.state==State::Empty&&hands_[primary].state.state==State::Held&&
        hands_[primary].state.controlled&&Finite(item.position)&&
        (DistanceSquared(item,input.hand[hand].position)<=radius*radius||
         (!item.gripSockets&&Near(input.hand[hand].position,input.hand[primary].position,radius)));
}
bool Engine::Support(int hand,const Input& input,bool directContactOnly){
    const int primary=1-hand;
    const auto& item=hands_[primary].item;
    if((directContactOnly&&!HeldForegripContact(item,input.hand[hand].position,input.aim[hand],input.aimValid[hand]))||!CanSupport(hand,input))return false;
    const float radius=item.gripSockets?GripRadius(item,input.hand[hand].position):config_.supportRadius;
    const bool sameSocket=ReceivesAtTriggerGrip(item,input.hand[hand].position,radius);
    auto& support=hands_[hand];support.state.state=item.twoHanded&&!sameSocket?State::Support:State::Receive;
    support.state.ref=hands_[primary].state.ref;support.state.controlled=true;
    support.state.primaryHand=primary;support.item=hands_[primary].item;
    if(item.twoHanded&&item.preferredPrimary==hand)queued_[hand]={CommandKind::Transfer,item};
    return true;
}
Command Engine::Dispatch(const Snapshot& snapshot,const Input& input){
    if(pending_.valid||awaitingObservation_)return {};
    // Releasing an already-owned item takes priority over another pickup.
    for(int pass=0;pass<2;++pass)for(int h=0;h<2;++h){
        auto& intent=queued_[h];
        if(intent.kind==CommandKind::None||(intent.kind==CommandKind::Pickup)!=(pass==1))continue;
        if(!hands_[h].state.armed)continue;
        if(intent.kind==CommandKind::Pickup){
            if(!input.gripDown[h]||!input.grabAllowed[h]||hands_[h].state.state!=State::Empty||snapshot.hand[h].ref){intent={};continue;}
            bool stillCandidate=false;
            if(intent.holsterSlot>=0){
                const auto& current=snapshot.holstered[intent.holsterSlot];
                stillCandidate=intent.holsterSlot==input.earSlot[h]&&current.ref==intent.item.ref&&
                    current.pickable&&(current.pickableHandsMask&(1u<<h));
            }else for(std::size_t i=0;i<std::min(snapshot.candidateCount,MaxCandidates);++i){
                const auto& current=snapshot.candidates[i];
                if(current.ref==intent.item.ref&&current.pickable&&Finite(current.position)&&
                    (current.pickableHandsMask&(1u<<h))&&
                    (current.weaponPickup?current.weaponPickupScore[h]>=0:
                    DistanceSquared(current,config_.pockets.enabled&&current.stored?StoragePoint(input,h):input.hand[h].position)<=
                        std::pow(current.pickupRadius>0?current.pickupRadius:config_.pickupRadius,2))){
                    intent.item=current;stillCandidate=true;break;
                }
            }
            const int other=1-h;
            if(!stillCandidate||hands_[other].state.ref==intent.item.ref){intent={};continue;}
        }else if(intent.kind==CommandKind::Transfer){
            const int source=1-h;
            if(!input.gripDown[h]||(input.gripDown[source]&&intent.item.preferredPrimary!=h)||!input.handValid[h]||
                hands_[h].state.ref!=intent.item.ref||hands_[source].state.state!=State::Held||
                snapshot.hand[h].ref||snapshot.hand[source].ref!=intent.item.ref){intent={};continue;}
        }else if(hands_[h].state.state!=State::Held||hands_[h].state.ref!=intent.item.ref||
            snapshot.hand[h].ref!=intent.item.ref||!hands_[h].state.controlled){intent={};continue;}
        else {
            // A delayed release must never execute on a new squeeze.
            if(input.gripDown[h]&&!(config_.pockets.confirmation&&intent.kind==CommandKind::Stow&&
                hands_[h].state.stowReady&&input.storageConfirm)){intent={};continue;}
            if(intent.kind==CommandKind::Stow&&!hands_[h].item.stowable&&
               !(intent.animateStow&&ShoulderStowable(hands_[h].item,intent.holsterSlot))){
                if(intent.animateStow){intent={};hands_[h].releaseRejected=true;hands_[h].releaseFailures=3;continue;}
                intent.kind=CommandKind::Drop;
            }
        }
        Command command{};command.valid=true;command.id=nextCommand_++;
        command.generation=generation_;command.playerId=playerId_;command.kind=intent.kind;
        command.hand=h;command.ref=intent.item.ref;
        command.animateStow=command.kind==CommandKind::Stow&&intent.animateStow;
        command.holsterSlot=command.animateStow?intent.holsterSlot:-1;
        if(command.kind==CommandKind::Stow&&!command.animateStow&&config_.pockets.enabled)command.storagePocket=PocketZones::Contact(StorageFrame(input),StoragePoint(input,h),config_.pockets,.035f);
        command.expectedHandRef[0]=snapshot.hand[0].ref;command.expectedHandRef[1]=snapshot.hand[1].ref;
        pending_=command;pendingItem_=intent.item;intent={};return command;
    }
    return {};
}
Command Engine::PickupFromMenu(const Snapshot& snapshot,const Input& input,const Item& item,int h){
    if(h<0||h>1||!initialized_||pending_.valid||awaitingObservation_||!snapshot.valid||!snapshot.gameplay||snapshot.busy||
       snapshot.generation!=generation_||snapshot.playerId!=playerId_||!input.enabled||!input.focused||!input.trackingValid||
       input.poseAgeMs>config_.maxPoseAgeMs||!input.handValid[h]||!input.grabAllowed[h]||!item.ref||!item.pickable||!Finite(item.position)||
       !(item.pickableHandsMask&(1u<<h))||snapshot.hand[h].ref||hands_[h].state.ref||hands_[1-h].state.ref==item.ref)return {};
    Command command{};command.valid=true;command.id=nextCommand_++;command.generation=generation_;command.playerId=playerId_;
    command.kind=CommandKind::Pickup;command.hand=h;command.ref=item.ref;
    for(int i=0;i<2;++i)command.expectedHandRef[i]=snapshot.hand[i].ref;
    queued_[h]={};pending_=command;pendingItem_=item;return command;
}
bool Engine::Acknowledge(std::uint64_t commandId,bool accepted,std::uint32_t pickedRef){
    if(!pending_.valid||pending_.id!=commandId)return false;
    if(pickedRef&&(!accepted||pending_.kind!=CommandKind::Pickup||pendingItem_.consumable||
        pickedRef==pending_.expectedHandRef[1-pending_.hand]))return false;
    pending_.valid=false;
    const int h=pending_.hand;
    if(!accepted){
        const bool release=pending_.kind==CommandKind::Drop||pending_.kind==CommandKind::Stow;
        const bool storage=pending_.kind==CommandKind::Stow;
        const unsigned failures=hands_[h].releaseFailures;
        pending_={};pendingItem_={};PauseHand(h);hands_[h].releaseRejected=release;
        if(release){
            // A refused storage operation must not turn into a world drop on
            // the next tick. Keep it attached until a deliberate fresh grip.
            hands_[h].releaseFailures=storage?3:failures+1;
            hands_[h].releaseFailureFrame=lastFrame_;
        }
        return true;
    }
    if(pending_.kind==CommandKind::Pickup&&pendingItem_.consumable) {
        pending_={};pendingItem_={};awaitingObservation_=false;PauseHand(h);return true;
    }
    if(pickedRef){
        if(queued_[h].item.ref==pending_.ref)queued_[h].item.ref=pickedRef;
        pending_.ref=pickedRef;pendingItem_.ref=pickedRef;
    }
    if(pending_.kind==CommandKind::Pickup||pending_.kind==CommandKind::Transfer){
        const bool retainSupport=pending_.kind==CommandKind::Transfer&&pendingItem_.twoHanded&&pendingItem_.preferredPrimary==h;
        if(pending_.kind==CommandKind::Transfer)ClearOwnership(1-h);
        if(retainSupport){auto& other=hands_[1-h];other.item=pendingItem_;
            other.state.state=State::Support;other.state.controlled=true;other.state.ref=pending_.ref;other.state.primaryHand=h;}
        auto& hand=hands_[h];hand.item=pendingItem_;hand.state.state=State::Held;
        hand.state.ref=pending_.ref;hand.state.primaryHand=h;hand.state.controlled=true;
    }else ClearOwnership(h);
    observationFrame_=lastFrame_;awaitingObservation_=true;return true;
}
Output Engine::Result(const Input& input,bool paused,const Command& command)const{
    Output output{};output.valid=initialized_;output.paused=paused;
    output.pending=pending_.valid||awaitingObservation_;output.command=command;
    for(int h=0;h<2;++h)output.hand[h]=hands_[h].state;
    if(ValidPose(input.chest))output.chestCenter=LocalPoint(input.chest,config_.chestOffset);
    return output;
}
Output Engine::Tick(const Snapshot& snapshot,const Input& input){
    if(!Usable(snapshot)){
        PauseHand(Left);PauseHand(Right);return Result(input,true);
    }
    const auto scene=snapshot.sceneGeneration?snapshot.sceneGeneration:snapshot.generation;
    if(!initialized_||scene!=sceneGeneration_||snapshot.playerId!=playerId_)
        Initialize(snapshot,input);
    else if(snapshot.generation!=generation_){
        // Expire commands from the old native context, not the player's grip
        // receipt. A busy action may return the same item with grip already up.
        generation_=snapshot.generation;pending_={};pendingItem_={};awaitingObservation_=false;
        PauseHand(Left);PauseHand(Right);
    }
    if(snapshot.busy||!snapshot.gameplay)for(int h=0;h<2;++h)
        if(hands_[h].state.state==State::Held&&hands_[h].state.controlled)
            interruptedRef_[h]=hands_[h].state.ref;
    const bool observed=ObserveAcknowledged(snapshot,input.frameId);
    if(observed){
        if(pending_.valid&&!SameRefs(snapshot,pending_,false)&&!SameRefs(snapshot,pending_,true)){
            const int hand=pending_.hand;pending_={};pendingItem_={};PauseHand(hand);
        }
        Reconcile(snapshot);
    }
    if(input.calibrationGeneration!=calibration_){
        calibration_=input.calibrationGeneration;PauseHand(Left);PauseHand(Right);
        return Result(input,true);
    }
    const bool usableInput=input.enabled&&input.focused&&input.trackingValid&&
        input.frameId&&input.poseAgeMs<=config_.maxPoseAgeMs&&snapshot.gameplay&&!snapshot.busy;
    if(!usableInput){
        confirmWasDown_=input.storageConfirm;
        confirmMaskWasDown_=input.storageConfirmMask;
        // A native reload/action may own both authored arms. Fresh release
        // must still discard virtual support; waiting for re-arm loses it.
        for(int h=0;h<2;++h)if(input.focused&&input.trackingValid&&input.handValid[h]&&
            input.poseAgeMs<=config_.maxPoseAgeMs&&!input.gripDown[h]&&
            (hands_[h].state.state==State::Support||hands_[h].state.state==State::Receive))ClearOwnership(h);
        PauseHand(Left);PauseHand(Right);return Result(input,true);
    }
    for(int h=0;h<2;++h)if(interruptedRef_[h]&&input.handValid[h]){
        // Native actions can temporarily remove a hand attachment. Restore
        // control only for that same reference in that same hand and scene.
        if(snapshot.hand[h].ref==interruptedRef_[h]&&hands_[h].state.state==State::Held)
            hands_[h].state.controlled=true;
        interruptedRef_[h]=0;
    }
    if(input.frameId==lastFrame_)return Result(input,!observed);
    lastFrame_=input.frameId;
    const bool storageConfirmed=input.storageConfirm&&!confirmWasDown_;
    const unsigned confirmedHands=input.storageConfirmMask?input.storageConfirmMask&~confirmMaskWasDown_:storageConfirmed?3u:0u;
    confirmMaskWasDown_=input.storageConfirmMask;
    confirmWasDown_=input.storageConfirm;
    Input selection=input;selection.storageDrawMask=confirmedHands;
    const bool chestValid=ValidPose(input.chest);
    bool press[2]{},release[2]{},fresh[2]{};
    for(int h=0;h<2;++h){
        fresh[h]=input.handValid[h]&&ValidPose(input.hand[h]);
        auto& hand=hands_[h];
        if(fresh[h]||input.freshGrip[h]){
            // A carried item can be claimed by the wheel or the physical
            // grip even before the tracked hand pose becomes available.
            if(hand.state.state==State::Held)hand.state.controlled=hand.state.controlled||config_.requireEquippedGrip||
                input.claimEquipped[h]||input.gripDown[h]||input.forceDrop[h];
            if(input.gripDown[h]){hand.receiveUntil=0;hand.releaseRejected=false;hand.releaseFailures=0;}
            else if(hand.releaseRejected&&hand.releaseFailures<3&&
                    input.frameId-hand.releaseFailureFrame>=6)hand.releaseRejected=false;
        }
        if(!fresh[h]){
            // An equipped item's grip level can remain valid after optical
            // tracking is lost. No pose is needed to release its exact REF.
            const bool controlled=hand.state.state==State::Held&&hand.state.controlled;
            if(controlled&&input.freshGrip[h]){
                if(input.gripDown[h])queued_[h]={};
                else if(!hand.releaseRejected){
                    const bool shoulder=hand.wasDown&&input.behindHead[h]&&!input.forceDrop[h]&&
                        ShoulderStowable(hand.item,input.earSlot[h]);
                    if(shoulder)queued_[h]={CommandKind::Stow,hand.item,true,input.earSlot[h]};
                    else if(!queued_[h].animateStow||input.forceDrop[h])queued_[h]={CommandKind::Drop,hand.item};
                    hand.state.armed=true;
                    if(hand.wasDown)hand.lastReleaseAt=input.sampleTimeMs;
                }
                hand.wasDown=input.gripDown[h];hand.state.stowReady=false;hand.storageEnteredAt=0;
            }else if(queued_[h].kind!=CommandKind::Drop&&!queued_[h].animateStow)PauseHand(h);
            continue;
        }
        UpdateStorage(h,input,chestValid);
        if(input.forceDrop[h])hand.state.stowReady=false;
        // Native pickup/equip and recovery can happen with grab already held.
        // A fresh valid held sample claims the actual item without a second squeeze.
        if(hand.state.state==State::Held)hand.state.armed=true;
        if((hand.state.state==State::Support||hand.state.state==State::Receive)&&!input.gripDown[h]){
            ClearOwnership(h);hand.wasDown=false;hand.state.armed=true;
        }
        if(!hand.state.armed){
            if(!input.gripDown[h]){hand.state.armed=true;hand.wasDown=false;}
            continue;
        }
        press[h]=input.gripDown[h]&&!hand.wasDown;
        release[h]=!input.gripDown[h]&&hand.wasDown;hand.wasDown=input.gripDown[h];
        if(release[h])hand.lastReleaseAt=input.sampleTimeMs;
        // Claim an equipped primary before considering the other hand's
        // simultaneous support press. Claiming does not call native pickup.
        if(press[h]&&hand.state.state==State::Held)hand.state.controlled=true;
    }
    for(int h=0;h<2;++h){
        if(!fresh[h])continue;
        auto& hand=hands_[h];
        // Charging from the foregrip releases support while allowing transfers at the trigger grip.
        if((!input.grabAllowed[h]&&(hand.state.state==State::Support||hand.state.state==State::Receive))||
           (!input.foregripAllowed[h]&&hand.state.state==State::Support))
            ClearOwnership(h);
        const bool releasedHeld=hand.state.state==State::Held&&hand.state.controlled&&
            !input.gripDown[h]&&!hand.releaseRejected;
        if(release[h]||releasedHeld){
            if(hand.state.state==State::Support||hand.state.state==State::Receive)ClearOwnership(h);
            else if(hand.state.state==State::Held&&hand.state.controlled){
                if(release[h]&&!input.forceDrop[h]&&input.behindHead[h]&&ShoulderStowable(hand.item,input.earSlot[h]))
                    queued_[h]={CommandKind::Stow,hand.item,true,input.earSlot[h]};
                if(queued_[h].animateStow&&!input.forceDrop[h])continue;
                const int receiver=1-h;
                const bool receivingContact=fresh[receiver]&&input.grabAllowed[receiver]&&
                    hands_[receiver].state.state==State::Empty&&
                    (!hands_[receiver].lastReleaseAt||input.sampleTimeMs-hands_[receiver].lastReleaseAt>150)&&
                    Near(input.hand[receiver].position,input.hand[h].position,.20f);
                if(receivingContact&&!input.gripDown[receiver]&&!input.forceDrop[h]){
                    if(release[h])hand.receiveUntil=input.sampleTimeMs+100;
                    if(input.sampleTimeMs<hand.receiveUntil)continue;
                }
                // A simultaneous receive squeeze must be recognized before the
                // release queues a native drop. No aim ray is needed at contact.
                if(fresh[receiver]&&input.grabAllowed[receiver]&&press[receiver]&&
                   hands_[receiver].state.state==State::Empty&&
                   (Near(input.hand[receiver].position,input.hand[h].position,.35f)||DistanceSquared(hand.item,input.hand[receiver].position)<=.35f*.35f)){
                    auto& receive=hands_[receiver];receive.state.state=State::Receive;receive.state.ref=hand.state.ref;
                    receive.state.controlled=true;receive.state.primaryHand=h;receive.item=hand.item;
                }
                if(fresh[receiver]&&input.grabAllowed[receiver]&&input.gripDown[receiver]&&hands_[receiver].state.ref==hand.state.ref&&
                   (hands_[receiver].state.state==State::Support||hands_[receiver].state.state==State::Receive))
                    queued_[receiver]={CommandKind::Transfer,hand.item};
                else queued_[h]={hand.state.stowReady&&!config_.pockets.confirmation?CommandKind::Stow:CommandKind::Drop,hand.item};
            }else if(pending_.valid&&pending_.kind==CommandKind::Pickup&&pending_.hand==h){
                const bool stow=!config_.pockets.confirmation&&pendingItem_.stowable&&chestValid&&
                    Near(input.hand[h].position,LocalPoint(input.chest,config_.chestOffset),config_.chestEnterRadius);
                queued_[h]={stow?CommandKind::Stow:CommandKind::Drop,pendingItem_};
            }else queued_[h]={};
        }
        if(hand.state.armed&&input.gripDown[h]&&hand.state.state==State::Empty){
            const int slot=input.earSlot[h];
            if(press[h]&&input.grabAllowed[h]&&queued_[h].kind==CommandKind::None&&slot>=0&&slot<2){
                const auto& item=snapshot.holstered[slot];
                const int other=1-h;
                if(item.ref&&item.pickable&&(item.pickableHandsMask&(1u<<h))&&
                   hands_[other].state.ref!=item.ref&&queued_[other].item.ref!=item.ref&&
                   (!pending_.valid||pending_.ref!=item.ref)){
                    queued_[h]={CommandKind::Pickup,item,false,slot};continue;
                }
            }
            if(!input.supportResumeRef[h]&&(queued_[h].kind==CommandKind::None||queued_[h].kind==CommandKind::Pickup)
               &&Support(h,input,true))queued_[h]={};
            if(hand.state.state!=State::Empty||queued_[h].kind!=CommandKind::None)continue;
            // A confirmation is separate from releasing the physical grip.
            selection.storageDrawMask=confirmedHands|(press[h]?(input.storageConfirmMask&(1u<<h)):0u);
            Item candidate{};
            if(input.supportResumeRef[h]){
                if(hands_[1-h].state.ref==input.supportResumeRef[h])Support(h,input);
            }else if(Select(h,snapshot,selection,press[h]||(confirmedHands&(1u<<h)),candidate))queued_[h]={CommandKind::Pickup,candidate};
            else Support(h,input);
        }
    }
    if(config_.pockets.confirmation&&confirmedHands)for(unsigned h=0;h<2;++h){
        auto& hand=hands_[h];
        if((confirmedHands&(1u<<h))&&fresh[h]&&input.gripDown[h]&&hand.state.state==State::Held&&hand.state.controlled&&hand.state.stowReady){
            queued_[h]={CommandKind::Stow,hand.item};break;
        }
    }
    const Command command=observed?Dispatch(snapshot,input):Command{};
    return Result(input,(!fresh[Left]&&!fresh[Right])||!observed,command);
}

} // namespace InteractionLogic
