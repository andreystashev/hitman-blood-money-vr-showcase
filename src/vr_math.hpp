#pragma once
#include <cmath>
#include <algorithm>

inline bool ValidFov(const float* fov) {
    for(int i=0;i<4;++i)if(!std::isfinite(fov[i])||fov[i]<0.05f||fov[i]>5.0f)return false;
    return true;
}
// D3D row-vector, left-handed perspective, +Z forward. Preserve depth terms.
inline void ApplyEyeFov(float* m,const float* fov) {
    const float horizontal=fov[0]+fov[1],vertical=fov[2]+fov[3];
    m[0]=2/horizontal;m[5]=2/vertical;
    m[8]=(fov[0]-fov[1])/horizontal;
    m[9]=(fov[3]-fov[2])/vertical;
}
inline bool ProjectionFov(const float* m,float* fov) {
    if(!std::isfinite(m[0])||!std::isfinite(m[5])||m[0]<=0||m[5]<=0)return false;
    fov[0]=(1+m[8])/m[0];fov[1]=(1-m[8])/m[0];
    fov[2]=(1-m[9])/m[5];fov[3]=(1+m[9])/m[5];
    return ValidFov(fov);
}
// Glacier world basis rows are forward, up, right; normalized UI origin is top-left.
inline bool ProjectWorldTarget(const float* basis,const float* position,const float* fov,
                               const float* target,float* normalized,bool clipToViewport=true) {
    if(!ValidFov(fov))return false;
    float local[3]{};
    for(int i=0;i<3;++i) {
        if(!std::isfinite(position[i])||!std::isfinite(target[i]))return false;
        for(int row=0;row<3;++row) {
            if(!std::isfinite(basis[row*3+i]))return false;
            local[row]+=basis[row*3+i]*(target[i]-position[i]);
        }
    }
    // Do not leave a misleading centre reticle when its real target is behind the eye.
    normalized[0]=normalized[1]=-10000.0f;normalized[2]=0;
    if(local[0]<=0.001f)return true;
    const float u=(local[2]/local[0]+fov[0])/(fov[0]+fov[1]);
    const float v=(fov[2]-local[1]/local[0])/(fov[2]+fov[3]);
    if(!std::isfinite(u)||!std::isfinite(v))return false;
    if(clipToViewport&&(u<0||u>1||v<0||v>1))return true;
    normalized[0]=u;normalized[1]=v;return true;
}
// One validated eye transform serves every vertex of a world-space overlay.
struct OverlayProjection {
    float basis[9]{},position[3]{},left=0,top=0,scaleX=0,scaleY=0;
    bool valid=false;
    OverlayProjection(const float* view,const float* eye,const float* fov){
        if(!ValidFov(fov))return;
        for(unsigned i=0;i<9;++i){if(!std::isfinite(view[i]))return;basis[i]=view[i];}
        for(unsigned i=0;i<3;++i){if(!std::isfinite(eye[i]))return;position[i]=eye[i];}
        left=fov[0];top=fov[2];scaleX=1.f/(fov[0]+fov[1]);scaleY=1.f/(fov[2]+fov[3]);valid=true;
    }
    bool Project(const float* target,float* normalized)const{
        if(!valid)return false;
        const float x=target[0]-position[0],y=target[1]-position[1],z=target[2]-position[2];
        const float depth=basis[0]*x+basis[1]*y+basis[2]*z;
        if(!std::isfinite(depth)||depth<=.001f)return false;
        const float inverse=1.f/depth;
        normalized[0]=((basis[6]*x+basis[7]*y+basis[8]*z)*inverse+left)*scaleX;
        normalized[1]=(top-(basis[3]*x+basis[4]*y+basis[5]*z)*inverse)*scaleY;
        normalized[2]=0;
        return std::isfinite(normalized[0])&&std::isfinite(normalized[1]);
    }
};
// CameraSpace stores normalized outward local planes. First two are depth;
// side planes2..5 bound a +Z frustum. Existing optional portal planes stay intact.
inline void ApplyClipFov(float* planes,const float* fov) {
    const float normals[4][3]={{1,0,-fov[1]},{-1,0,-fov[0]},
                              {0,1,-fov[2]},{0,-1,-fov[3]}};
    for(int side=0;side<4;++side) {
        float length=std::sqrt(1+normals[side][2]*normals[side][2]);
        for(int axis=0;axis<3;++axis)planes[(side+2)*4+axis]=normals[side][axis]/length;
        planes[(side+2)*4+3]=0;
    }
}
inline void RotationQuaternion(const float r[3][3],float* q) {
    const float trace=r[0][0]+r[1][1]+r[2][2];
    if(trace>0) {
        const float s=2*std::sqrt(trace+1);
        q[3]=s/4;q[0]=(r[2][1]-r[1][2])/s;q[1]=(r[0][2]-r[2][0])/s;q[2]=(r[1][0]-r[0][1])/s;
    } else {
        int i=0;if(r[1][1]>r[i][i])i=1;if(r[2][2]>r[i][i])i=2;
        const int j=(i+1)%3,k=(i+2)%3;
        const float s=2*std::sqrt(std::max(0.0f,1+r[i][i]-r[j][j]-r[k][k]));
        if(s<1e-6f){q[0]=q[1]=q[2]=0;q[3]=1;return;}
        q[i]=s/4;q[j]=(r[i][j]+r[j][i])/s;q[k]=(r[i][k]+r[k][i])/s;q[3]=(r[k][j]-r[j][k])/s;
    }
}
