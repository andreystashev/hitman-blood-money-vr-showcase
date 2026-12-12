#pragma once

// Supported EXE's {value,name} table at VA 8031E0 (SHA256 c83423b8...8d).
// Older ReHitman main starts NoType at 1; dev/new_reversed_things 2e86706
// fixes it to 0, matching this executable. Do not shift these verified IDs.
// Later explicit IDs include Coin=12C.
// Bomb inherits ZItemWeapon but is not a firearm. Coin is a general ZHM3Item.
namespace ItemPolicy {
constexpr int Bomb=0x8, Detonator=0x9, FiberWire=0x26, StunGun=0x2F, Coin=0x12C, Darts=0x136;
constexpr int FireLighter=0xFF, Ether=0x100;
constexpr int Mauser=14;
constexpr int DonutCrate=0x6F, MobilePhone=0xCC;
constexpr bool CakeContainer(int type){return type==DonutCrate||type==0x7C||type==0x111||type==0x11C||type==0x122;}
constexpr bool ServingTray(int type){return type==0xCD||type==0xD7||type==0xD8||type==0xD9||type==0xE1||type==0x135;}
constexpr bool KeyCard(int type){
    return (type>=0x91&&type<=0x98)||(type>=0xF9&&type<=0xFD)||(type>=0x12F&&type<=0x134)||
        type==0x58||type==0x64||type==0xD0||type==0xE0||type==0xE3||type==0xEC||type==0xF7||type==0x125;
}
constexpr bool DistractionThrow(int type){return type==Coin||KeyCard(type)||(type>=0xF4&&type<=0xF6);}
constexpr bool Gift(int type){return type==0x71||type==0xE7;}
constexpr bool BroadProp(int type){return CakeContainer(type)||ServingTray(type)||Gift(type);}
constexpr bool Extinguisher(int type){return type==0x27||type==0x13A;}
constexpr bool LargeMelee(int type){
    return Extinguisher(type)||type==0x25||type==0x2E||(type>=0x30&&type<=0x32)||
           type==0x37||type==0x38||type==0x39||type==0x3B||type==0xBB||type==0xCA||type==0x11D||
           type==0x139||type==0x13B||type==0x13D||type==0x13E;
}
constexpr int Painkillers=0x109,Adrenaline=0x10B;
constexpr bool SelfUse(int type){return type==Painkillers||type==Adrenaline;}
constexpr bool Briefcase(int type){return type==61||type==92||type==96||(type>=105&&type<=108)||type==114||type==195||type==292;}
constexpr bool Binocular(int type){return type==0x10A||type==0x119||type==0x11A;}
// The keyboard drop filter protects these essential inventory items by type.
// VR release uses the same native world/physics lifecycle as the other items.
constexpr bool NativeRightHandTool(int type) {return type==Detonator||type==FiberWire;}
constexpr bool CompactSmg(int type){return type==5||(type>=32&&type<=36);}
constexpr bool ShieldDraw(int type,bool twoHanded){return !twoHanded||CompactSmg(type)||type==6||type==24||type==25||type==27;}
constexpr bool LongWeapon(int type,bool weapon,bool twoHanded,int size){return LargeMelee(type)||(weapon&&!CompactSmg(type)&&(twoHanded||size!=0));}
constexpr bool CanStow(bool ammo,bool inventoryOnly,int hands,int size){return !ammo&&!inventoryOnly&&(hands==1||hands==2)&&size==0;}
constexpr bool TrackWorldRelease(int type){return NativeRightHandTool(type)||Binocular(type)||SelfUse(type);}
constexpr bool PhysicalReleaseException(int type) {return type==Bomb||type==Coin||type==MobilePhone||TrackWorldRelease(type);}
constexpr bool Firearm(int type) {return (type>=2&&type<=7)||(type>=0xA&&type<=0x24)||type==0xBA;}
constexpr bool ShoulderFirearm(int type,bool weapon,bool twoHanded,int size){
    return Firearm(type)&&LongWeapon(type,weapon,twoHanded,size);
}
constexpr bool ShoulderItem(int type,bool weapon,bool twoHanded,int size){
    return Briefcase(type)||LargeMelee(type)||ShoulderFirearm(type,weapon,twoHanded,size);
}
// Some mission supplies and evidence are authored as one-handed items.
// They can still be selected in the native inventory after pickup.
constexpr bool MissionCollectible(int type){
    return (type>=0x90&&type<=0x9F)||(type>=0x12E&&type<=0x134)||
        (type>=0xF9&&type<=0xFD)||(type>=0xC4&&type<=0xC6)||
        type==0x58||type==0x62||type==0x64||type==0x66||type==0xA1||type==0xA8||
        type==0xA9||type==0xB6||type==0xB7||type==0xB9||type==0xD0||type==0xE0||
        type==0xE3||type==0xEC||type==0xF7||type==FireLighter||type==Ether||type==0x102||type==0x125||type==Darts;
}
// These items are used by actions that look them up in the inventory.
// Some key templates still report one hand for their world pickup mesh.
constexpr bool ContextInventoryItem(int type){
    return (type>=0x90&&type<=0x9F)||(type>=0x12E&&type<=0x134)||
        (type>=0xF9&&type<=0xFD)||type==0x41||type==0x84||type==0xA2||type==0xA4||
        type==0xB9||type==0xBE||type==0xD0||type==0xE0||type==0xE3||
        type==0xEC||type==0xEF||type==0xF7||type==0xFE||type==0x125;
}
constexpr bool Hammer(int type) {return type==0xC9||type==0x13C;}
// Native 649630 returns class3 for these piercing tools. Their native hit
// path embeds them; hammers take the separate impact/rigid-body path.
constexpr bool Piercing(int type) {
    return (type>=0x28&&type<=0x2B)||type==0x3C||type==0xBC||type==0xC8||
        type==0xEA||type==0xEB||type==0x13F;
}
constexpr bool BladeGrip(int type){
    return Piercing(type)||(type>=0x30&&type<=0x32)||type==0x37||type==0x38||type==0x39||type==0xBB||type==0x11D||type==0x13D;
}
constexpr bool RigidCarryGrip(int type){
    return BroadProp(type)||Briefcase(type)||LargeMelee(type)||Hammer(type);
}
constexpr bool NativeImpactThrow(int category,int type) {
    return !Firearm(type)&&!Briefcase(type)&&!PhysicalReleaseException(type)&&!DistractionThrow(type)&&
        (category==8||Piercing(type)||Hammer(type));
}
}
