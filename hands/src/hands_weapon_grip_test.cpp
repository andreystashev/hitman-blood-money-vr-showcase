#include "hands_weapon_grip.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

void Require(bool value,const char* name) {if(!value){std::fprintf(stderr,"FAIL barrel geometry: %s\n",name);std::exit(1);}}
bool Same(const float v[3],float x,float y,float z) {return std::fabs(v[0]-x)<.001&&std::fabs(v[1]-y)<.001&&std::fabs(v[2]-z)<.001;}
int main() {
    for(int hand=0;hand<2;++hand){
        float axes[9]{},forward[3]{},up[3]{};
        const float localForward[3]{hand?1.f:-1.f,0,0},localUp[3]{0,1,0};
        Require(HandsMath::WristAxesForMuzzle(localForward,localUp,axes),"construct authored grip axes");
        // A world wrist whose rows are the authored Touch axes: Touch forward is -Z.
        Require(HandsWeaponGrip::WorldAxes(axes,axes,forward,up)&&Same(forward,0,0,-1)&&Same(up,0,1,0),
            "reload frame inverts authored grip axes symmetrically for either hand");
    }
    const float identity[9]={0,0,1,0,1,0,1,0,0},gripPosition[3]={2,3,4};
    float muzzle[3]={72,5,4},f[3]{},u[3]{};int axis=-1;
    Require(HandsWeaponGrip::BarrelAxes(identity,muzzle,identity,gripPosition,f,u,&axis)&&axis==2&&Same(f,1,0,0)&&Same(u,0,1,0),
        "long-gun local X bore follows muzzle, despite locator Z forward");
    muzzle[0]=-72;
    Require(HandsWeaponGrip::BarrelAxes(identity,muzzle,identity,gripPosition,f,u,&axis)&&Same(f,-1,0,0),"signed barrel direction");
    muzzle[0]=3;muzzle[2]=24;
    Require(HandsWeaponGrip::BarrelAxes(identity,muzzle,identity,gripPosition,f,u,&axis)&&axis==0&&Same(f,0,0,1),"Z-authored pistol retains its own bore");
    const float rotated[9]={1,0,0,0,1,0,0,0,-1};muzzle[0]=72;muzzle[2]=4;
    Require(HandsWeaponGrip::BarrelAxes(rotated,muzzle,identity,gripPosition,f,u,&axis)&&axis==0&&Same(f,1,0,0),"rotated locator selects the same physical bore");
    const float rolledLocator[9]={0,1,0,-1,0,0,0,0,-1};muzzle[0]=2;muzzle[2]=-60;
    Require(HandsWeaponGrip::BarrelAxes(rolledLocator,muzzle,identity,gripPosition,f,u,&axis)&&Same(f,0,0,-1)&&Same(u,0,1,0),
        "weapon roll follows authored grip, not an arbitrary muzzle-locator roll");
    std::memcpy(muzzle,gripPosition,sizeof(muzzle));
    Require(!HandsWeaponGrip::BarrelAxes(identity,muzzle,identity,gripPosition,f,u),"missing bore baseline rejected");
    muzzle[0]=NAN;
    Require(!HandsWeaponGrip::BarrelAxes(identity,muzzle,identity,gripPosition,f,u),"invalid geometry rejected");
    std::puts("Authored firearm barrel/grip geometry tests PASS: long guns, pistol axes, signs and roll.");
}
