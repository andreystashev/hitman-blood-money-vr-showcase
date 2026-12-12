#include "weapon_grip_tuning.hpp"
#include "weapon_grip_variant.hpp"
#include <cassert>
#include <iostream>
int main(){
    GripTuning::Settings settings;
    const std::string text="[Live]\nEnabled=1\n[LeftForegrip]\nRightCm=2.5\nRotateZDeg=30\n[RightForegrip]\nUpCm=-3\n[Weapon_6.RightForegrip]\nForwardCm=4\n";
    assert(GripTuning::Parse(text,settings));assert(GripTuning::Select(settings,6,1).cm[1]==-3);assert(GripTuning::Select(settings,6,1).cm[2]==4);
    assert(GripTuning::Select(settings,7,1).cm[2]==0);
    GripTuning::Settings variants;
    assert(GripTuning::Parse(text+"[Weapon_6.Variant_123.RightForegrip]\nRightCm=8\n",variants));
    assert(GripTuning::Select(variants,6,1,123).cm[0]==8&&GripTuning::Select(variants,6,1,123).cm[1]==-3);
    assert(GripTuning::Select(variants,6,1,124).cm[0]==0&&GripTuning::Select(variants,7,1,123).cm[0]==0);
    const std::uint32_t a[]{4,7,12},b[]{12,4,7},c[]{4,7,13};
    assert(WeaponGrip::Variant(a,3)==WeaponGrip::Variant(b,3));assert(WeaponGrip::Variant(a,3)!=WeaponGrip::Variant(c,3));
    assert(WeaponGrip::Variant(nullptr,0)!=0&&WeaponGrip::Variant(a,21)==0);
    for(const auto& bad:{"", "[Live]\nEnabled=2", "[RightForegrip]\nUpCm=nan", "[LeftForegrip]\nRightCm=26", "[LeftForegrip]\nRotateXDeg=181", "[Live]\nEnable=1", "[Weapon_no.RightForegrip]\nRightCm=2"}){
        auto next=settings;assert(!GripTuning::Parse(bad,next));assert(next.hands[0].cm[0]==2.5f);
    }
    WeaponGrip::Frame frame{};const float f[3]{1,0,0},up[3]{0,1,0};assert(WeaponGrip::Basis(f,up,frame));
    for(float units:{50.f,100.f,230.f}){
        HandsMath::Transform base{};const float identity[9]{0,0,1,0,1,0,1,0,0};std::memcpy(base.rotation,identity,sizeof(identity));base.position[0]=120;
        auto left=base;assert(GripTuning::Apply(settings,6,0,frame,units,left));
        assert(std::fabs(left.position[2]+.025f*units)<.001f);assert(left.position[0]==base.position[0]);
        auto right=base;assert(GripTuning::Apply(settings,6,1,frame,units,right));
        assert(std::fabs(right.position[0]-120-.04f*units)<.001f);assert(std::fabs(right.position[1]+.03f*units)<.001f);
        auto repeat=base;assert(GripTuning::Apply(settings,6,0,frame,units,repeat));assert(std::memcmp(&repeat,&left,sizeof(left))==0);
        settings.enabled=false;repeat=base;assert(!GripTuning::Apply(settings,6,0,frame,units,repeat));assert(std::memcmp(&repeat,&base,sizeof(base))==0);settings.enabled=true;
    }
    std::cout<<"Live grip tuning: validated INI, independent anatomical hands, per-weapon overrides and weapon-local corrections PASS\n";
}
