#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include "item_policy.hpp"

namespace PhysicalMeleeLogic {
constexpr unsigned MaxPoints=25;
constexpr unsigned WeaponSections=5;
struct V {float x=0,y=0,z=0;};
inline V operator+(V a,V b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline V operator-(V a,V b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline V operator*(V a,float s){return {a.x*s,a.y*s,a.z*s};}
inline float Dot(V a,V b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline float Length(V a){return std::sqrt(Dot(a,a));}
inline bool Finite(V a){return std::isfinite(a.x)&&std::isfinite(a.y)&&std::isfinite(a.z)&&std::fabs(a.x)<1e7f&&std::fabs(a.y)<1e7f&&std::fabs(a.z)<1e7f;}
constexpr int FistType=-47;
constexpr unsigned FistRef(unsigned hand){return 0xfffffff0u+hand;}
enum class Family {None,Blade,Hammer,Bat,Heavy,Fist,GunButt};
inline Family Weapon(int type){
    if(ItemPolicy::Firearm(type)||ItemPolicy::Briefcase(type)||ItemPolicy::CakeContainer(type)||ItemPolicy::ServingTray(type))
        return Family::GunButt;
    switch(type){
    case FistType:return Family::Fist;
    case 0x28:case 0x29:case 0x2A:case 0x2B:case 0x30:case 0x31:case 0x32:case 0x37:case 0x38:
    case 0x39:case 0x3C:case 0xBB:case 0xBC:case 0xC8:case 0xEA:case 0xEB:case 0x11D:case 0x13D:case 0x13F:return Family::Blade;
    case 0xC9:case 0x13C:return Family::Hammer;
    case 0x25:case 0x3B:case 0x139:return Family::Bat;
    case 0x27:case 0x2E:case 0xCA:case 0x13A:case 0x13B:case 0x13E:return Family::Heavy;
    default:return Family::None;
    }
}
enum class Region {Unknown,Torso,Head,Face,Hand,Arm,Leg};
// Supported EXE table 7F2BB8: 1 torso, 2 head, 3 face, 4/7 hand,
// 5/8 arm, 6/9 leg. 50CE30 returns this byte plus front/back in the high byte.
inline Region BodyPart(unsigned value){
    switch(value&255u){case 1:return Region::Torso;case 2:return Region::Head;case 3:return Region::Face;
    case 4:case 7:return Region::Hand;case 5:case 8:return Region::Arm;case 6:case 9:return Region::Leg;default:return Region::Unknown;}
}
struct Config {float minimumSpeed=1.15f,resetSpeed=.45f,minimumTravel=.065f,baseDamage=5.f,maximumDamage=30.f,contactRadius=.015f;};
inline float Damage(const Config& c,Family family,Region region,V physicalVelocity){
    const float speed=Length(physicalVelocity);
    if(!Finite(physicalVelocity)||!std::isfinite(speed)||!std::isfinite(c.minimumSpeed)||c.minimumSpeed<=0||
       !std::isfinite(c.baseDamage)||c.baseDamage<=0||!std::isfinite(c.maximumDamage)||c.maximumDamage<1||
       speed<c.minimumSpeed||speed>12||family==Family::None||region==Region::Unknown)return 0;
    const float part=region==Region::Head||region==Region::Face?2.8f:region==Region::Torso?1.f:region==Region::Arm?.5f:region==Region::Leg?.65f:.35f;
    const float tool=family==Family::Hammer?1.25f:family==Family::Bat?1.15f:family==Family::Blade?1.1f:family==Family::Fist?.55f:1.f;
    const bool head=region==Region::Head||region==Region::Face;
    const float overhead=head&&family!=Family::Blade?1.f+.2f*std::max(0.f,-physicalVelocity.y)/speed:1.f;
    // Sensor spikes / very fast swings must not turn every limb hit lethal.
    // The native receiver rounds damage to an integer; retain a one-HP scratch.
    const float maximum=family==Family::Fist?std::min(c.maximumDamage,2.f):family==Family::GunButt?std::min(c.maximumDamage,3.f):c.maximumDamage;
    return std::clamp(c.baseDamage*(std::min(speed,4.5f)*std::min(speed,4.5f)/10.24f)*part*tool*overhead,1.f,maximum);
}
// Engine-provided model-local bound centre and half extents, in metres.
// Choose the end farthest from the actual gripping wrist, not a hardcoded
// controller axis. Diagonal blades follow centre-to-grip direction in the wide
// axes of the mesh. Only the configured small margin expands the tight box.
inline unsigned StrikePoints(V centre,V half,V grip,V (&out)[MaxPoints],float radius=.015f,bool bothEnds=false){
    if(!Finite(centre)||!Finite(half)||!Finite(grip)||half.x<0||half.y<0||half.z<0||!std::isfinite(radius)||radius<0||radius>.03f)return 0;
    const float dims[3]{half.x,half.y,half.z};unsigned axis=0;
    for(unsigned i=1;i<3;++i)if(dims[i]>dims[axis])axis=i;
    if(dims[axis]<.025f||dims[axis]>.9f||Length(centre-grip)>1.5f)return 0;
    const float c[3]{centre.x,centre.y,centre.z},g[3]{grip.x,grip.y,grip.z};
    const float sign=g[axis]>c[axis]?-1.f:1.f;
    float direction[3]{},extent=1e6f;
    if(bothEnds){
        // The grip is below the bore. A diagonal from it hits the sides
        // of the bounding box early and truncates the muzzle and stock.
        direction[axis]=1;extent=dims[axis];
    }else{
        for(unsigned a=0;a<3;++a)if(dims[a]>=dims[axis]*.2f)direction[a]=c[a]-g[a];
        if(std::fabs(direction[axis])<.01f)direction[axis]=sign*dims[axis];
        for(unsigned a=0;a<3;++a)if(std::fabs(direction[a])>.0001f)extent=std::min(extent,dims[a]/std::fabs(direction[a]));
    }
    const float length=Length({direction[0],direction[1],direction[2]});if(length<.0001f)return 0;
    unsigned n=0;
    for(float sample:{.05f,.28f,.52f,.76f,1.f}){float p[3]{};const float t=bothEnds?(sample-.05f)/.95f*2-1:sample;
        const float tip=t==1.f?radius:t==-1.f?-radius:0.f;
        for(unsigned a=0;a<3;++a)p[a]=c[a]+direction[a]*(extent*t+tip/length);
        out[n++]={p[0],p[1],p[2]};
        for(unsigned a=0;a<3;++a)if(a!=axis){
            const float offset=std::min(dims[a]*.65f,.035f)+radius;
            const float old=p[a];p[a]=std::min(c[a]+dims[a]+radius,old+offset);out[n++]={p[0],p[1],p[2]};
            p[a]=std::max(c[a]-dims[a]-radius,old-offset);out[n++]={p[0],p[1],p[2]};p[a]=old;
            if(n>=MaxPoints)return n;
        }
    }
    return n;
}
struct Hand {std::uint32_t ref=0,tick=0;int type=-1;bool valid=false,gripping=false;unsigned count=0;
    V world[MaxPoints]{},tracking[MaxPoints]{},wrist{},wristFromHead{};
    V wristAxes[3]{};bool wristOriented=false;
};
struct Frame {std::uintptr_t player=0;std::uint64_t generation=0;std::uint32_t calibration=0,gameFrame=0,tick=0;bool allowed=false;Hand hands[2]{};};
struct Contact {bool hit=false;float fraction=1;std::uint32_t actor=0,ticket=0;Region region=Region::Unknown;V point{};};
struct Impact {unsigned hand=0;std::uint32_t weapon=0;int type=-1;Contact contact{};V velocity{};float speed=0,damage=0;};
struct Adapter {virtual ~Adapter()=default;virtual Contact Cast(unsigned hand,V from,V to)=0;virtual bool Apply(const Impact&)=0;};
struct Outcome {unsigned swings=0,hits=0,blocked=0,rejected=0;float speed=0,damage=0;Region region=Region::Unknown;};
class Engine {
    struct History {
        Hand last{};
        bool initialized=false,latched=false,stroke=false,swept=false,useTip=false,withdrawing=false;
        float travel=0,peak=0;
        std::uint32_t quiet=0,impactTick=0,strokeTick=0;
        unsigned impactSample=0,strokeSamples=0;
        V impactTracking{},impactVelocity{},strokeStart[MaxPoints]{},trackingStart[MaxPoints]{};
        V wristStart{},relativeStart{},direction{},lever{},withdrawalDirection{};
    };
    struct Drive {
        V point{},relative{},step{};
        float absoluteSpeed=0,relativeSpeed=0,speed=0;
    };
    History hands[2]{};std::uintptr_t player=0;std::uint64_t generation=0;std::uint32_t calibration=0,lastFrame=0;bool haveFrame=false;
    static bool Blunt(Family family){return family==Family::Fist||family==Family::GunButt;}
    static void Interrupt(History& state,std::uint32_t now){
        // A skipped render or arbitration frame breaks the sweep, not the
        // recovery of a strike already spent by the same hand.
        if(state.latched&&Blunt(Weapon(state.last.type))&&now-state.last.tick<=300){
            state.initialized=false;state.stroke=false;state.quiet=0;
        }else state={};
    }
    static V WeaponLever(const Hand& hand){
        if(!hand.wristOriented)return {};
        V lever{};
        for(unsigned i=0;i<hand.count;i+=5){
            const auto offset=hand.tracking[i]-hand.wrist;
            if(Dot(offset,offset)>Dot(lever,lever))lever=offset;
        }
        const float length=Length(lever);
        if(length<.12f)return {};
        lever=lever*std::min(1.f,.55f/length);
        return {Dot(lever,hand.wristAxes[0]),Dot(lever,hand.wristAxes[1]),Dot(lever,hand.wristAxes[2])};
    }
    static V TipOffset(const Hand& hand,V lever){
        return hand.wristAxes[0]*lever.x+hand.wristAxes[1]*lever.y+hand.wristAxes[2]*lever.z;
    }
    static Drive Measure(const Hand& before,const Hand& next,V oldTip,V tip,unsigned elapsed){
        Drive drive{};
        drive.point=next.wrist+tip;drive.relative=next.wristFromHead+tip;
        drive.step=drive.point-(before.wrist+oldTip);
        const float length=Length(drive.step);
        if(length<.0001f)return drive;
        drive.absoluteSpeed=length*1000.f/elapsed;
        const auto relativeStep=drive.relative-(before.wristFromHead+oldTip);
        drive.relativeSpeed=Dot(relativeStep,drive.step)*(1000.f/(elapsed*length));
        // A head dip can accompany a genuine swing. Require relative motion
        // too, but do not discard the controller's own speed whenever the
        // head follows some of its trajectory.
        drive.speed=std::min(drive.absoluteSpeed,std::max(0.f,drive.relativeSpeed)+.35f*drive.absoluteSpeed);
        return drive;
    }
    static void BeginStroke(History& state,const Hand& before){
        state.stroke=true;state.swept=false;state.strokeTick=before.tick;state.strokeSamples=0;state.peak=0;
        for(unsigned i=0;i<before.count;++i){
            state.strokeStart[i]=before.world[i];
            state.trackingStart[i]=before.tracking[i];
        }
    }
    bool DeliberateStrike(History& state,const Hand& before,const Hand& next,unsigned elapsed){
        const bool weapon=Weapon(next.type)==Family::GunButt;
        const auto wrist=Measure(before,next,{},{},elapsed);
        const bool canUseTip=before.wristOriented&&next.wristOriented&&Dot(state.lever,state.lever)>0;
        const auto oldTip=canUseTip?TipOffset(before,state.lever):V{};
        const auto newTip=canUseTip?TipOffset(next,state.lever):V{};
        const auto tip=canUseTip?Measure(before,next,oldTip,newTip,elapsed):Drive{};
        if(wrist.absoluteSpeed>12||Length(wrist.step)>.5f||
           Length(next.wristFromHead-before.wristFromHead)>.5f){
            Interrupt(state,next.tick);return false;
        }

        if(state.latched){
            if(state.useTip&&!canUseTip){state.quiet=0;return false;}
            const auto& drive=state.useTip?tip:wrist;
            const V withdrawal=drive.point-state.impactTracking;
            const float along=Dot(withdrawal,state.impactVelocity);
            if(along>0)state.impactTracking=state.impactTracking+state.impactVelocity*along;
            const bool clear=along<=-.065f||(along<=.025f&&Length(withdrawal)>=.12f);
            const bool sweptClear=weapon&&next.tick-state.impactTick>=160&&along<=.025f&&Length(withdrawal)>=.14f;
            if(sweptClear){
                state.latched=false;state.stroke=false;state.quiet=0;
                const auto length=Length(drive.step);
                state.withdrawing=length>.001f;
                if(state.withdrawing)state.withdrawalDirection=drive.step*(1/length);
            }else if(clear&&drive.absoluteSpeed<config.resetSpeed&&std::fabs(drive.relativeSpeed)<config.resetSpeed){
                if(!state.quiet)state.quiet=next.tick;
                if(next.tick-state.quiet>=65&&next.tick-state.impactTick>=190){
                    state.latched=false;state.stroke=false;state.quiet=0;
                }
            }else state.quiet=0;
            return false;
        }

        const auto& current=state.useTip?tip:wrist;
        if(state.withdrawing){
            if(current.speed>config.resetSpeed&&Dot(state.withdrawalDirection,current.step)>.55f*Length(current.step))return false;
            state.withdrawing=false;
        }
        const bool reverse=Dot(state.direction,current.step)<-.15f*Length(current.step);
        if(!state.stroke||next.tick-state.strokeTick>180||reverse||(state.useTip&&!canUseTip)){
            state.stroke=false;
            state.useTip=canUseTip&&tip.speed>wrist.speed&&tip.absoluteSpeed<=12;
            const auto& drive=state.useTip?tip:wrist;
            if(drive.speed<.55f||drive.relativeSpeed<(weapon?.23f:.30f))return false;
            BeginStroke(state,before);
            const auto offset=state.useTip?oldTip:V{};
            state.wristStart=before.wrist+offset;
            state.relativeStart=before.wristFromHead+offset;
            state.direction=drive.step*(1.f/Length(drive.step));
        }
        const auto& drive=state.useTip?tip:wrist;
        if(drive.absoluteSpeed>12||Length(drive.step)>.5f||drive.speed<.35f||drive.relativeSpeed<.20f){
            state.stroke=false;return false;
        }
        ++state.strokeSamples;
        state.peak=std::max(state.peak,drive.speed);
        const float travel=weapon?std::max(.037f,config.minimumTravel*.64f):std::max(.055f,config.minimumTravel);
        const float progress=Dot(drive.point-state.wristStart,state.direction);
        const float relative=Dot(drive.relative-state.relativeStart,state.direction);
        const float speed=weapon?config.minimumSpeed:std::max(config.minimumSpeed,1.35f);
        // A quick jab can cross the target between two samples. Require a
        // stronger impulse to qualify it than a continuous two-sample swing.
        const bool quickJab=weapon&&state.peak>=std::max(speed*1.45f,2.1f)&&Length(drive.step)<=.12f&&relative>=travel*.65f;
        return (state.strokeSamples>=2||quickJab)&&state.peak>=speed&&
            progress>=travel&&relative>=.45f*travel&&progress*1000.f/(next.tick-state.strokeTick)>=.75f;
    }

public:
    Config config{};
    void Reset(){hands[0]={};hands[1]={};player=0;generation=0;calibration=0;haveFrame=false;}
    Outcome Tick(const Frame& frame,Adapter& adapter){
        Outcome result{};
        if(!frame.player){Reset();return result;}
        if(player!=frame.player||generation!=frame.generation||calibration!=frame.calibration){Reset();player=frame.player;generation=frame.generation;calibration=frame.calibration;}
        if(!frame.allowed){
            for(auto& state:hands)Interrupt(state,frame.tick);
            haveFrame=false;return result;
        }
        if(haveFrame&&lastFrame==frame.gameFrame)return result;haveFrame=true;lastFrame=frame.gameFrame;
        for(unsigned h=0;h<2;++h){const auto& next=frame.hands[h];auto& state=hands[h];
            const auto family=Weapon(next.type);
            const bool blunt=Blunt(family);
            const bool weapon=family==Family::GunButt;
            if(next.ref&&(state.last.ref!=next.ref||state.last.type!=next.type))state={};
            if(!next.valid||!next.gripping||!next.ref||!next.count||next.count>MaxPoints||family==Family::None||
               frame.tick-next.tick>100||(h==0&&next.ref==frame.hands[1].ref)){
                Interrupt(state,frame.tick);continue;
            }
            bool finite=!blunt||(Finite(next.wrist)&&Finite(next.wristFromHead));
            for(unsigned i=0;i<next.count;++i)finite=finite&&Finite(next.world[i])&&Finite(next.tracking[i]);
            if(!finite){Interrupt(state,frame.tick);++result.rejected;continue;}
            if(!state.initialized||state.last.count!=next.count){
                if(!state.latched)state.lever=WeaponLever(next);
                state.initialized=true;state.stroke=false;state.last=next;continue;
            }
            const auto elapsed=next.tick-state.last.tick;if(!elapsed)continue;
            const auto before=state.last;state.last=next;
            if(elapsed>100){Interrupt(state,frame.tick);++result.rejected;continue;}
            const bool deliberate=blunt&&DeliberateStrike(state,before,next,elapsed);
            if(blunt&&!state.stroke)continue;
            float speed=0,travel=0,worldStep=0;V velocity[MaxPoints]{};
            for(unsigned i=0;i<next.count;++i){const V d=next.tracking[i]-before.tracking[i];velocity[i]=d*(1000.f/elapsed);
                speed=std::max(speed,Length(velocity[i]));travel=std::max(travel,Length(d));worldStep=std::max(worldStep,Length(next.world[i]-before.world[i]));}
            // The raw wrist/tip drive already bounds blunt swing speed. A
            // faster point elsewhere on a long barrel must not cancel it.
            if((!blunt&&speed>12)||travel>.5f||worldStep>.7f){
                Interrupt(state,frame.tick);++result.rejected;continue;
            }
            if(blunt){
                if(!deliberate)continue;
            }else{
                if(state.latched&&next.tick-state.impactTick>=180){
                    const auto i=state.impactSample;const float currentSpeed=Length(velocity[i]),priorSpeed=Length(state.impactVelocity);
                    if(Length(next.tracking[i]-state.impactTracking)>=.10f&&currentSpeed>=config.minimumSpeed&&
                       Dot(velocity[i],state.impactVelocity)<-.35f*currentSpeed*priorSpeed){state.latched=false;state.travel=0;state.stroke=false;}
                }
                if(speed<config.resetSpeed){if(!state.quiet)state.quiet=next.tick;
                    if(next.tick-state.quiet>=110&&next.tick-state.impactTick>=220){state.latched=false;state.travel=0;state.stroke=false;}}
                else state.quiet=0;
                if(speed<config.minimumSpeed){if(!state.latched){state.travel=0;state.stroke=false;}continue;}
                if(!state.stroke)BeginStroke(state,before);
                state.travel+=travel;
                if(state.latched||state.travel<config.minimumTravel)continue;
            }
            Contact best{};unsigned sample=0;bool swept=false,blocked=false;
            for(unsigned i=0;i<next.count;++i){
                // Include the lead-in on the first eligible frame. The first
                // contact can occur before the controller finishes accelerating.
                const auto from=state.swept?before.world[i]:state.strokeStart[i];
                if(blunt){
                    const V delta=next.tracking[i]-(state.swept?before.tracking[i]:state.trackingStart[i]);
                    const float distance=Length(delta);
                    if(distance<(state.swept?.003f:.018f)||Length(next.world[i]-from)<.002f)continue;
                    const float ms=state.swept?elapsed:next.tick-state.strokeTick;
                    const float contactSpeed=std::clamp(std::max(distance*1000.f/ms,state.peak*.75f),config.minimumSpeed+.001f,11.99f);
                    velocity[i]=delta*(contactSpeed/distance);
                }else if(Length(velocity[i])<config.minimumSpeed||Length(next.world[i]-before.world[i])<.0005f)continue;
                const auto hit=adapter.Cast(h,from,next.world[i]);swept=true;
                if(blunt&&hit.actor&&hit.region==Region::Unknown)continue;
                if(weapon&&hit.hit&&!hit.actor){blocked=true;continue;}
                if(hit.hit&&std::isfinite(hit.fraction)&&hit.fraction>=0&&hit.fraction<=1&&(!best.hit||hit.fraction<best.fraction)){
                    best=hit;sample=i;
                }
            }
            state.swept=state.swept||swept;
            // Parallel point sweeps can leave gaps along a long barrel.
            // Check the occupied span too, once the controller has swung.
            if(weapon&&!best.hit&&next.count==MaxPoints){
                for(unsigned i=0;i<MaxPoints-WeaponSections;i+=WeaponSections){
                    const unsigned j=i+WeaponSections;
                    const unsigned moving=Length(velocity[i])>Length(velocity[j])?i:j;
                    if(Length(velocity[moving])<config.minimumSpeed)continue;
                    const auto contact=adapter.Cast(h,next.world[i],next.world[j]);
                    if(contact.hit&&contact.actor&&contact.region!=Region::Unknown){best=contact;sample=moving;break;}
                }
            }
            if(!best.hit){if(blocked)++result.blocked;continue;}
            const auto latch=[&]{
                state.latched=true;state.impactTick=next.tick;
                if(blunt)state.stroke=false;
                state.impactSample=sample;
                state.impactTracking=blunt?next.wrist+(state.useTip?TipOffset(next,state.lever):V{}):next.tracking[sample];
                state.impactVelocity=blunt?state.direction:velocity[sample];
            };
            ++result.swings;
            if(!weapon)latch();
            if(!best.actor||!Finite(best.point)){++result.blocked;continue;}
            const float damage=Damage(config,family,best.region,velocity[sample]);
            if(damage<=0){++result.rejected;continue;}
            Impact impact{h,next.ref,next.type,best,velocity[sample],Length(velocity[sample]),damage};
            if(adapter.Apply(impact)){if(weapon)latch();++result.hits;result.speed=impact.speed;result.damage=damage;result.region=best.region;}
            else ++result.rejected;
        }
        return result;
    }
};
}
