#pragma once
#include <cstdint>
#include <atomic>
#include <type_traits>
#include "pickup_outline_bridge.hpp"
namespace PickupOutlineNative {
inline thread_local std::uint32_t object=0;
inline thread_local std::uintptr_t drawInstance=0;
inline thread_local const PickupOutlineBridge::Frame* selection=nullptr;
inline std::atomic<unsigned long> scopes{0},sources{0};
inline thread_local unsigned pendingScopes=0;
inline void FlushScopes(){
    if(!pendingScopes)return;
    scopes.fetch_add(pendingScopes,std::memory_order_relaxed);
    pendingScopes=0;
}
inline std::atomic<unsigned long> snapshotReads{0},snapshotReuses{0},snapshotInvalidations{0};
// Scene/player/reference are separate from generation: menus and a recenter
// can invalidate a selection while presentation (and generation) is stopped.
struct CacheKey {
    std::uint32_t generation=0,reference=0;
    std::uintptr_t scene=0,player=0;
    bool eligible=false;
    bool operator==(const CacheKey& other) const {
        return generation==other.generation&&reference==other.reference&&scene==other.scene&&
            player==other.player&&eligible==other.eligible;
    }
    bool Valid() const {return eligible&&reference&&scene&&player;}
};
using ReadCacheKey=CacheKey (*)();
// Only the selected items are frozen. This cache intentionally has no camera
// basis, eye offset, projection or view: those remain current at every draw.
class SnapshotCache {
    CacheKey previous{};
    PickupOutlineBridge::Frame frame{};
    bool initialized=false,available=false;
public:
    void Clear(){initialized=available=false;}
    template<class Reader,class Clock>
    const PickupOutlineBridge::Frame* Get(const CacheKey& key,Reader read,Clock now){
        if(!key.Valid()){
            if(initialized){++snapshotInvalidations;Clear();}
            return nullptr;
        }
        if(!initialized||!(key==previous)){
            if(initialized)++snapshotInvalidations;
            previous=key;initialized=true;frame={};++snapshotReads;
            available=read(frame)&&frame.bytes==sizeof(frame)&&frame.version==PickupOutlineBridge::Version&&
                frame.enabled&&(frame.color>>24)&&(frame.items[0].ref||frame.items[1].ref);
        }else ++snapshotReuses;
        // A blocked Present must not keep an old object selected indefinitely.
        // Negative results are cached too; polling every other corpse mesh is
        // precisely the work avoided by a per-render-frame snapshot.
        return available&&now()-frame.tick<=100?&frame:nullptr;
    }
};
// 476520 passes its third argument (entry+8C locator) to CreateInstance;
// 4715E0 stores it at instance+08. The factory stores the entry at +0C.
template<class Read> std::uint32_t Source(std::uintptr_t instance,Read read){
    std::uint32_t locator=0,result=0,back=0;
    if(!instance||!read(instance+8,locator)||!locator||!read(locator+0x60,result)||!result)return 0;
    return read(result+4,back)&&back==locator?result:0;
}
// Native locator's parent at +50 and owner at +60 share one readable span.
struct LocatorLink {
    std::uint32_t parent,padding[3],object;
};
static_assert(sizeof(LocatorLink)==20);
template<class Read,class IsTarget> std::uint32_t Find(std::uintptr_t instance,Read read,IsTarget isTarget){
    std::uint32_t locator=0;
    if(!instance||!read(instance+8,locator))return 0;
    // Optics and attachments can have their own child geometry under the item.
    for(unsigned n=0;locator&&n<16;++n){
        std::uint32_t object=0,back=0,parent=0;
        bool haveLink=false;
        if constexpr(std::is_invocable_r_v<bool,Read,std::uintptr_t,LocatorLink&>){
            LocatorLink link{};
            haveLink=read(locator+0x50,link);
            if(haveLink){object=link.object;parent=link.parent;}
        }
        if(!haveLink&&!read(locator+0x60,object))return 0;
        if(object&&isTarget(object)&&read(object+4,back)&&back==locator)return object;
        if((!haveLink&&!read(locator+0x50,parent))||parent==locator)return 0;
        locator=parent;
    }
    return 0;
}
template<class Read> std::uint32_t Match(std::uintptr_t instance,const std::uint32_t targets[2],Read read){
    return Find(instance,read,[&](std::uint32_t object){return object==targets[0]||object==targets[1];});
}
struct Scope {
    std::uint32_t previous=object;
    std::uintptr_t previousInstance=drawInstance;
    const PickupOutlineBridge::Frame* previousSelection=selection;
    explicit Scope(std::uint32_t source,std::uintptr_t instance=0,const PickupOutlineBridge::Frame* frame=nullptr){
        object=source;drawInstance=instance;selection=frame;
        // Draw identity is shared by models that still need depth and pose
        // correction when the outline is disabled. Accumulate diagnostic
        // counts on the rendering thread and publish them at eye boundaries.
        if(++pendingScopes==256)FlushScopes();
        if(source)++sources;
    }
    ~Scope(){object=previous;drawInstance=previousInstance;selection=previousSelection;}
};
// The batch's vertices already contain the queued world transform.
struct PackPose {
    float queued[12]{},current[12]{};
    bool changed=false;

    void Apply(float (&registers)[7][4]) const {
        double rotation[3][3]{};
        for(unsigned a=0;a<3;++a)for(unsigned b=0;b<3;++b)
            for(unsigned axis=0;axis<3;++axis)
                rotation[a][b]+=double(current[axis*3+a])*queued[axis*3+b];

        for(unsigned row=0;row<4;++row){
            const double old[]{registers[row][0],registers[row][1],registers[row][2]};
            double offset=registers[row][3];
            for(unsigned a=0;a<3;++a)offset+=old[a]*current[9+a];
            for(unsigned b=0;b<3;++b){
                double coefficient=0;
                for(unsigned a=0;a<3;++a)coefficient+=old[a]*rotation[a][b];
                registers[row][b]=float(coefficient);
                offset-=coefficient*queued[9+b];
            }
            registers[row][3]=float(offset);
        }

        // The shader also measures view direction and fog from an eye
        // position. Express it in the same queued space as its vertices.
        const double eye[]{double(registers[6][0])-current[9],double(registers[6][1])-current[10],
            double(registers[6][2])-current[11]};
        for(unsigned b=0;b<3;++b){
            double point=queued[9+b];
            for(unsigned a=0;a<3;++a)point+=eye[a]*rotation[a][b];
            registers[6][b]=float(point);
        }
    }
};
// Populated only while the native renderer is drawing one held ammo box.
struct PackIndices {
    const void* buffer=nullptr;
    const std::uint32_t* data=nullptr;
    unsigned start=0,count=0;
    PackPose pose{};
};
inline thread_local PackIndices packIndices;
using ReadHeldPack=std::uint32_t (*)();
bool Install(ReadCacheKey read=nullptr,ReadHeldPack heldPack=nullptr);
}
