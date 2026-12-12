#pragma once

#include "hands_math.hpp"

#include <cmath>
#include <cstdint>
#include <limits>

// Pure tracking-space scope gesture. Rotations are row-major device-to-tracking
// matrices: columns are right/up/back, positions are metres, forward is -Z.
// No game memory, Windows, input dispatch, or tracking-runtime ownership.
namespace HandsScopeLogic {

// Every firearm optic, including a native restoration, follows this same
// intent decision. A rendered native scope is never exempt from physical
// exit/reload/tracking gates merely because VR did not push that stack entry.
enum class Transition {None,Enter,Adopt,Exit};
inline Transition DecideTransition(bool optical,bool owned,bool wanted,bool managed=true){
    if(!owned&&!managed)return Transition::None;
    if(optical&&!wanted)return Transition::Exit;
    if(optical&&!owned&&wanted)return Transition::Adopt;
    if(!optical&&!owned&&wanted)return Transition::Enter;
    return Transition::None;
}

struct Pose {
    float rotation[9] = {1,0,0, 0,1,0, 0,0,1};
    float position[3]{};
    bool valid = false;
};

struct Config {
    bool sphericalProximity=false;
    float enterVerticalMeters=.16f,exitVerticalMeters=.22f;
    float enterDistanceMeters = .32f;
    float exitDistanceMeters = .45f;
    float enterAngleDegrees = 20.0f;
    float exitAngleDegrees = 30.0f;
    float eyeOffsetMeters = .032f;
    float eyeReliefMeters = .06f;
    float opticOffsetUpMeters = .08f;
    float opticOffsetForwardMeters = .02f;
    // The optic point is estimated across weapon models. A small eye box
    // allows raising it to the face without requiring a perfect optical cone.
    float enterLateralToleranceMeters = .08f;
    float exitLateralToleranceMeters = .11f;
    float facePenetrationToleranceMeters = .03f;
    std::uint32_t enterDelayMs = 120;
    std::uint32_t exitDelayMs = 180;
};

struct Sample {
    Pose head{};
    Pose controller{};
    std::uintptr_t weapon = 0;
    // Adapter supplies gameplay, supported-scope, and tracking freshness gates.
    bool allowed = false;
};

struct EyeMetrics {
    // Distance from estimated optic to eye + head-forward * eye relief.
    float distanceMeters = std::numeric_limits<float>::infinity();
    float eyeDistanceMeters = std::numeric_limits<float>::infinity();
    // Eye-to-optic projection and perpendicular distance along the optic axis.
    float axialMeters = 0;
    float lateralMeters = std::numeric_limits<float>::infinity();
    float faceAxialMeters = 0;
    bool enter = false;
    bool stay = false;
};

struct Evaluation {
    bool valid = false;
    bool enter = false;
    bool stay = false;
    // 0 = left, 1 = right. Summary metrics describe the nearest relief target.
    int closestEye = -1;
    float distanceMeters = std::numeric_limits<float>::infinity();
    float axialMeters = 0;
    float lateralMeters = std::numeric_limits<float>::infinity();
    float angleDegrees = std::numeric_limits<float>::infinity();
    EyeMetrics eyes[2]{};
};

inline bool ValidConfig(const Config& config) {
    const float values[] = {config.enterDistanceMeters, config.exitDistanceMeters,
        config.enterAngleDegrees, config.exitAngleDegrees, config.eyeOffsetMeters,
        config.eyeReliefMeters, config.opticOffsetUpMeters, config.opticOffsetForwardMeters,
        config.enterLateralToleranceMeters,config.exitLateralToleranceMeters,config.facePenetrationToleranceMeters};
    if (!HandsMath::Detail::Finite(values, 11)) return false;
    return std::isfinite(config.enterVerticalMeters)&&std::isfinite(config.exitVerticalMeters)&&
        config.enterVerticalMeters>0&&config.exitVerticalMeters>=config.enterVerticalMeters&&config.exitVerticalMeters<=1&&
        config.enterDistanceMeters >= .001f &&
        config.exitDistanceMeters >= config.enterDistanceMeters && config.exitDistanceMeters <= 2 &&
        config.enterAngleDegrees > 0 && config.exitAngleDegrees >= config.enterAngleDegrees &&
        config.exitAngleDegrees <= 85 && config.eyeOffsetMeters >= 0 && config.eyeOffsetMeters <= .1f &&
        config.eyeReliefMeters >= 0 && config.eyeReliefMeters <= 1 &&
        std::fabs(config.opticOffsetUpMeters) <= 1 && std::fabs(config.opticOffsetForwardMeters) <= 1 &&
        config.enterLateralToleranceMeters>=0&&config.exitLateralToleranceMeters>=config.enterLateralToleranceMeters&&
        config.exitLateralToleranceMeters<=.25f&&config.facePenetrationToleranceMeters>=0&&
        config.facePenetrationToleranceMeters<=.05f&&
        config.enterDelayMs <= 60000 && config.exitDelayMs <= 60000;
}

namespace Detail {

inline bool ValidPose(const Pose& pose) {
    return pose.valid && HandsMath::Detail::Finite(pose.position, 3) &&
        HandsMath::Detail::Orthonormal(pose.rotation, true);
}

inline bool Matches(const EyeMetrics& eye, double angle, double maximumDistance,
                    double maximumAngle,double lateralTolerance,double penetrationTolerance) {
    constexpr double radiansPerDegree = 0.017453292519943295;
    // Keep the optical-axis and head-angle checks, with a bounded eye box at
    // close range. The estimated point may pass a few centimetres through the
    // face before the user can stop; it must never activate behind the head.
    const double cone=(eye.axialMeters>0?eye.axialMeters:0)*std::tan(maximumAngle*radiansPerDegree);
    return eye.faceAxialMeters > -penetrationTolerance && eye.axialMeters > -penetrationTolerance &&
        eye.distanceMeters <= maximumDistance + 1e-6 && angle <= maximumAngle + 1e-4 &&
        eye.lateralMeters <= (cone>lateralTolerance?cone:lateralTolerance) + 1e-6;
}

} // namespace Detail

inline Evaluation Evaluate(const Config& config, const Sample& sample) {
    Evaluation result{};
    if (!ValidConfig(config) || !sample.allowed || !sample.weapon ||
        !Detail::ValidPose(sample.head) || !Detail::ValidPose(sample.controller)) return result;

    double headForward[3]{}, controllerForward[3]{}, optic[3]{};
    double forwardDot = 0, headLengthSquared = 0, controllerLengthSquared = 0;
    for (int axis = 0; axis < 3; ++axis) {
        headForward[axis] = -sample.head.rotation[axis * 3 + 2];
        controllerForward[axis] = -sample.controller.rotation[axis * 3 + 2];
        forwardDot += headForward[axis] * controllerForward[axis];
        headLengthSquared += headForward[axis] * headForward[axis];
        controllerLengthSquared += controllerForward[axis] * controllerForward[axis];
        optic[axis] = sample.controller.position[axis] +
            static_cast<double>(sample.controller.rotation[axis * 3 + 1]) * config.opticOffsetUpMeters +
            controllerForward[axis] * config.opticOffsetForwardMeters;
    }
    const double headLength = std::sqrt(headLengthSquared);
    const double controllerLength = std::sqrt(controllerLengthSquared);
    double cosine = forwardDot / (headLength * controllerLength);
    if (cosine > 1) cosine = 1;
    if (cosine < -1) cosine = -1;
    constexpr double degreesPerRadian = 57.29577951308232;
    const double angle = std::acos(cosine) * degreesPerRadian;
    result.angleDegrees = static_cast<float>(angle);
    for (int axis = 0; axis < 3; ++axis) {
        headForward[axis] /= headLength;
        controllerForward[axis] /= controllerLength;
    }

    for (int side = 0; side < 2; ++side) {
        double eyeToOptic[3]{};
        double targetSquared = 0, eyeSquared = 0, axial = 0, faceAxial = 0,vertical=0;
        const double sign = side ? 1 : -1;
        for (int axis = 0; axis < 3; ++axis) {
            const double eye = sample.head.position[axis] +
                sign * config.eyeOffsetMeters * sample.head.rotation[axis * 3];
            eyeToOptic[axis] = optic[axis] - eye;
            const double toTarget = eyeToOptic[axis] - headForward[axis] * config.eyeReliefMeters;
            targetSquared += toTarget * toTarget;
            eyeSquared += eyeToOptic[axis] * eyeToOptic[axis];
            axial += eyeToOptic[axis] * controllerForward[axis];
            faceAxial += eyeToOptic[axis] * headForward[axis];
            vertical += eyeToOptic[axis] * sample.head.rotation[axis*3+1];
        }
        double lateralSquared = 0;
        for (int axis = 0; axis < 3; ++axis) {
            const double perpendicular = eyeToOptic[axis] - controllerForward[axis] * axial;
            lateralSquared += perpendicular * perpendicular;
        }
        EyeMetrics& eye = result.eyes[side];
        if (!HandsMath::Detail::ToFloat(std::sqrt(targetSquared), eye.distanceMeters) ||
            !HandsMath::Detail::ToFloat(std::sqrt(eyeSquared), eye.eyeDistanceMeters) ||
            !HandsMath::Detail::ToFloat(axial, eye.axialMeters) ||
            !HandsMath::Detail::ToFloat(faceAxial, eye.faceAxialMeters) ||
            !HandsMath::Detail::ToFloat(std::sqrt(lateralSquared), eye.lateralMeters)) return Evaluation{};
        eye.enter = Detail::Matches(eye, angle, config.enterDistanceMeters, config.enterAngleDegrees,
            config.enterLateralToleranceMeters,config.facePenetrationToleranceMeters);
        eye.stay = Detail::Matches(eye, angle, config.exitDistanceMeters, config.exitAngleDegrees,
            config.exitLateralToleranceMeters,config.facePenetrationToleranceMeters);
        if(config.sphericalProximity){
            // A volume around either eye, independent of the estimated optic's
            // narrow cone. The larger exit sphere prevents forward/back jitter.
            eye.enter=eye.eyeDistanceMeters<=config.enterDistanceMeters&&std::fabs(vertical)<=config.enterVerticalMeters&&angle<=config.enterAngleDegrees&&eye.faceAxialMeters>-.08f;
            eye.stay=eye.eyeDistanceMeters<=config.exitDistanceMeters&&std::fabs(vertical)<=config.exitVerticalMeters&&angle<=config.exitAngleDegrees&&eye.faceAxialMeters>-.10f;
        }
        result.enter = result.enter || eye.enter;
        result.stay = result.stay || eye.stay;
        if (result.closestEye < 0 || eye.distanceMeters < result.distanceMeters) {
            result.closestEye = side;
            result.distanceMeters = eye.distanceMeters;
            result.axialMeters = eye.axialMeters;
            result.lateralMeters = eye.lateralMeters;
        }
    }
    result.valid = true;
    return result;
}

class Engine {
public:
    explicit Engine(const Config& config = Config{}) : config_(config) {}

    bool Tick(const Sample& sample, std::uint32_t nowMs) {
        const Evaluation evaluation = Evaluate(config_, sample);
        if (!evaluation.valid) {
            Reset();
            return false;
        }
        if (weapon_ != sample.weapon) Reset();
        weapon_ = sample.weapon;
        evaluation_ = evaluation;
        const bool candidate = desired_ ? !evaluation.stay : evaluation.enter;
        if (!candidate) {
            pending_ = false;
            return desired_;
        }
        if (!pending_) {
            pending_ = true;
            pendingSince_ = nowMs;
        }
        // GetTickCount/DWORD wraps every 49 days. Unsigned subtraction keeps
        // short dwell intervals correct across that wrap without a sentinel.
        const std::uint32_t delay = desired_ ? config_.exitDelayMs : config_.enterDelayMs;
        if (static_cast<std::uint32_t>(nowMs - pendingSince_) >= delay) {
            desired_ = !desired_;
            pending_ = false;
        }
        return desired_;
    }

    void Reset() {
        desired_ = false;
        pending_ = false;
        pendingSince_ = 0;
        weapon_ = 0;
        evaluation_ = Evaluation{};
    }

    void SetConfig(const Config& config) {
        config_ = config;
        Reset();
    }

    bool Desired() const { return desired_; }
    const Evaluation& LastEvaluation() const { return evaluation_; }

private:
    Config config_{};
    Evaluation evaluation_{};
    std::uintptr_t weapon_ = 0;
    std::uint32_t pendingSince_ = 0;
    bool desired_ = false;
    bool pending_ = false;
};

} // namespace HandsScopeLogic
