#include "vr_options.hpp"
#include "controller_gestures.hpp"
#include "camera_anchor.hpp"
#include "tracking_origin.hpp"
#include <limits>
#include "../reload/src/reload_profiles.hpp"
#include <cassert>
#include <cstdio>
int main(){
    const float body[9]={0,0,1,0,1,0,1,0,0},eye[3]={0,170,0};float camera[9]{},position[3]{};
    assert(BuildCameraAnchor(body,eye,camera,position));assert(camera[1]==0&&camera[4]==1&&position[1]==170);
    const float tiltedHeading[9]={.5f,.70710678f,.5f,-.5f,.70710678f,-.5f,.70710678f,0,-.70710678f},crouchingEye[3]={12,120,45};
    assert(BuildCameraAnchor(tiltedHeading,crouchingEye,camera,position));
    assert(std::fabs(camera[0]-.70710678f)<.00001f&&camera[1]==0&&camera[4]==1); // Keep heading, remove tilt.
    assert(position[0]==12&&position[1]==120&&position[2]==45); // Preserve crouch and real movement.
    float invalid[9]={};invalid[0]=std::numeric_limits<float>::quiet_NaN();assert(!BuildCameraAnchor(invalid,eye,camera,position));
    assert(position[1]==120); // Invalid data does not replace the previous view.
    const float identity[9]={1,0,0,0,1,0,0,0,1},neutral[3]={0,1.7f,0},crouch[3]={.1f,.9f,-.2f};
    float displacement[3]{};
    assert(HeadDisplacement(body,identity,neutral,crouch,100,displacement));
    assert(std::fabs(displacement[0]-10)<.001f&&std::fabs(displacement[1]+80)<.001f&&std::fabs(displacement[2]-20)<.001f);
    float again[3]{};assert(HeadDisplacement(body,identity,neutral,crouch,100,again));
    for(unsigned axis=0;axis<3;++axis)assert(again[axis]==displacement[axis]); // No accumulated drift.
    const float far[3]={3,-5,4};assert(HeadDisplacement(body,identity,neutral,far,100,displacement));
    assert(std::fabs(displacement[1]+130)<.001f&&std::fabs(std::hypot(displacement[0],displacement[2])-60)<.001f);
    VROptions::State s{};s.panelWidthMm=0;s.panelDistanceMm=9000;s.selected=99;VROptions::Sanitize(s);
    assert(s.panelWidthMm==1500&&s.panelDistanceMm==4000&&s.selected==VROptions::Rows-1);
    s.selected=4;assert(VROptions::Edit(s,-1)&&!s.immersiveReload);
    VROptions::Edit(s,-1);assert(!s.immersiveReload);
    VROptions::Edit(s,1);assert(s.immersiveReload);VROptions::Edit(s,1);assert(s.immersiveReload);
    VROptions::Edit(s,0);assert(!s.immersiveReload);
    s.selected=2;const auto markers=s.showAimMarkers;VROptions::Edit(s,1);assert(s.showCrosshair&&s.showAimMarkers==markers);
    s.selected=7;s.panelWidthMm=6000;VROptions::Edit(s,1);assert(s.panelWidthMm==6000);
    s.selected=9;assert(!VROptions::Edit(s,1));
    s.selected=11;assert(!VROptions::Edit(s,1)); // Grip editor is an action, not a saved boolean.
    ControllerGestures::Engine buttons;
    assert(!buttons.Tick(false,true,true,100).rightTap); // Held at connection is ignored.
    buttons.Tick(false,false,true,101);
    buttons.Tick(false,true,true,110);
    auto tap=buttons.Tick(false,false,true,200);assert(tap.rightTap&&!tap.recenter);
    buttons.Tick(false,true,true,300);
    assert(!buttons.Tick(false,true,true,949).recenter);
    assert(buttons.Tick(false,true,true,950).recenter);
    assert(!buttons.Tick(false,true,true,1200).recenter);
    assert(!buttons.Tick(false,false,true,1210).rightTap);
    buttons.Tick(true,true,true,1300);
    assert(buttons.Tick(true,true,true,1950).options);
    assert(!buttons.Tick(false,true,true,2100).recenter);
    assert(!buttons.Tick(false,false,true,2200).rightTap);
    buttons.Tick(false,true,true,2300);buttons.Tick(false,true,false,2350);
    assert(!buttons.Tick(false,false,true,2400).rightTap); // Focus loss cancels tap.
    buttons.Tick(false,true,true,0xffffff00u);
    assert(buttons.Tick(false,true,true,0x0000018au).recenter); // Tick rollover.
    const int magazines[]={2,3,4,5,6,10,11,12,13,14,20,24,25,27,28,29,30,31,32,33,34,35,36};
    for(int type:magazines){const auto p=ReloadProfiles::ForType(type);assert(p.supported&&p.pull>0&&p.insert>0);}
    for(int type:{17,18,19,186})assert(ReloadProfiles::ForType(type).mechanism==ReloadLogic::Mechanism::Revolver);
    for(int type:{7,16,21,22,23,26})assert(ReloadProfiles::ForType(type).mechanism==ReloadLogic::Mechanism::Internal);
    const int other[]={-1,0,15,38,68,296,321};
    for(int type:other)assert(!ReloadProfiles::ForType(type).supported);
    assert(ReloadProfiles::OperationSupported(2)&&ReloadProfiles::OperationSupported(4)&&ReloadProfiles::OperationSupported(8));
    for(int operation:{0,1,3,5,6,7,9})assert(!ReloadProfiles::OperationSupported(operation));
    std::puts("VR options, controller gestures and reload profile tests passed.");
}
