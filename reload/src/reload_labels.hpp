#pragma once
#include <windows.h>
#include <d3d9.h>
#include <cstring>
#include <algorithm>
#include "../../src/vr_label_style.hpp"
namespace ReloadLabels {
// One small native-font atlas, cached on the render thread. Managed D3D9
// storage survives Reset; device changes release the old atlas.
struct Atlas {
    IDirect3DTexture9* texture=nullptr;IDirect3DDevice9* owner=nullptr;int widths[8]{};
    ~Atlas(){if(texture)texture->Release();}
    bool Ready(IDirect3DDevice9* d){
        if(texture&&owner==d)return true;
        if(texture){texture->Release();texture=nullptr;}owner=d;
        constexpr int width=1024,height=1024;
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;
        info.bmiHeader.biHeight=-height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
        HDC dc=CreateCompatibleDC(nullptr);if(!dc)return false;void* bits=nullptr;
        const auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        if(!bitmap){DeleteDC(dc);return false;}
        const auto oldBitmap=SelectObject(dc,bitmap);std::memset(bits,0,width*height*4);
        const auto font=CreateFontW(-25,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        const auto oldFont=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(255,255,255));
        const wchar_t* keys[]{L"",L"A/X",L"GRIP",L"UP",L"GRIP",L"!",L"GRIP",L"X/A"};
        const wchar_t* rows[]{L"",L"Eject magazine",L"Grab magazine",L"Align with magwell",L"Pull slide",L"No spare ammunition",L"Pick up magazine",L"Insert magazine"};
        for(unsigned i=1;i<8;++i)widths[i]=VRLabelStyle::Paint(dc,i*64,keys[i],rows[i]);
        // Fixed glyph cells keep changing ammo counts out of GDI and texture
        // uploads during play. ASCII and uppercase glyphs for localized game text.
        for(unsigned i=0;i<128;++i){const wchar_t glyph[]{wchar_t(i<95?32+i:i<127?0x410+i-95:0x401),0};
            RECT r{int(i%32)*32,512+int(i/32)*32,int(i%32+1)*32,544+int(i/32)*32};
            DrawTextW(dc,glyph,1,&r,DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);}
        GdiFlush();auto* pixels=static_cast<DWORD*>(bits);
        VRUIStyle::Finalize(pixels,width,512);
        for(int i=width*512;i<width*height;++i){const auto alpha=std::max({pixels[i]&255,(pixels[i]>>8)&255,(pixels[i]>>16)&255});pixels[i]=0xffffffu|(alpha<<24);}
        bool ok=SUCCEEDED(d->CreateTexture(width,height,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture,nullptr));
        D3DLOCKED_RECT locked{};if(ok){ok=SUCCEEDED(texture->LockRect(0,&locked,nullptr,0));if(ok){
            for(int y=0;y<height;++y)std::memcpy(static_cast<unsigned char*>(locked.pBits)+locked.Pitch*y,pixels+y*width,width*4);texture->UnlockRect(0);}}
        SelectObject(dc,oldFont);if(font)DeleteObject(font);SelectObject(dc,oldBitmap);DeleteObject(bitmap);DeleteDC(dc);
        if(!ok&&texture){texture->Release();texture=nullptr;}return ok;
    }
};
inline thread_local Atlas atlas;
inline HRESULT Prepare(IDirect3DDevice9* device){
    if(!atlas.Ready(device))return S_FALSE;
    HRESULT hr=device->SetTexture(0,atlas.texture);if(FAILED(hr))return hr;
    device->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1);
    device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_MODULATE);device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);device->SetTextureStageState(0,D3DTSS_COLORARG2,D3DTA_DIFFUSE);
    device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_MODULATE);device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE);device->SetTextureStageState(0,D3DTSS_ALPHAARG2,D3DTA_DIFFUSE);
    device->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);device->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
    device->SetSamplerState(0,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);device->SetSamplerState(0,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
    return S_OK;
}
inline HRESULT Draw(IDirect3DDevice9* device,float x,float y,float height,unsigned row,DWORD color){
    if(row<1||row>7)return S_FALSE;const auto setup=Prepare(device);if(setup!=S_OK)return setup;
    struct Vertex{float x,y,z,rhw;DWORD color;float u,v;};
    color=(color&0xff000000u)|0xffffffu;
    const float width=height*atlas.widths[row]/64.f,x0=x-width*.5f,x1=x+width*.5f,y0=y,y1=y+height;
    const float v0=row/16.f,v1=(row+1)/16.f;
    const Vertex q[]{{x0,y0,0,1,color,0,v0},{x1,y0,0,1,color,atlas.widths[row]/1024.f,v0},{x0,y1,0,1,color,0,v1},{x1,y1,0,1,color,atlas.widths[row]/1024.f,v1}};
    return device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,q,sizeof(Vertex));
}
inline HRESULT DrawString(IDirect3DDevice9* device,float x,float y,float height,const wchar_t* text,DWORD color){
    if(!text||!text[0])return S_FALSE;
    const auto setup=Prepare(device);if(setup!=S_OK)return setup;
    struct Vertex{float x,y,z,rhw;DWORD color;float u,v;};Vertex vertices[96*6]{};
    unsigned count=0;while(count<95&&text[count])++count;
    const float advance=height*.65f,left=x-count*advance*.5f;
    for(unsigned i=0;i<count;++i){const auto c=unsigned(text[i]);
        const unsigned glyph=c>=32&&c<=126?c-32:c>=0x410&&c<=0x42f?95+c-0x410:c==0x401?127:unsigned('?' -32);
        const float u0=(glyph%32)/32.f,u1=(glyph%32+1)/32.f,v0=(16+glyph/32)/32.f,v1=(17+glyph/32)/32.f;
        const float x0=left+i*advance,x1=x0+advance;
        const Vertex q[]{{x0,y,0,1,color,u0,v0},{x1,y,0,1,color,u1,v0},{x0,y+height,0,1,color,u0,v1},
            {x0,y+height,0,1,color,u0,v1},{x1,y,0,1,color,u1,v0},{x1,y+height,0,1,color,u1,v1}};
        std::memcpy(vertices+i*6,q,sizeof(q));}
    return device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,count*2,vertices,sizeof(Vertex));
}
}
