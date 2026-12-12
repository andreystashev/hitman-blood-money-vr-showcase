#pragma once
#include <cstdint>
namespace ActionViewControls {
constexpr unsigned Count=4,Version=1;
struct Route {bool consume=false,next=false;};
struct Button {
    bool captured=false;
    Route Tick(bool active,bool down,bool tap){
        if(active&&down)captured=true;
        const Route out{active||captured,active&&tap};
        if(!down)captured=false;
        return out;
    }
};
struct FrameSelection {
    bool valid=false;unsigned frame=0,selected[2]{};
    void Update(unsigned next,unsigned finisher,unsigned traversal){
        if(valid&&frame==next)return;
        valid=true;frame=next;selected[0]=finisher%Count;selected[1]=traversal%Count;
    }
};
struct Offset {float back=0,right=0,up=0;};
inline Offset Preset(bool traversal,unsigned index,Offset base){
    switch(index%Count){
    case 1:base.right=-base.right;break;
    case 2:base.right=0;break;
    case 3:base.back=traversal?2.f:.8f;base.right=0;base.up=traversal?.65f:.3f;break;
    default:break;
    }
    return base;
}
}
