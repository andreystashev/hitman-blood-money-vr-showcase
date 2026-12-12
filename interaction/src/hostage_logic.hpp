#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace HostageLogic {
struct V {float x=0,y=0,z=0;};
inline V operator+(V a,V b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline V operator-(V a,V b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline V operator*(V a,float k){return {a.x*k,a.y*k,a.z*k};}
inline bool Finite(V a){return std::isfinite(a.x)&&std::isfinite(a.y)&&std::isfinite(a.z)&&std::abs(a.x)<1e5f&&std::abs(a.y)<1e5f&&std::abs(a.z)<1e5f;}
inline float Length(V a){return std::sqrt(a.x*a.x+a.y*a.y+a.z*a.z);}
inline V Flat(V a){a.y=0;return a;}
inline bool CaptiveFacing(V player,V grip,float out[9]){
    const auto direction=Flat(grip-player);const auto length=Length(direction);
    if(!Finite(direction)||length<.15f)return false;
    const float x=direction.x/length,z=direction.z/length;
    const float basis[]{-x,0,-z,0,1,0,-z,0,x};
    for(unsigned i=0;i<9;++i)out[i]=basis[i];return true;
}
struct Hand {V position{};bool valid=false,down=false,available=false,gripFresh=true;V direction{},up{};};
struct Frame {std::uintptr_t player=0;std::uint64_t generation=0;std::uint32_t calibration=0,tick=0;
    bool enabled=false,gameplay=false,focused=false,suspended=false,nativePair=false;V playerPosition{},eye{};Hand hands[2]{};
    bool pairInputValid=false,movementValid=false,pairPoseGap=false; // Preserve the grip reference across a stalled render tick.
    V movement{}; // Native pair input in body coordinates: X strafe, Z forward.
    float turn=0; // Normalized right-stick horizontal input.
    V look{};bool preview=false;};
struct Actor {std::uint32_t ref=0;std::uintptr_t object=0,model=0,scene=0;V root{},forward{},head{},chest{};};
struct Config {float radius=.42f,reach=1.35f,breakDistance=1.35f,maxLead=.28f;};
inline std::uint32_t ReleaseDelay(std::uint32_t low,std::uint32_t high,std::uint32_t& random){
    if(!low)return 0;
    high=std::max(low,high);
    if(!random)random=0xA341316Cu;
    random^=random<<13;random^=random>>17;random^=random<<5;
    return low+random%(high-low+1);
}
// A bounded window after release; paused menus do not consume its budget.
struct ReleaseGrace {
    std::uint32_t tick=0,remaining=0,nearbyTail=0;float distance=1.8f;
    void Start(std::uint32_t now,std::uint32_t duration,float range,std::uint32_t minimum=0){
        tick=now;remaining=duration;nearbyTail=duration-std::min(duration,minimum);distance=range;
    }
    bool Update(std::uint32_t now,V hero,V npc,bool paused){
        const auto elapsed=now-tick;tick=now;
        if(!paused)remaining=elapsed>=remaining?0:remaining-elapsed;
        if(!Finite(hero)||!Finite(npc)||(remaining<=nearbyTail&&Length(Flat(hero-npc))>distance))remaining=0;
        return remaining!=0;
    }
};
inline V ContactPoint(const Actor& a,V hand){
    // A continuous torso/neck zone also covers the lower chest. Two isolated
    // head/chest spheres missed real contacts below the nominal chest height.
    auto low=a.chest;low.y=std::max(a.root.y+.22f,low.y-.30f);
    const auto axis=a.head-low;const float squared=axis.x*axis.x+axis.y*axis.y+axis.z*axis.z;
    if(squared<.0001f)return low;
    const auto delta=hand-low;
    const float t=std::clamp((delta.x*axis.x+delta.y*axis.y+delta.z*axis.z)/squared,0.f,1.f);
    return low+axis*t;
}
inline float ContactDistance(const Actor& a,V hand){return Length(hand-ContactPoint(a,hand));}
inline bool LowContact(const Actor& a){return a.head.y-a.root.y<1.43f;}
inline float ContactRadius(const Actor& a,const Frame& f,const Config& c){
    const bool step=std::fabs(f.playerPosition.y-a.root.y)>=.075f&&std::fabs(f.playerPosition.y-a.root.y)<=.55f;
    return c.radius+(LowContact(a)?(step?.12f:.06f):0);
}
inline bool CanGrab(const Actor& a,const Frame& f,int h,const Config& c){
    if(!a.ref||!Finite(a.root)||!Finite(a.forward)||!Finite(a.head)||!Finite(a.chest)||!Finite(f.playerPosition)||!Finite(f.hands[h].position))return false;
    const auto delta=Flat(f.playerPosition-a.root),forward=Flat(a.forward);
    const float distance=Length(delta),length=Length(forward);
    // Require the player's body behind the NPC, not just a hand reaching round.
    if(length<.5f||distance>c.reach||distance<.12f||(delta.x*forward.x+delta.z*forward.z)/length>-.15f)return false;
    return ContactDistance(a,f.hands[h].position)<=ContactRadius(a,f,c);
}
struct Adapter {
    virtual ~Adapter()=default;
    virtual bool Find(const Frame&,int,const Config&,Actor&)=0;
    virtual bool Begin(const Actor&,int)=0;
    virtual bool Preparing(const Actor&)const{return false;}
    virtual bool Read(Actor&)=0;
    virtual bool CanTakeOver(const Actor& actor,const Frame& frame,int hand,const Config& config){
        auto contact=config;
        contact.radius+=.15f;
        return CanGrab(actor,frame,hand,contact);
    }
    virtual bool Guide(const Actor&,V)=0;
    virtual void End(const Actor&)=0;
};
struct Stats {unsigned ownedMask=0,grabs=0,releases=0,rejected=0,guides=0,reason=0;std::uint32_t ref=0;};
class Engine {
    Actor held_{};int hand_=-1;V offset_{},lastHand_{};bool armed_[2]{},down_[2]{};
    std::uintptr_t player_=0;std::uint64_t generation_=0;std::uint32_t calibration_=0,tick_=0,poseTick_=0;
    Actor preparing_[2]{};std::uint32_t attemptTick_[2]{};
    bool suspended_=false;std::uint32_t unreadyTick_=0,upTick_=0;
    Stats stats_{};
    void Drop(Adapter& a,unsigned reason){if(hand_<0)return;const auto actor=held_;armed_[hand_]=reason==1;held_={};hand_=-1;suspended_=false;
        upTick_=0;stats_.ownedMask=stats_.ref=0;++stats_.releases;stats_.reason=reason;a.End(actor);}
public:
    Config config{};
    Stats Snapshot()const{return stats_;}
    void Invalidate(Adapter& a,unsigned ref){if(held_.ref==ref)Drop(a,3);}
    void Tick(const Frame& f,Adapter& a){
        const bool ready=f.enabled&&(f.gameplay||f.suspended)&&f.focused&&f.player&&Finite(f.playerPosition)&&Finite(f.eye);
        const bool gap=tick_&&f.tick-tick_>500;
        const bool nativeLease=f.nativePair&&hand_>=0&&player_==f.player;
        if(nativeLease&&!ready){
            if(!unreadyTick_)unreadyTick_=f.tick;
            if(f.tick-unreadyTick_<=1000){suspended_=true;tick_=f.tick;return;}
        }else unreadyTick_=0;
        // Opening/closing native inventory changes the gameplay generation.
        // A suspended paired hold still belongs to the same actor and grip.
        const bool rebase=nativeLease&&calibration_!=f.calibration;
        if(!ready||player_!=f.player||(!nativeLease&&(generation_!=f.generation||calibration_!=f.calibration))||(gap&&hand_<0)){
            Drop(a,2);for(int h=0;h<2;++h){armed_[h]=down_[h]=false;preparing_[h]={};attemptTick_[h]=0;}}
        if(gap&&hand_>=0)suspended_=true;
        player_=f.player;generation_=f.generation;calibration_=f.calibration;tick_=f.tick;
        if(!ready)return;
        if(hand_>=0&&f.nativePair&&(rebase||f.suspended||!f.hands[hand_].gripFresh)){
            suspended_=true;upTick_=0;return;
        }
        bool pressed[2]{};
        for(int h=0;h<2;++h){
            const auto& hand=f.hands[h];
            if(!hand.gripFresh){armed_[h]=false;preparing_[h]={};continue;}
            pressed[h]=hand.down&&!down_[h]&&armed_[h];
            down_[h]=hand.down;
            if(!hand.down){armed_[h]=true;preparing_[h]={};}
        }
        if(hand_>=0){const auto& hand=f.hands[hand_];bool refreshed=false;
            if(!hand.down){
                const int other=1-hand_;
                const auto& replacement=f.hands[other];
                if(f.nativePair&&!f.suspended&&replacement.down&&replacement.gripFresh&&replacement.valid&&replacement.available)
                    refreshed=a.Read(held_);
                if(refreshed&&a.CanTakeOver(held_,f,other,config)){
                    hand_=other;upTick_=0;stats_.ownedMask=1u<<other;lastHand_=replacement.position;poseTick_=f.tick;
                }else {
                    if(f.nativePair){if(!upTick_)upTick_=f.tick;if(f.tick-upTick_<180)return;}
                    Drop(a,1);return;
                }
            }
            else upTick_=0;
            // Native inventory pauses world reads and equipment animations
            // mark the player busy. Neither is a physical grip release.
            if(f.suspended){suspended_=true;return;}
            const auto& owner=f.hands[hand_];
            if(!owner.available||(!refreshed&&!a.Read(held_))){Drop(a,3);return;}
            // Native paired movement owns separation, animation and collision.
            // Do not teleport its NPC or release on authored hand/root motion.
            if(f.nativePair){suspended_=false;++stats_.guides;return;}
            if(!hand.valid||!Finite(hand.position)){if(f.tick-poseTick_>200)Drop(a,4);return;}
            if(suspended_){offset_=held_.root-hand.position;lastHand_=hand.position;poseTick_=f.tick;suspended_=false;}
            if(Length(hand.position-lastHand_)>.65f||Length(Flat(f.playerPosition-held_.root))>config.breakDistance||
               ContactDistance(held_,hand.position)>1.2f){Drop(a,5);return;}
            lastHand_=hand.position;poseTick_=f.tick;
            V target=hand.position+offset_;target.y=held_.root.y;
            auto lead=Flat(target-held_.root);const auto length=Length(lead);
            // A blocked step or an NPC animation must not act like grip-up.
            // Keep guidance bounded; hard physical separation above still
            // releases rather than dragging an NPC remotely through a wall.
            if(length>config.maxLead)target=held_.root+lead*(config.maxLead/length);
            if(!a.Guide(held_,target)){Drop(a,7);return;}
            if(!a.Read(held_)){Drop(a,3);return;}
            // Rebase the contact after collision/navigation clipped the step.
            // Otherwise a 20 cm discrepancy releases on ordinary thresholds.
            if(Length(Flat(hand.position+offset_-held_.root))>.10f)offset_=held_.root-hand.position;
            ++stats_.guides;return;
        }
        if(f.suspended){preparing_[0]=preparing_[1]={};return;}
        for(int h=0;h<2;++h){
            const auto& hand=f.hands[h];
            if(!hand.available||!hand.valid||!hand.gripFresh){preparing_[h]={};continue;}
            const auto pending=preparing_[h];
            // A closed fist does not turn into a grab on approach. Only a
            // grip that already selected a captive may finish its standing transition.
            if(!pressed[h]&&(!pending.ref||f.tick-attemptTick_[h]<100))continue;
            attemptTick_[h]=f.tick;
            preparing_[h]={};
            Actor actor{};
            if(!a.Find(f,h,config,actor)||!CanGrab(actor,f,h,config)||
               (pending.ref&&(pending.ref!=actor.ref||pending.object!=actor.object||pending.model!=actor.model||pending.scene!=actor.scene))){
                ++stats_.rejected;continue;
            }
            if(!a.Begin(actor,h)){
                if(a.Preparing(actor))preparing_[h]=actor;
                ++stats_.rejected;continue;
            }
            preparing_[0]=preparing_[1]={};
            held_=actor;hand_=h;offset_=actor.root-hand.position;lastHand_=hand.position;poseTick_=f.tick;
            stats_.ownedMask=1u<<h;stats_.ref=actor.ref;stats_.reason=0;++stats_.grabs;break;
        }
    }
};
}
