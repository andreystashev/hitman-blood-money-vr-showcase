#include "vr_context_ui_draw.hpp"
#include "native_wrist_hud.hpp"
#include "vr_context_ui_logic.hpp"
#include "stereo_pose.hpp"
#include "vr_quick_inventory.hpp"
#include "vr_wrist_ring.hpp"
#include "native_inventory_mesh.hpp"
#include "native_inventory_texture.hpp"
#include "../interaction/src/item_policy.hpp"
#include <d3d9.h>
#include <atomic>
#include <iterator>
namespace VRContextUIDraw {namespace {
using namespace VRContextUI;
std::atomic<std::uint64_t> frames{0},vitals{0},watchDraws{0},leftWristFrames{0},nativeMenus{0};
std::atomic<std::uint64_t> weaponIcons[2]{},weaponAmmo[2]{};
std::atomic<std::uint64_t> ringModels{0},ringFrames{0},ringTextured{0};
struct Vertex {float x,y,z,rhw;DWORD color;float u,v;};
struct Canvas {
    IDirect3DDevice9* d;Project project;void* user;float width,height;const float* view;const float* head;
    bool Point(const float p[3],Vertex& out,bool clip=true){float n[3]{};if(!project(p,n,user)||!VRContextUILogic::Finite(n)||(clip&&(n[0]<0||n[0]>1||n[1]<0||n[1]>1)))return false;
        float depth=0;for(unsigned a=0;a<3;++a)depth+=view[a]*(p[a]-head[a]);if(depth<=.01f)return false;
        out.x=n[0]*width-.5f;out.y=n[1]*height-.5f;out.z=0;out.rhw=1/depth;return true;}
    void WireSegment(const float from[3],const float to[3]){
        Vertex a{},b{};if(!Point(from,a,false)||!Point(to,b,false))return;
        const float dx=b.x-a.x,dy=b.y-a.y;float lo=0,hi=1;
        const auto clip=[&](float p,float q){if(std::fabs(p)<1e-6f)return q>=0;const float t=q/p;
            if(p<0){if(t>hi)return false;lo=std::max(lo,t);}else{if(t<lo)return false;hi=std::min(hi,t);}return true;};
        if(!clip(-dx,a.x)||!clip(dx,width-1-a.x)||!clip(-dy,a.y)||!clip(dy,height-1-a.y))return;
        const float n=std::hypot(dx,dy);if(n<.01f)return;
        // A 1.5mm world quad can become subpixel or disappear when one
        // corner leaves the eye viewport. Clip the segment and keep a legible
        // two-pixel silver core with a dark edge against bright scenery.
        d->SetTexture(0,nullptr);d->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG2);d->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG2);
        for(unsigned pass=0;pass<2;++pass){const float half=pass?1.f:2.f,ox=-dy/n*half,oy=dx/n*half;
            Vertex v[4]{};for(unsigned i=0;i<4;++i){const float t=i/2?hi:lo;v[i]=a;
                v[i].x=a.x+dx*t+(i%2?ox:-ox);v[i].y=a.y+dy*t+(i%2?oy:-oy);
                v[i].rhw=a.rhw+(b.rhw-a.rhw)*t;v[i].color=pass?0xffd3d6d8:0xcc25282b;}
            d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,v,sizeof(Vertex));}
    }

    void Quad(const float center[3],const float right[3],const float up[3],float w,float h,DWORD color,IDirect3DTexture9* texture=nullptr,float u1=1,float v0=0,float v1=1){
        Vertex v[4]{};
        for(unsigned i=0;i<4;++i){float p[3]{};for(unsigned a=0;a<3;++a)p[a]=center[a]+right[a]*(i%2?.5f:-.5f)*w+up[a]*(i/2?-.5f:.5f)*h;
            if(!Point(p,v[i]))return;v[i].color=color;v[i].u=i%2?u1:0;v[i].v=i/2?v1:v0;}
        d->SetTexture(0,texture);d->SetTextureStageState(0,D3DTSS_COLOROP,texture?D3DTOP_MODULATE:D3DTOP_SELECTARG2);
        d->SetTextureStageState(0,D3DTSS_ALPHAOP,texture?D3DTOP_MODULATE:D3DTOP_SELECTARG2);
        d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,v,sizeof(Vertex));
    }
};
struct Ring {
    VRQuickInventory::Frame frame{};
    VRWristRing::Wrist wrist{};
    float spin=0;
    std::uint32_t pair=0;
    NativeInventoryMesh::Source source{};
    VRWristRing::PreviewYaw yaw{};
};
struct RingGeometry {
    float center[3]{},axes[9]{},previewAxes[9]{};
    RingGeometry(const Canvas& c,const VRWristRing::Wrist& wrist,float units){
        const auto hover=wrist.At(VRWristRing::Hover);
        for(unsigned i=0;i<3;++i){
            center[i]=c.head[i]+units*(c.view[i]*hover.z+c.view[3+i]*hover.y+c.view[6+i]*hover.x);
            previewAxes[i]=units*c.view[6+i];previewAxes[3+i]=units*c.view[3+i];previewAxes[6+i]=units*c.view[i];
            for(unsigned axis=0;axis<3;++axis){
                const float* a=wrist.axes+axis*3;
                axes[axis*3+i]=units*(c.view[i]*a[2]+c.view[3+i]*a[1]+c.view[6+i]*a[0]);
            }
        }
    }
    void Point(VRWristRing::Point local,float (&world)[3])const{
        for(unsigned i=0;i<3;++i)world[i]=center[i]+axes[i]*local.x+axes[3+i]*local.y+axes[6+i]*local.z;
    }
    void PreviewPoint(const float seat[3],VRWristRing::Point model,float (&world)[3])const{
        // The slots follow the palm. Their models use the viewer's up so
        // tilting the palm cannot lay them flat or turn the text-side down.
        for(unsigned i=0;i<3;++i)world[i]=seat[i]+previewAxes[i]*model.x+previewAxes[3+i]*model.y+previewAxes[6+i]*model.z;
    }
};
bool ReadAssetBytes(std::uintptr_t address,void* data,std::size_t size){
    SIZE_T got=0;
    return address&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),data,size,&got)&&got==size;
}
const auto readAsset=[](std::uintptr_t address,auto& value){return ReadAssetBytes(address,&value,sizeof(value));};
struct PreviewCache {
    struct Entry {std::uint32_t ref=0;unsigned used=0;NativeInventoryMesh::Model model;};
    using Appearance=NativeInventoryTexture::Texture;
    struct MaterialSlot {std::uint16_t material,texture;DWORD loaded;Appearance look;};
    std::uintptr_t scene=0;
    unsigned use=0,pair=0,serial=0,textureCount=0;
    Entry items[16];
    MaterialSlot textures[96]{};
    bool Start(const Ring& ring){
        if(scene!=ring.source.scene||serial!=ring.frame.serial){
            scene=ring.source.scene;serial=ring.frame.serial;textureCount=0;
            for(auto& entry:items)entry={};
        }
        const bool first=!ring.pair||pair!=ring.pair;
        pair=ring.pair;
        return first;
    }
    const NativeInventoryMesh::Model* Get(const Ring& ring,const VRInventoryUI::Item& item,bool& budget){
        if(!ring.source.exe||!ring.source.scene||!ring.source.resolve||!item.ref)return nullptr;
        Entry* target=&items[0];
        for(auto& entry:items){
            if(entry.ref==item.ref){
                if(!entry.model.parts.empty()){entry.used=++use;return &entry.model;}
                return nullptr;
            }
            if(entry.used<target->used)target=&entry;
        }
        if(!budget)return nullptr;
        budget=false;
        target->ref=item.ref;target->used=++use;target->model={};
        const auto object=ring.source.resolve(item.ref);
        const bool firearm=(item.flags&VRInventoryUI::Firearm)!=0;
        return NativeInventoryMesh::Read(ring.source,object,firearm,ReadAssetBytes,target->model,
            item.type==ItemPolicy::FiberWire,ItemPolicy::Briefcase(item.type))?&target->model:nullptr;
    }
    Appearance Material(std::uintptr_t exe,std::uintptr_t pool,std::uint16_t material,std::uint16_t texture){
        for(unsigned i=0;i<textureCount;++i){
            auto& slot=textures[i];
            if(slot.material!=material||slot.texture!=texture)continue;
            const auto current=NativeInventoryTexture::Refresh(pool,slot.look.slotIndex,readAsset);
            if((current.texture&&current.id!=slot.look.id)||(!current.texture&&GetTickCount()-slot.loaded>=500)){
                slot.look=NativeInventoryTexture::Resolve(exe,material,texture,readAsset);
                slot.loaded=GetTickCount();
                return slot.look;
            }
            auto look=slot.look;
            look.texture=current.texture;
            return look;
        }
        const auto native=NativeInventoryTexture::Resolve(exe,material,texture,readAsset);
        if(textureCount<std::size(textures))textures[textureCount++]={material,texture,GetTickCount(),native};
        return native;
    }
};
thread_local PreviewCache previews;
struct RingDepth {
    IDirect3DDevice9* device=nullptr;
    IDirect3DSurface9* target=nullptr;
    D3DSURFACE_DESC key{};
    ~RingDepth(){Reset();}
    void Reset(){if(target)target->Release();target=nullptr;device=nullptr;key={};}
    bool Bind(IDirect3DDevice9* d,const D3DSURFACE_DESC& desc){
        if(device!=d||key.Width!=desc.Width||key.Height!=desc.Height||key.MultiSampleType!=desc.MultiSampleType||key.MultiSampleQuality!=desc.MultiSampleQuality){
            Reset();device=d;key=desc;
            for(const auto format:{D3DFMT_D24S8,D3DFMT_D16})if(SUCCEEDED(d->CreateDepthStencilSurface(desc.Width,desc.Height,format,
                desc.MultiSampleType,desc.MultiSampleQuality,TRUE,&target,nullptr)))break;
        }
        return target&&SUCCEEDED(d->SetDepthStencilSurface(target))&&SUCCEEDED(d->Clear(0,nullptr,D3DCLEAR_ZBUFFER,0,1,0));
    }
};
RingDepth ringDepth;
struct OverlayState {
    IDirect3DDevice9* device=nullptr;
    IDirect3DStateBlock9* state=nullptr;
    ~OverlayState(){Reset();}
    void Reset(){if(state)state->Release();state=nullptr;device=nullptr;}
    bool Capture(IDirect3DDevice9* d){
        if(device!=d)Reset();
        if(state){
            if(SUCCEEDED(state->Capture()))return true;
            Reset();
        }
        // CreateStateBlock snapshots the initial state. Subsequent eyes
        // overwrite that snapshot while keeping the same state object.
        if(FAILED(d->CreateStateBlock(D3DSBT_ALL,&state)))return false;
        device=d;return true;
    }
} overlayState;

struct ModelPreview {
    const NativeInventoryMesh::Model* model=nullptr;
    unsigned slot=0;
    bool selected=false,weapon=false,plain=false;
};
const NativeInventoryMesh::Model& FoldedWirePreview(){
    // Some mission inventories carry the wire before its in-world mesh is loaded.
    // Keep a compact silhouette in that slot until the stock geometry is available.
    static const auto model=[](){
        NativeInventoryMesh::Model wire;
        wire.size[0]=14.f;wire.size[1]=8.f;wire.size[2]=.2f;
        auto& part=wire.parts.emplace_back();
        const auto vertex=[&](float x,float y,float z,DWORD color){
            part.vertices.push_back({{x,y,z},{0,0,-1},{},color});
        };
        constexpr unsigned segments=24;
        for(unsigned i=0;i<segments;++i){
            const float angle=6.2831853f*i/segments;
            const float x=std::cos(angle),y=std::sin(angle);
            vertex(5.7f*x,3.7f*y,.1f,0xffe5e5dc);
            vertex(5.1f*x,3.1f*y,.1f,0xffe5e5dc);
            const auto a=std::uint16_t(2*i),b=std::uint16_t(2*((i+1)%segments));
            part.indices.insert(part.indices.end(),{a,std::uint16_t(a+1),b,b,std::uint16_t(a+1),std::uint16_t(b+1)});
        }
        for(float side:{-1.f,1.f}){
            const auto a=std::uint16_t(part.vertices.size());
            vertex(side*4.6f,-2.f,-.1f,0xffa9acb6);vertex(side*6.8f,-2.f,-.1f,0xff777b84);
            vertex(side*4.6f,2.f,-.1f,0xffc0c2ca);vertex(side*6.8f,2.f,-.1f,0xff8c929d);
            part.indices.insert(part.indices.end(),{a,std::uint16_t(a+1),std::uint16_t(a+2),
                std::uint16_t(a+2),std::uint16_t(a+1),std::uint16_t(a+3)});
        }
        return wire;
    }();
    return model;
}
struct ArtDraws {unsigned models=0,slots=0;};
float PreviewWidth(float length,bool selected){
    // Authored lengths use centimetres. Keep small items readable while
    // leaving room for neighbouring entries when a rifle is selected.
    const float width=std::clamp(length*.0042f,.025f,.094f);
    return selected?width:width*.82f;
}
ArtDraws DrawNativePreview(Canvas& canvas,const Ring& ring,const RingGeometry& geometry,const D3DSURFACE_DESC& desc,float units){
    using namespace VRWristRing;
    const auto& frame=ring.frame;
    Slot slots[Visible]{};
    const auto count=Seats(int(frame.count),int(frame.selected),ring.spin,slots);
    bool budget=previews.Start(ring);
    ModelPreview shown[Visible]{};
    previews.Get(ring,frame.entries[frame.selected],budget);
    unsigned models=0;
    for(unsigned slot=0;slot<count;++slot){
        const auto index=unsigned(slots[slot].index);
        const auto& entry=frame.entries[index];
        const auto* model=previews.Get(ring,entry,budget);
        const bool wireFallback=!model&&entry.type==ItemPolicy::FiberWire;
        if(wireFallback)model=&FoldedWirePreview();
        if(model)shown[models++]={model,slot,index==frame.selected,
            (entry.flags&(VRInventoryUI::Firearm|VRInventoryUI::Melee))!=0,wireFallback};
    }
    if(!models||!ringDepth.Bind(canvas.d,desc))return {};
    const auto d=canvas.d;
    const auto pool=NativeInventoryTexture::Detail::Pool(NativeInventoryTexture::Detail::Renderer(ring.source.exe,readAsset),readAsset);
    d->SetRenderState(D3DRS_ZENABLE,TRUE);
    d->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
    d->SetRenderState(D3DRS_ALPHAFUNC,D3DCMP_GREATER);
    d->SetSamplerState(0,D3DSAMP_MIPFILTER,D3DTEXF_LINEAR);
    ArtDraws drawn{};unsigned texturedSlots=0;
    struct Material {std::uint16_t material,texture;PreviewCache::Appearance look;};
    Material materials[96]{};unsigned used=0;
    unsigned lastMaterial=std::size(materials);
    DWORD lastCull=D3DCULL_NONE;
    thread_local std::vector<Vertex> vertices;
    for(const bool blended:{false,true})for(unsigned i=0;i<models;++i){
        const auto& preview=shown[i];
        const auto& place=slots[preview.slot];
        const auto& model=*preview.model;
        const float size=std::max({model.size[0],model.size[1],model.size[2]});
        const float scale=place.scale*PreviewWidth(size,preview.selected)/size;
        float middle[3]{};
        geometry.Point(Seat(place.angle),middle);
        for(const auto& part:model.parts){
            PreviewCache::Appearance look{};
            unsigned at=std::size(materials);
            if(!preview.plain){
                at=0;
                for(;at<used;++at)if(materials[at].material==part.material&&materials[at].texture==part.texture){look=materials[at].look;break;}
                if(at==used){
                    look=previews.Material(ring.source.exe,pool,part.material,part.texture);
                    if(used<std::size(materials))materials[used++]={part.material,part.texture,look};
                }
            }
            const auto surface=NativeInventoryTexture::PreviewSurface(look.surface);
            if(surface.blend!=blended)continue;
            auto* texture=static_cast<IDirect3DBaseTexture9*>(look.texture);
            if(texture&&texture->GetType()!=D3DRTYPE_TEXTURE)texture=nullptr;
            if(!texture&&(surface.alphaTest||surface.blend))continue;
            vertices.resize(part.vertices.size());
            bool visible=true;
            for(unsigned n=0;n<part.vertices.size();++n){
                const auto& vertex=part.vertices[n];
                const float relative[]{(vertex.position[0]-model.center[0])*scale,
                    (vertex.position[1]-model.center[1])*scale,(vertex.position[2]-model.center[2])*scale};
                const auto facing=ring.yaw.Apply(PreviewPose(model.size,relative,preview.weapon));
                float world[3]{};geometry.PreviewPoint(middle,facing,world);
                auto& projected=vertices[n];
                if(!canvas.Point(world,projected,false)){visible=false;break;}
                const auto normal=ring.yaw.Apply(PreviewPose(model.size,vertex.normal,preview.weapon));
                const float light=std::clamp(.69f-normal.z*.23f+normal.y*.16f,.42f,.95f);
                const unsigned opacity=surface.blend?vertex.color>>24:255u;
                projected.color=DWORD(surface.opacity*opacity+.5f)<<24;
                for(unsigned channel=0;channel<3;++channel){
                    const unsigned shift=16-8*channel;
                    const unsigned authored=(vertex.color>>shift)&255u;
                    const float color=float(authored)*surface.color[channel]*light*((texture||preview.plain)?1.f:.42f);
                    projected.color|=DWORD(std::min(color,255.f)+.5f)<<shift;
                }
                projected.u=vertex.uv[0];projected.v=vertex.uv[1];
                projected.z=std::clamp(1.f-(.04f*units)*projected.rhw,0.f,1.f);
            }
            if(!visible)continue;
            DWORD cull=surface.cull;
            // Wrist projection reverses native winding. PreviewPose only rotates.
            if(cull!=D3DCULL_NONE)cull=cull==D3DCULL_CW?D3DCULL_CCW:D3DCULL_CW;
            if(cull!=lastCull){d->SetRenderState(D3DRS_CULLMODE,cull);lastCull=cull;}
            if(at!=lastMaterial||at==std::size(materials)){
                if(FAILED(d->SetTexture(0,texture)))continue;
                lastMaterial=at;
                d->SetRenderState(D3DRS_ZWRITEENABLE,surface.writeDepth);
                d->SetRenderState(D3DRS_ALPHATESTENABLE,surface.alphaTest);
                d->SetRenderState(D3DRS_ALPHAREF,surface.alphaRef);
                d->SetRenderState(D3DRS_ALPHABLENDENABLE,surface.blend);
                if(surface.blend){
                    d->SetRenderState(D3DRS_SRCBLEND,surface.sourceBlend);
                    d->SetRenderState(D3DRS_DESTBLEND,surface.destBlend);
                }
                d->SetSamplerState(0,D3DSAMP_ADDRESSU,look.addressU);
                d->SetSamplerState(0,D3DSAMP_ADDRESSV,look.addressV);
                d->SetTextureStageState(0,D3DTSS_COLOROP,texture?D3DTOP_MODULATE:D3DTOP_SELECTARG2);
                const bool useTextureAlpha=texture&&(surface.blend||surface.alphaTest);
                d->SetTextureStageState(0,D3DTSS_ALPHAOP,useTextureAlpha?D3DTOP_MODULATE:D3DTOP_SELECTARG2);
            }
            if(SUCCEEDED(d->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST,0,static_cast<UINT>(vertices.size()),
                static_cast<UINT>(part.indices.size()/3),part.indices.data(),D3DFMT_INDEX16,vertices.data(),sizeof(Vertex)))){
                drawn.slots|=1u<<preview.slot;
                if(texture)texturedSlots|=1u<<preview.slot;
            }
        }
    }
    d->SetTexture(0,nullptr);d->SetDepthStencilSurface(nullptr);
    d->SetRenderState(D3DRS_ZENABLE,FALSE);d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);
    d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
    d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
    d->SetSamplerState(0,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);d->SetSamplerState(0,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
    d->SetSamplerState(0,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
    unsigned textured=0;
    for(unsigned slot=0;slot<count;++slot){
        drawn.models+=(drawn.slots>>slot)&1u;
        textured+=(texturedSlots>>slot)&1u;
    }
    ringTextured.fetch_add(textured);
    return drawn;
}
void DrawRing(Canvas& canvas,const Ring& ring,const D3DSURFACE_DESC& desc,float units){
    const auto& frame=ring.frame;
    if(!frame.count||frame.count>VRQuickInventory::Capacity||frame.selected>=frame.count)return;
    const RingGeometry geometry(canvas,ring.wrist,units);
    const auto art=DrawNativePreview(canvas,ring,geometry,desc,units);
    ringModels.fetch_add(art.models);++ringFrames;
    VRWristRing::Slot places[VRWristRing::Visible]{};
    const auto slots=VRWristRing::Seats(int(frame.count),int(frame.selected),ring.spin,places);
    // Leave a marker for a slot whose miniature is unavailable. Its selected
    // name still uses the same native font as every other selected item.
    for(unsigned n=0;n<slots;++n){
        if(art.slots&(1u<<n))continue;
        float itemPoint[3]{};geometry.Point(VRWristRing::Seat(places[n].angle),itemPoint);
        const float size=.008f*places[n].scale*units;
        canvas.Quad(itemPoint,canvas.view+6,canvas.view+3,size,size,0xffe8e8e8);
    }
    float title[3]{};geometry.Point(VRWristRing::Seat(0),title);
    for(unsigned i=0;i<3;++i)title[i]-=canvas.view[3+i]*VRWristRing::CaptionDrop*units;
    Vertex projected{};
    if(canvas.Point(title,projected,false))
        NativeWristHud::DrawWheelCaption(canvas.d,frame.serial,frame.entries[frame.selected].ref,projected.x+.5f,projected.y+.5f);
}
// Exposed to the real-device fixture by including this translation unit.
void Render(IDirect3DDevice9* device,IDirect3DSurface9* target,Project project,void* user,const float view[9],const float head[3],const Frame& frame,std::uint32_t now,unsigned nativeHud=0,const Ring* ring=nullptr){
    if(!device||!target||!project||!VRContextUILogic::Fresh(frame,now)||!VRContextUILogic::ValidBasis(view)||!VRContextUILogic::Finite(head))return;
    ++frames;if(frame.vitalsValid)++vitals;if(frame.wrist[0].valid)++leftWristFrames;
    if(nativeHud&NativeWristHud::Vitals)++watchDraws;
    if(nativeHud&NativeWristHud::LeftWeapon)++weaponIcons[0];
    if(nativeHud&NativeWristHud::RightWeapon)++weaponIcons[1];
    if(nativeHud&NativeWristHud::Menu)++nativeMenus;
    if(nativeHud&NativeWristHud::LeftWeaponAmmo)++weaponAmmo[0];
    if(nativeHud&NativeWristHud::RightWeaponAmmo)++weaponAmmo[1];
    const bool wire=!frame.inventoryOpen&&frame.wireValid&&VRContextUILogic::Finite(frame.wire[0])&&VRContextUILogic::Finite(frame.wire[1])&&
        VRContextUILogic::Distance2(frame.wire[0],frame.wire[1])<2.25f*frame.units*frame.units;
    if(!wire&&!ring){overlayState.Reset();return;}
    D3DSURFACE_DESC desc{};if(FAILED(target->GetDesc(&desc)))return;
    IDirect3DSurface9 *oldTarget=nullptr,*oldDepth=nullptr;
    if(!overlayState.Capture(device))return;
    if(FAILED(device->GetRenderTarget(0,&oldTarget))){overlayState.Reset();return;}
    device->GetDepthStencilSurface(&oldDepth);
    if(SUCCEEDED(device->BeginScene())){
        if(SUCCEEDED(device->SetRenderTarget(0,target))&&SUCCEEDED(device->SetDepthStencilSurface(nullptr))){
            D3DVIEWPORT9 viewport{0,0,desc.Width,desc.Height,0,1};device->SetViewport(&viewport);
            device->SetVertexShader(nullptr);device->SetPixelShader(nullptr);device->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1);
            for(auto setting:{D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_LIGHTING,D3DRS_FOGENABLE,D3DRS_SCISSORTESTENABLE,D3DRS_STENCILENABLE,D3DRS_ALPHATESTENABLE,D3DRS_SEPARATEALPHABLENDENABLE,D3DRS_SRGBWRITEENABLE,D3DRS_CLIPPLANEENABLE})device->SetRenderState(setting,FALSE);
            device->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);device->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);
            device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);device->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID);device->SetRenderState(D3DRS_COLORWRITEENABLE,15);
            device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);device->SetTextureStageState(0,D3DTSS_COLORARG2,D3DTA_DIFFUSE);
            device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE);device->SetTextureStageState(0,D3DTSS_ALPHAARG2,D3DTA_DIFFUSE);
            device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);device->SetTextureStageState(1,D3DTSS_ALPHAOP,D3DTOP_DISABLE);
            device->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);device->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);device->SetSamplerState(0,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
            device->SetSamplerState(0,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);device->SetSamplerState(0,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);device->SetSamplerState(0,D3DSAMP_SRGBTEXTURE,FALSE);
            Canvas c{device,project,user,float(desc.Width),float(desc.Height),view,head};
            if(wire){
                float axis[3]{},length=0;
                for(unsigned a=0;a<3;++a){axis[a]=frame.wire[1][a]-frame.wire[0][a];length+=axis[a]*axis[a];}
                length=std::sqrt(length);
                if(length>.01f*frame.units){
                    const float sag=std::max(0.f,.5f*frame.units-length)*.06f;
                    for(unsigned i=0;i<12;++i){float p[2][3]{};
                        for(unsigned end=0;end<2;++end){const float t=float(i+end)/12;
                            for(unsigned a=0;a<3;++a)p[end][a]=frame.wire[0][a]+axis[a]*t;
                            p[end][1]-=4*t*(1-t)*sag;}
                        c.WireSegment(p[0],p[1]);}
                }
            }
            if(ring)DrawRing(c,*ring,desc,frame.units);
        }device->EndScene();
    }
    device->SetRenderTarget(0,oldTarget);device->SetDepthStencilSurface(oldDepth);overlayState.state->Apply();
    if(oldDepth)oldDepth->Release();oldTarget->Release();
}
}
void ResetRingDevice(){ringDepth.Reset();overlayState.Reset();}
void PrepareInventory(const VRQuickInventory::Frame& frame,const NativeInventoryMesh::Source& source,std::uint32_t pair){
    if(!frame.count||frame.count>VRQuickInventory::Capacity||frame.selected>=frame.count)return;
    Ring ring{};ring.frame=frame;ring.source=source;ring.pair=pair;
    bool budget=previews.Start(ring);
    previews.Get(ring,frame.entries[frame.selected],budget);
    for(unsigned n=1;n<VRWristRing::Visible&&budget;++n){
        const auto offset=n%2?int((n+1)/2):-int(n/2);
        const auto index=VRWristRing::Wrap(int(frame.selected)+offset,int(frame.count));
        previews.Get(ring,frame.entries[index],budget);
    }
}
Stats Snapshot(){return {frames.load(),vitals.load(),watchDraws.load(),0,leftWristFrames.load(),0,0,0,0,nativeMenus.load(),{weaponIcons[0].load(),weaponIcons[1].load()},{weaponAmmo[0].load(),weaponAmmo[1].load()},ringModels.load(),ringFrames.load(),ringTextured.load()};}
void Draw(IDirect3DDevice9* device,IDirect3DSurface9* target,Project project,void* user,const float view[9],const float head[3],
    const Frame& frame,bool inventoryOnly,std::uint32_t pair,unsigned eye,unsigned nativeHud,const VRQuickInventory::Frame* ring,const VRWristRing::Wrist* wrist,const NativeInventoryMesh::Source* source){
    struct SharedOverlay {Frame frame{};float basis[9]{},head[3]{};DWORD tick=0;};
    SharedOverlay overlay{};overlay.frame=frame;std::memcpy(overlay.basis,view,36);std::memcpy(overlay.head,head,12);overlay.tick=GetTickCount();
    const StereoPose::Frame pass{pair,eye,pair!=0};
    const auto owner=reinterpret_cast<std::uintptr_t>(device);
    thread_local StereoPose::Latch<bool> ringGate;
    thread_local StereoPose::Latch<Ring> pairedRing;
    thread_local Ring quick{};
    bool ringOpen=false;
    if(ringGate.Read(pass,owner,0,overlay.tick,ringOpen)){
        ringOpen=ringOpen&&pairedRing.Read(pass,owner,0,overlay.tick,quick);
    }else {
        ringOpen=ring&&wrist&&ring->open&&ring->selected<ring->count&&ring->count<=VRQuickInventory::Capacity&&
            overlay.tick-ring->tick<180&&VRContextUILogic::Finite(wrist->position)&&
            VRContextUILogic::ValidBasis(wrist->axes)&&!frame.inventoryOpen;
        ringGate.Resolve(pass,owner,0,overlay.tick,ringOpen);
        if(ringOpen){
            thread_local VRWristRing::Motion motion;
            thread_local std::uint32_t previewStarted=0;
            if(motion.serial!=ring->serial||overlay.tick-motion.tick>250)previewStarted=overlay.tick;
            quick.frame=*ring;quick.wrist=*wrist;quick.pair=pair;
            quick.source=source?*source:NativeInventoryMesh::Source{};
            const auto full=ring->total?ring->total:ring->count;
            quick.spin=motion.Update(ring->serial,overlay.tick,int((ring->first+ring->selected)%full),int(full));
            quick.yaw=VRWristRing::PreviewYaw::At(overlay.tick-previewStarted);
            pairedRing.Resolve(pass,owner,0,overlay.tick,quick);
        }
    }
    thread_local StereoPose::Latch<SharedOverlay> latch;
    latch.Resolve(pass,owner,0,overlay.tick,overlay);
    if(inventoryOnly&&!overlay.frame.menu.open&&!(overlay.frame.reveal&VRContextUILogic::Info)&&!ringOpen)return;
    Render(device,target,project,user,overlay.basis,overlay.head,overlay.frame,overlay.tick,nativeHud,
           ringOpen&&!overlay.frame.inventoryOpen?&quick:nullptr);
}
}
