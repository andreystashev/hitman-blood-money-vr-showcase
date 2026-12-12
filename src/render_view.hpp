#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

// One final world-space view for culling, geometry and overlays until Present.
// Head pose alone is insufficient: the body anchor can change between passes.
namespace RenderView {
// CopyCameraSpace reads camera+2C: bit26 is its main perspective view and
// bit0 is orthographic. The same camera/root may also serve auxiliary passes.
inline bool PerspectivePlayerCamera(std::uint32_t flags){return (flags&0x04000000u)&&!(flags&1u);}
// CameraSpace objects are temporary and can be reused by another camera even
// outside the render scope. Remember only copies whose root was eligible for
// the tracked view; every other copy must invalidate an earlier association.
// Keep capacity across frames, without the old 32-space cutoff that left later
// main-camera passes with a tracked root and their original native projection.
class SpaceSources {
    struct Entry {std::uintptr_t space,camera;};
    std::vector<Entry> entries;
    unsigned generation=0;
    bool initialized=false;
    void Begin(unsigned current) {
        if(!initialized||generation!=current){entries.clear();generation=current;initialized=true;}
    }
public:
    bool Forget(std::uintptr_t space,unsigned current) {
        Begin(current);
        for(auto& entry:entries)if(entry.space==space){entry=entries.back();entries.pop_back();return true;}
        return false;
    }
    void Remember(std::uintptr_t space,std::uintptr_t camera,unsigned current) {
        Forget(space,current);
        if(space&&camera)entries.push_back({space,camera});
    }
    std::uintptr_t Camera(std::uintptr_t space,unsigned current) const {
        if(!initialized||generation!=current)return 0;
        for(const auto& entry:entries)if(entry.space==space)return entry.camera;
        return 0;
    }
    std::size_t Size() const {return entries.size();}
};
struct Frame {
    std::uintptr_t camera=0,root=0;
    bool valid=false;
    float basis[9]{},position[3]{};
    bool Read(std::uintptr_t source,std::uintptr_t geometry,float outBasis[9],float outPosition[3]) const {
        if(!valid||source!=camera||geometry!=root)return false;
        std::memcpy(outBasis,basis,sizeof(basis));std::memcpy(outPosition,position,sizeof(position));return true;
    }
    bool Remember(std::uintptr_t source,std::uintptr_t geometry,const float inBasis[9],const float inPosition[3]) {
        if(!source||!geometry||valid)return false;
        camera=source;root=geometry;valid=true;
        std::memcpy(basis,inBasis,sizeof(basis));std::memcpy(position,inPosition,sizeof(position));return true;
    }
};
inline bool PlayerRoot(std::uintptr_t activeCamera,std::uintptr_t activeRoot,
                       std::uintptr_t copyingCamera,std::uintptr_t root) {
    // Different camera objects can share a ZGEOM. Their reflection/shadow
    // camera-space construction must retain the native view.
    return activeCamera&&activeRoot&&root==activeRoot&&(!copyingCamera||copyingCamera==activeCamera);
}
}
