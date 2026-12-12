#include "vr_settings.hpp"
#include "mod_features.hpp"
#include "launcher_settings_model.hpp"
#include "weapon_grip_bridge.hpp"
#include <d3d9.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>
namespace VRSettings { namespace {
SRWLOCK lock=SRWLOCK_INIT;
SRWLOCK settingsFileLock=SRWLOCK_INIT;
VROptions::State state{};
std::atomic<std::uint32_t> pending{0};
std::atomic<bool> recenter{false};
wchar_t path[MAX_PATH]{};
wchar_t featurePath[MAX_PATH]{};
ModFeatures::State features{};
std::wstring settingsFolder;
std::atomic<std::uint32_t> modifiers{0};
static_assert(VRModifiers::Count==std::size(LauncherSettings::Options));
std::uint32_t ModifierBits(const LauncherSettings::Values& values){
    std::uint32_t mask=VRModifiers::Ready;
    for(unsigned i=0;i<values.size();++i)if(values[i])mask|=1u<<i;
    return mask;
}
unsigned MenuRows(){GripBridge::State editor;return GripBridge::Read(editor)&&editor.legacyUI?VROptions::Rows:VROptions::Rows-1;}
// Option ownership: mod.ini [Features] owns ShowCrosshair, ShowAimMarkers and
// ImmersiveReload (the manifest and ModFeatures read them there). vr.ini [VR]
// owns every other [VR] key. This file must never read a key owned by the
// other file, or an edit in one file would be silently ignored again.
constexpr const wchar_t* keys[]={L"AutoStart",L"FirstPerson",L"ShowCrosshair",L"ShowAimMarkers",L"ImmersiveReload",L"ImmersiveScope",L"StabilizeCamera",L"PanelWidthMm",L"PanelDistanceMm"};
void Save(const VROptions::State& value) {
    const std::uint32_t values[]={value.autoStart,value.firstPerson,value.showCrosshair,value.showAimMarkers,value.immersiveReload,value.immersiveScope,value.stabilizeCamera,value.panelWidthMm,value.panelDistanceMm};
    for(unsigned i=0;i<9;++i){wchar_t text[32];swprintf(text,32,L"%u",values[i]);
        if(i>=2&&i<=4)WritePrivateProfileStringW(L"Features",keys[i],text,featurePath);
        else WritePrivateProfileStringW(L"VR",keys[i],text,path);}
}
}
void Initialize(const wchar_t* folder) {
    settingsFolder=folder;
    LauncherSettings::State editable;
    std::wstring error;
    modifiers=LauncherSettings::Load(settingsFolder,editable,error)?ModifierBits(editable.values):0;
    features=ModFeatures::Load(folder);
    swprintf(path,MAX_PATH,L"%ls\\vr.ini",folder);
    swprintf(featurePath,MAX_PATH,L"%ls\\mod.ini",folder);
    VROptions::State next{};
    next.autoStart=GetPrivateProfileIntW(L"VR",keys[0],1,path);
    next.firstPerson=GetPrivateProfileIntW(L"VR",keys[1],1,path);
    next.immersiveScope=GetPrivateProfileIntW(L"VR",keys[5],1,path);
    next.stabilizeCamera=GetPrivateProfileIntW(L"VR",keys[6],1,path);
    next.panelWidthMm=GetPrivateProfileIntW(L"VR",keys[7],3600,path);
    next.panelDistanceMm=GetPrivateProfileIntW(L"VR",keys[8],2000,path);
    next.showCrosshair=features.crosshair;
    next.showAimMarkers=features.aimMarkers;
    next.immersiveReload=features.immersiveReload;
    VROptions::Sanitize(next);
    AcquireSRWLockExclusive(&lock);state=next;ReleaseSRWLockExclusive(&lock);
}
VROptions::State Snapshot(){AcquireSRWLockShared(&lock);const auto out=state;ReleaseSRWLockShared(&lock);return out;}
std::uint32_t ModifierMask(){return modifiers.load();}
bool SetModifier(VRModifiers::Index option,bool value){
    if(!VRModifiers::Editable(option)||!(ModifierMask()&VRModifiers::Ready))return false;
    AcquireSRWLockExclusive(&settingsFileLock);
    bool saved=false;
    try{
        LauncherSettings::State editable;
        std::wstring error;
        if(LauncherSettings::Load(settingsFolder,editable,error)){
            editable.values[option]=value;
            saved=LauncherSettings::Save(settingsFolder,editable,error);
            if(saved){
                modifiers=ModifierBits(editable.values);
                AcquireSRWLockExclusive(&lock);
                state.immersiveReload=editable.values[VRModifiers::ImmersiveReload];
                state.showCrosshair=editable.values[VRModifiers::NativeCrosshair];
                ++state.revision;
                ReleaseSRWLockExclusive(&lock);
            }
        }
    }catch(...){}
    ReleaseSRWLockExclusive(&settingsFileLock);
    return saved;
}
bool Command(std::uint32_t commands) {
    if(!commands||commands&~255u)return false;
    pending.fetch_or(commands);return true;
}
void Tick() {
    const auto commands=pending.exchange(0);if(!commands)return;
    bool changed=false;
    const auto rows=MenuRows();
    AcquireSRWLockExclusive(&settingsFileLock);
    AcquireSRWLockExclusive(&lock);
    state.selected=std::min(state.selected,rows-1);
    if(commands&VROptions::TogglePanel){state.panelOpen=!state.panelOpen;++state.revision;}
    if(commands&VROptions::Close){state.panelOpen=0;++state.revision;}
    if(state.panelOpen) {
        if(commands&VROptions::Previous){state.selected=(state.selected+rows-1)%rows;++state.revision;}
        if(commands&VROptions::Next){state.selected=(state.selected+1)%rows;++state.revision;}
        if(commands&(VROptions::Decrease|VROptions::Increase|VROptions::Accept)) {
            if(state.selected==9){if(commands&VROptions::Accept)recenter=true;}
            else if(state.selected==10){if((commands&VROptions::Accept)&&GripBridge::Send(GripBridge::Toggle)){state.panelOpen=0;++state.revision;}}
            else if(state.selected<7){if(commands&VROptions::Accept)changed=VROptions::Edit(state,0);}
            else changed=VROptions::Edit(state,(commands&VROptions::Decrease)?-1:(commands&VROptions::Increase)?1:0);
        }
    }
    if(commands&VROptions::Recenter)recenter=true;
    const auto copy=state;ReleaseSRWLockExclusive(&lock);
    if(changed){
        Save(copy);
        const auto reloadMask=1u<<VRModifiers::ImmersiveReload;
        const auto crosshairMask=1u<<VRModifiers::NativeCrosshair;
        modifiers=(modifiers.load()&~(reloadMask|crosshairMask))|
            (copy.immersiveReload?reloadMask:0u)|(copy.showCrosshair?crosshairMask:0u);
    }
    ReleaseSRWLockExclusive(&settingsFileLock);
}
bool ConsumeRecenter(){return recenter.exchange(false);}
void Draw(IDirect3DDevice9* device,IDirect3DSurface9* target) {
    const auto value=Snapshot();if(!value.panelOpen||!device||!target)return;
    constexpr int width=1280,height=768;
    BITMAPINFO bitmap{};bitmap.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    bitmap.bmiHeader.biWidth=width;bitmap.bmiHeader.biHeight=-height;
    bitmap.bmiHeader.biPlanes=1;bitmap.bmiHeader.biBitCount=32;bitmap.bmiHeader.biCompression=BI_RGB;
    void* bits=nullptr;HDC dc=CreateCompatibleDC(nullptr);if(!dc)return;
    HBITMAP image=CreateDIBSection(dc,&bitmap,DIB_RGB_COLORS,&bits,nullptr,0);
    if(!image){DeleteDC(dc);return;}
    const auto oldBitmap=SelectObject(dc,image);
    HBRUSH background=CreateSolidBrush(RGB(16,20,26));RECT all{0,0,width,height};FillRect(dc,&all,background);DeleteObject(background);
    HFONT font=CreateFontW(-27,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    const auto oldFont=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(235,239,244));
    const wchar_t* title=L"BLOOD MONEY VR SETTINGS";TextOutW(dc,40,25,title,lstrlenW(title));
    const wchar_t* names[]={L"Start VR automatically",L"First-person view",L"Native crosshair",L"Controller aim markers",
        L"Reload",L"Scope",L"Stabilize camera",L"Screen width",L"Screen distance",L"Recenter",L"Grip editor"};
    const unsigned flags[]={value.autoStart,value.firstPerson,value.showCrosshair,value.showAimMarkers,value.immersiveReload,value.immersiveScope,value.stabilizeCamera};
    for(unsigned row=0;row<MenuRows();++row) {
        const int y=88+int(row)*45;
        if(row==value.selected){HBRUSH brush=CreateSolidBrush(RGB(38,65,85));RECT selection{24,y-5,width-24,y+39};FillRect(dc,&selection,brush);DeleteObject(brush);}
        wchar_t label[180],setting[48]{};
        if(row<7)swprintf(setting,48,L"%ls",row==4?(flags[row]?L"Physical":L"Button"):row==5?(flags[row]?L"Raise to eye":L"Stick up"):flags[row]?L"On":L"Off");
        else if(row<9)swprintf(setting,48,L"%.2f m",(row==7?value.panelWidthMm:value.panelDistanceMm)/1000.f);
        else wcscpy(setting,row==9?L"Apply":L"Open");
        swprintf(label,180,L"%ls:  %ls",names[row],setting);TextOutW(dc,40,y,label,lstrlenW(label));
    }
    const wchar_t* help=L"Left stick: browse / adjust   A: confirm   B: close";
    TextOutW(dc,40,645,help,lstrlenW(help));
    const wchar_t* hint=L"F6 or hold both stick buttons to open settings in a menu";
    TextOutW(dc,40,693,hint,lstrlenW(hint));
    auto* pixels=static_cast<std::uint32_t*>(bits);for(int i=0;i<width*height;++i)pixels[i]|=0xff000000u;
    IDirect3DTexture9* texture=nullptr;
    if(SUCCEEDED(device->CreateTexture(width,height,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture,nullptr))) {
        D3DLOCKED_RECT mapped{};
        if(SUCCEEDED(texture->LockRect(0,&mapped,nullptr,0))) {
            for(int y=0;y<height;++y)std::memcpy(static_cast<unsigned char*>(mapped.pBits)+y*mapped.Pitch,pixels+y*width,width*4);
            texture->UnlockRect(0);
            IDirect3DStateBlock9* saved=nullptr;IDirect3DSurface9* oldTarget=nullptr;IDirect3DSurface9* oldDepth=nullptr;D3DSURFACE_DESC description{};
            if(SUCCEEDED(target->GetDesc(&description))&&SUCCEEDED(device->CreateStateBlock(D3DSBT_ALL,&saved))&&SUCCEEDED(saved->Capture())&&SUCCEEDED(device->GetRenderTarget(0,&oldTarget))) {
                device->GetDepthStencilSurface(&oldDepth);
                if(SUCCEEDED(device->BeginScene())) {
                    if(SUCCEEDED(device->SetRenderTarget(0,target))&&SUCCEEDED(device->SetDepthStencilSurface(nullptr))) {
                        D3DVIEWPORT9 viewport{0,0,description.Width,description.Height,0,1};device->SetViewport(&viewport);
                        device->SetVertexShader(nullptr);device->SetPixelShader(nullptr);device->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1);device->SetTexture(0,texture);
                        device->SetRenderState(D3DRS_ZENABLE,FALSE);device->SetRenderState(D3DRS_ZWRITEENABLE,FALSE);device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
                        device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);device->SetRenderState(D3DRS_STENCILENABLE,FALSE);device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);device->SetRenderState(D3DRS_COLORWRITEENABLE,15);
                        device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE);device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
                        device->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);device->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);device->SetSamplerState(0,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);device->SetSamplerState(0,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
                        struct Vertex{float x,y,z,rhw,u,v;};const float w=float(description.Width)-.5f,h=float(description.Height)-.5f;
                        const Vertex vertices[]={{-.5f,-.5f,0,1,0,0},{w,-.5f,0,1,1,0},{-.5f,h,0,1,0,1},{w,h,0,1,1,1}};
                        device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,vertices,sizeof(Vertex));
                    }
                    device->EndScene();
                }
                device->SetRenderTarget(0,oldTarget);device->SetDepthStencilSurface(oldDepth);saved->Apply();
            }
            if(oldDepth)oldDepth->Release();if(oldTarget)oldTarget->Release();if(saved)saved->Release();
        }
        texture->Release();
    }
    SelectObject(dc,oldFont);DeleteObject(font);SelectObject(dc,oldBitmap);DeleteObject(image);DeleteDC(dc);
}
}
