#pragma once

#include <cmath>
#include <algorithm>
#include <limits>

namespace HandsMath {

struct Transform {
    float rotation[9];
    float position[3];
};

namespace Detail {

inline bool Finite(const float* values, int count) {
    if (!values) return false;
    for (int i = 0; i < count; ++i)
        if (!std::isfinite(values[i])) return false;
    return true;
}

inline double Determinant(const float* matrix) {
    return static_cast<double>(matrix[0]) * (matrix[4] * matrix[8] - matrix[5] * matrix[7])
         - static_cast<double>(matrix[1]) * (matrix[3] * matrix[8] - matrix[5] * matrix[6])
         + static_cast<double>(matrix[2]) * (matrix[3] * matrix[7] - matrix[4] * matrix[6]);
}

inline bool Orthonormal(const float* matrix, bool requireProperRotation) {
    if (!Finite(matrix, 9)) return false;
    // Runtime and game matrices are float values. Allow their small rounding
    // errors, but reject scaled, sheared or degenerate bases.
    constexpr double tolerance = 0.002;
    for (int row = 0; row < 3; ++row) {
        for (int other = row; other < 3; ++other) {
            double dot = 0;
            for (int axis = 0; axis < 3; ++axis)
                dot += static_cast<double>(matrix[row * 3 + axis]) * matrix[other * 3 + axis];
            if (std::fabs(dot - (row == other ? 1.0 : 0.0)) > tolerance) return false;
        }
    }
    const double determinant = Determinant(matrix);
    return std::fabs((requireProperRotation ? determinant : std::fabs(determinant)) - 1.0) <= tolerance;
}

inline bool ValidTransform(const Transform& transform, bool requireProperRotation) {
    return Finite(transform.position, 3) && Orthonormal(transform.rotation, requireProperRotation);
}

inline void Multiply(const double* left, const double* right, double* output) {
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            double value = 0;
            for (int axis = 0; axis < 3; ++axis)
                value += left[row * 3 + axis] * right[axis * 3 + column];
            output[row * 3 + column] = value;
        }
    }
}

inline void Transpose(const double* input, double* output) {
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 3; ++column)
            output[row * 3 + column] = input[column * 3 + row];
}

inline bool ToFloat(double value, float& output) {
    if (!std::isfinite(value) || std::fabs(value) > std::numeric_limits<float>::max()) return false;
    output = static_cast<float>(value);
    return true;
}

} // namespace Detail

struct ArmReach {
    float upperLength=0, lowerLength=0, distance=0, stretch=1;
    bool clamped=false;
};

// Extend only the otherwise unreachable part of a tracked arm target. Start
// from this frame's native local bone lengths, never a prior solved pose.
// The cap is deliberately modest; this changes the rendered arm, not the
// player collider, and cannot substitute for item/world collision checks.
inline bool ResolveArmReach(float upperLength, float lowerLength, float requestedDistance,
                            float maximumStretch, ArmReach& output, float bendCosine=1.f) {
    if (!std::isfinite(bendCosine)||bendCosine<0||bendCosine>1||
        !std::isfinite(upperLength) || !std::isfinite(lowerLength) ||
        !std::isfinite(requestedDistance) || !std::isfinite(maximumStretch) ||
        upperLength < 1 || lowerLength < 1 || upperLength > 200 || lowerLength > 200 ||
        requestedDistance < 0 || maximumStretch < 1 || maximumStretch > 1.25f) return false;
    const float originalMargin=.02f*(upperLength<lowerLength?upperLength:lowerLength);
    const float originalMaximum=bendCosine==1.f?upperLength+lowerLength-originalMargin:
        std::sqrt(upperLength*upperLength+lowerLength*lowerLength+2*upperLength*lowerLength*bendCosine);
    ArmReach result{};
    result.stretch=std::fmax(1.f,std::fmin(maximumStretch,requestedDistance/originalMaximum));
    result.upperLength=upperLength*result.stretch;
    result.lowerLength=lowerLength*result.stretch;
    const float margin=originalMargin*result.stretch;
    const float minimum=std::fabs(result.upperLength-result.lowerLength)+margin;
    const float maximum=originalMaximum*result.stretch;
    result.distance=std::fmax(minimum,std::fmin(maximum,requestedDistance));
    result.clamped=std::fabs(result.distance-requestedDistance)>1e-4f;
    output=result;
    return true;
}

// The first-person view can follow a larger real arm than the third-person
// model. Share the extra range between a small shoulder reach and the two
// arm segments. The reflected actor keeps the stock rig.
constexpr float FirstPersonArmStretch=1.22f;
constexpr float FirstPersonShoulderTravel=.12f;
constexpr float CrouchedShoulderTravel=.22f;
constexpr float CrouchedBendCosine=.8480481f; // 32 degrees of elbow flexion.
inline float ShoulderTravel(float distance,float nativeReach,bool crouched=false){
    return std::clamp((distance-nativeReach)*(crouched?1.f:.60f),0.f,
        nativeReach*(crouched?CrouchedShoulderTravel:FirstPersonShoulderTravel));
}
inline bool FirstPersonElbowPole(const float direction[3],int hand,float pole[3]){
    // Transport an outward/down elbow from the forward axis. Unlike
    // projection of a fixed point, this stays continuous through a reach
    // straight down or across the chest.
    const float base[3]{hand?-.56f:.56f,-.82849261f,0};
    const float denominator=1-direction[2];
    if(denominator<.015f)return false; // Directly behind the player.
    const float move=(base[0]*direction[0]+base[1]*direction[1])/denominator;
    for(unsigned a=0;a<3;++a)pole[a]=base[a]-move*(direction[a]-(a==2?1.f:0.f));
    return Detail::Finite(pole,3);
}

// Constrain a rigid two-hand hold. Applying one displacement to both
// wrists keeps the weapon anchored to the same point in both palms.
inline bool FitCoupledReach(const float shoulders[2][3], const float radii[2], float wrists[2][3]) {
    float centers[2][3]{}, shift[3]{}, separation[3]{};
    if(!Detail::Finite(radii,2)||radii[0]<=0||radii[1]<=0)return false;
    for(unsigned hand=0;hand<2;++hand){
        if(!Detail::Finite(shoulders[hand],3)||!Detail::Finite(wrists[hand],3))return false;
        for(unsigned axis=0;axis<3;++axis)centers[hand][axis]=shoulders[hand][axis]-wrists[hand][axis];
    }
    for(unsigned axis=0;axis<3;++axis)separation[axis]=centers[1][axis]-centers[0][axis];
    if(std::hypot(separation[0],separation[1],separation[2])>radii[0]+radii[1])return false;
    auto distance=[&](unsigned hand,float delta[3]){
        for(unsigned axis=0;axis<3;++axis)delta[axis]=shift[axis]-centers[hand][axis];
        return std::hypot(delta[0],delta[1],delta[2]);
    };
    // Project onto the two reachable volumes. The interpolation provides a
    // common point even when the volumes overlap only near tangency.
    for(unsigned iteration=0;iteration<12;++iteration){
        bool moved=false;
        for(unsigned hand=0;hand<2;++hand){
            float delta[3]{};
            const float length=distance(hand,delta);
            if(length<=radii[hand])continue;
            for(unsigned axis=0;axis<3;++axis)shift[axis]=centers[hand][axis]+delta[axis]*(radii[hand]/length);
            moved=true;
        }
        if(!moved)break;
    }
    float delta[3]{};
    if(distance(0,delta)>radii[0]+.01f||distance(1,delta)>radii[1]+.01f){
        const float fraction=radii[0]/(radii[0]+radii[1]);
        for(unsigned axis=0;axis<3;++axis)shift[axis]=centers[0][axis]+separation[axis]*fraction;
    }
    for(unsigned hand=0;hand<2;++hand)
        for(unsigned axis=0;axis<3;++axis)wrists[hand][axis]+=shift[axis];
    return true;
}

// Glacier's actor frame stores forward/up/right rows. Its coordinate change
// from Touch right/up/back is a reflection; do not convert wrist rotations by
// dropping that handedness change or by reusing an arbitrary animated grip.
inline bool TrackingToWorld(const float bodyBasis[9], const float neutralHeadRotation[9],
                            double output[9]) {
    if (!output || !Detail::Orthonormal(bodyBasis, false) ||
        !Detail::Orthonormal(neutralHeadRotation, true)) return false;
    double body[9]{}, headInverse[9]{}, result[9]{};
    for (int axis = 0; axis < 3; ++axis) {
        body[axis*3] = bodyBasis[6+axis];
        body[axis*3+1] = bodyBasis[3+axis];
        body[axis*3+2] = -bodyBasis[axis];
        for (int component = 0; component < 3; ++component)
            headInverse[axis*3+component] = neutralHeadRotation[component*3+axis];
    }
    Detail::Multiply(body, headInverse, result);
    for (int i = 0; i < 9; ++i) output[i] = result[i];
    return true;
}

// Both immutable PC hand rigs point their fingers along native +X. Their
// thumbs point -Y on the left and +Y on the right; both palms face +Z.
// Express those mirrored wrist axes in Touch right/up/back coordinates.
inline bool ControllerGripAxes(int hand, float output[9]) {
    if (!output || hand < 0 || hand > 1) return false;
    const float thumb = hand ? 1.0f : -1.0f;
    const float result[9] = {-thumb,0,0, 0,thumb,0, 0,0,-1};
    for (int i = 0; i < 9; ++i) output[i] = result[i];
    return true;
}

// Build an attachment-specific grip from the independently verified muzzle
// forward/up vectors in wrist-local coordinates. The muzzle then follows the
// physical Touch -Z ray while its up follows Touch +Y, including controller
// roll. This uses no current rendered wrist or calibration animation.
inline bool WristAxesForMuzzle(const float forward[3], const float up[3], float output[9]) {
    if (!output || !Detail::Finite(forward, 3) || !Detail::Finite(up, 3)) return false;
    double f[3]{}, u[3]{}, r[3]{};
    double fSquared = 0, uSquared = 0;
    for (int i = 0; i < 3; ++i) { f[i] = forward[i]; u[i] = up[i]; fSquared += f[i]*f[i]; }
    if (fSquared < 1e-12) return false;
    for (double& value : f) value /= std::sqrt(fSquared);
    double projection = 0;
    for (int i = 0; i < 3; ++i) projection += u[i]*f[i];
    for (int i = 0; i < 3; ++i) { u[i] -= projection*f[i]; uSquared += u[i]*u[i]; }
    if (uSquared < 1e-12) return false;
    for (double& value : u) value /= std::sqrt(uSquared);
    r[0] = u[1]*f[2]-u[2]*f[1];
    r[1] = u[2]*f[0]-u[0]*f[2];
    r[2] = u[0]*f[1]-u[1]*f[0];
    float result[9]{};
    for (int axis = 0; axis < 3; ++axis) {
        const int row = (2-axis)*3;
        if (!Detail::ToFloat(r[axis], result[row]) ||
            !Detail::ToFloat(u[axis], result[row+1]) ||
            !Detail::ToFloat(-f[axis], result[row+2])) return false;
    }
    if (!Detail::Orthonormal(result, true)) return false;
    for (int i = 0; i < 9; ++i) output[i] = result[i];
    return true;
}

inline bool ControllerAim(const float bodyBasis[9], const float neutralHeadRotation[9],
                          const Transform& currentController, float forward[3], float up[3]) {
    double mapping[9]{};
    if (!forward || !up || !Detail::ValidTransform(currentController, true) ||
        !TrackingToWorld(bodyBasis, neutralHeadRotation, mapping)) return false;
    float resultForward[3]{}, resultUp[3]{};
    for (int axis = 0; axis < 3; ++axis) {
        double f = 0, u = 0;
        for (int component = 0; component < 3; ++component) {
            f -= mapping[axis*3+component]*currentController.rotation[component*3+2];
            u += mapping[axis*3+component]*currentController.rotation[component*3+1];
        }
        if (!Detail::ToFloat(f, resultForward[axis]) || !Detail::ToFloat(u, resultUp[axis])) return false;
    }
    for (int i = 0; i < 3; ++i) { forward[i] = resultForward[i]; up[i] = resultUp[i]; }
    return true;
}

// Absolute head-relative position and absolute physical grip orientation. F12
// calibrates the head/body frame only: a gun's aim never depends on the pose of
// the controller or the animated wrist at the instant of calibration.
inline bool ApplyTrackedGrip(const float bodyBasis[9], const float neutralHeadRotation[9],
                             const float currentHeadPosition[3], const Transform& currentController,
                             const float wristAxesInController[9], const float characterHeadPosition[3],
                             float unitsPerMeter, float maximumDistanceMeters, Transform& output) {
    double mapping[9]{};
    if (!Detail::Finite(currentHeadPosition, 3) || !Detail::Finite(characterHeadPosition, 3) ||
        !Detail::ValidTransform(currentController, true) ||
        !Detail::Orthonormal(wristAxesInController, true) ||
        !std::isfinite(unitsPerMeter) || unitsPerMeter < .001f || unitsPerMeter > 100000 ||
        !std::isfinite(maximumDistanceMeters) || maximumDistanceMeters <= 0 || maximumDistanceMeters > 10 ||
        !TrackingToWorld(bodyBasis, neutralHeadRotation, mapping)) return false;
    double relative[3]{}, squared = 0;
    for (int axis = 0; axis < 3; ++axis) {
        relative[axis] = static_cast<double>(currentController.position[axis])-currentHeadPosition[axis];
        squared += relative[axis]*relative[axis];
    }
    const double distance = std::sqrt(squared);
    if (distance > maximumDistanceMeters)
        for (double& value : relative) value *= maximumDistanceMeters/distance;
    Transform result{};
    for (int axis = 0; axis < 3; ++axis) {
        double position = characterHeadPosition[axis];
        for (int component = 0; component < 3; ++component)
            position += mapping[axis*3+component]*relative[component]*unitsPerMeter;
        if (!Detail::ToFloat(position, result.position[axis])) return false;
    }
    for (int row = 0; row < 3; ++row) {
        double trackingAxis[3]{};
        for (int axis = 0; axis < 3; ++axis)
            for (int component = 0; component < 3; ++component)
                trackingAxis[axis] += currentController.rotation[axis*3+component]*wristAxesInController[row*3+component];
        for (int axis = 0; axis < 3; ++axis) {
            double value = 0;
            for (int component = 0; component < 3; ++component)
                value += mapping[axis*3+component]*trackingAxis[component];
            if (!Detail::ToFloat(value, result.rotation[row*3+axis])) return false;
        }
    }
    if (!Detail::ValidTransform(result, false) || std::fabs(Detail::Determinant(result.rotation)+1) > .002)
        return false;
    output = result;
    return true;
}

// Tracking rotations use ordinary row-major matrices acting on column vectors;
// their columns are tracking-space right/up/back axes. The game camera stores
// forward/up/right as three rows. The game wrist stores its local axes as rows
// in world coordinates, so each wrist row is rotated as a world vector.
//
// Apply a calibrated controller delta to this frame's untouched animation pose.
// Never feed last frame's modified wrist back as originalWrist: that accumulates
// movement. Calibrate neutralHeadRotation and neutralController in the same
// tracking space. cameraBasis must be the original camera before VR head motion.
// This is an animation-relative offset, not an absolute camera-anchored hand.
//
// Translation is radially limited in metres before conversion to game units.
// Accepted safety limits are 0.001..100000 units/metre and (0..10] metres.
// Invalid data returns false and leaves out unchanged, including when it aliases
// an input transform. Camera/wrist bases may have either handedness; tracking
// rotations must be proper rotations and never contain a reflection.
inline bool ApplyControllerDelta(const float cameraBasis[9], const float neutralHeadRotation[9],
                                 const Transform& neutralController, const Transform& currentController,
                                 const Transform& originalWrist, float unitsPerMeter,
                                 float maxDisplacementMeters, bool applyOrientation, Transform& out) {
    if (!std::isfinite(unitsPerMeter) || unitsPerMeter < 0.001f || unitsPerMeter > 100000.0f ||
        !std::isfinite(maxDisplacementMeters) || maxDisplacementMeters <= 0 || maxDisplacementMeters > 10.0f ||
        !Detail::Orthonormal(cameraBasis, false) || !Detail::Orthonormal(neutralHeadRotation, true) ||
        !Detail::ValidTransform(neutralController, true) || !Detail::ValidTransform(currentController, true) ||
        !Detail::ValidTransform(originalWrist, false)) return false;

    double cameraToWorld[9], headInverse[9], trackingToWorld[9];
    for (int axis = 0; axis < 3; ++axis) {
        cameraToWorld[axis * 3] = cameraBasis[6 + axis];
        cameraToWorld[axis * 3 + 1] = cameraBasis[3 + axis];
        cameraToWorld[axis * 3 + 2] = -cameraBasis[axis];
        for (int column = 0; column < 3; ++column)
            headInverse[axis * 3 + column] = neutralHeadRotation[column * 3 + axis];
    }
    // A = [camera right, camera up, -camera forward] * neutralHeadRotation^T.
    // A can be a reflection when the game's world coordinates are left-handed.
    // A * controllerDelta * A^T remains a proper rotation in either case.
    Detail::Multiply(cameraToWorld, headInverse, trackingToWorld);

    double delta[3];
    for (int axis = 0; axis < 3; ++axis)
        delta[axis] = static_cast<double>(currentController.position[axis]) - neutralController.position[axis];
    const double length = std::sqrt(delta[0] * delta[0] + delta[1] * delta[1] + delta[2] * delta[2]);
    if (length > maxDisplacementMeters) {
        const double factor = maxDisplacementMeters / length;
        for (double& value : delta) value *= factor;
    }

    Transform result = originalWrist;
    for (int axis = 0; axis < 3; ++axis) {
        double offset = 0;
        for (int component = 0; component < 3; ++component)
            offset += trackingToWorld[axis * 3 + component] * delta[component];
        if (!Detail::ToFloat(static_cast<double>(originalWrist.position[axis]) + offset * unitsPerMeter,
                             result.position[axis])) return false;
    }

    if (applyOrientation) {
        double currentRotation[9], neutralInverse[9], relativeRotation[9];
        double worldIntermediate[9], trackingInverse[9], worldRotation[9];
        for (int row = 0; row < 3; ++row) {
            for (int column = 0; column < 3; ++column) {
                currentRotation[row * 3 + column] = currentController.rotation[row * 3 + column];
                neutralInverse[row * 3 + column] = neutralController.rotation[column * 3 + row];
            }
        }
        Detail::Multiply(currentRotation, neutralInverse, relativeRotation);
        Detail::Multiply(trackingToWorld, relativeRotation, worldIntermediate);
        Detail::Transpose(trackingToWorld, trackingInverse);
        Detail::Multiply(worldIntermediate, trackingInverse, worldRotation);
        for (int row = 0; row < 3; ++row) {
            for (int axis = 0; axis < 3; ++axis) {
                double value = 0;
                for (int component = 0; component < 3; ++component)
                    value += worldRotation[axis * 3 + component] * originalWrist.rotation[row * 3 + component];
                if (!Detail::ToFloat(value, result.rotation[row * 3 + axis])) return false;
            }
        }
    }

    out = result;
    return true;
}

// Store wrist axes in the original camera's right/up/back coordinates once at
// calibration. Later animation poses cannot change the controller's grip axes.
inline bool CaptureCameraRelativeAxes(const float cameraBasis[9], const float wristAxes[9],
                                      float output[9]) {
    if (!Detail::Orthonormal(cameraBasis, false) ||
        !Detail::Orthonormal(wristAxes, false) || !output) return false;
    float result[9]{};
    for (int row = 0; row < 3; ++row) {
        for (int axis = 0; axis < 3; ++axis) {
            result[row*3] += wristAxes[row*3+axis]*cameraBasis[6+axis];
            result[row*3+1] += wristAxes[row*3+axis]*cameraBasis[3+axis];
            result[row*3+2] -= wristAxes[row*3+axis]*cameraBasis[axis];
        }
    }
    if (!Detail::Orthonormal(result, false)) return false;
    for (int i = 0; i < 9; ++i) output[i] = result[i];
    return true;
}

// Absolute physical hand placement relative to the tracked head and the native
// character's head. There is no per-frame animated wrist position in this path.
// The original camera basis follows native body/stick turns, while calibrated
// HMD rotation maps the Link tracking axes into that body's frame exactly once.
inline bool ApplyHeadRelativeController(const float cameraBasis[9],
                                        const float neutralHeadRotation[9],
                                        const float currentHeadPosition[3],
                                        const Transform& neutralController,
                                        const Transform& currentController,
                                        const float cameraRelativeWristAxes[9],
                                        const float characterHeadPosition[3],
                                        float unitsPerMeter, float maximumDistanceMeters,
                                        Transform& output) {
    if (!Detail::Finite(currentHeadPosition, 3) ||
        !Detail::Finite(characterHeadPosition, 3) ||
        !Detail::Orthonormal(cameraRelativeWristAxes, false) ||
        !Detail::Orthonormal(cameraBasis, false) ||
        !Detail::ValidTransform(neutralController, true)) return false;
    Transform reference{}, origin = neutralController;
    for (int axis = 0; axis < 3; ++axis) {
        reference.position[axis] = characterHeadPosition[axis];
        origin.position[axis] = currentHeadPosition[axis];
    }
    for (int row = 0; row < 3; ++row)
        for (int axis = 0; axis < 3; ++axis)
            reference.rotation[row*3+axis] =
                cameraRelativeWristAxes[row*3]*cameraBasis[6+axis] +
                cameraRelativeWristAxes[row*3+1]*cameraBasis[3+axis] -
                cameraRelativeWristAxes[row*3+2]*cameraBasis[axis];
    return ApplyControllerDelta(cameraBasis, neutralHeadRotation, origin,
        currentController, reference, unitsPerMeter, maximumDistanceMeters, true, output);
}

} // namespace HandsMath
