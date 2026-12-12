#include "math.hpp"
#include <cassert>
int main(){
    float b[9]={0,0,1,0,1,0,1,0,0}, original[9];std::memcpy(original,b,sizeof b);
    float r[3][3]={{1,0,0},{0,1,0},{0,0,1}};ApplyHeadRotation(b,r);
    for(int i=0;i<9;++i)assert(b[i]==original[i]);
    r[0][0]=r[2][2]=0;r[0][2]=-1;r[2][0]=1;ApplyHeadRotation(b,r);
    assert(b[0]==1&&b[1]==0&&b[2]==0); // Left-handed camera forward follows OpenVR yaw.
    HeadPose p{};for(int i=0;i<3;++i)p.r[i][i]=1;
    RelativeRotation(p,p,r);assert(r[0][0]==1&&r[1][1]==1&&r[2][2]==1);
    const float a=0.4f;p.r[0][0]=p.r[2][2]=std::cos(a);p.r[0][2]=std::sin(a);p.r[2][0]=-std::sin(a);
    RelativeRotation(p,p,r);
    for(int i=0;i<3;++i)for(int j=0;j<3;++j)assert(std::fabs(r[i][j]-(i==j?1.f:0.f))<1e-6f);
    std::memcpy(b,original,sizeof b);ApplyHeadRotation(b,p.r);
    for(int i=0;i<3;++i)for(int j=0;j<3;++j){float dot=0;for(int k=0;k<3;++k)dot+=b[i*3+k]*b[j*3+k];assert(std::fabs(dot-(i==j?1.f:0.f))<1e-6f);}
    const float pitch[3][3]={{1,0,0},{0,0,-1},{0,1,0}};
    std::memcpy(b,original,sizeof b);ApplyHeadRotation(b,pitch);
    assert(b[0]==0&&b[1]==1&&b[2]==0); // Forward points up at +90deg OpenVR pitch.
    assert(b[3]==0&&b[4]==0&&b[5]==-1);
    const float roll[3][3]={{0,-1,0},{1,0,0},{0,0,1}};
    std::memcpy(b,original,sizeof b);ApplyHeadRotation(b,roll);
    assert(b[0]==0&&b[1]==0&&b[2]==1); // Roll leaves forward unchanged.
    assert(b[3]==-1&&b[4]==0&&b[5]==0);
    assert(b[6]==0&&b[7]==1&&b[8]==0);
}
