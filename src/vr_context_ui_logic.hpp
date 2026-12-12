#pragma once
#include "game_address.hpp"
#include "vr_context_ui.hpp"
#include "vr_math.hpp"
#include "../interaction/src/item_policy.hpp"
#include <cmath>
#include <algorithm>
#include <cstring>
namespace VRContextUILogic {
inline void RemoveActionCards(VRContextUI::Frame& frame){
    frame.nativeHint={};
    const auto button=[](VRContextUI::Key key){return key==VRContextUI::Key::X||key==VRContextUI::Key::Y||key==VRContextUI::Key::GripX;};
    const auto action=frame.hint.primary;
    const bool nativeDefault=frame.hint.key[0]==VRContextUI::Key::Default&&
        (action==VRContextUI::Action::Clothes||action==VRContextUI::Action::Open||action==VRContextUI::Action::Close||
         action==VRContextUI::Action::Use||action==VRContextUI::Action::Talk||action==VRContextUI::Action::Hide||action==VRContextUI::Action::Climb||action==VRContextUI::Action::Drag);
    if(button(frame.hint.key[0])||nativeDefault)frame.hint={};
    else if(button(frame.hint.key[1])){frame.hint.secondary=VRContextUI::Action::None;frame.hint.key[1]={};frame.hint.caption[1][0]=0;}
}
inline const VRContextUI::Hint* NativeActionPrompt(const VRContextUI::Frame& frame){
    if(!frame.contextHints||frame.menu.open||frame.inventoryOpen)return nullptr;
    for(const auto* hint:{&frame.nativeHint,&frame.hint})
        if(hint->ref&&hint->primary!=VRContextUI::Action::None&&hint->nativeCommand&&
           hint->key[0]==VRContextUI::Key::Y&&hint->caption[0][0])return hint;
    return nullptr;
}
inline bool WorldActionCard(const VRContextUI::Hint& hint){
    using A=VRContextUI::Action;using K=VRContextUI::Key;
    if(hint.nativeCommand||hint.key[0]==K::Y)return true;
    return (hint.key[0]==K::Default||hint.key[0]==K::X)&&(hint.primary==A::Open||hint.primary==A::Close||hint.primary==A::Talk||
        hint.primary==A::Use||hint.primary==A::Climb||hint.primary==A::StoreWeapon||hint.primary==A::Clothes||hint.primary==A::Hide);
}
inline bool Offers(const VRContextUI::Hint& hint,VRContextUI::Action action,VRContextUI::Key key){
    return hint.ref&&((hint.primary==action&&hint.key[0]==key)||(hint.secondary==action&&hint.key[1]==key));
}
inline bool Finite(const float* p,unsigned n=3){for(unsigned i=0;i<n;++i)if(!std::isfinite(p[i]))return false;return true;}
inline float Distance2(const float* a,const float* b){float v=0;for(unsigned i=0;i<3;++i){const float d=a[i]-b[i];v+=d*d;}return v;}
inline bool ValidBasis(const float* p){if(!Finite(p,9))return false;for(unsigned i=0;i<3;++i){float norm=0;for(unsigned j=0;j<3;++j)norm+=p[i*3+j]*p[i*3+j];if(std::fabs(norm-1)>.1f)return false;for(unsigned k=0;k<i;++k){float dot=0;for(unsigned j=0;j<3;++j)dot+=p[i*3+j]*p[k*3+j];if(std::fabs(dot)>.1f)return false;}}return true;}
inline bool Fresh(const VRContextUI::Frame& f,std::uint32_t now){return f.bytes==sizeof(f)&&f.version==VRContextUI::Version&&f.enabled&&now-f.tick<=120&&std::isfinite(f.units)&&f.units>=10&&f.units<=1000;}
inline bool SameCarrier(unsigned from,const float source[3],unsigned to,const float destination[3],float units){
    return from&&from==to&&Finite(source)&&Finite(destination)&&std::isfinite(units)&&units>0&&
        Distance2(source,destination)<=2.25f*units*units;
}
inline bool MatchWristCarrier(VRContextUI::Wrist& wrist,unsigned from,const float source[3],const VRContextUI::Frame& frame){
    if(!from&&!frame.carrierRef)return true;
    if(!SameCarrier(from,source,frame.carrierRef,frame.carrierPosition,frame.units))return false;
    for(unsigned a=0;a<3;++a)wrist.position[a]+=frame.carrierPosition[a]-source[a];
    return true;
}
inline bool FollowCarrier(VRContextUI::Frame& frame,std::uint32_t ref,const float position[3]){
    if(!SameCarrier(frame.carrierRef,frame.carrierPosition,ref,position,frame.units))return false;
    const auto move=[&](float anchor[3]){
        for(unsigned a=0;a<3;++a)anchor[a]+=position[a]-frame.carrierPosition[a];
    };
    for(unsigned h=0;h<2;++h){
        if(frame.wrist[h].valid)move(frame.wrist[h].position);
        if(frame.sidePouch[h].valid)move(frame.sidePouch[h].position);
        if(frame.weaponAmmo[h].valid)move(frame.weaponAmmo[h].position);
    }
    if(frame.pdaWorld.valid)move(frame.pdaWorld.position);
    if(frame.pouch.valid)move(frame.pouch.position);
    std::memcpy(frame.carrierPosition,position,sizeof(frame.carrierPosition));
    return true;
}
constexpr unsigned Info=1,Actions=2;
struct HandAnchor {float center[3]{},right[3]{},up[3]{};};
inline bool NearHand(const VRContextUI::Wrist& wrist,const float head[3],const float view[9],float units,float width,float height,HandAnchor& out){
    if(!wrist.valid||!Finite(wrist.position)||!ValidBasis(view)||!Finite(head)||!std::isfinite(units)||units<=0)return false;
    const float d2=Distance2(wrist.position,head)/(units*units);
    if(d2<.025f||d2>2.25f)return false;
    // Camera-facing text follows the physical hand, with no head-front fallback.
    for(unsigned a=0;a<3;++a){out.right[a]=view[6+a];out.up[a]=view[3+a];
        out.center[a]=wrist.position[a];}
    (void)width;out.center[1]+=height*.5f+.05f*units;
    return true;
}
// Freeze menu direction and horizontal position, but retain its eye-relative
// height while riding a moving platform. head is the stereo-centre eye.
struct ActionMenuAnchor {
    bool valid=false;unsigned serial=0,carrier=0;float center[3]{},basis[9]{},eyeY=0,carrierPoint[3]{};
    void Update(unsigned next,const float view[9],const float head[3],float units,unsigned ref=0,const float* point=nullptr){
        if(!Finite(view,9)||!Finite(head)||!std::isfinite(units)||units<=0)return;
        if(!valid||serial!=next){valid=true;serial=next;std::memcpy(basis,view,sizeof(basis));
            for(unsigned a=0;a<3;++a)center[a]=head[a]+view[a]*1.05f*units;}
        else if(ref&&point&&Finite(point)){
            if(ref==carrier)for(unsigned a=0;a<3;++a)center[a]+=point[a]-carrierPoint[a];
        }else center[1]+=head[1]-eyeY;
        carrier=ref&&point&&Finite(point)?ref:0;if(carrier)std::memcpy(carrierPoint,point,sizeof(carrierPoint));
        eyeY=head[1];
    }
};
// Exact supported EXE:662140 writes a normalized health value atOSD+BC;
// 661950 scales the suspicion value atOSD+18C by .01 for the native gauge.
template<class Read> bool Vitals(std::uintptr_t exe,std::uintptr_t player,Read read,float& health,float& alarm){
    std::uintptr_t data=0,live=0,osd=0,table=0;float hp=0,tension=0;
    if(!read(GameAddress::At(exe,0x42083C),data)||!data||!read(data+0xA40,live)||live!=player||
       !read(data+0xA4C,osd)||!osd||!read(osd,table)||table!=GameAddress::At(exe,0x39FFE4)||
       !read(osd+0xBC,hp)||!read(osd+0x18C,tension)||!std::isfinite(hp)||!std::isfinite(tension)||hp<0||hp>1.01f||tension<0||tension>100.1f)return false;
    health=std::clamp(hp,0.f,1.f);alarm=std::clamp(tension*.01f,0.f,1.f);return true;
}
struct Panel {float center[3]{},right[3]{},up[3]{},normal[3]{};};
inline bool PalmPanel(const VRContextUI::Wrist& w,float units,const float head[3],const float view[9],Panel& out){
    if(!w.valid||!ValidBasis(w.basis)||!ValidBasis(view)||!Finite(w.position)||!Finite(head)||!std::isfinite(units)||units<=0)return false;
    const float distance=std::sqrt(Distance2(head,w.position));
    if(distance<.12f*units||distance>.95f*units||w.position[1]<head[1]-.45f*units)return false;
    float face=0,gaze=0;for(unsigned a=0;a<3;++a){const float d=(head[a]-w.position[a])/distance;face+=w.basis[a]*d;gaze-=view[a]*d;}
    if(face<.25f||gaze<.60f)return false;
    for(unsigned a=0;a<3;++a){out.right[a]=view[6+a];out.up[a]=view[3+a];out.normal[a]=-view[a];out.center[a]=w.position[a]+.12f*units*out.right[a]+.06f*units*out.up[a]-.025f*units*view[a];}
    return true;
}
inline bool HolsterLabel(const VRContextUI::Frame& frame,unsigned hand){
    return hand<2&&(frame.reveal&Info)&&(frame.holsterMask&(1u<<hand))&&
        frame.item[hand].type<0&&frame.item[hand].name[0];
}
inline int HintHand(const VRContextUI::Hint& hint,const VRContextUI::Wrist (&w)[2]){
    if(!Finite(hint.position))return -1;
    int chosen=-1;float best=0;
    for(unsigned h=0;h<2;++h)if(w[h].valid&&Finite(w[h].position)){
        const float distance=Distance2(hint.position,w[h].position);
        if(chosen<0||distance<best){chosen=int(h);best=distance;}
    }
    return chosen;
}
inline bool PreviewHint(const VRContextUI::Hint& hint){
    using A=VRContextUI::Action;
    switch(hint.primary){
    case A::PickupWeapon:case A::PickupItem:case A::Collect:case A::Drag:case A::Clothes:
    case A::Hide:case A::Support:case A::Open:case A::Close:case A::Use:case A::Talk:
    case A::Stow:case A::TakeMagazine:case A::Climb:case A::RackSlide:case A::StoreWeapon:return hint.ref!=0;
    case A::Release:case A::ReloadRight:case A::MoveRightForReload:return hint.ref!=0;
    case A::GrabShield:return hint.ref&&hint.caption[0][0];
    default:return false;
    }
}
inline bool WristActionAnchor(const VRContextUI::Wrist& left,const float* basis,float units,float (&point)[3]){
    if(!left.valid||!Finite(left.position)||!ValidBasis(basis)||!std::isfinite(units)||units<10)return false;
    for(unsigned a=0;a<3;++a)point[a]=left.position[a]+(.02f*basis[6+a]-.055f*basis[3+a])*units;
    return true;
}
struct StereoHudView {
    float center[3]{},basis[9]{},offset[2][3]{},fov[2][4]{};
    bool Project(const float world[3],float units,bool wrist,float (&normalized)[2][2])const{
        if(!std::isfinite(units)||units<=0||!ValidBasis(basis)||!Finite(world)||!Finite(center))return false;
        float dir[3]{},depth=0;
        for(unsigned a=0;a<3;++a){dir[a]=world[a]-center[a];depth+=dir[a]*basis[a];}
        if(depth<.06f*units)return false;
        // Wrist labels remain on the same centre-eye ray, at a comfortable
        // focus distance even if the controller is held close to the face.
        const float reach=wrist?std::max(1.f,.65f*units/depth):1.f;
        float point[3]{};
        for(unsigned a=0;a<3;++a)point[a]=center[a]+dir[a]*reach;
        for(unsigned eye=0;eye<2;++eye){
            float position[3]{},uv[3]{};
            for(unsigned a=0;a<3;++a)position[a]=center[a]+units*(basis[6+a]*offset[eye][0]+
                basis[3+a]*offset[eye][1]-basis[a]*offset[eye][2]);
            if(!ProjectWorldTarget(basis,position,fov[eye],point,uv,false)||
               uv[0]<0||uv[0]>1||uv[1]<0||uv[1]>1)return false;
            std::memcpy(normalized[eye],uv,sizeof(normalized[eye]));
        }
        return true;
    }
};
inline bool FitStereoAxis(float left,float right,float low,float high,unsigned eye,float& result){
    const float minShift=low-std::min(left,right),maxShift=high-std::max(left,right);
    if(eye>1||!std::isfinite(minShift)||!std::isfinite(maxShift)||minShift>maxShift)return false;
    result=(eye?right:left)+std::clamp(0.f,minShift,maxShift);
    return true;
}
struct Prompt {
    const VRContextUI::Hint* hint=nullptr;
    int hand=-1;
    bool WorldPickup()const{
        using A=VRContextUI::Action;
        return hint&&!hint->nativeCommand&&hint->key[0]==VRContextUI::Key::Grip&&
            (hint->primary==A::PickupWeapon||hint->primary==A::PickupItem||hint->primary==A::Collect);
    }
};
inline Prompt NearbyPrompt(const VRContextUI::Frame& hands,const VRContextUI::Hint& reload){
    using A=VRContextUI::Action;
    if(!hands.contextHints||hands.inventoryOpen||hands.menu.open||hands.reveal)return {};
    const auto forHand=[&](const VRContextUI::Hint& hint)->Prompt{
        if(hint.nativeCommand||hint.key[0]==VRContextUI::Key::Y||!PreviewHint(hint))return {};
        const int hand=hint.nativeOwner>=1&&hint.nativeOwner<=2?int(hint.nativeOwner)-1:HintHand(hint,hands.wrist);
        if(hand<0||!hands.wrist[hand].valid)return {};
        return {&hint,hand};
    };
    if(hands.nativeHint.primary==A::GrabShield)if(const auto prompt=forHand(hands.nativeHint);prompt.hint)return prompt;
    if(const auto* native=NativeActionPrompt(hands))return {native,0};
    if(reload.primary!=A::ReloadRight)if(const auto prompt=forHand(reload);prompt.hint)return prompt;
    for(const auto* hint:{&hands.hint,&hands.nativeHint})if(const auto prompt=forHand(*hint);prompt.hint)return prompt;
    return forHand(reload);
}
struct HelpGesture {
    unsigned since=0;bool looking=false;
    bool Tick(bool eligible,unsigned now){
        if(!eligible){looking=false;return false;}
        if(!looking||std::int32_t(now-since)<0){looking=true;since=now;}
        return now-since>=300;
    }
};
constexpr const wchar_t* ControlPrompt=L"Hold Y for actions";
inline bool ControlPromptAnchor(const VRContextUI::Wrist& wrist,float units,const float head[3],const float view[9],unsigned hand,Panel& out){
    Panel palm{};
    HandAnchor anchor{};
    if(hand!=1||!PalmPanel(wrist,units,head,view,palm)||!NearHand(wrist,head,view,units,0,0,anchor))return false;
    for(unsigned a=0;a<3;++a){out.right[a]=anchor.right[a];out.up[a]=anchor.up[a];out.normal[a]=-view[a];
        out.center[a]=wrist.position[a]+(out.right[a]*.04f-out.up[a]*.1025f)*units;}
    return true;
}
inline bool DevicePose(const VRContextUI::Wrist& wrist,float units,Panel& out){
    if(!wrist.valid||!ValidBasis(wrist.basis)||!Finite(wrist.position)||!std::isfinite(units)||units<=0)return false;
    for(unsigned a=0;a<3;++a){out.up[a]=wrist.basis[6+a];out.normal[a]=wrist.basis[a];
        out.center[a]=wrist.position[a]+.065f*units*out.up[a]+.055f*units*out.normal[a];}
    // Glacier's forward/up/right frame is reflected. A conventional up x
    // normal produced a horizontally mirrored display in the actual eye view.
    for(unsigned a=0;a<3;++a)out.right[a]=out.normal[(a+1)%3]*out.up[(a+2)%3]-out.normal[(a+2)%3]*out.up[(a+1)%3];
    return true;
}
// One target only. Brief dwell avoids flashing labels between adjacent items.
struct Dwell {
    std::uint32_t ref=0,since=0,command=0;VRContextUI::Action action=VRContextUI::Action::None;
    float Alpha(const VRContextUI::Hint& hint,std::uint32_t now){
        if(!hint.ref||hint.primary==VRContextUI::Action::None){ref=0;action=VRContextUI::Action::None;return 0;}
        if(ref!=hint.ref||action!=hint.primary||command!=hint.nativeCommand){ref=hint.ref;action=hint.primary;command=hint.nativeCommand;since=now;}
        const auto age=now-since;if(age<100)return 0;return std::min(1.f,(age-100)/120.f);
    }
};
// Visual persistence only. Dispatch always revalidates live native entries;
// a missed proximity sample must not blink the card or reset its dwell.
struct StableHint {
    VRContextUI::Hint shown{},pending{};std::uint32_t seen=0,since=0;
    static bool Same(const VRContextUI::Hint& a,const VRContextUI::Hint& b){return a.ref==b.ref&&a.primary==b.primary&&a.nativeCommand==b.nativeCommand&&a.nativeOwner==b.nativeOwner&&a.nativeEvent==b.nativeEvent;}
    VRContextUI::Hint Tick(const VRContextUI::Hint& next,std::uint32_t now,const float* displacement=nullptr){
        if(displacement&&Finite(displacement))for(unsigned a=0;a<3;++a){shown.position[a]+=displacement[a];pending.position[a]+=displacement[a];}
        const bool valid=next.ref&&next.primary!=VRContextUI::Action::None;
        if(valid&&Same(shown,next)){
            float position[3];std::memcpy(position,shown.position,sizeof(position));
            const float blend=std::min(1.f,float(now-seen)/70.f);
            const bool nearby=Distance2(position,next.position)<2500;
            shown=next;if(nearby)for(unsigned a=0;a<3;++a)shown.position[a]=position[a]+(next.position[a]-position[a])*blend;
            seen=now;pending={};return shown;
        }
        if(valid){if(!Same(pending,next)){pending=next;since=now;}else pending=next;
            if(!shown.ref||now-since>=100){shown=pending;seen=now;pending={};}}
        else pending={};
        // Clocks only advance in production; fixtures and a reset renderer
        // may start a new epoch without recreating thread-local objects.
        if(shown.ref&&std::int32_t(now-seen)<0){shown=valid?next:VRContextUI::Hint{};seen=now;pending={};}
        if(now-seen>220)shown={};return shown;
    }
};
}
