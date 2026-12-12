#include "reload_pose.hpp"

#include <cmath>
#include <limits>

namespace ReloadPose {
namespace {
bool Finite(const float* values, unsigned count) {
    for (unsigned i=0;i<count;++i) if (!std::isfinite(values[i])) return false;
    return true;
}
double Determinant(const float* m) {
    return double(m[0])*(double(m[4])*m[8]-double(m[5])*m[7])
        - double(m[1])*(double(m[3])*m[8]-double(m[5])*m[6])
        + double(m[2])*(double(m[3])*m[7]-double(m[4])*m[6]);
}
bool Rotation(const float* m, bool proper) {
    if (!Finite(m,9)) return false;
    constexpr double tolerance=.002;
    for (unsigned row=0;row<3;++row) for (unsigned other=row;other<3;++other) {
        double dot=0;
        for (unsigned axis=0;axis<3;++axis) dot+=double(m[row*3+axis])*m[other*3+axis];
        if (std::fabs(dot-(row==other?1.0:0.0))>tolerance) return false;
    }
    const double determinant=Determinant(m);
    return std::fabs((proper?determinant:std::fabs(determinant))-1)<=tolerance;
}
bool ToFloat(double value, float& output) {
    if (!std::isfinite(value)||std::fabs(value)>std::numeric_limits<float>::max()) return false;
    output=static_cast<float>(value); return true;
}
bool Normalize(double* v) {
    const double length=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
    if (!std::isfinite(length)||length<1e-12) return false;
    for (unsigned axis=0;axis<3;++axis) v[axis]/=length;
    return true;
}
bool Store(const double* v, ReloadLogic::Vec3& output) {
    return ToFloat(v[0],output.x)&&ToFloat(v[1],output.y)&&ToFloat(v[2],output.z);
}
} // namespace

bool Map(const Input& in, ReloadLogic::Pose& output) {
    if (!Rotation(in.bodyBasis,false)||!Rotation(in.neutralHeadRotation,true)||
        !Rotation(in.controllerRotation,true)||!Finite(in.headWorld,3)||
        !Finite(in.currentHeadPosition,3)||!Finite(in.controllerPosition,3)||
        !std::isfinite(in.unitsPerMeter)||in.unitsPerMeter<.001f||in.unitsPerMeter>100000||
        !std::isfinite(in.maxReachMeters)||in.maxReachMeters<=0||in.maxReachMeters>10||
        !std::isfinite(in.headOffsetUp)||!std::isfinite(in.headOffsetForward)||in.magazineAxis>2)
        return false;

    // Body columns right/up/back times the inverse calibrated head rotation.
    double mapping[9]{};
    for (unsigned axis=0;axis<3;++axis) for (unsigned column=0;column<3;++column) {
        mapping[axis*3+column]=
            double(in.bodyBasis[6+axis])*in.neutralHeadRotation[column*3]
            +double(in.bodyBasis[3+axis])*in.neutralHeadRotation[column*3+1]
            -double(in.bodyBasis[axis])*in.neutralHeadRotation[column*3+2];
    }
    double relative[3]{},distanceSquared=0;
    for (unsigned axis=0;axis<3;++axis) {
        relative[axis]=double(in.controllerPosition[axis])-in.currentHeadPosition[axis];
        distanceSquared+=relative[axis]*relative[axis];
    }
    const double distance=std::sqrt(distanceSquared);
    if (distance>in.maxReachMeters)
        for (double& value:relative) value*=in.maxReachMeters/distance;

    double position[3]{},forward[3]{},up[3]{};
    const unsigned upColumn=in.magazineAxis==1?2:1;
    const double upSign=in.magazineAxis==1?-1:1;
    for (unsigned axis=0;axis<3;++axis) {
        position[axis]=double(in.headWorld[axis])/in.unitsPerMeter+
            double(in.headOffsetUp)*in.bodyBasis[3+axis]+
            double(in.headOffsetForward)*in.bodyBasis[axis];
        for (unsigned component=0;component<3;++component) {
            position[axis]+=mapping[axis*3+component]*relative[component];
            forward[axis]+=mapping[axis*3+component]*in.controllerRotation[component*3+in.magazineAxis];
            up[axis]+=mapping[axis*3+component]*in.controllerRotation[component*3+upColumn]*upSign;
        }
    }
    if (!Normalize(forward)) return false;
    double dot=0;
    for (unsigned axis=0;axis<3;++axis) dot+=forward[axis]*up[axis];
    for (unsigned axis=0;axis<3;++axis) up[axis]-=dot*forward[axis];
    if (!Normalize(up)) return false;
    ReloadLogic::Pose result{};
    if (!Store(position,result.position)||!Store(forward,result.forward)||!Store(up,result.up)) return false;
    output=result;return true;
}
} // namespace ReloadPose
