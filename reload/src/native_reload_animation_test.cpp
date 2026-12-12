#include "native_reload_animation.hpp"
#include "shot_slide.hpp"
#include <cassert>
#include <cstdio>
int main(){
    ShotSlide::Cycle shot;
    assert(shot.Tick(1,1,100,true,1,false,0)>.3f);
    assert(shot.Tick(1,1,118,true,0,false,0)==1);
    assert(shot.Tick(1,1,160,true,0,false,0)>.5f);
    assert(shot.Tick(1,1,210,true,0,false,0)==0);
    shot.Tick(1,1,300,true,1,false,0);
    assert(shot.Tick(1,1,310,true,0,true,.2f)==.2f);
    assert(shot.Tick(1,1,320,true,0,false,0)==0);
    shot.Tick(1,1,400,true,1,false,0);
    assert(shot.Tick(2,1,405,true,0,false,0)==0);
    shot.Tick(2,1,500,true,1,false,0);
    assert(shot.Tick(2,1,505,false,0,false,0)==0);
    unsigned char weapon[0x100]{},model[0x24]{},header[0x40]{},manager[0x20]{},data[64]{};
    std::int16_t lookup[512];std::fill(std::begin(lookup),std::end(lookup),std::int16_t(-1));lookup[130]=48;
    NativeReloadAnimation::Local locals[15]{};WeaponParts::Definition definitions[15]{};WeaponParts::Bone rest[15]{};
    for(auto& p:rest)p.basis[2]=p.basis[4]=p.basis[6]=1;
    definitions[4].parent=definitions[6].parent=1;
    auto put=[](void* p,unsigned at,const auto& v){std::memcpy(static_cast<unsigned char*>(p)+at,&v,sizeof(v));};
    put(weapon,0xFC,reinterpret_cast<std::uintptr_t>(header));put(header,4,std::int16_t(5));put(header,8,2u);put(header,0x14,16u);
    put(manager,0x10,reinterpret_cast<std::uintptr_t>(data));put(manager,0x14,64u);data[16]=1;put(data,17,std::uint16_t(130));
    put(model,4,reinterpret_cast<std::uintptr_t>(locals));put(model,0x20,reinterpret_cast<std::uintptr_t>(lookup));
    WeaponParts::Model part{};part.model=reinterpret_cast<std::uintptr_t>(model);part.definitions=reinterpret_cast<std::uintptr_t>(definitions);
    part.rest=reinterpret_cast<std::uintptr_t>(rest);part.count=15;part.frame=1;part.slide=4;part.longSlide=6;
    const auto managerPointer=reinterpret_cast<std::uintptr_t>(manager);
    auto read=[&](std::uintptr_t at,auto& value){
        if(at==0x5BC998){std::memcpy(&value,&managerPointer,sizeof(managerPointer));return true;}
        SIZE_T n=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);};
    unsigned calls=0;auto decode=[&](auto h,auto l,WeaponParts::Bone* bones,float frame,auto m){
        assert(h==reinterpret_cast<std::uintptr_t>(header)&&l==reinterpret_cast<std::uintptr_t>(lookup)&&m==managerPointer);++calls;
        const float positions[]{-4,-4,-4,-2,0};bones[4].position[2]=positions[unsigned(frame)];bones[6].position[2]=2*positions[unsigned(frame)];};
    NativeReloadAnimation::Curve curve{};
    assert(NativeReloadAnimation::Build(0x10000,reinterpret_cast<std::uintptr_t>(weapon),part,read,decode,curve));
    assert(calls==5&&curve.frames==5&&curve.closed==4&&curve.open[0]==2&&curve.open[1]==2);
    float sampled[3]{};NativeReloadAnimation::Sample(curve,0,.5f,sampled);assert(sampled[2]==-2);
    NativeReloadAnimation::Sample(curve,1,1,sampled);assert(sampled[2]==-8);
    NativeReloadAnimation::Curve sideways=curve;
    for(unsigned f=0;f<sideways.frames;++f){sideways.delta[0][f][0]=sideways.delta[0][f][2];sideways.delta[0][f][2]=0;}
    NativeReloadAnimation::LinearBolt(sideways,0,.5f,9,sampled);
    assert(sampled[0]==0&&sampled[1]==0&&sampled[2]==-2); // Sideways authored bone cannot pull across receiver.
    NativeReloadAnimation::LinearBolt({},0,1,9,sampled);assert(sampled[2]==-9);
    // SG552 model is long along X, unlike the fallback test axis Z.
    const float forwardX[]{1,0,0},forwardMinusX[]{-1,0,0},forwardY[]{0,1,0};
    NativeReloadAnimation::LinearBolt(sideways,0,.5f,9,sampled,forwardX);
    assert(sampled[0]==-2&&sampled[1]==0&&sampled[2]==0);
    NativeReloadAnimation::LinearBolt(sideways,0,.5f,9,sampled,forwardMinusX);
    assert(sampled[0]==2&&sampled[1]==0&&sampled[2]==0);
    NativeReloadAnimation::LinearBolt({},0,1,9,sampled,forwardY);
    assert(sampled[0]==0&&sampled[1]==-9&&sampled[2]==0);
    lookup[130]=180;calls=0;assert(!NativeReloadAnimation::Build(0x10000,reinterpret_cast<std::uintptr_t>(weapon),part,read,decode,curve)&&calls==0);
    unsigned char rawData[512]{},rawLookup[256];std::fill(std::begin(rawLookup),std::end(rawLookup),std::uint8_t(0xff));rawLookup[130]=4;
    put(header,4,std::int16_t(7));put(header,8,16u);put(header,0x10,0u);put(header,0x14,32u);
    put(model,0xC,reinterpret_cast<std::uintptr_t>(rawLookup));put(manager,0x10,reinterpret_cast<std::uintptr_t>(rawData));put(manager,0x14,512u);
    put(rawData,0,1u);put(rawData,4,130u);
    for(unsigned f=0;f<7;++f){NativeReloadAnimation::Local pose{};const float z[]{0,-2,-4,-2,0,0,0};pose.position[2]=z[f];put(rawData,32+f*sizeof(pose),pose);}
    calls=0;assert(NativeReloadAnimation::Build(0x10000,reinterpret_cast<std::uintptr_t>(weapon),part,read,decode,curve)&&calls==0);
    assert(curve.open[0]==2&&curve.closedPart[0]==4);NativeReloadAnimation::Sample(curve,0,.5f,sampled);assert(sampled[2]==-2);
    // A sideways bolt/handle still has a real native stroke; it need not move along frame-forward.
    for(unsigned f=0;f<7;++f){NativeReloadAnimation::Local pose{};const float x[]{0,2,4,2,0,0,0};pose.position[0]=x[f];put(rawData,32+f*sizeof(pose),pose);}
    assert(NativeReloadAnimation::Build(0x10000,reinterpret_cast<std::uintptr_t>(weapon),part,read,decode,curve));
    NativeReloadAnimation::Sample(curve,0,1,sampled);assert(std::fabs(sampled[2])+std::fabs(sampled[0])>3.9f);
    // A revolver opens by rotation around its hinge, even with zero local
    // translation. Decode original quaternion channels and retain the pivot.
    for(unsigned i=0;i<15;++i){locals[i].quat[3]=1;definitions[i].parent=i?0:0xffffffffu;}
    definitions[4].parent=1;
    for(unsigned f=0;f<7;++f){NativeReloadAnimation::Local pose{};const float angles[]{0,.5f,1.f,.5f,0,0,0};
        pose.quat[2]=std::sin(angles[f]*.5f);pose.quat[3]=std::cos(angles[f]*.5f);pose.position[0]=3;put(rawData,32+f*sizeof(pose),pose);}
    assert(NativeReloadAnimation::Build(0x10000,reinterpret_cast<std::uintptr_t>(weapon),part,read,decode,curve));
    WeaponParts::Bone open{};assert(curve.transforms[0]&&curve.open[0]==2&&NativeReloadAnimation::SampleTransform(curve,0,1,open));
    assert(std::fabs(open.basis[7]-std::sin(1.f))<.0001f&&std::fabs(open.position[0]-3)<.0001f);
    assert(!NativeReloadAnimation::PullAxis(curve,0,sampled)); // A hinge is not a guessed linear bolt.
    // Whole-gun animation motion cannot turn a VR cylinder upright. The
    // receiver is frozen; its hinge retains only the authored relative turn.
    WeaponParts::Bone receiver{},receiverMoved{},hinge{};receiver.basis[2]=receiver.basis[4]=receiver.basis[6]=1;
    receiverMoved=receiver;receiverMoved.position[0]=40;receiverMoved.position[1]=20;
    const float qMove[]{0,.70710678f,0,.70710678f};NativeReloadAnimation::QuaternionBasis(qMove,receiverMoved.basis);
    hinge=receiver;hinge.position[0]=3;
    const auto animated=NativeReloadAnimation::Rebase(hinge,receiver,receiverMoved);
    const auto frozen=NativeReloadAnimation::Rebase(animated,receiverMoved,receiver);
    for(unsigned a=0;a<9;++a)assert(std::fabs(frozen.basis[a]-hinge.basis[a])<.00001f);
    for(unsigned a=0;a<3;++a)assert(std::fabs(frozen.position[a]-hinge.position[a])<.00001f);
    WeaponParts::Bone child=hinge,opened=hinge,moved{};child.position[0]+=2;opened.position[1]+=5;
    assert(NativeReloadAnimation::DeltaPose(child,hinge,opened,moved)&&std::fabs(moved.position[0]-5)<.0001f&&std::fabs(moved.position[1]-5)<.0001f);
    // A longer installed clip can share the regular clip's authored channel.
    // Before the final stroke the native animation swings far outside the well.
    std::memcpy(definitions[4].name,"w_bone_clip",12);
    part.slide=part.longSlide=0;part.clip=5;part.clipRest=receiver;
    const float vertical[]{0,-28,-5.5f,-2.75f,0,0,0};
    for(unsigned f=0;f<7;++f){
        NativeReloadAnimation::Local pose{{0,0,0,1},{vertical[f]*.28f,vertical[f],0}};
        if(f==1)pose.position[2]=18;
        put(rawData,32+f*sizeof(pose),pose);
    }
    assert(NativeReloadAnimation::Build(0x10000,reinterpret_cast<std::uintptr_t>(weapon),part,read,decode,curve));
    assert(std::fabs(curve.magazineFeed.x-.26963f)<.0001f&&curve.magazineFeed.y>.96f&&std::fabs(curve.magazineFeed.z)<.0001f);
    put(header,0x14,500u);assert(!NativeReloadAnimation::Build(0x10000,reinterpret_cast<std::uintptr_t>(weapon),part,read,decode,curve));
    // The station poses are followed by an under-receiver approach and then
    // the actual muzzle-facing Remington shell feed stroke.
    WeaponParts::Bone shells[6]{receiver,receiver,receiver,receiver,receiver,receiver};
    shells[1].position[0]=34;shells[1].position[1]=-36;
    shells[2].position[0]=-2;shells[2].position[1]=-5;shells[2].position[2]=-10;
    shells[3].position[0]=.3f;shells[3].position[1]=-2.5f;shells[3].position[2]=-6.8f;
    const auto tube=NativeReloadAnimation::FindTubeFeed(shells,6,receiver);
    assert(tube.count==3&&tube.samples[0].position[2]==-10&&tube.samples[2].position[2]==0);
    shells[2].position[1]=5;shells[3].position[1]=2.5f;
    assert(!NativeReloadAnimation::FindTubeFeed(shells,6,receiver).count);
    std::puts("Native reload curve PASS: engine channel mapping, non-linear reload stroke, upgraded slide and malformed lookup rejection.");
}
