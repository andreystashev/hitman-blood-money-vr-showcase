#pragma once
#include <d3d9.h>
#include <atomic>
#include <algorithm>
#include "pickup_outline_bridge.hpp"
#include "pickup_outline_math.hpp"
#include "pickup_outline_view.hpp"
#include "pickup_outline_native.hpp"
#include "pickup_outline_shader.hpp"
#include "pickup_outline_diagnostic.hpp"
#include "pickup_outline_mask.hpp"
namespace PickupOutline {
using Read=bool(*)(PickupOutlineBridge::Frame&);
using ReadView=bool(*)(View&);
inline std::atomic<Read> reader{nullptr};
inline std::atomic<ReadView> viewReader{nullptr};
inline std::atomic<unsigned long> matched{0},drawn{0},errors{0};
inline std::atomic<unsigned long> seen{0},sceneViews{0},candidates{0},opaque{0};
inline std::atomic<unsigned long> nativeMatched{0},shaderRejected{0};
inline thread_local unsigned depth=0;
struct Shader {
    IDirect3DDevice9* device=nullptr;IDirect3DPixelShader9* pixel=nullptr;
    struct Vertex {IDirect3DVertexShader9 *source=nullptr,*patched=nullptr;unsigned constant=0;};
    std::vector<Vertex> vertices;Vertex active{};
    void Clear(){PickupOutlineMask::Clear();if(pixel)pixel->Release();pixel=nullptr;for(auto& v:vertices){v.source->Release();if(v.patched)v.patched->Release();}vertices.clear();active={};}
    ~Shader(){Clear();}
    bool Ready(IDirect3DDevice9* d){
        if(device!=d){Clear();device=d;}
        if(pixel)return true;
        const DWORD code[]{0xffff0200,0x02000001,0x800f0800,0xa0e40000,0x0000ffff};
        return SUCCEEDED(d->CreatePixelShader(code,&pixel));
    }
    bool VertexReady(IDirect3DDevice9* d,const PickupOutlineBridge::Frame& frame,const View& view){
        IDirect3DVertexShader9* source=nullptr;if(FAILED(d->GetVertexShader(&source))||!source)return false;
        for(auto& v:vertices)if(v.source==source){source->Release();active=v;return active.patched!=nullptr;}
        if(vertices.size()>=64){source->Release();return false;}
        Vertex v{};v.source=source;UINT bytes=0;D3DCAPS9 caps{};PickupOutlineShader::Program program;
        if(SUCCEEDED(source->GetFunction(nullptr,&bytes))&&bytes&&bytes<=65536&&bytes%4==0&&SUCCEEDED(d->GetDeviceCaps(&caps))){
            std::vector<std::uint32_t> code(bytes/4);
            if(SUCCEEDED(source->GetFunction(code.data(),&bytes))&&PickupOutlineShader::Patch(code,caps.MaxVertexShaderConst,program)){
                v.constant=program.constant;d->CreateVertexShader(reinterpret_cast<const DWORD*>(program.words.data()),&v.patched);}
            RecordShader(d,code,v.patched!=nullptr,frame,view);}
        vertices.push_back(v);active=v;return v.patched!=nullptr;
    }
};
inline thread_local Shader shader;
template<class Draw> HRESULT Render(IDirect3DDevice9* d,D3DPRIMITIVETYPE type,Draw forward){
    const auto readView=viewReader.load();if(!readView||depth||(type!=D3DPT_TRIANGLELIST&&type!=D3DPT_TRIANGLESTRIP))return forward();
    ++seen;
    if(!PickupOutlineNative::object)return forward();
    PickupOutlineBridge::Frame direct{};
    const auto* selection=PickupOutlineNative::selection;
    if(!selection){
        const auto read=reader.load();
        if(!read||!read(direct))return forward();
        selection=&direct;
    }
    const auto& frame=*selection;
    View view{};
    if(!frame.enabled||!(frame.color>>24)||GetTickCount()-frame.tick>100||
       (!frame.items[0].ref&&!frame.items[1].ref)||!readView(view))return forward();
    ++candidates;
    if(!std::isfinite(frame.widthPixels)||frame.widthPixels<.5f||frame.widthPixels>16)return forward();
    DWORD z=0,colorWrite=0,blend=0,cutout=0;IDirect3DVertexShader9* vs=nullptr;
    if(FAILED(d->GetRenderState(D3DRS_ZENABLE,&z))||!z||FAILED(d->GetRenderState(D3DRS_COLORWRITEENABLE,&colorWrite))||!colorWrite||
       FAILED(d->GetRenderState(D3DRS_ALPHABLENDENABLE,&blend))||blend||
       FAILED(d->GetRenderState(D3DRS_ALPHATESTENABLE,&cutout))||cutout||
       FAILED(d->GetVertexShader(&vs))||!vs)return forward();
    vs->Release();float rows[16]{};
    if(FAILED(d->GetVertexShaderConstantF(0,rows,4)))return forward();
    ++opaque;
    bool selected=false;unsigned slot=0;
    // Projection equality does not identify a model: static room batches and
    // an item at the origin can share the same WVP. Require the native draw
    // scope's verified object, including for the skinned-mask fallback.
    for(unsigned h=0;h<2;++h){const auto& item=frame.items[h];
        if(item.ref&&item.object&&item.object==PickupOutlineNative::object){selected=true;slot=h;++nativeMatched;break;}}
    if(!selected)return forward();++matched;
    D3DVIEWPORT9 viewport{};IDirect3DStateBlock9* state=nullptr;
    if(FAILED(d->GetViewport(&viewport))||!viewport.Width||!viewport.Height||!shader.Ready(d)||
       FAILED(d->CreateStateBlock(D3DSBT_ALL,&state))){++errors;return forward();}
    if(!shader.VertexReady(d,frame,view)){
        state->Release();++depth;const bool okay=PickupOutlineMask::Render(d,shader.pixel,frame,forward);--depth;
        if(okay)++drawn;else ++shaderRejected;return forward();
    }
    if(FAILED(state->Capture())){state->Release();++errors;return forward();}
    float originalOffset[4]{};const auto offsetRegister=shader.active.constant;
    if(FAILED(d->GetVertexShaderConstantF(offsetRegister,originalOffset,1))){state->Release();++errors;return forward();}
    ++depth;
    const float opacity=1-std::pow(1-((frame.color>>24)&255)/255.f,.25f);
    const float rgba[]{((frame.color>>16)&255)/255.f,((frame.color>>8)&255)/255.f,(frame.color&255)/255.f,opacity};
    bool okay=SUCCEEDED(d->SetPixelShader(shader.pixel))&&SUCCEEDED(d->SetPixelShaderConstantF(0,rgba,1))&&
        SUCCEEDED(d->SetVertexShader(shader.active.patched));
    const struct Setting{D3DRENDERSTATETYPE name;DWORD value;} settings[]{
        {D3DRS_ZWRITEENABLE,FALSE},{D3DRS_ZFUNC,D3DCMP_LESSEQUAL},{D3DRS_ALPHATESTENABLE,FALSE},
        {D3DRS_ALPHABLENDENABLE,TRUE},{D3DRS_SRCBLEND,D3DBLEND_SRCALPHA},{D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA},
        {D3DRS_BLENDOP,D3DBLENDOP_ADD},{D3DRS_FOGENABLE,FALSE},{D3DRS_STENCILENABLE,FALSE},
        {D3DRS_SEPARATEALPHABLENDENABLE,FALSE},{D3DRS_COLORWRITEENABLE,7}};
    for(const auto& s:settings)okay=SUCCEEDED(d->SetRenderState(s.name,s.value))&&okay;
    // Restrict the actual mesh contour to the nearby magazine well / slide.
    // Projection is recomputed for this eye, using its frozen scene view.
    const auto& item=frame.items[slot];
    if(item.radius>0){
        float p[3]{},x=0,y=0,z=0;for(unsigned a=0;a<3;++a)p[a]=item.region[a]-view.position[a];
        for(unsigned a=0;a<3;++a){x+=p[a]*view.basis[6+a];y+=p[a]*view.basis[3+a];z+=p[a]*view.basis[a];}
        const float sx=2/(view.fov[0]+view.fov[1]),sy=2/(view.fov[2]+view.fov[3]);
        const float bx=(view.fov[0]-view.fov[1])/(view.fov[0]+view.fov[1]),by=(view.fov[3]-view.fov[2])/(view.fov[2]+view.fov[3]);
        if(!std::isfinite(item.radius)||item.radius>100||!std::isfinite(z)||z<=1)okay=false;
        else {
            const float cx=viewport.X+viewport.Width*(1+sx*x/z+bx)*.5f,cy=viewport.Y+viewport.Height*(1-sy*y/z-by)*.5f;
            const float rx=viewport.Width*sx*item.radius/z*.5f+frame.widthPixels,ry=viewport.Height*sy*item.radius/z*.5f+frame.widthPixels;
            RECT clip{LONG(std::max(float(viewport.X),cx-rx)),LONG(std::max(float(viewport.Y),cy-ry)),
                LONG(std::min(float(viewport.X+viewport.Width),cx+rx)),LONG(std::min(float(viewport.Y+viewport.Height),cy+ry))};
            okay=clip.right>clip.left&&clip.bottom>clip.top&&SUCCEEDED(d->SetScissorRect(&clip))&&
                SUCCEEDED(d->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE))&&okay;
        }
    }
    // Replay the actual selected mesh with a one-pixel clip-space offset.
    // The untouched native draw covers its interior immediately afterwards.
    constexpr float offsets[8][2]{{-1,0},{1,0},{0,-1},{0,1},{-.707f,-.707f},{.707f,-.707f},{-.707f,.707f},{.707f,.707f}};
    for(const auto& offset:offsets){if(!okay)break;
        const float shifted[]{2*frame.widthPixels*offset[0]/viewport.Width,2*frame.widthPixels*offset[1]/viewport.Height,0,0};
        okay=SUCCEEDED(d->SetVertexShaderConstantF(offsetRegister,shifted,1))&&SUCCEEDED(forward());if(okay)++drawn;}
    const bool restored=SUCCEEDED(state->Apply());state->Release();
    const bool constantsRestored=SUCCEEDED(d->SetVertexShaderConstantF(offsetRegister,originalOffset,1));--depth;
    if(!okay||!restored||!constantsRestored)++errors;
    return forward();
}
}
