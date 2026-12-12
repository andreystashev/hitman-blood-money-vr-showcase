#pragma once
#include <cstdint>
#include <algorithm>

// Fixed-width module ABI. The options file belongs to the deployed package.
namespace VROptions {
constexpr std::uint32_t Version=1;
struct State {
    std::uint32_t bytes=sizeof(State),version=Version;
    std::uint32_t autoStart=1,firstPerson=1,showCrosshair=0,showAimMarkers=1;
    std::uint32_t immersiveReload=1,immersiveScope=1,stabilizeCamera=1;
    std::uint32_t panelWidthMm=3600,panelDistanceMm=2000;
    std::uint32_t panelOpen=0,selected=0,revision=1,reserved=0;
};
enum Command : std::uint32_t { TogglePanel=1,Previous=2,Next=4,Decrease=8,Increase=16,Accept=32,Close=64,Recenter=128 };
constexpr unsigned Rows=11;
inline void Sanitize(State& s) {
    s.autoStart=!!s.autoStart;s.firstPerson=!!s.firstPerson;s.showCrosshair=!!s.showCrosshair;
    s.showAimMarkers=!!s.showAimMarkers;s.immersiveReload=!!s.immersiveReload;
    s.immersiveScope=!!s.immersiveScope;s.stabilizeCamera=!!s.stabilizeCamera;
    s.panelWidthMm=std::clamp(s.panelWidthMm,1500u,6000u);
    s.panelDistanceMm=std::clamp(s.panelDistanceMm,750u,4000u);
    s.selected=std::min(s.selected,Rows-1);s.panelOpen=!!s.panelOpen;
}
inline bool Edit(State& s,int direction) {
    const auto toggle=[direction](std::uint32_t current){return direction==0?std::uint32_t(!current):std::uint32_t(direction>0);};
    switch(s.selected) {
    case 0:s.autoStart=toggle(s.autoStart);break;
    case 1:s.firstPerson=toggle(s.firstPerson);break;
    case 2:s.showCrosshair=toggle(s.showCrosshair);break;
    case 3:s.showAimMarkers=toggle(s.showAimMarkers);break;
    case 4:s.immersiveReload=toggle(s.immersiveReload);break;
    case 5:s.immersiveScope=toggle(s.immersiveScope);break;
    case 6:s.stabilizeCamera=toggle(s.stabilizeCamera);break;
    case 7:if(!direction)return false;s.panelWidthMm=static_cast<std::uint32_t>(std::clamp(int(s.panelWidthMm)+direction*250,1500,6000));break;
    case 8:if(!direction)return false;s.panelDistanceMm=static_cast<std::uint32_t>(std::clamp(int(s.panelDistanceMm)+direction*250,750,4000));break;
    default:return false; // Recenter is an action, never a persisted setting.
    }
    ++s.revision;return true;
}
struct PlayerView {
    static constexpr std::uint32_t Version=3;
    std::uint32_t bytes=sizeof(PlayerView),version=Version,tick=0,valid=0;
    float basis[9]{},position[3]{};
    float eyeDrop=0,trackingOrigin[3]{},roomStick[2]{};
    std::uint32_t roomActive=0;
    std::uint32_t referenceTick=0;
    float bodyYaw=0,bodyTurn=0,bodyYawError=0,bodyPitch=0;
};
}
