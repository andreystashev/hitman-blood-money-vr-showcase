#pragma once
#include <cstdint>
#include "ui_plane.hpp"
struct IDirect3DDevice9;
namespace AmmoForegroundDepth {struct View;}
namespace NativeUIDraw {
struct View {UIPlane::View plane;float nativeProjection[16]{};bool suppress=false;};
using ReadView=bool (*)(View&);
struct ClothingView {
    struct Shoulder {unsigned row=78;float strength=0;};
    Shoulder shoulder[2]{};
    unsigned spine=78,collar[2]{78,78};
    float collarDrop=0;
};
using ReadClothingView=bool (*)(std::uintptr_t instance,ClothingView& view);
enum class MagazineDraw { Other, Opaque, ExactDepth, PackDepth, BodyDepth, CartridgeDepth };
using ReadMagazineDraw=MagazineDraw (*)(std::uintptr_t instance);
using ReadMagazineOccluder=bool (*)(std::uintptr_t instance);
using ReadAmmoDepth=bool (*)(AmmoForegroundDepth::View&);
using HideGeometry=bool (*)(std::uintptr_t instance);
struct Stats {
    std::uint64_t seen,corrected,unsupported,failed,restored,projectionRejected,suppressed,sleeveAdjusted,collarAdjusted;
    std::uint64_t opaqueMagazineDraws,magazineCapTriangles,magazineAlphaDraws,ammoDepthClears,magazineDepthReplays;
    std::uint64_t bodyDepthDraws,bodyDepthReplays,worldForegroundDepthClears;
};
bool Install(IDirect3DDevice9* device,ReadView read,ReadClothingView clothing=nullptr,ReadMagazineDraw magazine=nullptr,ReadMagazineOccluder occluder=nullptr,ReadAmmoDepth ammoDepth=nullptr,HideGeometry hideGeometry=nullptr);
Stats Snapshot();
void EndEye();
}
