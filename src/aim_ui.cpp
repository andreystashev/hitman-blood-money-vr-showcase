#include "game_address.hpp"
#include "game_signature.hpp"
#include "aim_ui.hpp"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <iterator>
#include <d3d9.h>
#include "MinHook.h"
#include "options_bridge.hpp"

static_assert(sizeof(void*) == 4, "Blood Money aim hooks must be x86");
namespace {
constexpr std::uintptr_t kAimUpdateRva = 0x22F4B0;
constexpr std::uintptr_t kPositionRva = 0x25FF90;
constexpr std::uintptr_t kReticleReturnRva = 0x2629AF;
constexpr std::uintptr_t kReticleDrawRva = 0x2629D5;
constexpr unsigned char kAimSignature[] = {
    0x8B,0x15,0x20,0x08,0x82,0x00,0x83,0xEC,0x34,0x56,
    0x8B,0xF1,0x8B,0x46,0x48,0x8B,0x08,0x3B,0x4A,0x48
};
constexpr unsigned char kPositionSignature[] = {
    0x8B,0x44,0x24,0x08,0x8B,0xD1,0xD9,0x42,0x18,
    0x8B,0x4C,0x24,0x04,0xD8,0x48,0x04
};
using UpdateAim = void (__thiscall*)(void*);
using PositionUI = void (__thiscall*)(void*, float*, const float*);
UpdateAim originalUpdate = nullptr;
PositionUI originalPosition = nullptr;
AimUI::ProjectFn projection = nullptr;
void* projectionUser = nullptr;
std::atomic<CameraAim::ReadTargets> readTargets{nullptr};
std::atomic<AimUI::OptionsReader> optionsReader{OptionsBridge::Current};
std::atomic<bool(*)()> trackedReticles{nullptr};
std::atomic<float(*)(unsigned&)> nativeReticleView{nullptr};
bool TrackedReticles(){const auto active=trackedReticles.load();return active&&active()&&readTargets.load();}
std::uintptr_t installedBase = 0;
std::atomic<unsigned long> observed{0}, adjusted{0}, stale{0};
std::atomic<unsigned long> markerDraws[2]{},markerProjectionRejected{0};
std::atomic<unsigned long> leftLaserDraws{0};
std::atomic<unsigned long> nativeLeftDraws{0};
thread_local CameraAim::Targets nativeReticles{};
thread_local float nativeReticleInput[3]{};
thread_local unsigned nativeShotguns=0;
SRWLOCK targetLock = SRWLOCK_INIT;
struct Target {
    float world[3]{};
    DWORD tick = 0;
    bool valid = false;
} target;

bool Read(std::uintptr_t address, void* output, SIZE_T count) {
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             output, count, &copied) && copied == count;
}
bool Signature(std::uintptr_t address, const unsigned char* expected, SIZE_T count) {
    unsigned char bytes[sizeof(kAimSignature)]{};
    return count <= sizeof(bytes) && Read(address, bytes, count) &&
           GameSignature::MatchAddress(address,bytes,expected,count);
}
bool Finite(const float* v) {
    return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}

bool ReadAimTargets(CameraAim::Targets& points){
    points={};points.bytes=sizeof(points);points.version=CameraAim::Version;
    const auto read=readTargets.load();
    return read&&read(&points)&&points.bytes==sizeof(points)&&points.version==CameraAim::Version&&
        GetTickCount()-points.tick<=100;
}

bool ReticlePixels(void* transform,const float* input,const float* world,float (&pixels)[3]){
    float dimensions[2]{},normalized[3]{};
    if(!Finite(world)||!Read(reinterpret_cast<std::uintptr_t>(transform)+0x1C,dimensions,sizeof(dimensions))||
       !std::isfinite(dimensions[0])||!std::isfinite(dimensions[1])||dimensions[0]<1||dimensions[1]<1||
       dimensions[0]>16384||dimensions[1]>16384||!projection(world,normalized,projectionUser)||!Finite(normalized))return false;
    pixels[0]=input[0]+(normalized[0]-.5f)*dimensions[0];
    pixels[1]=input[1]+(normalized[1]-.5f)*dimensions[1];pixels[2]=input[2];
    return Finite(pixels);
}

extern "C" {
void* originalReticleDraw=nullptr;
// ZOSD draws the Pointers_01_OSD_H3 atlas through a one-quad descriptor.
struct NativeReticleQuad {
    float origin[3],uv[8],other[12],halfWidth,halfHeight;
    unsigned color[4];
};
static_assert(sizeof(NativeReticleQuad)==0x74&&offsetof(NativeReticleQuad,halfWidth)==0x5C);
struct NativeReticleSprite {
    unsigned count,reserved;
    const NativeReticleQuad* quad;
};
struct NativeReticleArgs {
    std::uintptr_t texture;
    const NativeReticleSprite* sprite;
    const void* view;
    const float* position;
    unsigned flags,count,blend;
};
// SubmitQuad (475370) copies the transform and keeps the shape pointer
// until flush. Hold a distinct shape and quad for each queued submission.
struct ReticleSubmission {
    NativeReticleSprite sprite;
    NativeReticleQuad quad;
};
struct ReticlePass {
    unsigned generation=0,used=0;
    ReticleSubmission submissions[8]{};
};
thread_local ReticlePass reticlePasses[4]{};
std::uintptr_t afterReticleDraw=0;
BOOL __cdecl DrawNativeReticles(void* osd,void* renderer,const NativeReticleArgs* args){
    const unsigned mask=nativeReticles.validMask&3u;
    nativeReticles.validMask=0;
    if(!mask||!args->texture||!args->sprite||!args->view||args->flags!=11||args->count!=1)return FALSE;
    auto* bytes=static_cast<unsigned char*>(osd);
    const auto* sprite=args->sprite;
    const auto* quad=reinterpret_cast<const NativeReticleQuad*>(bytes+0x648);
    if(sprite!=reinterpret_cast<const NativeReticleSprite*>(bytes+0x63C)||sprite->count!=1||sprite->quad!=quad)return FALSE;
    std::uintptr_t table=0,draw=0;
    if(!Read(reinterpret_cast<std::uintptr_t>(renderer),&table,sizeof(table))||!Read(table+0x10,&draw,sizeof(draw))||!draw)return FALSE;
    using NativeDraw=void(__thiscall*)(void*,std::uintptr_t,const NativeReticleSprite*,const void*,const float*,unsigned,unsigned,unsigned);
    const auto drawSprite=reinterpret_cast<NativeDraw>(draw);
    const auto* transform=reinterpret_cast<const float*>(bytes+0x8BC);
    const auto readView=nativeReticleView.load();
    if(!readView)return FALSE;
    unsigned generation=0;
    const float eyeAspect=readView(generation);
    auto& pass=reticlePasses[generation%std::size(reticlePasses)];
    if(pass.generation!=generation){pass.generation=generation;pass.used=0;}
    if(pass.used+(mask==3u?2:1)>std::size(pass.submissions))return FALSE;
    // Convert the eye's tangent-space aspect to the native sprite units.
    const float horizontalSpan=std::fabs(transform[5]*transform[7]);
    const float verticalSpan=std::fabs(transform[6]*transform[8]);
    const float aspect=verticalSpan>0?eyeAspect*horizontalSpan/verticalSpan:0.f;
    const auto drawHand=[&](unsigned hand,const float* position){
        // 6609D0 uses the left atlas half for the cross, the right for the
        // ring, and the bottom row for the stock aim-assist tint.
        const float u=(nativeShotguns&(1u<<hand))?.5f:0.f;
        const float v=hand==1?quad->uv[5]:0.f;
        const float uv[]{u,v+.5f,u+.5f,v+.5f,u+.5f,v,u,v};
        auto& queued=pass.submissions[pass.used++];
        queued.sprite=*sprite;
        queued.quad=*quad;
        queued.sprite.quad=&queued.quad;
        std::memcpy(queued.quad.uv,uv,sizeof(uv));
        if(std::isfinite(aspect)&&aspect>.2f&&aspect<5.f&&std::isfinite(quad->halfHeight)&&quad->halfHeight>0)
            queued.quad.halfWidth=quad->halfHeight*aspect;
        drawSprite(renderer,args->texture,&queued.sprite,args->view,position,args->flags,args->count,args->blend);
    };
    if(mask==3u){
        auto* positionTransform=bytes+0x8BC;
        float input[3]{},position[3]{};
        if(ReticlePixels(positionTransform,nativeReticleInput,nativeReticles.world[0],input)){
            originalPosition(positionTransform,position,input);
            drawHand(0,position);
            ++nativeLeftDraws;
        }
    }
    drawHand((mask&2u)?1u:0u,args->position);
    return TRUE;
}
__attribute__((naked)) void NativeReticleDrawHook(){
    // Replacement consumes the original thiscall's seven stack arguments.
    __asm__ volatile("pushfl; pushal; leal 36(%esp), %eax; pushl %eax; pushl %edi; pushl %esi; call _DrawNativeReticles; addl $12, %esp;"
                     "testl %eax, %eax; jz 1f; popal; popfl; leal 28(%esp), %esp; jmp *_afterReticleDraw;"
                     "1: popal; popfl; jmp *_originalReticleDraw;");
}
}

void __fastcall ObserveAim(void* control, void*) {
    originalUpdate(control);
    std::uintptr_t gameData = 0, hitman = 0;
    if (!Read(GameAddress::At(installedBase,0x42083C), &gameData, sizeof(gameData)) || !gameData ||
        !Read(gameData + 0xA40, &hitman, sizeof(hitman)) || !hitman ||
        reinterpret_cast<std::uintptr_t>(control) != hitman + 0x7CC) return;
    // Original player weaponsControl is embedded at Hitman+0x7CC; its +0x48
    // points to the engine's real collision segment. The firing path takes
    // its normal mouse target from this exact world-space +0x2C field.
    std::uintptr_t segment = 0;
    Target next{};
    if (Read(reinterpret_cast<std::uintptr_t>(control) + 0x48, &segment, sizeof(segment)) &&
        segment && Read(segment + 0x2C, next.world, sizeof(next.world)) && Finite(next.world)) {
        next.tick = GetTickCount();
        next.valid = true;
        ++observed;
    }
    AcquireSRWLockExclusive(&targetLock);
    target = next;
    ReleaseSRWLockExclusive(&targetLock);
}

__attribute__((noinline)) void __fastcall PositionReticle(void* transform, void*,
                                                         float* output, const float* input) {
    // This must be taken directly in the detour, never in a helper whose
    // return address would identify this module instead of the game caller.
    const auto caller = reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if (caller != GameAddress::At(installedBase,kReticleReturnRva) || !projection) {
        originalPosition(transform, output, input);
        return;
    }
    nativeReticles={};
    const auto hide=[&]{
        const float hidden[3]={-65536,-65536,input[2]};
        originalPosition(transform,output,hidden);
    };
    if(!optionsReader.load()().showCrosshair){hide();return;}
    const bool tracked=TrackedReticles();
    const bool fresh=ReadAimTargets(nativeReticles);
    // The purchased attachment suppresses the HUD sprite even when its beam
    // has no surface hit. Preserve the original texture and native draw call.
    const unsigned laser=(nativeReticles.validMask>>CameraAim::LaserUpgradeShift)|nativeReticles.laserMask;
    nativeShotguns=(nativeReticles.validMask>>CameraAim::ShotgunShift)&3u;
    nativeReticles.validMask=fresh?(nativeReticles.validMask&~laser&3u):0;
    Target point{};
    if(nativeReticles.validMask){
        const auto primary=(nativeReticles.validMask&2u)?1u:0u;
        std::memcpy(point.world,nativeReticles.world[primary],sizeof(point.world));
        std::memcpy(nativeReticleInput,input,sizeof(nativeReticleInput));
        point.tick=nativeReticles.tick;point.valid=true;
    }else if(tracked){hide();return;}
    else {
        AcquireSRWLockShared(&targetLock);point=target;ReleaseSRWLockShared(&targetLock);
    }
    if (!point.valid || GetTickCount() - point.tick > 250) {
        ++stale;
        originalPosition(transform, output, input);
        return;
    }
    // OSD Draw (662490) stores the renderer's pixel width/height immediately
    // after this transform's origin and scales, at +1C/+20. PositionUI takes
    // pixel coordinates. Preserve the original sprite anchor and half-pixel
    // adjustment instead of treating its input as a normalized point.
    float pixels[3]{};
    if (ReticlePixels(transform,input,point.world,pixels)) {
        ++adjusted;
        originalPosition(transform, output, pixels);
    } else if(tracked){
        hide();
    } else {
        originalPosition(transform, output, input);
    }
}
} // namespace

namespace AimUI {
void RegisterTrackedReticles(bool (*active)()){trackedReticles=active;}
void RegisterNativeReticleView(float (*view)(unsigned&)){nativeReticleView=view;}
bool RegisterOptions(OptionsReader read) {if(!read)return false;optionsReader=read;return true;}
bool RegisterTargets(CameraAim::ReadTargets read) {
    if(!read)return false;
    CameraAim::ReadTargets expected=nullptr;
    return readTargets.compare_exchange_strong(expected,read)||expected==read;
}
static bool MarkerFromSnapshot(const CameraAim::Targets& points,unsigned hand,float width,float height,float output[2]) {
    if(hand>1||!projection||!output||!std::isfinite(width)||!std::isfinite(height)||width<1||height<1||
       !(points.validMask&(1u<<hand))||!Finite(points.world[hand]))return false;
    float normalized[3]{};
    if(!projection(points.world[hand],normalized,projectionUser)||!Finite(normalized)||
       normalized[0]<0||normalized[0]>1||normalized[1]<0||normalized[1]>1){++markerProjectionRejected;return false;}
    output[0]=normalized[0]*width;output[1]=normalized[1]*height;return true;
}
bool MarkerPosition(unsigned hand,float width,float height,float output[2]) {
    const auto read=readTargets.load();CameraAim::Targets points{};points.bytes=sizeof(points);points.version=CameraAim::Version;
    if(!read||!read(&points)||points.bytes!=sizeof(points)||points.version!=CameraAim::Version||GetTickCount()-points.tick>100)return false;
    return MarkerFromSnapshot(points,hand,width,height,output);
}
bool SecondaryPosition(float width,float height,float output[2]) {return MarkerPosition(0,width,height,output);}
void DrawSecondary(IDirect3DDevice9* device,IDirect3DSurface9* backbuffer,void*) {
    if(!device||!backbuffer)return;
    const auto options=optionsReader.load()();
    const bool markers=options.showAimMarkers!=0;
    if(options.showCrosshair&&TrackedReticles())return;
    CameraAim::Targets laser{};laser.bytes=sizeof(laser);laser.version=CameraAim::Version;
    const auto read=readTargets.load();
    const bool fresh=read&&read(&laser)&&laser.bytes==sizeof(laser)&&laser.version==CameraAim::Version&&GetTickCount()-laser.tick<=100;
    if(!fresh)return;
    const bool leftLaser=(laser.validMask&laser.laserMask&1u)!=0;
    if(!markers&&!leftLaser)return;
    D3DSURFACE_DESC description{};float center[2]{};
    if(FAILED(backbuffer->GetDesc(&description))||
       (!MarkerFromSnapshot(laser,0,float(description.Width),float(description.Height),center)&&!MarkerFromSnapshot(laser,1,float(description.Width),float(description.Height),center)))return;
    IDirect3DStateBlock9* state=nullptr;IDirect3DSurface9* oldTarget=nullptr;IDirect3DSurface9* oldDepth=nullptr;
    if(FAILED(device->CreateStateBlock(D3DSBT_ALL,&state)))return;
    if(FAILED(state->Capture())||FAILED(device->GetRenderTarget(0,&oldTarget))) {state->Release();return;}
    device->GetDepthStencilSurface(&oldDepth);
    if(SUCCEEDED(device->BeginScene())) {
        if(SUCCEEDED(device->SetRenderTarget(0,backbuffer))&&SUCCEEDED(device->SetDepthStencilSurface(nullptr))) {
            D3DVIEWPORT9 viewport{0,0,description.Width,description.Height,0,1};device->SetViewport(&viewport);
            device->SetVertexShader(nullptr);device->SetPixelShader(nullptr);device->SetTexture(0,nullptr);
            device->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE);
            device->SetRenderState(D3DRS_ZENABLE,FALSE);device->SetRenderState(D3DRS_ZWRITEENABLE,FALSE);
            device->SetRenderState(D3DRS_LIGHTING,FALSE);device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
            device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);device->SetRenderState(D3DRS_STENCILENABLE,FALSE);
            device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);
            device->SetRenderState(D3DRS_COLORWRITEENABLE,0xF);
            device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);
            device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE);
            device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);
            device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE);
            device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
            struct Vertex {float x,y,z,rhw;DWORD color;};
            for(unsigned hand=0;hand<2;++hand) {
            if(!markers&&!(hand==0&&leftLaser))continue;
            if(!MarkerFromSnapshot(laser,hand,float(description.Width),float(description.Height),center))continue;
            if(hand==0&&leftLaser){
                const float x=center[0]-.5f,y=center[1]-.5f,r=2.5f;
                const DWORD red=D3DCOLOR_ARGB(255,255,35,35);
                const Vertex dot[6]={{x-r,y-r,0,1,red},{x+r,y-r,0,1,red},{x-r,y+r,0,1,red},
                    {x-r,y+r,0,1,red},{x+r,y-r,0,1,red},{x+r,y+r,0,1,red}};
                if(SUCCEEDED(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,dot,sizeof(Vertex))))++leftLaserDraws;
                if(!markers)continue;
            }
            const float radius=8;const DWORD color=hand?D3DCOLOR_ARGB(255,245,245,245):D3DCOLOR_ARGB(255,70,225,255);
            const Vertex lines[4]={{center[0]-radius-.5f,center[1]-.5f,0,1,color},
                {center[0]+radius-.5f,center[1]-.5f,0,1,color},
                {center[0]-.5f,center[1]-radius-.5f,0,1,color},
                {center[0]-.5f,center[1]+radius-.5f,0,1,color}};
            if(SUCCEEDED(device->DrawPrimitiveUP(D3DPT_LINELIST,2,lines,sizeof(Vertex))))++markerDraws[hand];
            }
        }
        device->EndScene();
    }
    device->SetRenderTarget(0,oldTarget);device->SetDepthStencilSurface(oldDepth);state->Apply();
    if(oldDepth)oldDepth->Release();oldTarget->Release();state->Release();
}
bool Install(std::uintptr_t exeBase, ProjectFn project, void* user) {
    if (installedBase) return exeBase == installedBase && project == projection && user == projectionUser;
    if (!exeBase || !project || exeBase + kReticleReturnRva < exeBase) return false;
    auto* updateTarget = reinterpret_cast<void*>(GameAddress::At(exeBase,kAimUpdateRva));
    auto* positionTarget = reinterpret_cast<void*>(GameAddress::At(exeBase,kPositionRva));
    if (!Signature(GameAddress::At(exeBase,kAimUpdateRva), kAimSignature, sizeof(kAimSignature)) ||
        !Signature(GameAddress::At(exeBase,kPositionRva), kPositionSignature, sizeof(kPositionSignature))) return false;

    bool updateCreated = false, positionCreated = false;
    bool updateEnabled = false, positionEnabled = false;
    auto rollback = [&]() {
        // Remove only hooks created here; other camera/D3D hooks and an
        // existing hook reported by MH_ERROR_ALREADY_CREATED remain intact.
        if (positionEnabled) MH_DisableHook(positionTarget);
        if (updateEnabled) MH_DisableHook(updateTarget);
        if (positionCreated) MH_RemoveHook(positionTarget);
        if (updateCreated) MH_RemoveHook(updateTarget);
        installedBase = 0;
        projection = nullptr;
        projectionUser = nullptr;
    };
    if (MH_CreateHook(updateTarget, reinterpret_cast<void*>(&ObserveAim),
                      reinterpret_cast<void**>(&originalUpdate)) != MH_OK) return false;
    updateCreated = true;
    if (MH_CreateHook(positionTarget, reinterpret_cast<void*>(&PositionReticle),
                      reinterpret_cast<void**>(&originalPosition)) != MH_OK) {
        rollback(); return false;
    }
    positionCreated = true;
    projection = project;
    projectionUser = user;
    installedBase = exeBase;
    if (MH_EnableHook(updateTarget) != MH_OK) { rollback(); return false; }
    updateEnabled = true;
    if (MH_EnableHook(positionTarget) != MH_OK) { rollback(); return false; }
    positionEnabled = true;
    constexpr unsigned char drawCode[]{0x8B,0xCF,0xFF,0x52,0x10};
    const auto draw=GameAddress::At(exeBase,kReticleDrawRva);
    afterReticleDraw=GameAddress::At(exeBase,kReticleDrawRva+sizeof(drawCode));
    if(draw&&afterReticleDraw&&Signature(draw,drawCode,sizeof(drawCode))){
        auto* address=reinterpret_cast<void*>(draw);
        if(MH_CreateHook(address,reinterpret_cast<void*>(&NativeReticleDrawHook),&originalReticleDraw)==MH_OK&&
           MH_EnableHook(address)!=MH_OK){MH_RemoveHook(address);originalReticleDraw=nullptr;}
    }
    return true;
}
Stats Snapshot() {
    return {observed.load(), adjusted.load(), stale.load(),{markerDraws[0].load(),markerDraws[1].load()},markerProjectionRejected.load(),leftLaserDraws.load(),nativeLeftDraws.load()};
}
} // namespace AimUI
