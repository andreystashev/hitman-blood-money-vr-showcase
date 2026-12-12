#pragma once
// IDs from the supported EXE's {value,name} table at VA 8031E0.
// These IDs also match the corrected ReHitman dev/new_reversed_things enum.
#include "reload_logic.hpp"
namespace ReloadProfiles {
struct Profile {
    const char* name="unsupported";
    bool supported=false;
    float wellUp=-.06f,wellForward=-.02f;
    float handleUp=.035f,handleForward=.02f,pull=.07f,insert=.035f,magazineLength=.09f;
    ReloadLogic::Mechanism mechanism=ReloadLogic::Mechanism::Magazine;
    float wellRight=0,handleRight=0;
    bool nativeAnchors=true;
};
inline bool FixedMagazinePistol(int type){return type==14;}
inline bool MagazinePistol(int type){return type==2||type==3||type==10||type==11||type==12||type==13||type==20;}
inline bool SlidePistol(int type){return MagazinePistol(type)||FixedMagazinePistol(type);}
inline bool BreakAction(int type){return type==22;}
inline bool TubeLoading(int type,bool detachableUpgrade=false){return type==26||(type==7&&!detachableUpgrade);}
inline bool ShellLoading(int type,bool detachableUpgrade=false){return BreakAction(type)||TubeLoading(type,detachableUpgrade);}
// Detachable automatic/semiautomatic long guns; bolt actions cycle manually.
inline bool AutomaticMagazine(int type){return type==5||type==6||type==24||type==25||type==27||(type>=32&&type<=36);}
inline bool SniperMagazine(int type){return type==4||(type>=28&&type<=31);}
inline bool ForegripChargingHandle(int type){return type==5||type==32||type==33;}
inline bool OneHandChargingHandle(int type){return type>=34&&type<=36;} // MP7, Ruger MP9, Steyr TMP
inline bool ChargingHandle(int type){return ForegripChargingHandle(type)||OneHandChargingHandle(type);}
inline bool ModelSideHandle(int type){return type==24||type==25||type==27||(type>=29&&type<=31);}
inline bool WideSideHandle(int type){return type>=29&&type<=31;}
inline bool TopSlide(int type){return type==10;}
inline bool SideAction(int type){return type==6||type==23||(type>=24&&type<=25)||type==27||SniperMagazine(type);}
inline bool DetachableMagazine(int type){return MagazinePistol(type)||AutomaticMagazine(type)||type==7||SniperMagazine(type);}
inline bool EjectsCartridgeCase(int type,bool detachableUpgrade){
    return DetachableMagazine(type)||FixedMagazinePistol(type)||TubeLoading(type,detachableUpgrade)||type==23;
}
// The retail scene supplies distinct empty-case meshes for these families.
inline unsigned CartridgeFamily(int type){
    if(type==7||type==26)return 2;
    return SlidePistol(type)||ChargingHandle(type)||(type>=17&&type<=19)||type==186?0u:1u;
}
inline float AutomaticCaseLength(int type){
    if(CartridgeFamily(type)!=1||!AutomaticMagazine(type))return 0;
    return type==25?.049f:.040f;
}
inline bool PhysicalMagazine(int type,bool automatics){return MagazinePistol(type)||(automatics&&DetachableMagazine(type));}
inline bool SameMagazine(int a,int b){
    if(a<0||b<0)return true;
    if((a==2||a==3)&&(b==2||b==3))return true;
    if((a==12||a==13)&&(b==12||b==13))return true;
    return a==b;
}
inline Profile ForType(int type,bool detachableUpgrade=false) {
    if(type==7&&detachableUpgrade)return {"SP12_box_magazine",true,-.06f,.12f,-.035f,.28f,.10f,.04f,.10f};
    switch(type) {
    case 2:case 3:return {"Silverballer",true};
    case 10:return {"Browning",true};
    case 11:return {"DesertEagle",true};
    case 12:return {"USP",true};
    case 13:return {"USP_silenced",true};
    case 14:return {"Mauser_internal",true,.09f,.18f,.09f,.075f,.045f,.025f,.035f,
        ReloadLogic::Mechanism::Internal,0,0,false};
    case 20:return {"Albino",true};
    case 34:return {"MP7",true,-.055f,.10f,.055f,-.075f,.035f,.045f,.12f};
    case 5:case 32:case 33:case 36:
        return {"magazine_smg",true,-.055f,.10f,.055f,.075f,.055f,.045f,.18f};
    case 35:
        return {"magazine_smg",true,-.055f,.10f,.055f,.075f,.08f,.045f,.18f};
    case 6:case 24:case 25:case 27:case 30:
        return {"magazine_rifle",true,-.07f,.12f,.055f,.02f,.09f,.05f,.15f};
    case 4:case 28:case 29:case 31:
        return {"sniper_magazine",true,-.06f,.10f,.045f,.025f,.09f,.04f,.12f};
    case 17:case 18:case 19:case 186:
        return {"revolver",true,.015f,.035f,.015f,.035f,.045f,.02f,.032f,
            ReloadLogic::Mechanism::Revolver,-.045f,-.045f,false};
    case 7:case 26:
        return {"shotgun_shell",true,-.045f,.12f,-.035f,.28f,.10f,.025f,.06f,
            ReloadLogic::Mechanism::Internal,0,0,false};
    case 23:
        return {"internal_bolt_rifle",true,.025f,.075f,.04f,.025f,.09f,.02f,.055f,
            ReloadLogic::Mechanism::Internal,0,.025f,false};
    case 16:return {"nailgun_single_nail",true,-.025f,.08f,.035f,.04f,.06f,.02f,.035f,ReloadLogic::Mechanism::Internal};
    case 21:
    case 22:
        return {"single_dart",true,.025f,.08f,.04f,.025f,.07f,.02f,.04f,
            ReloadLogic::Mechanism::Internal,0,.025f,false};
    default:return {};
    }
}
inline bool OperationSupported(int operation){return operation==2||operation==4||operation==8;}
inline bool OperationSupported(int type,int operation){
    const auto profile=ForType(type);
    return profile.supported&&(OperationSupported(operation)||
        (operation==1&&(profile.mechanism!=ReloadLogic::Mechanism::Magazine||
            type==4||type==28||type==29||type==31)));
}
}
