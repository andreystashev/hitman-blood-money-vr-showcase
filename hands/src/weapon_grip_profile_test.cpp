#include "weapon_grip_profile.hpp"
#include "weapon_grip_direct.hpp"
#include "../../src/hand_palm.hpp"
#include <cassert>
#include <iostream>
#include <limits>
int main(){
    // Capture is an inverse of rendering, including mirrored wrists, arbitrary
    // weapon rotation, non-default world units and Euler singularities.
    for(int hand=0;hand<2;++hand)for(int socket=0;socket<2;++socket)for(float units:{50.f,100.f,230.f})
        for(float pitch:{-90.f,-36.f,0.f,47.f,90.f}){
            WeaponGrip::Frame frame;const float forward[3]{.3f,.2f,.9f},up[3]{0,1,0};assert(WeaponGrip::Basis(forward,up,frame));
            frame.origin[0]=340;frame.origin[1]=170;frame.origin[2]=-200;
            WeaponGrip::Profile original;original.enabled=1;auto& pose=original.sockets[socket].hands[hand];
            pose.angles[0]=27;pose.angles[1]=pitch;pose.angles[2]=-71;pose.offset[0]=.018f;pose.offset[1]=-.024f;
            float axes[9]{};HandsMath::ControllerGripAxes(hand,axes);HandsMath::Transform wanted{},actual{};
            assert(WeaponGrip::Wrist(original,socket,hand,frame,units,wanted));
            auto captured=original;captured.sockets[socket].hands[hand].offset[0]=-.04f;
            const auto untouched=captured;assert(WeaponGrip::Capture(captured,socket,hand,frame,wanted,units));
            for(int s=0;s<2;++s){assert(std::memcmp(captured.sockets[s].position,untouched.sockets[s].position,sizeof(captured.sockets[s].position))==0);
                assert(std::memcmp(&captured.sockets[s].hands[1-hand],&untouched.sockets[s].hands[1-hand],sizeof(WeaponGrip::Pose))==0);}
            assert(WeaponGrip::Wrist(captured,socket,hand,frame,units,actual));
            for(int a=0;a<3;++a)assert(std::fabs(wanted.position[a]-actual.position[a])<.001f);
            for(int a=0;a<9;++a)assert(std::fabs(wanted.rotation[a]-actual.rotation[a])<.001f);
            auto rejected=captured;wanted.position[0]+=5000;assert(!WeaponGrip::Capture(rejected,socket,hand,frame,wanted,units));
            assert(WeaponGrip::Serialize({{4,rejected}})==WeaponGrip::Serialize({{4,captured}}));
        }
    using namespace WeaponGrip;Profile p;p.enabled=1;p.sockets[0].position[0]=.035f;p.sockets[1].position[0]=-.02f;p.sockets[1].position[1]=.065f;p.sockets[1].position[2]=.47f;
    p.sockets[1].hands[0].offset[1]=-.015f;p.sockets[1].hands[0].angles[2]=37;
    p.modelValid=1;p.model.origin[0]=.02f;p.model.origin[2]=-.15f;
    p.sockets[0].hands[1].angles[1]=-25;p.sockets[0].hands[1].curl=.8f;p.sockets[0].hands[1].elbow=45;
    assert(Valid(p));Library library{{4,p},{0xBA,Profile{}}},read;
    const auto text=Serialize(library);assert(Parse(text,read));assert(text==Serialize(read));
    const auto baseline=Serialize(read);
    for(const auto& bad:{std::string("[GripProfiles]\nVersion=2\n"),text+"S0.Radius=nan\n",text+"S0.Radius=999\n",text+"S0.Radius=\n",text+"[Weapon_4]\nEnabled=1\n"}){assert(!Parse(bad,read));assert(Serialize(read)==baseline);}
    Profile vertical=p;vertical.sockets[1].position[1]=-.045f;vertical.sockets[1].hands[0].angles[2]=90;
    library[{4,4294967294u}]=vertical;
    const auto customized=Serialize(library);
    assert(Parse(customized,read)&&Serialize(read)==customized);
    assert(Find(read,{4,4294967294u})->second.sockets[1].position[1]==-.045f);
    assert(Find(read,{4,27})->second.sockets[1].position[1]==p.sockets[1].position[1]);
    assert(!Parse(customized+"[Weapon_4.Variant_4294967296]\n",read)&&Serialize(read)==customized);
    Frame w;const float f[3]{.6f,0,.8f},u[3]{0,1,0};assert(Basis(f,u,w));w.origin[0]=13;w.origin[1]=142;w.origin[2]=-33;
    struct Palm {float x,y,z;};
    for(int socket=0;socket<2;++socket)for(int source=0;source<2;++source){
        Profile oneHand{};auto& s=oneHand.sockets[socket];s.position[0]=.027f;
        auto& pose=s.hands[source];pose.offset[0]=-.064f;pose.offset[1]=.028f;
        pose.angles[0]=21;pose.angles[1]=-37;pose.angles[2]=13;
        HandsMath::Transform native{},mirrored{};
        assert(Wrist(oneHand,socket,source,w,100,native)&&Wrist(oneHand,socket,1-source,w,100,mirrored));
        float nativePoint[3],mirrorPoint[3];
        WristPoint(oneHand,socket,source,nativePoint);WristPoint(oneHand,socket,1-source,mirrorPoint);
        assert(std::fabs(nativePoint[0]+.037f)<.0001f&&nativePoint[2]==mirrorPoint[2]);
        {
            assert(std::fabs(mirrorPoint[0]-.037f)<.0001f&&mirrorPoint[1]==nativePoint[1]);
            const auto palm=HandPalm::Center<Palm>(native.rotation,native.position,100);
            const auto otherPalm=HandPalm::Center<Palm>(mirrored.rotation,mirrored.position,100);
            const float a[]{palm.x-w.origin[0]/100,palm.y-w.origin[1]/100,palm.z-w.origin[2]/100};
            const float b[]{otherPalm.x-w.origin[0]/100,otherPalm.y-w.origin[1]/100,otherPalm.z-w.origin[2]/100};
            float localA[3],localB[3];Local(w,a,localA);Local(w,b,localB);
            assert(std::fabs(localA[0]+localB[0])<.001f&&std::fabs(localA[1]-localB[1])<.001f&&std::fabs(localA[2]-localB[2])<.001f);
        }
        // An explicit second calibration takes precedence over reflection.
        s.hands[1-source].offset[0]=.012f;
        WristPoint(oneHand,socket,1-source,mirrorPoint);
        assert(std::fabs(mirrorPoint[0]-.039f)<.0001f);
    }
    // Both hand attachments produce the SAME weapon coordinates and preserve
    // arbitrary world vectors after visual pose correction/counter-transform.
    for(int hand=0;hand<2;++hand)for(int socket=0;socket<2;++socket){
        float grip[9]{};assert(HandsMath::ControllerGripAxes(hand,grip));HandsMath::Transform native{},visual{};
        assert(NativeWrist(grip,w,native));float actualF[3]{},actualU[3]{};assert(HandsWeaponGrip::WorldAxes(grip,native.rotation,actualF,actualU));
        for(int a=0;a<3;++a){assert(std::fabs(actualF[a]-f[a])<.0001f);assert(std::fabs(actualU[a]-u[a])<.0001f);}
        assert(Wrist(p,socket,hand,w,100,visual));float offset[3]{},basis[9]{};assert(AttachmentDelta(visual,native,offset,basis));
        const float child[3]{17,-4,39};float virtualPoint[3]{},actualPoint[3]{},correctedLocal[3]{};Frame delta;std::memcpy(delta.basis,basis,sizeof(basis));Vector(delta,child,correctedLocal);for(int a=0;a<3;++a)correctedLocal[a]+=offset[a];
        Frame visualFrame{},nativeFrame{};std::memcpy(visualFrame.basis,visual.rotation,sizeof(visual.rotation));std::memcpy(visualFrame.origin,visual.position,sizeof(visual.position));std::memcpy(nativeFrame.basis,native.rotation,sizeof(native.rotation));std::memcpy(nativeFrame.origin,native.position,sizeof(native.position));
        Point(visualFrame,correctedLocal,1,actualPoint);Point(nativeFrame,child,1,virtualPoint);
        for(int a=0;a<3;++a)assert(std::fabs(actualPoint[a]-virtualPoint[a])<.001f);
        // A round trip between sockets never recaptures or accumulates offsets.
        float worldPoint[3]{},localPoint[3]{};Point(w,p.sockets[socket].position,100,worldPoint);for(int a=0;a<3;++a)worldPoint[a]=(worldPoint[a]-w.origin[a])/100;Local(w,worldPoint,localPoint);
        for(int a=0;a<3;++a)assert(std::fabs(localPoint[a]-p.sockets[socket].position[a])<.0001f);
    }
    // Dropped-model placement uses measured attachment coordinates, not its
    // broad pickup segment or last frame's wrist location.
    Frame floor{};floor.origin[0]=235;floor.origin[2]=-127;Frame socketFrame{};
    assert(ModelFrame(p,floor,100,socketFrame));assert(std::fabs(socketFrame.origin[0]-237)<.0001f);assert(std::fabs(socketFrame.origin[2]+142)<.0001f);
    Profile invalid=p;invalid.sockets[1].hands[0].angles[1]=std::numeric_limits<float>::quiet_NaN();assert(!Valid(invalid));
    for(int i=0;i<1000;++i)Edit(p,5,1,0,1,false);assert(p.sockets[1].radius<=.25f);for(int i=0;i<1000;++i)Edit(p,14,1,0,-1,false);assert(p.sockets[1].hands[0].elbow>=-120);
    std::cout<<"Weapon grip profile: validated persistence, both hands/sockets, attachment counter-transform, nonaccumulating coordinates PASS\n";
}
