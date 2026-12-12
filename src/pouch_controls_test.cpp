#include "pouch_controls.hpp"
#include "pouch_heading.hpp"
#include <cassert>
#include <cstdio>
int main(){
    using namespace PouchControls;
    Button b;
    assert(!b.Tick(true,47,1,false,true,100).reload);
    auto out=b.Tick(true,47,1,true,true,110);assert(!out.reload&&!out.stow);
    out=b.Tick(true,47,1,false,true,220);assert(out.reload&&!out.stow);
    assert(!b.Tick(true,47,1,false,true,350).reload);
    b.Tick(true,47,1,true,true,360);
    for(unsigned now=460;now<=660;now+=100){out=b.Tick(true,47,1,true,true,now);assert(!out.reload&&!out.stow);}
    out=b.Tick(true,47,1,true,true,760);assert(out.stow&&!out.reload);
    out=b.Tick(true,47,1,false,true,800);assert(!out.stow&&!out.reload);
    b.Tick(true,47,1,true,false,810);
    for(unsigned now=910;now<=1210;now+=100){out=b.Tick(true,47,1,true,false,now);assert(!out.reload&&!out.stow);}
    assert(!b.Tick(true,47,1,false,false,1250).reload); // A long hold outside a pouch cannot reload.
    b.Tick(true,47,1,true,true,1260);b.Tick(false,47,1,true,true,1280);
    assert(!b.Tick(true,47,1,false,true,1300).reload); // Menu/tracking loss cancels the gesture.
    b.Tick(true,47,1,true,true,1310);
    assert(!b.Tick(true,48,1,false,true,1380).reload); // Switching weapon cancels a pending tap.
    Button wrap;wrap.Tick(true,1,1,false,false,0xffffffc0u);wrap.Tick(true,1,1,true,false,0xfffffff0u);
    assert(wrap.Tick(true,1,1,false,false,20).reload);

    Button zeroDeadline;zeroDeadline.Tick(true,1,1,false,false,0xffffff00u);zeroDeadline.Tick(true,1,1,true,false,0xffffff40u);
    assert(zeroDeadline.Tick(true,1,1,false,false,0xffffff88u).reload);
    assert(!zeroDeadline.Tick(true,1,1,false,false,0).reload);
    Button release;
    release.Tick(true,1,1,false,false,100,400,true);
    release.Tick(true,1,1,true,true,110,400,true);
    for(unsigned now=210;now<=610;now+=100)assert(!release.Tick(true,1,1,true,true,now,400,true).stow);
    assert(release.Tick(true,1,1,false,true,620,400,true).reload); // A belongs only to reload in release-pocket mode.
    struct Vec {float x=0,y=0,z=0;};struct Pose {Vec position,forward,up;} pose;
    const float forward[9]{0,0,1,0,1,0,1,0,0},turned[9]{1,0,0,0,1,0,0,0,-1},floor[3]{250,300,-700};
    assert(BodyFrame(forward,floor,100,pose));assert(pose.position.x==2.5f&&std::fabs(pose.position.y-4.7f)<.001f&&pose.position.z==-7.f);
    assert(pose.forward.x==0&&pose.forward.y==0&&pose.forward.z==1&&pose.up.y==1);
    assert(BodyFrame(turned,floor,100,pose)&&pose.forward.x==1&&pose.forward.z==0);
    float pitched[9]{.5f,.866f,0,-.866f,.5f,0,0,0,-1};
    assert(BodyFrame(pitched,floor,100,pose)&&pose.forward.x==1&&pose.forward.y==0&&pose.position.y==4.7f);
    float elevator[3]{250,450,-700};assert(BodyFrame(turned,elevator,100,pose)&&std::fabs(pose.position.y-6.2f)<.001f);
    assert(!BodyFrame(turned,floor,0,pose));float invalid[9]{};assert(!BodyFrame(invalid,floor,100,pose));
    InspectionAnchor pockets;float ground[3]{},consumed[3]{};const float reference[9]{1,0,0,0,1,0,0,0,1};
    const auto apply=[&](const float* body,float pitch,bool stick,float height,unsigned calibration=1){
        assert(BodyFrame(body,ground,100,pose));
        (void)stick;
        pockets.Apply(pose,47,1,calibration,pitch,height,consumed,forward,reference,true);
    };
    apply(forward,0,false,1.2f);assert(std::fabs(pose.position.y-1.2f)<.001f);
    // Height/lean stability must never freeze the supplied torso heading.
    ground[0]=10;consumed[0]=.1f;apply(turned,.6f,false,.8f);
    assert(std::fabs(pose.position.x)<.001f&&pose.forward.x>.999f);
    assert(std::fabs(pose.position.y-1.2f)<.001f);
    const float reverse[9]{0,0,-1,0,1,0,-1,0,0};
    ground[0]=30;ground[1]=200;apply(reverse,.6f,true,.8f);
    assert(std::fabs(pose.position.x-.2f)<.001f&&std::fabs(pose.position.y-3.2f)<.001f&&pose.forward.z<-.999f);
    apply(reverse,0,false,1.6f);assert(std::fabs(pose.position.x-.3f)<.001f&&pose.forward.z<-.999f);
    apply(forward,0,false,1.6f,2);assert(std::fabs(pose.position.y-3.6f)<.001f);
    // Raw physical turning is independent of pitch and native camera heading.
    const auto sample=[](float body,float head,unsigned tick){
        HeadingSample s{};s.valid=true;s.calibration=1;s.tick=tick;s.headYaw=head;s.pitch=.8f;s.head[1]=1.6f;
        for(unsigned h=0;h<2;++h){const float x=h?.23f:-.23f,z=.04f;
            s.hand[h][0]=x*std::cos(body)+z*std::sin(body);
            s.hand[h][2]=-x*std::sin(body)+z*std::cos(body);
            s.hand[h][1]=.85f;s.handValid[h]=true;}
        return s;
    };
    const auto close=[](float a,float b,float tolerance=.075f){return std::fabs(std::remainder(a-b,6.28318530718f))<tolerance;};
    TorsoHeading torso;assert(torso.Tick(sample(0,0,100)));
    // Inspect either hip, including a full head turn down to its text.
    for(unsigned i=1;i<=60;++i)assert(torso.Tick(sample(0,std::sin(i*.1f)*1.4f,100+i*16)));
    assert(close(torso.Yaw(),0)&&torso.Turns()==0);
    unsigned now=1100;
    // Full revolution and back while looking down, not merely a stick turn.
    for(unsigned i=1;i<=200;++i){now+=16;assert(torso.Tick(sample(i*.04f,i*.04f,now)));assert(close(torso.Yaw(),i*.04f));}
    for(unsigned i=200;i>0;--i){now+=16;assert(torso.Tick(sample((i-1)*.04f,(i-1)*.04f,now)));assert(close(torso.Yaw(),(i-1)*.04f));}
    assert(torso.Turns()>100);
    // One hand reaching sideways cannot move the belt; neither can a low
    // two-handed foregrip masquerading as a shoulder line.
    TorsoHeading reaching;reaching.Tick(sample(0,0,100));
    for(unsigned i=1;i<100;++i){auto s=sample(0,.3f,100+i*16);s.hand[1][2]-=i*.003f;reaching.Tick(s);}
    assert(close(reaching.Yaw(),0)&&reaching.Turns()==0);
    auto paired=sample(1,1,1800);paired.support=true;reaching.Tick(paired);assert(reaching.Source()!=1);
    // With hands unavailable the HMD has a finite neck allowance even down.
    TorsoHeading fallback;fallback.Tick(sample(0,0,100));
    for(unsigned i=1;i<=200;++i){auto s=sample(i*.025f,i*.025f,100+i*16);s.handValid[0]=false;fallback.Tick(s);}
    assert(close(fallback.Yaw(),5.f-1.25f,.1f));
    for(unsigned i=1;i<=90;++i)fallback.Tick(sample(5,5,3300+i*16));
    assert(close(fallback.Yaw(),5,.04f)); // Returning both hands removes fallback lag.
    // Duplicate samples do not rotate twice; calibration/loss cannot replay
    // the previous geometry or manufacture a large physical turn.
    const auto held=torso.Yaw();auto duplicate=sample(2,2,now);torso.Tick(duplicate);assert(torso.Yaw()==held);
    duplicate.valid=false;assert(!torso.Tick(duplicate));
    duplicate=sample(2,2,now+1000);duplicate.calibration=2;assert(torso.Tick(duplicate)&&close(torso.Yaw(),2));
    TorsoHeading clock;clock.Tick(sample(0,0,0xfffffff0));clock.Tick(sample(.1f,.1f,20));assert(close(clock.Yaw(),.1f));
    std::puts("Pouch controls: release reload; stable height/lean; physical torso turns, head inspection, reach rejection, tracking fallback and wrap PASS");
}
