#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace FirstPersonSleeveAsset {

inline constexpr unsigned Invalid=~0u;
inline constexpr unsigned MaxBones=26;

struct Shoulder {
    unsigned row=Invalid;
    float weight=0;
    bool Valid() const {return row!=Invalid&&weight>0;}
};

struct Asset {
    Shoulder side[2]{};
    bool Valid() const {return side[0].Valid()||side[1].Valid();}
};

struct Collar {
    unsigned spine=Invalid;
    unsigned collar[2]{Invalid,Invalid};
    bool Valid() const {return spine!=Invalid&&(collar[0]!=Invalid||collar[1]!=Invalid);}
};

namespace Detail {

struct Group {
    std::uint32_t floats, start;
};

struct Vertex {
    float position[3], weights[3];
    std::uint8_t rows[4], attributes[24];
};
static_assert(sizeof(Vertex)==52);

struct Bounds {
    float minX=std::numeric_limits<float>::infinity();
    float maxX=-std::numeric_limits<float>::infinity();
    float minY=std::numeric_limits<float>::infinity();
    float maxY=-std::numeric_limits<float>::infinity();
    void Add(float x,float y) {
        minX=std::min(minX,x);maxX=std::max(maxX,x);
        minY=std::min(minY,y);maxY=std::max(maxY,y);
    }
};

struct Influence {
    Bounds bounds;
    unsigned side=Invalid;
    unsigned points=0;
    float total=0, weakest=1, strongest=0;
    bool isolated=true;
    void Add(float x,float y,float weight) {
        ++points;total+=weight;
        weakest=std::min(weakest,weight);strongest=std::max(strongest,weight);
        bounds.Add(x,y);
    }
};

template<class Reader>
unsigned ReadPalette(std::uintptr_t groups,std::uint32_t count,unsigned boneCount,
                     unsigned bones[MaxBones],Reader read) {
    unsigned used=0;
    bool seen[256]{};
    for(unsigned i=0;i<count;++i) {
        Group run{};
        if(!read(groups+i*sizeof(Group),run)||!run.floats||run.floats%12||run.start%12)return 0;
        const auto first=run.start/12, length=run.floats/12;
        if(first>=boneCount||length>boneCount-first||length>MaxBones-used)return 0;
        for(unsigned j=first;j<first+length;++j) {
            if(seen[j])return 0;
            seen[j]=true;bones[used++]=j;
        }
    }
    return used;
}

inline bool ValidMesh(std::uintptr_t vertices,std::uint32_t count,std::uintptr_t groups,
                      std::uint32_t groupCount,std::uintptr_t model) {
    return vertices&&count>=6&&count<=8192&&groups&&groupCount&&groupCount<=MaxBones&&model&&
           vertices<=std::numeric_limits<std::uintptr_t>::max()-count*sizeof(Vertex);
}

inline bool ReadWeights(const Vertex& vertex,unsigned matrixCount,float weights[4],unsigned slots[4]) {
    float remaining=1;
    for(unsigned j=0;j<3;++j) {
        const float value=vertex.weights[j];
        if(!std::isfinite(value)||value<0||value>1)return false;
        remaining-=value;weights[j]=value;
    }
    if(remaining<-.002f)return false;
    weights[3]=std::max(0.f,remaining);
    for(unsigned j=0;j<4;++j) {
        if(weights[j]<=.0001f){slots[j]=Invalid;continue;}
        const auto row=vertex.rows[j];
        if(row%3||row/3>=matrixCount)return false;
        slots[j]=row/3;
        for(unsigned k=0;k<j;++k)if(slots[k]==slots[j]){
            weights[k]+=weights[j];slots[j]=Invalid;break;
        }
    }
    return true;
}

} // namespace Detail

// Groups enumerate bone matrices in the order the native uploader gives the
// compact palette to the skin shader. Each affine matrix occupies three rows.
// The immutable arm rig identifies shoulder auxiliaries even when a costume
// uses different global bone IDs. Only an isolated opening at the inner end
// of the sleeve can be moved safely without moving its cuff or hand.
template<class Reader>
Asset Inspect(std::uintptr_t vertices,std::uint32_t vertexCount,std::uintptr_t groups,
              std::uint32_t groupCount,std::uintptr_t model,Reader read) {
    if(!Detail::ValidMesh(vertices,vertexCount,groups,groupCount,model))return {};

    std::uint32_t bind=0,lookup=0,parents=0,boneCount=0;
    if(!read(model+4,bind)||!bind||!read(model+0xc,lookup)||!lookup||!read(model+0x10,parents)||!parents||
       !read(model+0x1fc,boneCount)||boneCount<8||boneCount>256)return {};
    unsigned palette[MaxBones]{};
    const auto matrixCount=Detail::ReadPalette(groups,groupCount,boneCount,palette,read);
    if(!matrixCount)return {};

    std::uint8_t upper[2]{},lower[2]{},wrist[2]{},clavicle[2]{};
    for(unsigned hand=0;hand<2;++hand) {
        if(!read(lookup+15+hand*6,upper[hand])||!read(lookup+16+hand*6,lower[hand])||
           !read(lookup+17+hand*6,wrist[hand]))return {};
        if(upper[hand]<boneCount&&!read(std::uintptr_t(parents)+upper[hand],clavicle[hand]))return {};
    }
    Detail::Influence influence[MaxBones]{};
    for(unsigned slot=0;slot<matrixCount;++slot) {
        const auto bone=palette[slot];
        std::uint8_t parent=0;
        if(!read(std::uintptr_t(parents)+bone,parent))return {};
        for(unsigned hand=0;hand<2;++hand) {
            if(upper[hand]<2||upper[hand]>=boneCount||lower[hand]>=boneCount||wrist[hand]>=boneCount||
               parent!=upper[hand]||bone==upper[hand]||bone==lower[hand]||bone==wrist[hand])continue;
            float offset[3]{},forearm[3]{};
            // Bind records hold a local quaternion and translation, 28 bytes
            // per joint. Sleeve openings sit near the upper-arm pivot.
            if(!read(std::uintptr_t(bind)+bone*28+16,offset)||
               !read(std::uintptr_t(bind)+lower[hand]*28+16,forearm))return {};
            const float distance=std::hypot(offset[0],offset[1],offset[2]);
            const float length=std::hypot(forearm[0],forearm[1],forearm[2]);
            if(std::isfinite(distance)&&std::isfinite(length)&&length>=10&&length<=60&&distance<=length*.35f)
                influence[slot].side=hand;
        }
    }

    Detail::Bounds sleeve[2];
    for(unsigned i=0;i<vertexCount;++i) {
        Detail::Vertex vertex{};
        if(!read(vertices+i*sizeof(vertex),vertex))return {};
        for(float component:vertex.position)if(!std::isfinite(component)||std::fabs(component)>1000)return {};
        const float x=std::fabs(vertex.position[0]),y=vertex.position[1];
        const unsigned hand=vertex.position[0]>0?0:1;
        if(x>=8)sleeve[hand].Add(x,y);

        float weights[4]{};
        unsigned slots[4]{};
        if(!Detail::ReadWeights(vertex,matrixCount,weights,slots))return {};
        for(unsigned j=0;j<4;++j) {
            if(slots[j]==Invalid)continue;
            auto& target=influence[slots[j]];
            if(target.side==Invalid)continue;
            // Keep the upper arm and adjoining clavicle seam together. A
            // point weighted to a forearm, the torso, or the other arm makes
            // this helper unsuitable even if its shoulder weight is large.
            for(unsigned k=0;k<4;++k)if(k!=j&&slots[k]!=Invalid) {
                const auto joint=palette[slots[k]];
                if(joint!=upper[hand]&&(clavicle[hand]<2||joint!=clavicle[hand]))target.isolated=false;
            }
            if(target.side!=hand||x<8)target.isolated=false;
            target.Add(x,y,weights[j]);
        }
    }

    Asset result{};
    bool ambiguous[2]{};
    for(unsigned slot=0;slot<matrixCount;++slot) {
        const auto& weight=influence[slot];
        if(weight.side==Invalid||!weight.isolated||weight.points<3||weight.weakest<.20f||
           weight.strongest>2.f*weight.weakest)continue;
        const auto hand=weight.side;
        const auto& bounds=sleeve[hand];
        const float width=bounds.maxX-bounds.minX,height=bounds.maxY-bounds.minY;
        if(width<12||height<12||weight.bounds.maxX>bounds.minX+.45f*width||
           weight.bounds.minY<bounds.maxY-.5f*height)continue;
        if(result.side[hand].Valid()){ambiguous[hand]=true;continue;}
        result.side[hand]={slot*3,weight.total/weight.points};
    }
    for(unsigned hand=0;hand<2;++hand)if(ambiguous[hand])result.side[hand]={};
    return result;
}

// Only chest material can keep its authored collar fixed to the upper spine.
// A separate face, neck or hat lacks the spine coverage beneath that collar.
// If a combined part includes skinning far above the collar, leave it native.
template<class Reader>
Collar InspectCollar(std::uintptr_t vertices,std::uint32_t vertexCount,std::uintptr_t groups,
                    std::uint32_t groupCount,std::uintptr_t model,Reader read) {
    if(!Detail::ValidMesh(vertices,vertexCount,groups,groupCount,model))return {};

    std::uint32_t bind=0,lookup=0,parents=0,boneCount=0;
    if(!read(model+4,bind)||!bind||!read(model+0xc,lookup)||!lookup||!read(model+0x10,parents)||!parents||
       !read(model+0x1fc,boneCount)||boneCount<8||boneCount>256)return {};
    unsigned palette[MaxBones]{};
    const auto matrixCount=Detail::ReadPalette(groups,groupCount,boneCount,palette,read);
    if(!matrixCount)return {};

    std::uint8_t spine=0,neck=0,head=0,neckParent=0,headParent=0;
    if(!read(lookup+3,spine)||!read(lookup+4,neck)||!read(lookup+5,head)||
       spine<2||neck<2||head<2||spine>=boneCount||neck>=boneCount||head>=boneCount||
       spine==neck||spine==head||neck==head||
       !read(std::uintptr_t(parents)+neck,neckParent)||neckParent!=spine||
       !read(std::uintptr_t(parents)+head,headParent)||headParent!=neck)return {};
    float neckOffset[3]{};
    if(!read(std::uintptr_t(bind)+neck*28+16,neckOffset))return {};
    const float chestToNeck=std::hypot(neckOffset[0],neckOffset[1],neckOffset[2]);
    if(!std::isfinite(chestToNeck)||chestToNeck<12||chestToNeck>45)return {};

    unsigned spineSlot=Invalid,collarSlots[2]{Invalid,Invalid};
    for(unsigned slot=0;slot<matrixCount;++slot) {
        if(palette[slot]==spine)spineSlot=slot;
        if(palette[slot]==neck)collarSlots[0]=slot;
        if(palette[slot]==head)collarSlots[1]=slot;
    }
    if(spineSlot==Invalid||collarSlots[0]==Invalid)return {};

    Detail::Bounds chestBounds,collarBounds;
    unsigned chestPoints=0,collarPoints[2]{};
    for(unsigned i=0;i<vertexCount;++i) {
        Detail::Vertex vertex{};
        if(!read(vertices+i*sizeof(vertex),vertex))return {};
        for(float component:vertex.position)if(!std::isfinite(component)||std::fabs(component)>1000)return {};
        const float x=std::fabs(vertex.position[0]),y=vertex.position[1];
        float weights[4]{};
        unsigned slots[4]{};
        if(!Detail::ReadWeights(vertex,matrixCount,weights,slots))return {};
        for(unsigned j=0;j<4;++j) {
            if(slots[j]==Invalid)continue;
            if(slots[j]==spineSlot&&weights[j]>.05f) {
                chestBounds.Add(x,y);
                ++chestPoints;
            }
            for(unsigned joint=0;joint<2;++joint)if(slots[j]==collarSlots[joint]) {
                collarBounds.Add(x,y);
                ++collarPoints[joint];
            }
        }
    }

    if(chestPoints<8||collarPoints[0]<3||collarBounds.maxX>.50f*chestToNeck||
       collarBounds.minY-chestBounds.minY<.45f*chestToNeck||
       collarBounds.maxY-collarBounds.minY>.60f*chestToNeck||
       collarBounds.maxY-chestBounds.maxY>.30f*chestToNeck)return {};
    Collar result;
    result.spine=spineSlot*3;
    result.collar[0]=collarSlots[0]*3;
    if(collarPoints[1])result.collar[1]=collarSlots[1]*3;
    return result;
}

} // namespace FirstPersonSleeveAsset
