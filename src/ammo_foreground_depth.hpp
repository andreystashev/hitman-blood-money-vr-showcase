#pragma once

#include "gpu_frame_objects.hpp"
#include <d3d9.h>
#include <array>
#include <cmath>

namespace AmmoForegroundDepth {
struct Bounds {
    float center[3]{}, basis[9]{}, half[3]{};
};
struct View {
    float position[3]{}, basis[9]{}, projection[16]{};
    std::array<Bounds, 16> ammo{};
    unsigned count=0;
    bool heldAmmo=false;
    bool draggedBody=false;
    bool keepWorldDepth=false;
};
using ReadView=bool (*)(View&);
using Clear=HRESULT (STDMETHODCALLTYPE *)(IDirect3DDevice9*,DWORD,const D3DRECT*,DWORD,D3DCOLOR,float,DWORD);
using Draw=HRESULT (STDMETHODCALLTYPE *)(IDirect3DDevice9*,D3DPRIMITIVETYPE,UINT,UINT,UINT,const void*,D3DFORMAT,const void*,UINT);

struct Vertex {float x,y,z,w;};
struct Volume {
    Vertex corners[8]{};
};

inline bool Project(const View& view,const Bounds& bounds,Volume& mesh) {
    float delta[3]{};
    for(unsigned a=0;a<3;++a)delta[a]=bounds.center[a]-view.position[a];
    const auto& projection=view.projection;
    unsigned outside=0x3f;
    for(unsigned i=0;i<8;++i) {
        float camera[4]{0,0,0,1};
        for(unsigned a=0;a<3;++a) {
            float world=delta[a];
            for(unsigned axis=0;axis<3;++axis)
                world+=((i&(1u<<axis))?1.f:-1.f)*bounds.half[axis]*bounds.basis[(2-axis)*3+a];
            for(unsigned axis=0;axis<3;++axis)camera[axis]+=view.basis[(2-axis)*3+a]*world;
        }
        float clip[4]{};
        for(unsigned c=0;c<4;++c)for(unsigned r=0;r<4;++r)clip[c]+=camera[r]*projection[r*4+c];
        for(float v:clip)if(!std::isfinite(v))return false;
        const auto x=clip[0],y=clip[1],z=clip[2],w=clip[3];
        outside&=(x < -w?1u:0u)|(x > w?2u:0u)|(y < -w?4u:0u)|(y > w?8u:0u)|(z < 0?16u:0u)|(z > w?32u:0u);
        mesh.corners[i]={clip[0],clip[1],clip[2],clip[3]};
    }
    // Let hardware clip boxes that cross a frustum plane. Depth-fail counting
    // still works on the far side when a box crosses the near plane.
    return outside==0;
}

struct State {D3DRENDERSTATETYPE key; DWORD value;};
inline constexpr State NoColor[]{{D3DRS_COLORWRITEENABLE,0},{D3DRS_COLORWRITEENABLE1,0},
    {D3DRS_COLORWRITEENABLE2,0},{D3DRS_COLORWRITEENABLE3,0}};
template<std::size_t Size> bool Set(IDirect3DDevice9* device,const State (&states)[Size]) {
    for(const auto& state:states)if(FAILED(device->SetRenderState(state.key,state.value)))return false;
    return true;
}

inline bool DrawVolume(IDirect3DDevice9* device,Draw draw,const Volume& mesh) {
    constexpr WORD indices[]{
        0,2,4,4,2,6,1,3,5,5,3,7,
        0,4,1,1,4,5,2,6,3,3,6,7,
        0,1,2,2,1,3,4,5,6,6,5,7
    };
    return SUCCEEDED(draw(device,D3DPT_TRIANGLELIST,0,8,12,indices,D3DFMT_INDEX16,mesh.corners,sizeof(Vertex)));
}
inline bool MarkVolume(IDirect3DDevice9* device,Draw draw,const Volume& mesh) {
    // Bit 0 is set where existing depth lies between the front and back faces.
    constexpr State count[]{{D3DRS_ZFUNC,D3DCMP_LESSEQUAL},{D3DRS_STENCILFUNC,D3DCMP_ALWAYS},
        {D3DRS_STENCILWRITEMASK,1},{D3DRS_STENCILZFAIL,D3DSTENCILOP_INVERT},{D3DRS_STENCILPASS,D3DSTENCILOP_KEEP}};
    return Set(device,count)&&DrawVolume(device,draw,mesh);
}
inline bool Mark(IDirect3DDevice9* device,Draw draw,const Volume& mesh) {
    // Add the marked pixels to the union in bit 1 and release bit 0 for the next item.
    constexpr State merge[]{{D3DRS_ZFUNC,D3DCMP_ALWAYS},{D3DRS_STENCILFUNC,D3DCMP_NOTEQUAL},
        {D3DRS_STENCILMASK,1},{D3DRS_STENCILREF,2},{D3DRS_STENCILWRITEMASK,3},{D3DRS_STENCILPASS,D3DSTENCILOP_REPLACE}};
    return MarkVolume(device,draw,mesh)&&Set(device,merge)&&DrawVolume(device,draw,mesh);
}

class Program {
    IDirect3DDevice9* owner=nullptr;
    GPUFrame::Object<IDirect3DVertexDeclaration9> declaration;
    GPUFrame::Object<IDirect3DVertexShader9> vertex;
    GPUFrame::Object<IDirect3DPixelShader9> pixel;
public:
    bool Ready(IDirect3DDevice9* device) {
        if(owner!=device){owner=device;declaration.Reset();vertex.Reset();pixel.Reset();}
        constexpr D3DVERTEXELEMENT9 elements[]{{0,0,D3DDECLTYPE_FLOAT4,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,0},D3DDECL_END()};
        // Pass through clip-space vertices and produce a colour without textures.
        constexpr DWORD vs[]{0xfffe0200,0x0200001f,0x80000000,0x900f0000,0x02000001,0xc00f0000,0x90e40000,0x0000ffff};
        constexpr DWORD ps[]{0xffff0200,0x02000001,0x800f0800,0xa0e40000,0x0000ffff};
        return (declaration.p||SUCCEEDED(device->CreateVertexDeclaration(elements,declaration.Put())))&&
            (vertex.p||SUCCEEDED(device->CreateVertexShader(vs,vertex.Put())))&&
            (pixel.p||SUCCEEDED(device->CreatePixelShader(ps,pixel.Put())));
    }
    bool Bind(IDirect3DDevice9* device) {
        return SUCCEEDED(device->SetVertexDeclaration(declaration.p))&&SUCCEEDED(device->SetVertexShader(vertex.p))&&
            SUCCEEDED(device->SetPixelShader(pixel.p));
    }
};

// Mark the held meshes and any nearby loose ammo. Native foreground mode
// clears the remaining scene depth. Tracked world mode keeps it and uses
// the mark only to restore opaque coverage for carried scene objects.
template<class MarkHeldMeshes>
bool ClearAroundAmmo(IDirect3DDevice9* device,Clear clear,Draw draw,const View& view,D3DCOLOR color,
                     bool hasExactDepth,bool sceneCoverage,MarkHeldMeshes markHeldMeshes) {
    D3DVIEWPORT9 viewport{};
    if(FAILED(device->GetViewport(&viewport))||!viewport.Width||!viewport.Height||
       viewport.MinZ!=0.f||viewport.MaxZ!=1.f)return false;
    std::array<Volume,16> meshes{};
    unsigned count=0;
    for(unsigned i=0;i<view.count&&i<view.ammo.size();++i) {
        Volume mesh{};
        if(Project(view,view.ammo[i],mesh))meshes[count++]=mesh;
    }
    if(!count&&!hasExactDepth)return false;
    thread_local Program program;
    if(!program.Ready(device))return false;
    GPUFrame::Object<IDirect3DStateBlock9> saved;
    if(FAILED(device->CreateStateBlock(D3DSBT_ALL,saved.Put())))return false;
    constexpr State mask[]{
        {D3DRS_SCISSORTESTENABLE,FALSE},{D3DRS_CULLMODE,D3DCULL_NONE},{D3DRS_FILLMODE,D3DFILL_SOLID},
        {D3DRS_ZENABLE,D3DZB_TRUE},{D3DRS_ZWRITEENABLE,FALSE},{D3DRS_DEPTHBIAS,0},{D3DRS_SLOPESCALEDEPTHBIAS,0},
        {D3DRS_STENCILENABLE,TRUE},{D3DRS_STENCILFAIL,D3DSTENCILOP_KEEP},{D3DRS_STENCILZFAIL,D3DSTENCILOP_KEEP},
        {D3DRS_TWOSIDEDSTENCILMODE,FALSE},{D3DRS_ALPHATESTENABLE,FALSE},{D3DRS_ALPHABLENDENABLE,FALSE},
        {D3DRS_CLIPPLANEENABLE,0},{D3DRS_MULTISAMPLEMASK,~0u}};
    constexpr State background[]{{D3DRS_ZFUNC,D3DCMP_ALWAYS},{D3DRS_ZWRITEENABLE,TRUE},{D3DRS_STENCILPASS,D3DSTENCILOP_KEEP},
        {D3DRS_STENCILFUNC,D3DCMP_EQUAL},{D3DRS_STENCILMASK,2},{D3DRS_STENCILREF,0}};
    const auto bind=[&]{return program.Bind(device)&&Set(device,NoColor)&&Set(device,mask);};
    bool okay=SUCCEEDED(clear(device,0,nullptr,D3DCLEAR_STENCIL,color,1.f,0));
    if(okay&&hasExactDepth)okay=markHeldMeshes()&&SUCCEEDED(saved->Apply());
    okay=okay&&bind();
    for(unsigned i=0;i<count&&okay;++i)okay=Mark(device,draw,meshes[i]);
    if(okay) {
        // A triangle drawn exactly on the far plane was discarded by the
        // D3D9 driver. One representable step inward covers the same range.
        const float farDepth=std::nextafter(1.f,0.f);
        const Vertex quad[]{{-1,1,farDepth,1},{1,1,farDepth,1},{-1,-1,farDepth,1},{1,-1,farDepth,1}};
        constexpr WORD indices[]{0,1,2,2,1,3};
        GPUFrame::Object<IDirect3DSurface9> target;
        D3DSURFACE_DESC targetDesc{};
        if(hasExactDepth&&sceneCoverage&&SUCCEEDED(device->GetRenderTarget(0,target.Put()))&&
           SUCCEEDED(target->GetDesc(&targetDesc))&&
           (targetDesc.Format==D3DFMT_A8R8G8B8||targetDesc.Format==D3DFMT_A8B8G8R8||targetDesc.Format==D3DFMT_A2R10G10B10)){
            // Bit 2 identifies the actual visible pack mesh. Shared template
            // draws and neighbouring pickup volumes never set it on their own.
            constexpr State coverage[]{{D3DRS_COLORWRITEENABLE,D3DCOLORWRITEENABLE_ALPHA},
                {D3DRS_ZFUNC,D3DCMP_ALWAYS},{D3DRS_STENCILFUNC,D3DCMP_EQUAL},{D3DRS_STENCILREF,4},
                {D3DRS_STENCILMASK,4},{D3DRS_STENCILPASS,D3DSTENCILOP_KEEP}};
            constexpr float opaque[]{1,1,1,1};
            okay=Set(device,coverage)&&SUCCEEDED(device->SetPixelShaderConstantF(0,opaque,1))&&
                SUCCEEDED(draw(device,D3DPT_TRIANGLELIST,0,4,2,indices,D3DFMT_INDEX16,quad,sizeof(Vertex)))&&Set(device,NoColor);
        }
        if(!view.keepWorldDepth)
            okay=okay&&Set(device,background)&&SUCCEEDED(draw(device,D3DPT_TRIANGLELIST,0,4,2,indices,D3DFMT_INDEX16,quad,sizeof(Vertex)));
    }
    const bool restored=SUCCEEDED(saved->Apply());
    return okay&&restored&&SUCCEEDED(clear(device,0,nullptr,D3DCLEAR_STENCIL,color,1.f,0));
}
}
