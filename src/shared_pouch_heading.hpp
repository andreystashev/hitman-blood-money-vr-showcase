#pragma once
#include "pocket_zones.hpp"
namespace PocketZones {
// Use the current controller mapping heading, including stick turns. A nearby
// hand must not freeze a world-space heading and leave the pouch at the side.
template<class Pose>Pose SharedFrame(Pose desired){
    const float length=std::hypot(desired.forward.x,desired.forward.z);
    desired.forward=std::isfinite(length)&&length>.01f?
        decltype(desired.forward){desired.forward.x/length,0,desired.forward.z/length}:decltype(desired.forward){0,0,1};
    desired.up={0,1,0};return desired;
}
}
