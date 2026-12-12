#include "reload_visual.hpp"
#include "MinHook.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include "reload_labels.hpp"
#include "debris_occlusion.hpp"

namespace {
using EndScene = HRESULT (STDMETHODCALLTYPE*)(IDirect3DDevice9*);
EndScene originalEndScene = nullptr;
void* hookTarget = nullptr;
ReloadVisual::ReadState readState = nullptr;
void* callbackUser = nullptr;
IDirect3DDevice9* gameDevice = nullptr;
std::atomic<bool> installed{false};
std::atomic<bool> captureDriven{false};
std::atomic<std::uint64_t> endScenes{0}, framesDrawn{0}, magazinesDrawn{0}, hintsDrawn{0};
std::atomic<std::uint64_t> skipped{0}, staleFrames{0}, errors{0};
std::atomic<std::int32_t> lastResult{S_OK};
thread_local bool inEndScene = false;
thread_local IDirect3DDevice9* lastFrameDevice = nullptr;
thread_local std::uint32_t lastFrameGeneration = 0;
thread_local bool lastFrameDrawn = false;
constexpr float kNear = 0.1f;
constexpr DWORD kFVF = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;

struct Point { float x, y, z; };
struct Vertex { float x, y, z, rhw; DWORD color; };
struct Geometry {
    std::array<Vertex, 16384> triangles{};
    std::array<Vertex, 1024> lines{};
    unsigned triangleVertices = 0, lineVertices = 0, magazines = 0, hints = 0;
};
bool Finite3(const float* values) {
    for (unsigned i = 0; i < 3; ++i)
        if (!std::isfinite(values[i]) || std::fabs(values[i]) > 1.0e8f) return false;
    return true;
}
bool GoodBasis(const float* basis) {
    for (unsigned row = 0; row < 3; ++row) {
        const float* p = basis + row * 3;
        if (!Finite3(p)) return false;
        const float norm = p[0]*p[0] + p[1]*p[1] + p[2]*p[2];
        if (norm < 0.8f || norm > 1.2f) return false;
    }
    for (unsigned i = 0; i < 3; ++i)
        for (unsigned j = i + 1; j < 3; ++j) {
            float dot = 0;
            for (unsigned k = 0; k < 3; ++k) dot += basis[i*3+k]*basis[j*3+k];
            if (std::fabs(dot) > 0.1f) return false;
        }
    return true;
}
bool GoodView(const ReloadVisual::View& view) {
    if (!view.valid || !GoodBasis(view.basis) || !Finite3(view.position)) return false;
    for (float fov : view.fov)
        if (!std::isfinite(fov) || fov < 0.01f || fov > 10) return false;
    return true;
}
Point CameraPoint(const ReloadVisual::View& view, const float* world) {
    Point p{};
    for (unsigned i = 0; i < 3; ++i) {
        const float delta = world[i] - view.position[i];
        p.x += delta * view.basis[6+i];
        p.y += delta * view.basis[3+i];
        p.z += delta * view.basis[i];
    }
    return p;
}
float Distance(const ReloadVisual::View& view, const Point& p, unsigned plane) {
    switch (plane) {
    case 0: return p.z - kNear;
    case 1: return p.x + p.z * view.fov[0];
    case 2: return p.z * view.fov[1] - p.x;
    case 3: return p.z * view.fov[2] - p.y;
    default: return p.y + p.z * view.fov[3];
    }
}
Point Interpolate(const Point& a, const Point& b, float t) {
    return {a.x + (b.x-a.x)*t, a.y + (b.y-a.y)*t, a.z + (b.z-a.z)*t};
}
Vertex Project(const ReloadVisual::View& view, const D3DVIEWPORT9& viewport,
               const Point& p, DWORD color) {
    const float u = (p.x / p.z + view.fov[0]) / (view.fov[0] + view.fov[1]);
    const float v = (view.fov[2] - p.y / p.z) / (view.fov[2] + view.fov[3]);
    return {viewport.X + u*viewport.Width - 0.5f,
            viewport.Y + v*viewport.Height - 0.5f, 0.0f, 1.0f/p.z, color};
}
void Face(Geometry& geometry, const ReloadVisual::View& view,
          const D3DVIEWPORT9& viewport, const Point* points, DWORD color) {
    std::array<Point, 16> input{}, output{};
    unsigned count = 4;
    std::copy(points, points + 4, input.begin());
    for (unsigned plane = 0; plane < 5 && count; ++plane) {
        unsigned next = 0;
        Point previous = input[count-1];
        float previousDistance = Distance(view, previous, plane);
        for (unsigned i = 0; i < count; ++i) {
            const Point current = input[i];
            const float currentDistance = Distance(view, current, plane);
            if ((previousDistance >= 0) != (currentDistance >= 0)) {
                if (next >= output.size()) return;
                output[next++] = Interpolate(previous, current,
                    previousDistance/(previousDistance-currentDistance));
            }
            if (currentDistance >= 0) {
                if (next >= output.size()) return;
                output[next++] = current;
            }
            previous = current;
            previousDistance = currentDistance;
        }
        input = output;
        count = next;
    }
    if (count < 3 || geometry.triangleVertices + (count-2)*3 > geometry.triangles.size()) return;
    for (unsigned i = 1; i + 1 < count; ++i) {
        geometry.triangles[geometry.triangleVertices++] = Project(view, viewport, input[0], color);
        geometry.triangles[geometry.triangleVertices++] = Project(view, viewport, input[i], color);
        geometry.triangles[geometry.triangleVertices++] = Project(view, viewport, input[i+1], color);
    }
}
void Line(Geometry& geometry, const ReloadVisual::View& view,
          const D3DVIEWPORT9& viewport, Point a, Point b, DWORD color) {
    for (unsigned plane = 0; plane < 5; ++plane) {
        const float da = Distance(view, a, plane), db = Distance(view, b, plane);
        if (da < 0 && db < 0) return;
        if ((da >= 0) != (db >= 0)) {
            const Point cut = Interpolate(a, b, da/(da-db));
            if (da < 0) a = cut; else b = cut;
        }
    }
    if (geometry.lineVertices + 2 > geometry.lines.size()) return;
    geometry.lines[geometry.lineVertices++] = Project(view, viewport, a, color);
    geometry.lines[geometry.lineVertices++] = Project(view, viewport, b, color);
}
void Outline(Geometry& geometry,const ReloadVisual::View& view,const D3DVIEWPORT9& viewport,const ReloadVisual::Box& box){
    if(!box.visible||!Finite3(box.center)||!Finite3(box.halfExtents)||!GoodBasis(box.basis))return;
    for(float extent:box.halfExtents)if(extent<=0||extent>1000)return;
    Point points[8]{};
    for(unsigned i=0;i<8;++i){float world[3];std::copy(box.center,box.center+3,world);
        for(unsigned a=0;a<3;++a)for(unsigned c=0;c<3;++c)world[c]+=box.basis[a*3+c]*box.halfExtents[a]*((i&(1u<<a))?1.f:-1.f);
        points[i]=CameraPoint(view,world);
    }
    for(unsigned i=0;i<8;++i)for(unsigned a=0;a<3;++a)if(!(i&(1u<<a)))Line(geometry,view,viewport,points[i],points[i|(1u<<a)],box.color);
}
DWORD Shade(DWORD color, float factor) {
    return (color & 0xFF000000u) |
        (static_cast<DWORD>(((color >> 16) & 255)*factor) << 16) |
        (static_cast<DWORD>(((color >> 8) & 255)*factor) << 8) |
        static_cast<DWORD>((color & 255)*factor);
}
void Magazine(Geometry& geometry, const ReloadVisual::View& view,
              const D3DVIEWPORT9& viewport, const ReloadVisual::Box& box) {
    if (!box.visible || !Finite3(box.center) || !Finite3(box.halfExtents) || !GoodBasis(box.basis)) return;
    for (float extent : box.halfExtents) if (extent <= 0 || extent > 1000) return;
    if(box.cartridge){
        // A closed, shaded cylinder along the insertion axis, with a smaller
        // projectile nose. Depth-sort faces exactly like the magazine volume.
        constexpr unsigned segments=12;
        struct Surface {Point quad[4];float depth=0;DWORD color=0;};
        const bool spent=box.cartridge==2;
        Surface faces[segments*5]{};
        auto point=[&](float axial,float angle,float radius){
            const float local[]{axial,std::cos(angle)*box.halfExtents[1]*radius,
                std::sin(angle)*box.halfExtents[2]*radius};
            float world[3]{};
            for(unsigned i=0;i<3;++i){world[i]=box.center[i];
                for(unsigned row=0;row<3;++row)world[i]+=box.basis[row*3+i]*local[row];}
            return CameraPoint(view,world);
        };
        for(unsigned i=0;i<segments;++i){
            const float a=i*6.28318530718f/segments,b=(i+1)*6.28318530718f/segments;
            const float back=-box.halfExtents[0],tip=box.halfExtents[0],shoulder=spent?tip:box.halfExtents[0]*.6f;
            faces[i].quad[0]=point(back,a,1);faces[i].quad[1]=point(back,b,1);
            faces[i].quad[2]=point(shoulder,b,1);faces[i].quad[3]=point(shoulder,a,1);
            faces[i+segments].quad[0]=point(shoulder,a,1);faces[i+segments].quad[1]=point(shoulder,b,1);
            faces[i+segments].quad[2]=point(tip,b,spent?.76f:.4f);faces[i+segments].quad[3]=point(tip,a,spent?.76f:.4f);
            faces[i+segments*2].quad[0]=point(back,0,0);faces[i+segments*2].quad[1]=point(back,a,1);
            faces[i+segments*2].quad[2]=point(back,b,1);faces[i+segments*2].quad[3]=point(back,0,0);
            if(spent){
                const float floor=back+box.halfExtents[0]*.2f;
                faces[i+segments*3].quad[0]=point(tip,a,.76f);faces[i+segments*3].quad[1]=point(tip,b,.76f);
                faces[i+segments*3].quad[2]=point(floor,b,.76f);faces[i+segments*3].quad[3]=point(floor,a,.76f);
                faces[i+segments*4].quad[0]=point(floor,0,0);faces[i+segments*4].quad[1]=point(floor,a,.76f);
                faces[i+segments*4].quad[2]=point(floor,b,.76f);faces[i+segments*4].quad[3]=point(floor,0,0);
            }else{
                faces[i+segments*3].quad[0]=point(tip,0,0);faces[i+segments*3].quad[1]=point(tip,a,.4f);
                faces[i+segments*3].quad[2]=point(tip,b,.4f);faces[i+segments*3].quad[3]=point(tip,0,0);
            }
            for(unsigned part=0;part<(spent?5u:4u);++part){auto& face=faces[i+segments*part];
                for(const auto& p:face.quad)face.depth+=p.z;
                face.color=Shade(box.color,spent&&part>=3?.16f:.65f+.3f*std::fabs(std::cos(a)));}
        }
        const unsigned faceCount=segments*(spent?5u:4u);
        std::sort(faces,faces+faceCount,[](const Surface& a,const Surface& b){return a.depth>b.depth;});
        const unsigned before=geometry.triangleVertices;
        for(unsigned f=0;f<faceCount;++f)Face(geometry,view,viewport,faces[f].quad,faces[f].color);
        if(geometry.triangleVertices!=before)++geometry.magazines;
        return;
    }
    // Separate steel body, base plate, follower and feed lips. All component
    // faces share one depth ordering, so the magazine reads as a solid object.
    struct Surface {Point quad[4];float depth=0;DWORD color=0;};
    Surface surfaces[144]{};unsigned count=0;
    constexpr unsigned faces[6][4] = {{0,1,3,2},{4,6,7,5},{0,4,5,1},{2,3,7,6},{0,2,6,4},{1,5,7,3}};
    constexpr float shade[6] = {0.56f,0.86f,0.65f,1.0f,0.72f,0.94f};
    auto part=[&](float x,float y,float z,float ex,float ey,float ez,DWORD color){
        if(count+6>144)return;
        const float center[]{x,y,z},extent[]{ex,ey,ez};Point corners[8]{};
        for(unsigned c=0;c<8;++c){float world[3]{};
            for(unsigned a=0;a<3;++a){world[a]=box.center[a];for(unsigned row=0;row<3;++row)
                world[a]+=box.basis[row*3+a]*box.halfExtents[row]*(center[row]+extent[row]*((c&(1u<<row))?1.f:-1.f));}
            corners[c]=CameraPoint(view,world);}
        for(unsigned f=0;f<6;++f){auto& face=surfaces[count++];face.color=Shade((color&0xFFFFFFu)|(box.color&0xFF000000u),shade[f]);
            for(unsigned c=0;c<4;++c){face.quad[c]=corners[faces[f][c]];face.depth+=face.quad[c].z;}}
    };
    part(-.06f,0,0,.84f,.80f,.80f,box.color);
    part(-.94f,0,0,.08f,1,1,0xFF252B32);
    part(.83f,0,0,.05f,.72f,.74f,0xFF252B32);
    part(.92f,0,-.69f,.12f,.8f,.12f,0xFF9CA6AF);
    part(.92f,0,.69f,.12f,.8f,.12f,0xFF9CA6AF);
    // Witness holes on both sides of the steel shell.
    for(int i=0;i<4;++i)for(float side:{-.81f,.81f})
        part(-.60f+i*.32f,0,side,.045f,.17f,.015f,0xFF151B22);
    for(int i=0;i<4;++i)for(float side:{-.81f,.81f})
        part(-.60f+i*.32f,side,0,.045f,.015f,.17f,0xFF151B22);
    std::sort(surfaces,surfaces+count,[](const Surface& a,const Surface& b){return a.depth>b.depth;});
    const unsigned before=geometry.triangleVertices;
    const unsigned magazinesBefore=geometry.magazines;
    for(unsigned i=0;i<count;++i)Face(geometry,view,viewport,surfaces[i].quad,surfaces[i].color);
    if(box.loaded){
        ReloadVisual::Box round=box;round.cartridge=1;round.color=(box.color&0xFF000000u)|0xCCA44F;
        for(unsigned a=0;a<3;++a){round.center[a]+=box.basis[a]*box.halfExtents[0]*.94f;
            round.basis[a]=box.basis[3+a];round.basis[3+a]=box.basis[a];round.basis[6+a]=-box.basis[6+a];}
        round.halfExtents[0]=box.halfExtents[1]*.8f;
        round.halfExtents[1]=round.halfExtents[2]=box.halfExtents[2]*.32f;
        Magazine(geometry,view,viewport,round);
    }
    geometry.magazines=magazinesBefore;
    if (geometry.triangleVertices != before) ++geometry.magazines;
}
void Target(Geometry& geometry, const ReloadVisual::View& view,
            const D3DVIEWPORT9& viewport, const ReloadVisual::Hint& hint) {
    if (!hint.visible || !Finite3(hint.center) || !std::isfinite(hint.radius) ||
        hint.radius <= 0 || hint.radius > 1000) return;
    constexpr unsigned segments = 24;
    const unsigned before = geometry.lineVertices;
    const Point center = CameraPoint(view, hint.center);
    // World-space great circles show depth instead of a camera-facing disc.
    for(unsigned plane=0;plane<3;++plane){
        auto point=[&](float angle){float world[3]{hint.center[0],hint.center[1],hint.center[2]};
            world[plane]+=std::cos(angle)*hint.radius;world[(plane+1)%3]+=std::sin(angle)*hint.radius;
            return CameraPoint(view,world);};
        Point previous=point(0);
        for(unsigned i=1;i<=segments;++i){const Point current=point(6.28318530718f*i/segments);
            Line(geometry,view,viewport,previous,current,hint.color);previous=current;}
    }
    Line(geometry, view, viewport, {center.x-hint.radius*.4f,center.y,center.z},
         {center.x+hint.radius*.4f,center.y,center.z}, hint.color);
    Line(geometry, view, viewport, {center.x,center.y-hint.radius*.4f,center.z},
         {center.x,center.y+hint.radius*.4f,center.z}, hint.color);
    if (geometry.lineVertices != before) ++geometry.hints;
}
bool BackbufferActive(IDirect3DDevice9* device) {
    IDirect3DSurface9* target = nullptr;
    IDirect3DSurface9* backbuffer = nullptr;
    const HRESULT targetResult = device->GetRenderTarget(0, &target);
    const HRESULT bufferResult = device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backbuffer);
    const bool active = SUCCEEDED(targetResult) && SUCCEEDED(bufferResult) && target && target == backbuffer;
    if (target) target->Release();
    if (backbuffer) backbuffer->Release();
    return active;
}
HRESULT STDMETHODCALLTYPE EndSceneHook(IDirect3DDevice9* device) {
    ++endScenes;
    if(captureDriven.load())return originalEndScene(device);
    if (device != gameDevice) {++skipped; return originalEndScene(device);}
    if (inEndScene) return originalEndScene(device);
    inEndScene = true;
    ReloadVisual::View view{};
    ReloadVisual::VisualState state{};
    if (readState && readState(&view, &state, callbackUser) && BackbufferActive(device) &&
        (!lastFrameDrawn || lastFrameDevice != device || lastFrameGeneration != view.generation)) {
        const auto before = framesDrawn.load();
        ReloadVisual::Draw(device, view, state);
        if (framesDrawn.load() != before) {
            lastFrameDevice = device;
            lastFrameGeneration = view.generation;
            lastFrameDrawn = true;
        }
    } else ++skipped;
    const HRESULT result = originalEndScene(device);
    inEndScene = false;
    return result;
}
}

namespace ReloadVisual {
void SetCaptureDriven(bool value){captureDriven=value;}
HRESULT DrawCapture(IDirect3DDevice9* device,IDirect3DSurface9* backbuffer,
                    const View& view,const VisualState& state) {
    if(!device||!backbuffer)return E_POINTER;
    if(!state.enabled||!GoodView(view))return S_FALSE;
    if(!state.showHints) {
        const auto hasVisible=[](const auto& boxes) {
            return std::any_of(std::begin(boxes),std::end(boxes),[](const Box& box){return box.visible!=0;});
        };
        if(!state.magazine.visible&&!state.extraCartridge.visible&&!state.pouchMagazine.visible&&
           !hasVisible(state.detached)&&!hasVisible(state.looseRounds)&&!hasVisible(state.looseCasings)) {
            ++skipped;
            return S_FALSE;
        }
    }
    D3DSURFACE_DESC description{};
    HRESULT result=backbuffer->GetDesc(&description);if(FAILED(result))return result;
    IDirect3DStateBlock9* saved=nullptr;IDirect3DSurface9* target=nullptr;IDirect3DSurface9* depth=nullptr;
    result=device->CreateStateBlock(D3DSBT_ALL,&saved);if(FAILED(result)||!saved)return FAILED(result)?result:E_FAIL;
    result=saved->Capture();
    if(SUCCEEDED(result))result=device->GetRenderTarget(0,&target);
    if(FAILED(result)){saved->Release();return result;}
    device->GetDepthStencilSurface(&depth);
    result=device->BeginScene();
    if(SUCCEEDED(result)) {
        result=device->SetRenderTarget(0,backbuffer);
        if(SUCCEEDED(result))result=device->SetDepthStencilSurface(nullptr);
        D3DVIEWPORT9 viewport{0,0,description.Width,description.Height,0,1};
        if(SUCCEEDED(result))result=device->SetViewport(&viewport);
        if(SUCCEEDED(result))result=Draw(device,view,state);
        const HRESULT ended=device->EndScene();if(SUCCEEDED(result)&&FAILED(ended))result=ended;
    }
    const auto restoredTarget=device->SetRenderTarget(0,target);
    const auto restoredDepth=device->SetDepthStencilSurface(depth);
    const auto restoredState=saved->Apply();
    if(SUCCEEDED(result)&&FAILED(restoredTarget))result=restoredTarget;
    if(SUCCEEDED(result)&&FAILED(restoredDepth))result=restoredDepth;
    if(SUCCEEDED(result)&&FAILED(restoredState))result=restoredState;
    if(depth)depth->Release();target->Release();saved->Release();
    return result;
}
HRESULT Draw(IDirect3DDevice9* device, const View& view, const VisualState& state) {
    if (!device) return E_POINTER;
    if (!state.enabled || !GoodView(view)) {++skipped; return S_FALSE;}
    const DWORD now = GetTickCount();
    if (now - view.tick > 250 || now - state.tick > 250) {++staleFrames; return S_FALSE;}
    D3DVIEWPORT9 viewport{};
    HRESULT result = device->GetViewport(&viewport);
    if (FAILED(result) || !viewport.Width || !viewport.Height) {
        if (SUCCEEDED(result)) result = E_INVALIDARG;
        ++errors; lastResult = result; return result;
    }
    Geometry geometry{};
    Magazine(geometry, view, viewport, state.magazine);
    Magazine(geometry, view, viewport, state.extraCartridge);
    Magazine(geometry, view, viewport, state.pouchMagazine);
    for(const auto& magazine:state.detached)Magazine(geometry,view,viewport,magazine);
    for(const auto& round:state.looseRounds)if(!DebrisOcclusion::Covered(view.position,round.center,state.debrisOccluders))Magazine(geometry,view,viewport,round);
    for(const auto& casing:state.looseCasings)if(!DebrisOcclusion::Covered(view.position,casing.center,state.debrisOccluders))Magazine(geometry,view,viewport,casing);
    if (state.showHints) {
        Target(geometry, view, viewport, state.pouch);
        for(const auto& pocket:state.pockets)Target(geometry,view,viewport,pocket);
        for(const auto& pouch:state.sidePouches)if(pouch.visible){
            Outline(geometry,view,viewport,pouch);
            auto flap=pouch;flap.halfExtents[1]*=.22f;
            for(unsigned a=0;a<3;++a)flap.center[a]+=pouch.basis[3+a]*pouch.halfExtents[1]*.65f;
            Outline(geometry,view,viewport,flap);
        }
        Target(geometry, view, viewport, state.magazineWell);
        Target(geometry, view, viewport, state.slide);
        Target(geometry, view, viewport, state.holster);
        for(const auto& box:state.outlines)Outline(geometry,view,viewport,box);
        Outline(geometry,view,viewport,state.slideGuide);
        Target(geometry,view,viewport,state.feedTip);
        if(state.guideVisible&&Finite3(state.guideFrom)&&Finite3(state.guideTo))
            Line(geometry,view,viewport,CameraPoint(view,state.guideFrom),CameraPoint(view,state.guideTo),state.guideColor);
    }
    bool labels=state.showHints&&(state.labels[0].prompt!=Prompt::None||state.labels[1].prompt!=Prompt::None);
    if(state.showHints)for(const auto& label:state.ammoLabels)labels=labels||label.text[0];
    if(state.showHints)for(const auto& label:state.pocketLabels)labels=labels||label.text[0];
    if (!geometry.triangleVertices && !geometry.lineVertices&&!labels) {++skipped; return S_FALSE;}
    IDirect3DStateBlock9* saved = nullptr;
    result = device->CreateStateBlock(D3DSBT_ALL, &saved);
    if (FAILED(result) || !saved) {
        if (SUCCEEDED(result)) result = E_FAIL;
        ++errors; lastResult = result; return result;
    }
    // D3DSBT_ALL captures the game shaders, transforms, viewport, textures,
    // vertex declaration and streams. DrawPrimitiveUP clears stream zero.
    auto check = [&](HRESULT next) {if (SUCCEEDED(result) && FAILED(next)) result = next;};
    check(device->SetVertexShader(nullptr));
    check(device->SetPixelShader(nullptr));
    check(device->SetFVF(kFVF));
    check(device->SetStreamSourceFreq(0, 1));
    check(device->SetTexture(0, nullptr));
    check(device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
    check(device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
    check(device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1));
    check(device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE));
    check(device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE));
    check(device->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID));
    check(device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE));
    check(device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE));
    check(device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE));
    check(device->SetRenderState(D3DRS_STENCILENABLE, FALSE));
    check(device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE));
    check(device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE));
    check(device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE));
    check(device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD));
    check(device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA));
    check(device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA));
    check(device->SetRenderState(D3DRS_LIGHTING, FALSE));
    check(device->SetRenderState(D3DRS_FOGENABLE, FALSE));
    check(device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE));
    check(device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0));
    check(device->SetRenderState(D3DRS_COLORWRITEENABLE, 15));
    if (SUCCEEDED(result) && geometry.triangleVertices)
        check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, geometry.triangleVertices/3,
                                      geometry.triangles.data(), sizeof(Vertex)));
    if (SUCCEEDED(result) && geometry.lineVertices)
        check(device->DrawPrimitiveUP(D3DPT_LINELIST, geometry.lineVertices/2,
                                      geometry.lines.data(), sizeof(Vertex)));
    if(SUCCEEDED(result)&&labels)for(const auto& label:state.labels){
        if(label.prompt==Prompt::None||!Finite3(label.center))continue;
        const auto point=CameraPoint(view,label.center);bool visible=true;
        for(unsigned plane=0;plane<5;++plane)if(Distance(view,point,plane)<0)visible=false;
        if(!visible)continue;const auto screen=Project(view,viewport,point,label.color);
        // Size the measured badge card; do not stretch a whole atlas row.
        if(!ReloadLabels::atlas.Ready(device))continue;
        const unsigned row=unsigned(label.prompt);const float aspect=row<8?ReloadLabels::atlas.widths[row]/64.f:1.f;
        const float height=std::min(std::clamp(float(viewport.Height)*.034f,26.f,46.f),float(viewport.Width)*.42f/std::max(1.f,aspect));
        const auto resultText=ReloadLabels::Draw(device,screen.x,screen.y,height,unsigned(label.prompt),label.color);
        check(resultText);if(resultText==S_OK)++geometry.hints;
    }
    auto drawCounts=[&](const auto& counts){for(const auto& label:counts){
        if(!label.text[0]||!Finite3(label.center))continue;
        const auto point=CameraPoint(view,label.center);bool visible=true;
        for(unsigned plane=0;plane<5;++plane)if(Distance(view,point,plane)<0)visible=false;
        if(!visible)continue;const auto screen=Project(view,viewport,point,label.color);
        const auto count=std::min<std::size_t>(95,std::wcslen(label.text));
        const float height=std::min(std::clamp(float(viewport.Height)*.018f,12.f,22.f),float(viewport.Width)*.42f/(float(count)*.65f));
        const auto drawn=ReloadLabels::DrawString(device,screen.x,screen.y,height,label.text,label.color);
        check(drawn);if(drawn==S_OK)++geometry.hints;
    }};
    if(SUCCEEDED(result)&&state.showHints){drawCounts(state.ammoLabels);drawCounts(state.pocketLabels);}
    const HRESULT restored = saved->Apply();
    saved->Release();
    check(restored);
    lastResult = result;
    if (FAILED(result)) ++errors;
    else {++framesDrawn; magazinesDrawn += geometry.magazines; hintsDrawn += geometry.hints;}
    return result;
}
bool Install(IDirect3DDevice9* device, ReadState callback, void* user) {
    if (!device || !callback) {lastResult = E_INVALIDARG; return false;}
    auto** table = *reinterpret_cast<void***>(device);
    void* target = table[42];
    if (installed.load()) return device == gameDevice && target == hookTarget && callback == readState && user == callbackUser;
    MH_STATUS status = MH_Initialize();
    if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED) {lastResult = E_FAIL; return false;}
    status = MH_CreateHook(target, reinterpret_cast<void*>(&EndSceneHook),
                           reinterpret_cast<void**>(&originalEndScene));
    if (status != MH_OK) {lastResult = E_FAIL; return false;}
    readState = callback; callbackUser = user; hookTarget = target; gameDevice = device;
    status = MH_EnableHook(target);
    if (status != MH_OK) {
        MH_RemoveHook(target); readState = nullptr; callbackUser = nullptr; hookTarget = nullptr; gameDevice = nullptr;
        lastResult = E_FAIL; return false;
    }
    installed = true; lastResult = S_OK; return true;
}
Stats Snapshot() {
    return {installed.load(),endScenes.load(),framesDrawn.load(),magazinesDrawn.load(),hintsDrawn.load(),
            skipped.load(),staleFrames.load(),errors.load(),lastResult.load()};
}
}
