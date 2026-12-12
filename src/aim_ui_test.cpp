#include "aim_ui.hpp"
#include <windows.h>
#include "MinHook.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <d3d9.h>

extern "C" BOOL __cdecl DrawNativeReticles(void*,void*,const void*);

namespace {
constexpr std::uintptr_t kUpdate = 0x22F4B0, kPosition = 0x25FF90, kReturn = 0x2629AF;
// The EXE is linked at 0x400000 without ASLR. Its loader-owned BSS reserves
// the real signature's absolute global address independently of NLS maps.
volatile unsigned char fixturePadding[0x800000];
void Require(bool condition, const char* message) {
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); ExitProcess(1); }
}
void StorePointer(unsigned char* destination, void* pointer) {
    std::memcpy(destination, &pointer, sizeof(pointer));
}
void __fastcall ExistingPosition(void*, void*, float*, const float*) {}
struct Projection {
    bool accept = true, finite = true;
    unsigned calls = 0;
};
bool Project(const float* point, float* normalized, void* user) {
    auto& config = *static_cast<Projection*>(user);
    ++config.calls;
    Require((point[0] == 100||point[0]==50) && point[1] == 200 && point[2] == 300,
            "projection received another control's target");
    normalized[0] = config.finite ? (point[0]==50?.2f:.8f) : std::numeric_limits<float>::quiet_NaN();
    normalized[1] = 0.25f;
    normalized[2] = 0;
    return config.accept;
}
void CheckPosition(const float* actual, float x, float y) {
    static unsigned step=0;++step;
    if(!(std::fabs(actual[0]-x)<.001f&&std::fabs(actual[1]-y)<.001f&&actual[2]==0)){
        const auto stats=AimUI::Snapshot();
        std::fprintf(stderr,"Position step %u: got %.6f %.6f %.6f, expected %.6f %.6f; observed=%lu adjusted=%lu stale=%lu\n",
            step,actual[0],actual[1],actual[2],x,y,stats.observed,stats.adjusted,stats.stale);
    }
    Require(std::fabs(actual[0] - x) < 0.001f && std::fabs(actual[1] - y) < 0.001f && actual[2] == 0,
            "UI coordinate conversion or x86 hook ABI was incorrect");
}
VROptions::State HiddenCrosshair(){VROptions::State state{};state.showCrosshair=0;state.showAimMarkers=1;return state;}
VROptions::State HiddenMarkers(){VROptions::State state{};state.showCrosshair=0;state.showAimMarkers=0;return state;}
CameraAim::Targets extraTargets{};
unsigned extraReads=0;bool invalidateExtra=false;
VROptions::State NativeOnly(){VROptions::State state{};state.showCrosshair=1;state.showAimMarkers=0;return state;}
struct SpriteFixture {unsigned count,reserved;const float* quad;};
struct DrawnSprite {float position[3];const SpriteFixture* submitted;float u,v,width;};
DrawnSprite drawn[2]{};
unsigned drawCount=0;
void __fastcall DrawReticleFixture(void*,void*,std::uintptr_t texture,const SpriteFixture* sprite,const float* view,
    const float* position,unsigned flags,unsigned count,unsigned blend){
    Require(texture==1&&sprite->count==1&&view[0]==16&&flags==11&&count==1&&blend==0,"replayed sprite keeps native texture and draw arguments");
    Require(drawCount<2,"at most one stock sprite per hand");
    auto& next=drawn[drawCount++];
    next.submitted=sprite;
    std::memcpy(next.position,position,sizeof(next.position));
}
BOOL __cdecl ReadExtra(CameraAim::Targets* output) {++extraReads;*output=extraTargets;if(invalidateExtra)extraTargets.validMask=0;return TRUE;}
void CheckOverlay() {
    AimUI::RegisterOptions(HiddenCrosshair);
    extraTargets.bytes=sizeof(extraTargets);extraTargets.version=CameraAim::Version;extraTargets.tick=GetTickCount();
    extraTargets.validMask=3;extraTargets.world[0][0]=100;extraTargets.world[0][1]=200;extraTargets.world[0][2]=300;
    std::memcpy(extraTargets.world[1],extraTargets.world[0],sizeof(extraTargets.world[1]));
    float pixel[2]{};
    Require(AimUI::SecondaryPosition(640,480,pixel)&&std::fabs(pixel[0]-512)<.01&&std::fabs(pixel[1]-120)<.01,
        "left collision target projects into the current eye's backbuffer");
    extraTargets.validMask=2;Require(!AimUI::SecondaryPosition(640,480,pixel),"single rifle does not draw a second reticle");
    extraTargets.validMask=3;extraTargets.tick=GetTickCount()-101;
    Require(!AimUI::SecondaryPosition(640,480,pixel),"stale secondary reticle hidden");
    extraTargets.tick=GetTickCount();
    WNDCLASSW cls{};cls.lpfnWndProc=DefWindowProcW;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"BloodMoneyReticleFixture";
    RegisterClassW(&cls);
    const auto window=CreateWindowW(cls.lpszClassName,L"",WS_OVERLAPPED,0,0,640,480,nullptr,nullptr,cls.hInstance,nullptr);
    Require(window!=nullptr,"create hidden graphics fixture window");
    auto* d3d=Direct3DCreate9(D3D_SDK_VERSION);Require(d3d!=nullptr,"create local D3D9 test device");
    D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;pp.hDeviceWindow=window;
    pp.BackBufferWidth=640;pp.BackBufferHeight=480;pp.BackBufferFormat=D3DFMT_X8R8G8B8;
    IDirect3DDevice9* device=nullptr;
    Require(SUCCEEDED(d3d->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,
        D3DCREATE_SOFTWARE_VERTEXPROCESSING|D3DCREATE_FPU_PRESERVE,&pp,&device)),"create hidden HAL renderer");
    IDirect3DSurface9 *backbuffer=nullptr,*temporary=nullptr,*readback=nullptr;
    device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&backbuffer);
    Require(backbuffer&&SUCCEEDED(device->CreateRenderTarget(64,64,D3DFMT_X8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&temporary,nullptr)),"fixture render targets");
    device->Clear(0,nullptr,D3DCLEAR_TARGET,0xFF101010,1,0);
    device->SetRenderTarget(0,temporary);const D3DVIEWPORT9 original{2,3,40,45,0,1};device->SetViewport(&original);
    device->SetFVF(D3DFVF_XYZ);device->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE);
    extraTargets.tick=GetTickCount();extraTargets.validMask=1;
    const auto beforeDraw=AimUI::Snapshot();
    AimUI::DrawSecondary(device,backbuffer,nullptr);
    const auto afterDraw=AimUI::Snapshot();
    Require(afterDraw.markerDraws[0]==beforeDraw.markerDraws[0]+1&&afterDraw.markerDraws[1]==beforeDraw.markerDraws[1],
        "per-hand diagnostics count only a rendered left weapon marker");
    D3DVIEWPORT9 restored{};DWORD fvf=0,scissor=0;IDirect3DSurface9* restoredTarget=nullptr;
    device->GetViewport(&restored);device->GetFVF(&fvf);device->GetRenderState(D3DRS_SCISSORTESTENABLE,&scissor);
    device->GetRenderTarget(0,&restoredTarget);
    Require(std::memcmp(&original,&restored,sizeof(original))==0&&fvf==D3DFVF_XYZ&&scissor==TRUE&&restoredTarget==temporary,
        "secondary draw restores native viewport, vertex format, scissor and render target");
    restoredTarget->Release();
    Require(SUCCEEDED(device->CreateOffscreenPlainSurface(640,480,D3DFMT_X8R8G8B8,D3DPOOL_SYSTEMMEM,&readback,nullptr))&&
        SUCCEEDED(device->GetRenderTargetData(backbuffer,readback)),"read rendered reticle without a game or VR session");
    D3DLOCKED_RECT lock{};Require(SUCCEEDED(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY)),"lock local reticle pixels");
    bool visible=false;
    for(int y=117;y<=122;++y)for(int x=509;x<=514;++x) {
        DWORD color=0;std::memcpy(&color,static_cast<unsigned char*>(lock.pBits)+y*lock.Pitch+x*4,4);
        if((color&0xFFFFFF)==0x46E1FF)visible=true;
    }
    readback->UnlockRect();Require(visible,"matching left reticle exists in captured backbuffer pixels");
    AimUI::RegisterOptions(HiddenMarkers);
    extraTargets.tick=GetTickCount();extraTargets.laserMask=1;
    const auto beforeLaser=AimUI::Snapshot();const auto readsBefore=extraReads;invalidateExtra=true;
    AimUI::DrawSecondary(device,backbuffer,nullptr);
    Require(extraReads==readsBefore+1,"laser mask and projected point use one snapshot even if producer changes during the draw");
    invalidateExtra=false;extraTargets.validMask=1;
    Require(AimUI::Snapshot().leftLaserDraws==beforeLaser.leftLaserDraws+1,
        "purchased left laser remains visible with crosshair and aim markers disabled");
    Require(SUCCEEDED(device->GetRenderTargetData(backbuffer,readback))&&
        SUCCEEDED(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY)),"read laser pixels");
    DWORD red=0;std::memcpy(&red,static_cast<unsigned char*>(lock.pBits)+120*lock.Pitch+512*4,4);
    readback->UnlockRect();Require((red&0xFFFFFF)==0xFF2323,"left laser is a red point at the projected surface target");
    extraTargets.laserMask=0;AimUI::DrawSecondary(device,backbuffer,nullptr);
    Require(AimUI::Snapshot().leftLaserDraws==beforeLaser.leftLaserDraws+1,"unbought laser is not drawn");
    AimUI::RegisterOptions(HiddenCrosshair);
    readback->Release();temporary->Release();backbuffer->Release();device->Release();d3d->Release();
    DestroyWindow(window);UnregisterClassW(cls.lpszClassName,cls.hInstance);
}
} // namespace

int main(int argc,char** argv) {
    // Synthetic executable functions use the exact validated prefixes and
    // original calling conventions. The fake reticle wrapper's CALL ends at
    // the real verified return RVA, exercising the detour's caller filter.
    const auto paddingBegin = reinterpret_cast<std::uintptr_t>(&fixturePadding[0]);
    const auto paddingEnd = paddingBegin + sizeof(fixturePadding);
    Require(0x820000 >= paddingBegin && 0x821000 <= paddingEnd,
            "fixture must be linked at image base 0x400000 with ASLR disabled");
    auto* enginePage = reinterpret_cast<unsigned char*>(0x820000);
    auto* image = static_cast<unsigned char*>(VirtualAlloc(nullptr, 0x423000,
        MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    Require(image, "synthetic executable allocation failed");
    const auto base = reinterpret_cast<std::uintptr_t>(image);
    Projection config;
    Require(MH_Initialize() == MH_OK, "MinHook initialization failed");
    Require(!AimUI::Install(base, Project, &config), "invalid signatures were accepted");

    const unsigned char updateCode[] = {
        0x8B,0x15,0x20,0x08,0x82,0x00,0x83,0xEC,0x34,0x56,
        0x8B,0xF1,0x8B,0x46,0x48,0x8B,0x08,0x3B,0x4A,0x48,
        0x5E,0x83,0xC4,0x34,0xC3
    };
    const unsigned char positionCode[] = {
        0x8B,0x44,0x24,0x08,0x8B,0xD1,0xD9,0x42,0x18,
        0x8B,0x4C,0x24,0x04,0xD8,0x48,0x04,
        0xD9,0x42,0x14,0xD8,0x08,0xC7,0x41,0x08,0,0,0,0,
        0xD9,0x19,0xD9,0x59,0x04,
        0xD9,0x01,0xD8,0x02,0xD9,0x19,
        0xD9,0x41,0x04,0xD8,0x42,0x04,0xD9,0x59,0x04,
        0xD9,0x42,0x08,0xD9,0x59,0x08,0xC2,0x08,0x00
    };
    std::memcpy(image + kUpdate, updateCode, sizeof(updateCode));
    std::memcpy(image + kPosition, positionCode, sizeof(positionCode));
    unsigned char wrapperCode[] = {
        0x8B,0x4C,0x24,0x04,0xFF,0x74,0x24,0x0C,0xFF,0x74,0x24,0x0C,
        0xE8,0,0,0,0,0xC3
    };
    const std::int32_t relativeCall = static_cast<std::int32_t>(kPosition - kReturn);
    std::memcpy(wrapperCode + 13, &relativeCall, sizeof(relativeCall));
    std::memcpy(image + kReturn - 17, wrapperCode, sizeof(wrapperCode));
    FlushInstructionCache(GetCurrentProcess(), image, 0x423000);

    auto* updateTarget = image + kUpdate;
    auto* positionTarget = image + kPosition;
    Require(MH_CreateHook(positionTarget, reinterpret_cast<void*>(&ExistingPosition), nullptr) == MH_OK,
            "preexisting hook setup failed");
    Require(!AimUI::Install(base, Project, &config), "conflicting preexisting hook was accepted");
    Require(MH_EnableHook(updateTarget) == MH_ERROR_NOT_CREATED,
            "partial installation left its update hook behind");
    Require(MH_EnableHook(positionTarget) == MH_OK,
            "rollback removed or changed another owner's hook");
    Require(MH_DisableHook(positionTarget) == MH_OK && MH_RemoveHook(positionTarget) == MH_OK,
            "preexisting test hook cleanup failed");

    alignas(4) unsigned char gameData[0xA44]{}, player[0x900]{}, otherControl[0x50]{};
    alignas(4) unsigned char segment[0x4C]{}, otherSegment[0x4C]{}, engineData[0x4C]{};
    const float target[3] = {100,200,300};
    const float otherTarget[3] = {-1,-2,-3};
    std::memcpy(segment + 0x2C, target, sizeof(target));
    std::memcpy(otherSegment + 0x2C, otherTarget, sizeof(otherTarget));
    StorePointer(enginePage + 0x820, engineData);
    StorePointer(image + 0x42083C, gameData);
    StorePointer(gameData + 0xA40, player);
    StorePointer(player + 0x814, segment);
    StorePointer(otherControl + 0x48, otherSegment);
    unsigned char playerBefore[sizeof(player)];
    std::memcpy(playerBefore, player, sizeof(player));

    Require(AimUI::Install(base, Project, &config), "valid synthetic hooks did not install");
    Require(AimUI::Install(base, Project, &config), "repeated identical installation failed");
    Require(!AimUI::Install(base + 1, Project, &config), "different executable reused installed hooks");
    using Update = void (__thiscall*)(void*);
    using Position = void (__thiscall*)(void*,float*,const float*);
    using Draw = void (__cdecl*)(void*,float*,const float*);
    const auto update = reinterpret_cast<Update>(updateTarget);
    const auto position = reinterpret_cast<Position>(positionTarget);
    const auto draw = reinterpret_cast<Draw>(image + kReturn - 17);
    // The real transform takes pixels and keeps renderer size at +1C/+20.
    // Original reticle input includes its sprite anchor and half-pixel bias.
    float transform[9] = {1,2,0,0,0,0.1f,0.25f,1000,800};
    const float input[3] = {484.5f,416.5f,0};
    float output[3]{};

    draw(transform, output, input);
    CheckPosition(output, 49.45f, 106.125f);
    Require(AimUI::Snapshot().stale == 1 && config.calls == 0,
            "missing aim target should preserve original reticle");
    update(player + 0x7CC);
    draw(transform, output, input);
    CheckPosition(output, 79.45f, 56.125f);
    Require(AimUI::Snapshot().observed == 1 && AimUI::Snapshot().adjusted == 1,
            "player aim observation/projection counters are incorrect");
    Require(std::memcmp(player, playerBefore, sizeof(player)) == 0,
            "hook changed original gameplay state");

    position(transform, output, input);
    CheckPosition(output, 49.45f, 106.125f);
    Require(config.calls == 1, "unrelated HUD caller invoked projection");
    update(otherControl);
    draw(transform, output, input);
    CheckPosition(output, 79.45f, 56.125f);
    Require(AimUI::Snapshot().observed == 1, "another control replaced the player's aim target");

    config.accept = false;
    draw(transform, output, input);
    CheckPosition(output, 49.45f, 106.125f);
    config.accept = true;
    config.finite = false;
    draw(transform, output, input);
    CheckPosition(output, 49.45f, 106.125f);
    Require(AimUI::Snapshot().adjusted == 2, "failed/nonfinite projection counted as adjusted");
    config.finite = true;

    transform[7] = std::numeric_limits<float>::quiet_NaN();
    const unsigned projectionCalls = config.calls;
    draw(transform, output, input);
    CheckPosition(output, 49.45f, 106.125f);
    Require(config.calls == projectionCalls && AimUI::Snapshot().adjusted == 2,
            "invalid renderer dimensions were used for reticle projection");
    transform[7] = 20000;
    draw(transform, output, input);
    CheckPosition(output, 49.45f, 106.125f);
    Require(config.calls == projectionCalls, "unsupported renderer dimensions were accepted");
    transform[7] = 1000;

    // Sleep(260) can span only 250 GetTickCount milliseconds at Windows timer
    // granularity. Assert expiry against the same clock as the production gate.
    const DWORD expireBegin=GetTickCount();
    while(GetTickCount()-expireBegin<=250)Sleep(1);
    draw(transform, output, input);
    CheckPosition(output, 49.45f, 106.125f);
    Require(AimUI::Snapshot().stale == 2, "expired aim target was projected");
    const float invalidPoint[3] = {std::numeric_limits<float>::quiet_NaN(),0,0};
    std::memcpy(segment + 0x2C, invalidPoint, sizeof(invalidPoint));
    update(player + 0x7CC);
    draw(transform, output, input);
    CheckPosition(output, 49.45f, 106.125f);
    Require(AimUI::Snapshot().observed == 1 && AimUI::Snapshot().stale == 3,
            "nonfinite engine aim target was accepted");

    Require(AimUI::RegisterOptions(HiddenCrosshair),"register independent crosshair visibility");
    draw(transform,output,input);CheckPosition(output,-6552.6f,-16382.f);
    reinterpret_cast<Position>(positionTarget)(transform,output,input);CheckPosition(output,49.45f,106.125f);
    AimUI::RegisterOptions(NativeOnly);
    Require(AimUI::RegisterTargets(ReadExtra),"register tracked reticle provider");
    extraTargets.bytes=sizeof(extraTargets);extraTargets.version=CameraAim::Version;
    extraTargets.tick=GetTickCount();extraTargets.validMask=3;
    extraTargets.world[0][0]=50;extraTargets.world[0][1]=200;extraTargets.world[0][2]=300;
    std::memcpy(extraTargets.world[1],extraTargets.world[0],sizeof(extraTargets.world[1]));
    extraTargets.world[1][0]=100;
    draw(transform,output,input);CheckPosition(output,79.45f,56.125f);
    alignas(4) unsigned char osd[0x900]{};std::memcpy(osd+0x8BC,transform,sizeof(transform));
    auto* source=reinterpret_cast<SpriteFixture*>(osd+0x63C);
    auto* quad=reinterpret_cast<float*>(osd+0x648);
    *source={1,0,quad};quad[3]=0;quad[8]=.5f;quad[23]=.1f;quad[24]=.2f;
    AimUI::RegisterNativeReticleView(+[](unsigned& pass){static unsigned generation=0;pass=++generation;return 1.5f;});
    std::uintptr_t drawTable[5]{};drawTable[4]=reinterpret_cast<std::uintptr_t>(&DrawReticleFixture);
    std::uintptr_t renderer=reinterpret_cast<std::uintptr_t>(drawTable);
    const float extent[]{16,16,0};
    struct {std::uintptr_t texture;const SpriteFixture* sprite;const float* view;const float* position;unsigned flags,count,blend;}
        args{1,source,extent,output,11,1,0};
    const auto drawNative=[&](){
        drawCount=0;Require(DrawNativeReticles(osd,&renderer,&args),"tracked aim handled with native renderer");
        // Native SubmitQuad stores pointers and consumes geometry later.
        for(unsigned i=0;i<drawCount;++i){
            auto& next=drawn[i];
            const auto* geometry=next.submitted->quad;
            Require(geometry!=quad,"queued native renderer cannot borrow mutable ZOSD geometry");
            next.u=geometry[3];next.v=geometry[8];next.width=geometry[23];
        }
    };
    const auto nativeDraws=AimUI::Snapshot().nativeLeftDraws;
    extraTargets.validMask=3u|(1u<<CameraAim::ShotgunShift);
    draw(transform,output,input);drawNative();CheckPosition(drawn[0].position,19.45f,56.125f);
    Require(drawCount==2&&drawn[0].submitted!=drawn[1].submitted&&AimUI::Snapshot().nativeLeftDraws==nativeDraws+1,
        "both native draw commands retain independent geometry until flush");
    const float nativeRing[]{.5f,.5f,1.f,.5f,1.f,0.f,.5f,0.f};
    const float tintedCross[]{0.f,1.f,.5f,1.f,.5f,.5f,0.f,.5f};
    Require(!std::memcmp(drawn[0].submitted->quad+3,nativeRing,sizeof(nativeRing))&&
        !std::memcmp(drawn[1].submitted->quad+3,tintedCross,sizeof(tintedCross)),
        "left shotgun uses the native ring while right pistol preserves its native cross and target tint");
    Require(std::fabs(drawn[0].width-.15f)<.0001f&&std::fabs(drawn[1].width-.15f)<.0001f&&quad[23]==.1f&&quad[3]==0.f&&quad[8]==.5f,
        "both stock sprites match the stereo projection and restore the OSD's shared quad");
    extraTargets.validMask=3u|(2u<<CameraAim::ShotgunShift);
    draw(transform,output,input);drawNative();
    Require(drawCount==2&&drawn[0].u==0.f&&drawn[1].u==.5f,"swapping hands swaps the native atlas selections");
    extraTargets.validMask=1;extraTargets.tick=GetTickCount();
    draw(transform,output,input);CheckPosition(output,19.45f,56.125f);
    drawNative();
    Require(drawCount==1&&AimUI::Snapshot().nativeLeftDraws==nativeDraws+2,"a single left gun uses one native sprite");
    AimUI::RegisterTrackedReticles(+[]{return true;});
    extraTargets.validMask=3u|(2u<<CameraAim::LaserUpgradeShift);extraTargets.laserMask=0;
    draw(transform,output,input);CheckPosition(output,19.45f,56.125f);
    drawNative();
    Require(drawCount==1&&AimUI::Snapshot().nativeLeftDraws==nativeDraws+2,"right laser with no hit leaves only the left stock sprite");
    extraTargets.validMask=3u|(1u<<CameraAim::LaserUpgradeShift);
    draw(transform,output,input);CheckPosition(output,79.45f,56.125f);
    drawNative();
    Require(drawCount==1&&AimUI::Snapshot().nativeLeftDraws==nativeDraws+2,"left laser leaves only the right stock sprite");
    for(const unsigned mask:{2u|(2u<<CameraAim::LaserUpgradeShift),0u}){
        extraTargets.validMask=mask;extraTargets.tick=GetTickCount();
        draw(transform,output,input);CheckPosition(output,-6552.6f,-16382.f);
    }
    extraTargets.validMask=3u;extraTargets.tick=GetTickCount()-101;
    draw(transform,output,input);CheckPosition(output,-6552.6f,-16382.f);
    AimUI::RegisterTrackedReticles(nullptr);
    if(argc!=2||std::strcmp(argv[1],"--native-only"))CheckOverlay();

    Require(MH_DisableHook(positionTarget) == MH_OK && MH_DisableHook(updateTarget) == MH_OK,
            "test hook shutdown failed");
    Require(MH_RemoveHook(positionTarget) == MH_OK && MH_RemoveHook(updateTarget) == MH_OK,
            "test hook removal failed");
    MH_Uninitialize();
    VirtualFree(image, 0, MEM_RELEASE);
    std::puts("Aim UI synthetic x86 hooks passed: ABI, signatures, rollback, player filtering, reticle filtering and stale targets.");
    return 0;
}
