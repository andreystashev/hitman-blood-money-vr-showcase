#include "native_wrist_hud.hpp"
#include "game_address.hpp"
#include "native_inventory_mesh.hpp"
#include "native_inventory_texture.hpp"
#include "../interaction/src/item_policy.hpp"
#include "vr_context_ui_logic.hpp"
#include "vr_context_ui_labels.hpp"
#include "MinHook.h"
#include <d3d9.h>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <vector>

namespace NativeWristHud {
namespace {
constexpr unsigned OsdDrawRva = 0x262490;
constexpr unsigned QuadRva = 0x75370;
constexpr unsigned AmmoDrawRva = 0x26E790;
constexpr unsigned WeaponDisplayTableRva = 0x3A166C;
constexpr unsigned FontTableRva = 0x37E55C;
constexpr unsigned FontDrawRva = 0x14F210;
constexpr unsigned FontTextRva = 0x155650;
constexpr unsigned WeaponFontTextRva = 0x1515B0;
constexpr unsigned FontMeasureRva = 0x155720;
constexpr unsigned FontAlphaRva = 0x14F460;
constexpr unsigned BitmapTableRva = 0x380094;
constexpr unsigned BitmapAlphaRva = 0x14EED0;
constexpr unsigned ReleaseTextureRva = 0x14FF90;
constexpr unsigned ActionDrawRva = 0x26B130;
constexpr unsigned ActionLayoutRva = 0x26B460;
constexpr unsigned ActionTableRva = 0x3A13B4;
constexpr unsigned WeaponIconIndexRva = 0x249440;
constexpr float IdentityBasis[]{0,0,1,0,1,0,1,0,0};
constexpr float ActionRowPitch = 16.f, ActionRowGap = 2.f, ActionKeyWidth = 16.f;
constexpr float WeaponIconMaxWidth = 148.f, WeaponIconMaxHeight = 62.f;

using OsdDraw = bool (__thiscall*)(void*, void*, void*);
using Quad = std::uintptr_t (__thiscall*)(void*, unsigned, const void*, const float*, const float*,
                                          unsigned, unsigned, unsigned);
using AmmoDraw = void (__thiscall*)(void*, void*, void*, const float*, const float*);
using FontDraw = void (__thiscall*)(void*, void*, void*, const float*, const float*);
using FontText = void (__thiscall*)(void*, const char*);
using FontMeasure = int (__thiscall*)(void*, const char*, unsigned);
using FontAlpha = void (__thiscall*)(void*, unsigned);
using ReleaseTexture = void (__thiscall*)(void*, unsigned);

std::uintptr_t exe = 0;
OsdDraw originalOsd = nullptr;
Quad originalQuad = nullptr;
AmmoDraw originalAmmo = nullptr;
FontDraw originalFont = nullptr;
ReleaseTexture originalReleaseTexture = nullptr;
ReadView readView = nullptr;
ReadSubtitlePlacement readSubtitlePlacement = nullptr;

template<class T> bool Read(std::uintptr_t address, T& value) {
    SIZE_T got = 0;
    return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(address),
                                        &value, sizeof(value), &got) && got == sizeof(value);
}

std::uintptr_t At(unsigned rva) { return GameAddress::At(exe, rva); }

struct Canvas {
    // ZOSD::Draw initializes this transform from its actual viewport.
    float origin[3], scale[4], width, height;

    bool Valid() const {
        return std::isfinite(width) && std::isfinite(height) && width >= 320 && width <= 16384 &&
            height >= 200 && height <= 16384 && VRContextUILogic::Finite(origin) &&
            std::fabs(origin[2] - 10.f) < .01f && VRContextUILogic::Finite(scale, 4) &&
            scale[0] > .00001f && scale[0] < .2f && scale[1] > .00001f && scale[1] < .2f &&
            scale[2] == scale[0] && scale[3] == -scale[1];
    }

    void ToView(float x, float y, float (&out)[3]) const {
        out[0] = origin[0] + x * scale[2];
        out[1] = origin[1] + y * scale[3];
        out[2] = origin[2];
    }
    float SnapY(float y) const {
        return origin[1]-(std::floor((origin[1]-y)/scale[1])+.5f)*scale[1];
    }
};

using SpriteBox=std::array<float,10>;
// The colored health and tension quads carry their own dimensions and vertex
// colors. They are larger than the compact rectangles used for bitmap glyphs.
struct MeterQuad {
    SpriteBox fields;
    std::uint32_t geometry[13];
    float width,height;
    std::uint32_t colors[4];
};
static_assert(sizeof(MeterQuad)==0x74 && offsetof(MeterQuad,width)==0x5C);

struct Sprite {
    unsigned texture=0,mode=0,count=0,flags=0;
    const void* shape=nullptr;
    float basis[9]{},position[3]{};
    bool ammoText=false,meter=false;
};
struct SpriteBounds {
    float left=INFINITY,right=-INFINITY,bottom=INFINITY,top=-INFINITY;
    bool Valid() const {return left<=right&&bottom<=top;}
    void Add(float x,float y){left=std::min(left,x);right=std::max(right,x);bottom=std::min(bottom,y);top=std::max(top,y);}
};
struct Sprites {
    std::array<Sprite,12> items{};
    unsigned count=0;
};
struct PixelRect {
    float left=0,top=0,right=0,bottom=0;
    bool Valid()const{return left<right&&top<bottom;}
};
float ActionMenuOffsetX(const PixelRect& menu,const PixelRect& caption,float width,float margin){
    if(!caption.Valid()||caption.right+margin<=menu.left||caption.left>=menu.right+margin||
       caption.bottom+margin<=menu.top||caption.top>=menu.bottom+margin)return 0.f;
    // Keep the caption anchored to the wheel and put the menu beside it.
    const float toRight=caption.right+margin-menu.left;
    if(menu.right+toRight<=width-margin)return toRight;
    const float toLeft=caption.left-margin-menu.right;
    return menu.left+toLeft>=margin?toLeft:0.f;
}
enum class KeyPart {None,Plate,Shadow,Face};
struct CaptionMesh;
struct Pass {
    View view;
    std::uintptr_t osd = 0, ammoWidget = 0, vitalsBackground = 0;
    void* renderer = nullptr;
    void* camera = nullptr;
    unsigned drawn = 0;
    std::uintptr_t menuFonts[2]{};
    std::uintptr_t weaponFonts[4]{};
    const char (*menuLabels)[640] = nullptr;
    unsigned menuRow = 0, menuRows = 0, menuTextQuads = 0;
    bool expandedAction=false;
    KeyPart keyPart=KeyPart::None;
    Sprites keyPlate,keyShadow,keyFace;
    const char* promptKey=nullptr;float keyScale=1;
    float menuScale = 1.f, menuOrigin[3]{};
    float menuLeft=0,menuTop=0,vitalsLeft=0;
    PixelRect captionPixels{};
    CaptionMesh* captionMesh=nullptr;
    SpriteBounds rowInk[VRContextUI::VisibleActions]{};
    bool captureHealth=false,captureSelector=false,faceGlyph=false;
    Sprites health,selector;
    Sprites* weapon=nullptr;
    Sprites* subtitleBatch=nullptr;
    std::uintptr_t subtitleFonts[2]{};
    struct SubtitlePose {float basis[9]{},position[3]{};bool seen=false;} subtitlePoses[2];
    bool captureAmmoText=false;
};
thread_local Pass* current = nullptr;
thread_local unsigned submittedFrame = 0, submitted = 0;

// The renderer copies the pose immediately, but its queued sprite borrows
// the shape pointer and texture handle until flush. ZLINEOBJ::SetText
// releases both, so the overlay keeps its own geometry and defers those
// releases until the native eye has been drawn.
struct QueuedGlyphs {
    using Box = SpriteBox;
    struct Shape {
        unsigned count, mode;
        Box* boxes;
    };
    static_assert(sizeof(Shape) == 12 && sizeof(Box) == 40);
    unsigned frame = 0, shapeCount = 0, boxCount = 0, meterCount = 0;
    Shape shapes[512];
    Box boxes[4096];
    MeterQuad meters[16];
    unsigned textures[4096];
    unsigned textureCount = 0;

    bool DeferRelease(unsigned texture) {
        if (textureCount == std::size(textures)) return false;
        textures[textureCount++] = texture;
        return true;
    }

    void RetireTextures() {
        // The verified native release method only uses the texture handle.
        for (unsigned i = 0; i < textureCount; ++i)
            originalReleaseTexture(nullptr, textures[i]);
        textureCount = 0;
    }

    Shape* Copy(const void* source, bool meter=false) {
        Shape next{};
        if (!Read(reinterpret_cast<std::uintptr_t>(source), next) || !next.count || !next.boxes ||
            shapeCount == std::size(shapes)) return nullptr;
        if (meter) {
            if (next.count != 1 || meterCount == std::size(meters) ||
                !Read(reinterpret_cast<std::uintptr_t>(next.boxes), meters[meterCount])) return nullptr;
            next.boxes = &meters[meterCount++].fields;
        } else {
            if (next.count > std::size(boxes) - boxCount) return nullptr;
            auto* destination = boxes + boxCount;
            const auto bytes = next.count * sizeof(Box);
            SIZE_T copied = 0;
            if (!ReadProcessMemory(GetCurrentProcess(), next.boxes, destination, bytes, &copied) || copied != bytes)
                return nullptr;
            next.boxes = destination;
            boxCount += next.count;
        }
        shapes[shapeCount] = next;
        return &shapes[shapeCount++];
    }
};
thread_local QueuedGlyphs glyphHistory[4]{};

QueuedGlyphs& Glyphs(unsigned frame) {
    auto& shapes = glyphHistory[frame % std::size(glyphHistory)];
    if (shapes.frame != frame) {
        shapes.RetireTextures();
        shapes.frame = frame;
        shapes.shapeCount = shapes.boxCount = shapes.meterCount = 0;
    }
    return shapes;
}

void SpriteBoundsAtDepth(SpriteBounds& bounds,const Sprite& sprite,float depth) {
    const auto* shape=static_cast<const QueuedGlyphs::Shape*>(sprite.shape);
    if(!shape||sprite.meter||sprite.position[2]<=0) return;
    const float scale=depth/sprite.position[2];
    for(unsigned i=0;i<shape->count;++i){
        const auto& box=shape->boxes[i];
        for(float x:{box[0]-box[7]*.5f,box[0]+box[7]*.5f})for(float y:{box[1]-box[8]*.5f,box[1]+box[8]*.5f}){
            bounds.Add(scale*(sprite.position[0]+x*sprite.basis[6]+y*sprite.basis[3]),
                       scale*(sprite.position[1]+x*sprite.basis[7]+y*sprite.basis[4]));
        }
    }
}
SpriteBounds Bounds(const Sprites& sprites,float depth) {
    SpriteBounds bounds;
    for(unsigned i=0;i<sprites.count;++i)SpriteBoundsAtDepth(bounds,sprites.items[i],depth);
    return bounds;
}
std::uint16_t CaptionAtlasSlot(unsigned handle){
    // ZWINOBJ supplies a sprite-holder handle, not a texture index.
    constexpr unsigned primitiveCount=0xa000;
    constexpr unsigned slots=NativeInventoryTexture::Detail::PoolSize;
    const auto table=At(NativeInventoryMesh::Detail::PrimitiveTableRva);
    std::uintptr_t holder=0;
    std::uint16_t kindAndTexture[2]{};
    if(!table||!handle||handle>=primitiveCount||!Read(table+4*handle,holder)||!holder||
       !Read(holder+2,kindAndTexture)||kindAndTexture[0]!=2||kindAndTexture[1]>=2*slots)return 0;
    return std::uint16_t(kindAndTexture[1]%slots);
}

// Keep the game's atlas and glyph geometry, then draw the caption over the
// inventory previews in the final eye. A missed OSD draw can reuse this mesh.
std::array<float,2> CaptionUv(const SpriteBox& box,unsigned corner){
    // SGeomBox stores the two U coordinates, then V bottom and V top.
    return {box[corner&1?4:3],box[corner&2?5:6]};
}
struct CaptionVertex {
    float x,y,z,rhw;
    DWORD color;
    float u,v;
};
struct CaptionMesh {
    struct Draw {
        IDirect3DBaseTexture9* texture;
        unsigned id,first,count;
        bool foreground;
    };
    struct Layout {
        std::uintptr_t font=0;
        std::uint32_t serial=0,ref=0;
        float pixelSize[2]{},shift[2]{},scale=0;
        bool grip=false;
        char text[640]{};
    } layout;
    std::vector<CaptionVertex> vertices;
    std::vector<Draw> draws;
    std::uintptr_t pool=0;
    float origin[2]{};
    bool face=false,complete=true;

    CaptionMesh()=default;
    CaptionMesh(const CaptionMesh&)=delete;
    CaptionMesh& operator=(const CaptionMesh&)=delete;
    ~CaptionMesh(){Clear();}
    void Clear(){
        for(auto& draw:draws)draw.texture->Release();
        draws.clear();vertices.clear();layout.ref=0;face=false;complete=true;
    }

    bool Append(const Sprite& sprite,const float* basis,const float* position,bool white=false){
        const auto* shape=static_cast<const QueuedGlyphs::Shape*>(sprite.shape);
        if(!shape||!shape->count||!shape->boxes||shape->count>640)return false;
        const auto id=sprite.texture;
        if(draws.empty()||draws.back().id!=id||draws.back().foreground!=white){
            const auto entry=NativeInventoryTexture::Refresh(pool,CaptionAtlasSlot(id),[](auto address,auto& value){return Read(address,value);});
            auto* texture=static_cast<IDirect3DBaseTexture9*>(entry.texture);
            if(!texture||texture->GetType()!=D3DRTYPE_TEXTURE)return false;
            texture->AddRef();
            draws.push_back({texture,id,unsigned(vertices.size()),0,white});
        }
        constexpr unsigned triangles[]{0,1,2,2,1,3};
        for(unsigned i=0;i<shape->count;++i){
            const auto& box=shape->boxes[i];
            DWORD color=0xffffffff;
            if(!white)std::memcpy(&color,&box[9],sizeof(color));
            for(const auto corner:triangles){
                const auto uv=CaptionUv(box,corner);
                const float x=box[0]+(corner&1?+.5f:-.5f)*box[7];
                const float y=box[1]+(corner&2?-.5f:+.5f)*box[8];
                vertices.push_back({
                    (position[0]+x*basis[6]+y*basis[3]-origin[0])/layout.pixelSize[0],
                    (origin[1]-position[1]-x*basis[7]-y*basis[4])/layout.pixelSize[1],
                    0.f,1.f,color,uv[0],uv[1]});
            }
            draws.back().count+=6;
        }
        return true;
    }
};
thread_local CaptionMesh wheelCaption,buildingCaption;

std::uintptr_t DrawSprite(Pass& pass,const Sprite& sprite,float depth,const float from[2],const float to[2],float xScale,float yScale) {
    if(sprite.position[2]<=0) return 0;
    const float ratio=depth/sprite.position[2];
    float basis[9];std::memcpy(basis,sprite.basis,sizeof(basis));
    if (sprite.meter) {
        const auto* shape=static_cast<const QueuedGlyphs::Shape*>(sprite.shape);
        auto& quad=*reinterpret_cast<MeterQuad*>(shape->boxes);
        // The renderer sizes these quads from the geometry itself.
        quad.width*=ratio*xScale;
        quad.height*=ratio*yScale;
    } else {
        for(unsigned i=3;i<9;++i) basis[i]*=ratio*(i%3==0?xScale:i%3==1?yScale:1.f);
    }
    const float pos[]{to[0]+(sprite.position[0]*ratio-from[0])*xScale,
                      to[1]+(sprite.position[1]*ratio-from[1])*yScale,depth};
    if(pass.captionMesh){
        auto& mesh=*pass.captionMesh;
        const bool drawn=mesh.Append(sprite,basis,pos,pass.faceGlyph);
        if(pass.faceGlyph){mesh.face|=drawn;mesh.complete&=drawn;}
        return drawn?1u:0u;
    }
    return originalQuad(pass.renderer,sprite.texture,sprite.shape,basis,pos,sprite.mode,sprite.count,sprite.flags);
}

void __fastcall ReleaseWidgetTexture(void* widget, void*, unsigned texture) {
    const auto id = reinterpret_cast<std::uintptr_t>(widget);
    if (current && id) {
        const auto& fonts = current->weaponFonts;
        if ((id == current->menuFonts[0] || id == current->menuFonts[1] ||
             id == current->subtitleFonts[0] || id == current->subtitleFonts[1] ||
             std::find(std::begin(fonts), std::end(fonts), id) != std::end(fonts)) &&
            Glyphs(current->view.frame).DeferRelease(texture)) return;
    }
    originalReleaseTexture(widget, texture);
}

bool ScreenPoint(const Pass& pass,const Canvas& canvas,const float* world,bool wrist,float (&pixel)[2][2]){
    if(!pass.view.projection.Project(world,pass.view.ui.units,wrist,pixel))return false;
    for(auto& eye:pixel){eye[0]*=canvas.width;eye[1]*=canvas.height;}
    return true;
}

bool Anchor(const Pass& pass, const Canvas& canvas, unsigned hand, float side, float up, float (&pixel)[2][2]) {
    const auto& wrist = pass.view.ui.wrist[hand];
    if (!wrist.valid || !VRContextUILogic::Finite(wrist.position)) return false;
    if (!VRContextUILogic::Finite(pass.view.right) || !VRContextUILogic::Finite(pass.view.up)) return false;
    float world[3];
    for (unsigned axis = 0; axis < 3; ++axis)
        world[axis] = wrist.position[axis] +
            (pass.view.right[axis] * side + pass.view.up[axis] * up) * pass.view.ui.units;
    return ScreenPoint(pass,canvas,world,true,pixel);
}

bool IsVitals(std::uintptr_t caller) {
    // Normal health, tutorial health, held overlay health, and live tension fill.
    return caller == At(0x26287B) || caller == At(0x262BD8) ||
           caller == At(0x262CB8) || caller == At(0x261A18);
}

__attribute__((noinline)) std::uintptr_t __fastcall SubmitQuad(void* renderer, void*, unsigned texture,
    const void* shape, const float* basis, const float* position, unsigned mode, unsigned count, unsigned flags) {
    const auto caller = reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    auto* pass = current;
    if(pass&&pass->subtitleBatch&&renderer==pass->renderer&&shape&&basis&&position){
        auto& batch=*pass->subtitleBatch;
        if(batch.count<batch.items.size()){
            Sprite sprite{texture,mode,count,flags,Glyphs(pass->view.frame).Copy(shape)};
            std::memcpy(sprite.basis,basis,sizeof(sprite.basis));
            std::memcpy(sprite.position,position,sizeof(sprite.position));
            if(sprite.shape)batch.items[batch.count++]=sprite;
        }
        return 0;
    }
    const bool wrist=pass&&pass->view.wristHud&&renderer==pass->renderer;
    const bool meter=wrist&&IsVitals(caller);
    if (wrist &&
        (pass->menuLabels||pass->captureHealth||pass->weapon||meter) && basis && position) {
        Sprite sprite{texture,mode,count,flags,shape};
        std::memcpy(sprite.basis,basis,sizeof(sprite.basis));
        std::memcpy(sprite.position,position,sizeof(sprite.position));
        const bool health=pass->captureHealth||meter;
        if (pass->captureSelector||health||pass->weapon) {
            auto& batch=pass->weapon?*pass->weapon:health?pass->health:pass->selector;
            if ((pass->weapon||pass->view.ui.menu.open) && batch.count<batch.items.size()) {
                sprite.shape=Glyphs(pass->view.frame).Copy(shape,meter);
                sprite.ammoText=pass->captureAmmoText;
                sprite.meter=meter;
                if(sprite.shape)batch.items[batch.count++]=sprite;
            }
            return 0;
        }
        if (pass->menuLabels) {
            const bool text = caller == At(0x15060B);
            if(text||pass->keyPart!=KeyPart::None)sprite.shape=Glyphs(pass->view.frame).Copy(shape);
            if(!sprite.shape) return 0;
            if(pass->keyPart!=KeyPart::None){
                auto& batch=pass->keyPart==KeyPart::Plate?pass->keyPlate:
                    pass->keyPart==KeyPart::Face?pass->keyFace:pass->keyShadow;
                if(batch.count<batch.items.size())batch.items[batch.count++]=sprite;
                return 0;
            }
            const auto result=DrawSprite(*pass,sprite,pass->menuOrigin[2],pass->menuOrigin,pass->menuOrigin,pass->menuScale,pass->menuScale);
            if (result && text && pass->menuRow < pass->menuRows) {
                ++pass->menuTextQuads;
                if(pass->faceGlyph)SpriteBoundsAtDepth(pass->rowInk[pass->menuRow],sprite,pass->menuOrigin[2]);
            }
            return result;
        }
    }
    // These are the game's own desktop weapon silhouette calls for this OSD.
    if(wrist&&(caller==At(0x262929)||caller==At(0x262B52)))return 0;
    return originalQuad(renderer, texture, shape, basis, position, mode, count, flags);
}

void __fastcall DrawAmmo(void* widget, void*, void* renderer, void* camera, const float* basis, const float* position) {
    // VR submits the per-hand counts with the final eye overlays.
    if (current && current->renderer == renderer && current->ammoWidget == reinterpret_cast<std::uintptr_t>(widget)) return;
    originalAmmo(widget, renderer, camera, basis, position);
}

__attribute__((noinline)) void __fastcall DrawFont(void* font, void*, void* renderer, void* camera,
                                                   const float* basis, const float* position) {
    const auto caller = reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    auto* pass = current;
    if(pass&&renderer==pass->renderer){
        const auto widget=reinterpret_cast<std::uintptr_t>(font);
        if(widget&&basis&&position&&(widget==pass->subtitleFonts[0]||widget==pass->subtitleFonts[1])){
            auto& pose=pass->subtitlePoses[widget==pass->subtitleFonts[1]];
            std::memcpy(pose.basis,basis,sizeof(pose.basis));
            std::memcpy(pose.position,position,sizeof(pose.position));
            pose.seen=true;
            return;
        }
        // Desktop G weapon-discard panel. Physical release owns this action
        // and the held weapon already has its local HUD card.
        const auto discard=At(0x269610),discardEnd=At(0x269757);
        if(pass->view.wristHud&&discard&&discardEnd&&caller>=discard&&caller<=discardEnd)return;
    }
    if (pass && pass->weapon && renderer == pass->renderer) {
        const auto id = reinterpret_cast<std::uintptr_t>(font);
        // The weapon panel only borrows the native name and ammo glyphs.
        const auto& fonts=pass->weaponFonts;
        if (std::find(std::begin(fonts),std::end(fonts),id)==std::end(fonts)) return;
        pass->captureAmmoText=id==pass->weaponFonts[2]||id==pass->weaponFonts[3];
        originalFont(font, renderer, camera, basis, position);
        pass->captureAmmoText=false;
        return;
    }
    if(pass&&renderer==pass->renderer&&pass->menuLabels&&
       (caller==At(0x26B1A5)||caller==At(0x26B1C7))){
        pass->keyPart=KeyPart::Plate;
        originalFont(font,renderer,camera,basis,position);
        pass->keyPart=KeyPart::None;
        return;
    }
    if (pass && renderer == pass->renderer && pass->menuLabels &&
        (caller == At(0x26B206) || caller == At(0x26B245))) {
        // Both forms keep the same stock button plate and VR binding.
        reinterpret_cast<FontText>(At(FontTextRva))(font,pass->promptKey);
        pass->keyPart=caller==At(0x26B245)?KeyPart::Face:KeyPart::Shadow;
        originalFont(font,renderer,camera,basis,position);
        pass->keyPart=KeyPart::None;
        return;
    }
    if (pass && renderer == pass->renderer && pass->menuLabels && caller == At(0x26B3F1)) {
        if(!pass->expandedAction)return;
        pass->captureSelector=true;
        originalFont(font,renderer,camera,basis,position);
        pass->captureSelector=false;
        return;
    }
    if (pass && renderer == pass->renderer &&
        (reinterpret_cast<std::uintptr_t>(font) == pass->menuFonts[0] ||
         reinterpret_cast<std::uintptr_t>(font) == pass->menuFonts[1])) {
        const bool face = caller == At(0x26B322)||caller == At(0x26B39D), shadow = caller == At(0x26B35E)||caller == At(0x26B3D5);
        if (pass->menuLabels && (face || shadow)) {
            if (pass->menuRow >= pass->menuRows) return;
            const auto* text = pass->menuLabels[pass->menuRow];
            if (*text) {
                reinterpret_cast<FontText>(At(FontTextRva))(font, text);
                pass->faceGlyph=face;
                originalFont(font, renderer, camera, basis, position);
                pass->faceGlyph=false;
            }
            if (shadow) ++pass->menuRow;
        }
        return;
    }
    if (pass && renderer == pass->renderer && reinterpret_cast<std::uintptr_t>(font) == pass->vitalsBackground &&
        (caller == At(0x262777) || caller == At(0x262B73))) {
        if (pass->view.ui.menu.open) {
            pass->captureHealth=true;
            originalFont(font,renderer,camera,basis,position);
            pass->captureHealth=false;
        }
        return;
    }
    originalFont(font, renderer, camera, basis, position);
}

struct Font {
    enum class Kind { Action, Weapon };
    std::uintptr_t object = 0;
    FontText setText = nullptr;
    unsigned char alpha = 0;
    char saved[641]{};

    bool Resolve(std::uintptr_t source,Kind kind) {
        const bool weapon=kind==Kind::Weapon;
        std::uintptr_t table = 0, draw = 0, set = 0, caption = 0;
        const auto setter = At(weapon?WeaponFontTextRva:FontTextRva);
        std::uintptr_t setAlpha = 0;
        if (!source || !setter || !Read(source, table) || !table ||
            (!weapon && table != At(FontTableRva)) ||
            !Read(table + 0x1E4, draw) || draw != At(FontDrawRva) ||
            !Read(table + 0x240, set) || set != setter ||
            !Read(table + 0x214, setAlpha) || setAlpha != At(FontAlphaRva) ||
            !Read(source + 0x82, alpha) || !Read(source + (weapon?0x90:0xA0), caption)) return false;
        saved[0]=0;
        if (caption) {
            static const auto pageSize=[] {
                SYSTEM_INFO system{};
                GetSystemInfo(&system);
                return system.dwPageSize;
            }();
            // A short caption at the end of a page must leave the next page
            // alone. Only cross the boundary if the text actually continues.
            const auto bytes=std::min<std::size_t>(sizeof(saved),pageSize-caption%pageSize);
            SIZE_T copied=0;
            if (!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(caption),saved,bytes,&copied)||
                copied!=bytes) return false;
            if (!std::memchr(saved,0,bytes)) {
                auto i=bytes;
                for (;i<sizeof(saved);++i) {
                    if (!Read(caption+i,saved[i])) return false;
                    if (!saved[i]) break;
                }
                if (i==sizeof(saved)) return false;
            }
        }
        object = source;
        setText = reinterpret_cast<FontText>(set);
        return true;
    }

    void Text(const char* text) const {
        setText(reinterpret_cast<void*>(object), text);
    }

    void Opacity(unsigned value) const {
        if (alpha != 255)
            reinterpret_cast<FontAlpha>(At(FontAlphaRva))(reinterpret_cast<void*>(object), value);
    }

    int Measure(const char* text) const {
        return reinterpret_cast<FontMeasure>(At(FontMeasureRva))(reinterpret_cast<void*>(object), text, 160);
    }
};

struct Fonts {
    Font face, shadow;
    mutable bool changed = false;
    ~Fonts() {
        if (changed) {
            shadow.Text(shadow.saved);
            face.Text(face.saved);
            shadow.Opacity(shadow.alpha);
            face.Opacity(face.alpha);
        }
    }

    bool ResolvePair(std::uintptr_t faceObject,std::uintptr_t shadowObject,Font::Kind kind=Font::Kind::Action) {
        return faceObject != shadowObject && face.Resolve(faceObject,kind) && shadow.Resolve(shadowObject,kind);
    }

    bool Resolve(std::uintptr_t osd) {
        for (const auto offset : {0x1E8u, 0x1C0u}) {
            std::uintptr_t menu = 0, table = 0, row[2]{};
            if (!Read(osd + offset, menu) || !Read(menu, table) ||
                table != At(offset == 0x1C0 ? 0x3A12D4 : 0x3A13B4)) continue;
            // Row widgets are allocated even while the desktop list is empty.
            if (Read(menu + 0x64, row) && ResolvePair(row[0],row[1]))return true;
        }
        return false;
    }

    void Show() const {
        changed = true;
        face.Opacity(255);
        shadow.Opacity(255);
    }
};

bool MenuLabel(const wchar_t (&source)[160], char (&out)[640]) {
    wchar_t caption[160]{};
    VRContextUILabels::MenuCaption(source, caption);
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, caption, -1,
                               out, sizeof(out), nullptr, nullptr) > 1;
}

// Draw and lay out a render-only copy of the stock ZActionMenu. The live
// object keeps its own rows, selection, and state for flat-screen gameplay.
struct ActionRow {
    std::uintptr_t face, shadow;
    unsigned unused;
    float position[3];
    unsigned event[4];
};
struct ActionMenu {
    std::uintptr_t table;
    unsigned char prefix[0x30 - 4];
    std::uintptr_t collapsedSelector, expandedSelector, keyBackground[2], keyLabel[2];
    unsigned char variant, expanded, unknown, hidden;
    unsigned char flags[0x60 - 0x4C];
    unsigned count;
    ActionRow rows[46];
    unsigned char state[0x7C8 - 0x64 - sizeof(rows)];
    float x, y, width;
    int selected;
};
static_assert(sizeof(ActionRow) == 40 && offsetof(ActionRow, position) == 12);
static_assert(offsetof(ActionMenu, rows) == 0x64 && offsetof(ActionMenu, x) == 0x7C8);

void DrawButtonKey(Pass& pass,const Canvas& canvas){
    const float depth=pass.menuOrigin[2],scale=pass.menuScale;
    const float plateScale=scale*pass.keyScale;
    const auto plate=Bounds(pass.keyPlate,depth);
    float plateTarget[]{pass.menuOrigin[0],pass.menuOrigin[1]};
    if(pass.expandedAction&&plate.Valid()&&pass.rowInk[0].Valid()){
        // Align the stock key to the first visible caption, including menus
        // which start with Cancel because there is no nearby action.
        const auto& first=pass.rowInk[0];
        plateTarget[1]+=((first.top+first.bottom)-(plate.top+plate.bottom))*.5f*scale;
    }
    for(unsigned i=0;i<pass.keyPlate.count;++i)
        DrawSprite(pass,pass.keyPlate.items[i],depth,pass.menuOrigin,plateTarget,plateScale,scale);
    const auto glyph=Bounds(pass.keyFace.count?pass.keyFace:pass.keyShadow,depth);
    if(!glyph.Valid())return;
    float from[]{pass.menuOrigin[0],pass.menuOrigin[1]},to[]{plateTarget[0],plateTarget[1]};
    float glyphScale=scale;
    if(plate.Valid()&&glyph.right>glyph.left&&glyph.top>glyph.bottom){
        // Key text borrows the caption font. Centre its actual raster bounds
        // in the measured native plate, preserving the native shadow offset.
        from[0]=(glyph.left+glyph.right)*.5f;from[1]=(glyph.bottom+glyph.top)*.5f;
        // The stock bitmap has transparent tiles covering the full action row.
        // The visible button occupies the reserved 16-pixel slot at its left.
        const float keyWidth=ActionKeyWidth*canvas.scale[0];
        to[0]+=(plate.left+keyWidth*.5f-pass.menuOrigin[0])*plateScale;
        to[1]+=(.5f*(plate.bottom+plate.top)-pass.menuOrigin[1])*scale;
        const float availableX=std::max(canvas.scale[0],keyWidth*plateScale-3.f*canvas.scale[0]);
        const float availableY=std::max(canvas.scale[1],(plate.top-plate.bottom)*scale-3.f*canvas.scale[1]);
        glyphScale=std::min({scale,availableX/(glyph.right-glyph.left),availableY/(glyph.top-glyph.bottom)});
    }
    for(const auto* batch:{&pass.keyShadow,&pass.keyFace})
        for(unsigned i=0;i<batch->count;++i)DrawSprite(pass,batch->items[i],depth,from,to,glyphScale,glyphScale);
}

void DrawSelector(Pass& pass,const Canvas& canvas,unsigned row) {
    const auto bounds=Bounds(pass.selector,canvas.origin[2]);
    const auto& ink=pass.rowInk[row];
    if(!bounds.Valid()||bounds.top<=bounds.bottom||!ink.Valid())return;
    // Fit the game's bitmap between the actual rasterized glyphs, including
    // ascenders and descenders of localized captions.
    const float padding=2.f*canvas.scale[1]/pass.menuScale;
    float top=ink.top+padding,bottom=ink.bottom-padding;
    if(row&&pass.rowInk[row-1].Valid()&&pass.rowInk[row-1].bottom>ink.top)
        top=(pass.rowInk[row-1].bottom+ink.top)*.5f;
    if(row+1<pass.view.ui.menu.count&&pass.rowInk[row+1].Valid()&&pass.rowInk[row+1].top<ink.bottom)
        bottom=(ink.bottom+pass.rowInk[row+1].top)*.5f;
    const float from[]{bounds.left,bounds.top};
    const float to[]{pass.menuOrigin[0]+(ink.left-pass.menuOrigin[0])*pass.menuScale-canvas.scale[0],
                     canvas.SnapY(pass.menuOrigin[1]+(top-pass.menuOrigin[1])*pass.menuScale)};
    const float end=canvas.SnapY(pass.menuOrigin[1]+(bottom-pass.menuOrigin[1])*pass.menuScale);
    // The original border pixels are one native row apart. The bitmap has a
    // separate fade below the lower border, so its full height is larger.
    const float heightScale=(to[1]-end)/(ActionRowPitch*canvas.scale[1]);
    for(unsigned i=0;i<pass.selector.count;++i)
        DrawSprite(pass,pass.selector.items[i],canvas.origin[2],from,to,pass.menuScale,heightScale);
}

float HudRowTop(const Pass& pass,const Canvas& canvas,float fallback){
    return pass.rowInk[0].Valid()?canvas.SnapY(pass.menuOrigin[1]+(pass.rowInk[0].top-pass.menuOrigin[1])*pass.menuScale):fallback;
}

struct WeaponIcon {unsigned texture=0;int width=0,height=0;};
bool ReadWeaponIcon(std::uintptr_t atlas,int type,WeaponIcon& icon){
    if(!atlas||!ItemPolicy::Firearm(type))return false;
    using Index=int (__cdecl*)(int);
    const auto index=reinterpret_cast<Index>(At(WeaponIconIndexRva));
    // Air Rifle uses the original long-rifle silhouette.
    const auto slot=index(type==22?4:type);
    return slot>=0&&slot<=4&&Read(atlas+slot*sizeof(icon),icon)&&icon.texture&&
        icon.width>0&&icon.width<=1024&&icon.height>0&&icon.height<=1024;
}
bool DrawMenu(Pass& pass, const Canvas& canvas, const Fonts& fonts, VRContextUILogic::Prompt prompt,bool quick=false) {
    const auto& menu = pass.view.ui.menu;
    const bool expanded=!quick&&menu.open!=0;
    const bool actions=expanded||(prompt.hint&&prompt.hint->key[0]==VRContextUI::Key::Y);
    const bool worldPickup=quick||(!expanded&&prompt.WorldPickup());
    const bool drawKey=!quick||prompt.hint->key[0]!=VRContextUI::Key::Default;
    const int selected=expanded?menu.SelectedRow():0;
    if(expanded&&(!(pass.view.ui.reveal&VRContextUILogic::Actions)||!menu.count||
        menu.count>VRContextUI::VisibleActions||menu.total>VRContextUI::MaxActions||menu.first>=menu.total||
        menu.Entry(menu.count-1)>=menu.total||selected<0))return false;
    float pixel[2][2]{};
    if(actions){
        if(!pass.view.actionAnchorValid||!ScreenPoint(pass,canvas,pass.view.actionAnchor,true,pixel))return false;
    }else if(worldPickup){
        if(!ScreenPoint(pass,canvas,prompt.hint->position,false,pixel))return false;
    }else if(!prompt.hint||prompt.hand<0||
        !Anchor(pass,canvas,unsigned(prompt.hand),prompt.hand?.045f:-.075f,-.055f,pixel))return false;
    const unsigned rows=expanded?menu.count:1;
    std::uintptr_t liveMenu = 0;
    ActionMenu stock{};
    if (!Read(pass.osd + 0x1E8, liveMenu) || !Read(liveMenu, stock) || stock.table != At(ActionTableRva) ||
        !std::isfinite(stock.width) || stock.width < 0 || stock.width > 512.f) return false;
    std::uintptr_t selectorTable = 0, setSelectorAlpha = 0;
    unsigned char selectorAlpha = 0;
    const auto bitmap=expanded?stock.expandedSelector:stock.keyBackground[stock.variant!=0];
    if(!Read(bitmap,selectorTable)||selectorTable!=At(BitmapTableRva)||!Read(selectorTable+0x214,setSelectorAlpha)||
       setSelectorAlpha!=At(BitmapAlphaRva)||!Read(bitmap+0x82,selectorAlpha))return false;

    char labels[VRContextUI::VisibleActions][640]{};
    int longest=0;
    char key[64]{'Y'};
    if(!expanded){
        const auto label=VRContextUILabels::Describe(*prompt.hint,0);
        if(!*label.verb||(drawKey&&(!*label.key||!WideCharToMultiByte(CP_UTF8,0,label.key,-1,key,sizeof(key),nullptr,nullptr))))return false;
        wchar_t caption[160]{};lstrcpynW(caption,label.verb,160);
        if(!MenuLabel(caption,labels[0]))return false;
        longest=fonts.face.Measure(labels[0]);
    }else for(unsigned i=0;i<rows;++i){
        if(!MenuLabel(menu.caption[i],labels[i]))return false;
        longest=std::max(longest,fonts.face.Measure(labels[i]));
    }
    const float extra=std::max(0.f,float(fonts.face.Measure(key))-8.f);
    stock.width+=extra;
    pass.keyScale=1.f+extra/ActionKeyWidth;
    const float width=stock.width+44.f+longest;
    constexpr float rowStep=ActionRowPitch+ActionRowGap;
    // Keep the first Y row at the same anchor as the list unfolds below it.
    const float height = rowStep * (actions?VRContextUI::VisibleActions:rows) + 24.f;
    const float scale = std::min({std::clamp(.82f * canvas.height / 720.f, .58f, 1.45f),
                                  .80f * canvas.width / width, .85f * canvas.height / height});
    // Use a whole-pixel row step in the native canvas for both the captions
    // and the selector. The extra gap keeps its rules clear of adjacent rows.
    pass.menuScale = std::max(1.f,std::floor(scale*rowStep))/rowStep;
    const float margin = 12.f * pass.menuScale;
    WeaponIcon ringIcon{};std::uintptr_t atlas=0;
    const bool haveIcon=quick&&Read(pass.osd+0x2DC,atlas)&&ReadWeaponIcon(atlas,pass.view.ringWeaponType,ringIcon);
    constexpr float iconHeight=25.f,iconGap=5.f;
    const float iconScale=haveIcon?std::min(76.f/ringIcon.width,iconHeight/ringIcon.height)*pass.menuScale:0.f;
    const float iconTop=haveIcon?ringIcon.height*iconScale+iconGap*pass.menuScale:0.f;
    // Reserve the same top margin when scrolling between captions with and without an icon.
    const float reservedTop=margin+(quick?(iconHeight+iconGap)*pass.menuScale:0.f);
    const bool leftArmed=expanded&&(ItemPolicy::Firearm(pass.view.ui.item[0].type)||VRContextUILogic::HolsterLabel(pass.view.ui,0));
    const float hudScale=std::clamp(canvas.height/720.f,.55f,1.55f);
    const float statusWidth=expanded?(78.f+12.f)*pass.menuScale:0.f;
    const float weaponWidth=leftArmed?(WeaponIconMaxWidth+12.f)*hudScale:0.f;
    const float reservedLeft=margin+statusWidth+weaponWidth;
    const float rightEdge=canvas.width-width*pass.menuScale-margin;
    const float labelOffset=worldPickup?width*pass.menuScale*.5f:0;
    const auto eye=pass.view.eye;float left=0,top=0;
    if(!VRContextUILogic::FitStereoAxis(pixel[0][0]-labelOffset,pixel[1][0]-labelOffset,
            std::min(reservedLeft,rightEdge),rightEdge,0,left)||
       !VRContextUILogic::FitStereoAxis(pixel[0][1],pixel[1][1],reservedTop,
            canvas.height-height*pass.menuScale-margin,0,top))return false;
    const float deltaX=pixel[1][0]-pixel[0][0],deltaY=pixel[1][1]-pixel[0][1];
    const PixelRect bounds{
        left+std::min(0.f,deltaX)-statusWidth-weaponWidth,
        top+std::min(0.f,deltaY)-iconTop,
        left+std::max(0.f,deltaX)+width*pass.menuScale,
        top+std::max(0.f,deltaY)+(rowStep*rows+8.f)*pass.menuScale
    };
    // Use the combined bounds so the action list moves by the same amount in both eyes.
    const float shiftX=expanded?ActionMenuOffsetX(bounds,pass.captionPixels,canvas.width,margin):0.f;
    stock.x=std::floor(left+(eye?deltaX:0.f)+shiftX);
    stock.y=std::floor(top+(eye?deltaY:0.f));
    if(quick){
        pass.captionPixels=bounds;
        const auto ref=pass.view.ringHint.ref,serial=pass.view.ringSerial;
        auto& cached=wheelCaption.layout;
        if(cached.ref==ref&&cached.serial==serial&&cached.scale==pass.menuScale&&cached.grip==drawKey&&
           cached.font==fonts.face.object&&!std::strcmp(cached.text,labels[0])&&
           cached.pixelSize[0]==canvas.scale[0]&&cached.pixelSize[1]==canvas.scale[1]){
            cached.shift[0]=left+labelOffset-pixel[0][0];
            cached.shift[1]=top-pixel[0][1];
            return true;
        }
        const auto read=[](auto address,auto& value){return Read(address,value);};
        const auto pool=NativeInventoryTexture::Detail::Pool(NativeInventoryTexture::Detail::Renderer(exe,read),read);
        if(!pool)return false;
        auto& mesh=buildingCaption;
        mesh.Clear();
        mesh.pool=pool;
        auto& layout=mesh.layout;
        layout.ref=ref;layout.serial=serial;layout.font=fonts.face.object;
        layout.grip=drawKey;layout.scale=pass.menuScale;
        layout.pixelSize[0]=canvas.scale[0];layout.pixelSize[1]=canvas.scale[1];
        layout.shift[0]=left+labelOffset-pixel[0][0];layout.shift[1]=top-pixel[0][1];
        std::memcpy(layout.text,labels[0],sizeof(layout.text));
        float origin[3]{};
        canvas.ToView(stock.x+labelOffset,stock.y,origin);
        std::copy_n(origin,2,mesh.origin);
        pass.captionMesh=&mesh;
    }
    stock.expanded = expanded;
    stock.hidden = 0;
    stock.keyLabel[0]=fonts.face.object;
    stock.keyLabel[1]=fonts.shadow.object;
    stock.selected=selected;
    // Both native paths require a sentinel row to draw the first caption.
    stock.count=std::max(rows,2u);
    for (unsigned i = 0; i < stock.count; ++i)
        stock.rows[i] = {fonts.face.object, fonts.shadow.object, 0, {}, {}};
    using Layout = void (__thiscall*)(ActionMenu*);
    reinterpret_cast<Layout>(At(ActionLayoutRva))(&stock);
    for (unsigned i=0;i<stock.count;++i)stock.rows[i].position[1]+=ActionRowGap*i;
    pass.menuLeft=stock.x;pass.menuTop=stock.y;pass.vitalsLeft=stock.x;
    fonts.Show();
    canvas.ToView(stock.x, stock.y, pass.menuOrigin);
    pass.menuRow=pass.menuTextQuads=0;
    pass.keyPlate.count=pass.keyShadow.count=pass.keyFace.count=pass.selector.count=0;
    std::fill(std::begin(pass.rowInk),std::end(pass.rowInk),SpriteBounds{});
    pass.menuLabels=labels;
    pass.menuRows=rows;
    pass.expandedAction=expanded;
    pass.promptKey=key;
    const float position[3]{};
    const auto setAlpha=reinterpret_cast<FontAlpha>(setSelectorAlpha);
    auto* selector=reinterpret_cast<void*>(bitmap);
    if (selectorAlpha != 255) setAlpha(selector, 255);
    reinterpret_cast<FontDraw>(At(ActionDrawRva))(&stock, pass.renderer, pass.camera, IdentityBasis, position);
    if (selectorAlpha != 255) setAlpha(selector, selectorAlpha);
    pass.menuLabels = nullptr;
    if(drawKey)DrawButtonKey(pass,canvas);
    if(expanded&&pass.menuTextQuads)DrawSelector(pass,canvas,unsigned(stock.selected));
    if(haveIcon&&pass.menuTextQuads){
        auto* shape=Glyphs(pass.view.frame).Copy(reinterpret_cast<const void*>(pass.osd+0x2E0));
        if(shape&&shape->count==1){
            auto& box=*shape->boxes;
            box[7]=ringIcon.width*iconScale*canvas.scale[0];box[8]=ringIcon.height*iconScale*canvas.scale[1];
            float center[3]{};
            canvas.ToView(stock.x+width*pass.menuScale*.5f,stock.y,center);
            center[1]=HudRowTop(pass,canvas,center[1])+iconGap*pass.menuScale*canvas.scale[1]+box[8]*.5f;
            center[0]-=box[0];center[1]-=box[1];
            const Sprite icon{ringIcon.texture,13,1,0,shape};
            buildingCaption.Append(icon,IdentityBasis,center,true);
        }
    }
    if(quick){
        pass.captionMesh=nullptr;
        if(!buildingCaption.face||!buildingCaption.complete){
            buildingCaption.Clear();
            return false;
        }
        // Both eyes retain the same atlases and geometry.
        wheelCaption.Clear();
        wheelCaption.vertices.swap(buildingCaption.vertices);
        wheelCaption.draws.swap(buildingCaption.draws);
        wheelCaption.layout=buildingCaption.layout;
    }
    return pass.menuTextQuads != 0;
}

void DrawHealth(Pass& pass,const Canvas& canvas) {
    const auto end=pass.health.items.begin()+pass.health.count;
    if (std::none_of(pass.health.items.begin(),end,[](const Sprite& sprite){return !sprite.meter;})) {
        float position[3]{};
        if (Read(pass.osd+0x3A0,position) && VRContextUILogic::Finite(position)) {
            pass.captureHealth=true;
            originalFont(reinterpret_cast<void*>(pass.vitalsBackground),pass.renderer,pass.camera,IdentityBasis,position);
            pass.captureHealth=false;
        }
    }
    const auto bounds=Bounds(pass.health,canvas.origin[2]);
    if(!bounds.Valid()||bounds.right<=bounds.left||bounds.top<=bounds.bottom)return;
    const float width=(bounds.right-bounds.left)/canvas.scale[0];
    const float height=(bounds.top-bounds.bottom)/canvas.scale[1];
    const float scale=pass.menuScale*std::min({1.f,78.f/width,64.f/height});
    float target[3]{};
    pass.vitalsLeft=std::floor(std::max(2.f,pass.menuLeft-(width*scale+10.f*pass.menuScale)));
    canvas.ToView(pass.vitalsLeft,pass.menuTop,target);
    target[1]=HudRowTop(pass,canvas,target[1]);
    const float from[]{bounds.left,bounds.top};
    for (bool meter:{false,true})
        for (unsigned i=0;i<pass.health.count;++i) {
            const auto& sprite=pass.health.items[i];
            if(sprite.meter==meter&&DrawSprite(pass,sprite,canvas.origin[2],from,target,scale,scale))
                pass.drawn|=Vitals;
        }
}

// ZWeaponDisplay lends its original font widgets. Keep the
// visibility and ammo format local to the wrist draw.
struct WeaponDisplay {
    std::uintptr_t table;
    unsigned char prefix[0x30-4];
    std::uintptr_t name[2];
    unsigned char state[0x8C-0x38];
    std::uintptr_t ammo[2],background;
    int loaded,reserve;
    unsigned char visible,twoCounts;
    float nameInset;
};
static_assert(sizeof(WeaponDisplay)==0xA8 && offsetof(WeaponDisplay,ammo)==0x8C &&
              offsetof(WeaponDisplay,visible)==0xA0 && offsetof(WeaponDisplay,nameInset)==0xA4);

void CaptureWeaponDisplay(Pass& pass,WeaponDisplay stock,const VRContextUI::Item& item,
                          const float position[3],Sprites& sprites) {
    if(!originalReleaseTexture||!stock.background||item.ammo<0||item.reserve<0) return;
    char caption[256]{},counts[32]{};
    if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,item.name,-1,caption,sizeof(caption),nullptr,nullptr)) return;
    std::snprintf(counts,sizeof(counts),"%d/%d",item.ammo,item.reserve);
    Fonts name{},ammo{};
    if(!name.ResolvePair(stock.name[0],stock.name[1],Font::Kind::Weapon)||
       !ammo.ResolvePair(stock.ammo[0],stock.ammo[1],Font::Kind::Weapon)) return;
    std::copy_n(stock.name,2,pass.weaponFonts);
    std::copy_n(stock.ammo,2,pass.weaponFonts+2);
    name.Show();
    ammo.Show();
    name.face.Text(caption);
    name.shadow.Text(caption);
    ammo.face.Text(counts);
    ammo.shadow.Text(counts);
    stock.visible=stock.twoCounts=1;
    pass.weapon=&sprites;
    originalAmmo(&stock,pass.renderer,pass.camera,IdentityBasis,position);
    pass.weapon=nullptr;
}

void CaptureHolsterName(Pass& pass,const WeaponDisplay& stock,const VRContextUI::Item& item,
                        const float position[3],Sprites& sprites){
    char caption[256]{};
    Fonts name{};
    if(!originalReleaseTexture||!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,item.name,-1,caption,sizeof(caption),nullptr,nullptr)||
       !name.ResolvePair(stock.name[0],stock.name[1],Font::Kind::Weapon))return;
    std::copy_n(stock.name,2,pass.weaponFonts);
    name.Show();
    name.face.Text(caption);
    name.shadow.Text(caption);
    pass.weapon=&sprites;
    originalFont(reinterpret_cast<void*>(name.shadow.object),pass.renderer,pass.camera,IdentityBasis,position);
    originalFont(reinterpret_cast<void*>(name.face.object),pass.renderer,pass.camera,IdentityBasis,position);
    pass.weapon=nullptr;
}

void DrawWeapons(Pass& pass,const Canvas& canvas) {
    if (!pass.view.ui.reveal) return;
    std::uintptr_t atlas=0;
    if (!Read(pass.osd+0x2DC,atlas)||!atlas) return;
    WeaponDisplay stock{};
    const auto displayTable=At(WeaponDisplayTableRva);
    const bool display=Read(pass.ammoWidget,stock)&&stock.table&&(!displayTable||stock.table==displayTable)&&
        std::isfinite(stock.nameInset);
    const float source[]{canvas.width*.35f,canvas.height*.35f,0};
    const float hudScale=std::clamp(canvas.height/720.f,.55f,1.55f);
    for (unsigned hand=0;hand<2;++hand) {
        const auto& item=pass.view.ui.item[hand];
        const bool holster=VRContextUILogic::HolsterLabel(pass.view.ui,hand);
        float pixel[2][2]{};
        if((!holster&&!ItemPolicy::Firearm(item.type))||(hand&&!Anchor(pass,canvas,hand,0,.032f,pixel)))continue;
        const float leftEdge=std::max(3.f,pass.vitalsLeft-12.f*hudScale);
        const float availableWidth=hand?canvas.width-2.f:leftEdge-2.f;
        const auto place=[&](float width,float height,float (&target)[3]){
            float x=leftEdge-width,y=pass.menuTop;
            if(hand&&(!VRContextUILogic::FitStereoAxis(pixel[0][0]-width*.5f,pixel[1][0]-width*.5f,
                          1.f,canvas.width-width-1.f,pass.view.eye,x)||
                      !VRContextUILogic::FitStereoAxis(pixel[0][1]-height,pixel[1][1]-height,
                          1.f,canvas.height-height-1.f,pass.view.eye,y)))return false;
            canvas.ToView(std::floor(x),std::floor(y),target);
            if(!hand)target[1]=HudRowTop(pass,canvas,target[1]);
            return true;
        };
        if(holster){
            Sprites name{};
            if(display)CaptureHolsterName(pass,stock,item,source,name);
            const auto bounds=Bounds(name,canvas.origin[2]);
            if(!bounds.Valid()||bounds.top<=bounds.bottom||bounds.right<=bounds.left)continue;
            const float width=(bounds.right-bounds.left)/canvas.scale[0];
            const float height=(bounds.top-bounds.bottom)/canvas.scale[1];
            const float scale=std::min(.80f*hudScale,availableWidth/width);
            const float from[]{bounds.left,bounds.top};
            float target[3]{};
            if(place(width*scale,height*scale,target))for(unsigned i=0;i<name.count;++i)
                DrawSprite(pass,name.items[i],canvas.origin[2],from,target,scale,scale);
            continue;
        }
        WeaponIcon icon{};
        if(!ReadWeaponIcon(atlas,item.type,icon))continue;
        auto* shape=Glyphs(pass.view.frame).Copy(reinterpret_cast<const void*>(pass.osd+0x2E0));
        if (!shape||shape->count!=1) continue;
        const float fit=std::min({1.25f,WeaponIconMaxWidth/icon.width,WeaponIconMaxHeight/icon.height});
        Sprites sprites{};
        if (display&&pass.view.weaponAmmo) CaptureWeaponDisplay(pass,stock,item,source,sprites);
        if (std::any_of(sprites.items.begin(),sprites.items.begin()+sprites.count,
                        [](const Sprite& sprite){return sprite.ammoText;})) {
            auto bounds=Bounds(sprites,canvas.origin[2]);
            if (bounds.Valid()&&bounds.top>bounds.bottom&&bounds.right>bounds.left) {
                auto& box=*shape->boxes;
                box[7]=icon.width*fit*canvas.scale[0];
                box[8]=icon.height*fit*canvas.scale[1];
                Sprite silhouette{icon.texture,13,1,0,shape};
                std::copy_n(IdentityBasis,9,silhouette.basis);
                silhouette.position[0]=(bounds.left+bounds.right)*.5f-box[0];
                silhouette.position[1]=bounds.top+4.f*canvas.scale[1]+box[8]*.5f-box[1];
                silhouette.position[2]=canvas.origin[2];
                SpriteBoundsAtDepth(bounds,silhouette,canvas.origin[2]);
                const float width=(bounds.right-bounds.left)/canvas.scale[0];
                const float height=(bounds.top-bounds.bottom)/canvas.scale[1];
                // Fit the complete card by a single scale. Native silhouette
                // dimensions are in canvas pixels and retain their ratio.
                const float scale=std::min(hudScale*std::min({.80f,WeaponIconMaxWidth/width,80.f/height}),availableWidth/width);
                const float from[]{bounds.left,bounds.top};
                float target[3]{};
                if(!place(width*scale,height*scale,target))continue;
                for (unsigned i=0;i<sprites.count;++i)
                    if(DrawSprite(pass,sprites.items[i],canvas.origin[2],from,target,scale,scale)&&sprites.items[i].ammoText)
                        pass.drawn|=hand?RightWeaponAmmo:LeftWeaponAmmo;
                if (DrawSprite(pass,silhouette,canvas.origin[2],from,target,scale,scale))
                    pass.drawn|=hand?RightWeapon:LeftWeapon;
                continue;
            }
        }
        const float scale=std::min(.80f*hudScale*fit,availableWidth/icon.width);
        const float width=icon.width*scale,height=icon.height*scale;
        auto& box=*shape->boxes;
        box[7]=width*canvas.scale[0];box[8]=height*canvas.scale[1];
        float position[3]{};
        if(!place(width,height,position))continue;
        position[0]+=box[7]*.5f-box[0];
        position[1]-=box[8]*.5f+box[1];
        if (originalQuad(pass.renderer,icon.texture,shape,IdentityBasis,position,13,1,0))
            pass.drawn|=hand?RightWeapon:LeftWeapon;
    }
}

void PrepareSubtitles(Pass& pass){
    unsigned char enabled=0,alpha=0,first=0;
    std::uintptr_t face=0,shadow=0,text=0,table=0,draw=0;
    if(!Read(pass.osd+0x13,enabled)||!enabled||!Read(pass.osd+0x54,face)||!face||
       !Read(face+0x82,alpha)||!alpha||!Read(face+0x90,text)||!text||!Read(text+0xC,first)||!first||
       !Read(pass.osd+0x58,shadow)||!shadow||face==shadow)return;
    for(const auto widget:{face,shadow})
        if(!Read(widget,table)||!table||!Read(table+0x1E4,draw)||draw!=At(FontDrawRva))return;
    pass.subtitleFonts[0]=face;pass.subtitleFonts[1]=shadow;
}

bool DrawSubtitles(Pass& pass,const Canvas& canvas){
    if(!pass.subtitleFonts[0])return false;
    // Capture the engine's localized glyphs and fade, then place them on
    // the current eye's canvas. The native subtitle origin is tied to the
    // desktop viewport and can fall outside the tracked projection.
    Sprites lines[2]{};
    float native[3]{};
    if(!Read(pass.osd+0x40,native)||!VRContextUILogic::Finite(native))return false;
    for(unsigned i=0;i<2;++i){
        pass.subtitleBatch=&lines[i];
        originalFont(reinterpret_cast<void*>(pass.subtitleFonts[i]),pass.renderer,pass.camera,IdentityBasis,native);
    }
    pass.subtitleBatch=nullptr;
    const float scale=std::clamp(canvas.height/1080.f,1.30f,2.f);
    const float depth=canvas.origin[2];
    const auto bounds=Bounds(lines[0],depth);
    if(!bounds.Valid()||bounds.right-bounds.left<=.00001f)return false;
    const auto placement=readSubtitlePlacement();
    const float fit=std::min(scale,placement.maxWidth*canvas.width*canvas.scale[0]/(bounds.right-bounds.left));
    const float scaleX=fit*placement.scaleX,scaleY=fit*placement.scaleY;
    const float from[]{(bounds.left+bounds.right)*.5f,bounds.bottom};
    float position[3]{},shadow[3]{};
    canvas.ToView(placement.x*canvas.width,placement.y*canvas.height,position);
    std::memcpy(shadow,position,sizeof(shadow));
    shadow[0]+=2.f*scaleX*canvas.scale[0];shadow[1]-=2.f*scaleY*canvas.scale[1];
    bool drawn=false;
    for(unsigned i:{1u,0u})for(unsigned j=0;j<lines[i].count;++j){
        const auto sprite=DrawSprite(pass,lines[i].items[j],depth,from,i?shadow:position,scaleX,scaleY);
        if(i==0&&sprite)drawn=true;
    }
    return drawn;
}

bool __fastcall DrawOsd(void* object, void*, void* renderer, void* camera) {
    Pass pass{};
    pass.osd = reinterpret_cast<std::uintptr_t>(object);
    pass.renderer = renderer;
    pass.camera = camera;
    std::uintptr_t data = 0, live = 0, table = 0, rendererTable = 0, quad = 0;
    if (!current && renderer && camera && readView(pass.view) &&
        Read(At(0x42083C), data) && data && Read(data + 0xA4C, live) && live == pass.osd &&
        Read(pass.osd, table) && table == At(0x39FFE4) &&
        Read(reinterpret_cast<std::uintptr_t>(renderer), rendererTable) && rendererTable &&
        Read(rendererTable + 0x10, quad) && quad == At(QuadRva)) {
        PrepareSubtitles(pass);
        const bool wrist=pass.view.wristHud&&Read(pass.osd + 0x9C, pass.ammoWidget)&&pass.ammoWidget&&
            Read(pass.osd + 0xC4, pass.vitalsBackground)&&pass.vitalsBackground;
        if(!wrist&&!pass.subtitleFonts[0])return originalOsd(object,renderer,camera);
        pass.view.wristHud=wrist;
        // Glacier queues its sprites here and consumes the copied transforms later.
        // Apply wrist coordinates before queuing, so no shader or game camera is altered.
        current = &pass;
        bool result = false;
        {
            Fonts menuFonts{};
            const auto& menu = pass.view.ui.menu;
            const auto prompt=pass.view.actionPrompt&&!menu.open?
                VRContextUILogic::NearbyPrompt(pass.view.ui,pass.view.reloadHint):VRContextUILogic::Prompt{};
            if(wrist&&originalReleaseTexture&&(prompt.hint||(menu.open&&menu.count)||pass.view.ringHint.ref)&&menuFonts.Resolve(pass.osd)){
                pass.menuFonts[0] = menuFonts.face.object;
                pass.menuFonts[1] = menuFonts.shadow.object;
            }
            result = originalOsd(object, renderer, camera);
            if(Submitted(pass.view.frame)&Subtitles)pass.drawn|=Subtitles;
            Canvas canvas{};
            if (Read(pass.osd + 0x8BC, canvas) && canvas.Valid()) {
                if(!(pass.drawn&Subtitles)&&DrawSubtitles(pass,canvas))pass.drawn|=Subtitles;
                if(pass.view.ringHint.ref&&pass.menuFonts[0]&&!(Submitted(pass.view.frame)&QuickPrompt)&&
                   DrawMenu(pass,canvas,menuFonts,{&pass.view.ringHint,0},true))pass.drawn|=QuickPrompt;
                if(!(Submitted(pass.view.frame)&(ActionPrompt|Menu))&&pass.menuFonts[0]&&DrawMenu(pass,canvas,menuFonts,prompt)){
                    pass.drawn|=menu.open?Menu:ActionPrompt;
                    if(menu.open){DrawHealth(pass,canvas);DrawWeapons(pass,canvas);}
                }
            }
            if(!(pass.drawn&Subtitles))for(unsigned i=0;i<2;++i){
                const auto& pose=pass.subtitlePoses[i];
                if(pose.seen)originalFont(reinterpret_cast<void*>(pass.subtitleFonts[i]),renderer,camera,pose.basis,pose.position);
            }
        }
        current = nullptr;
        if(submittedFrame!=pass.view.frame){submittedFrame=pass.view.frame;submitted=0;}
        submitted|=pass.drawn;
        return result;
    }
    return originalOsd(object, renderer, camera);
}

template<std::size_t N> bool Entry(unsigned rva, const unsigned char (&expected)[N]) {
    unsigned char actual[N]{};
    return Read(At(rva), actual) && std::memcmp(actual, expected, sizeof(actual)) == 0;
}

bool ReleaseTextureEntry() {
    const auto systemSlot = static_cast<std::uint32_t>(At(0x420820));
    if (!systemSlot) return false;
    // The opcode and the renderer member offset are shared, but MOV EAX
    // uses the absolute address of this executable's system pointer.
    unsigned char entry[]{0x51,0xA1,0,0,0,0,0x8B,0x88,0xB8,0,0,0};
    std::memcpy(entry + 2, &systemSlot, sizeof(systemSlot));
    return Entry(ReleaseTextureRva, entry);
}
}

bool Install(std::uintptr_t executable, ReadView read, ReadSubtitlePlacement subtitles) {
    if (exe || !executable || !read || !subtitles) return false;
    exe = executable;
    constexpr unsigned char osd[] {0x83,0xEC,0x3C,0x55,0x56,0x8B,0xF1};
    constexpr unsigned char quad[]{0x83,0xEC,0x30,0x56,0x8B,0x74,0x24,0x38};
    constexpr unsigned char ammo[]{0x83,0xEC,0x3C,0x57,0x8B,0xF9};
    constexpr unsigned char font[]{0x8B,0x01,0x33,0xD2,0x8A,0x91,0x83,0,0,0};
    constexpr unsigned char fontText[]{0x53,0x56,0x57,0x8B,0xF9,0x8B,0x87,0xA0,0,0,0};
    constexpr unsigned char fontMeasure[]{0x8B,0x44,0x24,0x04,0x56,0x8B,0xF1};
    constexpr unsigned char actionLayout[]{0x51,0x8B,0x51,0x60,0x8D,0x14,0x92};
    constexpr unsigned char weaponIconIndex[]{0x8B,0x44,0x24,0x04,0x83,0xF8,0x28};
    constexpr unsigned char alpha[]{0x83,0xEC,0x08,0x53,0x8A,0x5C,0x24,0x10};
    if (!Entry(OsdDrawRva, osd) || !Entry(QuadRva, quad) ||
        !Entry(AmmoDrawRva, ammo) || !Entry(FontDrawRva, font) || !Entry(WeaponIconIndexRva,weaponIconIndex)) {
        exe = 0;
        return false;
    }

    struct Hook { unsigned rva; void* detour; void** original; };
    const Hook hooks[]{
        {QuadRva, reinterpret_cast<void*>(&SubmitQuad), reinterpret_cast<void**>(&originalQuad)},
        {AmmoDrawRva, reinterpret_cast<void*>(&DrawAmmo), reinterpret_cast<void**>(&originalAmmo)},
        {FontDrawRva, reinterpret_cast<void*>(&DrawFont), reinterpret_cast<void**>(&originalFont)},
        {OsdDrawRva, reinterpret_cast<void*>(&DrawOsd), reinterpret_cast<void**>(&originalOsd)}
    };
    readView = read;
    readSubtitlePlacement = subtitles;
    const auto release = reinterpret_cast<void*>(At(ReleaseTextureRva));
    if (At(0x15060B) && At(ActionDrawRva) && Entry(ActionLayoutRva, actionLayout) &&
        Entry(FontTextRva, fontText) && Entry(FontMeasureRva, fontMeasure) && Entry(FontAlphaRva, alpha) &&
        ReleaseTextureEntry() &&
        MH_CreateHook(release, reinterpret_cast<void*>(&ReleaseWidgetTexture),
                      reinterpret_cast<void**>(&originalReleaseTexture)) == MH_OK) {
        if (MH_EnableHook(release) != MH_OK) {
            MH_RemoveHook(release);
            originalReleaseTexture = nullptr;
        }
    }
    unsigned created = 0;
    for (const auto& hook : hooks) {
        const auto target = reinterpret_cast<void*>(At(hook.rva));
        if (MH_CreateHook(target, hook.detour, hook.original) != MH_OK) break;
        ++created;
        if (MH_EnableHook(target) != MH_OK) break;
        if (created == std::size(hooks)) return true;
    }
    while (created) {
        const auto target = reinterpret_cast<void*>(At(hooks[--created].rva));
        MH_DisableHook(target);
        MH_RemoveHook(target);
    }
    if (originalReleaseTexture) {
        MH_DisableHook(release);
        MH_RemoveHook(release);
        originalReleaseTexture = nullptr;
    }
    exe = 0;
    return false;
}

bool MenuTextAvailable() { return originalReleaseTexture != nullptr; }
unsigned Submitted(unsigned frame) { return submittedFrame == frame ? submitted : 0; }
bool ContextPlaced(unsigned frame) { return (Submitted(frame) & Menu) != 0; }
void ResetWheelCaption(){wheelCaption.Clear();buildingCaption.Clear();}
void DrawWheelCaption(IDirect3DDevice9* device,std::uint32_t serial,std::uint32_t ref,float x,float y){
    const auto& mesh=wheelCaption;
    if(!ref||mesh.layout.ref!=ref||mesh.layout.serial!=serial||mesh.draws.empty())return;
    x=std::floor(x+mesh.layout.shift[0])-.5f;
    y=std::floor(y+mesh.layout.shift[1])-.5f;
    thread_local std::vector<CaptionVertex> placed;
    placed.assign(mesh.vertices.begin(),mesh.vertices.end());
    for(auto& v:placed){v.x+=x;v.y+=y;}
    device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_MODULATE);
    device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_MODULATE);
    for(bool foreground:{false,true})for(const auto& draw:mesh.draws)if(draw.foreground==foreground&&draw.count){
        device->SetTexture(0,draw.texture);
        device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,draw.count/3,placed.data()+draw.first,sizeof(CaptionVertex));
    }
}
void RetireWidgetTextures(unsigned frame) {
    auto& glyphs = glyphHistory[frame % std::size(glyphHistory)];
    if (glyphs.frame == frame) glyphs.RetireTextures();
}
}
