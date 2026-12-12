#include "prop_grab_logic.hpp"
#include <cassert>
#include <cstdio>
using namespace PropGrip;
struct Fake:Adapter {
    Token token{71,101,201,301};Pose pose{};bool held=false,alive=true,available=true;
    unsigned holds=0,drops=0,moves=0;ThrowMotion::Vec speed{};Pose old{};
    bool Find(const Frame& f,int h,Token& t,Pose& p)override{if(!alive||held||!available||Distance(pose,f.hands[h].pose)>f.scale*f.scale*f.radius*f.radius)return false;t=token;p=pose;return true;}
    bool Hold(const Token&)override{held=true;++holds;return true;}
    bool Read(const Token&,Pose& p)override{p=pose;return alive&&held;}
    bool Move(const Token&,const Pose& p)override{if(!alive||!held)return false;pose=p;++moves;return true;}
    bool Release(const Token&,const Pose&,const Pose& previous,ThrowMotion::Vec v,float)override{if(!alive)return false;held=false;speed=v;old=previous;++drops;return true;}
};
Frame Ready(){Frame f;f.player=1;f.generation=f.calibration=1;f.tick=100;f.enabled=f.gameplay=f.focused=true;
    for(auto& h:f.hands)h.valid=h.available=true;return f;}
void Tick(Engine& e,Frame& f,Fake& a){f.tick+=10;e.Tick(f,a);}
int main(){
    {Engine e;Fake a;auto f=Ready();a.pose.position[0]=10;
        f.hands[0].down=true;Tick(e,f,a);assert(!e.Snapshot().ownedMask); // Neutral arm required.
        f.hands[0].down=false;Tick(e,f,a);f.hands[0].down=true;Tick(e,f,a);
        assert(e.Snapshot().ownedMask==1&&a.holds==1&&a.pose.position[0]==10);
        const float turn[]{0,0,1,0,1,0,-1,0,0};std::memcpy(f.hands[0].pose.basis,turn,36);f.hands[0].pose.position[0]=20;Tick(e,f,a);
        assert(std::fabs(a.pose.position[0]-20)<.001&&std::fabs(a.pose.position[2]-10)<.001&&Good(a.pose));
        f.hands[0].down=false;Tick(e,f,a);assert(!e.Snapshot().ownedMask&&!a.held&&a.drops==1);
    }
    {Engine e;Fake a;auto f=Ready();Tick(e,f,a);f.hands[0].down=true;Tick(e,f,a);
        for(int i=0;i<7;++i){f.hands[0].pose.position[0]+=2;Tick(e,f,a);}f.hands[0].down=false;Tick(e,f,a);
        assert(a.speed.x>1&&a.speed.x<4); // Motion history produces an actual toss.
        f.hands[0].down=true;Tick(e,f,a);assert(a.holds==2); // Released prop can be caught again.
        f.focused=false;Tick(e,f,a);assert(!a.held&&a.speed.x==0); // Tracking/focus loss never throws.
    }
    {Engine e;Fake a;auto f=Ready();Tick(e,f,a);f.hands[1].down=true;Tick(e,f,a);
        f.hands[0].down=true;f.hands[0].pose.position[0]=5;Tick(e,f,a);
        assert(e.Snapshot().ownedMask==1&&e.Snapshot().transfers==1&&a.holds==1&&a.drops==0);
        f.hands[1].down=false;Tick(e,f,a);assert(e.Snapshot().ownedMask==1);
        f.hands[0].available=false;Tick(e,f,a);assert(!a.held); // Native item takeover frees prop.
    }
    for(int reason=0;reason<5;++reason){Engine e;Fake a;auto f=Ready();Tick(e,f,a);f.hands[0].down=true;Tick(e,f,a);
        if(reason==0)f.tick+=200;if(reason==1)++f.calibration;if(reason==2)++f.generation;
        if(reason==3)f.gameplay=false;if(reason==4)f.enabled=false;
        Tick(e,f,a);assert(!e.Snapshot().ownedMask&&!a.held);
    }
    {Engine e;Fake a;auto f=Ready();Tick(e,f,a);f.hands[0].down=true;Tick(e,f,a);a.alive=false;Tick(e,f,a);
        assert(!e.Snapshot().ownedMask&&e.Snapshot().lost==1);Tick(e,f,a);assert(a.holds==1);
    }
    std::puts("Scene prop grip: preserved contact/rotation, throw/catch, handoff, ownership, scene/pose/focus cleanup PASS");
}
