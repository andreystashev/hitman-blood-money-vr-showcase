#pragma once
#include "game_address.hpp"
#include "firstperson_sleeve_asset.hpp"
#include <cstdint>
#include <cmath>
#include <algorithm>
#include <limits>

// PC skin (kind 7) contains kind-8 parts. Their weighted vertex resource
// stores bind positions at byte 0 of each 52-byte vertex. Never modify it:
// mirrors, NPCs and native arms can share these resources.
namespace FirstPersonTorso {
struct Bounds { float low[3],high[3]; };
inline bool ValidBounds(const Bounds& b,const Bounds& root) {
    const float height=root.high[1]-root.low[1];
    if(!std::isfinite(height)||height<100||height>250)return false;
    for(int c=0;c<3;++c)
        if(!std::isfinite(root.low[c])||!std::isfinite(root.high[c])||root.low[c]>root.high[c]||
           !std::isfinite(b.low[c])||!std::isfinite(b.high[c])||b.low[c]>b.high[c]||
           b.low[c]<root.low[c]-1||b.high[c]>root.high[c]+1)return false;
    return true;
}
inline bool IsTorso(const Bounds& b,const Bounds& root) {
    if(!ValidBounds(b,root))return false;
    const float height=root.high[1]-root.low[1];
    const float y0=(b.low[1]-root.low[1])/height,y1=(b.high[1]-root.low[1])/height;
    // Jackets can include upper sleeves. Requiring the shoulder-height band
    // excludes pants and forearms without rejecting those combined jackets.
    return b.low[0]<0&&b.high[0]>0&&std::max(std::fabs(b.low[0]),std::fabs(b.high[0]))<height*.36f&&
           y0>.30f&&y0<.75f&&y1>.80f&&y1<.92f;
}
inline bool IsLegs(const Bounds& b,const Bounds& root) {
    if(!ValidBounds(b,root))return false;
    const float height=root.high[1]-root.low[1];
    // Includes separate boots and high-waisted FPS pants. Wrist/arm meshes
    // occupy a higher band in bind space, even when the live pose is crouched.
    return std::max(std::fabs(b.low[0]),std::fabs(b.high[0]))<height*.22f&&
        b.low[1]-root.low[1]<height*.25f&&b.high[1]-root.low[1]<height*.65f;
}
inline bool IsHeadOrNeck(const Bounds& b,const Bounds& root,float centerTop) {
    if(!ValidBounds(b,root))return false;
    const float height=root.high[1]-root.low[1];
    // Check actual midline vertices. The bounds of two sleeves can cross
    // the body center even when neither sleeve reaches the face.
    if(centerTop>=root.low[1]+height*.90f)return true;
    const float width=std::max(std::fabs(b.low[0]),std::fabs(b.high[0]));
    return width<height*.20f&&b.low[1]>root.low[1]+height*.67f&&
        centerTop>root.low[1]+height*.81f;
}
inline bool HideHeadOrNeck(bool primaryFirstPerson,bool headOrNeck) {
    return primaryFirstPerson&&headOrNeck;
}
inline float CollarDropMeters(float forwardY){
    if(!std::isfinite(forwardY))return 0;
    const float down=std::clamp((-forwardY-.32f)/(.85f-.32f),0.f,1.f);
    return .063f*down*down*(3.f-2.f*down);
}
inline bool TorsoOccludesView(const float view[9],const float bodyForward[3],bool shield=false,bool wasHidden=true) {
    if(!std::isfinite(view[1]))return false;
    // A raised rifle can arch the native chest towards the eye even when
    // the synthetic viewer holds perfectly still. Reserve the chest pass
    // for looking down at the outfit so arm motion cannot expose it.
    const float pitchThreshold=shield?(wasHidden?-.58f:-.50f):-.65f;
    if(view[1]>pitchThreshold)return true;
    float forwardX=view[0],forwardZ=view[2];
    float horizontal=std::hypot(forwardX,forwardZ);
    const float bodyLength=std::hypot(bodyForward[0],bodyForward[2]);
    if(!std::isfinite(horizontal)||!std::isfinite(bodyLength)||bodyLength<.25f)return false;
    if(horizontal<.25f){
        // When looking nearly straight down, the right vector still gives
        // the headset heading and the forward projection can be near zero.
        forwardX=-view[8];forwardZ=view[6];
        horizontal=std::hypot(forwardX,forwardZ);
        if(!std::isfinite(horizontal)||horizontal<.25f)return false;
    }
    // Allow more of the chest to enter the bottom of the view as the wearer
    // looks down. Keep the collar out when looking across or behind a shoulder.
    const float downward=std::clamp((-view[1]-.55f)/.40f,0.f,1.f);
    const float minimumAlignment=.5f-.4f*downward-(shield&&!wasHidden?.08f:0.f);
    return forwardX*bodyForward[0]+forwardZ*bodyForward[2]<minimumAlignment*horizontal*bodyLength;
}
inline std::uint8_t ViewMask(std::uint8_t flags,bool torso,bool legs,bool standing,bool hideCrouch) {
    if(hideCrouch&&!standing&&(torso||legs))return flags&~0x80u;
    return torso&&standing?flags|0x80u:flags;
}
template<class Reader>
bool Primitive(std::uintptr_t exe,std::uint32_t handle,std::uintptr_t& output,Reader read) {
    if(handle&0x80000000u)output=handle&0x7fffffffu;
    else if(!handle||handle>0x100000||!read(GameAddress::At(exe,0x4c3e08)+handle*4,output))return false;
    return output>=0x10000;
}
inline bool IsArmPart(const Bounds& b){
    for(unsigned a=0;a<3;++a)if(!std::isfinite(b.low[a])||!std::isfinite(b.high[a])||b.low[a]>b.high[a])return false;
    // Player bind-space arms/hands occupy the shoulder band and extend to a
    // side. Independent of the head/leg resources present in this draw pass.
    return b.low[1]>=85&&b.high[1]<=170&&b.high[1]-b.low[1]<=70&&
        std::max(std::fabs(b.low[0]),std::fabs(b.high[0]))>=25;
}
// Arm-only action views can display either native arm representation.
inline bool HideCaptivePart(unsigned flags,bool known,bool arm){return !(flags&0x81u)||!known||!arm;}
inline bool MissingSleeve(unsigned sleeves,unsigned bodySleeves){return sleeves&&!(sleeves&bodySleeves);}
// Use the complete first-person arm set with the tracked pose. Partial outfit
// resources use the body layer and fill only missing parts.
inline bool HideHostagePart(unsigned flags,bool known,bool headOrNeck,bool occludingTorso,
                           unsigned armSides=0,unsigned bodyArms=0,bool bodyFallback=false,
                           unsigned sleeves=0,unsigned bodySleeves=0,unsigned replaceHands=0,
                           bool fpsArmLayer=false,bool armPart=false){
    if(!known||headOrNeck||occludingTorso)return true;
    if(fpsArmLayer&&armPart)return !(flags&0x80u)||(flags&1u);
    if(flags&1u)return armSides&&!sleeves&&(armSides&replaceHands)==armSides;
    if((flags&0x80u)&&(bodyFallback||MissingSleeve(sleeves,bodySleeves)))return false;
    return !((flags&0x80u)&&armSides&&!(armSides&bodyArms));
}
inline unsigned ArmBands(const Bounds& b,float height,unsigned sides,bool sleeve){
    const float inner[]{-b.high[0],b.low[0]},outer[]{-b.low[0],b.high[0]};
    unsigned covered=0;
    for(unsigned side=0;side<2;++side)
        if((sides&(1u<<side))&&(sleeve?inner[side]<height*.225f:outer[side]>=height*.255f))
            covered|=1u<<side;
    return covered;
}
inline bool KeepTrackedArm(unsigned flags,bool mainPass,bool gameplay,bool known,bool arm,bool torso,bool legs){
    return mainPass&&gameplay&&(flags&0x80u)&&known&&arm&&!torso&&!legs;
}
inline constexpr unsigned PartLimit=128;
struct Selection {
    std::uintptr_t skin=0,parts=0;
    std::uint16_t count=0;
    bool torso[PartLimit]{},known[PartLimit]{};
    bool legs[PartLimit]{},arms[PartLimit]{},headOrNeck[PartLimit]{};
    unsigned char armSides[PartLimit]{},bodyArms=0,chestArms=0;
    unsigned char armSleeves[PartLimit]{},bodySleeves=0,chestSleeves=0,replaceHands[2]{};
    bool bodyTorso=false,bodyLegs=false,fpsArmLayer=false;
    FirstPersonSleeveAsset::Asset sleeves[PartLimit]{};
    FirstPersonSleeveAsset::Collar collars[PartLimit]{};
};
// Native 477AB0 resolves each draw object's current resource through +4/+8.
// That resource changes with outfits; actor root skin can remain the original.
struct Sources {
    std::uintptr_t part[PartLimit]{};
    std::uint8_t mask[PartLimit]{};
    std::uint64_t signature=1469598103934665603ull;
};
template<class Reader>
bool ReadSources(std::uintptr_t exe,std::uintptr_t descriptors,std::uint16_t count,
                 Sources& sources,Reader read,bool allowMissingAttachments=false) {
    sources={};
    if(!descriptors||!count||count>PartLimit)return false;
    for(unsigned i=0;i<count;++i) {
        std::uintptr_t descriptor=0,object=0,info=0;std::uint32_t handle=0;
        std::uint16_t kind=0;std::uint8_t sourceMask=0;
        if(!read(descriptors+i*4,descriptor)||!descriptor||!read(descriptor,object)||!object||
           !read(descriptor+0xc,sources.mask[i])){
            if(!allowMissingAttachments)return false;
        }else if(!(read(object+4,info)&&info&&read(info+8,handle)&&Primitive(exe,handle,sources.part[i],read)&&
                  read(sources.part[i]+2,kind)&&kind==8&&read(sources.part[i]+0xe,sourceMask)&&
                  sourceMask==sources.mask[i]))sources.part[i]=0;
        sources.signature=(sources.signature^sources.part[i])*1099511628211ull;
        sources.signature=(sources.signature^sources.mask[i])*1099511628211ull;
    }
    return true;
}
inline bool VisibleStanding(float height,bool valid) {
    return valid&&std::isfinite(height)&&height>=-.20f;
}
// Camera neutral Y is deliberately 1.70 m for floor-relative projection.
// A visibility guard needs the user's actual calibrated height instead.
struct StandingReference {
    float height=0;
    bool valid=false;
    void Calibrate(float trackedHeight,bool trackedValid) {
        valid=trackedValid&&std::isfinite(trackedHeight)&&trackedHeight>0;
        height=valid?trackedHeight:0;
    }
    bool Visible(float trackedHeight,bool trackedValid) const {
        return VisibleStanding(trackedHeight-height,valid&&trackedValid);
    }
};
template<class Reader>
bool Build(std::uintptr_t exe,std::uintptr_t skin,std::uintptr_t descriptors,std::uint16_t count,
           const Sources& sources,Selection& result,Reader read,std::uintptr_t model=0) {
    result={};
    std::uint16_t kind=0;std::uint32_t n=0,handle=0;
    if(!descriptors||!count||count>PartLimit||!read(skin+2,kind)||kind!=7)return false;
    Bounds root{},partBounds[PartLimit]{};bool readable[PartLimit]{},haveRoot=false;
    std::uintptr_t vertexData[PartLimit]{};
    std::uint32_t vertexCount[PartLimit]{};
    float centerTop[PartLimit];std::fill_n(centerTop,count,-std::numeric_limits<float>::infinity());
    for(unsigned i=0;i<count;++i) {
        const auto part=sources.part[i];std::uintptr_t offsets=0,vertices=0,blob=0;
        if(!part||!(sources.mask[i]&0x81)|| (sources.mask[i]&~0x81u))continue;
        if(!read(part+0x28,handle)||!Primitive(exe,handle,offsets,read)||
           !read(offsets,handle)||!Primitive(exe,handle,vertices,read)||!read(vertices,n)||!n||n>8192||
           !read(vertices+4,handle)||!Primitive(exe,handle,blob,read))continue;
        Bounds bounds{};bool valid=true;
        for(unsigned v=0;v<n;++v) {
            float point[3]{};
            if(!read(blob+v*52,point)){valid=false;break;}
            for(int c=0;c<3;++c) {
                if(!std::isfinite(point[c])){valid=false;break;}
                if(!v)bounds.low[c]=bounds.high[c]=point[c];
                else {bounds.low[c]=std::min(bounds.low[c],point[c]);bounds.high[c]=std::max(bounds.high[c],point[c]);}
            }
            if(!valid)break;
            if(std::fabs(point[0])<=18)centerTop[i]=std::max(centerTop[i],point[1]);
        }
        if(!valid)continue;
        partBounds[i]=bounds;readable[i]=true;
        vertexData[i]=blob;vertexCount[i]=n;
        for(int c=0;c<3;++c) {
            if(!haveRoot){root.low[c]=bounds.low[c];root.high[c]=bounds.high[c];}
            else {root.low[c]=std::min(root.low[c],bounds.low[c]);root.high[c]=std::max(root.high[c],bounds.high[c]);}
        }
        haveRoot=true;
    }
    // The actor's kind-7 resource and its bounds can stay on the original suit
    // after a disguise. Classify against the current draw resources together,
    // so a bulkier jacket is not rejected by another outfit's Z/X bounds.
    // Excluded/foreign formats never contribute; incomplete or implausible
    // models retain native visibility through the same height/head guards.
    result.skin=skin;result.parts=descriptors;result.count=count;
    if(!haveRoot||!ValidBounds(root,root))return false;
    const float height=root.high[1]-root.low[1];
    unsigned char distalArms[PartLimit]{};
    for(unsigned i=0;i<count;++i) {
        if(!readable[i])continue;
        const auto& bounds=partBounds[i];
        result.known[i]=ValidBounds(bounds,root);
        const bool reachesArm=IsArmPart(bounds);
        result.torso[i]=((sources.mask[i]&1)||!reachesArm)&&IsTorso(bounds,root);
        result.legs[i]=IsLegs(bounds,root);
        result.headOrNeck[i]=IsHeadOrNeck(bounds,root,centerTop[i]);
        if(result.known[i]&&!result.headOrNeck[i]&&(sources.mask[i]&1u)){
            result.bodyTorso|=result.torso[i];result.bodyLegs|=result.legs[i];
        }
        // A jacket can contain sleeves in the same draw. Keep such geometry
        // with its torso, independent of the native first-person arm meshes.
        result.arms[i]=reachesArm&&!result.torso[i]&&!result.legs[i]&&!result.headOrNeck[i];
        if(result.known[i]&&reachesArm&&!result.headOrNeck[i]){
            const unsigned sides=(bounds.low[0]<=-25.f?1u:0u)|(bounds.high[0]>=25.f?2u:0u);
            if(result.arms[i]){
                result.armSides[i]=sides;
                result.armSleeves[i]=ArmBands(bounds,height,sides,true);
                distalArms[i]=ArmBands(bounds,height,sides,false);
                if(sources.mask[i]&1u){
                    result.bodyArms|=sides;
                    result.bodySleeves|=result.armSleeves[i];
                }
            }else if(result.torso[i]&&(sources.mask[i]&1u)){
                result.chestArms|=sides;
                result.chestSleeves|=ArmBands(bounds,height,sides,true);
            }
        }
        const bool sleeve=sources.mask[i]==0x80&&bounds.high[1]>=115&&!result.legs[i]&&!result.headOrNeck[i];
        const bool collar=result.torso[i]&&!result.headOrNeck[i];
        if(model&&(sleeve||collar)){
            const auto part=sources.part[i];
            std::uintptr_t groups=0;
            std::uint32_t groupCount=0;
            if(!read(part+0x38,groupCount)||!read(part+0x3c,handle)||!Primitive(exe,handle,groups,read))continue;
            if(sleeve)result.sleeves[i]=FirstPersonSleeveAsset::Inspect(vertexData[i],vertexCount[i],groups,groupCount,model,read);
            if(collar)result.collars[i]=FirstPersonSleeveAsset::InspectCollar(vertexData[i],vertexCount[i],groups,groupCount,model,read);
        }
    }
    // When an FPS primitive contains the sleeve and hand, draw that hand
    // once. A bare hand in the body layer never counts as sleeve coverage.
    unsigned fpsShoulders=0,fpsHands=0;
    for(unsigned i=0;i<count;++i)if(sources.mask[i]==0x80&&result.arms[i]){
        if(result.sleeves[i].side[0].Valid())fpsShoulders|=1u;
        if(result.sleeves[i].side[1].Valid())fpsShoulders|=2u;
        const unsigned sleeves=result.armSleeves[i];
        fpsHands|=distalArms[i]&~sleeves;
        for(unsigned hidden=0;hidden<2;++hidden)
            if(MissingSleeve(sleeves,result.bodySleeves|(hidden?0u:result.chestSleeves)))
                result.replaceHands[hidden]|=sleeves&distalArms[i];
    }
    // Require separate gloves on both sides and keep an attached jacket sleeve
    // with its native body so it cannot overlap the first-person layer.
    result.fpsArmLayer=fpsShoulders==3u&&fpsHands==3u&&!result.chestArms;
    result.skin=skin;result.parts=descriptors;result.count=count;return true;
}
}
