#include "ui_plane.hpp"
#include "native_ui_camera.hpp"
#include "native_inventory_camera.hpp"
#include "vr_wrist_ring.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
#include <map>

int main() {
    const float fovs[2][4]{{1.4f,.8f,1.1f,.9f},{.85f,1.45f,1.0f,1.2f}};
    const float eyes[2][3]{{-.0315f,.004f,.010f},{.0315f,-.002f,-.005f}};
    constexpr float width=2.4f,distance=2.5f,aspect=.625f;
    for(bool perspective:{false,true})for(unsigned e=0;e<2;++e) {
        float projection[16]{1,0,0,0,0,1,0,0,0,0,.75f,perspective?1.f:0.f,0,0,-.25f,perspective?0.f:1.f};
        float original[16];std::memcpy(original,projection,sizeof(original));
        assert(UIPlane::Project(projection,fovs[e],eyes[e],width,distance,aspect));
        for(unsigned row=0;row<4;++row) {
            assert(projection[row*4+2]==original[row*4+2]);
            assert(projection[row*4+3]==original[row*4+3]);
        }
        for(float x:{-1.f,0.f,1.f})for(float y:{-1.f,0.f,1.f}) {
            // Original UI clip coordinates at unit W; independently invert
            // the headset projection and recover one common physical plane.
            const float clipX=projection[0]*x+projection[perspective?8:12];
            const float clipY=projection[5]*y+projection[perspective?9:13];
            const float rayX=(clipX*(fovs[e][0]+fovs[e][1])-(fovs[e][0]-fovs[e][1]))/2;
            const float rayY=(clipY*(fovs[e][2]+fovs[e][3])-(fovs[e][3]-fovs[e][2]))/2;
            const float pointX=eyes[e][0]+rayX*(distance+eyes[e][2]);
            const float pointY=eyes[e][1]+rayY*(distance+eyes[e][2]);
            assert(std::fabs(pointX-x*width*.5f)<1e-5f);
            assert(std::fabs(pointY-y*width*aspect*.5f)<1e-5f);
        }
    }
    float identity[16]{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};float saved[16];
    std::memcpy(saved,identity,sizeof(saved));float invalid[4]{1,1,1,std::numeric_limits<float>::quiet_NaN()};
    assert(!UIPlane::Project(identity,invalid,eyes[0],width,distance,aspect));
    assert(!UIPlane::Project(identity,fovs[0],eyes[0],width,.1f,aspect));
    assert(!UIPlane::Project(identity,fovs[0],eyes[0],width,distance,0));
    assert(std::memcmp(saved,identity,sizeof(saved))==0);
    {
        using namespace VRWristRing;
        const float bottle[]{3,12,4},up[]{0,1,0};
        const auto upright=PreviewPose(bottle,up,false);
        assert(upright.x==0&&upright.y==1&&upright.z==0);
        const float pistol[]{22,12,4},barrel[]{1,0,0};
        const auto side=PreviewPose(pistol,barrel,true);
        assert(side.x==1&&side.y==0&&side.z==0);
        const auto quarter=PreviewYaw::At(2050).Apply(side);
        assert(quarter.z<-.9f&&quarter.y==0&&PreviewYaw::At(2050).Apply(upright).y==1);
        const float phone[]{5,1,12},longEdge[]{0,0,1};
        const auto portrait=PreviewPose(phone,longEdge,false);
        assert(portrait.x==0&&portrait.y==1&&portrait.z==0);
        const Wrist hand{{-.21f,-.30f,.52f}};
        const auto center=hand.At(Hover);
        assert(center.x==hand.position[0]&&center.y>hand.position[1]&&center.z>hand.position[2]);
        Slot seats[Visible]{};
        assert(Seats(0,0,0,seats)==0&&Seats(3,3,0,seats)==0);
        assert(Seats(24,0,0,seats)==7&&seats[2].index==23&&seats[3].index==0);
        assert(Seat(seats[3].angle).z<Seat(seats[0].angle).z);
        for(const auto& slot:seats){const auto xy=Seat(slot.angle);assert(xy.y==0&&std::fabs(std::hypot(xy.x,xy.z)-.094f)<.0001f);}
        Motion motion;
        assert(motion.Update(4,1000,23,24)==0);
        const auto advance=motion.Update(4,1016,0,24);
        assert(advance==1&&Seats(24,0,advance,seats)==7&&seats[2].angle==0);
        assert(motion.Update(4,1090,0,24)<advance);
        assert(motion.Update(5,1100,2,24)==0);
    }
    constexpr std::uintptr_t exe=0x400000,data=0x100000,osd=0x200000,camera=0x300000,playerCamera=0x400000;
    std::map<std::uintptr_t,std::uintptr_t> memory{{data+0xa4c,osd},{osd+0x38,camera},{camera,exe+0x369a44}};
    const auto read=[&](std::uintptr_t a,std::uintptr_t& output){
        const auto found=memory.find(a);if(found==memory.end())return false;output=found->second;return true;
    };
    const auto savedMemory=memory;
    assert(NativeUICamera::Resolve(exe,data,read)==camera);
    assert(NativeUICamera::Matches(camera,camera,playerCamera));
    assert(!NativeUICamera::Matches(playerCamera,camera,playerCamera));
    assert(!NativeUICamera::Matches(camera,camera,camera));
    assert(memory==savedMemory);
    memory[camera]=exe+0x38df5c;assert(!NativeUICamera::Resolve(exe,data,read)); // Player/foreign camera.
    memory.erase(osd+0x38);assert(!NativeUICamera::Resolve(exe,data,read));
    // The inventory's 3D models use ItemViewCamera, not OsdCamera. Only its
    // verified owning navigator can grant the per-eye projection exception.
    constexpr std::uintptr_t navigator=0x500000,itemCamera=0x600000,root=0x700000;
    memory={{navigator,exe+0x3a3e9c},{navigator+0x1fc0,itemCamera},
        {itemCamera,exe+0x369a44},{itemCamera+4,root}};
    const auto itemMemory=memory;
    assert(NativeInventoryCamera::Resolve(exe,navigator,read)==itemCamera);
    assert(NativeInventoryCamera::Matches(itemCamera,itemCamera,playerCamera,camera));
    assert(!NativeInventoryCamera::Matches(playerCamera,itemCamera,playerCamera,camera));
    assert(!NativeInventoryCamera::Matches(camera,itemCamera,playerCamera,camera));
    assert(!NativeInventoryCamera::Matches(itemCamera,itemCamera,itemCamera,camera));
    assert(!NativeInventoryCamera::Matches(itemCamera,itemCamera,playerCamera,itemCamera));
    assert(memory==itemMemory);
    memory[navigator]=exe+0x381a84;assert(!NativeInventoryCamera::Resolve(exe,navigator,read)); // Window is not its navigator.
    memory=itemMemory;memory[itemCamera]=exe+0x38df5c;assert(!NativeInventoryCamera::Resolve(exe,navigator,read));
    memory=itemMemory;memory.erase(itemCamera+4);assert(!NativeInventoryCamera::Resolve(exe,navigator,read));
    memory=itemMemory;memory[navigator+0x1fc0]=0;assert(!NativeInventoryCamera::Resolve(exe,navigator,read));
    std::puts("Native UI plane: asymmetric eye FOV, finite distance, common corners/centre, aspect, unchanged depth and atomic invalid-input rejection PASS");
}
