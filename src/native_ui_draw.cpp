#include "native_ui_draw.hpp"
#include "ammo_foreground_depth.hpp"
#include "firstperson_clothing_pose.hpp"
#include "magazine_surface.hpp"
#include "pickup_outline.hpp"
#include "world_sprite_gpu.hpp"
#include <windows.h>
#include <d3d9.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>
#include "MinHook.h"

namespace NativeUIDraw {
namespace {
static_assert(sizeof(void*)==4,"The native D3D9 UI adapter is x86.");
using DrawPrimitive=HRESULT (STDMETHODCALLTYPE *)(IDirect3DDevice9*,D3DPRIMITIVETYPE,UINT,UINT);
using DrawIndexed=HRESULT (STDMETHODCALLTYPE *)(IDirect3DDevice9*,D3DPRIMITIVETYPE,INT,UINT,UINT,UINT,UINT);
using DrawUP=HRESULT (STDMETHODCALLTYPE *)(IDirect3DDevice9*,D3DPRIMITIVETYPE,UINT,const void*,UINT);
using DrawIndexedUP=HRESULT (STDMETHODCALLTYPE *)(IDirect3DDevice9*,D3DPRIMITIVETYPE,UINT,UINT,UINT,const void*,D3DFORMAT,const void*,UINT);
using Clear=HRESULT (STDMETHODCALLTYPE *)(IDirect3DDevice9*,DWORD,const D3DRECT*,DWORD,D3DCOLOR,float,DWORD);
Clear originalClear=nullptr;
DrawPrimitive originalPrimitive=nullptr;DrawIndexed originalIndexed=nullptr;
DrawUP originalUP=nullptr;DrawIndexedUP originalIndexedUP=nullptr;
std::atomic<IDirect3DDevice9*> sourceDevice{nullptr};
std::atomic<ReadView> viewReader{nullptr};
std::atomic<ReadClothingView> clothingReader{nullptr};
std::atomic<ReadMagazineDraw> magazineReader{nullptr};
std::atomic<ReadMagazineOccluder> magazineOccluder{nullptr};
std::atomic<ReadAmmoDepth> ammoDepthReader{nullptr};
std::atomic<HideGeometry> hideGeometryReader{nullptr};
std::atomic<std::uint64_t> seen{0},corrected{0},unsupported{0},failed{0},restored{0};
std::atomic<std::uint64_t> projectionRejected{0};
std::atomic<std::uint64_t> suppressed{0};
std::atomic<std::uint64_t> sleeveAdjusted{0},collarAdjusted{0},opaqueMagazineDraws{0},magazineCapTriangles{0},magazineAlphaDraws{0};
std::atomic<std::uint64_t> ammoDepthClears{0};
std::atomic<std::uint64_t> magazineDepthReplays{0};
std::atomic<std::uint64_t> bodyDepthDraws{0},bodyDepthReplays{0};
std::atomic<std::uint64_t> worldForegroundDepthClears{0};

struct ShaderSignature {std::size_t words;std::uint64_t hash;};
constexpr ShaderSignature HudShader{40,0xa9b38c27b8e34f0aull};
constexpr ShaderSignature WorldObjectShader{185,0x9bd81cf41df5a0a9ull};
bool KnownProgram(const std::vector<std::uint32_t>& words,ShaderSignature signature) {
    // Match instructions independently of optional compiler CTAB metadata.
    if(words.empty()||words[0]!=0xfffe0101u)return false;
    std::size_t at=1;
    while(at<words.size()&&(words[at]&0xffffu)==0xfffeu) {
        const auto count=(words[at]>>16)&0x7fffu;
        if(count>=words.size()-at)return false;
        at+=count+1;
    }
    if(words.size()-at!=signature.words)return false;
    std::uint64_t hash=1469598103934665603ull;
    const auto* bytes=reinterpret_cast<const unsigned char*>(words.data()+at);
    for(std::size_t i=0;i<signature.words*4;++i)hash=(hash^bytes[i])*1099511628211ull;
    return hash==signature.hash;
}
struct ShaderCache {
    const ShaderSignature signature;
    IDirect3DVertexShader9* shader=nullptr;bool known=false;
    ~ShaderCache(){if(shader)shader->Release();}
    bool Check(IDirect3DDevice9* device) {
        IDirect3DVertexShader9* current=nullptr;
        if(FAILED(device->GetVertexShader(&current))||!current)return false;
        if(current==shader){current->Release();return known;}
        if(shader)shader->Release();shader=current;known=false;
        UINT bytes=0;
        if(FAILED(shader->GetFunction(nullptr,&bytes))||!bytes||bytes>4096||bytes%4)return false;
        std::vector<std::uint32_t> code(bytes/4);
        if(FAILED(shader->GetFunction(code.data(),&bytes))||bytes!=code.size()*4)return false;
        known=KnownProgram(code,signature);return known;
    }
};
thread_local ShaderCache shaderCache{HudShader};
thread_local unsigned drawDepth=0;
struct ProjectionScope {
    IDirect3DDevice9* device=nullptr;float original[8]{};bool active=false,ready=true,suppress=false;
    explicit ProjectionScope(IDirect3DDevice9* candidate) {
        if(drawDepth++)return; // Some native D3D implementations nest draw methods.
        View view{};
        const auto read=viewReader.load();
        if(candidate!=sourceDevice.load()||!read||!read(view))return;
        ++seen;
        // The game composites its scene target into the presented backbuffer.
        // Surface identity therefore cannot identify HUD draws. Identify the
        // native HUD by its exact shader and this frame's camera projection.
        if(!shaderCache.Check(candidate)){++unsupported;return;}
        float registers[16]{},matrix[16]{};
        if(FAILED(candidate->GetVertexShaderConstantF(0,registers,4))){++failed;return;}
        // The real shader executes dp4(v0,cN). Transpose its four register rows
        // into the row-vector projection convention used by the portable math.
        for(int r=0;r<4;++r)for(int c=0;c<4;++c)matrix[r*4+c]=registers[c*4+r];
        // Verify the shader is using this frame's native HUD projection. A
        // cached camera-pass order alone cannot identify deferred native draws.
        for(int r=0;r<4;++r)for(int c:{0,1,3}) {
            const auto i=r*4+c;const float expected=view.nativeProjection[i];
            if(!std::isfinite(expected)||!std::isfinite(matrix[i])||
               std::fabs(matrix[i]-expected)>1e-5f*std::max(1.f,std::fabs(expected))) {++projectionRejected;return;}
        }
        // The VR action list supplies its own panel. Suppress only a verified
        // native HUD shader using this frame's exact HUD camera projection;
        // world geometry, inventory item models and the new overlay continue.
        if(view.suppress){suppress=true;++suppressed;return;}
        const auto& plane=view.plane;
        if(!UIPlane::Project(matrix,plane.fov,plane.eye,plane.width,plane.distance,plane.aspect)){++failed;return;}
        float next[8]{};
        for(int r=0;r<2;++r)for(int c=0;c<4;++c)next[r*4+c]=matrix[c*4+r];
        device=candidate;std::memcpy(original,registers,sizeof(original));
        if(SUCCEEDED(device->SetVertexShaderConstantF(0,next,2))){active=true;++corrected;}
        else {++failed;ready=SUCCEEDED(device->SetVertexShaderConstantF(0,original,2));if(!ready)++failed;}
    }
    ~ProjectionScope(){if(active)Finish(E_FAIL);--drawDepth;}
    HRESULT Finish(HRESULT result) {
        if(active) {
            active=false;
            const auto restore=device->SetVertexShaderConstantF(0,original,2);
            if(FAILED(restore)){++failed;return restore;}
            ++restored;
        }
        return result;
    }
};
struct IndexedRange {INT base;UINT min,vertices,start,primitives;};
void TraceMagazineMaterial(IDirect3DDevice9* device,DWORD mask,DWORD blend,DWORD source,DWORD destination,
    const IndexedRange* range,D3DPRIMITIVETYPE type){
    static const auto location=[]{
        std::array<wchar_t,MAX_PATH> path{};
        if(GetEnvironmentVariableW(L"BLOODMONEY_MAGAZINE_DRAW_LOG",path.data(),path.size())>=path.size())path[0]=0;
        return path;
    }();
    if(!location[0])return;
    IDirect3DPixelShader9* pixel=nullptr;IDirect3DSurface9* target=nullptr;
    device->GetPixelShader(&pixel);device->GetRenderTarget(0,&target);
    const std::uintptr_t key[]={reinterpret_cast<std::uintptr_t>(pixel),reinterpret_cast<std::uintptr_t>(target),mask,blend,source,destination};
    thread_local std::uintptr_t seen[64][6]{};thread_local unsigned count=0;
    bool known=count==64;
    for(unsigned i=0;i<count&&!known;++i)known=std::memcmp(seen[i],key,sizeof(key))==0;
    if(!known){
        std::memcpy(seen[count++],key,sizeof(key));
        if(auto* file=_wfopen(location.data(),L"at")){
            D3DSURFACE_DESC description{};D3DVIEWPORT9 viewport{};
            if(target)target->GetDesc(&description);device->GetViewport(&viewport);
            DWORD depth=0,zwrite=0,zfunc=0,alphaTest=0,alphaFunc=0,separate=0;
            device->GetRenderState(D3DRS_ZENABLE,&depth);device->GetRenderState(D3DRS_ZWRITEENABLE,&zwrite);
            device->GetRenderState(D3DRS_ZFUNC,&zfunc);device->GetRenderState(D3DRS_ALPHATESTENABLE,&alphaTest);
            device->GetRenderState(D3DRS_ALPHAFUNC,&alphaFunc);device->GetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,&separate);
            std::fprintf(file,"rt=%p format=%d viewport=%ux%u mask=%u blend=%u source=%u dest=%u separate=%u depth=%u write=%u compare=%u cutout=%u alphaFunc=%u shader=%p",
                target,description.Format,unsigned(viewport.Width),unsigned(viewport.Height),unsigned(mask),unsigned(blend),unsigned(source),unsigned(destination),
                unsigned(separate),unsigned(depth),unsigned(zwrite),unsigned(zfunc),unsigned(alphaTest),unsigned(alphaFunc),pixel);
            UINT bytes=0;
            if(pixel&&SUCCEEDED(pixel->GetFunction(nullptr,&bytes))&&bytes&&bytes<=16384&&bytes%4==0){
                std::vector<DWORD> words(bytes/4);
                if(SUCCEEDED(pixel->GetFunction(words.data(),&bytes)))for(DWORD word:words)std::fprintf(file," %08lx",static_cast<unsigned long>(word));
            }
            std::fputc(10,file);
            if(range){
                IDirect3DIndexBuffer9* indices=nullptr;
                IDirect3DVertexBuffer9* vertices=nullptr;
                UINT offset=0,stride=0;
                if(SUCCEEDED(device->GetIndices(&indices))&&indices&&
                   SUCCEEDED(device->GetStreamSource(0,&vertices,&offset,&stride))&&vertices){
                    D3DINDEXBUFFER_DESC indexDesc{};D3DVERTEXBUFFER_DESC vertexDesc{};
                    indices->GetDesc(&indexDesc);vertices->GetDesc(&vertexDesc);
                    void* indexData=nullptr;void* vertexData=nullptr;
                    const auto readIndex=indices->Lock(0,0,&indexData,D3DLOCK_READONLY);
                    const auto readVertex=vertices->Lock(0,0,&vertexData,D3DLOCK_READONLY);
                    std::fprintf(file,"type=%d base=%d min=%u vertices=%u start=%u triangles=%u offset=%u stride=%u indexUsage=%lx indexRead=%lx vertexUsage=%lx vertexRead=%lx\n",
                        int(type),range->base,range->min,range->vertices,range->start,range->primitives,offset,stride,
                        static_cast<unsigned long>(indexDesc.Usage),static_cast<unsigned long>(readIndex),
                        static_cast<unsigned long>(vertexDesc.Usage),static_cast<unsigned long>(readVertex));
                    if(SUCCEEDED(readVertex))vertices->Unlock();
                    if(SUCCEEDED(readIndex))indices->Unlock();
                }
                if(indices)indices->Release();if(vertices)vertices->Release();
            }
            std::fclose(file);
        }
    }
    if(pixel)pixel->Release();if(target)target->Release();
}
struct MagazineCap {
    IDirect3DDevice9* device=nullptr;
    IDirect3DVertexBuffer9* vertices=nullptr;
    IDirect3DIndexBuffer9* indices=nullptr;
    UINT vertexStart=0,indexStart=0,vertexCount=0,triangleCount=0,stride=0;
    std::vector<unsigned char> bytes;
    std::vector<MagazineSurface::Index> caps;
};
void TraceMagazineSurface(const MagazineCap& cap,const std::vector<MagazineSurface::Point>& points,
    const std::vector<MagazineSurface::Index>& indices){
    static const auto location=[]{
        std::array<wchar_t,MAX_PATH> path{};
        if(GetEnvironmentVariableW(L"BLOODMONEY_MAGAZINE_MESH_LOG",path.data(),path.size())>=path.size())path[0]=0;
        return path;
    }();
    if(!location[0])return;
    if(auto* file=_wfopen(location.data(),L"at")){
        std::fprintf(file,"mesh,%u,%u,%u,%u,%zu\n",cap.vertexStart,cap.indexStart,cap.vertexCount,cap.triangleCount,cap.caps.size()/3);
        for(const auto& point:points)std::fprintf(file,"v,%.5f,%.5f,%.5f\n",point.x,point.y,point.z);
        for(unsigned i=0;i<indices.size();i+=3)std::fprintf(file,"t,%u,%u,%u\n",indices[i],indices[i+1],indices[i+2]);
        for(unsigned i=0;i<cap.caps.size();i+=3)std::fprintf(file,"c,%u,%u,%u\n",cap.caps[i],cap.caps[i+1],cap.caps[i+2]);
        std::fclose(file);
    }
}
void ReadMagazineCap(MagazineCap& cap){
    IDirect3DVertexDeclaration9* declaration=nullptr;
    if(FAILED(cap.device->GetVertexDeclaration(&declaration))||!declaration)return;
    D3DVERTEXELEMENT9 elements[MAXD3DDECLLENGTH+1]{};
    UINT count=std::size(elements);
    const auto result=declaration->GetDeclaration(elements,&count);
    declaration->Release();
    if(FAILED(result)||!count||count>std::size(elements))return;
    UINT position=cap.stride;
    for(unsigned i=0;i+1<count;++i){
        const auto& element=elements[i];
        if(element.Stream!=0)return;
        if(element.Usage==D3DDECLUSAGE_POSITION&&!element.UsageIndex&&element.Type==D3DDECLTYPE_FLOAT3)position=element.Offset;
    }
    if(position+sizeof(MagazineSurface::Point)>cap.stride)return;
    D3DINDEXBUFFER_DESC indexDesc{};
    D3DVERTEXBUFFER_DESC vertexDesc{};
    if(FAILED(cap.indices->GetDesc(&indexDesc))||indexDesc.Format!=D3DFMT_INDEX16||
       FAILED(cap.vertices->GetDesc(&vertexDesc)))return;
    const auto vertexBytes=cap.vertexCount*cap.stride;
    const auto indexBytes=cap.triangleCount*3u*sizeof(MagazineSurface::Index);
    if(cap.vertexStart>vertexDesc.Size||vertexBytes>vertexDesc.Size-cap.vertexStart||
       cap.indexStart>indexDesc.Size||indexBytes>indexDesc.Size-cap.indexStart)return;
    cap.bytes.resize(vertexBytes);
    std::vector<MagazineSurface::Index> indices(cap.triangleCount*3u);
    void* data=nullptr;
    if(FAILED(cap.indices->Lock(cap.indexStart,UINT(indexBytes),&data,D3DLOCK_READONLY))||!data)return;
    std::memcpy(indices.data(),data,indexBytes);
    cap.indices->Unlock();
    if(FAILED(cap.vertices->Lock(cap.vertexStart,vertexBytes,&data,D3DLOCK_READONLY))||!data)return;
    std::memcpy(cap.bytes.data(),data,vertexBytes);
    cap.vertices->Unlock();
    std::vector<MagazineSurface::Point> points(cap.vertexCount);
    for(unsigned i=0;i<cap.vertexCount;++i)
        std::memcpy(&points[i],cap.bytes.data()+i*cap.stride+position,sizeof(points[i]));
    cap.caps=MagazineSurface::CloseOpenSurfaces(points,indices);
    TraceMagazineSurface(cap,points,indices);
}
void CloseMagazineDraw(IDirect3DDevice9* device,D3DPRIMITIVETYPE type,const IndexedRange* range,bool countColor=true){
    // These are the bounded, exact native material ranges of the held item.
    // Other draw paths keep their original vertex/index streams.
    if(!range||type!=D3DPT_TRIANGLELIST||range->min||range->base<0||!range->vertices||range->vertices>1024||
       !range->primitives||range->primitives>2048||!originalIndexedUP)return;
    IDirect3DVertexBuffer9* vertices=nullptr;
    IDirect3DIndexBuffer9* indices=nullptr;
    UINT offset=0,stride=0;
    if(FAILED(device->GetStreamSource(0,&vertices,&offset,&stride))||!vertices)return;
    if(SUCCEEDED(device->GetIndices(&indices))&&indices){
        const std::uint64_t start=offset+std::uint64_t(range->base)*stride;
        if(stride>=12&&stride<=256&&start<=UINT_MAX&&range->start<=UINT_MAX/2){
            thread_local std::array<MagazineCap,32> cache;
            thread_local unsigned next=0;
            auto entry=std::find_if(cache.begin(),cache.end(),[&](const MagazineCap& cap){
                return cap.device==device&&cap.vertices==vertices&&cap.indices==indices&&cap.vertexStart==start&&cap.indexStart==range->start*2u&&
                    cap.vertexCount==range->vertices&&cap.triangleCount==range->primitives&&cap.stride==stride;
            });
            if(entry==cache.end()){
                entry=cache.begin()+next++%cache.size();
                *entry={device,vertices,indices,UINT(start),range->start*2u,range->vertices,range->primitives,stride,{},{}};
                ReadMagazineCap(*entry);
            }
            if(!entry->caps.empty()){
                // Synthetic closures sit behind authored faces and cartridge
                // details at the same depth. Replay uses exactly the same bias.
                DWORD oldBias=0,oldAlphaTest=0;
                if(FAILED(device->GetRenderState(D3DRS_DEPTHBIAS,&oldBias))||
                   FAILED(device->GetRenderState(D3DRS_ALPHATESTENABLE,&oldAlphaTest))){
                    indices->Release();vertices->Release();return;
                }
                float bias=0;
                std::memcpy(&bias,&oldBias,sizeof(bias));
                bias+=.000002f;
                DWORD closureBias=0;
                std::memcpy(&closureBias,&bias,sizeof(closureBias));
                const bool applied=SUCCEEDED(device->SetRenderState(D3DRS_DEPTHBIAS,closureBias))&&
                    SUCCEEDED(device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE));
                const auto triangles=UINT(entry->caps.size()/3);
                const auto draw=applied?originalIndexedUP(device,D3DPT_TRIANGLELIST,0,entry->vertexCount,triangles,entry->caps.data(),
                    D3DFMT_INDEX16,entry->bytes.data(),entry->stride):E_FAIL;
                const auto stream=device->SetStreamSource(0,vertices,offset,stride);
                const auto index=device->SetIndices(indices);
                device->SetRenderState(D3DRS_DEPTHBIAS,oldBias);
                device->SetRenderState(D3DRS_ALPHATESTENABLE,oldAlphaTest);
                if(countColor&&SUCCEEDED(draw)&&SUCCEEDED(stream)&&SUCCEEDED(index))magazineCapTriangles+=triangles;
            }
        }
        indices->Release();
    }
    vertices->Release();
}

struct MagazineDepthDraw {
    GPUFrame::Object<IDirect3DSurface9> color,depth;
    GPUFrame::Object<IDirect3DStateBlock9> state;
    GPUFrame::Object<IDirect3DIndexBuffer9> savedIndices;
    GPUFrame::Object<IDirect3DVertexBuffer9> savedVertices;
    UINT savedStride=0;
    D3DVIEWPORT9 viewport{};
    IndexedRange range{};
    D3DPRIMITIVETYPE type{};
    MagazineDraw material=MagazineDraw::Other;
    bool SceneObject() const {return material==MagazineDraw::PackDepth||material==MagazineDraw::BodyDepth;}

    void Reset(){state.Reset();color.Reset();depth.Reset();savedIndices.Reset();savedVertices.Reset();savedStride=0;}
};
// Keep each draw until its depth is fully cleared or the eye finishes.
constexpr unsigned MaxForegroundDraws=32;
thread_local std::array<MagazineDepthDraw, MaxForegroundDraws> magazineDepthDraws;
thread_local unsigned magazineDepthCount=0;

void ClearMagazineDepthDraws(IDirect3DSurface9* depth=nullptr){
    for(auto& draw:magazineDepthDraws){
        if(draw.state.p&&(!depth||draw.depth.p==depth)){
            draw.Reset();
            --magazineDepthCount;
        }
    }
}

bool PreserveSceneIndices(IDirect3DDevice9* device,MagazineDepthDraw& draw){
    GPUFrame::Object<IDirect3DIndexBuffer9> bound;
    D3DINDEXBUFFER_DESC description{};
    if(FAILED(device->GetIndices(bound.Put()))||!bound.p||FAILED(bound->GetDesc(&description)))return false;
    if(!(description.Usage&D3DUSAGE_DYNAMIC))return true;
    const UINT stride=description.Format==D3DFMT_INDEX32?4u:2u;
    if(description.Format!=D3DFMT_INDEX32&&description.Format!=D3DFMT_INDEX16)return false;
    const auto capacity=description.Size/stride;
    if(draw.range.start>=capacity||!draw.range.primitives)return false;
    const auto available=capacity-draw.range.start;
    UINT count=0;
    if(draw.type==D3DPT_TRIANGLELIST&&draw.range.primitives<=available/3)count=draw.range.primitives*3;
    if(draw.type==D3DPT_TRIANGLESTRIP&&available>=2&&draw.range.primitives<=available-2)count=draw.range.primitives+2;
    if(!count)return false;
    const UINT bytes=count*stride;
    if(FAILED(device->CreateIndexBuffer(bytes,D3DUSAGE_WRITEONLY,description.Format,
       D3DPOOL_DEFAULT,draw.savedIndices.Put(),nullptr)))return false;
    void* destination=nullptr;
    if(FAILED(draw.savedIndices->Lock(0,bytes,&destination,0)))return false;
    bool copied=false;
    if(draw.material==MagazineDraw::PackDepth){
        const auto& native=PickupOutlineNative::packIndices;
        if(stride==4&&native.buffer==bound.p&&native.data&&draw.type==D3DPT_TRIANGLELIST&&
           draw.range.start>=native.start&&count<=native.count&&draw.range.start-native.start<=native.count-count){
            std::memcpy(destination,native.data+(draw.range.start-native.start),bytes);
            copied=true;
        }
    }else{
        // The skin vertices persist, but Glacier reuses the dynamic stock
        // index ring between world and hands. Keep the submitted range.
        void* source=nullptr;
        if(SUCCEEDED(bound->Lock(draw.range.start*stride,bytes,&source,D3DLOCK_READONLY))){
            std::memcpy(destination,source,bytes);
            copied=SUCCEEDED(bound->Unlock());
        }
    }
    draw.range.start=0;
    return SUCCEEDED(draw.savedIndices->Unlock())&&copied;
}
bool PreserveBodyVertices(IDirect3DDevice9* device,MagazineDepthDraw& draw){
    GPUFrame::Object<IDirect3DVertexBuffer9> stream;
    UINT offset=0,stride=0;D3DVERTEXBUFFER_DESC desc{};
    if(FAILED(device->GetStreamSource(0,stream.Put(),&offset,&stride))||!stream.p||
       FAILED(stream->GetDesc(&desc)))return false;
    if(!(desc.Usage&D3DUSAGE_DYNAMIC))return true;
    // The skinned body positions may occupy a transient ring. Copy the
    // submitted vertex range, retaining offsets for any other bound streams.
    const std::int64_t first=std::int64_t(draw.range.base)+draw.range.min;
    if(first<0||!stride||!draw.range.vertices)return false;
    const auto start=std::uint64_t(offset)+std::uint64_t(first)*stride;
    const auto bytes=std::uint64_t(draw.range.vertices)*stride;
    if(start+bytes>desc.Size||start+bytes>2u*1024u*1024u)return false;
    if(FAILED(device->CreateVertexBuffer(UINT(start+bytes),D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,draw.savedVertices.Put(),nullptr)))return false;
    void* source=nullptr;
    if(FAILED(stream->Lock(UINT(start),UINT(bytes),&source,D3DLOCK_READONLY)))return false;
    void* destination=nullptr;
    bool copied=SUCCEEDED(draw.savedVertices->Lock(UINT(start),UINT(bytes),&destination,0));
    if(copied){
        std::memcpy(destination,source,std::size_t(bytes));
        copied=SUCCEEDED(draw.savedVertices->Unlock());
    }
    draw.savedStride=stride;
    return SUCCEEDED(stream->Unlock())&&copied;
}

void RememberMagazineDepth(IDirect3DDevice9* device,D3DPRIMITIVETYPE type,const IndexedRange& range,MagazineDraw material){
    const auto slot=std::find_if(magazineDepthDraws.begin(),magazineDepthDraws.end(),
        [](const MagazineDepthDraw& draw){return !draw.state.p;});
    if(slot==magazineDepthDraws.end())return;
    auto& draw=*slot;
    if(FAILED(device->GetRenderTarget(0,draw.color.Put()))||
       FAILED(device->GetDepthStencilSurface(draw.depth.Put()))||
       FAILED(device->GetViewport(&draw.viewport))||
       FAILED(device->CreateStateBlock(D3DSBT_ALL,draw.state.Put()))){
        draw.Reset();
        return;
    }
    draw.type=type;
    draw.range=range;
    draw.material=material;
    if(draw.SceneObject()&&!PreserveSceneIndices(device,draw)){
        draw.Reset();
        return;
    }
    if(material==MagazineDraw::BodyDepth&&!PreserveBodyVertices(device,draw))draw.savedVertices.Reset();
    ++magazineDepthCount;
}

struct MagazineDepthReplay {
    struct Entry {const MagazineDepthDraw* draw;bool sceneCoverage;};
    std::array<Entry,MaxForegroundDraws> draws{};
    unsigned count=0,bodies=0;
    bool sceneCoverage=false;

    MagazineDepthReplay(IDirect3DDevice9* device,IDirect3DSurface9* depth){
        if(!depth)return;
        GPUFrame::Object<IDirect3DSurface9> color;
        D3DVIEWPORT9 viewport{};
        if(FAILED(device->GetRenderTarget(0,color.Put()))||FAILED(device->GetViewport(&viewport)))return;
        for(const auto& draw:magazineDepthDraws){
            if(draw.depth.p==depth&&draw.state.p&&draw.viewport.X==viewport.X&&draw.viewport.Y==viewport.Y&&
               draw.viewport.Width==viewport.Width&&draw.viewport.Height==viewport.Height){
                // Several scene color passes can read the same depth. Only
                // the pass that drew the mesh can restore its color coverage.
                const bool coverage=draw.SceneObject()&&draw.color.p==color.p;
                draws[count++]={&draw,coverage};
                sceneCoverage=sceneCoverage||coverage;
                bodies+=draw.material==MagazineDraw::BodyDepth;
            }
        }
    }

    bool Mark(IDirect3DDevice9* device) const {
        using AmmoForegroundDepth::State;
        // Re-rasterize the original mesh at equal depth. Only pixels whose
        // last depth writer agrees with a held mesh can mark the mask.
        for(unsigned i=0;i<count;++i){
            const auto& entry=draws[i];
            const auto& draw=*entry.draw;
            const DWORD bits=entry.sceneCoverage?6u:2u;
            const State mask[]{
                {D3DRS_ZENABLE,D3DZB_TRUE},{D3DRS_ZFUNC,D3DCMP_EQUAL},{D3DRS_ZWRITEENABLE,FALSE},
                {D3DRS_STENCILENABLE,TRUE},{D3DRS_STENCILFUNC,D3DCMP_ALWAYS},{D3DRS_STENCILREF,bits},
                {D3DRS_STENCILWRITEMASK,bits},{D3DRS_STENCILPASS,D3DSTENCILOP_REPLACE},
                {D3DRS_STENCILFAIL,D3DSTENCILOP_KEEP},{D3DRS_STENCILZFAIL,D3DSTENCILOP_KEEP},{D3DRS_TWOSIDEDSTENCILMODE,FALSE}};
            if(FAILED(draw.state->Apply())||(draw.savedIndices.p&&FAILED(device->SetIndices(draw.savedIndices.p))))return false;
            if(draw.savedVertices.p){
                GPUFrame::Object<IDirect3DVertexBuffer9> bound;
                UINT offset=0,stride=0;
                if(FAILED(device->GetStreamSource(0,bound.Put(),&offset,&stride))||stride!=draw.savedStride||
                   FAILED(device->SetStreamSource(0,draw.savedVertices.p,offset,stride)))return false;
            }
            if(!AmmoForegroundDepth::Set(device,mask)||!AmmoForegroundDepth::Set(device,AmmoForegroundDepth::NoColor))return false;
            const auto& r=draw.range;
            if(FAILED(originalIndexed(device,draw.type,r.base,r.min,r.vertices,r.start,r.primitives)))return false;
            if(!draw.SceneObject()&&draw.material!=MagazineDraw::CartridgeDepth)CloseMagazineDraw(device,draw.type,&r,false);
        }
        return true;
    }
};

void RecordDepthOrder(IDirect3DDevice9* device,const char* role,std::uintptr_t instance){
    static const auto location=[]{
        std::array<wchar_t,MAX_PATH> path{};
        if(GetEnvironmentVariableW(L"BLOODMONEY_MAGAZINE_DEPTH_LOG",path.data(),path.size())>=path.size())path[0]=0;
        return path;
    }();
    if(!location[0])return;
    thread_local unsigned rows=0;
    if(rows++>=5000)return;
    if(auto* file=_wfopen(location.data(),L"at")){
        IDirect3DSurface9 *target=nullptr,*depth=nullptr;
        device->GetRenderTarget(0,&target);device->GetDepthStencilSurface(&depth);
        D3DVIEWPORT9 viewport{};device->GetViewport(&viewport);
        std::fprintf(file,"%lu,%s,%lx,%p,%p,%.3f,%.3f",static_cast<unsigned long>(GetTickCount()),role,
            static_cast<unsigned long>(instance),target,depth,viewport.MinZ,viewport.MaxZ);
        const D3DRENDERSTATETYPE keys[]{D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_ZFUNC,D3DRS_ALPHABLENDENABLE,
            D3DRS_SRCBLEND,D3DRS_DESTBLEND,D3DRS_COLORWRITEENABLE,D3DRS_STENCILENABLE,D3DRS_DEPTHBIAS,D3DRS_SLOPESCALEDEPTHBIAS,D3DRS_ALPHATESTENABLE};
        for(auto key:keys){DWORD value=0;device->GetRenderState(key,&value);std::fprintf(file,",%lx",static_cast<unsigned long>(value));}
        std::fputc(10,file);std::fclose(file);
        if(depth)depth->Release();if(target)target->Release();
    }
}
struct ConstantMaterial{
    IDirect3DDevice9* device=nullptr;
    IDirect3DPixelShader9* shader=nullptr;
    ~ConstantMaterial(){if(shader)shader->Release();}
    IDirect3DPixelShader9* Prepare(IDirect3DDevice9* next,const DWORD rgba[4]){
        if(shader&&device!=next){shader->Release();shader=nullptr;}
        device=next;
        if(!shader){
            const DWORD code[]{0xffff0200,0x05000051,0xa00f0000,rgba[0],rgba[1],rgba[2],rgba[3],
                0x02000001,0x800f0800,0xa0e40000,0x0000ffff};
            device->CreatePixelShader(code,&shader);
        }
        return shader;
    }
};
unsigned MagazineDepthProbe(){
    static const auto file=[] {
        std::array<wchar_t,MAX_PATH> path{};
        if(GetEnvironmentVariableW(L"BLOODMONEY_MAGAZINE_PROBE_FILE",path.data(),path.size())>=path.size())path[0]=0;
        return path;
    }();
    if(file[0]){
        thread_local DWORD previous=0;
        thread_local unsigned mode=0;
        const auto now=GetTickCount();
        if(now-previous>=25){
            previous=now;
            if(auto* input=_wfopen(file.data(),L"rb")){
                const auto value=std::fgetc(input);
                if(value>='0'&&value<='7')mode=unsigned(value-'0');
                std::fclose(input);
            }
        }
        return mode;
    }
    static const unsigned probe=[] {
        wchar_t flag[3]{};
        return GetEnvironmentVariableW(L"BLOODMONEY_MAGAZINE_DEPTH_PROBE",flag,3)==1&&flag[0]>=L'1'&&flag[0]<=L'7'?
            unsigned(flag[0]-L'0'):0u;
    }();
    return probe;
}
template<class Draw> HRESULT PaintProbe(IDirect3DDevice9* device,bool magazine,Draw draw){
    const auto mode=MagazineDepthProbe();
    if(mode==0||mode==3||mode==4||mode==7)return draw();
    DWORD mask=0;
    if(FAILED(device->GetRenderState(D3DRS_COLORWRITEENABLE,&mask))||!(mask&7))return draw();
    constexpr DWORD cyan[]{0,0x3f800000,0x3f800000,0x3f800000};
    constexpr DWORD orange[]{0x3f800000,0x3e800000,0,0x3f800000};
    thread_local ConstantMaterial sleeves,prop;
    const auto replacement=magazine?prop.Prepare(device,orange):sleeves.Prepare(device,cyan);
    IDirect3DPixelShader9* original=nullptr;
    if(!replacement||FAILED(device->GetPixelShader(&original)))return draw();
    const bool applied=SUCCEEDED(device->SetPixelShader(replacement));
    const auto result=draw();
    const auto restored=applied?device->SetPixelShader(original):S_OK;
    if(original)original->Release();
    return FAILED(restored)?restored:result;
}
bool MagazineHasAlphaTarget(IDirect3DDevice9* device){
    IDirect3DSurface9* target=nullptr;
    if(FAILED(device->GetRenderTarget(0,&target))||!target)return false;
    D3DSURFACE_DESC desc{};
    const auto result=target->GetDesc(&desc);
    target->Release();
    return SUCCEEDED(result)&&(desc.Format==D3DFMT_A8R8G8B8||desc.Format==D3DFMT_A8B8G8R8||desc.Format==D3DFMT_A2R10G10B10);
}
bool NativeMaterialWritesOpaqueAlpha(const std::vector<DWORD>& code){
    if(code.size()<8||code.front()!=0xffff0200u||code.back()!=0x0000ffffu)return false;
    std::array<std::array<DWORD,4>,32> literals{};
    std::size_t last=0,previous=0;
    for(std::size_t at=1;at+1<code.size();){
        const DWORD token=code[at];
        if((token&0xffffu)==0xfffeu){
            const auto count=(token>>16)&0x7fffu;
            if(count>=code.size()-at-1)return false;
            at+=count+1;
            continue;
        }
        const auto words=(token>>24)&15u;
        if(!words||words>=code.size()-at-1)return false;
        if(token==0x05000051u&&(code[at+1]&0xffffffe0u)==0xa00f0000u)
            std::copy_n(code.begin()+at+2,4,literals[code[at+1]&31u].begin());
        previous=last;
        last=at;
        at+=words+1;
    }
    // Verified native ps_2_0 materials end in MOV rN.a, cK.x/y/z/w
    // followed by MOV oC0, rN. Use only a literal DEF of 1 in that component.
    if(!previous||last+4!=code.size()||previous+3!=last||code[last]!=0x02000001u||
       code[last+1]!=0x800f0800u||(code[last+2]&0xfffff800u)!=0x80e40000u||
       code[previous]!=0x02000001u||code[previous+1]!=(0x80080000u|(code[last+2]&0x7ffu)))return false;
    const auto alpha=code[previous+2],constant=alpha&0x7ffu;
    const auto swizzle=(alpha>>16)&0xffu,component=swizzle&3u;
    return (alpha&0xff00f800u)==0xa0000000u&&constant<literals.size()&&swizzle==component*0x55u&&
        literals[constant][component]==0x3f800000u;
}
struct MagazineAlphaProgram {
    IDirect3DPixelShader9* shader=nullptr;
    bool opaque=false;
    ~MagazineAlphaProgram(){if(shader)shader->Release();}
    bool Check(IDirect3DDevice9* device){
        IDirect3DPixelShader9* current=nullptr;
        if(FAILED(device->GetPixelShader(&current))||!current)return false;
        if(current==shader){current->Release();return opaque;}
        if(shader)shader->Release();
        shader=current;
        opaque=false;
        UINT bytes=0;
        if(FAILED(shader->GetFunction(nullptr,&bytes))||!bytes||bytes>16384||bytes%4)return false;
        std::vector<DWORD> code(bytes/4);
        return opaque=SUCCEEDED(shader->GetFunction(code.data(),&bytes))&&bytes==code.size()*4&&NativeMaterialWritesOpaqueAlpha(code);
    }
};
template<class Draw> void SealMagazineAlpha(IDirect3DDevice9* device,DWORD mask,Draw draw){
    constexpr DWORD white[]{0x3f800000,0x3f800000,0x3f800000,0x3f800000};
    thread_local ConstantMaterial opaque;
    const auto alpha=opaque.Prepare(device,white);
    DWORD comparison=0,write=0,alphaTest=0;
    if(!alpha||FAILED(device->GetRenderState(D3DRS_ZFUNC,&comparison))||
       FAILED(device->GetRenderState(D3DRS_ZWRITEENABLE,&write))||
       FAILED(device->GetRenderState(D3DRS_ALPHATESTENABLE,&alphaTest)))return;
    IDirect3DPixelShader9* original=nullptr;
    if(FAILED(device->GetPixelShader(&original)))return;
    // A constant-alpha shader has no material cutout. Seal only the depth
    // already written by the native color pass and the closures.
    if(SUCCEEDED(device->SetPixelShader(alpha))&&
       SUCCEEDED(device->SetRenderState(D3DRS_ZFUNC,D3DCMP_EQUAL))&&
       SUCCEEDED(device->SetRenderState(D3DRS_ZWRITEENABLE,FALSE))&&
       SUCCEEDED(device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE))&&
       SUCCEEDED(device->SetRenderState(D3DRS_COLORWRITEENABLE,D3DCOLORWRITEENABLE_ALPHA))){
        if(SUCCEEDED(draw()))++magazineAlphaDraws;
    }
    device->SetRenderState(D3DRS_COLORWRITEENABLE,mask);
    device->SetRenderState(D3DRS_ZFUNC,comparison);
    device->SetRenderState(D3DRS_ZWRITEENABLE,write);
    device->SetRenderState(D3DRS_ALPHATESTENABLE,alphaTest);
    device->SetPixelShader(original);
    if(original)original->Release();
}
bool ApplyPackPose(IDirect3DDevice9* device,float (&original)[7][4]){
    const auto& pose=PickupOutlineNative::packIndices.pose;
    if(!pose.changed)return false;
    thread_local ShaderCache packShader{WorldObjectShader};
    // Native world-object shader: clip rows c0..c3 and eye position c6.
    // Only apply it to the isolated batch that supplies its world vertices.
    if(!packShader.Check(device)||
       FAILED(device->GetVertexShaderConstantF(0,original[0],7)))return false;
    float corrected[7][4];
    std::memcpy(corrected,original,sizeof(corrected));
    pose.Apply(corrected);
    if(SUCCEEDED(device->SetVertexShaderConstantF(0,corrected[0],7)))return true;
    device->SetVertexShaderConstantF(0,original[0],7);
    return false;
}
struct CartridgeColor {
    // Multiply the native textured RGB once. Alpha stays at its native value
    // and the destination is ignored, so normal depth and opacity still apply.
    static constexpr AmmoForegroundDepth::State settings[]{
        {D3DRS_ALPHABLENDENABLE,TRUE},{D3DRS_SRCBLEND,D3DBLEND_BLENDFACTOR},
        {D3DRS_DESTBLEND,D3DBLEND_ZERO},{D3DRS_BLENDOP,D3DBLENDOP_ADD},
        {D3DRS_BLENDFACTOR,0xFFB5B5B5},{D3DRS_SEPARATEALPHABLENDENABLE,FALSE}};
    IDirect3DDevice9* device=nullptr;
    DWORD saved[std::size(settings)]{};
    explicit CartridgeColor(IDirect3DDevice9* candidate){
        if(!candidate)return;
        for(unsigned i=0;i<std::size(settings);++i)
            if(FAILED(candidate->GetRenderState(settings[i].key,&saved[i])))return;
        device=candidate;
        for(unsigned i=0;i<std::size(settings);++i)
            if(settings[i].value!=saved[i]&&FAILED(device->SetRenderState(settings[i].key,settings[i].value))){
                Restore();break;
            }
    }
    ~CartridgeColor(){Restore();}
    void Restore(){
        if(!device)return;
        for(unsigned i=0;i<std::size(settings);++i)if(settings[i].value!=saved[i])
            device->SetRenderState(settings[i].key,saved[i]);
        device=nullptr;
    }
};
template<class Forward> HRESULT DrawGeometry(IDirect3DDevice9* device,D3DPRIMITIVETYPE type,Forward forward,
    const IndexedRange* range=nullptr){
    const auto instance=PickupOutlineNative::drawInstance;
    const bool native=device==sourceDevice.load()&&drawDepth==1;
    if(native&&instance){
        const auto hide=hideGeometryReader.load();
        if(hide&&hide(instance))return S_OK;
    }
    const auto read=native?magazineReader.load():nullptr;
    const auto material=read&&instance?read(instance):MagazineDraw::Other;
    if(material==MagazineDraw::Other){
        const auto occludes=read?magazineOccluder.load():nullptr;
        if(occludes&&occludes(instance)){
            RecordDepthOrder(device,"player",instance);
            const auto probe=MagazineDepthProbe();
            if(probe==3)return S_OK;
            if(probe==6||probe==7){
                DWORD color=0;
                if(SUCCEEDED(device->GetRenderState(D3DRS_COLORWRITEENABLE,&color))&&!(color&7))return S_OK;
            }
            return PaintProbe(device,false,[&]{return PickupOutline::Render(device,type,forward);});
        }
        return PickupOutline::Render(device,type,forward);
    }
    const bool pack=material==MagazineDraw::PackDepth, body=material==MagazineDraw::BodyDepth;
    const bool sceneObject=pack||body;
    const bool cartridge=material==MagazineDraw::CartridgeDepth;
    const auto probe=MagazineDepthProbe();
    if(!sceneObject&&(probe==4||probe==5))return S_OK;
    // Retain the native shader, textures and vertex buffers. Only the
    // standalone magazine is double-sided and writes normal scene depth.
    struct Setting {D3DRENDERSTATETYPE key;DWORD value;};
    Setting settings[]{
        {D3DRS_CULLMODE,D3DCULL_NONE},{D3DRS_ZENABLE,D3DZB_TRUE},{D3DRS_ZWRITEENABLE,TRUE},
        {D3DRS_ZFUNC,D3DCMP_LESSEQUAL},{D3DRS_ALPHABLENDENABLE,FALSE}};
    DWORD old[std::size(settings)]{};
    for(unsigned i=0;i<std::size(settings);++i)
        if(FAILED(device->GetRenderState(settings[i].key,&old[i])))return forward();
    DWORD mask=0,source=0,destination=0;
    if(FAILED(device->GetRenderState(D3DRS_COLORWRITEENABLE,&mask))||
       FAILED(device->GetRenderState(D3DRS_SRCBLEND,&source))||
       FAILED(device->GetRenderState(D3DRS_DESTBLEND,&destination)))return forward();
    TraceMagazineMaterial(device,mask,old[4],source,destination,range,type);
    RecordDepthOrder(device,body?"body":pack?"pack":"magazine",instance);
    const bool color=(mask&7)!=0;
    if(sceneObject){
        // Retain native winding and alpha-tested cutouts. Remove ordinary
        // coverage blending from colour draws and leave auxiliary passes alone.
        if(!color)return forward();
        settings[0].value=old[0];
    }
    if(color&&old[4]&&((source!=D3DBLEND_SRCALPHA&&source!=D3DBLEND_ONE)||destination!=D3DBLEND_INVSRCALPHA))return forward();
    bool applied=true;
    for(unsigned i=0;i<std::size(settings);++i)if(old[i]!=settings[i].value)
        applied=SUCCEEDED(device->SetRenderState(settings[i].key,settings[i].value))&&applied;
    if(!applied){
        for(unsigned i=0;i<std::size(settings);++i)if(old[i]!=settings[i].value)
            device->SetRenderState(settings[i].key,old[i]);
        return forward();
    }
    DWORD depthFunction=D3DCMP_LESSEQUAL;
    const bool unrestricted=!sceneObject&&probe==2&&color;
    if(unrestricted)device->SetRenderState(D3DRS_ZFUNC,D3DCMP_ALWAYS);
    const bool hasCoverage=!sceneObject&&color&&MagazineHasAlphaTarget(device);
    thread_local MagazineAlphaProgram alphaProgram;
    const bool samePass=hasCoverage&&alphaProgram.Check(device)&&
        SUCCEEDED(device->SetRenderState(D3DRS_COLORWRITEENABLE,mask|D3DCOLORWRITEENABLE_ALPHA));
    const auto draw=[&]{
        const auto result=forward();
        if(!sceneObject&&!cartridge&&SUCCEEDED(result))CloseMagazineDraw(device,type,range);
        return result;
    };
    float originalPackConstants[7][4]{};
    const bool packMoved=pack&&ApplyPackPose(device,originalPackConstants);
    const auto result=[&]{
        const CartridgeColor tone(cartridge&&color&&!probe?device:nullptr);
        return PaintProbe(device,true,draw);
    }();
    // Use the original shader's verified opaque output in the same fragments
    // as its texture. A material with other alpha still needs an opaque fill,
    // even when the game already enabled writes to the alpha channel.
    if(hasCoverage&&SUCCEEDED(result)){
        if(samePass)++magazineAlphaDraws;
        else SealMagazineAlpha(device,mask,draw);
    }
    if(unrestricted)device->SetRenderState(D3DRS_ZFUNC,depthFunction);
    if((sceneObject||cartridge||material==MagazineDraw::ExactDepth)&&color&&range&&!unrestricted&&ammoDepthReader.load()&&SUCCEEDED(result))
        RememberMagazineDepth(device,type,*range,material);
    bool restored=!samePass||SUCCEEDED(device->SetRenderState(D3DRS_COLORWRITEENABLE,mask));
    if(packMoved)restored=SUCCEEDED(device->SetVertexShaderConstantF(0,originalPackConstants[0],7))&&restored;
    for(unsigned i=0;i<std::size(settings);++i)if(old[i]!=settings[i].value)
        restored=SUCCEEDED(device->SetRenderState(settings[i].key,old[i]))&&restored;
    if(SUCCEEDED(result)&&restored){if(body)++bodyDepthDraws;else ++opaqueMagazineDraws;}
    return restored?result:E_FAIL;
}
HRESULT STDMETHODCALLTYPE PrimitiveHook(IDirect3DDevice9* d,D3DPRIMITIVETYPE type,UINT start,UINT count) {
    WorldSpriteGPU::Scope sprite(d==sourceDevice.load()?d:nullptr);
    ProjectionScope scope(d);return sprite.Finish(scope.Finish(scope.suppress?S_OK:sprite.ready&&scope.ready?DrawGeometry(d,type,[&]{return originalPrimitive(d,type,start,count);}):D3DERR_INVALIDCALL));
}
HRESULT STDMETHODCALLTYPE IndexedHook(IDirect3DDevice9* d,D3DPRIMITIVETYPE type,INT base,UINT min,UINT n,UINT start,UINT count) {
    const bool gameDevice=d==sourceDevice.load();
    WorldSpriteGPU::Scope sprite(gameDevice?d:nullptr);
    ProjectionScope scope(d);
    const auto draw=[&] {
        const auto instance=PickupOutlineNative::drawInstance;
        const auto read=gameDevice&&drawDepth==1&&instance?clothingReader.load():nullptr;
        const auto forward=[&]{return originalIndexed(d,type,base,min,n,start,count);};
        if(!read)return forward();
        ClothingView view{};
        if(!read(instance,view))return forward();
        FirstPersonClothingPose::Scope clothing(d,view);
        const auto result=forward();
        if(!clothing.Sleeve()&&!clothing.Collar())return result;
        const auto restore=clothing.Restore();
        if(FAILED(restore))return restore;
        if(clothing.Sleeve())++sleeveAdjusted;
        if(clothing.Collar())++collarAdjusted;
        return result;
    };
    const IndexedRange range{base,min,n,start,count};
    return sprite.Finish(scope.Finish(scope.suppress?S_OK:sprite.ready&&scope.ready?DrawGeometry(d,type,draw,&range):D3DERR_INVALIDCALL));
}
HRESULT STDMETHODCALLTYPE UPHook(IDirect3DDevice9* d,D3DPRIMITIVETYPE type,UINT count,const void* vertices,UINT stride) {
    WorldSpriteGPU::Scope sprite(d==sourceDevice.load()?d:nullptr);
    ProjectionScope scope(d);return sprite.Finish(scope.Finish(scope.suppress?S_OK:sprite.ready&&scope.ready?DrawGeometry(d,type,[&]{return originalUP(d,type,count,vertices,stride);}):D3DERR_INVALIDCALL));
}
HRESULT STDMETHODCALLTYPE IndexedUPHook(IDirect3DDevice9* d,D3DPRIMITIVETYPE type,UINT min,UINT n,UINT count,const void* indices,D3DFORMAT format,const void* vertices,UINT stride) {
    WorldSpriteGPU::Scope sprite(d==sourceDevice.load()?d:nullptr);
    ProjectionScope scope(d);return sprite.Finish(scope.Finish(scope.suppress?S_OK:sprite.ready&&scope.ready?DrawGeometry(d,type,[&]{return originalIndexedUP(d,type,min,n,count,indices,format,vertices,stride);}):D3DERR_INVALIDCALL));
}
HRESULT STDMETHODCALLTYPE ClearHook(IDirect3DDevice9* device,DWORD count,const D3DRECT* rects,DWORD flags,D3DCOLOR color,float depth,DWORD stencil) {
    const bool game=device==sourceDevice.load();
    GPUFrame::Object<IDirect3DSurface9> clearedDepth;
    if(game&&magazineDepthCount&&(flags&D3DCLEAR_ZBUFFER))
        device->GetDepthStencilSurface(clearedDepth.Put());
    const auto read=ammoDepthReader.load();
    if(read&&game&&!count&&!rects&&depth==1.f&&stencil==0&&
       flags==(D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL)){
        AmmoForegroundDepth::View view{};
        if(read(view)){
            const MagazineDepthReplay replay(device,clearedDepth.p);
            const bool hasExactDepth=(view.heldAmmo||view.draggedBody)&&replay.count;
            if(view.keepWorldDepth&&!(hasExactDepth&&replay.sceneCoverage)){
                // The VR limbs and NPC silhouettes use world space. Reuse
                // the scene depth already on this surface, no replay needed.
                const auto stencilClear=originalClear(device,0,nullptr,D3DCLEAR_STENCIL,color,depth,stencil);
                if(SUCCEEDED(stencilClear)){++worldForegroundDepthClears;return stencilClear;}
            }
            if(AmmoForegroundDepth::ClearAroundAmmo(device,originalClear,originalIndexedUP,view,color,hasExactDepth,
               replay.sceneCoverage,[&]{return replay.Mark(device);})){
                ++ammoDepthClears;
                if(view.keepWorldDepth)++worldForegroundDepthClears;
                if(hasExactDepth){magazineDepthReplays+=replay.count-replay.bodies;bodyDepthReplays+=replay.bodies;}
                // A later foreground pass can clear the same depth again.
                // The equal-depth test still identifies the visible fragments.
                return D3D_OK;
            }
        }
    }
    const auto result=originalClear(device,count,rects,flags,color,depth,stencil);
    if(clearedDepth.p&&SUCCEEDED(result))ClearMagazineDepthDraws(clearedDepth.p);
    return result;
}
}
bool Install(IDirect3DDevice9* device,ReadView read,ReadClothingView clothing,ReadMagazineDraw magazine,ReadMagazineOccluder occluder,ReadAmmoDepth ammoDepth,HideGeometry hideGeometry) {
    if(!device||!read)return false;
    if(sourceDevice.load())return sourceDevice.load()==device&&viewReader.load()==read&&clothingReader.load()==clothing&&magazineReader.load()==magazine&&magazineOccluder.load()==occluder&&ammoDepthReader.load()==ammoDepth&&hideGeometryReader.load()==hideGeometry;
    auto** table=*reinterpret_cast<void***>(device);
    void* targets[]{table[81],table[82],table[83],table[84],table[43]};
    void* detours[]{reinterpret_cast<void*>(&PrimitiveHook),reinterpret_cast<void*>(&IndexedHook),
        reinterpret_cast<void*>(&UPHook),reinterpret_cast<void*>(&IndexedUPHook),reinterpret_cast<void*>(&ClearHook)};
    void** originals[]{reinterpret_cast<void**>(&originalPrimitive),reinterpret_cast<void**>(&originalIndexed),
        reinterpret_cast<void**>(&originalUP),reinterpret_cast<void**>(&originalIndexedUP),reinterpret_cast<void**>(&originalClear)};
    const auto hooks=ammoDepth?std::size(targets):std::size(targets)-1;
    unsigned created=0;bool okay=true;
    for(;created<hooks;++created)if(MH_CreateHook(targets[created],detours[created],originals[created])!=MH_OK){okay=false;break;}
    if(okay){
        device->AddRef();viewReader=read;clothingReader=clothing;magazineReader=magazine;magazineOccluder=occluder;ammoDepthReader=ammoDepth;hideGeometryReader=hideGeometry;sourceDevice=device;
        for(unsigned i=0;i<hooks;++i)if(MH_EnableHook(targets[i])!=MH_OK){okay=false;break;}
    }
    if(!okay){
        for(unsigned i=0;i<created;++i){MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}
        if(auto* retained=sourceDevice.exchange(nullptr))retained->Release();
        viewReader=nullptr;clothingReader=nullptr;magazineReader=nullptr;magazineOccluder=nullptr;ammoDepthReader=nullptr;hideGeometryReader=nullptr;
    }
    return okay;
}
Stats Snapshot(){
    return {seen.load(),corrected.load(),unsupported.load(),failed.load(),restored.load(),projectionRejected.load(),
        suppressed.load(),sleeveAdjusted.load(),collarAdjusted.load(),opaqueMagazineDraws.load(),magazineCapTriangles.load(),
        magazineAlphaDraws.load(),ammoDepthClears.load(),magazineDepthReplays.load(),bodyDepthDraws.load(),bodyDepthReplays.load(),
        worldForegroundDepthClears.load()};
}
void EndEye(){
    ClearMagazineDepthDraws();
    PickupOutlineNative::FlushScopes();
}
}
