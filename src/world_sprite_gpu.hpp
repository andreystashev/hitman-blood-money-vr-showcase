#pragma once
#include <cstdint>
struct IDirect3DDevice9;
namespace WorldSpriteGPU {
struct View {float columns[8]{},upright[8]{};bool roll=true;};
using ReadView=bool (*)(View&);
struct Stats {
    std::uint64_t recognized,draws,restored,failed,viewRejected;
    std::uint64_t scatterAmbientRecognized,scatterZPassRecognized,scatterAmbientDraws,scatterZPassDraws,
        scatterAmbientRestored,scatterZPassRestored;
};
void Configure(ReadView read);
Stats Snapshot();
// Used inside the existing D3D draw hooks, never installs a competing hook.
class Scope {
    IDirect3DDevice9* device=nullptr;
    void* source=nullptr;
    float constants[8]{};
    unsigned scatter=0;
    bool active=false,outer=false;
public:
    bool ready=true;
    explicit Scope(IDirect3DDevice9* candidate);
    ~Scope();
    long Finish(long result);
    Scope(const Scope&)=delete;Scope& operator=(const Scope&)=delete;
};
}
