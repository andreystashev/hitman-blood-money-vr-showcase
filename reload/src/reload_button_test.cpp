#include "reload_button.hpp"
#include <cassert>
#include <cstdio>
int main(){
    using ReloadButton::Gesture;
    Gesture button;
    auto tick=[&](bool down,unsigned now,bool blocked=false,bool fresh=true){return button.Tick(10,20,true,fresh,down,blocked,now);};
    assert(!tick(true,100).mechanism); // Already held on startup needs neutral.
    tick(false,110);auto press=tick(true,120);assert(!press.eject&&!press.mechanism);
    assert(!tick(true,200).mechanism);auto tap=tick(false,250);assert(tap.eject&&!tap.mechanism);
    assert(!tick(false,251).eject);
    tick(true,300);assert(!tick(true,479).mechanism);assert(tick(true,480).mechanism);
    assert(tick(true,600).mechanism);auto release=tick(false,610);assert(!release.eject&&!release.mechanism);
    tick(true,700);assert(!tick(false,900).eject); // Long press with no intermediate frame is still not a tap.
    tick(true,1000);tick(true,1050,true);assert(!tick(true,1200).mechanism);assert(!tick(false,1210).eject);
    tick(true,1300);tick(true,1350,false,false);assert(!tick(true,1550).mechanism);assert(!tick(false,1560).eject);
    tick(true,1600);assert(tick(false,1650).eject); // Neutral restored normal operation.
    tick(true,1660);assert(!tick(false,1680,true).eject); // A confirmation can consume the release frame too.
    tick(true,1700);assert(!button.Tick(11,20,true,true,true,false,1900).mechanism);
    assert(!button.Tick(11,20,true,true,false,false,1910).eject);
    button.Tick(11,20,true,true,true,false,1920);
    assert(!button.Tick(11,21,true,true,true,false,2200).mechanism); // New weapon lifetime cannot inherit a hold.
    button.Tick(11,21,true,true,false,false,2210);
    assert(!button.Tick(11,21,true,true,true,true,2220).mechanism);
    assert(!button.Tick(11,21,true,true,false,false,2250).eject); // Stored-item draw consumes the whole press.
    Gesture legacy;legacy.Tick(1,1,false,true,false,false,10);
    assert(legacy.Tick(1,1,false,true,true,false,20).eject);
    assert(!legacy.Tick(1,1,false,true,true,false,300).eject);
    assert(!legacy.Tick(1,1,false,true,false,false,310).eject);
    Gesture wrap;wrap.Tick(1,1,true,true,false,false,0xffffff00u);
    wrap.Tick(1,1,true,true,true,false,0xfffffff0u);
    assert(wrap.Tick(1,1,true,true,true,false,0xb0u).mechanism);
    assert(!wrap.Tick(1,1,true,true,false,false,0xc0u).eject);
    std::puts("Reload button: separate tap/hold, blocked gestures, tracking loss and identity changes PASS");
}
