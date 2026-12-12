#include "interaction_math.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

using namespace InteractionMath;
namespace {
int assertions=0;
void Check(bool ok,const char* message){++assertions;if(!ok){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
bool Near(float a,float b,double epsilon=1e-5){return std::fabs(static_cast<double>(a)-b)<=epsilon;}
bool Near(Vec3 a,Vec3 b,double epsilon=1e-5){return Near(a.x,b.x,epsilon)&&Near(a.y,b.y,epsilon)&&Near(a.z,b.z,epsilon);}
bool SameState(const TwoHandState& a,const TwoHandState& b){return a.initialized==b.initialized&&std::memcmp(a.rotation,b.rotation,sizeof(a.rotation))==0;}
bool SameResult(const TwoHandResult& a,const TwoHandResult& b){return a.applied==b.applied&&std::memcmp(a.wrist.rotation,b.wrist.rotation,sizeof(a.wrist.rotation))==0&&
    std::memcmp(a.wrist.position,b.wrist.position,sizeof(a.wrist.position))==0&&Near(a.forward,b.forward,0)&&Near(a.up,b.up,0)&&Near(a.supportAnchor,b.supportAnchor,0);}
TwoHandInput Input(){
    TwoHandInput input{};
    const float glacier[9]{0,0,1,0,1,0,1,0,0};
    std::memcpy(input.primaryWrist.rotation,glacier,sizeof(glacier));
    input.primaryWrist.position[0]=400;input.primaryWrist.position[1]=170;input.primaryWrist.position[2]=-225;
    input.oneHandForward={0,0,1};input.oneHandUp={0,1,0};
    input.supportPosition={400,170,-195};input.supporting=true;input.smoothingRate=0;input.seconds=1.0f/90;
    return input;
}
void CheckResult(const TwoHandInput& input,const TwoHandResult& output){
    Check(output.applied,"two-hand correction applied");
    Check(std::memcmp(output.wrist.position,input.primaryWrist.position,sizeof(output.wrist.position))==0,"primary position preserved exactly");
    Check(HandsMath::Detail::ValidTransform(output.wrist,false),"corrected wrist is finite and orthonormal");
    Check(std::fabs(HandsMath::Detail::Determinant(output.wrist.rotation)-HandsMath::Detail::Determinant(input.primaryWrist.rotation))<1e-5,"wrist determinant and handedness preserved");
    const auto f=Detail::Vof(output.forward),u=Detail::Vof(output.up);
    Check(std::fabs(Detail::Dot(f,f)-1)<1e-5&&std::fabs(Detail::Dot(u,u)-1)<1e-5&&std::fabs(Detail::Dot(f,u))<1e-5,"corrected muzzle forward/up form normalized basis");
}
void OrdinaryAndDirections(){
    auto input=Input();TwoHandState state{};TwoHandResult output{};
    Check(TwoHandAim(input,state,output),"neutral support succeeds");CheckResult(input,output);
    Check(Near(output.forward,{0,0,1})&&Near(output.up,{0,1,0}),"neutral support retains one-hand barrel/roll");
    input.supportPosition={430,170,-225};
    Check(TwoHandAim(input,state,output),"side support succeeds");CheckResult(input,output);
    Check(Near(output.forward,{1,0,0})&&Near(output.up,{0,1,0}),"support line controls actual muzzle ray");
    Check(Near(Read3(output.wrist.rotation),{1,0,0}),"visual wrist follows same rotation as muzzle");
    input.supportPosition={400,200,-225};
    Check(TwoHandAim(input,state,output),"vertical support succeeds");CheckResult(input,output);
    Check(Near(output.forward,{0,1,0})&&Near(output.up,{0,0,-1}),"vertical aim parallel-transports roll without world-up singularity");
    input.supportPosition={400,170,-255};
    Check(TwoHandAim(input,state,output),"antipodal support succeeds");CheckResult(input,output);
    Check(Near(output.forward,{0,0,-1})&&Near(output.up,{0,1,0}),"antipodal support uses primary up as stable turn axis");
    input.supporting=false;input.oneHandForward={0,0,2};input.oneHandUp={0,3,0};
    input.supportPosition.x=std::numeric_limits<float>::quiet_NaN();
    Check(TwoHandAim(input,state,output),"release restores one-hand even if unused support pose is invalid");
    Check(!output.applied&&!state.initialized,"release clears support filter");
    Check(std::memcmp(output.wrist.rotation,input.primaryWrist.rotation,sizeof(input.primaryWrist.rotation))==0&&
        std::memcmp(output.wrist.position,input.primaryWrist.position,sizeof(input.primaryWrist.position))==0&&
        Near(output.forward,input.oneHandForward,0)&&Near(output.up,input.oneHandUp,0),"ordinary one-hand wrist/ray remain bit-for-bit unchanged");
}
void CaptureAndHysteresis(){
    auto input=Input();input.supportPosition={412,164,-191};Vec3 offset{};
    const Vec3 primary=Read3(input.primaryWrist.position);
    Check(CaptureSupportOffset(primary,input.oneHandForward,input.oneHandUp,input.supportPosition,100,.08f,offset),"capture arbitrary hand support anchor");
    Check(Near(offset,{.12f,-.06f,.34f}),"captured anchor is aim-local right/up/forward in metres");
    input.supportOffsetMeters=offset;TwoHandState state{};TwoHandResult output{};
    Check(TwoHandAim(input,state,output),"captured support applies");
    Check(Near(output.forward,input.oneHandForward)&&Near(output.up,input.oneHandUp),"acquiring support at measured offset never snaps barrel");
    input.supportPosition={434,164,-237};
    Check(TwoHandAim(input,state,output),"captured anchor rotates with displaced support");CheckResult(input,output);
    Detail::V actual{},wanted{};
    Check(Detail::Unit(Detail::Sub(Detail::Vof(output.supportAnchor),Detail::Vof(primary)),actual)&&
        Detail::Unit(Detail::Sub(Detail::Vof(input.supportPosition),Detail::Vof(primary)),wanted)&&
        Detail::Dot(actual,wanted)>.999999,"corrected local support anchor aligns to both physical hands");
    const Vec3 anchor={400,170,-195};
    Check(SupportNear(primary,{0,0,1},{0,1,0},anchor,{0,0,.3f},100,false,.12f,.22f),"support anchor acquires inside enter radius");
    Check(!SupportNear(primary,{0,0,1},{0,1,0},{415,170,-195},{0,0,.3f},100,false,.12f,.22f),"outside enter radius cannot acquire");
    Check(SupportNear(primary,{0,0,1},{0,1,0},{415,170,-195},{0,0,.3f},100,true,.12f,.22f),"held support survives enter/exit hysteresis band");
    Check(!SupportNear(primary,{0,0,1},{0,1,0},{423,170,-195},{0,0,.3f},100,true,.12f,.22f),"held support exits outside release radius");
    Check(!SupportNear(primary,{0,0,1},{0,1,0},anchor,{0,0,.3f},100,false,.22f,.12f),"reversed radius config rejected");
    Vec3 preserved{4,5,6};
    Check(!CaptureSupportOffset(primary,{0,0,1},{0,1,0},primary,100,.08f,preserved)&&Near(preserved,{4,5,6},0),"coincident acquire rejected transactionally");
}
void AuthoredSupportMirroring(){
    HandsMath::Transform native{};const float axes[9]{0,0,1,0,1,0,1,0,0};
    std::memcpy(native.rotation,axes,sizeof(axes));Write3({6,-4,32},native.position);
    SupportPose captured{},mirrored{},roundtrip{};
    Check(CaptureSupportPose({0,0,0},{0,0,1},{0,1,0},native,100,captured),"capture authored foregrip in weapon coordinates");
    Check(MirrorSupportPose(captured,mirrored)&&Near(mirrored.offsetMeters,{-.06f,-.04f,.32f}),
        "left-primary grip mirrors the wrist side as well as its anatomy");
    Check(HandsMath::Detail::Orthonormal(mirrored.axes,false)&&
        Near(static_cast<float>(HandsMath::Detail::Determinant(mirrored.axes)),
             static_cast<float>(HandsMath::Detail::Determinant(captured.axes))),
        "mirrored support exchanges thumb anatomy without inverting the wrist handedness");
    HandsMath::Transform placed{};
    Check(PlaceSupportPose(mirrored,{1,0,0},{0,1,0},{132,196,306},placed),"place mirrored support with yawed weapon");
    Check(Near(Read3(placed.rotation),{1,0,0})&&Near(Read3(placed.rotation+3),{0,-1,0})&&
        Near(Read3(placed.rotation+6),{0,0,1})&&Near(Read3(placed.position),{132,196,306}),
        "both mirrored palm orientation and contact follow weapon yaw instead of the old right trigger wrist");
    Check(MirrorSupportPose(mirrored,roundtrip)&&Near(roundtrip.offsetMeters,captured.offsetMeters)&&
        std::memcmp(roundtrip.axes,captured.axes,sizeof(roundtrip.axes))==0,"hand exchange twice restores original authored contact");
    const auto before=placed;auto bad=captured;bad.axes[0]=.5f;
    Check(!PlaceSupportPose(bad,{0,0,1},{0,1,0},{0,0,0},placed)&&
        std::memcmp(&placed,&before,sizeof(before))==0,"malformed cache cannot overwrite a valid support pose");
    bad=captured;bad.offsetMeters.x=std::numeric_limits<float>::quiet_NaN();
    Check(!MirrorSupportPose(bad,roundtrip),"nonfinite cached contact cannot cross to the other hand");
}
void Smoothing(){
    auto input=Input();input.supportPosition={424,178,-207};input.smoothingRate=12;
    TwoHandState first{};TwoHandResult early{};
    Check(TwoHandAim(input,first,early),"smoothed acquire succeeds");
    Check(early.forward.z>.98f,"positive smoothing starts from ordinary primary aim");
    TwoHandState low{},high{};TwoHandResult lowResult{},highResult{};
    input.seconds=1.0f/30;for(int frame=0;frame<30;++frame)Check(TwoHandAim(input,low,lowResult),"30 Hz filter tick");
    input.seconds=1.0f/144;for(int frame=0;frame<144;++frame)Check(TwoHandAim(input,high,highResult),"144 Hz filter tick");
    Check(Near(lowResult.forward,highResult.forward,2e-6)&&Near(lowResult.up,highResult.up,2e-6),"angular smoothing is frame-rate independent");
    TwoHandState interval{};TwoHandResult intervalResult{};
    input.seconds=.01f;for(int frame=0;frame<100;++frame)Check(TwoHandAim(input,interval,intervalResult),"100 Hz filter tick");
    Check(Near(lowResult.forward,intervalResult.forward,2e-6),"fixed total duration matches alternate subdivision");
    const auto before=intervalResult;input.seconds=0;input.supportPosition={375,180,-211};
    Check(TwoHandAim(input,interval,intervalResult)&&Near(before.forward,intervalResult.forward,1e-6),"zero elapsed time cannot rotate held weapon");
    auto stationary=Input();stationary.smoothingRate=18;stationary.seconds=1.0f/90;
    TwoHandState jitter{};TwoHandResult jitterResult{};
    double filteredEnergy=0,rawEnergy=0;
    for(int frame=0;frame<180;++frame){
        stationary.supportPosition.x=400+(frame%2?1.2f:-1.2f);
        Check(TwoHandAim(stationary,jitter,jitterResult),"jitter filter tick");
        if(frame>60){filteredEnergy+=jitterResult.forward.x*jitterResult.forward.x;rawEnergy+=.04*.04;}
    }
    Check(filteredEnergy<rawEnergy*.05,"two-hand filter suppresses rapid support-hand jitter");
}
void CovarianceAndHandedness(){
    auto input=Input();input.supportPosition={420,181,-211};TwoHandState state{};TwoHandResult output{};
    Check(TwoHandAim(input,state,output),"reference rotated scene");
    const double angle=.73;Detail::Q turn{0,std::sin(angle/2),0,std::cos(angle/2)};
    const Detail::V translation{-233,55,917};auto transformed=input;
    auto point=[&](Vec3 p){Vec3 out{};Detail::Float(Detail::Add(Detail::Rotate(turn,Detail::Vof(p)),translation),out);return out;};
    auto vector=[&](Vec3 v){Vec3 out{};Detail::Float(Detail::Rotate(turn,Detail::Vof(v)),out);return out;};
    Write3(point(Read3(input.primaryWrist.position)),transformed.primaryWrist.position);
    transformed.supportPosition=point(input.supportPosition);transformed.oneHandForward=vector(input.oneHandForward);transformed.oneHandUp=vector(input.oneHandUp);
    for(int row=0;row<3;++row)Write3(vector(Read3(input.primaryWrist.rotation+row*3)),transformed.primaryWrist.rotation+row*3);
    TwoHandState turnedState{};TwoHandResult turned{};
    Check(TwoHandAim(transformed,turnedState,turned),"body-rotated translated scene succeeds");CheckResult(transformed,turned);
    Check(Near(turned.forward,vector(output.forward),1e-5)&&Near(turned.up,vector(output.up),1e-5),"world correction commutes with body rotation; no second head turn");
    for(int row=0;row<3;++row)Check(Near(Read3(turned.wrist.rotation+row*3),vector(Read3(output.wrist.rotation+row*3))),"all wrist axes rotate with body frame");
    // Left/right wrists can expose mirrored bases; the rotation remains proper
    // and never assumes that the primary hand is on either side of the body.
    auto opposite=input;opposite.primaryWrist.rotation[6]=-1;
    TwoHandState oppositeState{};TwoHandResult oppositeResult{};
    Check(TwoHandAim(opposite,oppositeState,oppositeResult),"opposite-handed primary basis succeeds");CheckResult(opposite,oppositeResult);
    Check(Near(oppositeResult.forward,output.forward)&&Near(oppositeResult.up,output.up),"left/right primary selection cannot reverse aim");
    const auto source=input;input=transformed;input.unitsPerMeter=1000;
    for(float& p:input.primaryWrist.position)p*=10;
    input.supportPosition.x*=10;input.supportPosition.y*=10;input.supportPosition.z*=10;
    TwoHandState scaledState{};TwoHandResult scaled{};
    Check(TwoHandAim(input,scaledState,scaled)&&Near(scaled.forward,turned.forward),"same physical geometry at another game scale gives same aim");
    Check(source.primaryWrist.position[0]==400,"input poses are never modified");
}
void MissingSupportHold(){
    auto input=Input();input.supportPosition={430,170,-195};
    TwoHandState state{};TwoHandResult solved{},held{};
    Check(TwoHandAim(input,state,solved),"prepare angled support aim");
    const auto saved=state;
    input.primaryWrist.position[0]+=20;input.supportPosition={NAN,NAN,NAN};
    Check(HoldTwoHandAim(input,state,held),"held solution does not read an invalid/missing support pose");
    CheckResult(input,held);
    Check(Near(held.forward,solved.forward)&&Near(held.up,solved.up)&&SameState(state,saved),"short gap keeps aim and smoothing state without recapture");
    Check(Near(held.supportAnchor.x,solved.supportAnchor.x+20),"held support frame translates with fresh primary controller");
    Check(!HoldTwoHandAim(input,TwoHandState{},held),"no hold before a valid two-hand solution");
    auto corrupt=state;corrupt.rotation[1]=NAN;
    Check(!HoldTwoHandAim(input,corrupt,held),"corrupt hold cannot emit a pose");
}
void InvalidData(){
    const auto good=Input();TwoHandState state{};TwoHandResult output{};
    Check(TwoHandAim(good,state,output),"prepare transactional result");
    const auto beforeState=state;const auto beforeResult=output;
    const float nan=std::numeric_limits<float>::quiet_NaN(),infinity=std::numeric_limits<float>::infinity();
    for(int fault=0;fault<14;++fault){
        auto input=good;
        switch(fault){
            case 0:input.supportPosition={400,170,-225};break;
            case 1:input.supportPosition.x=nan;break;
            case 2:input.oneHandForward={0,0,0};break;
            case 3:input.oneHandUp={0,0,1};break;
            case 4:input.primaryWrist.rotation[0]=.3f;break;
            case 5:input.unitsPerMeter=0;break;
            case 6:input.seconds=-1;break;
            case 7:input.smoothingRate=nan;break;
            case 8:input.supportOffsetMeters={0,0,0};break;
            case 9:input.minimumSeparationMeters=infinity;break;
            case 10:input.primaryWrist.position[0]=infinity;break;
            case 11:input.supportOffsetMeters.y=nan;break;
            case 12:input.seconds=nan;break;
            case 13:input.oneHandUp.x=infinity;break;
        }
        Check(!TwoHandAim(input,state,output),"malformed/degenerate input rejected");
        Check(SameState(state,beforeState)&&SameResult(output,beforeResult),"invalid input preserves filter/result transactionally");
    }
    auto corrupt=state;corrupt.rotation[0]=nan;
    Check(!TwoHandAim(good,corrupt,output)&&SameResult(output,beforeResult),"corrupt persistent filter cannot emit nonfinite pose");
    auto excessive=state;excessive.rotation[0]=10;
    Check(!TwoHandAim(good,excessive,output),"nonunit persistent filter rejected");
    auto almost=good;almost.supportPosition={400,170,-217.1f};
    Check(!TwoHandAim(almost,state,output),"too-close hands rejected before axis normalization");
    almost.supportPosition={400,170,-216.9f};
    Check(TwoHandAim(almost,state,output),"valid minimum separation accepted");
}
}
int main(){
    OrdinaryAndDirections();CaptureAndHysteresis();AuthoredSupportMirroring();Smoothing();CovarianceAndHandedness();MissingSupportHold();InvalidData();
    std::printf("Interaction math: %d assertions passed; two-hand ray/wrist agreement, mirrored rigs, support hysteresis, capture, roll, smoothing and transactional invalid data.\n",assertions);
    return 0;
}
