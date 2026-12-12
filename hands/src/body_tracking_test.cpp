#include "../../src/body_heading.hpp"
#include "../../src/action_heading.hpp"
#include "../../src/shared_pouch_heading.hpp"
#include "../../src/camera_anchor.hpp"
#include "../../src/gameplay_eye_anchor.hpp"
#include "../../src/camera_eye_offset.hpp"
#include "../../src/tracking_origin.hpp"
#include "../../src/head_locomotion.hpp"
#include "../../src/room_scale.hpp"
#include "../../src/crouch_policy.hpp"
#include "../../src/seated_eye.hpp"
#include "hands_math.hpp"
#include "hands_hostage_pose.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
namespace {
constexpr float Pi=3.14159265359f;
bool Close(float a,float b){return std::fabs(a-b)<.0002f;}
void NativeYaw(float yaw,float b[9]){const float c=std::cos(yaw),s=std::sin(yaw);const float v[9]={s,0,c,0,1,0,c,0,-s};std::memcpy(b,v,sizeof(v));}
void Head(float yaw,float pitch,HeadPose& p) {
    const float c=std::cos(yaw),s=std::sin(yaw),cp=std::cos(pitch),sp=std::sin(pitch);
    const float r[9]={c,s*sp,s*cp,0,cp,-sp,-s,c*sp,c*cp};
    std::memcpy(p.r,r,sizeof(r));p.valid=true;p.tick=100;
}
void Calibration() {
    const float native[9]={0,0,1,0,1,0,1,0,0},ground[3]={100,250,300};
    for(float pitch:{-Pi/2,-.8f,0.f,.8f,Pi/2}) {
        HeadPose head{};Head(.7f,pitch,head);head.p[0]=.2f;head.p[1]=.95f;head.p[2]=-.3f;
        auto zero=TrackingReference::Calibrate(head);assert(zero.valid&&Close(zero.p[1],.95f));
        float relative[3][3];RelativeRotation(zero,head,relative);
        float b[9];std::memcpy(b,native,sizeof(b));ApplyHeadRotation(b,relative);
        assert(Close(b[0],0)&&Close(b[1],std::sin(pitch))&&Close(b[2],std::cos(pitch)));
        float eye[3]{},delta[3];TrackingReference::FloorAnchor(ground,100,eye);
        assert(HeadDisplacement(native,&zero.r[0][0],zero.p,head.p,100,delta));
        assert(Close(eye[1]+delta[1],420)); // Calibrated posture has zero physical displacement.
        head.p[1]=1.82f;Head(.7f,0,head);
        assert(HeadDisplacement(native,&zero.r[0][0],zero.p,head.p,100,delta));
        assert(Close(eye[1]+delta[1],470)); // Physical rise retains the shared 50 cm lean safety bound.
        for(float trackedHeight:{.61f,1.82f}){
            const float tracked[]{zero.p[0]+.12f,trackedHeight,zero.p[2]};
            assert(HorizontalHeadDisplacement(native,&zero.r[0][0],zero.p,tracked,100,delta));
            assert(Close(eye[1]+delta[1],420)&&Close(std::hypot(delta[0],delta[2]),12));
        }
        const auto recentered=TrackingReference::Calibrate(head);assert(Close(recentered.p[1],1.82f));
    }
    HeadPose tilted{};Head(.6f,-.7f,tilted);float combined[9]{};
    const float roll[9]={.70710678f,-.70710678f,0,.70710678f,.70710678f,0,0,0,1};
    for(unsigned row=0;row<3;++row)for(unsigned col=0;col<3;++col)for(unsigned k=0;k<3;++k)
        combined[row*3+col]+=tilted.r[row][k]*roll[k*3+col];
    float yaw=0;assert(TrackingReference::Heading(combined,yaw)&&Close(yaw,.6f)); // Tilted ear must not steer body.
    // Native recoil through the vertical singularity cannot reverse world yaw.
    for(float pitch:{-1.7f,-Pi/2,-.3f,0.f,.3f,Pi/2,1.7f}) {
        float b[9],clean[9],position[3];NativeYaw(.9f,b);
        const float r[3][3]={{1,0,0},{0,std::cos(pitch),-std::sin(pitch)},{0,std::sin(pitch),std::cos(pitch)}};
        ApplyHeadRotation(b,r);assert(BuildCameraAnchor(b,ground,clean,position));
        assert(Close(clean[0],std::sin(.9f))&&Close(clean[2],std::cos(.9f))&&clean[1]==0);
    }
}
void SeatedCalibration() {
    TrackingReference::SessionReference mission;
    HeadPose physical{},reference{};Head(0,0,physical);physical.p[1]=.8f;
    reference=TrackingReference::Calibrate(physical,true);
    physical.p[1]=1.82f;physical.p[0]=.2f;physical.p[2]=-.3f;physical.tick=200;Head(.7f,0,physical);
    assert(!mission.Tick(47,1,false,physical,reference)); // Loading/cutscenes cannot sample the height.
    assert(!mission.Tick(47,1,true,physical,reference));
    physical.tick=351;assert(mission.Tick(47,1,true,physical,reference)&&Close(reference.p[1],1.82f));
    assert(Close(reference.p[0],.2f)&&Close(reference.p[2],-.3f));
    float relative[3][3];RelativeRotation(reference,physical,relative);assert(Close(relative[0][0],1)&&Close(relative[0][2],0));
    const auto settled=reference;
    physical.p[1]=1.6f;physical.tick=600;
    assert(!mission.Tick(47,1,true,physical,reference)&&Close(reference.p[1],1.82f)); // Later actions/lean cannot recalibrate.
    assert(!std::memcmp(&settled,&reference,sizeof(reference)));
    assert(!mission.Tick(47,2,true,physical,reference));physical.tick=751;
    assert(mission.Tick(47,2,true,physical,reference)&&Close(reference.p[1],1.6f)); // Next mission calibrates afresh.
    TrackingReference::SessionReference turning;physical.tick=1000;
    assert(!turning.Tick(47,3,true,physical,reference));
    Head(1,0,physical);physical.tick=1151;assert(!turning.Tick(47,3,true,physical,reference));
    physical.p[0]+=.1f;physical.tick=1302;assert(!turning.Tick(47,3,true,physical,reference));
    physical.tick=1453;assert(turning.Tick(47,3,true,physical,reference)); // Full pose, not just height, must settle.
    SeatedEye::Anchor stable;
    assert(Close(stable.Tick(47,1,true,false,156,100,100),156));
    assert(Close(stable.Tick(47,1,true,false,156,221,100),156));
    assert(Close(stable.Tick(47,1,true,false,168,250,100),156));
    assert(Close(stable.Tick(47,1,false,false,190,300,100),156));
    assert(Close(stable.Tick(47,1,true,true,120,400,100),120));
    assert(Close(stable.Tick(47,1,true,true,92,500,100),92));
    assert(Close(stable.Tick(47,1,true,true,92,621,100),92));
    assert(Close(stable.Tick(47,1,true,true,110,800,100),92));
    assert(Close(stable.Tick(47,1,true,false,166,900,100),156));
    assert(Close(stable.Tick(47,2,true,false,130,1000,100),130));
    assert(Close(stable.Tick(47,2,true,false,156,1050,100),156));
    assert(Close(stable.Tick(47,2,true,false,156,1171,100),156));
    assert(Close(stable.Tick(47,2,true,false,168,1200,100),156));
    NativeActionView cached;
    float root[9]{},point[3]{},view[12]{},origin[3]{0,.4f,0},drop=0;
    NativeYaw(0,root);std::memcpy(view,root,sizeof(root));view[10]=156;
    const std::uintptr_t geometry=1000,parent=0;
    const auto read=[&](std::uintptr_t at,auto& value){
        switch(at){
        case 51:std::memcpy(&value,&geometry,sizeof(value));return true;
        case 1000:std::memcpy(&value,root,sizeof(value));return true;
        case 1000+0x24:std::memcpy(&value,point,sizeof(value));return true;
        case 1000+0x50:std::memcpy(&value,&parent,sizeof(value));return true;
        default:return false;
        }
    };
    assert(cached.Remember(47,1,read,view,origin,5,100));
    point[2]=25;float output[12]{},heldOrigin[3]{};
    assert(cached.BridgeGap(47,1,250,read,100,output,heldOrigin,drop));
    assert(Close(output[10],156)&&Close(output[11],25)&&Close(drop,5)&&Close(heldOrigin[1],.4f));
    assert(!cached.BridgeGap(48,1,250,read,100,output,heldOrigin,drop));
    assert(!cached.BridgeGap(47,1,281,read,100,output,heldOrigin,drop));
    assert(cached.Recenter(47,2)&&Close(cached.position[1],156)&&cached.origin[1]==0);
    assert(!cached.BridgeGap(47,2,250,read,100,output,heldOrigin,drop));
    assert(!cached.Recenter(48,3)&&cached.reference==2);
    // The hands solver can remain idle for seconds after a native action list
    // closes. A trusted gameplay eye follows the live actor through that gap.
    view[11]=10;point[2]=0;
    assert(cached.Remember(47,1,read,view,origin,5,100));
    GameplayEyeAnchor gameplay;
    gameplay.Remember(cached,7,geometry,true,100);
    assert(!cached.BridgeGap(47,1,2100,read,100,output,heldOrigin,drop));
    NativeYaw(Pi/2,root);point[0]=30;point[1]=12;point[2]=25;
    assert(gameplay.Follow(47,7,1,geometry,true,read,output,heldOrigin,drop));
    assert(Close(output[0],1)&&Close(output[2],0)&&Close(output[9],40)&&
           Close(output[10],168)&&Close(output[11],25)&&Close(drop,5)&&Close(heldOrigin[1],.4f));
    assert(!gameplay.Follow(47,8,1,geometry,true,read,output,heldOrigin,drop));
    assert(!gameplay.Follow(47,7,2,geometry,true,read,output,heldOrigin,drop));
    assert(!gameplay.Follow(47,7,1,geometry+4,true,read,output,heldOrigin,drop));
    assert(!gameplay.Follow(47,7,1,geometry,false,read,output,heldOrigin,drop));
    point[0]=500;
    assert(gameplay.Follow(47,7,1,geometry,true,read,output,heldOrigin,drop));
    assert(Close(output[9],510));
    // A fresh-looking eye still in the previous room cannot replace the anchor.
    assert(cached.Remember(47,1,read,view,origin,5,2100));
    gameplay.Remember(cached,7,geometry,true,100);
    assert(gameplay.Follow(47,7,1,geometry,true,read,output,heldOrigin,drop));
    assert(Close(output[9],510));
    float body[9]{};NativeYaw(0,body);
    const float floor[]{100,250,300},identity[]{1,0,0,0,1,0,0,0,1};
    for(float seatHeight:{.8f,1.05f,1.4f}) {
        HeadPose head{};Head(0,0,head);head.p[0]=.2f;head.p[1]=seatHeight;head.p[2]=-.3f;
        auto reference=TrackingReference::Calibrate(head,true);
        assert(reference.valid&&Close(reference.p[1],seatHeight));
        const auto floorReference=TrackingReference::Calibrate(head);
        assert(Close(floorReference.p[1],seatHeight)); // Both modes share actual physical height.
        HandsMath::Transform controller{};std::memcpy(controller.rotation,identity,sizeof(identity));
        controller.position[0]=head.p[0]+.25f;controller.position[1]=head.p[1]-.2f;controller.position[2]=head.p[2]-.3f;
        CrouchPolicy::Camera crouch;
        for(float nativeDrop:{0.f,10.f,70.f,30.f,0.f}) {
            const float drop=crouch.Tick(47,reference.tick,nativeDrop,false,true,nativeDrop>0);
            float eye[3]{},delta[3]{};TrackingReference::FloorAnchor(floor,100,eye);eye[1]-=drop;
            assert(HeadDisplacement(body,&reference.r[0][0],reference.p,head.p,100,delta,drop));
            for(unsigned a=0;a<3;++a)eye[a]+=delta[a];
            assert(Close(eye[1],420-nativeDrop)); // Native button pose, not physical seated height.
            HandsMath::Transform hand{};
            assert(HandsMath::ApplyTrackedGrip(body,&reference.r[0][0],head.p,controller,identity,eye,100,1.5f,hand));
            assert(Close(hand.position[0],125)&&Close(hand.position[1],400-nativeDrop)&&Close(hand.position[2],330));
        }
        // Physically standing raises the headset and controllers together.
        // Native eye height stays at its in-game stance and both wrists stay relative to it.
        head.p[1]+=.37f;
        controller.position[1]+=.37f;
        float standingEye[3]{},standingDelta[3]{};TrackingReference::FloorAnchor(floor,100,standingEye);
        assert(HorizontalHeadDisplacement(body,&reference.r[0][0],reference.p,head.p,100,standingDelta));
        for(unsigned a=0;a<3;++a)standingEye[a]+=standingDelta[a];
        HandsMath::Transform standing{};
        assert(HandsMath::ApplyTrackedGrip(body,&reference.r[0][0],head.p,controller,identity,standingEye,100,1.5f,standing));
        assert(Close(standingEye[1],420)&&Close(standing.position[1],400));
        head.p[1]-=.37f;controller.position[1]-=.37f;
        head.p[1]+=.10f;
        float eye[3]{},delta[3]{};TrackingReference::FloorAnchor(floor,100,eye);
        assert(HeadDisplacement(body,&reference.r[0][0],reference.p,head.p,100,delta));
        for(unsigned a=0;a<3;++a)eye[a]+=delta[a];
        HandsMath::Transform hand{};
        assert(HandsMath::ApplyTrackedGrip(body,&reference.r[0][0],head.p,controller,identity,eye,100,1.5f,hand));
        assert(Close(eye[1],430)&&Close(hand.position[1],400));
        reference=TrackingReference::Calibrate(head,true); // Explicit F7 sets a new resting posture.
        assert(Close(reference.p[1],seatHeight+.10f));
        assert(HeadDisplacement(body,&reference.r[0][0],reference.p,head.p,100,delta)&&Close(delta[1],0));
    }
    HeadPose invalid{};Head(0,0,invalid);invalid.p[1]=std::numeric_limits<float>::quiet_NaN();
    assert(!TrackingReference::Calibrate(invalid,true).valid);
    invalid.p[1]=0;assert(!TrackingReference::Calibrate(invalid,true).valid); // Tracking startup is not a seat height.
    for(float physicalHeight:{.8f,1.6f}){
        HeadPose head{};Head(0,0,head);head.p[1]=physicalHeight;
        const auto reference=TrackingReference::Calibrate(head,true);
        for(float nativeHeight:{156.f,92.f,156.f}){
            float nativeEye[]{100,250+nativeHeight,300},eye[3]{},delta[3]{};
            TrackingReference::EyeAnchor(floor,nativeEye,100,true,eye);
            assert(HeadDisplacement(body,&reference.r[0][0],reference.p,head.p,100,delta));
            assert(Close(eye[1]+delta[1],250+nativeHeight)); // Current posture recentres to actual eyes, never 170cm.
        }
    }
}
void Heading() {
    BodyHeading::Engine engine;BodyHeading::Sample s{};s.player=47;s.calibration=1;s.tick=100;s.valid=s.armed=true;
    TrackingReference::Yaw(0,s.reference);TrackingReference::Yaw(0,s.head);NativeYaw(0,s.nativeBasis);
    auto out=engine.Tick(s);assert(out.turn==0);
    // Half-turn to the right. Native camera catches up in 20 degree increments.
    TrackingReference::Yaw(-Pi+.01f,s.head);s.tick+=20;out=engine.Tick(s);assert(out.turn==2.5f);
    for(unsigned step=1;step<=9;++step) {
        const float yaw=(Pi-.01f)*step/9;NativeYaw(yaw,s.nativeBasis);s.tick+=20;out=engine.Tick(s);
        assert(Close(out.consumed,yaw));float view[9];std::memcpy(view,s.nativeBasis,sizeof(view));BodyHeading::Compensate(view,out.consumed);
        const auto r=reinterpret_cast<const float (*)[3]>(s.head);ApplyHeadRotation(view,r);
        assert(Close(view[0],std::sin(Pi-.01f))&&Close(view[2],std::cos(Pi-.01f))); // No double yaw.
    }
    assert(out.turn==0&&std::fabs(out.error)<.001f);
    float forward[2]={0,1};assert(HeadRelativeMovement(s.reference,s.head,forward,out.consumed));
    assert(Close(forward[0],0)&&Close(forward[1],1)); // Walk forward after native body catches up.
    const float consumed=out.consumed;s.stick=1;NativeYaw(Pi+.4f,s.nativeBasis);s.tick+=20;out=engine.Tick(s);
    assert(Close(consumed,out.consumed)&&out.turn==0); // Manual turn is deliberately retained.
    s.stick=0;s.tick+=20;out=engine.Tick(s);assert(Close(consumed,out.consumed));
    s.valid=false;NativeYaw(-1,s.nativeBasis);s.tick+=20;out=engine.Tick(s);assert(out.turn==0);
    s.valid=true;s.tick+=20;out=engine.Tick(s);assert(Close(consumed,out.consumed)); // Scripted transition.
    s.calibration++;TrackingReference::Yaw(0,s.head);s.tick+=20;out=engine.Tick(s);assert(out.consumed==0&&out.turn==0);
    s.armed=false;TrackingReference::Yaw(1,s.head);s.tick+=20;out=engine.Tick(s);assert(out.turn==0);
    s.armed=true;s.head[0]=std::numeric_limits<float>::quiet_NaN();s.tick+=20;out=engine.Tick(s);assert(out.turn==0);
    HeadPose lookingUp{};Head(0,.5f,lookingUp);std::memcpy(s.head,lookingUp.r,sizeof(s.head));
    s.nativePitch=0;s.tick+=20;out=engine.Tick(s);assert(out.pitchTurn<0&&out.turn==0);
    s.nativePitch=.5f;s.tick+=20;out=engine.Tick(s);assert(out.pitchTurn==0);
    s.nativePitch=1.65f;s.tick+=20;out=engine.Tick(s);assert(out.pitchTurn>0); // Recoil returns toward real HMD pitch.
    s.enabled=false;s.tick+=20;out=engine.Tick(s);assert(out.pitchTurn==0&&out.turn==0);
}
void SharedEyeAndHandsDuringTurn() {
    constexpr float units=100,eyeForward=5,neutralYaw=.34f,physicalYaw=.68f;
    const float nativeEye[]{100,172,-50},identity[]{1,0,0,0,1,0,0,0,1};
    const float controllerOffset[2][3]{{-.28f,-.23f,-.36f},{.20f,-.14f,-.51f}};
    HeadPose zero{};Head(neutralYaw,0,zero);zero.p[1]=1.7f;
    for(float turn:{0.f,-Pi/2,Pi/2})for(float followed:{0.f,.5f,1.f}) {
        float native[9]{},anchor[9]{};NativeYaw(turn-physicalYaw*followed,native);
        std::memcpy(anchor,native,sizeof(anchor));BodyHeading::Compensate(anchor,-physicalYaw*followed);
        for(float pitch:{-Pi/2,0.f,Pi/2}) {
            HeadPose head{};Head(neutralYaw+physicalYaw,pitch,head);
            head.p[0]=.08f;head.p[1]=1.65f;head.p[2]=-.06f;
            float eye[3],delta[3]{};std::memcpy(eye,nativeEye,sizeof(eye));
            assert(CameraEyeOffset::Apply(eye,anchor,eyeForward));
            assert(Close(eye[0],nativeEye[0]+std::sin(turn)*eyeForward)&&Close(eye[1],nativeEye[1])&&
                   Close(eye[2],nativeEye[2]+std::cos(turn)*eyeForward));
            assert(HeadDisplacement(anchor,&zero.r[0][0],zero.p,head.p,units,delta));
            for(unsigned a=0;a<3;++a)eye[a]+=delta[a];

            float camera[9],relative[3][3],level[9],forward[3]{};
            std::memcpy(camera,anchor,sizeof(camera));RelativeRotation(zero,head,relative);ApplyHeadRotation(camera,relative);
            NativeYaw(turn-physicalYaw,level);
            assert(CameraEyeOffset::HorizontalForward(anchor,&zero.r[0][0],&head.r[0][0],forward));
            for(unsigned a=0;a<3;++a)assert(Close(forward[a],level[a]));
            for(unsigned h=0;h<2;++h) {
                HandsMath::Transform controller{},wrist{};
                std::memcpy(controller.rotation,head.r,sizeof(controller.rotation));
                for(unsigned a=0;a<3;++a) {
                    controller.position[a]=head.p[a];
                    for(unsigned axis=0;axis<3;++axis)controller.position[a]+=head.r[a][axis]*controllerOffset[h][axis];
                }
                assert(HandsMath::ApplyTrackedGrip(anchor,&zero.r[0][0],head.p,controller,identity,eye,units,1.5f,wrist));
                const float expectedWrist[]{-controllerOffset[h][2]*units,controllerOffset[h][1]*units,controllerOffset[h][0]*units};
                for(unsigned axis=0;axis<3;++axis) {
                    float wristLocal=0;
                    for(unsigned a=0;a<3;++a) {
                        wristLocal+=(wrist.position[a]-eye[a])*camera[axis*3+a];
                    }
                    assert(Close(wristLocal,expectedWrist[axis]));
                }
            }
        }
    }
}
void AfterShield(){
    BodyHeading::Engine engine;BodyHeading::Sample sample{};sample.player=47;sample.calibration=1;sample.tick=100;
    sample.valid=sample.armed=true;TrackingReference::Yaw(0,sample.reference);TrackingReference::Yaw(0,sample.head);
    float view[9];NativeYaw(0,view);NativeYaw(Pi/2,sample.nativeBasis);
    assert(engine.Rebase(47,1,sample.nativeBasis,view));auto out=engine.Tick(sample);
    float eye[9];std::memcpy(eye,sample.nativeBasis,sizeof(eye));BodyHeading::Compensate(eye,out.consumed);
    assert(Close(eye[0],view[0])&&Close(eye[2],view[2]));
    NativeYaw(Pi/2-.1f,sample.nativeBasis);sample.tick+=20;out=engine.Tick(sample);
    std::memcpy(eye,sample.nativeBasis,sizeof(eye));BodyHeading::Compensate(eye,out.consumed);
    assert(Close(eye[0],view[0])&&Close(eye[2],view[2])); // Native following cannot rotate the recovered VR reference.
}
void RoomAfterTurn() {
    RoomScale::Engine engine;RoomScale::Sample s{};s.player=47;s.calibration=1;s.tick=100;s.valid=s.enabled=s.controlsArmed=true;
    TrackingReference::Yaw(0,s.referenceRotation);s.headPosition[1]=s.referencePosition[1]=1.7f;s.eyePosition[1]=170;
    s.bodyYaw=Pi/2;NativeYaw(Pi/2,s.cameraBasis);engine.Tick(s);
    s.headPosition[0]=.3f;s.tick+=20;auto out=engine.Tick(s);
    assert(out.active&&Close(out.stick[0],0)&&Close(out.stick[1],1)); // Physical right is now native forward.
    s.bodyPosition[0]=5;s.tick+=20;s.moveApplied=true;out=engine.Tick(s);
    assert(Close(out.origin[0],.05f)&&Close(out.origin[2],0)); // Charge tracking X, not rotated Z.
    float view[9],origin[3],delta[3];std::memcpy(view,s.cameraBasis,sizeof(view));BodyHeading::Compensate(view,s.bodyYaw);
    for(unsigned a=0;a<3;++a)origin[a]=s.referencePosition[a]+out.origin[a];
    assert(HeadDisplacement(view,s.referenceRotation,origin,s.headPosition,100,delta));assert(Close(s.bodyPosition[0]+delta[0],30));
}
}
void AfterNativeActions(){
    ActionHeading::Reference anchor;anchor.Identity(47,1,11);
    float view[9]{},root[9]{},native[9]{},desired[9]{};NativeYaw(.2f,view);NativeYaw(0,root);
    assert(anchor.Remember(view,root));BodyHeading::Engine engine;
    for(unsigned n=0;n<1000;++n){
        anchor.Suspend();assert(!anchor.Remember(native,root));
        NativeYaw(.7f,native);assert(anchor.Resume(root,desired));
        assert(Close(desired[0],view[0])&&Close(desired[2],view[2]));
        assert(engine.Rebase(47,1,native,desired));
        BodyHeading::Sample s{};s.player=47;s.calibration=1;s.tick=100+n;
        auto out=engine.Tick(s);float clean[9];std::memcpy(clean,native,sizeof(clean));BodyHeading::Compensate(clean,out.consumed);
        assert(Close(clean[0],view[0])&&Close(clean[2],view[2]));
        assert(anchor.Remember(clean,root));
    }
    anchor.Suspend();NativeYaw(.4f,root);assert(anchor.Resume(root,desired));
    assert(Close(std::atan2(desired[0],desired[2]),.6f)); // Actor's turn remains intentional.
    anchor.Suspend();anchor.Identity(47,2,11);assert(!anchor.Resume(root,desired));
    anchor.Remember(view,root);anchor.Suspend();anchor.Identity(47,2,12);assert(!anchor.pending&&!anchor.ready);
}
void SharedPouchHeading(){
    struct Vec {float x=0,y=0,z=0;};struct Pose {Vec position{10,1.7f,-5},forward{0,0,1},up{0,1,0};};
    PocketZones::Config config{};config.enabled=config.confirmation=config.sharedPouch=true;config.right=0;config.up=-.46f;config.forward=.38f;config.radius=.18f;
    Pose desired{};auto frame=PocketZones::SharedFrame(desired);
    for(int turn=0;turn<500;++turn){
        // A hand at the previous center used to freeze the heading. There is
        // now no contact state that can delay a stick turn or leave an old yaw.
        const auto oldPalm=PocketZones::Center(frame,config,0);
        assert(PocketZones::Contact(frame,oldPalm,config)==0);
        const float yaw=float(turn)*.31f;desired.forward={std::sin(yaw),.5f,std::cos(yaw)};
        frame=PocketZones::SharedFrame(desired);const auto center=PocketZones::Center(frame,config,0);
        const auto dx=center.x-desired.position.x,dz=center.z-desired.position.z;
        assert(Close(dx*std::cos(yaw)-dz*std::sin(yaw),0)); // Center, never to either side.
        assert(Close(dx*std::sin(yaw)+dz*std::cos(yaw),.38f));
        assert(Close(center.y,desired.position.y-.46f)&&frame.forward.y==0&&frame.up.y==1);
    }
    desired.forward={0,1,0};frame=PocketZones::SharedFrame(desired);assert(Close(frame.forward.z,1));
}
void ObserverAxes(){
    for(float nativeYaw:{-Pi,-1.2f,0.f,Pi/2})for(float viewYaw:{-Pi/2,0.f,.7f,Pi}){
        float native[9]{},view[9]{},yaw=0;NativeYaw(nativeYaw,native);NativeYaw(viewYaw,view);
        assert(ObserverMovementYaw(native,view,yaw));
        for(unsigned direction=0;direction<4;++direction){
            float stick[2]{};stick[direction/2]=direction%2?-1.f:1.f;
            const float x=stick[0],y=stick[1];assert(RotateMovement(stick,yaw));
            for(unsigned a:{0u,2u})assert(Close(stick[0]*native[6+a]+stick[1]*native[a],x*view[6+a]+y*view[a]));
            assert(Close(std::hypot(stick[0],stick[1]),1));
        }
    }
    float bad[9]{},view[9]{},yaw=99;NativeYaw(0,view);
    assert(!ObserverMovementYaw(bad,view,yaw)&&yaw==99);
    float stick[2]{1,0};assert(!RotateMovement(stick,std::numeric_limits<float>::quiet_NaN())&&stick[0]==1&&stick[1]==0);
}
int main(){AfterShield();Calibration();SeatedCalibration();Heading();SharedEyeAndHandsDuringTurn();RoomAfterTurn();AfterNativeActions();SharedPouchHeading();ObserverAxes();std::puts("Body tracking PASS: floor/seated reference, shared eye and hand placement through turns, button crouch, recoil singularity, native turn compensation, locomotion after turn, observer axes, pause and invalid tracking.");}
