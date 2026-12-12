#pragma once
#include "hands_math.hpp"

namespace HandsWeaponGrip {
// Inverse of WristAxesForMuzzle: recover the barrel frame from the final wrist.
inline bool WorldAxes(const float gripAxes[9],const float wrist[9],float forward[3],float up[3]) {
    if(!HandsMath::Detail::Orthonormal(gripAxes,false)||!HandsMath::Detail::Orthonormal(wrist,false))return false;
    for(unsigned a=0;a<3;++a){forward[a]=up[a]=0;
        for(unsigned row=0;row<3;++row){forward[a]-=gripAxes[row*3+2]*wrist[row*3+a];up[a]+=gripAxes[row*3+1]*wrist[row*3+a];}}
    return true;
}
// Projectile-align is primarily a spawn locator. Its first row is not a
// universal barrel axis: several long guns are authored along its local X.
// Select the signed locator axis pointing from the authored grip to the
// muzzle; the grip's up keeps weapon roll independent of arbitrary locator roll.
inline bool BarrelAxes(const float locator[9], const float muzzle[3],
                       const float grip[9], const float gripPosition[3],
                       float forward[3], float up[3], int* selectedAxis=nullptr) {
    using namespace HandsMath::Detail;
    if (!Orthonormal(locator,false) || !Orthonormal(grip,false) ||
        !Finite(muzzle,3) || !Finite(gripPosition,3) || !forward || !up) return false;
    float delta[3]{}; double lengthSquared=0;
    for(int i=0;i<3;++i) {delta[i]=muzzle[i]-gripPosition[i];lengthSquared+=delta[i]*delta[i];}
    if(lengthSquared<1e-6) return false;
    int best=0; float bestDot=0;
    for(int row=0;row<3;++row) {
        float dot=0;for(int i=0;i<3;++i)dot+=locator[row*3+i]*delta[i];
        if(std::fabs(dot)>std::fabs(bestDot)) {best=row;bestDot=dot;}
    }
    const float sign=bestDot<0?-1.f:1.f;
    float f[3]{},u[3]{};float projection=0;
    for(int i=0;i<3;++i) {f[i]=sign*locator[best*3+i];projection+=grip[3+i]*f[i];}
    double upSquared=0;
    for(int i=0;i<3;++i) {u[i]=grip[3+i]-projection*f[i];upSquared+=u[i]*u[i];}
    if(upSquared<1e-6) return false;
    for(int i=0;i<3;++i) {forward[i]=f[i];up[i]=static_cast<float>(u[i]/std::sqrt(upSquared));}
    if(selectedAxis)*selectedAxis=best;
    return true;
}
}
