#pragma once
#include <cmath>
#include <algorithm>
// Shared geometry for reload supplies and native item storage. Distances are
// metres from the shared standing/stance reference, not the animated head.
namespace PocketZones {
struct Config {bool enabled=false;float right=.24f,up=-.48f,forward=.32f,radius=.14f;
    bool hints=true;float markerRadius=.055f;bool confirmation=false,sidePouches=false,sharedPouch=false;};
inline unsigned Count(const Config& c){return c.sharedPouch?1u:2u;}
inline bool Valid(const Config& c){return std::isfinite(c.right)&&c.right>=(c.sharedPouch?-.4f:c.confirmation?0.f:.1f)&&c.right<=(c.sharedPouch?.4f:.5f)&&
    std::isfinite(c.up)&&c.up>=-1.2f&&c.up<=-.2f&&std::isfinite(c.forward)&&std::fabs(c.forward)<=.5f&&
    std::isfinite(c.radius)&&c.radius>=.04f&&c.radius<=.35f;}
template<class Pose>auto Center(const Pose& head,const Config& c,unsigned side){
    auto p=head.position;const float n=std::hypot(head.forward.x,head.forward.z);
    const float x=n>.001f?head.forward.x/n:0,z=n>.001f?head.forward.z/n:1;
    // A shared pouch has one signed offset; either hand addresses its exact
    // same center instead of choosing a mirrored body slot.
    const float right=c.sharedPouch?c.right:(side?1.f:-1.f)*c.right;
    p.x+=z*right+x*c.forward;p.y+=c.up;p.z+=-x*right+z*c.forward;return p;
}
template<class Pose,class Vec>int Contact(const Pose& head,Vec hand,const Config& c,float margin=0){
    if(!c.enabled||!Valid(c))return -1;int result=-1;float best=(c.radius+margin)*(c.radius+margin);
    for(unsigned side=0;side<Count(c);++side){const auto p=Center(head,c,side);const float x=hand.x-p.x,y=hand.y-p.y,z=hand.z-p.z;
        const float d=x*x+y*y+z*z;if(d<=best){best=d;result=int(side);}}return result;
}
// Supply access is forgiving; storing a weapon retains its smaller volume.
inline Config Supply(Config c){if(c.confirmation&&!c.sharedPouch)c.radius=std::max(c.radius,.22f);return c;}
template<class Pose,class Vec>unsigned Nearest(const Pose& frame,Vec hand,const Config& c){
    if(Count(c)==1)return 0;
    const auto a=Center(frame,c,0),b=Center(frame,c,1);
    auto distance=[&](auto p){const float x=hand.x-p.x,y=hand.y-p.y,z=hand.z-p.z;return x*x+y*y+z*z;};
    return distance(a)<=distance(b)?0u:1u;
}
}
