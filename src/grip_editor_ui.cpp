#include "grip_editor_ui.hpp"
#include <d3d9.h>
#include <vector>
#include <cstring>
#include <cwchar>
namespace GripEditorUI {namespace {
constexpr int Width=640,Height=832;
IDirect3DTexture9* texture=nullptr;IDirect3DDevice9* textureDevice=nullptr;
GripBridge::State cached{};bool haveCached=false;
const wchar_t* rows[]={L"Socket",L"Weapon",L"Socket X (right)",L"Socket Y (up)",L"Socket Z (forward)",L"Grip radius",L"Hand",L"Hand X",L"Hand Y",L"Hand Z",L"Pitch X",L"Yaw Y",L"Roll Z",L"Finger curl",L"Elbow rotation",L"Adjustment step",L"Profile",L"Save to file",L"Discard changes",L"Restore automatic grip",L"Close",L"Show grip zones"};
void Text(HDC dc,int x,int y,const wchar_t* text){TextOutW(dc,x,y,text,lstrlenW(text));}
bool Image(IDirect3DDevice9* device,const GripBridge::State& source){
    auto key=source;key.tick=0;key.weapon={};key.units=0;
    if(source.direct)key.profile={};
    if(haveCached&&texture&&textureDevice==device&&std::memcmp(&key,&cached,sizeof(key))==0)return true;
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=Width;info.bmiHeader.biHeight=-Height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    HDC dc=CreateCompatibleDC(nullptr);if(!dc)return false;void* pixels=nullptr;HBITMAP image=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);if(!image){DeleteDC(dc);return false;}
    const auto oldImage=SelectObject(dc,image);HBRUSH bg=CreateSolidBrush(RGB(15,23,31));RECT all{0,0,Width,Height};FillRect(dc,&all,bg);DeleteObject(bg);
    HFONT font=CreateFontW(-25,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");const auto oldFont=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(240,244,250));
    Text(dc,24,18,source.direct?L"WEAPON LOCKED":L"VR GRIP EDITOR");wchar_t text[180]{};
    if(source.direct)swprintf(text,180,L"%ls hand: %ls",source.hand==0?L"Left":L"Right",source.socket?L"foregrip":L"grip");
    else swprintf(text,180,L"Type %d / 0x%X   %ls   %ls",source.type,unsigned(source.type),source.owner==0?L"left":L"right",source.dirty?L"* unsaved":L"");Text(dc,24,57,text);
    const wchar_t* status=source.status==1?L"Profile saved in weapon-grips.ini":source.status==2?L"Write failed. Previous file kept.":source.status==3?L"Profile file is invalid. Saving is disabled.":!source.valid?L"Hold a two-handed firearm":L"Yellow is the grip. Blue is the foregrip.";
    SetTextColor(dc,RGB(120,220,235));if(!source.direct)Text(dc,24,95,status);
    if(source.direct){Text(dc,24,95,source.status==2?L"Write failed. F3 retry / F4 cancel":source.status==3?L"Profile file is invalid. Saving is disabled.":source.status==4?L"Move your hand closer to the grip zone":L"Move and rotate the selected hand");Text(dc,24,136,L"F3 save   F2 switch hand   F4 cancel");}
    const unsigned first=source.row>=12?source.row-11:0;
    for(unsigned i=first;!source.direct&&i<std::min(first+12,WeaponGrip::Rows);++i){const int y=150+int(i-first)*45;
        if(i==source.row){HBRUSH b=CreateSolidBrush(RGB(38,71,90));RECT selected{12,y-3,Width-12,y+40};FillRect(dc,&selected,b);DeleteObject(b);}
        SetTextColor(dc,RGB(237,242,248));wchar_t value[90]{};auto profile=source.profile;
        float* field=WeaponGrip::Field(profile,i,source.socket,source.hand);
        if(field){const bool angle=(i>=10&&i<=12)||i==14;swprintf(value,90,angle?L"%.1f°":i==13?L"%.0f %%":L"%.1f cm",*field*(angle?1:i==13?100:100));
            const float low=i==5?.025f:i==13?0:angle?(i==14?-120.f:-180.f):i>=7?-.25f:-1.f;
            const float high=i==5?.25f:i==13?1:angle?(i==14?120.f:180.f):i>=7?.25f:1.f;
            const float fraction=std::clamp((*field-low)/(high-low),0.f,1.f);HBRUSH rail=CreateSolidBrush(RGB(58,83,100));RECT r{340,y+30,600,y+34};FillRect(dc,&r,rail);DeleteObject(rail);HBRUSH knob=CreateSolidBrush(RGB(90,218,235));const int x=340+int(260*fraction);RECT k{x-3,y+26,x+4,y+38};FillRect(dc,&k,knob);DeleteObject(knob);
        }else if(i==0)wcscpy(value,source.socket?L"Foregrip":L"Grip");else if(i==1)swprintf(value,90,L"0x%X",unsigned(source.type));else if(i==6)wcscpy(value,source.hand?L"Right":L"Left");else if(i==15)wcscpy(value,source.fine?L"1 mm / 0.5°":L"5 mm / 2°");else if(i==16)wcscpy(value,source.profile.enabled?L"Enabled":L"Automatic");else if(i==21)wcscpy(value,source.showZones?L"Yes":L"Editor only");else wcscpy(value,L"A");
        Text(dc,24,y,rows[i]);Text(dc,365,y,value);
    }
    SetTextColor(dc,RGB(170,207,224));Text(dc,24,720,L"Left stick ↑↓ row   ←→ adjust");Text(dc,24,756,L"A act    B close    Y+B open");Text(dc,24,791,L"Firing is disabled while editing");
    auto* bits=static_cast<std::uint32_t*>(pixels);for(int i=0;i<Width*Height;++i)bits[i]|=0xFF000000u;
    if(textureDevice!=device&&texture){texture->Release();texture=nullptr;}textureDevice=device;
    bool ok=true;if(!texture)ok=SUCCEEDED(device->CreateTexture(Width,Height,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture,nullptr));
    D3DLOCKED_RECT mapped{};if(ok){ok=SUCCEEDED(texture->LockRect(0,&mapped,nullptr,0));if(ok){for(int y=0;y<Height;++y)std::memcpy(static_cast<unsigned char*>(mapped.pBits)+y*mapped.Pitch,bits+y*Width,Width*4);texture->UnlockRect(0);}}
    SelectObject(dc,oldFont);DeleteObject(font);SelectObject(dc,oldImage);DeleteObject(image);DeleteDC(dc);if(ok){cached=key;haveCached=true;}return ok;
}
struct Line {float x,y,z,rhw;DWORD color;};
}
void Draw(IDirect3DDevice9* device,IDirect3DSurface9* target,Project project,void* user,const float view[9],const float head[3]){
    GripBridge::State editor{};if(!device||!target||!project||!GripBridge::Read(editor)||!editor.legacyUI||(!editor.open&&!editor.showZones))return;
    const bool live=editor.valid&&GetTickCount()-editor.tick<=100;if(!live&&!editor.open)return;if(!live)editor.valid=0;
    D3DSURFACE_DESC desc{};if(FAILED(target->GetDesc(&desc)))return;
    auto screen=[&](const float p[3],float& x,float& y){float n[3]{};if(!project(p,n,user)||!HandsMath::Detail::Finite(n,3)||n[0]<-1||n[0]>2||n[1]<-1||n[1]>2)return false;x=n[0]*desc.Width-.5f;y=n[1]*desc.Height-.5f;return true;};
    std::vector<Line> lines;
    auto line=[&](const float a[3],const float b[3],DWORD color){float x1,y1,x2,y2;if(screen(a,x1,y1)&&screen(b,x2,y2)){lines.push_back({x1,y1,0,1,color});lines.push_back({x2,y2,0,1,color});}};
    for(int s=0;live&&s<2;++s){const auto& socket=editor.profile.sockets[s];const DWORD color=s?D3DCOLOR_XRGB(50,225,255):D3DCOLOR_XRGB(255,200,40);
        for(int plane=0;plane<3;++plane)for(int step=0;step<32;++step){float p[3]{},q[3]{},a[3]{},b[3]{};std::memcpy(p,socket.position,sizeof(p));std::memcpy(q,p,sizeof(q));const int i=(plane+1)%3,j=(plane+2)%3;
            const float t=step*6.283185307f/32,u=(step+1)*6.283185307f/32;p[i]+=socket.radius*std::cos(t);p[j]+=socket.radius*std::sin(t);q[i]+=socket.radius*std::cos(u);q[j]+=socket.radius*std::sin(u);WeaponGrip::Point(editor.weapon,p,editor.units,a);WeaponGrip::Point(editor.weapon,q,editor.units,b);line(a,b,color);}
        if(editor.open){float center[3]{};WeaponGrip::Point(editor.weapon,socket.position,editor.units,center);for(int axis=0;axis<3;++axis){float local[3]{},end[3]{};std::memcpy(local,socket.position,sizeof(local));local[axis]+=.10f;WeaponGrip::Point(editor.weapon,local,editor.units,end);line(center,end,axis==0?D3DCOLOR_XRGB(255,60,60):axis==1?D3DCOLOR_XRGB(80,255,100):D3DCOLOR_XRGB(80,120,255));}}
    }
    IDirect3DStateBlock9* state=nullptr;IDirect3DSurface9 *oldTarget=nullptr,*oldDepth=nullptr;
    if(FAILED(device->CreateStateBlock(D3DSBT_ALL,&state)))return;if(FAILED(state->Capture())||FAILED(device->GetRenderTarget(0,&oldTarget))){state->Release();return;}device->GetDepthStencilSurface(&oldDepth);
    if(SUCCEEDED(device->BeginScene())){if(SUCCEEDED(device->SetRenderTarget(0,target))&&SUCCEEDED(device->SetDepthStencilSurface(nullptr))){
        D3DVIEWPORT9 viewport{0,0,desc.Width,desc.Height,0,1};device->SetViewport(&viewport);device->SetVertexShader(nullptr);device->SetPixelShader(nullptr);device->SetTexture(0,nullptr);device->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE);
        for(auto setting:{D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_LIGHTING,D3DRS_FOGENABLE,D3DRS_SCISSORTESTENABLE,D3DRS_STENCILENABLE,D3DRS_ALPHATESTENABLE,D3DRS_ALPHABLENDENABLE})device->SetRenderState(setting,FALSE);
        device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);device->SetRenderState(D3DRS_COLORWRITEENABLE,15);device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE);device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
        if(!lines.empty())device->DrawPrimitiveUP(D3DPT_LINELIST,static_cast<UINT>(lines.size()/2),lines.data(),sizeof(Line));
        if(editor.open&&Image(device,editor)){
            // A head-relative plane at 0.9 m, projected separately for each eye.
            struct Vertex{float x,y,z,rhw,u,v;};Vertex quad[4]{};bool visible=true;
            const float manual[4][2]{{-.70f,.42f},{-.18f,.42f},{-.70f,-.256f},{-.18f,-.256f}};
            const float direct[4][2]{{-.34f,.42f},{.34f,.42f},{-.34f,.21f},{.34f,.21f}};
            const auto& xy=editor.direct?direct:manual;
            for(int i=0;i<4;++i){float p[3]{};for(int a=0;a<3;++a)p[a]=head[a]+editor.units*(view[a]*.9f+view[6+a]*xy[i][0]+view[3+a]*xy[i][1]);visible=screen(p,quad[i].x,quad[i].y)&&visible;quad[i].z=0;quad[i].rhw=1;quad[i].u=float(i%2);quad[i].v=float(i/2)*(editor.direct?190.f/Height:1.f);}
            if(visible){device->SetTexture(0,texture);device->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1);device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE);device->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);device->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(Vertex));}
        }
    }device->EndScene();}
    device->SetRenderTarget(0,oldTarget);device->SetDepthStencilSurface(oldDepth);state->Apply();if(oldDepth)oldDepth->Release();if(oldTarget)oldTarget->Release();state->Release();
}
}
