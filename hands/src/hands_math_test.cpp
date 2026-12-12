#include "hands_math.hpp"
#include "hands_hostage_pose.hpp"
#include "../../src/hostage_view.hpp"
#include "../../src/hostage_recovery.hpp"
#include "../../src/hostage_back_grip.hpp"
#include "../../src/hostage_walk.hpp"
#include "../../src/head_locomotion.hpp"

#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>

namespace {

using HandsMath::Transform;
int failures = 0;
constexpr float kIdentity[9] = {1,0,0, 0,1,0, 0,0,1};
constexpr float kCamera[9] = {0,0,1, 0,1,0, 1,0,0};
constexpr float kYaw90[9] = {0,0,1, 0,1,0, -1,0,0};
constexpr float kRoll90[9] = {0,-1,0, 1,0,0, 0,0,1};
constexpr float kPitch90[9] = {1,0,0, 0,0,-1, 0,1,0};

void Require(bool value, const char* message) {
    if (!value) { ++failures; std::printf("FAIL: %s\n", message); }
}

bool Close(float left, float right, float tolerance = 0.00002f) {
    return std::isfinite(left) && std::isfinite(right) && std::fabs(left - right) <= tolerance;
}

Transform Pose(float x = 0, float y = 0, float z = 0, const float* rotation = kIdentity) {
    Transform result{};
    std::memcpy(result.rotation, rotation, sizeof(result.rotation));
    result.position[0] = x; result.position[1] = y; result.position[2] = z;
    return result;
}

void RequireRotation(const Transform& pose, const float* expected, const char* message) {
    bool matches = true;
    for (int i = 0; i < 9; ++i) matches = matches && Close(pose.rotation[i], expected[i]);
    Require(matches, message);
}

void RequirePosition(const Transform& pose, float x, float y, float z, const char* message) {
    Require(Close(pose.position[0], x) && Close(pose.position[1], y) && Close(pose.position[2], z), message);
}

bool Apply(const Transform& neutral, const Transform& current, const Transform& wrist, Transform& out,
           const float* camera = kCamera, const float* head = kIdentity, bool orientation = true,
           float maximum = 1.0f, float scale = 100.0f) {
    return HandsMath::ApplyControllerDelta(camera, head, neutral, current, wrist, scale, maximum, orientation, out);
}

void TestIdentityAndCentimetres() {
    const Transform neutral = Pose(1, 2, 3, kYaw90);
    const Transform wrist = Pose(10, 20, 30, kCamera); // Game rows may have negative determinant.
    Transform out{};
    Require(Apply(neutral, neutral, wrist, out), "neutral calibrated pose is accepted");
    RequireRotation(out, wrist.rotation, "neutral controller preserves animation wrist axes");
    RequirePosition(out, 10, 20, 30, "neutral controller preserves animation wrist position");

    Transform current = neutral;
    current.position[0] += 0.01f;
    current.position[1] += 0.02f;
    current.position[2] -= 0.03f;
    Require(Apply(neutral, current, wrist, out), "centimetre controller movement is accepted");
    RequirePosition(out, 11, 22, 33, "one tracking centimetre becomes one game unit with forward Z conversion");
}

void TestCameraAndNeutralHeadYaw() {
    Transform out{};
    const Transform neutral = Pose();
    const Transform wrist = Pose(5, 6, 7);
    // Facing world +X: camera right points -Z, camera forward points +X.
    constexpr float yawedCamera[9] = {1,0,0, 0,1,0, 0,0,-1};
    Require(Apply(neutral, Pose(0.1f, 0, -0.2f), wrist, out, yawedCamera), "yawed camera accepts movement");
    RequirePosition(out, 25, 6, -3, "controller movement follows camera right and forward in world space");

    // A wearer calibrated at tracking +90 yaw moves along their own right.
    // Their local +X is tracking -Z, and must still become camera/world +X.
    Require(Apply(neutral, Pose(0, 0, -0.1f), wrist, out, kCamera, kYaw90), "yawed neutral head is accepted");
    RequirePosition(out, 15, 6, 7, "neutral head yaw is removed once from controller translation");

    constexpr float headThenRoll[9] = {0,0,1, 1,0,0, 0,1,0};
    constexpr float worldRollRows[9] = {0,1,0, -1,0,0, 0,0,1};
    Require(Apply(Pose(0,0,0,kYaw90), Pose(0,0,0,headThenRoll), wrist, out, kCamera, kYaw90),
            "head-aligned controller roll is accepted");
    RequireRotation(out, worldRollRows, "neutral head yaw is removed once from controller orientation");
}

void TestOrientationAndCalibration() {
    const Transform neutral = Pose();
    const Transform wrist = Pose(10, 20, 30);
    Transform out{};
    constexpr float rollRows[9] = {0,1,0, -1,0,0, 0,0,1};
    constexpr float pitchRows[9] = {1,0,0, 0,0,-1, 0,1,0};
    Require(Apply(neutral, Pose(0,0,0,kRoll90), wrist, out), "controller roll is accepted");
    RequireRotation(out, rollRows, "roll rotates each original wrist world axis");
    RequirePosition(out, 10,20,30, "rotation pivots at wrist rather than rotating its world position");
    Require(Apply(neutral, Pose(0,0,0,kPitch90), wrist, out), "controller pitch is accepted");
    RequireRotation(out, pitchRows, "pitch sign follows the tracking-to-game forward conversion");

    constexpr float yaw180[9] = {-1,0,0, 0,1,0, 0,0,-1};
    constexpr float yawDeltaRows[9] = {0,0,1, 0,1,0, -1,0,0};
    Require(Apply(Pose(0,0,0,kYaw90), Pose(0,0,0,yaw180), wrist, out), "non-identity neutral controller rotation is accepted");
    RequireRotation(out, yawDeltaRows, "controller orientation uses current times inverse neutral rotation");
    Require(Apply(neutral, Pose(0.1f,0,0,kPitch90), wrist, out, kCamera, kIdentity, false), "translation-only mode accepts a rotated controller");
    RequireRotation(out, wrist.rotation, "translation-only mode preserves exact animation orientation");
    RequirePosition(out, 20,20,30, "translation-only mode still applies controller movement");

    // Rotating an already oriented game wrist checks row storage rather than
    // passing only identity axes, which cannot reveal every transpose error.
    constexpr float originalRows[9] = {0,0,1, 1,0,0, 0,1,0};
    constexpr float expectedRows[9] = {0,0,1, 0,1,0, -1,0,0};
    Require(Apply(neutral, Pose(0,0,0,kRoll90), Pose(0,0,0,originalRows), out), "oriented animation wrist is accepted");
    RequireRotation(out, expectedRows, "world rotation applies to original wrist rows without transposing the game basis");
}

void TestClampAndNoAccumulation() {
    const Transform neutral = Pose();
    const Transform current = Pose(0.3f, 0.4f, 0);
    Transform out{}, repeated{};
    const Transform wrist = Pose(10,20,30);
    Require(Apply(neutral, current, wrist, out, kCamera, kIdentity, true, 0.25f), "radial displacement clamp accepts movement");
    RequirePosition(out, 25,40,30, "radial clamp preserves direction on a known 3-4-5 triangle");
    Require(Apply(neutral, current, wrist, repeated, kCamera, kIdentity, true, 0.25f), "same frame input can be applied repeatedly");
    Require(std::memcmp(&out, &repeated, sizeof(out)) == 0, "repeated application from original animation has no accumulation");
    Require(Apply(neutral, neutral, Pose(50,60,70), out), "returning controller to neutral accepts a new animation pose");
    RequirePosition(out, 50,60,70, "returning to neutral restores the current animation pose");
    Transform alias = wrist;
    Require(Apply(neutral, current, alias, alias, kCamera, kIdentity, true, 0.25f), "output may alias original wrist");
    RequirePosition(alias, 25,40,30, "aliasing computes complete result before publishing it");

    Transform huge = Pose(std::numeric_limits<float>::max(), 0, 0);
    Transform hugeNeutral = Pose(-std::numeric_limits<float>::max(), 0, 0);
    Require(Apply(hugeNeutral, huge, wrist, out, kCamera, kIdentity, true, 0.25f), "finite large tracking difference is safely clamped without float overflow");
    RequirePosition(out, 35,20,30, "large finite difference obeys radial displacement limit");
}

void TestHeadRelativePlacement() {
    float axes[9]{};
    Require(HandsMath::CaptureCameraRelativeAxes(kCamera, kCamera, axes),
            "neutral wrist axes are captured once in the body camera frame");
    const float trackedHead[3] = {1,2,3}, nativeHead[3] = {10,160,30};
    const Transform neutral = Pose(1.2f,1.7f,2.6f);
    Transform out{}, repeated{};
    auto absolute = [&](const float* camera, const float* head, const Transform& controller,
                        const float* anchor, Transform& target, float maximum = 1.25f) {
        return HandsMath::ApplyHeadRelativeController(camera,kIdentity,head,neutral,
            controller,axes,anchor,100,maximum,target);
    };
    Require(absolute(kCamera,trackedHead,neutral,nativeHead,out), "absolute neutral controller pose accepted");
    RequirePosition(out,30,130,70,"neutral hand starts at its physical head-relative position");
    RequireRotation(out,kCamera,"neutral hand preserves calibrated grip axes");
    Require(absolute(kCamera,trackedHead,neutral,nativeHead,repeated),"same absolute pose accepted repeatedly");
    Require(std::memcmp(&out,&repeated,sizeof(out))==0,"absolute target cannot accumulate animation offsets");
    const float movedHead[3] = {1.5f,2.25f,2.9f};
    Transform movedController = neutral;
    movedController.position[0] += .5f; movedController.position[1] += .25f; movedController.position[2] -= .1f;
    Require(absolute(kCamera,movedHead,movedController,nativeHead,repeated),"room-space head and hand translation accepted");
    RequirePosition(repeated,30,130,70,"head and controller translating together keep hand relative to character");
    const float walkingHead[3] = {110,160,230};
    Require(absolute(kCamera,trackedHead,neutral,walkingHead,repeated),"native walking anchor accepted");
    RequirePosition(repeated,130,130,270,"walking moves both hands with the character");
    constexpr float yawedCamera[9] = {1,0,0, 0,1,0, 0,0,-1};
    Require(absolute(yawedCamera,trackedHead,neutral,nativeHead,repeated),"native stick/body turn accepted");
    RequirePosition(repeated,50,130,10,"head-relative placement follows native body turns");
    RequireRotation(repeated,yawedCamera,"calibrated grip axes follow native turns without animation feedback");
    Require(absolute(kCamera,trackedHead,Pose(1,2,1),nativeHead,repeated,.5f),"head-relative distance clamp accepted");
    RequirePosition(repeated,10,160,80,"outlying controller pose is limited before arm IK");
    Transform sentinel = Pose(99,98,97); repeated=sentinel;
    const float invalidHead[3] = {1,std::numeric_limits<float>::quiet_NaN(),3};
    Require(!absolute(kCamera,invalidHead,neutral,nativeHead,repeated),"invalid head position rejected");
    Require(std::memcmp(&repeated,&sentinel,sizeof(sentinel))==0,"invalid absolute target leaves output untouched");
    Require(!HandsMath::CaptureCameraRelativeAxes(kCamera,nullptr,axes),"missing grip axes rejected");
}

void TestInvalidData() {
    const Transform neutral = Pose(), wrist = Pose(10,20,30);
    Transform sentinel = Pose(101,102,103,kRoll90), out = sentinel;
    auto rejected = [&](const Transform& current, const Transform& original, const float* camera,
                        const float* head, float scale = 100, float maximum = 1) {
        Require(!Apply(neutral, current, original, out, camera, head, true, maximum, scale), "invalid input is rejected");
        Require(std::memcmp(&out, &sentinel, sizeof(out)) == 0, "rejected input leaves output unchanged");
    };

    Transform current = neutral;
    current.position[1] = std::numeric_limits<float>::quiet_NaN();
    rejected(current, wrist, kCamera, kIdentity);
    current = neutral; current.rotation[0] = std::numeric_limits<float>::infinity();
    rejected(current, wrist, kCamera, kIdentity);
    current = neutral; current.rotation[0] = 2;
    rejected(current, wrist, kCamera, kIdentity);
    current = neutral; current.rotation[1] = 0.01f;
    rejected(current, wrist, kCamera, kIdentity);
    current = neutral; current.rotation[0] = -1; // Reflection is not a tracked rotation.
    rejected(current, wrist, kCamera, kIdentity);
    float invalid[9]; std::memcpy(invalid, kCamera, sizeof(invalid)); invalid[0] = 0.1f;
    rejected(neutral, wrist, invalid, kIdentity);
    std::memcpy(invalid, kIdentity, sizeof(invalid)); invalid[0] = -1;
    rejected(neutral, wrist, kCamera, invalid);
    Transform invalidWrist = wrist; invalidWrist.position[0] = std::numeric_limits<float>::infinity();
    rejected(neutral, invalidWrist, kCamera, kIdentity);
    invalidWrist = wrist; invalidWrist.rotation[4] = 0;
    rejected(neutral, invalidWrist, kCamera, kIdentity);
    for (float scale : {0.0f, -100.0f, 0.0001f, 100001.0f, std::numeric_limits<float>::quiet_NaN()})
        rejected(neutral, wrist, kCamera, kIdentity, scale);
    for (float maximum : {0.0f, -1.0f, 10.1f, std::numeric_limits<float>::infinity()})
        rejected(neutral, wrist, kCamera, kIdentity, 100, maximum);
    rejected(neutral, wrist, nullptr, kIdentity);
    rejected(neutral, wrist, kCamera, nullptr);
    Transform invalidNeutral = neutral; invalidNeutral.position[0] = std::numeric_limits<float>::quiet_NaN();
    Require(!Apply(invalidNeutral, neutral, wrist, out), "invalid calibration position is rejected");
    invalidNeutral = neutral; invalidNeutral.rotation[0] = -1;
    Require(!Apply(invalidNeutral, neutral, wrist, out), "reflected calibration rotation is rejected");
    Require(std::memcmp(&out, &sentinel, sizeof(out)) == 0, "invalid calibration leaves output unchanged");
}

void TestArmReach() {
    HandsMath::ArmReach reach{};
    Require(HandsMath::ResolveArmReach(26,23,40,1.15f,reach)&&
        Close(reach.upperLength,26)&&Close(reach.lowerLength,23)&&Close(reach.distance,40)&&
        Close(reach.stretch,1)&&!reach.clamped,"within-reach target keeps native arm lengths");
    Require(HandsMath::ResolveArmReach(26,23,55,1.15f,reach)&&Close(reach.distance,55)&&
        !reach.clamped&&reach.stretch>1&&reach.stretch<1.15f,
        "previously unreachable controller target uses only the necessary extension");
    Require(Close(reach.upperLength/reach.lowerLength,26.f/23),"arm extension retains anatomical segment ratio");
    Require(HandsMath::ResolveArmReach(26,23,100,1.15f,reach)&&Close(reach.stretch,1.15f)&&
        Close(reach.distance,55.821f)&&reach.clamped,"far tracker target respects bounded extension and elbow bend");
    Require(HandsMath::ResolveArmReach(26,23,100,1,reach)&&Close(reach.distance,48.54f)&&
        Close(reach.stretch,1),"100 percent setting preserves the original native reach");
    Require(HandsMath::ResolveArmReach(26,23,0,1.25f,reach)&&Close(reach.distance,3.46f)&&
        Close(reach.stretch,1)&&reach.clamped,"controller at shoulder keeps a finite unstretched folded arm");
    const auto sentinel=reach;
    for(float invalid:{.9f,1.251f,std::numeric_limits<float>::quiet_NaN()}) {
        Require(!HandsMath::ResolveArmReach(26,23,55,invalid,reach),"invalid extension setting rejected");
        Require(std::memcmp(&reach,&sentinel,sizeof(reach))==0,"invalid reach leaves prior output intact");
    }
    Require(!HandsMath::ResolveArmReach(0,23,55,1.15f,reach)&&
        !HandsMath::ResolveArmReach(26,23,-1,1.15f,reach)&&
        !HandsMath::ResolveArmReach(26,23,std::numeric_limits<float>::infinity(),1.15f,reach),
        "invalid bones and tracker distances cannot stretch the skeleton");
    const float shoulders[2][3]{{-19,0,0},{19,0,0}}, radii[2]{49,49};
    Require(HandsMath::ResolveArmReach(26,23,70,1.f,reach,HandsMath::CrouchedBendCosine)&&
        Close(reach.upperLength,26)&&Close(reach.lowerLength,23)&&
        Close((reach.distance*reach.distance-26*26-23*23)/(2*26*23),HandsMath::CrouchedBendCosine),
        "crouched arms retain their authored lengths and elbow flexion");
    Require(Close(HandsMath::ShoulderTravel(44,49),0)&&Close(HandsMath::ShoulderTravel(56,49),4.2f)&&
        Close(HandsMath::ShoulderTravel(120,49),5.88f),"shoulder advance is bounded and starts only at native reach");
    const float down[]{0,-1,0},front[]{0,0,-1};
    float left[3]{},right[3]{};
    for(const auto* direction:{down,front}){
        Require(HandsMath::FirstPersonElbowPole(direction,0,left)&&HandsMath::FirstPersonElbowPole(direction,1,right),
            "both elbow poles remain defined through a full extension and straight down");
        Require(Close(left[0],-right[0])&&Close(left[1],right[1])&&Close(left[2],right[2])&&
            Close(std::hypot(left[0],left[1],left[2]),1),"elbow frame stays unit and mirrored");
    }
    for(int owner:{0,1}){
        float wrists[2][3]{{-5,-10,65},{5,-10,65}};
        wrists[owner][2]=32;
        const float separation=wrists[1][2]-wrists[0][2];
        Require(HandsMath::FitCoupledReach(shoulders,radii,wrists),"two-handed hold can fit both native arms");
        for(unsigned hand=0;hand<2;++hand)
            Require(std::hypot(wrists[hand][0]-shoulders[hand][0],wrists[hand][1],wrists[hand][2])<=49.02f,
                "both grips fit within the native shoulder reach");
        Require(Close(wrists[1][2]-wrists[0][2],separation),"grips preserve the rifle's spacing for either trigger hand");
    }
}

void TestPhysicalGripAndMuzzle() {
    const float head[3] = {1,2,3}, anchor[3] = {10,160,30};
    float grip[2][9]{};
    for (int hand = 0; hand < 2; ++hand)
        Require(HandsMath::ControllerGripAxes(hand, grip[hand]), "mirrored anatomical grip is available");
    Require(!HandsMath::ControllerGripAxes(2, grip[0]), "unknown hand does not overwrite grip");
    const Transform poses[] = {
        Pose(1.2f,1.7f,2.6f), Pose(1.2f,1.7f,2.6f,kYaw90),
        Pose(1.2f,1.7f,2.6f,kPitch90), Pose(1.2f,1.7f,2.6f,kRoll90),
        Pose(1.2f,1.7f,2.6f,kCamera) // reflection must fail independently of the grip
    };
    auto localVector = [](const float vector[3], const Transform& wrist, float output[3]) {
        for (int axis = 0; axis < 3; ++axis)
            output[axis] = vector[0]*wrist.rotation[6+axis]+vector[1]*wrist.rotation[3+axis]+vector[2]*wrist.rotation[axis];
    };
    for (int hand = 0; hand < 2; ++hand) {
        for (int i = 0; i < 4; ++i) {
            Transform wrist{}; float forward[3]{}, up[3]{};
            Require(HandsMath::ApplyTrackedGrip(kCamera,kIdentity,head,poses[i],grip[hand],anchor,100,1.25f,wrist),
                    "absolute anatomical grip accepts yaw/pitch/roll");
            RequirePosition(wrist,30,130,70,"controller rotation does not rotate head-relative wrist position");
            Require(HandsMath::ControllerAim(kCamera,kIdentity,poses[i],forward,up), "physical Touch ray is available");
            float fingers[3]{}, thumb[3]{}, palm[3]{};
            const float localFingers[3] = {1,0,0}, localThumb[3] = {0,hand ? 1.f : -1.f,0};
            const float localPalm[3] = {0,0,1};
            localVector(localFingers,wrist,fingers); localVector(localThumb,wrist,thumb); localVector(localPalm,wrist,palm);
            for (int axis = 0; axis < 3; ++axis) {
                Require(Close(fingers[axis],forward[axis]), "both native +X finger axes follow absolute controller forward");
                Require(Close(thumb[axis],up[axis]), "mirrored native thumb axes remain upright");
            }
            if (i == 0)
                Require(Close(palm[0],hand ? -1.f : 1.f), "neutral palms face inward on opposite hands");
            Require(std::fabs(HandsMath::Detail::Determinant(wrist.rotation)+1) < .0001,
                    "native wrist rows retain Glacier handedness");
        }
    }
    const float muzzleForward[3] = {.6f,0,.8f}, muzzleUp[3] = {0,1,0};
    float weaponGrip[9]{};
    Require(HandsMath::WristAxesForMuzzle(muzzleForward,muzzleUp,weaponGrip),"nontrivial native weapon attachment grip accepted");
    constexpr float yawThenRoll[9] = {0,0,1, 1,0,0, 0,1,0};
    const Transform weaponPose = Pose(1.2f,1.7f,2.6f,yawThenRoll);
    Transform weaponWrist{}; float ray[3]{}, rayUp[3]{}, visualForward[3]{}, visualUp[3]{};
    Require(HandsMath::ApplyTrackedGrip(kCamera,kYaw90,head,weaponPose,weaponGrip,anchor,100,1.25f,weaponWrist),
            "weapon grip accepts noncommuting head yaw and controller roll");
    Require(HandsMath::ControllerAim(kCamera,kYaw90,weaponPose,ray,rayUp),"weapon ray uses the same calibrated body transform");
    localVector(muzzleForward,weaponWrist,visualForward); localVector(muzzleUp,weaponWrist,visualUp);
    for (int axis = 0; axis < 3; ++axis) {
        Require(Close(visualForward[axis],ray[axis]),"visual muzzle and projectile ray point in the same direction");
        Require(Close(visualUp[axis],rayUp[axis]),"weapon roll follows physical controller up");
    }
    Transform sentinel = Pose(99,98,97); weaponWrist=sentinel;
    Require(!HandsMath::ApplyTrackedGrip(kCamera,kIdentity,head,poses[4],grip[0],anchor,100,1.25f,weaponWrist),
            "reflected tracked controller cannot become a native grip");
    Require(std::memcmp(&weaponWrist,&sentinel,sizeof(sentinel))==0,"rejected grip leaves published pose unchanged");
    Require(!HandsMath::WristAxesForMuzzle(muzzleForward,muzzleForward,weaponGrip),"parallel muzzle axes rejected");
}

} // namespace

int main() {
    {float eye[]{10,170,20};const float human[]{0,0,1,0,1,0,1,0,0};HostageView::Setback(eye,human,35);
        Require(Close(eye[0],10)&&Close(eye[1],170)&&Close(eye[2],-15),"hostage eye setback preserves height and adds room ahead");
    }
    {
        float leftEye[]{0,170,0},rightEye[]{0,170,0};
        const float axes[]{0,0,1,0,1,0,1,0,0};
        HostageView::SideSpace(leftEye,axes,12,0);HostageView::SideSpace(rightEye,axes,12,1);
        Require(Close(leftEye[0],12)&&Close(rightEye[0],-12)&&Close(leftEye[1],170),"viewer moves opposite the holding hand so the captive has room on that hand's side");
        HostageView::RootEye rootEye;
        const float groundEye[]{10,0,20},ordinaryEye[]{12,170,25};
        rootEye.Remember(1,1,axes,groundEye,ordinaryEye);float pairedEye[]{0,170,0};
        Require(rootEye.Apply(1,1,axes,groundEye,pairedEye)&&Close(pairedEye[0],12)&&Close(pairedEye[2],25),
            "paired camera retains the ordinary eye offset without adding a release displacement");
        const float movedFloor[]{22,10,24};
        pairedEye[1]=123;
        Require(rootEye.Apply(1,1,axes,movedFloor,pairedEye,true)&&Close(pairedEye[0],24)&&
            Close(pairedEye[1],180)&&Close(pairedEye[2],29),"the held eye follows the real actor floor without animated bob");
        pairedEye[1]=124;
        Require(rootEye.Apply(1,1,axes,movedFloor,pairedEye)&&Close(pairedEye[1],124),
            "the seated eye may retain its own height through the held anchor");
        Require(!rootEye.Apply(1,2,axes,groundEye,pairedEye),"new calibration cannot reuse an old paired eye");
        HostageView::EyeBlend eyeBlend;
        eyeBlend.Update(1,1,100,true);eyeBlend.Update(1,1,116,false);
        Require(eyeBlend.weight>.9f&&eyeBlend.weight<1,"release retains eye offset on its first frame");
        for(unsigned t=132;t<450;t+=16)eyeBlend.Update(1,1,t,false);
        Require(eyeBlend.weight==0,"released eye and hand origin converge to ordinary view");
        eyeBlend.Update(1,1,500,true);eyeBlend.Update(1,2,516,false);
        Require(eyeBlend.weight==0,"recenter cannot reuse a hostage offset");
        HostageView::ExitHold exit;
        Require(exit.Update(1,1,100,true,1,2)&&exit.hand==1&&exit.Update(1,1,200,false,1,0),"release retains the last hand and yaw until native FPS resumes");
        Require(!exit.Update(1,1,220,false,2,0),"native FPS completion ends exit view retention");
        HostageRecovery::ViewGrace view;
        Require(view.Update(1,2,100,true,true)&&view.Update(1,2,500,false,true),"death/exit retains the VR anchor during native camera cleanup");
        Require(view.Update(1,2,5000,false,true,true),"verified native cleanup stays first-person past a brief transition");
        Require(!view.Update(1,2,5010,false,false),"ordinary camera immediately ends hostage recovery");
        view.Update(1,2,6000,true,true);
        Require(!view.Update(1,3,6010,false,true,true),"new level cannot reuse an old hostage camera");
        view.Update(1,3,7000,true,true);
        Require(!view.Update(1,3,9200,false,true),"an unverified console cannot prolong hostage recovery");
    }
    {HostageView::Heading view;
        const float forward[]{0,0,1,0,1,0,1,0,0};const float turned[]{1,0,0,0,1,0,0,0,-1};
        Require(view.Update(1,2,100,false,forward,0,false),"normal view seeds hostage heading");
        Require(view.Update(1,2,110,true,turned,0,false,forward)&&Close(view.basis[0],0)&&Close(view.basis[2],1),
            "native orbit rotation cannot turn the held VR view");
        Require(view.Update(1,3,112,true,turned,0,false,forward)&&Close(view.basis[2],1),
            "recentering an active pair retains its world heading");
        Require(view.Update(1,3,114,true,turned,0,false,forward),"the next tracked sample uses the new reference");
        float strafe[]{1,0};Require(HeadRelativeMovement(kIdentity,kIdentity,strafe,view.compensation)&&
            Close(strafe[0],0)&&Close(strafe[1],1),"strafe remains world-right when native camera has auto-turned ninety degrees");
        float ahead[]{0,1};Require(HeadRelativeMovement(kIdentity,kIdentity,ahead,view.compensation)&&
            Close(ahead[0],-1)&&Close(ahead[1],0),"forward remains rendered-forward independently of the native camera");
        Require(view.Update(1,3,120,true,forward,0,true,forward)&&Close(view.basis[2],1),
            "requested turn leaves the view stationary until the pair can move");
        float manual[9];std::memcpy(manual,forward,sizeof(manual));BodyHeading::Compensate(manual,-.1f);
        Require(view.Update(1,3,130,true,turned,0,true,manual)&&Close(view.basis[0],std::sin(.1f)),
            "right-stick turning follows the actor even when the native camera looks elsewhere");
        Require(view.Update(1,3,140,true,forward,0,true)&&Close(view.basis[0],std::sin(.1f)),
            "a missing actor sample cannot replace the turn with camera motion");
        Require(view.Update(1,3,150,true,forward,0,true,forward)&&Close(view.basis[0],std::sin(.1f)),
            "the first recovered actor sample cannot jump the held view");
        Require(view.Update(1,3,160,false,forward,0,false)&&!view.active&&Close(view.basis[2],1),"completed release restores the normal camera basis");
        Require(view.Update(1,4,170,true,turned,0,false,forward)&&Close(view.basis[0],1),"recenter cannot reuse the old hostage heading");}

    {HostageWalk::Selector walk;
        Require(walk.Update(1,.9f)==0&&walk.Update(1,1.4f)==0,"diagonal movement keeps forward walking");
        Require(walk.Update(.2f,1)==2,"only a clearly sideways movement enables right strafe");
        Require(walk.Update(.3f,1)==2&&walk.Update(.9f,1)==0,"different entry/exit thresholds stop boundary toggling");
        Require(walk.Update(-1,.8f)==1&&walk.Update(.1f,-1)==3,"backward diagonal and explicit left strafe use the correct clips");
        Require(walk.Update(0,0)==-1,"idle keeps native idle animation");
        HostageWalk::Selector timed;
        Require(timed.Update(1,1,100)==0&&timed.Update(.1f,1,110)==0&&timed.Update(1,1,170)==0,
            "brief lateral controller noise cannot change the step");
        Require(timed.Update(.1f,1,200)==0&&timed.Update(.1f,1,259)==0&&timed.Update(.1f,1,260)==2,
            "sustained explicit sideways walking changes the descriptor");
        Require(timed.Update(.9f,1,300)==2&&timed.Update(.9f,1,360)==0,
            "diagonal walking returns to forward after confirmation");
        timed.Update(0,0,400);
        Require(timed.Update(0,-1,410)==3,"first lateral step immediately uses the matching clip");
    }
    {HostageBackGrip::Contact contact;const float basis[]{0,0,1,0,1,0,1,0,0},root[]{0,0,0};
        float world[3]{};Require(contact.World(basis,root,1,world)&&
            Close(world[0],0)&&Close(world[1],1.44f)&&Close(world[2],.30f),"back grip is centered on the upper torso");
        const float turned[]{1,0,0,0,1,0,0,0,-1},moved[]{100,0,200};
        Require(contact.World(turned,moved,100,world)&&Close(world[0],130)&&Close(world[1],144)&&Close(world[2],200),
            "back point follows captive translation and rotation in native units");
        contact.FollowUpperSpine(100,1.2f,.16f);const float lowered=contact.height;
        const float setback=contact.depth;
        contact.FollowUpperSpine(116,2.4f,.25f);
        Require(lowered<1.44f&&lowered>1.36f&&setback>.30f&&setback<.33f&&
            Close(contact.height,lowered)&&Close(contact.depth,setback),
            "the grip follows measured spine height and depth, and rejects invalid palettes");
        contact.FollowUpperSpine(132,1.2f,.16f);
        Require(Close(contact.depth,.33f),"the palm keeps clearance behind the animated spine, not the actor origin");
        contact.FollowFloor(150,0);
        contact.FollowFloor(166,.17f);
        Require(Close(contact.verticalCorrection,-.115f),"a step advances the palm less than the full floor jump");
        contact.FollowFloor(198,.17f);
        Require(contact.verticalCorrection<0&&contact.verticalCorrection>-.115f,"the palm catches up to the new step smoothly");
        contact.FollowFloor(214,.59f);
        Require(contact.verticalCorrection==0,"a larger reposition resets the step correction");
    }
    {
        struct Point {float x,y,z;};
        const float target[]{102,154,207},turned[]{1,0,0,0,1,0,0,0,-1};
        for(const auto* basis:{kCamera,turned})for(unsigned hand:{0u,1u}){
            Transform wrist{};
            Require(HandsHostagePose::Grip(basis,target,hand,100,wrist)&&
                Close(float(HandsMath::Detail::Determinant(wrist.rotation)),-1),
                "each hostage hand keeps a valid native wrist basis as the captive turns");
            const auto palm=HandPalm::Center<Point>(wrist.rotation,wrist.position,100);
            Require(Close(palm.x,target[0]/100)&&Close(palm.y,target[1]/100)&&Close(palm.z,target[2]/100),
                "the rendered palm, not the wrist pivot, lies directly on the measured captive contact");
            float normal=0,inward=0;
            for(unsigned a=0;a<3;++a){
                normal+=wrist.rotation[a]*basis[3+a];
                inward+=wrist.rotation[6+a]*basis[6+a]*(hand?1.f:-1.f);
            }
            Require(Close(normal,-1)&&inward>.13f&&inward<.15f&&Close(wrist.rotation[7],0),
                "the palm faces down and fingers point ahead along either side of the collar");
        }
        Transform contact{}, tracked{};
        Require(HandsHostagePose::Grip(kCamera,target,0,100,contact)&&
                HandsHostagePose::Grip(turned,target,1,100,tracked),"prepare two valid tracked wrist poses");
        tracked.position[1]-=18;
        const auto initial=HandsHostagePose::Approach(tracked,contact,0);
        const auto halfway=HandsHostagePose::Approach(tracked,contact,105);
        const auto settled=HandsHostagePose::Approach(tracked,contact,210);
        Require(Close(initial.position[1],tracked.position[1])&&Close(initial.rotation[6],tracked.rotation[6])&&
                Close(halfway.position[1],(tracked.position[1]+contact.position[1])*.5f)&&
                HandsMath::Detail::ValidTransform(halfway,false)&&Close(settled.position[1],contact.position[1]),
                "grip approaches from the controller with a smooth valid wrist orientation");
        float point[]{target[0],target[1],target[2]};
        Transform swivel{};
        Require(HandsHostagePose::Grip(kCamera,target,0,100,swivel,.50f)&&
                std::fabs(swivel.rotation[6]-contact.rotation[6])>.15f&&Close(swivel.rotation[1],-1),
                "wrist rotation swivels the grip while keeping the palm down");
        for(unsigned a=0;a<3;++a)tracked.position[a]+=kCamera[a]*100+kCamera[3+a]*100+kCamera[6+a]*100;
        HandsHostagePose::AdjustContact(kCamera,tracked,100,point);
        for(unsigned a=0;a<3;++a)
            Require(Close(point[a],target[a]+kCamera[a]*3.5f+kCamera[3+a]*4+kCamera[6+a]*4.5f),
                "the palm slides along the upper back within the established contact clearance");
        const float invalid[9]{};
        Transform result=Pose(4,5,6);
        Require(!HandsHostagePose::Grip(invalid,target,0,100,result)&&Close(result.position[0],4),
            "a stale fixture cannot corrupt the tracked grip pose");
    }

    {
        float forward[2]={0,1};
        Require(HeadRelativeMovement(kIdentity,kYaw90,forward)&&Close(forward[0],-1)&&Close(forward[1],0),
            "forward movement follows rendered HMD heading rather than native camera heading");
        float straight[2]={0,1};
        Require(HeadRelativeMovement(kYaw90,kYaw90,straight)&&Close(straight[0],0)&&Close(straight[1],1),
            "calibrated neutral yaw is removed exactly once for movement");
        float vertical[2]={.2f,.7f};
        Require(!HeadRelativeMovement(kIdentity,kPitch90,vertical)&&Close(vertical[0],.2f)&&Close(vertical[1],.7f),
            "looking vertically never invents a movement heading");
    }
    TestIdentityAndCentimetres();
    TestCameraAndNeutralHeadYaw();
    TestOrientationAndCalibration();
    TestClampAndNoAccumulation();
    TestHeadRelativePlacement();
    TestInvalidData();
    TestArmReach();
    TestPhysicalGripAndMuzzle();
    std::printf("Controller-to-wrist transform tests: %s (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
