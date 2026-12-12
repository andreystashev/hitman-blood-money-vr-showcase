#pragma once
#include <d3d9.h>
#include "pickup_outline_edge.hpp"
namespace PickupOutlineMask {
struct State {
    IDirect3DDevice9* device=nullptr;IDirect3DTexture9* texture=nullptr;IDirect3DPixelShader9* edge=nullptr;unsigned width=0,height=0;
    void Clear(){if(texture)texture->Release();if(edge)edge->Release();texture=nullptr;edge=nullptr;width=height=0;}
};
inline thread_local State state;
inline void Clear(){state.Clear();}
// Fallback for selected opaque skinned meshes. Preserve their vertex shader
// and bone palette; composite only OUTSIDE the mask in one screen draw.
template<class Draw>bool Render(IDirect3DDevice9* d,IDirect3DPixelShader9* white,const PickupOutlineBridge::Frame& frame,Draw draw){
    if(state.device!=d){state.Clear();state.device=d;}
    IDirect3DSurface9 *target=nullptr,*mask=nullptr;IDirect3DStateBlock9* saved=nullptr;D3DSURFACE_DESC desc{};D3DVIEWPORT9 vp{};
    if(FAILED(d->GetRenderTarget(0,&target))||!target)return false;
    bool okay=SUCCEEDED(target->GetDesc(&desc))&&desc.MultiSampleType==D3DMULTISAMPLE_NONE&&SUCCEEDED(d->GetViewport(&vp));
    if(okay&&(!state.texture||state.width!=desc.Width||state.height!=desc.Height)){
        if(state.texture)state.texture->Release();state.texture=nullptr;
        okay=SUCCEEDED(d->CreateTexture(desc.Width,desc.Height,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&state.texture,nullptr));state.width=desc.Width;state.height=desc.Height;
    }
    if(okay&&!state.edge)okay=SUCCEEDED(d->CreatePixelShader(reinterpret_cast<const DWORD*>(PickupOutlineEdge::Code),&state.edge));
    okay=okay&&state.texture&&SUCCEEDED(state.texture->GetSurfaceLevel(0,&mask))&&SUCCEEDED(d->CreateStateBlock(D3DSBT_ALL,&saved))&&SUCCEEDED(saved->Capture());
    if(!okay){if(saved)saved->Release();if(mask)mask->Release();target->Release();return false;}
    const float fill[]{1,1,1,1};
    okay=SUCCEEDED(d->SetRenderTarget(0,mask))&&SUCCEEDED(d->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0))&&
        SUCCEEDED(d->SetPixelShader(white))&&SUCCEEDED(d->SetPixelShaderConstantF(0,fill,1))&&
        SUCCEEDED(d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE))&&SUCCEEDED(d->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE))&&
        SUCCEEDED(d->SetRenderState(D3DRS_COLORWRITEENABLE,15))&&SUCCEEDED(draw());
    okay=SUCCEEDED(d->SetRenderTarget(0,target))&&okay;saved->Apply();
    if(okay){
        const float step[]{frame.widthPixels/desc.Width,0,0,frame.widthPixels/desc.Height};
        const float tint[]{((frame.color>>16)&255)/255.f,((frame.color>>8)&255)/255.f,(frame.color&255)/255.f,(frame.color>>24)/255.f};
        d->SetVertexShader(nullptr);d->SetPixelShader(state.edge);d->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1);
        d->SetTexture(0,state.texture);d->SetPixelShaderConstantF(0,step,1);d->SetPixelShaderConstantF(1,tint,1);
        d->SetRenderState(D3DRS_ZENABLE,FALSE);d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE);d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
        d->SetRenderState(D3DRS_STENCILENABLE,FALSE);d->SetRenderState(D3DRS_FOGENABLE,FALSE);d->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);
        d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,FALSE);
        d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);d->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);
        d->SetRenderState(D3DRS_COLORWRITEENABLE,7);
        d->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_POINT);d->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_POINT);d->SetSamplerState(0,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
        d->SetSamplerState(0,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);d->SetSamplerState(0,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
        struct V{float x,y,z,w,u,v;};const float x=vp.X-.5f,y=vp.Y-.5f,u=float(vp.X)/desc.Width,v=float(vp.Y)/desc.Height,ur=float(vp.X+vp.Width)/desc.Width,vb=float(vp.Y+vp.Height)/desc.Height;
        const V quad[]{{x,y,0,1,u,v},{x+vp.Width,y,0,1,ur,v},{x,y+vp.Height,0,1,u,vb},{x+vp.Width,y+vp.Height,0,1,ur,vb}};
        okay=SUCCEEDED(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(V)));
    }
    const bool restored=SUCCEEDED(saved->Apply());saved->Release();mask->Release();target->Release();return okay&&restored;
}
}
