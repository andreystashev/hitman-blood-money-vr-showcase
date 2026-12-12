#pragma once
#include <cmath>
#include <cstring>
namespace OpticViewMath {
inline bool Unit(float v[3]){
    double n=0;for(int i=0;i<3;++i){if(!std::isfinite(v[i]))return false;n+=double(v[i])*v[i];}
    if(n<1e-8f)return false;n=std::sqrt(n);for(int i=0;i<3;++i)v[i]=static_cast<float>(v[i]/n);return true;
}
// Transport a captured world-space shot through the live controller/gun
// rotation. The world mapping may be reflected; M * delta * M^T is proper.
inline bool Follow(const float direction[3],const float captured[9],const float live[9],const double mapping[9],float out[3]){
    double tracking[3]{},local[3]{},next[3]{};
    for(int i=0;i<3;++i)for(int j=0;j<3;++j)tracking[i]+=mapping[j*3+i]*direction[j];
    for(int i=0;i<3;++i)for(int j=0;j<3;++j)local[i]+=captured[j*3+i]*tracking[j];
    for(int i=0;i<3;++i)for(int j=0;j<3;++j)next[i]+=live[i*3+j]*local[j];
    for(int i=0;i<3;++i){double value=0;for(int j=0;j<3;++j)value+=mapping[i*3+j]*next[j];out[i]=static_cast<float>(value);}
    return Unit(out);
}
// Glacier's world vertical is +Y. Neither the player camera nor the weapon's
// rolled up vector is a horizon reference. At a pole choose a fixed world
// reference, never controller roll; the exact target direction is retained.
inline bool Level(const float direction[3],float basis[9]){
    float f[3],u[3],r[3];std::memcpy(f,direction,sizeof(f));if(!Unit(f))return false;
    for(int attempt=0;attempt<3;++attempt){
        u[0]=attempt==2?1.f:0.f;u[1]=attempt==0?1.f:0.f;u[2]=attempt==1?1.f:0.f;
        float dot=0;for(int i=0;i<3;++i)dot+=f[i]*u[i];for(int i=0;i<3;++i)u[i]-=dot*f[i];
        if(Unit(u)){
            r[0]=u[1]*f[2]-u[2]*f[1];r[1]=u[2]*f[0]-u[0]*f[2];r[2]=u[0]*f[1]-u[1]*f[0];
            if(!Unit(r))return false;std::memcpy(basis,f,sizeof(f));std::memcpy(basis+3,u,sizeof(u));std::memcpy(basis+6,r,sizeof(r));return true;
        }
    }
    return false;
}
}
