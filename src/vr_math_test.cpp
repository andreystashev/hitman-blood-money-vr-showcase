#include "vr_math.hpp"
#include "vr_ipc.hpp"
#include <cstdio>
#include <cstring>
#include <limits>

namespace {
int failures = 0;
constexpr float kTolerance = 2e-5f;
void Require(bool value, const char* message) {
    if (!value) { ++failures; std::printf("FAIL: %s\n", message); }
}
bool Close(float a, float b, float tolerance = kTolerance) {
    return std::isfinite(a) && std::isfinite(b) && std::fabs(a - b) <= tolerance;
}
void Ndc(const float* m, float x, float y, float z, float* output) {
    // Deliberately evaluate the complete homogeneous transform, rather than
    // repeating the projection builder's tangent equations.
    const float point[4] = {x, y, z, 1};
    float clip[4]{};
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row) clip[column] += point[row] * m[row * 4 + column];
    for (int i = 0; i < 3; ++i) output[i] = clip[i] / clip[3];
}
void TestProjection(const float fov[4]) {
    constexpr float nearZ = 0.2f, farZ = 1000.0f;
    float matrix[16] = {1.5f,0,0,0, 0,2,0,0, 0,0,farZ/(farZ-nearZ),1, 0,0,-farZ*nearZ/(farZ-nearZ),0};
    float original[16]; std::memcpy(original, matrix, sizeof(matrix));
    ApplyEyeFov(matrix, fov);
    for (int i = 0; i < 16; ++i) {
        if (i == 0 || i == 5 || i == 8 || i == 9) continue;
        Require(std::memcmp(matrix + i, original + i, sizeof(float)) == 0, "projection changes only XY scale/offset; depth stays bit-identical");
    }
    // Frustum edges at several depths must map to the viewport boundaries.
    for (float depth : {nearZ, 1.0f, 3.75f, farZ}) {
        float projected[3];
        Ndc(matrix, -fov[0] * depth, 0, depth, projected);
        Require(Close(projected[0], -1), "left edge maps to NDC -1");
        Ndc(matrix, fov[1] * depth, 0, depth, projected);
        Require(Close(projected[0], 1), "right edge maps to NDC +1");
        Ndc(matrix, 0, fov[2] * depth, depth, projected);
        Require(Close(projected[1], 1), "upper edge maps to NDC +1");
        Ndc(matrix, 0, -fov[3] * depth, depth, projected);
        Require(Close(projected[1], -1), "lower edge maps to NDC -1");
    }
    float projected[3];
    Ndc(matrix, 0, 0, nearZ, projected);
    Require(Close(projected[2], 0), "D3D near depth remains 0");
    Ndc(matrix, 0, 0, farZ, projected);
    Require(Close(projected[2], 1), "D3D far depth remains 1");
    float extracted[4]{};
    Require(ProjectionFov(matrix, extracted), "projection tangent extraction succeeds");
    for (int i = 0; i < 4; ++i) Require(Close(extracted[i], fov[i]), "projection extraction reverses asymmetric FOV application");
}
float PlaneValue(const float* plane, const float point[3]) {
    return plane[0]*point[0] + plane[1]*point[1] + plane[2]*point[2] + plane[3];
}
void TestClipPlanes() {
    constexpr float fov[4] = {0.7f, 1.2f, 0.95f, 0.6f};
    float planes[8 * 4], original[8 * 4];
    for (int i = 0; i < 8 * 4; ++i) planes[i] = original[i] = 0.125f * (i + 1);
    ApplyClipFov(planes, fov);
    for (int i = 0; i < 8 * 4; ++i)
        if (i < 8 || i >= 24) Require(planes[i] == original[i], "depth and optional portal planes remain intact");
    const float center[3] = {0, 0, 3.75f};
    const float boundary[4][3] = {{fov[1]*center[2],0,center[2]}, {-fov[0]*center[2],0,center[2]},
                                  {0,fov[2]*center[2],center[2]}, {0,-fov[3]*center[2],center[2]}};
    const int axis[4] = {0,0,1,1};
    const float outward[4] = {1,-1,1,-1};
    for (int side = 0; side < 4; ++side) {
        const float* plane = planes + (side + 2) * 4;
        const float norm = std::sqrt(plane[0]*plane[0]+plane[1]*plane[1]+plane[2]*plane[2]);
        Require(Close(norm, 1), "clip plane normal is unit length");
        Require(Close(PlaneValue(plane, boundary[side]), 0), "each tangent boundary lies on its clip plane");
        Require(PlaneValue(plane, center) < 0, "frustum center lies on negative side of every outward plane");
        float inside[3], outside[3];
        std::memcpy(inside, boundary[side], sizeof(inside)); std::memcpy(outside, boundary[side], sizeof(outside));
        inside[axis[side]] -= outward[side] * 0.01f;
        outside[axis[side]] += outward[side] * 0.01f;
        Require(PlaneValue(plane, inside) < -0.001f, "point just inside tangent has negative distance");
        Require(PlaneValue(plane, outside) > 0.001f, "point just outside tangent has positive distance");
    }
}
void QuaternionMatrix(const float q[4], float r[3][3]) {
    const float x=q[0], y=q[1], z=q[2], w=q[3];
    r[0][0]=1-2*(y*y+z*z); r[0][1]=2*(x*y-z*w); r[0][2]=2*(x*z+y*w);
    r[1][0]=2*(x*y+z*w); r[1][1]=1-2*(x*x+z*z); r[1][2]=2*(y*z-x*w);
    r[2][0]=2*(x*z-y*w); r[2][1]=2*(y*z+x*w); r[2][2]=1-2*(x*x+y*y);
}
void TestQuaternion(float x, float y, float z, float degrees) {
    const float axisLength=std::sqrt(x*x+y*y+z*z);
    const float half=degrees*3.14159265358979323846f/360.0f;
    const float expected[4] = {x/axisLength*std::sin(half), y/axisLength*std::sin(half),
                               z/axisLength*std::sin(half), std::cos(half)};
    float r[3][3], result[4]{}, reconstructed[3][3];
    QuaternionMatrix(expected, r);
    RotationQuaternion(r, result);
    float norm=0,dot=0;
    for (int i=0;i<4;++i) { Require(std::isfinite(result[i]), "extracted quaternion is finite"); norm+=result[i]*result[i]; dot+=result[i]*expected[i]; }
    Require(Close(norm, 1), "extracted quaternion is unit length");
    Require(Close(std::fabs(dot), 1), "quaternion matches known rotation allowing q/-q equivalence");
    QuaternionMatrix(result, reconstructed);
    for (int i=0;i<3;++i) for (int j=0;j<3;++j)
        Require(Close(reconstructed[i][j], r[i][j]), "quaternion reconstructs rotation with correct handedness/signs");
}
void TestInvalidFov() {
    float fov[4] = {1,1,1,1};
    Require(ValidFov(fov), "symmetric tangent range accepted");
    for (int i=0;i<4;++i) {
        for (float bad : {-1.0f,0.0f,0.049f,5.001f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
            fov[i]=bad; Require(!ValidFov(fov), "invalid FOV tangent rejected");
        }
        fov[i]=1;
    }
    float matrix[16]{}; matrix[0]=matrix[5]=1;
    for (int entry : {0,5,8,9}) {
        const float old=matrix[entry];
        matrix[entry]=std::numeric_limits<float>::quiet_NaN();
        Require(!ProjectionFov(matrix,fov), "nonfinite projection scale/offset rejected");
        matrix[entry]=old;
    }
    matrix[0]=0; Require(!ProjectionFov(matrix,fov), "zero horizontal projection scale rejected");
    matrix[0]=-1; Require(!ProjectionFov(matrix,fov), "negative horizontal projection scale rejected");
    matrix[0]=1; matrix[5]=-1; Require(!ProjectionFov(matrix,fov), "negative vertical projection scale rejected");
}
void TestReticle() {
    const float fov[4]={0.7f,1.1f,1.2f,0.8f};
    const float angle=0.37f,c=std::cos(angle),s=std::sin(angle);
    // A translated, rotated Glacier camera, not aligned with the world axes.
    const float basis[9]={s,0,c, 0,1,0, c,0,-s};
    const float head[3]={130,-20,47};
    float projection[16]={1,0,0,0, 0,1,0,0, 0,0,1,1, 0,0,-0.1f,0};
    ApplyEyeFov(projection,fov);
    for(float eyeOffset:{-3.15f,3.15f}) {
        float eye[3];for(int i=0;i<3;++i)eye[i]=head[i]+eyeOffset*basis[6+i];
        const OverlayProjection overlay(basis,eye,fov);
        // Independent world-to-view transform composed with the actual render projection.
        float view[16]{};view[15]=1;
        for(int row=0;row<3;++row) {
            view[row*4]=basis[6+row];view[row*4+1]=basis[3+row];view[row*4+2]=basis[row];
            view[12]-=eye[row]*basis[6+row];view[13]-=eye[row]*basis[3+row];view[14]-=eye[row]*basis[row];
        }
        float combined[16]{};
        for(int row=0;row<4;++row)for(int column=0;column<4;++column)for(int k=0;k<4;++k)
            combined[row*4+column]+=view[row*4+k]*projection[k*4+column];
        for(float distance:{20.0f,100.0f,10000.0f}) {
            float world[3];for(int i=0;i<3;++i)world[i]=head[i]+distance*basis[i]+distance*0.12f*basis[6+i]+distance*0.15f*basis[3+i];
            float result[3];Require(ProjectWorldTarget(basis,eye,fov,world,result),"world aim target projection succeeds");
            const float point[4]={world[0],world[1],world[2],1};float clip[4]{};
            for(int column=0;column<4;++column)for(int row=0;row<4;++row)clip[column]+=point[row]*combined[row*4+column];
            Require(Close(result[0],0.5f*(1+clip[0]/clip[3])),"reticle X matches independent world-view-projection including IPD");
            Require(Close(result[1],0.5f*(1-clip[1]/clip[3])),"reticle Y matches independent world-view-projection and top-left UI origin");
            float wrist[3]{};
            Require(overlay.Project(world,wrist)&&Close(result[0],wrist[0])&&Close(result[1],wrist[1]),
                "prepared overlay projection matches the asymmetric projection of each eye");
        }
    }
    float target[3],result[3];
    for(int i=0;i<3;++i)target[i]=head[i]-10*basis[i];
    Require(ProjectWorldTarget(basis,head,fov,target,result)&&result[0]<-100,"target behind head hides reticle");
    Require(!OverlayProjection(basis,head,fov).Project(target,result),"prepared overlay skips vertices behind the eye");
    for(int i=0;i<3;++i)target[i]=head[i]+10*basis[i]+100*basis[6+i];
    Require(ProjectWorldTarget(basis,head,fov,target,result)&&result[0]<-100,"target outside eye FOV hides reticle");
    target[0]=std::numeric_limits<float>::quiet_NaN();
    Require(!ProjectWorldTarget(basis,head,fov,target,result),"invalid aim target is rejected");
}
void TestIpcLayout() {
    using namespace VRIPC;
    static_assert(sizeof(EyeMetadata)==80, "EyeMetadata size must match across architectures");
    static_assert(offsetof(EyeMetadata,frameId)==16 && offsetof(EyeMetadata,sensorTime)==24, "metadata clocks ABI");
    static_assert(offsetof(EyeMetadata,headOrientation)==32 && offsetof(EyeMetadata,headPosition)==48, "metadata pose ABI");
    static_assert(offsetof(EyeMetadata,fov)==60 && offsetof(EyeMetadata,poseValid)==76, "metadata FOV ABI");
    static_assert(offsetof(EyeFrame,metadata)==16 && offsetof(EyeFrame,pixels)==96, "frame payload ABI");
    static_assert(sizeof(EyeFrame)==67108992, "frame size includes fixed alignment padding");
    static_assert(offsetof(SharedFrames,eyeOffset)==48 && offsetof(SharedFrames,eyeFov)==72, "host eye geometry ABI");
    static_assert(offsetof(SharedFrames,recommendedWidth)==104 && offsetof(SharedFrames,panelWidthMm)==120 && offsetof(SharedFrames,panelDistanceMm)==124, "header dimensions ABI");
    static_assert(offsetof(SharedFrames,eyes)==128 && sizeof(SharedFrames)==134218112, "shared-memory mapping ABI");
    std::printf("IPC ABI (%zu-bit): EyeMetadata=%zu frameId@%zu sensorTime@%zu orientation@%zu position@%zu fov@%zu poseValid@%zu; EyeFrame=%zu metadata@%zu pixels@%zu; SharedFrames=%zu eyeOffset@%zu eyeFov@%zu eyes@%zu\n",
                sizeof(void*)*8, sizeof(EyeMetadata), offsetof(EyeMetadata,frameId), offsetof(EyeMetadata,sensorTime),
                offsetof(EyeMetadata,headOrientation), offsetof(EyeMetadata,headPosition), offsetof(EyeMetadata,fov), offsetof(EyeMetadata,poseValid),
                sizeof(EyeFrame), offsetof(EyeFrame,metadata), offsetof(EyeFrame,pixels), sizeof(SharedFrames),
                offsetof(SharedFrames,eyeOffset), offsetof(SharedFrames,eyeFov), offsetof(SharedFrames,eyes));
}
} // namespace

int main() {
    TestIpcLayout();
    const float fovs[][4] = {{1,1,1,1}, {0.65f,1.15f,1.2f,0.7f}, {1.3f,0.6f,0.55f,1.4f}, {0.05f,5,5,0.05f}};
    for (const auto& fov : fovs) TestProjection(fov);
    TestClipPlanes(); TestInvalidFov(); TestReticle();
    TestQuaternion(0,1,0,0);     // Identity.
    TestQuaternion(0,1,0,180);   // Trace-negative Y branch.
    TestQuaternion(0,0,1,90);    // Positive roll and sign convention.
    TestQuaternion(0,0,1,-90);
    TestQuaternion(0,0,1,180);   // Trace-negative Z branch.
    TestQuaternion(1,0,0,180);   // Trace-negative X branch.
    TestQuaternion(0.2f,0.5f,0.8f,137);
    for (float angle : {179.9f,180.1f,-179.9f,-180.1f}) TestQuaternion(0,1,0,angle);
    std::printf("VR projection, reticle, clipping, quaternion and IPC tests: %s (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
