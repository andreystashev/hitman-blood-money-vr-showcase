#pragma once
namespace GameplayFramePolicy {
enum class Output { Drop, Flat, Stereo };
inline Output Choose(bool explicitFlat,bool stereo,bool root,bool projection,bool strict,bool invalidView=false,bool sceneAnchoredUi=false) {
    // Inventory/menu pixels are independent of the paused player's eye
    // anchor. Only a world-anchored action list needs that scene protection.
    if(explicitFlat&&!sceneAnchoredUi)return Output::Flat;
    if(invalidView)return Output::Drop;
    if(explicitFlat)return Output::Flat;
    if(stereo&&root&&projection)return Output::Stereo;
    return strict?Output::Drop:Output::Flat;
}
inline bool NeedsReadback(Output output,bool optical,bool snapshot) {
    return output!=Output::Drop||optical||snapshot;
}
}
