#pragma once
#include <array>
#include <cmath>
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace ThrowMotion {
struct Vec {float x=0,y=0,z=0;};
// Native rigid bodies transport both current and previous particles by the
// elevator displacement. Their Verlet impulse must be relative to the car;
// unattached bodies/projectiles need the inherited world velocity once.
inline Vec CarrierVelocity(Vec relative,Vec carrier,bool attached){return attached?relative:Vec{relative.x+carrier.x,relative.y+carrier.y,relative.z+carrier.z};}
inline Vec Relative(Vec hand,Vec body){return {hand.x-body.x,hand.y-body.y,hand.z-body.z};}
inline bool Finite(Vec p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
inline bool GentleRelease(Vec velocity){return Finite(velocity)&&std::hypot(std::hypot(velocity.x,velocity.y),velocity.z)<=.25f;}
struct Sample {double time=0;Vec position{};};
// Launch assistance preserves a still-hand release as a gravity drop.
inline Vec Assist(Vec velocity,float upwardGain,float maximum) {
    if(!Finite(velocity)||!std::isfinite(upwardGain)||upwardGain<=0||
       !std::isfinite(maximum)||maximum<=0)return {};
    if(velocity.y>0)velocity.y*=upwardGain;
    const float speed=std::hypot(std::hypot(velocity.x,velocity.y),velocity.z);
    if(speed>maximum){const float k=maximum/speed;velocity.x*=k;velocity.y*=k;velocity.z*=k;}
    return velocity;
}
// Cancel only part of the native integrator's downward displacement. Applying
// this before collision resolution preserves impacts, spin and floor contact.
inline float GravityCorrection(float gravity,float elapsed,float scale) {
    if(!std::isfinite(gravity)||gravity<=0||gravity>100000||
       !std::isfinite(elapsed)||elapsed<=0||elapsed>.05f||
       !std::isfinite(scale)||scale<.2f||scale>=1)return 0;
    return gravity*elapsed*elapsed*(1-scale);
}
// World positions in metres. A short regression survives a release sample at
// the end of the swing; a two-frame delta frequently reads zero at that point.
class History {
    std::array<Sample,16> samples_{};
    std::size_t count_=0;
public:
    void Reset(){count_=0;}
    void Add(double time,Vec position,bool valid=true) {
        if(!valid||!std::isfinite(time)||!Finite(position)){Reset();return;}
        if(count_){
            const auto& old=samples_[count_-1];const double dt=time-old.time;
            if(dt==0)return;
            const auto p=old.position;
            const float distance=std::hypot(std::hypot(position.x-p.x,position.y-p.y),position.z-p.z);
            if(dt<0||dt>.10||distance>float(dt)*15.f+.10f)Reset();
        }
        if(count_==samples_.size()){
            std::move(samples_.begin()+1,samples_.end(),samples_.begin());--count_;
        }
        samples_[count_++]={time,position};
    }
    Vec Velocity(double now,float minimum=.2f,float maximum=10.f,float gain=1.f,double window=.08) const {
        if(count_<2||!std::isfinite(now)||now<samples_[count_-1].time-1e-8||now-samples_[count_-1].time>.05||
           !std::isfinite(minimum)||minimum<0||!std::isfinite(maximum)||maximum<=0||
           !std::isfinite(gain)||gain<=0)return {};
        now=std::max(now,samples_[count_-1].time);
        std::size_t first=count_-1;
        while(first&&now-samples_[first-1].time<=window) --first;
        const auto n=count_-first;if(n<2||samples_[count_-1].time-samples_[first].time<.008)return {};
        double mean=0,x=0,y=0,z=0;
        for(std::size_t i=first;i<count_;++i){mean+=samples_[i].time-now;x+=samples_[i].position.x;y+=samples_[i].position.y;z+=samples_[i].position.z;}
        mean/=n;x/=n;y/=n;z/=n;
        double variance=0,dx=0,dy=0,dz=0;
        for(std::size_t i=first;i<count_;++i){const double t=samples_[i].time-now-mean;variance+=t*t;
            dx+=t*(samples_[i].position.x-x);dy+=t*(samples_[i].position.y-y);dz+=t*(samples_[i].position.z-z);}
        if(variance<1e-8)return {};
        Vec result{float(dx/variance)*gain,float(dy/variance)*gain,float(dz/variance)*gain};
        const float speed=std::hypot(std::hypot(result.x,result.y),result.z);
        if(!Finite(result)||speed<minimum)return {};
        if(speed>maximum){const float scale=maximum/speed;result.x*=scale;result.y*=scale;result.z*=scale;}
        return result;
    }
    Vec ShortSwing(double now,float maximum,float minimum=.30f) const {
        if(count_<2||!std::isfinite(now)||!std::isfinite(maximum)||maximum<=0||!std::isfinite(minimum)||minimum<0)return {};
        const auto& latest=samples_[count_-1];
        if(now<latest.time||now-latest.time>.05)return {};
        auto first=count_-1;
        while(first&&now-samples_[first-1].time<=.105)--first;
        const auto net=Relative(latest.position,samples_[first].position);
        Vec swing{};
        float bestSpeed=minimum;
        for(std::size_t end=count_-1;end>0&&now-samples_[end].time<=.055;--end){
            for(std::size_t begin=end;begin>0;){
                const auto& start=samples_[--begin];
                const auto elapsed=samples_[end].time-start.time;
                if(elapsed>.06)break;
                if(elapsed<.008)continue;
                const auto moved=Relative(samples_[end].position,start.position);
                const float distance=std::hypot(moved.x,moved.y,moved.z);
                if(distance<.016f)continue;
                const auto remaining=Relative(latest.position,start.position);
                // Retain a flick that ended just before grip-up. A reversal
                // or tracking spike must not become a throw in either direction.
                const float progress=moved.x*remaining.x+moved.y*remaining.y+moved.z*remaining.z;
                const float overall=moved.x*net.x+moved.y*net.y+moved.z*net.z;
                const float speed=distance/float(elapsed);
                if(progress<.7f*distance*distance||overall<.5f*distance*distance||speed<=bestSpeed)continue;
                bestSpeed=speed;
                const float scale=std::min(speed,maximum)/distance;
                swing={moved.x*scale,moved.y*scale,moved.z*scale};
            }
        }
        return swing;
    }
};
class RotationHistory {
    History axes_[3];
public:
    void Reset(){for(auto& h:axes_)h.Reset();}
    void Add(double time,const float basis[9],bool valid){
        for(unsigned i=0;i<3;++i)axes_[i].Add(time,{basis[i*3],basis[i*3+1],basis[i*3+2]},valid);
    }
    Vec Velocity(double now,const float basis[9])const{
        Vec omega{};
        for(unsigned i=0;i<3;++i){const auto v=axes_[i].Velocity(now,0,100,1,.10);const auto* a=basis+i*3;
            omega.x+=(a[1]*v.z-a[2]*v.y)*.5f;omega.y+=(a[2]*v.x-a[0]*v.z)*.5f;omega.z+=(a[0]*v.y-a[1]*v.x)*.5f;}
        const float speed=std::hypot(std::hypot(omega.x,omega.y),omega.z);
        if(!Finite(omega))return {};if(speed>20){const float k=20/speed;omega.x*=k;omega.y*=k;omega.z*=k;}return omega;
    }
};
inline void PreviousRotation(const float basis[9],Vec omega,float elapsed,float previous[9]){
    const float speed=std::hypot(std::hypot(omega.x,omega.y),omega.z);
    if(!Finite(omega)||speed<.001f||!std::isfinite(elapsed)||elapsed<=0||elapsed>.05f){std::copy(basis,basis+9,previous);return;}
    const float x=omega.x/speed,y=omega.y/speed,z=omega.z/speed;
    const float angle=-speed*elapsed,c=std::cos(angle),s=std::sin(angle);
    for(unsigned i=0;i<3;++i){const auto* a=basis+i*3;const float dot=x*a[0]+y*a[1]+z*a[2];
        previous[i*3]=a[0]*c+(y*a[2]-z*a[1])*s+x*dot*(1-c);
        previous[i*3+1]=a[1]*c+(z*a[0]-x*a[2])*s+y*dot*(1-c);
        previous[i*3+2]=a[2]*c+(x*a[1]-y*a[0])*s+z*dot*(1-c);}
}
}
