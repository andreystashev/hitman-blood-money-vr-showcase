#pragma once
#include <windows.h>
#include <cstdint>
namespace SceneAmmoBridge {
constexpr std::uint32_t Version=6,Capacity=64;
struct Item {std::uint32_t ref=0,object=0;int rounds=0,type=-1;};
struct Wrist {float basis[9]{},position[3]{};std::uint32_t valid=0;};
struct Frame {
    std::uint32_t bytes=sizeof(Frame),version=Version,tick=0,player=0,count=0;
    std::uint32_t gameplay=0,freeHands=0,gripMask=0,stowableHands=0,drawHands=0;Wrist head{},pocketFrame{},wrist[2]{};Item items[Capacity]{};
    std::uint32_t preferredPickupHands=0;Wrist elbow[2]{};
};
enum class Offered : std::uint32_t {Legacy=0,Held=1,Refused=2};
// offers with zero rounds refer to a checked inventory-only mission item.
using Offer=Offered(__cdecl*)(std::uint32_t player,std::uint32_t ref,std::uint32_t object,int rounds,unsigned hand);
using Read=BOOL(__cdecl*)(Frame*);
// Reconstruct the receiver contact relative to the requested weapon wrist
// before fitting both arms. Unlike Frame, these transforms use world units.
using DockedWrist=BOOL(__cdecl*)(std::uint32_t player,std::uint32_t weapon,unsigned hand,const Wrist* owner,Wrist* output);
using Managed=std::uint32_t(__cdecl*)(std::uint32_t player);
// The shared gameplay thread collects the held reference through native AddItem.
using Collect=BOOL(__cdecl*)(std::uint32_t player,std::uint32_t ref);
}
