#include "throw_witness_logic.hpp"
#include <cassert>
using namespace ThrowWitnessLogic;
int main(){
    const float eye[]{0,0,0},forward[]{0,0,1},front[]{0,0,10},behind[]{0,0,-10},side[]{10,0,1},high[]{0,10,1};
    assert(InView(eye,forward,front,100,.5f,.5f));
    assert(!InView(eye,forward,behind,100,.5f,.5f));
    assert(!InView(eye,forward,side,100,.5f,.5f));
    assert(!InView(eye,forward,high,100,.5f,.5f));
    assert(!InView(eye,forward,front,5,.5f,.5f));
    assert(!InView(eye,eye,front,100,.5f,.5f));
    assert(!InView(eye,forward,front,NAN,.5f,.5f));
    assert(InView(eye,forward,front,100,.5f,1));
    const float up[]{0,1,0};assert(InView(eye,up,high,100,.5f,1));
    auto ticket=[](){Ticket t;t.scene=100;t.source=1;t.item=7;t.tick=1000;t.Add({2,200});t.Add({3,300});return t;};
    Observer out[Capacity]{},impact[]{{2,200},{4,400}};
    auto t=ticket();assert(t.Confirm(100,1200,9,true,impact,2,out)==1&&out[0].ref==2);
    assert(t.Confirm(100,1201,9,true,impact,2,out)==0); // no duplicate accusation
    t=ticket();assert(t.Confirm(100,1200,9,false,impact,2,out)==0); // corpse
    t=ticket();assert(t.Confirm(200,1200,9,true,impact,2,out)==0); // scene reload
    t=ticket();assert(t.Confirm(100,16001,9,true,impact,2,out)==0); // expired throw
    t=ticket();assert(t.Confirm(100,1200,1,true,impact,2,out)==0); // self hit
    Observer recycled[]{{2,999},{3,333}};t=ticket();assert(t.Confirm(100,1200,9,true,recycled,2,out)==0);
    t=ticket();assert(t.Confirm(100,1200,2,true,impact,2,out)==0); // victim is not a witness
    t=ticket();t.Add({2,200});t.Add({1,100});t.Add({0,300});assert(t.count==2);
    t=ticket();for(unsigned i=10;i<1000;++i)t.Add({i,i*100});assert(t.count==Capacity);
    t=ticket();t.tick=0xfffffff0u;assert(t.Confirm(100,20,9,true,impact,2,out)==1);
    t=ticket();assert(t.Confirm(100,1200,9,true,nullptr,0,out)==0);
    Perception p;p.subject=1;assert(p.kind==1&&p.priority==4&&p.reason==7);
}
