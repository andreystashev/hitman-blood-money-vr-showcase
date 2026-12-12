#pragma once
#include <cmath>
#include <algorithm>
namespace InteractionFocus {
constexpr float FloorPickupReachMeters=1.75f;
constexpr float WeaponPickupReachMeters=1.40f;
constexpr float WeaponPickupRadiusMeters=.14f;
constexpr float LowWeaponPickupRadiusMeters=.23f;

inline float WeaponAimRadius(float belowPalm,float down){
    // Blend in extra lateral reach only when both the target and the ray
    // are below the hand. Near hand level the narrow probe stays active.
    const float lower=std::clamp(std::min((belowPalm-.25f)*5.f,(down-.30f)*4.f),0.f,1.f);
    return WeaponPickupRadiusMeters+(LowWeaponPickupRadiusMeters-WeaponPickupRadiusMeters)*lower;
}

struct RayContact {float along=-1,side=0;};
// Closest point of the weapon's longitudinal axis to the forward ray. Test
// the full span, since a grip origin can be far from a pointed-at barrel.
inline RayContact WeaponRay(const float palm[3],const float forward[3],const float start[3],const float end[3],float reach){
    const float length=std::hypot(forward[0],forward[1],forward[2]);
    if(!std::isfinite(length)||length<.5f)return {};
    float offset[3]{},span[3]{},direction[3]{},along=0,axialSpan=0;
    for(unsigned a=0;a<3;++a){
        direction[a]=forward[a]/length;offset[a]=start[a]-palm[a];span[a]=end[a]-start[a];
        along+=offset[a]*direction[a];axialSpan+=span[a]*direction[a];
    }
    float first=0,last=1;
    if(std::fabs(axialSpan)>1e-6f){
        const float enter=-along/axialSpan,leave=(reach-along)/axialSpan;
        first=std::max(first,std::min(enter,leave));last=std::min(last,std::max(enter,leave));
        if(first>last)return {};
    }else if(along<0||along>reach)return {};
    float side[3]{},lateralSpan[3]{},dot=0,squared=0;
    for(unsigned a=0;a<3;++a){
        side[a]=offset[a]-direction[a]*along;lateralSpan[a]=span[a]-direction[a]*axialSpan;
        dot+=side[a]*lateralSpan[a];squared+=lateralSpan[a]*lateralSpan[a];
    }
    const float t=squared>1e-6f?std::clamp(-dot/squared,first,last):first;
    return {along+t*axialSpan,std::hypot(side[0]+t*lateralSpan[0],side[1]+t*lateralSpan[1],side[2]+t*lateralSpan[2])};
}
inline float WeaponScore(float distance,float gripDistance,RayContact aim,float rayHit,float reach,bool tracked,
                         float radius=WeaponPickupRadiusMeters){
    if(!std::isfinite(distance)||!std::isfinite(gripDistance)||distance>reach)return -1;
    // Overlapping boxes can both have zero surface distance. The actual
    // model position and ray alignment resolve which gun is in the palm.
    if(distance<=(tracked?.075f:.15f))
        return .45f*distance+.20f*std::min(.35f,gripDistance)+(aim.along>=0?.18f*std::min(.20f,aim.side):.025f);
    // Prefer the front surface if the ray crosses more than one weapon.
    // For assisted hits, the sideways miss decides between adjacent items.
    if(rayHit>=0)return .14f+.30f*rayHit+(aim.along>=0?.08f*std::min(.18f,aim.side):.0144f);
    if(aim.along>0&&aim.along<=reach&&aim.side<=radius)
        return .66f+.12f*aim.along+3.4f*aim.side;
    return -1;
}

// Ammunition is small and often on the floor. Use a generous hand cone,
// rather than the narrow precise-item ray; physical catching needs no aim.
template<class Vec>float AmmoScore(Vec origin,Vec forward,Vec point,float reach){
    const float x=point.x-origin.x,y=point.y-origin.y,z=point.z-origin.z;
    const float d=std::sqrt(x*x+y*y+z*z);if(!std::isfinite(d)||d>reach||reach<=0)return -1;
    if(d<=.4f)return d*.1f;
    const float n=std::sqrt(forward.x*forward.x+forward.y*forward.y+forward.z*forward.z);
    if(!std::isfinite(n)||n<.5f)return d;
    const float along=(x*forward.x+y*forward.y+z*forward.z)/n;
    const float side=std::sqrt(std::max(0.f,d*d-along*along));
    return along>=0&&side<=.18f+along*.45f?along+2.5f*side:-1.f;
}
// A floor target under the aiming hand wins over a supply pouch crossed on
// the way down. The same decision is shared by interaction and reload.
template<class Vec>bool PreferWorld(Vec hand,Vec aim,Vec item,float reach=1.6f){
    return item.y<hand.y-.20f&&AmmoScore(hand,aim,item,reach)>=0;
}
// Exact ray/OBB contact in the same units as its native transform. Testing
// only the point nearest the hand misses the far edge of a wide floor outfit.
inline bool RayBox(const float origin[3],const float forward[3],const float basis[9],const float position[3],
    const float center[3],const float extents[3],float reach,float hit[3]){
    const float length=std::sqrt(forward[0]*forward[0]+forward[1]*forward[1]+forward[2]*forward[2]);
    if(!std::isfinite(length)||length<.5f||!std::isfinite(reach)||reach<=0)return false;
    float enter=0,leave=reach;
    for(unsigned c=0;c<3;++c){float p=0,d=0;const auto* axis=basis+(2-c)*3;
        for(unsigned a=0;a<3;++a){p+=(origin[a]-position[a])*axis[a];d+=forward[a]/length*axis[a];}
        if(!std::isfinite(p)||!std::isfinite(d)||!std::isfinite(center[c])||!std::isfinite(extents[c])||extents[c]<0)return false;
        const float low=center[c]-extents[c],high=center[c]+extents[c];
        if(std::fabs(d)<1e-6f){if(p<low||p>high)return false;continue;}
        float first=(low-p)/d,last=(high-p)/d;if(first>last)std::swap(first,last);
        enter=std::max(enter,first);leave=std::min(leave,last);if(enter>leave)return false;
    }
    for(unsigned a=0;a<3;++a)hit[a]=origin[a]+forward[a]/length*enter;return true;
}
// Distance to the surface along a short, round probe. An expanded box gives
// a cheap rejection; the closest actual point rejects its square corners.
inline RayContact WeaponBox(const float origin[3],const float forward[3],const float basis[9],
    const float position[3],const float center[3],const float extents[3],float reach,float radius){
    const float expanded[]{extents[0]+radius,extents[1]+radius,extents[2]+radius};
    float hit[3]{};
    if(!RayBox(origin,forward,basis,position,center,expanded,reach,hit))return {};
    const float length=std::hypot(forward[0],forward[1],forward[2]);
    float point[3]{},direction[3]{};
    for(unsigned c=0;c<3;++c){
        point[c]=-center[c];
        for(unsigned a=0;a<3;++a){
            const float axis=basis[(2-c)*3+a];
            point[c]+=(origin[a]-position[a])*axis;
            direction[c]+=forward[a]*axis/length;
        }
    }
    const auto gap=[&](unsigned axis,float along){
        const float at=point[axis]+direction[axis]*along;
        return at-std::clamp(at,-extents[axis],extents[axis]);
    };
    float start=0,end=reach;
    // Squared distance to the box is convex along the probe. Bisect its
    // derivative to find the closest surface even for an oblique approach.
    for(unsigned i=0;i<12;++i){
        const float at=(start+end)*.5f;
        float slope=0;
        for(unsigned c=0;c<3;++c)slope+=gap(c,at)*direction[c];
        if(slope<0)start=at;else end=at;
    }
    if(start==0)return {}; // The only closest point is behind the palm.
    const float at=(start+end)*.5f;
    return {at,std::hypot(gap(0,at),gap(1,at),gap(2,at))};
}
template<class Vec> float Score(Vec origin,Vec forward,Vec point,float reach,bool directed=true){
    const float x=point.x-origin.x,y=point.y-origin.y,z=point.z-origin.z;
    const float distance=std::sqrt(x*x+y*y+z*z);
    if(!std::isfinite(distance)||!std::isfinite(reach)||reach<=0||distance>reach)return -1;
    if(!directed)return distance;
    const float length=std::sqrt(forward.x*forward.x+forward.y*forward.y+forward.z*forward.z);
    if(!std::isfinite(length)||length<.5f)return -1;
    if(distance<=std::min(.25f,reach*.3f))return distance*.2f;
    const float axial=(x*forward.x+y*forward.y+z*forward.z)/length;
    const float lateral=std::sqrt(std::max(0.f,distance*distance-axial*axial));
    if(axial<0||lateral>.045f+axial*.14f)return -1;
    return axial+8*lateral;
}
}
