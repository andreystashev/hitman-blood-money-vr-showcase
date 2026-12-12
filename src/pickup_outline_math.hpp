#pragma once
#include <cmath>
#include <initializer_list>
namespace PickupOutlineMath {
// Rows consumed by dp4(position,c0..c3). Depth stays native; only X/Y/W
// identify the selected model's exact object-to-eye transform.
inline bool Expected(const float model[9],const float origin[3],const float camera[9],
                     const float eye[3],const float fov[4],float rows[16]){
    const float sx=2/(fov[0]+fov[1]),sy=2/(fov[2]+fov[3]);
    const float bx=(fov[0]-fov[1])/(fov[0]+fov[1]);
    const float by=(fov[3]-fov[2])/(fov[2]+fov[3]);
    if(!std::isfinite(sx)||!std::isfinite(sy)||sx<=0||sy<=0)return false;
    for(int c=0;c<4;++c){
        float v[3]{};for(int a=0;a<3;++a)v[a]=c==3?origin[a]-eye[a]:model[(2-c)*3+a];
        float x=0,y=0,z=0;for(int a=0;a<3;++a){x+=v[a]*camera[6+a];y+=v[a]*camera[3+a];z+=v[a]*camera[a];}
        rows[c]=sx*x+bx*z;rows[4+c]=sy*y+by*z;rows[8+c]=0;rows[12+c]=z;
    }
    return rows[15]>1;
}
inline bool Matches(const float actual[16],const float expected[16]){
    // Never infer an object from screen proximity or draw order alone.
    for(int r:{0,1,3})for(int c=0;c<4;++c){
        const int i=r*4+c;const float tolerance=c==3?.035f:.0025f;
        if(!std::isfinite(actual[i])||!std::isfinite(expected[i])||std::fabs(actual[i]-expected[i])>tolerance)return false;
    }
    return true;
}
inline void Offset(const float original[16],float x,float y,float result[16]){
    for(int i=0;i<16;++i)result[i]=original[i];
    for(int c=0;c<4;++c){result[c]+=x*original[12+c];result[4+c]+=y*original[12+c];}
}
}
