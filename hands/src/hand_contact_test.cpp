#include "hand_contact.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace HandContact;
Pose Hand(float x,float y,float z){Pose p{};p.position[0]=x;p.position[1]=y;p.position[2]=z;p.forward[2]=p.up[1]=1;p.rotation[2]=p.rotation[4]=p.rotation[6]=1;return p;}
int main(){
    unsigned queries=0;
    const auto wall=[&](const float* a,const float* b,Hit& h){++queries;if(a[2]>=20||b[2]<20)return false;
        const float t=(20-a[2])/(b[2]-a[2]);for(int i=0;i<3;++i)h.point[i]=a[i]+(b[i]-a[i])*t;h.normal[2]=-1;return true;};
    const auto table=[&](const float* a,const float* b,Hit& h){++queries;if(a[1]<=100||b[1]>100)return false;
        const float t=(100-a[1])/(b[1]-a[1]);for(int i=0;i<3;++i)h.point[i]=a[i]+(b[i]-a[i])*t;h.normal[1]=1;return true;};
    State s{};auto p=Hand(0,120,0);assert(!Apply(s,p,100,0,10,table));
    p=Hand(0,120,60);assert(!Apply(s,p,100,0,26,table)&&p.position[2]==60); // Above tabletop, no shoulder ray.
    p=Hand(0,90,70);assert(Apply(s,p,100,0,42,table)&&p.position[1]>=101.49f&&p.position[2]==70);
    p=Hand(0,120,80);assert(!Apply(s,p,100,0,58,table)&&p.position[1]==120); // Lifting off releases contact.
    s={};p=Hand(0,120,0);Apply(s,p,100,0,10,wall);p=Hand(0,120,30);
    assert(Apply(s,p,100,0,26,wall)&&std::fabs(p.position[2]-18.5f)<.001f);
    p=Hand(10,140,30);assert(Apply(s,p,100,0,42,wall)&&p.position[0]==10&&p.position[1]==140&&p.position[2]<20); // Slide along wall.
    const float shoulder[]{0,120,0};
    for(int hand=0;hand<2;++hand){
        s={};p=Hand(hand?8:-8,120,14);
        p.rotation[0]=hand?-1.f:1.f;p.rotation[2]=p.rotation[6]=0;p.rotation[8]=1;
        const auto open=p;
        assert(Apply(s,p,100,0,10,wall,shoulder)&&p.position[2]+13.f<20);
        assert(p.position[0]==open.position[0]&&std::memcmp(p.rotation,open.rotation,sizeof(p.rotation))==0);
        p=open;p.position[2]=45;
        assert(Apply(s,p,100,0,500,wall,shoulder)&&p.position[2]+13.f<20);
        p=open;p.position[2]=-20;assert(!Apply(s,p,100,0,516,wall,shoulder));
        s={};p=Hand(hand?8:-8,120,5);const float blade[]{10,0,60};
        assert(Apply(s,p,100,0,10,wall,shoulder,blade)&&p.position[2]+60<20&&s.pitch==0);
        assert(p.position[0]==(hand?8:-8)&&p.forward[2]==1);
    }
    s={};p=Hand(0,120,60);const float lowShoulder[]{0,80,0};
    assert(!Apply(s,p,100,0,10,table,lowShoulder)&&p.position[1]==120);
    for(int hand=0;hand<2;++hand){
        s={};p=Hand(hand?8:-8,120,5);if(hand)p.rotation[6]=-1;
        const auto before=p;const auto beforeTrace=queries;assert(Apply(s,p,100,30,10,wall));
        assert(p.forward[1]==0&&p.forward[2]==1&&p.position[2]<before.position[2]&&queries==beforeTrace+1);
        assert(p.position[2]+p.forward[2]*31.5f<20.01f);
        const float stopped=s.setback;
        p=before;const auto steadyTrace=queries;assert(Apply(s,p,100,30,26,wall));
        assert(s.setback==stopped&&queries==steadyTrace+1); // Retraction does not feed into the next wrist sweep.
        p=Hand(hand?8:-8,120,-40);Apply(s,p,100,30,42,wall);assert(s.setback>0&&s.setback<stopped);
        for(int frame=0;frame<40;++frame){p=Hand(0,120,-40);Apply(s,p,100,30,42+frame*16,wall);}
        assert(s.pitch==0&&s.setback==0&&p.position[2]==-40);
    }
    s={};p=Hand(0,110,0);
    p.forward[1]=-.342f;p.forward[2]=std::sqrt(1-p.forward[1]*p.forward[1]);
    const auto tabletopTrace=queries;
    assert(Apply(s,p,100,35,10,table)&&queries==tabletopTrace+2&&s.pitch>0&&s.pitch<.35f&&s.setback==0);
    assert(p.position[1]+p.forward[1]*36.5f>101.f);
    for(int owner=0;owner<2;++owner){
        s={};auto main=Hand(owner?8:-8,120,5),support=Hand(owner?8:-8,120,35);
        if(owner){main.rotation[6]=-1;support.rotation[6]=-1;}
        const auto before=main,grip=support;
        assert(Apply(s,main,100,70,10,wall)&&main.forward[1]==0&&main.position[2]<before.position[2]);
        assert(FollowCorrection(before,main,support));
        float offset[3];for(unsigned a=0;a<3;++a)offset[a]=support.position[a]-main.position[a];
        assert(std::fabs(Distance(main.position,support.position)-30.f)<.001f);
        assert(std::fabs(Dot(offset,main.forward)-30.f)<.001f); // Native foregrip stays on the barrel, for either owner.
        assert(std::fabs(Dot(support.rotation+3,main.rotation+3)-Dot(grip.rotation+3,before.rotation+3))<.001f);
        // An independent pistol receives its own query, not the rifle's rigid
        // correction. Releasing support restores this ordinary path.
        State freeState{};auto independent=Hand(owner?-20:20,120,-40);const auto freeBefore=independent;
        assert(!Apply(freeState,independent,100,25,10,wall)&&Distance(independent.position,freeBefore.position)==0);
        independent=Hand(owner?-20:20,120,5);assert(Apply(freeState,independent,100,25,26,wall));
        assert(independent.forward[1]==0&&independent.position[2]>main.position[2]);
        auto invalid=before;invalid.rotation[0]=std::numeric_limits<float>::quiet_NaN();
        const auto savedSupport=support;assert(!FollowCorrection(invalid,main,support));
        assert(std::memcmp(&savedSupport,&support,sizeof(support))==0);
    }
    s={};p=Hand(0,120,0);Apply(s,p,100,0,10,wall);p=Hand(0,120,30);
    assert(!Apply(s,p,100,0,500,wall)&&p.position[2]==30); // Tracking gap resets stale contact, never freezes forever.
    const auto corner=[&](const float* a,const float* b,Hit& h){
        Hit w{},c{};const bool hasWall=wall(a,b,w);
        const bool ceiling=a[1]<130&&b[1]>=130;
        if(ceiling){const float t=(130-a[1])/(b[1]-a[1]);for(int i=0;i<3;++i)c.point[i]=a[i]+(b[i]-a[i])*t;c.normal[1]=-1;}
        if(hasWall&&(!ceiling||Distance(a,w.point)<Distance(a,c.point))){h=w;return true;}
        if(ceiling){h=c;return true;}return false;};
    s={};s.valid=true;s.tick=1;s.pitch=1;s.position[1]=120;s.position[2]=5;
    p=Hand(0,120,5);assert(Apply(s,p,100,30,10,corner));
    assert(s.pitch==0&&p.position[2]+p.forward[2]*31.5f<=20.001f); // Ceiling prevents raising: retract actual overlap only.
    s={};p=Hand(0,120,5);p.forward[1]=1;p.forward[2]=0;assert(Apply(s,p,100,30,10,corner));
    assert(p.position[1]+31.5f<=130.001f); // A vertical barrel already has no upward escape.
    {
        const CaptiveBody torso{{0,0,-1,0,1,0,1,0,0},{0,135,40},100};
        const auto captive=[&](const float* a,const float* b,Hit& h){return torso.Trace(a,b,h);};
        const float inside[]{0,120,57},ahead[]{0,120,85},clearSide[]{34,120,84};
        Hit hit{};
        assert(torso.Trace(shoulder,inside,hit)&&hit.captive&&std::fabs(hit.point[2]-39.3f)<.001f&&hit.normal[2]<-.99f);
        assert(!torso.Trace(inside,ahead,hit)); // An inward-facing hit must not pin a wrist inside.
        p=Hand(inside[0],inside[1],inside[2]);s={};
        assert(Apply(s,p,100,25,16,captive,shoulder,nullptr,true)&&p.forward[2]==1&&p.position[2]+25<39.3f);
        const auto heldCenter=p;
        const float embeddedShoulder[]{0,120,48};
        p=Hand(inside[0],inside[1],inside[2]);s={};
        assert(Apply(s,p,100,25,16,captive,embeddedShoulder,nullptr,true,&torso)&&
               Distance(p.position,heldCenter.position)<.001f);
        for(unsigned t=32;t<=96;t+=16){
            p=Hand(inside[0],inside[1],inside[2]);
            assert(Apply(s,p,100,25,t,captive,shoulder,nullptr,true,&torso)&&
                   Distance(p.position,heldCenter.position)<.001f&&p.forward[2]==1);
        }
        const float priorSetback=s.setback;
        p=Hand(34,120,24);const float aboveSide[]{34,120,0};
        Apply(s,p,100,25,112,captive,aboveSide,nullptr,true,&torso);
        assert(s.setback>0&&s.setback<priorSetback&&p.position[2]<24);
        for(unsigned t=128;t<=496;t+=16){
            p=Hand(34,120,24);Apply(s,p,100,25,t,captive,aboveSide,nullptr,true,&torso);
        }
        assert(p.position[2]==24&&s.setback==0);
        const float sideShoulder[]{34,120,0};
        p=Hand(clearSide[0],clearSide[1],clearSide[2]);s={};
        assert(!Apply(s,p,100,25,32,captive,sideShoulder,nullptr,true)&&p.position[2]==84);
        const float turnedShore[]{-30,120,0},turnedEnd[]{30,120,0};
        const CaptiveBody turned{{-1,0,0,0,1,0,0,0,-1},{-17,135,0},100};
        assert(turned.Trace(turnedShore,turnedEnd,hit)&&std::fabs(hit.point[0]+17.7f)<.001f);
    }
    const auto saved=p;p.position[0]=std::numeric_limits<float>::quiet_NaN();assert(!Apply(s,p,100,0,516,wall));p=saved;
    assert(queries>0);std::puts("Hand contacts: wrist slide, tool clearance, tabletop lift and stable weapon setback PASS");
}
