#include "hostage_logic.hpp"
#include <cassert>
#include <cstdio>
using namespace HostageLogic;
struct Fake:Adapter {
    Actor actor{71,101,201,301,{0,0,0},{0,0,1},{0,1.7f,0},{0,1.32f,0}};
    bool alive=true,accept=true,follow=true,preparing=false;unsigned starts=0,ends=0,moves=0;V target{};
    bool Find(const Frame& f,int h,const Config& c,Actor& a)override{a=actor;return alive&&CanGrab(a,f,h,c);}
    bool Begin(const Actor&,int)override{++starts;return accept;}
    bool Preparing(const Actor&)const override{return preparing;}
    bool Read(Actor& a)override{a=actor;return alive;}
    bool Guide(const Actor&,V goal)override{target=goal;++moves;
        if(follow){const auto delta=goal-actor.root;actor.root=goal;actor.head=actor.head+delta;actor.chest=actor.chest+delta;}return alive;}
    void End(const Actor&)override{++ends;}
};
Frame Ready(){Frame f;f.player=1;f.generation=f.calibration=1;f.tick=100;
    f.enabled=f.gameplay=f.focused=true;f.playerPosition={0,0,-.6f};f.eye={0,1.7f,-.6f};
    for(auto& h:f.hands){h.position={0,1.32f,-.12f};h.valid=h.available=true;}return f;}
void Tick(Engine& e,Frame& f,Fake& a){f.tick+=10;e.Tick(f,a);}
void Grab(Engine& e,Frame& f,Fake& a,int h=0){Tick(e,f,a);f.hands[h].down=true;Tick(e,f,a);assert(e.Snapshot().ownedMask==(1u<<h));}
int main(){
    {Engine e;Fake a;auto f=Ready();
        a.actor.head={0,1.03f,0};a.actor.chest={0,.71f,0};
        f.playerPosition.y=.19f;f.hands[0].position={.44f,.65f,-.17f};
        assert(LowContact(a.actor)&&ContactRadius(a.actor,f,e.config)>.50f);
        Grab(e,f,a);
        f.playerPosition.z=.60f;
        assert(!CanGrab(a.actor,f,0,e.config));
    }
    {Engine e;Fake a;auto f=Ready();f.nativePair=true;Grab(e,f,a);a.alive=false;Tick(e,f,a);
        assert(!e.Snapshot().ownedMask&&e.Snapshot().reason==3&&a.ends==1);
        f.hands[0].down=false;Tick(e,f,a);a.alive=true;a.actor.ref=72;a.actor.object=102;
        f.hands[0].down=true;Tick(e,f,a);assert(e.Snapshot().ownedMask==1&&e.Snapshot().ref==72);
    }
    {Engine e;Fake a;auto f=Ready();f.nativePair=true;Grab(e,f,a);
        f.focused=false;f.tick+=200;Tick(e,f,a);assert(e.Snapshot().ownedMask==1&&!a.ends);
        f.focused=true;++f.generation;Tick(e,f,a);assert(e.Snapshot().ownedMask==1&&!a.ends);
        f.hands[0].down=false;Tick(e,f,a);f.tick+=180;Tick(e,f,a);assert(!e.Snapshot().ownedMask&&a.ends==1);
        f.hands[0].down=true;Tick(e,f,a);assert(e.Snapshot().ownedMask==1&&a.starts==2);
        f.gameplay=false;Tick(e,f,a);f.tick+=1100;Tick(e,f,a);assert(!e.Snapshot().ownedMask&&a.ends==2);
    }
    {Engine e;Fake a;auto f=Ready();f.nativePair=true;Grab(e,f,a);
        f.hands[0].down=false;Tick(e,f,a);
        f.hands[0].gripFresh=false;f.tick+=300;Tick(e,f,a);
        assert(e.Snapshot().ownedMask==1&&!a.ends);
        f.hands[0].gripFresh=true;Tick(e,f,a);assert(e.Snapshot().ownedMask==1);
        f.tick+=180;Tick(e,f,a);assert(!e.Snapshot().ownedMask&&a.ends==1);
    }
    {Engine e;Fake a;auto f=Ready();f.nativePair=true;Grab(e,f,a);
        ++f.calibration;++f.generation;
        Tick(e,f,a);Tick(e,f,a);
        assert(e.Snapshot().ownedMask==1&&a.starts==1&&!a.ends);
        e.Invalidate(a,a.actor.ref);assert(!e.Snapshot().ownedMask&&e.Snapshot().reason==3&&a.ends==1);
    }
    {std::uint32_t seed=0;const auto first=ReleaseDelay(6000,10000,seed);bool varied=false;
        for(unsigned i=0;i<1000;++i){const auto delay=ReleaseDelay(6000,10000,seed);
            assert(delay>=6000&&delay<=10000);varied|=delay!=first;}
        assert(varied&&ReleaseDelay(0,10000,seed)==0&&ReleaseDelay(8000,6000,seed)==8000);}

    {ReleaseGrace grace;grace.Start(100,6000,1.8f);
        assert(grace.Update(6000,{0,0,0},{1,0,0},false));
        assert(!grace.Update(6100,{0,0,0},{1,0,0},false));
        grace.Start(100,6000,1.8f);assert(!grace.Update(110,{0,0,0},{2,0,0},false));
        grace.Start(100,6000,1.8f);assert(grace.Update(12000,{0,0,0},{1,0,0},true));
        assert(grace.Update(17999,{0,0,0},{1,0,0},false));assert(!grace.Update(18000,{0,0,0},{1,0,0},false));
        grace.Start(100,9000,1.8f,6000);assert(grace.Update(6099,{0,0,0},{3,0,0},false));
        assert(!grace.Update(6100,{0,0,0},{3,0,0},false));
        grace.Start(100,9000,1.8f,6000);assert(grace.Update(9099,{0,0,0},{1,0,0},false));
        assert(!grace.Update(9100,{0,0,0},{1,0,0},false));
        grace.Start(0xFFFFFFF0u,100,1.8f);assert(grace.Update(20,{0,0,0},{1,0,0},false));
        assert(!grace.Update(84,{0,0,0},{1,0,0},false));}

    {Engine e;Fake a;auto f=Ready();f.nativePair=true;Grab(e,f,a);
        f.hands[0].position={5,1,5};a.follow=false;Tick(e,f,a);
        assert(e.Snapshot().ownedMask==1&&!a.moves); // Native movement owns the hold.
        f.hands[1].down=true;Tick(e,f,a);f.hands[0].down=false;Tick(e,f,a);
        assert(e.Snapshot().ownedMask==2&&a.starts==1&&!a.ends); // Transfer without native release.
        f.suspended=true;f.gameplay=false;++f.generation;f.tick+=4000;Tick(e,f,a);assert(e.Snapshot().ownedMask==2&&!a.ends);
        f.suspended=false;f.gameplay=true;++f.generation;Tick(e,f,a);assert(e.Snapshot().ownedMask==2&&!a.ends);
        f.hands[1].down=false;Tick(e,f,a);assert(e.Snapshot().ownedMask==2&&!a.ends);
        f.tick+=100;Tick(e,f,a);assert(e.Snapshot().ownedMask==2&&!a.ends); // Brief physical grip dip is not a release.
        f.hands[1].down=true;Tick(e,f,a);assert(e.Snapshot().ownedMask==2&&!a.ends);
        f.hands[1].down=false;Tick(e,f,a);f.tick+=180;Tick(e,f,a);assert(!e.Snapshot().ownedMask&&a.ends==1);
    }

    for(int owner=0;owner<2;++owner){Engine e;Fake a;auto f=Ready();f.nativePair=true;Grab(e,f,a,owner);
        const int other=1-owner;
        f.hands[other].down=true;f.hands[other].available=false;
        f.hands[owner].down=false;Tick(e,f,a);
        assert(e.Snapshot().ownedMask==(1u<<owner)&&!a.ends); // A weapon hand cannot take over.
        f.hands[owner].down=true;Tick(e,f,a);
        a.actor.root.x=a.actor.head.x=a.actor.chest.x=.9f;
        f.playerPosition.x=f.hands[other].position.x=.9f;
        f.hands[other].available=true;f.hands[owner].down=false;
        Tick(e,f,a);
        assert(e.Snapshot().ownedMask==(1u<<other)&&a.starts==1&&!a.ends); // Check the live pose after native movement.
    }

    {Engine e;Fake a;auto f=Ready();Grab(e,f,a);f.gameplay=false;f.suspended=true;a.alive=false;
        f.tick+=3000;Tick(e,f,a);assert(e.Snapshot().ownedMask==1&&!a.ends);
        a.alive=true;f.gameplay=true;f.suspended=false;Tick(e,f,a);assert(e.Snapshot().ownedMask==1&&!a.ends);
        f.hands[0].down=false;Tick(e,f,a);assert(a.ends==1);}
    {float basis[9]{};assert(CaptiveFacing({0,0,0},{0,1,1},basis));assert(basis[2]==-1&&basis[6]==-1);
        assert(CaptiveFacing({0,0,0},{1,1,0},basis));assert(basis[0]==-1&&basis[8]==1);
        assert(!CaptiveFacing({0,0,0},{0,1,0},basis));}
    {Fake a;auto f=Ready();Config c;
        assert(CanGrab(a.actor,f,0,c));f.playerPosition.z=.6f;assert(!CanGrab(a.actor,f,0,c));
        f.playerPosition={.6f,0,0};assert(!CanGrab(a.actor,f,0,c));f.playerPosition={0,0,-2};assert(!CanGrab(a.actor,f,0,c));
        f=Ready();f.hands[0].position=a.actor.head;assert(CanGrab(a.actor,f,0,c));
        f.hands[0].position={0,.88f,-.12f};assert(CanGrab(a.actor,f,0,c));
        f.hands[0].position={.6f,1.15f,0};assert(!CanGrab(a.actor,f,0,c));
        f.hands[0].position={0,.3f,0};assert(!CanGrab(a.actor,f,0,c));}
    for(int h=0;h<2;++h){Engine e;Fake a;auto f=Ready();Tick(e,f,a);
        f.hands[h].position.x=1;f.hands[h].down=true;Tick(e,f,a);assert(!a.starts&&e.Snapshot().rejected==1);
        f.hands[h].position={0,.88f,-.12f};Tick(e,f,a);assert(!a.starts&&e.Snapshot().rejected==1);
        f.tick+=150;Tick(e,f,a);assert(!a.starts&&!e.Snapshot().ownedMask);
        f.hands[h].down=false;Tick(e,f,a);
        f.hands[h].down=true;Tick(e,f,a);assert(a.starts==1&&e.Snapshot().ownedMask==(1u<<h));
        a.follow=false;f.hands[h].position.x=.25f;Tick(e,f,a);assert(e.Snapshot().ownedMask);
        a.follow=true;f.hands[h].down=false;Tick(e,f,a);
        f.hands[h].position.x=0;f.tick+=150;Tick(e,f,a);assert(a.starts==1);
        f.hands[h].down=false;Tick(e,f,a);f.hands[h].down=true;Tick(e,f,a);assert(a.starts==2);}
    for(bool switched:{false,true}){
        Engine e;Fake a;auto f=Ready();
        Tick(e,f,a);a.accept=false;a.preparing=true;f.hands[0].down=true;
        Tick(e,f,a);assert(a.starts==1&&!e.Snapshot().ownedMask);
        if(switched){++a.actor.ref;++a.actor.object;}
        a.accept=true;f.tick+=100;Tick(e,f,a);
        assert(a.starts==(switched?1u:2u)&&bool(e.Snapshot().ownedMask)==!switched);
    }
    for(int h=0;h<2;++h){Engine e;Fake a;auto f=Ready();Grab(e,f,a,h);
        // A high/long hand gesture guides along the floor, with bounded lead.
        f.hands[h].position.x=.15f;f.hands[h].position.y+=.15f;Tick(e,f,a);
        assert(a.moves==1&&a.target.y==0&&Length(a.target)<=e.config.maxLead+.001f);
        for(int i=0;i<4;++i){f.hands[h].position.x+=.10f;Tick(e,f,a);assert(e.Snapshot().ownedMask==(1u<<h));}
        assert(std::abs(a.actor.root.x-f.hands[h].position.x)<.001f);
        f.hands[h].down=false;Tick(e,f,a);assert(!e.Snapshot().ownedMask&&a.ends==1);
        Tick(e,f,a);assert(a.ends==1);}
    {Engine e;Fake a;auto f=Ready();f.hands[0].down=true;Tick(e,f,a);assert(!a.starts);
        f.hands[0].down=false;Tick(e,f,a);f.hands[0].available=false;f.hands[0].down=true;Tick(e,f,a);assert(!a.starts);}
    {Engine e;Fake a;auto f=Ready();Grab(e,f,a);f.hands[0].valid=false;f.tick+=150;Tick(e,f,a);
        assert(e.Snapshot().ownedMask==1&&!a.ends);f.tick+=70;Tick(e,f,a);assert(!e.Snapshot().ownedMask&&a.ends==1);}
    for(int reason=0;reason<8;++reason){Engine e;Fake a;auto f=Ready();Grab(e,f,a);
        if(reason==0)f.focused=false;if(reason==1)f.gameplay=false;if(reason==2)++f.generation;if(reason==3)++f.calibration;
        if(reason==4)a.alive=false;if(reason==5)f.hands[0].available=false;if(reason==6)f.hands[0].position.x=3;if(reason==7)f.playerPosition.z=-4;
        Tick(e,f,a);assert(!e.Snapshot().ownedMask&&a.ends==1);Tick(e,f,a);assert(a.starts==1);}
    {Engine e;Fake a;auto f=Ready();a.accept=false;Tick(e,f,a);f.hands[0].down=true;Tick(e,f,a);assert(!e.Snapshot().ownedMask);}
    {Engine e;Fake a;auto f=Ready();Grab(e,f,a);a.follow=false;f.hands[0].position.x=.25f;Tick(e,f,a);
        assert(e.Snapshot().ownedMask&&!a.ends);
        f.playerPosition.z=-4;Tick(e,f,a);assert(!e.Snapshot().ownedMask&&a.ends==1);}
    std::puts("Hostage: rear head/torso contact, either free hand, walking target bounds, neutral rearm, release and lifecycle cleanup PASS");
}
