#pragma once
#include <algorithm>
#include <cstdint>
namespace ShotSlide {
// Visual only. The caller supplies confirmed native shot deltas, never trigger
// presses or reload ammo commands. Manual grip always takes priority.
struct Cycle {
    std::uint64_t weapon=0,generation=0,born=0;
    bool active=false;
    float Tick(std::uint64_t id,std::uint64_t epoch,std::uint64_t now,bool gameplay,
               int shots,bool held,float manual){
        if(id!=weapon||epoch!=generation||!gameplay){weapon=id;generation=epoch;active=false;}
        if(!gameplay)return 0;
        if(shots>0&&!held){born=now;active=true;}
        if(held){active=false;return std::clamp(manual,0.f,1.f);}
        if(!active)return std::clamp(manual,0.f,1.f);
        const auto age=now>=born?now-born:1000;
        if(age>=110){active=false;return std::clamp(manual,0.f,1.f);}
        // Begin after observing FireRound: expose recoil on the first frame,
        // reach full rear travel at 18 ms, then close over 92 ms.
        const float pull=age<18?.35f+.65f*float(age)/18.f:1.f-float(age-18)/92.f;
        return std::max(std::clamp(manual,0.f,1.f),pull);
    }
};
}
