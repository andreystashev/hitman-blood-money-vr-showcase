#pragma once
#include "game_address.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string_view>

namespace NativeInventoryTexture {
struct Surface {
    float color[3]{1.f,1.f,1.f};
    float opacity=1.f;
    std::uint8_t alphaRef=0,sourceBlend=5,destBlend=6,cull=1;
    bool blend=false,alphaTest=false,writeDepth=true;
};
inline Surface PreviewSurface(Surface native){
    // The miniature uses one base-color pass. A cutout surface covers depth
    // wherever its mask passes, even if the world shader also enables blend.
    if(!native.blend||native.alphaTest){
        native.blend=false;
        native.writeDepth=true;
        native.opacity=1;
        native.cull=1; // Show the nearest surface for either native winding.
    }
    return native;
}

// The game owns the D3D9 texture. Borrow it on the render thread for the
// current draw, or keep the finished miniature in a mod-owned render target.
struct Texture {
    void* texture=nullptr;
    std::uint16_t width=0,height=0,id=0,slotIndex=0;
    std::uint8_t addressU=1,addressV=1;
    Surface surface{};
};

namespace Detail {
constexpr unsigned PoolSize=2048, SlotSize=0x44;

inline unsigned ColorPriority(std::string_view name){
    if(name.substr(0,3)=="gm_")name.remove_prefix(3);
    for(const char* auxiliary:{"normal","bump","detail","spec","env","reflect","mask","shadow","light",
                               "emissive","glow","occlusion","cube","noise","blend","height","dmap","depth","lut",
                               "parallax","translucency","anisomap","projection","refraction","mirror"})
        if(name.find(auxiliary)!=std::string_view::npos)return 0;
    for(const char* color:{"diffuse","albedo","basecolor","basecolour","base_color","base_colour","basemap","basetex"})
        if(name.find(color)!=std::string_view::npos)return 4;
    for(const char* color:{"color","colour","maintex","texturemap","color_map","colour_map"})
        if(name.find(color)!=std::string_view::npos)return 3;
    if(name=="texture"||name=="texture0"||name=="tex"||name=="tex0"||name=="map"||name=="map0")return 2;
    return 1;
}

template<class Reader> std::uintptr_t Renderer(std::uintptr_t exe,Reader read){
    const auto global=GameAddress::At(exe,0x4aca30);
    std::uintptr_t renderer=0;
    return exe&&global&&read(global,renderer)?renderer:0;
}

template<class Reader> std::uintptr_t Pool(std::uintptr_t renderer,Reader read){
    std::uintptr_t manager=0;
    return renderer&&read(renderer+0x14,manager)&&manager?manager+4:0;
}

template<class Reader> Texture Slot(std::uintptr_t pool,std::uintptr_t slot,Reader read){
    if(!pool||slot<=pool||slot-pool>=PoolSize*SlotSize||(slot-pool)%SlotSize)return {};
    unsigned char data[SlotSize]{};
    if(!read(slot,data))return {};
    Texture result{};
    std::uintptr_t texture=0;
    std::memcpy(&result.width,data,sizeof(result.width));
    std::memcpy(&result.height,data+2,sizeof(result.height));
    std::memcpy(&result.id,data+0x40,sizeof(result.id));
    std::memcpy(&texture,data+0x2c,sizeof(texture));
    if(!texture||!result.width||!result.height||result.width>8192||result.height>8192)return {};
    result.texture=reinterpret_cast<void*>(texture);
    result.slotIndex=std::uint16_t((slot-pool)/SlotSize);
    return result;
}

template<class Reader> bool RenderState(std::uintptr_t binder,Reader read,Surface& out){
    struct State {
        std::uint32_t blend,source,dest,writeDepth;
        float opacity;
        std::uint32_t alphaTest,alphaRef,cull;
    } state{};
    if(!read(binder+0x10,state)||state.blend>1||state.writeDepth>1||
       state.alphaTest>1||state.alphaRef>255||!std::isfinite(state.opacity)||state.opacity<0||state.opacity>1)return false;
    out.blend=state.blend!=0;
    out.alphaTest=state.alphaTest!=0;
    out.writeDepth=state.writeDepth!=0;
    out.alphaRef=std::uint8_t(state.alphaRef);
    if(state.cull>=1&&state.cull<=3)out.cull=std::uint8_t(state.cull);
    if(out.blend){
        out.opacity=state.opacity;
        if(state.source>=1&&state.source<=11&&state.dest>=1&&state.dest<=11){
            out.sourceBlend=std::uint8_t(state.source);
            out.destBlend=std::uint8_t(state.dest);
        }
    }
    return true;
}

template<class Reader> bool DiffuseColor(std::uintptr_t binder,Reader read,Surface& out){
    std::uintptr_t values=0;
    std::uint32_t count=0;
    float color[4]{};
    if(!read(binder+0x10,values)||!values||!read(binder+0x14,count)||count!=4||!read(values,color))return false;
    for(unsigned i=0;i<3;++i)if(!std::isfinite(color[i])||color[i]<0||color[i]>4)return false;
    for(unsigned i=0;i<3;++i)out.color[i]=color[i];
    return true;
}
}

template<class Reader> Texture Refresh(std::uintptr_t pool,std::uint16_t slotIndex,Reader read){
    if(!slotIndex||slotIndex>=Detail::PoolSize)return {};
    return Detail::Slot(pool,pool+slotIndex*Detail::SlotSize,read);
}

template<class Reader> Texture Resolve(std::uintptr_t exe,std::uint16_t materialId,std::uint16_t fallbackTextureId,Reader read){
    const auto renderer=Detail::Renderer(exe,read);
    const auto pool=Detail::Pool(renderer,read);
    if(!pool)return {};

    Texture best{};
    Surface surface{};
    unsigned priority=0;
    bool ambiguous=false,stateKnown=false,colorKnown=false;
    const auto withSurface=[&](Texture value){value.surface=surface;return value;};
    std::uintptr_t materials=0,instance=0;
    std::uint16_t actualMaterial=0;
    if(materialId<2048&&read(renderer+0x1c,materials)&&materials&&
       read(materials+0x20ac+materialId*4,instance)&&instance&&
       read(instance+0x58,actualMaterial)&&actualMaterial==materialId){
        // A material can repeat its color binder across several passes. Read
        // the authored sampler names so bump and reflection maps stay out.
        std::uintptr_t visited[18]{};
        unsigned layers=0;
        // Layer 1 supplies the base color. Other lists can represent lighting
        // or shadows, whose state must not override the base surface.
        for(unsigned pass=0;pass<18;++pass){
            const auto layer=pass==0?1u:pass==1?0u:pass;
            std::uintptr_t list=0,binders=0;
            std::uint32_t count=0;
            if(!read(instance+0x10+layer*4,list)||!list)continue;
            bool repeated=false;
            for(unsigned previous=0;previous<layers;++previous)repeated|=visited[previous]==list;
            if(repeated)continue;
            visited[layers++]=list;
            if(!read(list+4,count)||count>64||!read(list+8,binders)||!binders)continue;
            for(unsigned i=0;i<count;++i){
                std::uintptr_t binder=0,nameAt=0,slot=0;
                std::uint32_t type=0;
                char name[48]{};
                if(!read(binders+i*4,binder)||!binder||!read(binder+8,type)||(type!=0&&type!=2&&type!=5)||
                   !read(binder+4,nameAt)||!nameAt||!read(nameAt,name))continue;
                if(type==5&&!stateKnown&&std::string_view(name,11)=="RenderState"&&!name[11])
                    stateKnown=Detail::RenderState(binder,read,surface);
                if(type==0&&!colorKnown&&std::string_view(name,14)=="v4DiffuseColor"&&!name[14])
                    colorKnown=Detail::DiffuseColor(binder,read,surface);
                if(type!=2||!read(binder+0xc,slot))continue;
                unsigned len=0;
                for(;len<sizeof(name)&&name[len];++len)if(name[len]>='A'&&name[len]<='Z')name[len]+='a'-'A';
                if(!len||len==sizeof(name))continue;
                const auto rank=Detail::ColorPriority({name,len});
                if(!rank||rank<priority)continue;
                auto candidate=Detail::Slot(pool,slot,read);
                if(!candidate.texture)continue;
                if(rank==priority){ambiguous|=candidate.texture!=best.texture;continue;}
                std::uint32_t mode=0;
                if(read(binder+0x14,mode)&&mode>=1&&mode<=5)candidate.addressU=std::uint8_t(mode);
                if(read(binder+0x18,mode)&&mode>=1&&mode<=5)candidate.addressV=std::uint8_t(mode);
                best=candidate;priority=rank;ambiguous=false;
            }
            if(priority==4&&stateKnown)return withSurface(best);
        }
    }
    if(priority>=2)return withSurface(best);

    // SPrims stores a TEX slot directly for some stock geometry. Both index
    // ranges address the same pool. Slot zero is the engine's white fallback.
    if(fallbackTextureId<2*Detail::PoolSize){
        const auto index=fallbackTextureId%Detail::PoolSize;
        if(index){
            auto slot=pool+index*Detail::SlotSize;
            std::uintptr_t animation=0;
            if(read(slot+0x30,animation)&&animation){
                std::uint32_t count=0,first=0;
                if(!read(animation,count)||!count||!read(animation+4,first)||!first||first>=Detail::PoolSize)return withSurface({});
                slot=pool+first*Detail::SlotSize;
            }
            if(const auto fallback=Detail::Slot(pool,slot,read);fallback.texture)return withSurface(fallback);
        }
    }
    return withSurface(ambiguous?Texture{}:best);
}
}
