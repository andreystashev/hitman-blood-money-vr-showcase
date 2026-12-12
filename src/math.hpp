#pragma once
#include <cmath>
#include <cstring>
struct HeadPose { float r[3][3]; float p[3]; double sensorTime; unsigned long tick; bool valid; };
inline void RelativeRotation(const HeadPose& zero, const HeadPose& pose, float out[3][3]) {
    for (int i=0;i<3;++i) for(int j=0;j<3;++j) {
        out[i][j]=0;
        for(int k=0;k<3;++k) out[i][j]+=zero.r[k][i]*pose.r[k][j];
    }
}
// Glacier stores its local basis in forward, up, right order; OpenVR is right, up, back.
inline void ApplyHeadRotation(float* basis, const float r[3][3]) {
    float b[9]; std::memcpy(b,basis,sizeof(b));
    for(int k=0;k<3;++k) {
        basis[k]   = b[k]*r[2][2]-b[3+k]*r[1][2]-b[6+k]*r[0][2];
        basis[3+k] =-b[k]*r[2][1]+b[3+k]*r[1][1]+b[6+k]*r[0][1];
        basis[6+k] =-b[k]*r[2][0]+b[3+k]*r[1][0]+b[6+k]*r[0][0];
    }
}
