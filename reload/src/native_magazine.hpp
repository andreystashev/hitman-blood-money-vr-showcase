#pragma once
#include "reload_game.hpp"
namespace WeaponParts { struct Model; }
namespace NativeMagazine {
enum class MeshSource { LooseEffect, InstalledWeapon };
struct Model {std::uint32_t ref=0;std::uintptr_t object=0,scene=0;std::uint16_t activate=0xffff;
    float center[3]{},halfExtents[3]{};
    bool weaponPart=false;float feedOffset[3]{};
    bool fullEffect=false,borrowed=false,sceneItem=false;float gripNormal[3]{};std::uintptr_t outlineObject=0;int weaponType=-1,ammoType=-1;
    std::uint32_t originalControls=0;bool originalControlsValid=false;
    std::uintptr_t carriedMeshLocator=0;std::uint32_t carriedMeshControls=0;
    bool pairedMagazine=false;float alternateFeedOffset[3]{};
    float gripLength[3]{},gripHalfThickness=0,gripHalfWidth=0;bool receiverQuarterTurn=false;
    float cartridgeBind[9]{},cartridgeScale=1.f;
    float dartScale[3]{1.f,1.f,1.f};
};
bool LineClear(std::uintptr_t player,const float from[3],const float to[3]);
void UseWeaponParts(bool enabled);
bool Describe(const ReloadGame::Context& context,Model& model,MeshSource source=MeshSource::LooseEffect);
// A valid assembly can still be unavailable for native object creation.
bool InspectInstalled(const ReloadGame::Context& context,WeaponParts::Model& parts,Model& model,bool& available);
bool Initialize(std::uintptr_t executable);
// Supply the physical hull of our detached native weapon parts only. Other
// engine bodies must keep the original GetVertices path.
bool CollisionVertices(std::uintptr_t body,float* vertices,unsigned& count);
void SetPhysicsBridgeReady(bool ready);
using Logger=void(*)(const char*);
void SetLogger(Logger logger);
bool Available(const ReloadGame::Context& context,MeshSource source=MeshSource::LooseEffect);
std::uintptr_t SceneId();
bool InspectPickup(std::uint32_t ref,std::uintptr_t object,Model& output,bool sceneItem=false);
bool Adopt(const ReloadGame::Context& context,std::uint32_t ref,std::uintptr_t object,Model& output,bool sceneItem=false);
bool Create(const ReloadGame::Context& context,const ReloadGame::Transform& pose,Model& output,MeshSource source=MeshSource::LooseEffect);
// Native fired-shell effect only, without touching weapon or reserve ammo.
bool EjectCasing(const ReloadGame::Context& context,const ReloadGame::Transform& pose,const float direction[3]);
// Read a bounded slice of the scene pool before any case needs a mesh.
void PrimeCartridgeMeshes(std::uintptr_t scene,bool needDart=false);
bool CreateCartridge(int weaponType,const ReloadGame::Transform& centre,Model& output,bool spent=false,float unitsPerMeter=100.f);
bool CreateLoadedCartridge(const ReloadGame::Context& context,const ReloadGame::Transform& centre,Model& output);
bool MoveCartridge(const Model& model,const ReloadGame::Transform& centre);
bool Current(const Model& model);
bool CurrentPickup(const Model& model);
bool Move(const Model& model,const ReloadGame::Transform& pose);
bool Pose(const Model& model,ReloadGame::Transform& output);
bool Drop(const Model& model,const float velocity[3]);
bool DropMotion(const Model& model,const float velocity[3],const float angular[3],float stepSeconds=.016f);
// Optional exact-instance flight assistance from the hands module. A missing
// bridge keeps the completed native drop valid, without changing game gravity.
bool RegisterThrow(const Model& model,std::uintptr_t player);
bool PrepareDrop(const Model& model);
bool Suspend(const Model& model);
bool PrepareCollection(const Model& model);
bool Destroy(Model& model);
}
