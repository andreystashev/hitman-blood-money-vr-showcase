#pragma once
#include <cstdint>
#include <cmath>
namespace HeldAmmoAction {
// Require a new button press for this particular item and hand. A button held
// through pickup, a pause or a tracking gap cannot silently collect ammunition.
class Button {
    std::uint64_t item_=0;unsigned hand_=0;bool armed_=false,wasDown_=true;
public:
    bool Update(std::uint64_t item,unsigned hand,bool fresh,bool down){
        if(item!=item_||hand!=hand_){item_=item;hand_=hand;armed_=false;wasDown_=true;}
        if(!item||hand>1||!fresh){armed_=false;wasDown_=true;return false;}
        if(!down)armed_=true;
        const bool pressed=armed_&&down&&!wasDown_;wasDown_=down;return pressed;
    }
};
enum class Release {Held,World,Stow};
class GripRelease {
    std::uint32_t acquired_=0;
    bool held_=false;
    Release release_=Release::Held;
public:
    void PickedUp(std::uint32_t tick){acquired_=tick;held_=true;release_=Release::Held;}
    template<class AtShoulder> Release Update(std::uint32_t sampleTick,bool inputValid,float grip,AtShoulder atShoulder){
        // The sample authorizing pickup (or an older cached sample) cannot
        // also release it. The wrist pose is independent of the Grip input.
        if(held_&&release_==Release::Held&&inputValid&&std::int32_t(sampleTick-acquired_)>0&&
           std::isfinite(grip)&&grip>=0&&grip<=.45f)release_=atShoulder()?Release::Stow:Release::World;
        return release_;
    }
};
template<class Model,class Prepare,class Collect,class Forget>
bool CollectScene(Model& held,int& rounds,Prepare prepare,Collect collect,Forget forget){
    if(!held.ref||!prepare(held)||!collect(held.ref))return false;
    forget(held.ref);held={};rounds=0;return true;
}
}
