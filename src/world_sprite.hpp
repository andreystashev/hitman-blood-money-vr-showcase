#pragma once
#include <cmath>
#include <cstdint>

namespace WorldSprite {
// RootHook adds this eye offset after latching a common stereo centre. Undo
// only that translation: vegetation must not swivel independently per eye.
inline bool CenterEye(const float eye[3],const float basis[9],const float offset[3],float units,float output[3]) {
    if(!std::isfinite(units)||units<=0||units>1000)return false;
    for(unsigned i=0;i<9;++i)if(!std::isfinite(basis[i]))return false;
    for(unsigned i=0;i<3;++i)if(!std::isfinite(eye[i])||!std::isfinite(offset[i]))return false;
    float center[3]{};
    for(unsigned i=0;i<3;++i){
        center[i]=eye[i]-units*(basis[6+i]*offset[0]+basis[3+i]*offset[1]-basis[i]*offset[2]);
        if(!std::isfinite(center[i]))return false;
    }
    for(unsigned i=0;i<3;++i)output[i]=center[i];return true;
}
// Match the matrix actually consumed by the native sprite generator. Its
// context+4 is a renderer, not a ZDrawBuffer: following +38 there is invalid.
inline bool MatchesView(const float inverse[12],const float basis[9],const float eye[3]) {
    for(unsigned row=0;row<3;++row)for(unsigned col=0;col<3;++col){
        const float expected=basis[(2-col)*3+(2-row)];
        const float actual=inverse[row*3+col];
        if(!std::isfinite(expected)||!std::isfinite(actual)||std::fabs(actual-expected)>1e-3f)return false;
    }
    for(unsigned col=0;col<3;++col){
        float expected=0;
        for(unsigned axis=0;axis<3;++axis){
            if(!std::isfinite(eye[axis]))return false;
            expected-=eye[axis]*basis[(2-col)*3+axis];
        }
        // Translation is accumulated by x87/native float matrix code, in game
        // units. Allow sub-millimetre error without admitting another camera.
        const float actual=inverse[9+col];
        if(!std::isfinite(expected)||!std::isfinite(actual)||std::fabs(actual-expected)>.02f)return false;
    }
    return true;
}
struct Rotation {
    float upX=0,upY=1;
    bool active=false;
    bool FromInverse(const float inverse[9]) {
        *this={};
        for(unsigned i=0;i<9;++i)if(!std::isfinite(inverse[i]))return false;
        // Glacier world Y is vertical; reversed X/Z rows, row 1 maps world up.
        const float length=std::hypot(inverse[3],inverse[4]);
        if(length<.1f)return false; // Looking vertically: projected up is undefined.
        upX=inverse[3]/length;upY=inverse[4]/length;
        active=std::fabs(upX)>1e-5f||upY<.99999f;
        return true;
    }
};
}
