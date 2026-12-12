#include "hands_scope_logic.hpp"

#include <cstdio>
#include <limits>

namespace {

using HandsScopeLogic::Config;
using HandsScopeLogic::Engine;
using HandsScopeLogic::Evaluation;
using HandsScopeLogic::Pose;
using HandsScopeLogic::Sample;
int failures = 0;

void Require(bool condition, const char* message) {
    if (!condition) {
        ++failures;
        std::printf("FAIL: %s\n", message);
    }
}

bool Close(float left, float right, float tolerance = .00002f) {
    return std::isfinite(left) && std::isfinite(right) && std::fabs(left - right) <= tolerance;
}

Pose TrackedPose(float x = 0, float y = 0, float z = 0) {
    Pose result{};
    result.valid = true;
    result.position[0] = x;
    result.position[1] = y;
    result.position[2] = z;
    return result;
}

Sample Aimed(float x = .032f, float y = -.08f, float z = -.04f) {
    Sample result{};
    result.head = TrackedPose();
    result.controller = TrackedPose(x, y, z);
    result.weapon = 123;
    result.allowed = true;
    return result;
}

Pose TransformPose(const Pose& pose, const float rotation[9], const float origin[3]) {
    Pose result = pose;
    for (int row = 0; row < 3; ++row) {
        result.position[row] = origin[row];
        for (int axis = 0; axis < 3; ++axis)
            result.position[row] += rotation[row * 3 + axis] * pose.position[axis];
        for (int column = 0; column < 3; ++column) {
            result.rotation[row * 3 + column] = 0;
            for (int axis = 0; axis < 3; ++axis)
                result.rotation[row * 3 + column] += rotation[row * 3 + axis] * pose.rotation[axis * 3 + column];
        }
    }
    return result;
}

void TestBothEyesAndOffsets() {
    Config config{};
    config.enterLateralToleranceMeters=config.exitLateralToleranceMeters=config.facePenetrationToleranceMeters=0;
    const Evaluation right = HandsScopeLogic::Evaluate(config, Aimed());
    Require(right.valid && right.enter && right.stay && right.closestEye == 1,
        "optic aligned with right eye enters scope");
    Require(Close(right.distanceMeters, 0) && Close(right.lateralMeters, 0) &&
        Close(right.axialMeters, .06f) && Close(right.eyes[1].eyeDistanceMeters, .06f),
        "controller up/forward offsets put optic at eye relief target");
    Require(!right.eyes[0].enter, "opposite eye outside optical cone does not count as aligned");
    const Evaluation left = HandsScopeLogic::Evaluate(config, Aimed(-.032f));
    Require(left.valid && left.enter && left.closestEye == 0 && Close(left.distanceMeters, 0),
        "left eye works without a dominant-eye setting");

    const Evaluation realistic = HandsScopeLogic::Evaluate(config, Aimed(.06f, -.10f, -.20f));
    Require(realistic.enter && realistic.closestEye == 1 &&
        Close(realistic.distanceMeters, std::sqrt(.028f*.028f + .02f*.02f + .16f*.16f)),
        "normal grip twenty centimetres forward and ten centimetres below head is usable");
    Require(!HandsScopeLogic::Evaluate(config, Aimed(.032f, -.08f, -.50f)).stay,
        "arm extended toward target is outside scope gesture");

    Config custom = config;
    custom.opticOffsetUpMeters = .12f;
    custom.opticOffsetForwardMeters = .04f;
    custom.eyeOffsetMeters = .04f;
    custom.eyeReliefMeters = .08f;
    const Evaluation adjusted = HandsScopeLogic::Evaluate(custom, Aimed(.04f, -.12f, -.04f));
    Require(adjusted.enter && Close(adjusted.distanceMeters, 0) && Close(adjusted.axialMeters, .08f),
        "configured optic height, forward offset, eye spacing, and relief are applied");
}

void TestTempleBackwardsAndOrientation() {
    Config config{};
    config.enterLateralToleranceMeters=config.exitLateralToleranceMeters=config.facePenetrationToleranceMeters=0;
    const Evaluation temple = HandsScopeLogic::Evaluate(config, Aimed(.20f, -.08f, -.02f));
    Require(temple.distanceMeters < config.enterDistanceMeters && !temple.enter && !temple.stay,
        "gun near temple is rejected despite passing distance-only proximity");
    const Evaluation behind = HandsScopeLogic::Evaluate(config, Aimed(.032f, -.08f, .04f));
    Require(behind.valid && !behind.enter && !behind.stay && behind.eyes[1].faceAxialMeters < 0,
        "optic behind face is rejected");
    Sample backwards = Aimed(.032f, -.08f, -.08f);
    backwards.controller.rotation[0] = -1;
    backwards.controller.rotation[8] = -1;
    const Evaluation opposite = HandsScopeLogic::Evaluate(config, backwards);
    Require(opposite.valid && Close(opposite.angleDegrees, 180) && !opposite.stay,
        "backwards gun is rejected even with optic at correct eye position");

    constexpr float radiansPerDegree = .017453292519943295f;
    Sample tilted = Aimed();
    const float angle = 15 * radiansPerDegree;
    const float c = std::cos(angle), s = std::sin(angle);
    const float yaw[9] = {c,0,s, 0,1,0, -s,0,c};
    for (int i = 0; i < 9; ++i) tilted.controller.rotation[i] = yaw[i];
    tilted.controller.position[0] = .032f - s * .13f;
    tilted.controller.position[2] = -c * .13f;
    const Evaluation slight = HandsScopeLogic::Evaluate(config, tilted);
    Require(slight.enter && slight.eyes[1].enter && Close(slight.angleDegrees, 15, .0001f) &&
        Close(slight.eyes[1].lateralMeters, 0),
        "small head/controller angle with eye behind optic is accepted");
    Require(slight.closestEye == 0 && !slight.eyes[0].enter,
        "eye on tilted optic axis can differ from nearest head-forward relief target");
    tilted.controller.rotation[0] = 0;
    tilted.controller.rotation[2] = 1;
    tilted.controller.rotation[6] = -1;
    tilted.controller.rotation[8] = 0;
    Require(!HandsScopeLogic::Evaluate(config, tilted).stay,
        "sideways controller fails angular alignment");

    Sample rolled = Aimed(.032f, .08f, -.04f);
    rolled.controller.rotation[0] = -1;
    rolled.controller.rotation[4] = -1;
    const Evaluation upsideDown = HandsScopeLogic::Evaluate(config, rolled);
    Require(upsideDown.enter && Close(upsideDown.distanceMeters, 0),
        "optic offset follows physical controller roll rather than world up");
}

void TestTrackingSpaceInvariance() {
    const Sample sample = Aimed(.06f, -.10f, -.20f);
    const Evaluation before = HandsScopeLogic::Evaluate(Config{}, sample);
    // Proper rotation with yaw and pitch; nonzero origin mimics recentering.
    constexpr float rotation[9] = {0,0,1, 1,0,0, 0,1,0};
    constexpr float origin[3] = {2.5f,-3.1f,7.2f};
    Sample changed = sample;
    changed.head = TransformPose(sample.head, rotation, origin);
    changed.controller = TransformPose(sample.controller, rotation, origin);
    const Evaluation after = HandsScopeLogic::Evaluate(Config{}, changed);
    Require(after.enter == before.enter && after.stay == before.stay && after.closestEye == before.closestEye &&
        Close(after.distanceMeters, before.distanceMeters) && Close(after.axialMeters, before.axialMeters) &&
        Close(after.lateralMeters, before.lateralMeters) && Close(after.angleDegrees, before.angleDegrees),
        "joint head/controller rotation and tracking-origin translation preserve gesture metrics");
    changed.head = sample.head;
    Require(!HandsScopeLogic::Evaluate(Config{}, changed).stay,
        "head must move with controller; independent head motion changes gesture");
}

void TestDwellAndHysteresis() {
    const Sample near = Aimed(.032f, -.08f, -.20f);
    const Sample far = Aimed(.032f, -.08f, -.50f);
    const Sample between = Aimed(.032f, -.08f, -.40f);
    const Evaluation band = HandsScopeLogic::Evaluate(Config{}, between);
    Require(!band.enter && band.stay, "exit radius exceeds entry radius");
    Engine engine{};
    Require(!engine.Tick(near, 1000) && !engine.Tick(near, 1119) && engine.Tick(near, 1120),
        "entry requires full stable 120 millisecond dwell");
    Require(engine.Tick(between, 1150) && engine.Tick(between, 2000),
        "active scope stays within larger hysteresis radius");
    Require(engine.Tick(far, 2100) && engine.Tick(far, 2279) && !engine.Tick(far, 2280),
        "exit requires full stable 180 millisecond dwell");
    Require(!engine.Tick(between, 2400) && !engine.Tick(between, 3000),
        "hysteresis band alone cannot reactivate inactive scope");
    Require(engine.LastEvaluation().valid && !engine.Desired(),
        "engine exposes current evaluation and desired native state");

    Engine noisy{};
    Require(!noisy.Tick(near, 0) && !noisy.Tick(far, 60) && !noisy.Tick(near, 80) &&
        !noisy.Tick(near, 199) && noisy.Tick(near, 200),
        "entry dwell restarts after pose leaves entry region");
    Require(noisy.Tick(far, 250) && noisy.Tick(between, 350) && noisy.Tick(far, 400) &&
        noisy.Tick(far, 579) && !noisy.Tick(far, 580),
        "brief tracking-position jitter does not complete exit dwell");

    Config instant{};
    instant.enterDelayMs = 0;
    instant.exitDelayMs = 0;
    Engine immediate(instant);
    Require(immediate.Tick(near, 0) && !immediate.Tick(far, 1),
        "zero delays perform transitions on first qualifying tick including tick zero");
}

void Activate(Engine& engine, const Sample& sample, std::uint32_t now) {
    Require(!engine.Tick(sample, now) && engine.Tick(sample, now + 120), "test setup activates scope");
}

void TestResetsAndClockWrap() {
    const Sample near = Aimed();
    Engine engine{};
    Activate(engine, near, 1000);
    Sample changed = near;
    changed.weapon = 456;
    Require(!engine.Tick(changed, 1200) && !engine.Tick(changed, 1319) && engine.Tick(changed, 1320),
        "weapon change immediately releases scope and requires fresh entry dwell");
    changed.allowed = false;
    Require(!engine.Tick(changed, 1321) && !engine.LastEvaluation().valid,
        "unsupported weapon or disabled gameplay immediately resets scope");
    Activate(engine, near, 1400);
    changed = near;
    changed.head.valid = false;
    Require(!engine.Tick(changed, 1521), "head tracking loss immediately releases scope");
    Activate(engine, near, 1600);
    changed = near;
    changed.controller.valid = false;
    Require(!engine.Tick(changed, 1721), "controller tracking loss immediately releases scope");
    Activate(engine, near, 1800);
    changed = near;
    changed.weapon = 0;
    Require(!engine.Tick(changed, 1921), "no held weapon immediately releases scope");
    Activate(engine, near, 2000);
    engine.Reset();
    Require(!engine.Desired() && !engine.LastEvaluation().valid && !engine.Tick(near, 2121),
        "explicit reset clears active state and pending dwell");
    engine.SetConfig(Config{});
    Require(!engine.Tick(near, 3000) && !engine.Tick(near, 3119) && engine.Tick(near, 3120),
        "configuration replacement clears any previous pending transition");

    Engine wrapped{};
    constexpr std::uint32_t maximum = std::numeric_limits<std::uint32_t>::max();
    Require(!wrapped.Tick(near, maximum - 59) && !wrapped.Tick(near, 59) && wrapped.Tick(near, 60),
        "entry dwell is correct across DWORD clock wrap");
    const Sample far = Aimed(.032f, -.08f, -.5f);
    Require(wrapped.Tick(far, maximum - 89) && wrapped.Tick(far, 89) && !wrapped.Tick(far, 90),
        "exit dwell is correct across DWORD clock wrap");
}

void TestInvalidInputsAndConfig() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float infinity = std::numeric_limits<float>::infinity();
    Sample invalid = Aimed();
    invalid.controller.position[0] = nan;
    Require(!HandsScopeLogic::Evaluate(Config{}, invalid).valid, "NaN controller position is rejected");
    invalid = Aimed();
    invalid.head.rotation[0] = infinity;
    Require(!HandsScopeLogic::Evaluate(Config{}, invalid).valid, "nonfinite head rotation is rejected");
    invalid = Aimed();
    invalid.controller.rotation[0] = 2;
    Require(!HandsScopeLogic::Evaluate(Config{}, invalid).valid, "scaled controller rotation is rejected");
    invalid = Aimed();
    invalid.head.rotation[0] = -1;
    Require(!HandsScopeLogic::Evaluate(Config{}, invalid).valid, "reflected head matrix is rejected");
    invalid = Aimed();
    for (float& component : invalid.controller.rotation) component = 0;
    Require(!HandsScopeLogic::Evaluate(Config{}, invalid).valid, "degenerate rotation is rejected");
    invalid = Aimed();
    invalid.controller.position[0] = std::numeric_limits<float>::max();
    invalid.head.position[0] = -std::numeric_limits<float>::max();
    Require(!HandsScopeLogic::Evaluate(Config{}, invalid).valid,
        "finite positions whose metric overflows float fail closed");
    Require(!HandsScopeLogic::Evaluate(Config{}, Sample{}).valid, "default sample is unavailable");

    Config config{};
    Require(HandsScopeLogic::ValidConfig(config), "default configuration is valid");
    float* fields[] = {&config.enterDistanceMeters, &config.exitDistanceMeters, &config.enterAngleDegrees,
        &config.exitAngleDegrees, &config.eyeOffsetMeters, &config.eyeReliefMeters,
        &config.opticOffsetUpMeters, &config.opticOffsetForwardMeters,&config.enterLateralToleranceMeters,
        &config.exitLateralToleranceMeters,&config.facePenetrationToleranceMeters};
    for (float* field : fields) {
        const float old = *field;
        *field = nan;
        Require(!HandsScopeLogic::Evaluate(config, Aimed()).valid, "every nonfinite config field fails closed");
        *field = old;
    }
    config.exitDistanceMeters = .1f;
    Require(!HandsScopeLogic::ValidConfig(config), "inverted distance hysteresis is rejected");
    config = Config{};
    config.exitAngleDegrees = 10;
    Require(!HandsScopeLogic::ValidConfig(config), "inverted angle hysteresis is rejected");
    config = Config{};
    config.exitAngleDegrees = 90;
    Require(!HandsScopeLogic::ValidConfig(config), "angles that allow sideways aim are rejected");
    config = Config{};
    config.enterDelayMs = 60001;
    Require(!HandsScopeLogic::ValidConfig(config), "unbounded dwell is rejected");
    config = Config{};
    config.eyeOffsetMeters = -.032f;
    Require(!HandsScopeLogic::ValidConfig(config), "negative eye spacing is rejected");

    Engine active{};
    Activate(active, Aimed(), 100);
    active.SetConfig(config);
    Require(!active.Tick(Aimed(), 221) && !active.Desired(), "invalid replacement config disables gesture");
}

void TestEstimatedOpticAtFace() {
    const Config config{};
    const Sample imperfect=Aimed(.032f,-.005f,-.02f);
    Require(HandsScopeLogic::Evaluate(config,imperfect).enter,
        "estimated optic seven centimetres above the eye activates at close face distance");
    Config strict=config;
    strict.enterLateralToleranceMeters=strict.exitLateralToleranceMeters=strict.facePenetrationToleranceMeters=0;
    Require(!HandsScopeLogic::Evaluate(strict,imperfect).enter,
        "the previously strict cone cannot accept the same visible-optic model offset");
    Require(HandsScopeLogic::Evaluate(config,Aimed(.032f,-.08f,.04f)).enter,
        "brief two-centimetre overlap with the face still activates instead of silently missing the gesture");
    Require(!HandsScopeLogic::Evaluate(config,Aimed(.032f,-.08f,.10f)).stay,
        "the estimated eye box never accepts a weapon substantially behind the head");
    Require(!HandsScopeLogic::Evaluate(config,Aimed(.20f,-.08f,-.02f)).stay,
        "the estimated eye box still rejects the temple");
    const auto lateral=HandsScopeLogic::Evaluate(config,Aimed(.122f,-.08f,-.04f));
    Require(!lateral.enter&&lateral.stay,"separate eye-box tolerances keep lateral jitter from toggling scope");
    Config invalid=config;invalid.facePenetrationToleranceMeters=.1f;
    Require(!HandsScopeLogic::ValidConfig(invalid),"large behind-face allowance is not accepted");
}

} // namespace

int main() {
    using T=HandsScopeLogic::Transition;
    Require(HandsScopeLogic::DecideTransition(true,false,false)==T::Exit,"late native scope must obey absent physical intent");
    Require(HandsScopeLogic::DecideTransition(true,false,true)==T::Adopt,"valid native optic becomes managed without pushing again");
    Require(HandsScopeLogic::DecideTransition(true,true,false)==T::Exit,"owned and adopted scopes use the same exit decision");
    Require(HandsScopeLogic::DecideTransition(false,false,true)==T::Enter,"ordinary view may enter on current intent");
    Require(HandsScopeLogic::DecideTransition(true,false,false,false)==T::None,"disabled VR and foreign players do not own native camera cleanup");
    {
        Config closeEye{};closeEye.sphericalProximity=true;closeEye.enterDistanceMeters=.30f;
        closeEye.enterVerticalMeters=.12f;
        Require(!HandsScopeLogic::Evaluate(closeEye,Aimed(.032f,-.21f,-.15f)).enter,
            "rifle raised from below must reach within twelve centimetres vertically of the eye");
        Require(HandsScopeLogic::Evaluate(closeEye,Aimed(.032f,-.12f,-.20f)).enter,
            "bringing optic to the eye still enters the smaller activation sphere");
        Require(!HandsScopeLogic::Evaluate(closeEye,Aimed(.032f,-.08f,-.33f)).enter,
            "scope stays off while the optic is still ahead of the face beyond the original 30 centimetres");
        Require(HandsScopeLogic::Evaluate(closeEye,Aimed(.032f,-.08f,-.27f)).enter,
            "normal forward approach enters before passing through the optic; depth range stays 30 centimetres");
        Config sphere{};sphere.sphericalProximity=true;sphere.enterDistanceMeters=.45f;sphere.exitDistanceMeters=.65f;
        sphere.enterDelayMs=sphere.exitDelayMs=0;
        Engine volume(sphere);
        Require(volume.Tick(Aimed(.032f,-.18f,-.35f),0),"sphere accepts a rifle held forward and below the eye without pushing it through the head");
        Require(volume.Tick(Aimed(.032f,-.18f,-.55f),1),"larger exit sphere keeps forward/back movement scoped");
        Require(!volume.Tick(Aimed(.032f,-.18f,-.8f),2),"lowering outside the outer sphere exits");
        sphere.enterDistanceMeters=.30f;sphere.exitDistanceMeters=.40f;volume.SetConfig(sphere);
        Require(volume.Tick(Aimed(.032f,-.08f,-.25f),3),"compact sphere accepts a forward optic");
        Require(volume.Tick(Aimed(.032f,-.08f,-.35f),4),"compact exit hysteresis tolerates fore/aft movement");
        Require(!volume.Tick(Aimed(.032f,-.32f,-.20f),5),"lowering optic 24cm below eye exits inside radial sphere");
        sphere.enterVerticalMeters=.14f;sphere.exitVerticalMeters=.18f;volume.SetConfig(sphere);
        Require(volume.Tick(Aimed(.032f,-.08f,-.25f),6),"revised vertical zone keeps ordinary eye-level entry");
        Require(volume.Tick(Aimed(.032f,-.08f,-.35f),7),"horizontal withdrawal tolerance stays unchanged");
        Require(!volume.Tick(Aimed(.032f,-.27f,-.20f),8),"nineteen centimetres below eye exits revised vertical zone");
    }
    TestBothEyesAndOffsets();
    TestTempleBackwardsAndOrientation();
    TestTrackingSpaceInvariance();
    TestDwellAndHysteresis();
    TestResetsAndClockWrap();
    TestInvalidInputsAndConfig();
    TestEstimatedOpticAtFace();
    if (failures) std::printf("scope logic tests: %d failure(s)\n", failures);
    else std::printf("scope logic tests: passed\n");
    return failures ? 1 : 0;
}
