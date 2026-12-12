#include "reload_visual.hpp"
#include "native_weapon_interior.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) {std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1);}
}
void Good(HRESULT result, const char* message) {Require(SUCCEEDED(result), message);}
const float basis[9] = {0,0,1,0,1,0,1,0,0};
ReloadVisual::View view;
ReloadVisual::VisualState state;
bool __cdecl ReadFixture(ReloadVisual::View* output, ReloadVisual::VisualState* visual, void*) {
    view.tick = state.tick = GetTickCount();
    *output = view; *visual = state;
    return true;
}
bool __cdecl OtherFixture(ReloadVisual::View*, ReloadVisual::VisualState*, void*) {return false;}
std::vector<DWORD> Pixels(IDirect3DDevice9* device) {
    IDirect3DSurface9* backbuffer = nullptr;
    IDirect3DSurface9* copy = nullptr;
    Good(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&backbuffer), "read backbuffer");
    D3DSURFACE_DESC desc{};
    Good(backbuffer->GetDesc(&desc), "read surface size");
    Good(device->CreateOffscreenPlainSurface(desc.Width,desc.Height,desc.Format,
                                            D3DPOOL_SYSTEMMEM,&copy,nullptr), "create pixel readback");
    Good(device->GetRenderTargetData(backbuffer,copy), "copy pixels");
    D3DLOCKED_RECT lock{};
    Good(copy->LockRect(&lock,nullptr,D3DLOCK_READONLY), "lock pixels");
    std::vector<DWORD> pixels(desc.Width*desc.Height);
    for (unsigned y=0;y<desc.Height;++y)
        std::memcpy(pixels.data()+y*desc.Width,static_cast<char*>(lock.pBits)+y*lock.Pitch,desc.Width*4);
    copy->UnlockRect(); copy->Release(); backbuffer->Release();
    return pixels;
}
unsigned Colored(const std::vector<DWORD>& pixels) {
    unsigned count=0;
    for (DWORD pixel:pixels) if (pixel&0xFFFFFF) ++count;
    return count;
}
float MagazineX(const std::vector<DWORD>& pixels,unsigned width) {
    double sum=0;unsigned count=0;
    for (unsigned i=0;i<pixels.size();++i) {
        const unsigned r=(pixels[i]>>16)&255,g=(pixels[i]>>8)&255,b=pixels[i]&255;
        if (r>50 && r>g*1.4 && b<80) {sum+=i%width;++count;}
    }
    Require(count>100,"procedural magazine draws a visible filled volume");
    return static_cast<float>(sum/count);
}
void Clear(IDirect3DDevice9* device) {
    DWORD scissor=0,mask=0;
    Good(device->GetRenderState(D3DRS_SCISSORTESTENABLE,&scissor),"read clear scissor");
    Good(device->GetRenderState(D3DRS_COLORWRITEENABLE,&mask),"read clear color mask");
    Good(device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE),"disable scissor for full fixture clear");
    Good(device->SetRenderState(D3DRS_COLORWRITEENABLE,15),"enable fixture clear color");
    Good(device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xFF000000,1,0),"clear render target");
    Good(device->SetRenderState(D3DRS_SCISSORTESTENABLE,scissor),"restore fixture clear scissor");
    Good(device->SetRenderState(D3DRS_COLORWRITEENABLE,mask),"restore fixture clear color mask");
}
void StateRestored(IDirect3DDevice9* device,IDirect3DVertexBuffer9* buffer,IDirect3DTexture9* texture,
                   const D3DVIEWPORT9& viewport) {
    DWORD value=0;
    Good(device->GetFVF(&value),"read restored FVF");Require(value==(D3DFVF_XYZ|D3DFVF_NORMAL),"FVF restored");
    constexpr D3DRENDERSTATETYPE keys[]={D3DRS_FILLMODE,D3DRS_CULLMODE,D3DRS_ALPHABLENDENABLE,
        D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_LIGHTING,D3DRS_SCISSORTESTENABLE,D3DRS_COLORWRITEENABLE};
    constexpr DWORD values[]={D3DFILL_WIREFRAME,D3DCULL_CCW,FALSE,D3DZB_TRUE,TRUE,TRUE,TRUE,3};
    for (unsigned i=0;i<sizeof(keys)/sizeof(keys[0]);++i) {
        Good(device->GetRenderState(keys[i],&value),"read restored render state");
        Require(value==values[i],"render state restored");
    }
    IDirect3DVertexBuffer9* actualBuffer=nullptr;UINT offset=0,stride=0;
    Good(device->GetStreamSource(0,&actualBuffer,&offset,&stride),"read restored vertex stream");
    Require(actualBuffer==buffer&&offset==0&&stride==24,"DrawPrimitiveUP stream-zero side effect restored");
    if(actualBuffer)actualBuffer->Release();
    IDirect3DBaseTexture9* actualTexture=nullptr;
    Good(device->GetTexture(0,&actualTexture),"read restored texture");
    Require(actualTexture==texture,"texture restored");if(actualTexture)actualTexture->Release();
    D3DVIEWPORT9 actualViewport{};
    Good(device->GetViewport(&actualViewport),"read restored viewport");
    Require(std::memcmp(&actualViewport,&viewport,sizeof(viewport))==0,"viewport restored");
    Good(device->GetTextureStageState(0,D3DTSS_COLOROP,&value),"read texture stage");
    Require(value==D3DTOP_MODULATE,"texture stage restored");
}
}
int main() {
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=L"BloodMoneyReloadVisualTest";
    Require(RegisterClassW(&wc)!=0,"register hidden test window");
    HWND window=CreateWindowExW(0,wc.lpszClassName,L"",WS_OVERLAPPED,0,0,256,192,
                               nullptr,nullptr,wc.hInstance,nullptr);
    Require(window!=nullptr,"create hidden test window");
    IDirect3D9* d3d=Direct3DCreate9(D3D_SDK_VERSION);Require(d3d!=nullptr,"create D3D9");
    D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow=window;pp.BackBufferWidth=256;pp.BackBufferHeight=192;pp.BackBufferFormat=D3DFMT_X8R8G8B8;
    pp.EnableAutoDepthStencil=TRUE;pp.AutoDepthStencilFormat=D3DFMT_D16;
    pp.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
    IDirect3DDevice9* device=nullptr;
    Good(d3d->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,D3DCREATE_SOFTWARE_VERTEXPROCESSING,
                           &pp,&device),"create real HAL test device");
    IDirect3DVertexBuffer9* buffer=nullptr;IDirect3DTexture9* texture=nullptr;
    Good(device->CreateVertexBuffer(24*3,0,D3DFVF_XYZ|D3DFVF_NORMAL,D3DPOOL_MANAGED,&buffer,nullptr),"create game vertex stream");
    Good(device->CreateTexture(2,2,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture,nullptr),"create game texture");
    Good(device->SetStreamSource(0,buffer,0,24),"set game vertex stream");
    Good(device->SetTexture(0,texture),"set game texture");
    Good(device->SetFVF(D3DFVF_XYZ|D3DFVF_NORMAL),"set game FVF");
    Good(device->SetRenderState(D3DRS_FILLMODE,D3DFILL_WIREFRAME),"set game fill");
    Good(device->SetRenderState(D3DRS_CULLMODE,D3DCULL_CCW),"set game cull");
    Good(device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE),"set game alpha blend");
    Good(device->SetRenderState(D3DRS_ZENABLE,D3DZB_TRUE),"set game depth");
    Good(device->SetRenderState(D3DRS_ZWRITEENABLE,TRUE),"set game depth write");
    Good(device->SetRenderState(D3DRS_LIGHTING,TRUE),"set game lighting");
    Good(device->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE),"set game scissor");
    Good(device->SetRenderState(D3DRS_COLORWRITEENABLE,3),"set game color mask");
    Good(device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_MODULATE),"set game texture stage");
    RECT scissor{0,0,1,1};Good(device->SetScissorRect(&scissor),"set game scissor rectangle");
    D3DVIEWPORT9 viewport{13,17,217,154,0,1};Good(device->SetViewport(&viewport),"set game viewport");
    {
        WeaponParts::Bone root{},camera{};std::memcpy(root.basis,basis,sizeof(basis));std::memcpy(camera.basis,basis,sizeof(basis));
        NativeInterior::Box liner{};liner.visible=true;liner.center[2]=50;std::memcpy(liner.basis,basis,sizeof(basis));
        liner.half[0]=liner.half[1]=liner.half[2]=3;
        D3DMATRIX projection{};projection._11=projection._22=1;projection._33=1000.f/999;projection._34=1;projection._43=-1000.f/999;
        Clear(device);Good(device->BeginScene(),"begin native receiver liner scene");
        Require(NativeInterior::Draw(device,liner,root,camera,projection)==S_OK,"draw opaque recessed liner");
        Good(device->EndScene(),"end native receiver liner scene");
        Require(Colored(Pixels(device))>10,"dark liner is a visible solid volume");
        StateRestored(device,buffer,texture,viewport);
        Good(device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE),"clear liner occlusion fixture");
        Good(device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xFF000000,0,0),"write near occluder into depth");
        Good(device->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE),"restore fixture scissor");
        Good(device->BeginScene(),"begin occluded liner scene");
        Require(NativeInterior::Draw(device,liner,root,camera,projection)==S_OK,"draw liner behind real depth");
        Good(device->EndScene(),"end occluded liner scene");
        Require(Colored(Pixels(device))==0,"liner never draws through a nearer pistol surface");
        liner.backWall=true;
        // Side-on to the plane, as seen through the SVD ejection port.
        const float sideOn[]{1,0,0,0,1,0,0,0,-1};
        std::memcpy(liner.basis,sideOn,sizeof(sideOn));
        Clear(device);Good(device->BeginScene(),"begin side port liner scene");
        Require(NativeInterior::Draw(device,liner,root,camera,projection)==S_OK,"draw single recessed wall");
        Good(device->EndScene(),"end side port liner scene");
        Require(Colored(Pixels(device))>10,"recessed wall drawn when side faces the eye");
        StateRestored(device,buffer,texture,viewport);
    }
    std::memcpy(view.basis,basis,sizeof(basis));view.valid=1;view.generation=1;
    view.fov[0]=1.2799f;view.fov[1]=1;view.fov[2]=1.1106f;view.fov[3]=1.1918f;
    state.enabled=state.showHints=1;state.magazine.visible=1;state.magazine.color=0xFFEF7B28;
    const float magazineBasis[9]{0,.96f,.28f,0,-.28f,.96f,1,0,0};
    std::memcpy(state.magazine.basis,magazineBasis,sizeof(basis));state.magazine.center[2]=50;
    state.magazine.halfExtents[0]=8;state.magazine.halfExtents[1]=2;state.magazine.halfExtents[2]=4;
    state.pouch={{-15,-8,55},4,0xB040EF70,1};
    state.magazineWell={{10,0,55},3,0xB040B0FF,1};
    state.slide={{4,8,55},2,0xB0F0E060,1};
    view.position[0]=-3.15f;view.tick=state.tick=GetTickCount();
    Clear(device);Good(device->BeginScene(),"begin left scene");
    Require(ReloadVisual::Draw(device,view,state)==S_OK,"draw left magazine and hints");
    Good(device->EndScene(),"end left scene");
    StateRestored(device,buffer,texture,viewport);
    auto pixels=Pixels(device);const float leftX=MagazineX(pixels,256);
    if(FILE* preview=std::fopen("reload/build/reload-preview.ppm","wb")){
        std::fprintf(preview,"P6\n256 192\n255\n");
        for(DWORD pixel:pixels){const unsigned char rgb[]{static_cast<unsigned char>(pixel>>16),static_cast<unsigned char>(pixel>>8),static_cast<unsigned char>(pixel)};
            std::fwrite(rgb,1,3,preview);}std::fclose(preview);
    }
    unsigned green=0;for(DWORD pixel:pixels)if(((pixel>>8)&255)>100&&((pixel>>8)&255)>((pixel>>16)&255)*1.5)++green;
    Require(green>10,"pouch target hint visible");
    const auto priorState=state;state={};state.enabled=state.showHints=1;state.tick=GetTickCount();view.tick=state.tick;
    {
        auto shellView=view;shellView.position[0]=0;
        auto& shell=state.looseCasings[0];shell.visible=1;shell.cartridge=2;shell.color=0xFFD1A44E;
        shell.center[2]=12;shell.basis[2]=-1;shell.basis[4]=1;shell.basis[6]=-1;
        shell.halfExtents[0]=1.15f;shell.halfExtents[1]=shell.halfExtents[2]=.55f;
        Clear(device);Good(device->BeginScene(),"begin empty casing scene");
        Require(ReloadVisual::Draw(device,shellView,state)==S_OK,"draw separate hollow casing without magazine");
        Good(device->EndScene(),"end empty casing scene");
        unsigned brass=0,dark=0;for(auto pixel:Pixels(device)){const auto r=(pixel>>16)&255,g=(pixel>>8)&255;
            if(r>80&&g>50)++brass;if(r>0&&r<60)++dark;}
        Require(brass>4&&dark>4,"spent casing has a brass rim and dark open mouth, no projectile");
        StateRestored(device,buffer,texture,viewport);state.looseCasings[0]={};
    }
    state.labels[0].center[2]=50;state.labels[0].prompt=ReloadVisual::Prompt::ButtonInsert;
    Clear(device);Good(device->BeginScene(),"begin native reload text-only scene");
    Require(ReloadVisual::Draw(device,view,state)==S_OK,"native reload prompt draws without procedural boxes");
    Good(device->EndScene(),"end native reload text-only scene");
    const auto promptPixels=Pixels(device);
    Require(Colored(promptPixels)>20,"Russian no-reserve instruction is visible on the actual GPU");
    unsigned promptLeft=256,promptRight=0;
    for(unsigned i=0;i<promptPixels.size();++i)if(promptPixels[i]&0xFFFFFF){promptLeft=std::min(promptLeft,i%256);promptRight=std::max(promptRight,i%256);}
    Require(promptRight-promptLeft<112,"long instruction fits within 42 percent of a small stereo target");
    StateRestored(device,buffer,texture,viewport);
    state={};state.enabled=state.showHints=1;state.tick=view.tick=GetTickCount();state.ammoLabels[0].center[2]=50;
    std::wcscpy(state.ammoLabels[0].text,L"NEW 14/14");
    Clear(device);Good(device->BeginScene(),"begin dynamic ammo label scene");
    Require(ReloadVisual::Draw(device,view,state)==S_OK,"draw Russian magazine count without geometry or prompts");
    Good(device->EndScene(),"end dynamic ammo label scene");const auto fullLabel=Pixels(device);
    Require(Colored(fullLabel)>10,"ammo digits and Russian glyphs reach the GPU");StateRestored(device,buffer,texture,viewport);
    std::wcscpy(state.ammoLabels[0].text,L"REMOVED 0/14");state.tick=view.tick=GetTickCount();
    Clear(device);Good(device->BeginScene(),"begin empty ammo label scene");
    Require(ReloadVisual::Draw(device,view,state)==S_OK,"update ammo label using cached atlas");Good(device->EndScene(),"end empty ammo label scene");
    Require(Pixels(device)!=fullLabel,"empty/old label differs from full/new label");StateRestored(device,buffer,texture,viewport);
    state=priorState;
    view.position[0]=3.15f;view.fov[0]=1;view.fov[1]=1.2799f;view.tick=state.tick=GetTickCount();
    Clear(device);Good(device->BeginScene(),"begin right scene");
    Require(ReloadVisual::Draw(device,view,state)==S_OK,"draw right magazine and hints");
    Good(device->EndScene(),"end right scene");
    const float rightX=MagazineX(Pixels(device),256);
    std::printf("Stereo magazine centroid: left=%0.2f right=%0.2f\n",leftX,rightX);
    Require(leftX-rightX>30,"per-eye scene origin and asymmetric FOV change magazine projection");
    StateRestored(device,buffer,texture,viewport);
    state.enabled=0;Clear(device);Good(device->BeginScene(),"begin disabled scene");
    Require(ReloadVisual::Draw(device,view,state)==S_FALSE,"disabled overlay leaves image untouched");
    Good(device->EndScene(),"end disabled scene");Require(Colored(Pixels(device))==0,"disabled image remains black");
    state.enabled=1;view.tick=GetTickCount()-1000;state.tick=GetTickCount();
    Good(device->BeginScene(),"begin stale scene");Require(ReloadVisual::Draw(device,view,state)==S_FALSE,"stale scene rejected");
    Good(device->EndScene(),"end stale scene");
    view.tick=state.tick=GetTickCount();view.basis[0]=std::numeric_limits<float>::quiet_NaN();
    Good(device->BeginScene(),"begin invalid scene");Require(ReloadVisual::Draw(device,view,state)==S_FALSE,"invalid basis rejected");
    Good(device->EndScene(),"end invalid scene");std::memcpy(view.basis,basis,sizeof(basis));
    state.showHints=0;state.magazine.center[2]=-50;view.tick=state.tick=GetTickCount();
    Good(device->BeginScene(),"begin behind-eye scene");Require(ReloadVisual::Draw(device,view,state)==S_FALSE,"behind-eye volume clipped");
    Good(device->EndScene(),"end behind-eye scene");Require(Colored(Pixels(device))==0,"rejected scenes never draw");
    view.position[0]=0;state.magazine.center[2]=0.3f;state.magazine.halfExtents[0]=0.5f;
    state.magazine.halfExtents[1]=state.magazine.halfExtents[2]=0.2f;view.tick=state.tick=GetTickCount();
    Good(device->BeginScene(),"begin clipped scene");Require(ReloadVisual::Draw(device,view,state)==S_OK,"volume crossing near plane clipped safely");
    Good(device->EndScene(),"end clipped scene");Require(Colored(Pixels(device))>0,"near-clipped volume remains visible");
    StateRestored(device,buffer,texture,viewport);
    state.magazine.center[2]=50;state.magazine.halfExtents[0]=8;
    state.magazine.halfExtents[1]=2;state.magazine.halfExtents[2]=4;
    Require(ReloadVisual::Install(device,ReadFixture,nullptr),"install only EndScene hook");
    Require(ReloadVisual::Install(device,ReadFixture,nullptr),"same install is idempotent");
    Require(!ReloadVisual::Install(device,OtherFixture,nullptr),"different callback install rejected");
    IDirect3DDevice9* otherDevice=nullptr;
    Good(d3d->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,D3DCREATE_SOFTWARE_VERTEXPROCESSING,
                           &pp,&otherDevice),"create unrelated D3D9 device");
    const auto unrelatedBefore=ReloadVisual::Snapshot();
    Clear(otherDevice);Good(otherDevice->BeginScene(),"begin unrelated device scene");
    Good(otherDevice->EndScene(),"end unrelated device scene");
    Require(ReloadVisual::Snapshot().framesDrawn==unrelatedBefore.framesDrawn&&Colored(Pixels(otherDevice))==0,
            "shared EndScene implementation leaves other devices untouched");
    Require(!ReloadVisual::Install(otherDevice,ReadFixture,nullptr),"different device install rejected");
    otherDevice->Release();
    IDirect3DSurface9* savedTarget=nullptr;IDirect3DSurface9* offscreen=nullptr;
    Good(device->GetRenderTarget(0,&savedTarget),"save backbuffer target");
    Good(device->CreateRenderTarget(64,64,D3DFMT_X8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&offscreen,nullptr),
         "create offscreen post-effect fixture");
    Good(device->SetRenderTarget(0,offscreen),"switch to offscreen post-effect target");
    const auto offscreenBefore=ReloadVisual::Snapshot();
    Good(device->BeginScene(),"begin offscreen scene");Good(device->EndScene(),"end offscreen scene");
    Require(ReloadVisual::Snapshot().framesDrawn==offscreenBefore.framesDrawn,"offscreen EndScene never draws overlay");
    Good(device->SetRenderTarget(0,savedTarget),"restore backbuffer target");
    Good(device->SetViewport(&viewport),"restore fixture viewport after target switch");
    offscreen->Release();savedTarget->Release();
    Clear(device);Good(device->BeginScene(),"begin hooked scene");Good(device->EndScene(),"forward original EndScene result");
    Require(Colored(Pixels(device))>100,"EndScene hook renders procedural magazine before original EndScene");
    StateRestored(device,buffer,texture,viewport);
    const auto before=ReloadVisual::Snapshot();
    Clear(device);Good(device->BeginScene(),"begin same generation scene");Good(device->EndScene(),"end same generation scene");
    Require(ReloadVisual::Snapshot().framesDrawn==before.framesDrawn,"same game frame not drawn twice");
    ++view.generation;
    Good(device->Reset(&pp),"device reset succeeds without retained default-pool resources");
    Clear(device);Good(device->BeginScene(),"begin scene after reset");Good(device->EndScene(),"end scene after reset");
    Require(Colored(Pixels(device))>100,"EndScene hook works after device reset");
    const auto stats=ReloadVisual::Snapshot();
    Require(stats.installed&&stats.endScenes==5&&stats.framesDrawn==9&&stats.magazinesDrawn==6&&stats.hintsDrawn==9,
            "render and hook counters match actual successful geometry");
    Require(stats.errors==0&&stats.lastResult==S_OK&&stats.staleFrames==1,"no D3D errors and stale-frame accounting");
    ReloadVisual::SetCaptureDriven(true);
    IDirect3DSurface9* finalBuffer=nullptr;IDirect3DSurface9* postEffect=nullptr;
    Good(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&finalBuffer),"capture backbuffer");
    Good(device->CreateRenderTarget(pp.BackBufferWidth,pp.BackBufferHeight,pp.BackBufferFormat,
        D3DMULTISAMPLE_NONE,0,FALSE,&postEffect,nullptr),"capture post-effect target");
    Clear(device);Good(device->SetRenderTarget(0,postEffect),"leave native post-effect target bound at Present");
    D3DVIEWPORT9 smallViewport{0,0,16,16,0,1};Good(device->SetViewport(&smallViewport),"post-effect viewport");
    view.tick=state.tick=GetTickCount();++view.generation;
    const auto captureBefore=ReloadVisual::Snapshot();
    Good(ReloadVisual::DrawCapture(device,finalBuffer,view,state),"reload overlay draws on final captured image");
    IDirect3DSurface9* restored=nullptr;Good(device->GetRenderTarget(0,&restored),"capture target restoration");
    Require(restored==postEffect,"capture overlay preserves native post-effect target");restored->Release();
    D3DVIEWPORT9 restoredViewport{};Good(device->GetViewport(&restoredViewport),"capture viewport restoration");
    Require(restoredViewport.Width==16&&restoredViewport.Height==16,"capture overlay restores native viewport");
    Require(Colored(Pixels(device))>100&&ReloadVisual::Snapshot().framesDrawn==captureBefore.framesDrawn+1,
        "capture overlay is visible and recursive EndScene does not duplicate it");
    state.magazine.cartridge=1;state.showHints=0;state.tick=view.tick=GetTickCount();++view.generation;
    const auto cartridgeBefore=ReloadVisual::Snapshot();
    Good(ReloadVisual::DrawCapture(device,finalBuffer,view,state),"procedural cartridge capture");
    Require(Colored(Pixels(device))>100&&ReloadVisual::Snapshot().magazinesDrawn==cartridgeBefore.magazinesDrawn+1,
        "cartridge cylinder draws into final image");
    state.magazine.center[2]=-50;state.tick=view.tick=GetTickCount();
    Require(ReloadVisual::DrawCapture(device,finalBuffer,view,state)==S_FALSE,"cartridge behind the eye clipped safely");
    state.magazine.visible=0;
    state.detached[0]=state.magazine;state.detached[0].visible=1;state.detached[0].cartridge=0;
    state.detached[0].color=0xFF98A4B0;state.detached[0].center[2]=45;
    state.detached[1]=state.detached[0];state.detached[1].center[0]=15;state.detached[1].loaded=0;
    state.tick=view.tick=GetTickCount();
    const auto detachedBefore=ReloadVisual::Snapshot();
    Good(ReloadVisual::DrawCapture(device,finalBuffer,view,state),"ejected loaded and empty magazine models render independently");
    Require(ReloadVisual::Snapshot().magazinesDrawn==detachedBefore.magazinesDrawn+2,"detached props survive after held magazine disappears");
    // Native magazine guides must remain visible with no procedural/native
    // mesh draws at all, and must disappear through the same INI hint gate.
    Good(device->SetRenderTarget(0,finalBuffer),"clear final image for standalone wire guides");
    Good(device->SetViewport(&viewport),"full viewport for standalone guide clear");
    state.detached[0].visible=state.detached[1].visible=0;state.showHints=1;
    state.outlines[0]=state.magazine;state.outlines[0].cartridge=0;state.outlines[0].visible=1;
    state.outlines[0].center[2]=45;state.outlines[0].color=0xE09BDEF0;
    state.outlines[1]=state.outlines[0];state.outlines[1].center[0]=15;state.outlines[1].color=0xB060E5AD;
    state.pouch.visible=state.magazineWell.visible=state.slide.visible=state.holster.visible=0;
    state.labels[0].prompt=state.labels[1].prompt=ReloadVisual::Prompt::None;
    state.guideVisible=1;state.guideFrom[2]=45;state.guideTo[0]=15;state.guideTo[2]=45;
    Clear(device);state.tick=view.tick=GetTickCount();
    Good(ReloadVisual::DrawCapture(device,finalBuffer,view,state),"native magazine and receiver wire guides without a mesh");
    Require(Colored(Pixels(device))>50,"wire guides visibly reach the captured eye image");
    state.showHints=0;Clear(device);state.tick=view.tick=GetTickCount();
    Good(device->BeginScene(),"open scene before testing empty capture");
    Require(ReloadVisual::DrawCapture(device,finalBuffer,view,state)==S_FALSE,"disabled guides skip the capture pass before BeginScene");
    Good(device->EndScene(),"empty capture leaves the existing scene open");
    Require(Colored(Pixels(device))==0,"disabled guides leave the captured image untouched");
    state.guideVisible=0;for(auto& outline:state.outlines)outline.visible=0;
    auto& loose=state.looseRounds[0];loose.visible=loose.cartridge=1;loose.color=0xFFE3B35F;
    std::memcpy(loose.basis,basis,sizeof(basis));loose.center[2]=25;
    loose.halfExtents[0]=1.6f;loose.halfExtents[1]=loose.halfExtents[2]=.5f;
    Clear(device);state.tick=view.tick=GetTickCount();
    Good(ReloadVisual::DrawCapture(device,finalBuffer,view,state),"ejected live round renders independently of hint settings");
    Require(Colored(Pixels(device))>5,"live round remains visible after leaving the chamber");
    state={};state.enabled=state.showHints=1;state.tick=view.tick=GetTickCount();
    state.pockets[0].visible=state.pockets[1].visible=1;
    state.pockets[0].radius=state.pockets[1].radius=2;
    state.pockets[0].center[2]=state.pockets[1].center[2]=45;
    state.pockets[0].center[0]=-12;state.pockets[1].center[0]=12;
    std::swprintf(state.pocketLabels[0].text,96,L"POCKET");state.pocketLabels[0].center[2]=45;
    const auto pocketsBefore=ReloadVisual::Snapshot();Clear(device);
    Good(ReloadVisual::DrawCapture(device,finalBuffer,view,state),"two standalone pocket markers and label");
    Require(Colored(Pixels(device))>10&&ReloadVisual::Snapshot().hintsDrawn>=pocketsBefore.hintsDrawn+3,"pockets draw without chest or weapon guides");
    for(auto& marker:state.pockets)marker.visible=0;state.pocketLabels[0].text[0]=0;
    for(unsigned i=0;i<2;++i){auto& pouch=state.sidePouches[i];pouch.visible=1;
        std::memcpy(pouch.basis,basis,sizeof(basis));pouch.center[0]=i?12.f:-12.f;pouch.center[2]=45;
        pouch.halfExtents[0]=5.5f;pouch.halfExtents[1]=6.5f;pouch.halfExtents[2]=3;}
    Clear(device);state.tick=view.tick=GetTickCount();
    Good(ReloadVisual::DrawCapture(device,finalBuffer,view,state),"two compact physical side pouches");
    Require(Colored(Pixels(device))>20,"pouches render independently of spherical contact volumes");
    state.showHints=0;Clear(device);state.tick=view.tick=GetTickCount();
    Require(ReloadVisual::DrawCapture(device,finalBuffer,view,state)==S_FALSE&&Colored(Pixels(device))==0,"hint toggle hides both pockets and their text");
    Good(device->SetRenderTarget(0,finalBuffer),"restore final target");
    state={};state.enabled=1;state.tick=view.tick=GetTickCount();
    auto& casing=state.looseCasings[0];casing.visible=1;casing.cartridge=2;casing.color=0xFFE3B35F;
    std::memcpy(casing.basis,basis,36);casing.center[2]=50;casing.halfExtents[0]=2;casing.halfExtents[1]=casing.halfExtents[2]=1;
    Clear(device);Good(ReloadVisual::DrawCapture(device,finalBuffer,view,state),"uncovered casing renders");Require(Colored(Pixels(device))>0,"visible casing pixels");
    auto& blocker=state.debrisOccluders[0];blocker.visible=1;blocker.basis[0]=blocker.basis[4]=blocker.basis[8]=1;
    blocker.center[2]=25;blocker.halfExtents[0]=blocker.halfExtents[1]=10;blocker.halfExtents[2]=2;
    for(float eye:{-3.f,3.f}){view.position[0]=eye;state.tick=view.tick=GetTickCount();Clear(device);
        Require(ReloadVisual::DrawCapture(device,finalBuffer,view,state)==S_FALSE&&Colored(Pixels(device))==0,"weapon/body volume hides casing for either eye");}
    blocker.center[0]=100;view.position[0]=0;state.tick=view.tick=GetTickCount();Clear(device);
    Good(ReloadVisual::DrawCapture(device,finalBuffer,view,state),"moving weapon away reveals casing");Require(Colored(Pixels(device))>0,"occlusion is refreshed, not cached for old weapon pose");
    postEffect->Release();finalBuffer->Release();
    std::printf("Reload visual HAL acceptance passed: magazine/hints, stereo (%0.2f/%0.2f px), clipping, stale input, state restore, EndScene/offscreen/other-device and Reset.\n",leftX,rightX);
    texture->Release();buffer->Release();device->Release();d3d->Release();DestroyWindow(window);
    UnregisterClassW(wc.lpszClassName,wc.hInstance);return 0;
}
