#pragma once
#include <cstring>
namespace PickupOutline {
struct View {float basis[9]{},position[3]{},fov[4]{};};
// GPU draws happen after UpdateCameras has returned. Only consume the frozen
// scene view; never freeze a new camera frame from a geometry draw callback.
template<class Scene> bool CopySceneView(const Scene& scene,View& output){
    if(!scene.frozen||!scene.stereo||scene.debug||!scene.rootUsed||!scene.projectionUsed)return false;
    std::memcpy(output.basis,scene.renderBasis,sizeof(output.basis));
    std::memcpy(output.position,scene.renderPosition,sizeof(output.position));
    std::memcpy(output.fov,scene.fov,sizeof(output.fov));return true;
}
}
