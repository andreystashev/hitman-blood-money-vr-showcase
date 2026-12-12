#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace VRWristRing {
constexpr unsigned Visible=7;
constexpr float Pi=3.14159265f;
struct Point {float x=0,y=0,z=0;};
struct Wrist {
    float position[3]{};
    float axes[9]{1,0,0,0,1,0,0,0,1};
    Point At(Point p)const{
        return {position[0]+axes[0]*p.x+axes[3]*p.y+axes[6]*p.z,
                position[1]+axes[1]*p.x+axes[4]*p.y+axes[7]*p.z,
                position[2]+axes[2]*p.x+axes[5]*p.y+axes[8]*p.z};
    }
};

inline void TrackedWrist(const float head[3],const float headRotation[9],const float hand[3],
                         const float handRotation[9],Wrist& wrist){
    // Tracking uses +Z backwards. Ring space uses +Z towards the world.
    for(unsigned axis=0;axis<3;++axis){
        const float sign=axis==2?-1.f:1.f;
        const float x=headRotation[axis],y=headRotation[3+axis],z=headRotation[6+axis];
        wrist.position[axis]=sign*(x*(hand[0]-head[0])+y*(hand[1]-head[1])+z*(hand[2]-head[2]));
        const auto direction=[&](unsigned column){return sign*
            (x*handRotation[column]+y*handRotation[3+column]+z*handRotation[6+column]);};
        // On the left grip, Touch +X points out of the palm, +Y toward
        // the thumb and -Z toward the fingers. Keep the ring in that plane.
        wrist.axes[axis]=-direction(1);
        wrist.axes[3+axis]=direction(0);
        wrist.axes[6+axis]=-direction(2);
    }
}

inline int Wrap(int index,int count){return (index%count+count)%count;}

struct Motion {
    std::uint32_t serial=0,tick=0;
    int selected=0,total=0;
    float offset=0;

    float Update(std::uint32_t lifetime,std::uint32_t now,int index,int size){
        const auto elapsed=now-tick;
        if(serial!=lifetime||total!=size||elapsed>250||size<2)offset=0;
        else {
            offset*=std::exp(-float(elapsed)/73.f);
            const auto delta=Wrap(index-selected+size/2,size)-size/2;
            offset=std::clamp(offset+float(delta),-3.f,3.f);
        }
        serial=lifetime;tick=now;total=size;selected=index;
        return offset;
    }
};

constexpr Point Hover{0,.068f,.062f};

inline Point Seat(float angle){
    constexpr float radius=.094f;
    return {radius*std::sin(angle),0,-radius*std::cos(angle)};
}
constexpr float CaptionDrop=.058f;
inline Point CaptionAnchor(const Wrist& wrist){
    const auto front=Seat(0);
    return wrist.At({Hover.x+front.x,Hover.y+front.y,Hover.z+front.z});
}

inline Point PreviewAxis(const float size[3],const float point[3]){
    if(size[1]>size[0]&&size[1]>size[2])return {point[1],-point[0],point[2]};
    if(size[2]>size[0])return {point[2],point[1],-point[0]};
    return {point[0],point[1],point[2]};
}

inline Point PreviewPose(const float size[3],const float point[3],bool weapon){
    if(weapon)return PreviewAxis(size,point);
    // Thin props (phone, cards) have their face in the authored XZ plane.
    // Show that face and put its longer edge vertically.
    if(size[1]<.45f*std::min(size[0],size[2])){
        if(size[0]>size[2])return {-point[2],point[0],-point[1]};
        return {point[0],point[2],-point[1]};
    }
    return {point[0],point[1],point[2]};
}
struct PreviewYaw {
    float cosine=1,sine=0;
    static PreviewYaw At(std::uint32_t elapsed){
        const float angle=.26f+float(elapsed%8200u)*(2*Pi/8200.f);
        return {std::cos(angle),std::sin(angle)};
    }
    Point Apply(Point p)const{return {cosine*p.x+sine*p.z,p.y,-sine*p.x+cosine*p.z};}
};
struct Slot {int index=0;float angle=0,scale=0;};
inline unsigned Seats(int total,int selected,float offset,Slot (&slots)[Visible]){
    if(total<=0||selected<0||selected>=total)return 0;
    const auto count=std::min(total,int(Visible));
    const float step=2*Pi/float(count);
    const int first=-count/2;
    for(int n=0;n<count;++n){
        const int relative=first+n;
        const auto angle=(float(relative)+offset)*step;
        slots[n]={Wrap(selected+relative,total),angle,.74f+.26f*(1.f+std::cos(angle))*.5f};
    }
    return unsigned(count);
}
}
