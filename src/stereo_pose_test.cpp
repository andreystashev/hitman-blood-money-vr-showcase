#include "stereo_pose.hpp"
#include <cassert>
#include <cstdint>
#include <cstdio>
struct Pose {float hand[3],eye[3];};
int main(){
    StereoPose::Latch<Pose> latch;
    Pose left{{1,2,3},{4,5,6}},right{{7,8,9},{10,11,12}};
    assert(!latch.Resolve({10,0,true},47,1,100,left));
    assert(latch.Resolve({10,1,true},47,1,111,right));
    assert(right.hand[0]==1&&right.eye[2]==6); // Eye separation is applied after the shared central view.
    right.hand[0]=20;assert(latch.Resolve({10,1,true},47,1,120,right)&&right.hand[0]==1);
    right.hand[0]=30;assert(!latch.Resolve({11,0,true},47,1,125,right)&&right.hand[0]==30);
    right.hand[0]=40;assert(!latch.Resolve({11,1,true},47,2,130,right)&&right.hand[0]==40); // Recenter.
    right.hand[0]=50;assert(!latch.Resolve({11,1,true},48,2,135,right)&&right.hand[0]==50); // Player change.
    right.hand[0]=60;assert(!latch.Resolve({11,1,true},48,2,211,right)&&right.hand[0]==60); // Lost Present.
    assert(!latch.Resolve({11,0,false},48,2,215,right));
    right.hand[0]=70;assert(!latch.Resolve({11,1,true},48,2,220,right)&&right.hand[0]==70); // Menu/tracking recovery.
    assert(!latch.Resolve({0,0,true},48,2,225,right));
    right.hand[0]=80;assert(!latch.Resolve({12,1,true},48,2,230,right)&&right.hand[0]==80); // First eye may be right.
    right.hand[0]=90;assert(latch.Resolve({12,0,true},48,2,235,right)&&right.hand[0]==80);
    StereoPose::Latch<Pose> wrap;const std::uint32_t before=0xfffffff0u;
    assert(!wrap.Resolve({1,0,true},47,1,before,left));
    assert(wrap.Resolve({1,1,true},47,1,8,right));
    std::puts("Stereo physical pose: paired head/wrists, frame advance, identity, recenter, missing capture, menu recovery and clock wrap PASS.");
}
