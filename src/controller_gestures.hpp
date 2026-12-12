#pragma once
#include <cstdint>
// A short right-stick tap toggles the wheel in gameplay or cycles observer
// views during scripted actions. A long press recenters.
// Holding both sticks opens VR options and consumes the individual gestures.
namespace ControllerGestures {
struct Result { bool rightTap=false,recenter=false,options=false; };
class Engine {
    bool armed_=false,right_=false,chord_=false,long_=false,chordFired_=false;
    std::uint32_t rightAt_=0,chordAt_=0;
public:
    void Reset(){*this=Engine{};}
    Result Tick(bool left,bool right,bool allowed,std::uint32_t now) {
        Result out{};
        if(!allowed){Reset();return out;}
        if(!armed_){if(!left&&!right)armed_=true;return out;}
        if(left&&right) {
            if(!chord_){chord_=true;chordAt_=now;chordFired_=false;}
            if(!chordFired_&&now-chordAt_>=650){out.options=true;chordFired_=true;}
            long_=true;
        } else if(chord_){
            // Rearm only after BOTH buttons are released; do not leak a tap.
            if(!left&&!right){chord_=false;right_=false;long_=false;}
            return out;
        }
        if(right&&!right_){rightAt_=now;long_=left;}
        if(right&&!left&&!long_&&now-rightAt_>=650){out.recenter=true;long_=true;}
        if(!right&&right_){out.rightTap=!long_;long_=false;}
        right_=right;return out;
    }
};
}
