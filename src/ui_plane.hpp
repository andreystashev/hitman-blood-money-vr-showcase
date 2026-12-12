#pragma once
#include <cmath>
#include <cstring>
#include "vr_math.hpp"

namespace UIPlane {
struct View {
    float fov[4]{},eye[3]{};
    float width=2.4f,distance=2.2f,aspect=1;
};
// Native GUI uses its own camera to fill a desktop viewport. Treat that NDC
// rectangle as one head-centred physical plane, then project it independently
// into each tracked eye. The native UI camera/model/cursor remain untouched.
inline bool Project(float matrix[16],const float fov[4],const float eye[3],
                    float width,float distance,float aspect) {
    if(!ValidFov(fov)||!std::isfinite(width)||width<.5f||width>5||
       !std::isfinite(distance)||distance<1.f||distance>5||
       !std::isfinite(aspect)||aspect<.1f||aspect>4)return false;
    for(int i=0;i<16;++i)if(!std::isfinite(matrix[i]))return false;
    for(int i=0;i<3;++i)if(!std::isfinite(eye[i])||std::fabs(eye[i])>.2f)return false;
    const bool perspective=std::fabs(matrix[11]-1)<.001f&&std::fabs(matrix[15])<.001f;
    const bool ortho=std::fabs(matrix[11])<.001f&&std::fabs(matrix[15]-1)<.001f;
    if(!perspective&&!ortho)return false;
    const float depth=distance+eye[2],horizontal=fov[0]+fov[1],vertical=fov[2]+fov[3];
    if(depth<.5f)return false;
    const float sx=width/(depth*horizontal),sy=width*aspect/(depth*vertical);
    const float ox=(fov[0]-fov[1])/horizontal-2*eye[0]/(depth*horizontal);
    const float oy=(fov[3]-fov[2])/vertical-2*eye[1]/(depth*vertical);
    float result[16];std::memcpy(result,matrix,sizeof(result));
    for(int row=0;row<4;++row) {
        result[row*4]=sx*matrix[row*4]+ox*matrix[row*4+3];
        result[row*4+1]=sy*matrix[row*4+1]+oy*matrix[row*4+3];
        if(!std::isfinite(result[row*4])||!std::isfinite(result[row*4+1]))return false;
    }
    std::memcpy(matrix,result,sizeof(result));return true;
}

}
