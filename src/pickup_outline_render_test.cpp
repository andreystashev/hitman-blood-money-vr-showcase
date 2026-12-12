#include "pickup_outline.hpp"
#include "native_ui_draw.hpp"
#include "ammo_foreground_depth.hpp"
#include "MinHook.h"
#include <d3dcompiler.h>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace {
void Check(bool value,const char* message){if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
bool active=true;
struct Scene {
    bool frozen=false,stereo=false,debug=false,rootUsed=false,projectionUsed=false;
    float renderBasis[9]{},renderPosition[3]{},fov[4]{};
} scene;
void PrepareCamera(){
    scene={};scene.frozen=scene.stereo=scene.rootUsed=scene.projectionUsed=true;
    const float basis[9]{0,0,1,0,1,0,1,0,0};
    std::memcpy(scene.renderBasis,basis,sizeof(basis));for(auto& tangent:scene.fov)tangent=1;
}
bool region=false;
bool ReadView(PickupOutline::View& view){return PickupOutline::CopySceneView(scene,view);}
bool ReadFrame(PickupOutlineBridge::Frame& frame){
    frame.tick=GetTickCount();frame.enabled=active;frame.items[0].ref=47;frame.items[0].object=0x123400;
    const float basis[9]{0,0,1,0,1,0,1,0,0};
    std::memcpy(frame.items[0].basis,basis,sizeof(basis));frame.items[0].position[2]=5;
    if(region){frame.items[0].region[0]=-1;frame.items[0].region[2]=5;frame.items[0].radius=.4f;}
    return true;
}
bool ReadUI(NativeUIDraw::View&){return false;}
bool trackedHandsPass=false;
bool useMagazineBounds=false;
bool useScenePack=false;
bool useDraggedBody=false;
bool useCartridge=false;
bool useWorldDepth=false;
bool opticView=false;
bool HideOpticGun(std::uintptr_t instance){return opticView&&instance==0x456784;}
NativeUIDraw::MagazineDraw ReadMagazine(std::uintptr_t instance) {
    using NativeUIDraw::MagazineDraw;
    if(instance!=0x456781)return MagazineDraw::Other;
    if(useDraggedBody)return MagazineDraw::BodyDepth;
    if(useCartridge)return MagazineDraw::CartridgeDepth;
    if(useScenePack)return MagazineDraw::PackDepth;
    return useMagazineBounds?MagazineDraw::Opaque:MagazineDraw::ExactDepth;
}
bool ReadAmmoDepth(AmmoForegroundDepth::View& view){
    if(!trackedHandsPass)return false;
    view.draggedBody=useDraggedBody;
    view.keepWorldDepth=useWorldDepth;
    if(useWorldDepth){view.heldAmmo=useScenePack;return true;}
    view.heldAmmo=!useMagazineBounds&&!view.draggedBody;
    if(view.heldAmmo||view.draggedBody)return true;
    const float basis[]{0,0,1,0,1,0,1,0,0}, projection[]{.1f,0,0,0,0,.1f,0,0,0,0,.1f,0,0,0,0,1};
    std::memcpy(view.basis,basis,sizeof(basis));
    std::memcpy(view.projection,projection,sizeof(projection));
    const AmmoForegroundDepth::Bounds bounds{{0,0,5.1f},{0,0,1,0,1,0,1,0,0},{4.3f,3.6f,1.2f}};
    view.ammo[0]=bounds;view.count=1;
    return true;
}
ID3DBlob* Compile(const char* text,const char* target){
    ID3DBlob *code=nullptr,*error=nullptr;const auto result=D3DCompile(text,std::strlen(text),nullptr,nullptr,nullptr,"main",target,0,0,&code,&error);
    if(FAILED(result)&&error)std::fprintf(stderr,"%s\n",static_cast<const char*>(error->GetBufferPointer()));
    if(error)error->Release();Check(SUCCEEDED(result),"compile fixture shader");return code;
}
}
int main(){
    {
        const PickupOutlineNative::PackPose pose{
            {0,0,1,0,1,0,1,0,0,10000,20,30},
            {1,0,0,0,1,0,0,0,-1,10008,30,33},true};
        float registers[7][4]{{1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,1},
            {.2f,.3f,.4f,1},{.5f,.6f,.7f,1},{10013,34,37,1}};
        pose.Apply(registers);
        constexpr float vertex[]{10001,22,33,1},expected[]{10011,32,32,1};
        for(unsigned row=0;row<4;++row){
            float projected=0;
            for(unsigned axis=0;axis<4;++axis)projected+=registers[row][axis]*vertex[axis];
            Check(projected==expected[row],"project a queued world vertex at the final box pose");
        }
        Check(registers[6][0]==9996&&registers[6][1]==24&&registers[6][2]==35&&registers[6][3]==1,
            "use the current eye in the queued vertex space");
        Check(registers[4][0]==.2f&&registers[5][0]==.5f,"preserve the native light constants");
    }
    const auto window=CreateWindowExW(0,L"STATIC",L"outline acceptance",WS_POPUP,0,0,128,128,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(window!=nullptr,"create hidden D3D fixture window");
    auto* api=Direct3DCreate9(D3D_SDK_VERSION);Check(api!=nullptr,"D3D9 available");
    D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;pp.hDeviceWindow=window;
    pp.BackBufferWidth=pp.BackBufferHeight=128;pp.BackBufferFormat=D3DFMT_X8R8G8B8;pp.EnableAutoDepthStencil=TRUE;pp.AutoDepthStencilFormat=D3DFMT_D24S8;
    IDirect3DDevice9* device=nullptr;
    Check(SUCCEEDED(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&device)),"create actual native D3D9 device");
    const char* vertex="float4 rows[4]:register(c0);float4 main(float4 p:POSITION):POSITION{return float4(dot(p,rows[0]),dot(p,rows[1]),dot(p,rows[2]),dot(p,rows[3]));}";
    const char* pixel="float4 color:register(c0);float4 main():COLOR0{return color;}";
    auto* vsCode=Compile(vertex,"vs_2_0");auto* psCode=Compile(pixel,"ps_2_0");
    IDirect3DVertexShader9* vs=nullptr;IDirect3DPixelShader9* ps=nullptr;
    Check(SUCCEEDED(device->CreateVertexShader(static_cast<DWORD*>(vsCode->GetBufferPointer()),&vs)),"create native vertex shader");
    Check(SUCCEEDED(device->CreatePixelShader(static_cast<DWORD*>(psCode->GetBufferPointer()),&ps)),"create fixture material");vsCode->Release();psCode->Release();
    const D3DVERTEXELEMENT9 declaration[]{{0,0,D3DDECLTYPE_FLOAT3,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,0},D3DDECL_END()};
    IDirect3DVertexDeclaration9* decl=nullptr;Check(SUCCEEDED(device->CreateVertexDeclaration(declaration,&decl)),"vertex declaration");
    device->SetVertexDeclaration(decl);device->SetVertexShader(vs);device->SetPixelShader(ps);
    const float color[4]{.2f,.12f,.08f,1};device->SetPixelShaderConstantF(0,color,1);
    device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);device->SetRenderState(D3DRS_ZENABLE,TRUE);
    device->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);device->SetRenderState(D3DRS_COLORWRITEENABLE,15);
    PrepareCamera(); // This callback finishes before the first hooked GPU draw.
    PickupOutlineBridge::Frame frame{};PickupOutline::View view{};ReadFrame(frame);ReadView(view);float rows[16]{};
    PickupOutlineMath::Expected(frame.items[0].basis,frame.items[0].position,view.basis,view.position,view.fov,rows);rows[10]=1;rows[11]=4;
    device->SetVertexShaderConstantF(0,rows,4);PickupOutline::reader=ReadFrame;PickupOutline::viewReader=ReadView;
    Check(MH_Initialize()==MH_OK&&NativeUIDraw::Install(device,ReadUI,nullptr,ReadMagazine,nullptr,ReadAmmoDepth,HideOpticGun),
        "install actual shared native draw hooks");
    const float vertices[][3]{{-1,-1,0},{1,-1,0},{-1,1,0},{1,1,0}};
    const auto readPixels=[&]{
        IDirect3DSurface9 *target=nullptr,*copy=nullptr;device->GetRenderTarget(0,&target);
        D3DSURFACE_DESC info{};target->GetDesc(&info);
        Check(SUCCEEDED(device->CreateOffscreenPlainSurface(128,128,info.Format,D3DPOOL_SYSTEMMEM,&copy,nullptr)),"readback surface");
        Check(SUCCEEDED(device->GetRenderTargetData(target,copy)),"GPU readback");D3DLOCKED_RECT locked{};copy->LockRect(&locked,nullptr,D3DLOCK_READONLY);
        std::vector<DWORD> pixels(128*128);for(int y=0;y<128;++y)std::memcpy(pixels.data()+128*y,static_cast<const char*>(locked.pBits)+locked.Pitch*y,128*4);
        copy->UnlockRect();copy->Release();target->Release();return pixels;
    };
    auto render=[&](float depth,bool maskOnly=false){
        device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,depth,0);device->BeginScene();
        if(maskOnly){PickupOutlineBridge::Frame selected{};ReadFrame(selected);++PickupOutline::depth;
            Check(PickupOutlineMask::Render(device,PickupOutline::shader.pixel,selected,[&]{return device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,vertices,sizeof(vertices[0]));}),"mask-only edge composite");--PickupOutline::depth;
        }else Check(SUCCEEDED(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,vertices,sizeof(vertices[0]))),"outline and untouched native mesh through production draw hook");device->EndScene();
        return readPixels();
    };
    active=false;const auto normal=render(1);Check(!PickupOutline::drawn.load()&&PickupOutline::seen.load(),"disabled outline reaches hook without replay draws");
    active=true;
    Check(render(1)==normal,"room geometry with an identical WVP but no native item identity has no outline");
    opticView=true;
    {
        PickupOutlineNative::Scope rifle(0,0x456784);
        for(const auto pixel:render(1))Check(!(pixel&0xffffff),"the held rifle is hidden in its own magnified view");
        opticView=false;
        Check(render(1)==normal,"ordinary rendering shows the same rifle again");
    }
    opticView=true;
    Check(render(1)==normal,"the optical pass still draws unrelated geometry");
    opticView=false;
    PickupOutlineNative::Scope selectedObject(0x123400);
    const auto outlined=render(1);
    unsigned halo=0;for(unsigned i=0;i<normal.size();++i){if(!(normal[i]&0xffffff)&&(outlined[i]&0xffffff))++halo;
        if(normal[i]&0xffffff)Check(normal[i]==outlined[i],"interior retains original native material without tint");}
    Check(halo>10&&halo<400,"thin model contour appears on the first draw around the selected silhouette");
    PickupOutlineBridge::Frame picked{};ReadFrame(picked);
    active=false;
    {
        PickupOutlineNative::Scope stable(0x123400,0,&picked);
        Check(render(1)==outlined,"the draw uses the matched selection if newer tracking changes the preview");
    }
    active=true;
    region=true;const auto regional=render(1);unsigned localHalo=0;
    for(unsigned i=0;i<normal.size();++i){if(!(normal[i]&0xffffff)&&(regional[i]&0xffffff))++localHalo;
        if(normal[i]&0xffffff)Check(normal[i]==regional[i],"reload region leaves the original weapon material untouched");}
    Check(localHalo>0&&localHalo<halo/2,"reload hint outlines only the interaction region on the real mesh");
    DWORD scissor=1;device->GetRenderState(D3DRS_SCISSORTESTENABLE,&scissor);Check(!scissor,"reload region restores native scissor state");region=false;
    scene={};const auto loading=render(1);Check(loading==normal,"next frame without a gameplay camera never reuses the previous eye view");
    PrepareCamera();scene.projectionUsed=false;const auto incomplete=render(1);
    Check(incomplete==normal,"incomplete camera setup cannot outline unrelated passes");PrepareCamera();
    const auto blocked=render(.2f);for(const auto p:blocked)Check(!(p&0xffffff),"depth rejects outline behind a foreground wall");
    float restored[16]{},restoredColor[4]{};DWORD blend=1,write=0;IDirect3DPixelShader9* restoredPS=nullptr;
    device->GetVertexShaderConstantF(0,restored,4);device->GetPixelShaderConstantF(0,restoredColor,1);
    device->GetRenderState(D3DRS_ALPHABLENDENABLE,&blend);device->GetRenderState(D3DRS_ZWRITEENABLE,&write);device->GetPixelShader(&restoredPS);
    Check(!std::memcmp(rows,restored,sizeof(rows))&&!std::memcmp(color,restoredColor,sizeof(color))&&!blend&&write&&restoredPS==ps,"all native shader constants and render states restored");restoredPS->Release();
    const auto matched=PickupOutline::matched.load();rows[3]+=2;device->SetVertexShaderConstantF(0,rows,4);{PickupOutlineNative::Scope room(0);render(1);}
    Check(PickupOutline::matched.load()==matched,"unrelated model draws never receive an outline");
    rows[3]-=2;device->SetVertexShaderConstantF(0,rows,4);device->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);render(1);
    Check(PickupOutline::matched.load()==matched,"transparent attachments are not filled with the contour material");
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);
    // Weapon materials may put their WVP at c8 and scale homogeneous clip
    // coordinates. Neither c0 matching nor modifying c0 can outline this mesh.
    const char* nativeVertex="float4 rows[4]:register(c8);float4 main(float4 p:POSITION):POSITION{return float4(dot(p,rows[0]),dot(p,rows[1]),dot(p,rows[2]),dot(p,rows[3]));}";
    auto* nativeCode=Compile(nativeVertex,"vs_3_0");IDirect3DVertexShader9* nativeVS=nullptr;
    Check(SUCCEEDED(device->CreateVertexShader(static_cast<DWORD*>(nativeCode->GetBufferPointer()),&nativeVS)),"native material with different matrix register layout");nativeCode->Release();
    float packed[16]{};for(unsigned i=0;i<16;++i)packed[i]=rows[i]*.01f;
    device->SetVertexShader(nativeVS);device->SetVertexShaderConstantF(8,packed,4);
    const float sentinel[4]{8,7,6,5};device->SetVertexShaderConstantF(255,sentinel,1);
    active=false;const auto nativeNormal=render(1);active=true;
    const auto beforeNative=PickupOutline::nativeMatched.load();
    {PickupOutlineNative::Scope other(0x987600);Check(render(1)==nativeNormal,"another instance of the same mesh is not highlighted");}
    {PickupOutlineNative::Scope selected(0x123400);const auto image=render(1);unsigned border=0;
        for(unsigned i=0;i<image.size();++i){if(!(nativeNormal[i]&0xffffff)&&(image[i]&0xffffff))++border;
            if(nativeNormal[i]&0xffffff)Check(image[i]==nativeNormal[i],"native weapon material restored after position-shader replay");}
        Check(border>10&&border<400,"native object identity outlines a packed weapon using a matrix outside c0");}
    Check(PickupOutline::nativeMatched.load()>beforeNative,"native geometry path bypasses the invalid matrix equality assumption");
    float savedOffset[4]{},savedPacked[16]{};IDirect3DVertexShader9* savedVS=nullptr;
    device->GetVertexShaderConstantF(255,savedOffset,1);device->GetVertexShaderConstantF(8,savedPacked,4);device->GetVertexShader(&savedVS);
    Check(!std::memcmp(sentinel,savedOffset,sizeof(sentinel))&&!std::memcmp(packed,savedPacked,sizeof(packed))&&savedVS==nativeVS,"original native vertex shader, WVP and spare constant restored");savedVS->Release();nativeVS->Release();
    const char* skin="float4 rows[8]:register(c8);float4 main(float4 p:POSITION):POSITION{int i=(int)p.w-1;return float4(dot(p,rows[i]),dot(p,rows[i+1]),dot(p,rows[i+2]),dot(p,rows[i+3]));}";
    auto* skinCode=Compile(skin,"vs_3_0");IDirect3DVertexShader9* skinVS=nullptr;
    Check(SUCCEEDED(device->CreateVertexShader(static_cast<DWORD*>(skinCode->GetBufferPointer()),&skinVS)),"relative bone-array shader");skinCode->Release();
    device->SetVertexShader(skinVS);device->SetVertexShaderConstantF(8,packed,4);
    active=false;const auto skinNormal=render(1);active=true;
    {PickupOutlineNative::Scope selected(0x123400);const auto pixels=render(1);unsigned border=0;
        for(unsigned i=0;i<pixels.size();++i){if(!(skinNormal[i]&0xffffff)&&(pixels[i]&0xffffff))++border;
            if(skinNormal[i]&0xffffff)Check(pixels[i]==skinNormal[i],"single composite leaves native skinned material unchanged");}
        Check(border>10&&border<400,"selected skinned mesh receives an outer silhouette without changing bones");}
    const auto edgeOnly=render(1,true);unsigned edgePixels=0;
    for(unsigned i=0;i<edgeOnly.size();++i){if(skinNormal[i]&0xffffff)Check(!(edgeOnly[i]&0xffffff),"edge shader itself paints no interior, even without the native covering draw");
        if(edgeOnly[i]&0xffffff)++edgePixels;}
    Check(edgePixels>10&&edgePixels<400,"mask-only image contains a thin outer edge");
    device->SetVertexShader(vs);skinVS->Release();
    Check(!PickupOutline::errors.load()&&!PickupOutline::shaderRejected.load(),"no shader or replay errors");
    // A native-style open magazine sleeve over opaque green clothing.
    // Both ends are missing from the attached weapon mesh. Looking directly
    // down the bore would display the clothing even with blending disabled.
    float openMagazine[][3]{{-.35f,-.35f,.40f},{.35f,-.35f,.40f},{.35f,.35f,.40f},{-.35f,.35f,.40f},
        {-.35f,-.35f,.62f},{.35f,-.35f,.62f},{.35f,.35f,.62f},{-.35f,.35f,.62f}};
    // Use native game units for the mesh and scale to the test clip volume.
    for(auto& point:openMagazine)for(float& axis:point)axis*=10;
    constexpr std::uint16_t openIndices[]{0,1,5,0,5,4,1,2,6,1,6,5,2,3,7,2,7,6,3,0,4,3,4,7,
        0,2,1,0,3,2,4,5,6,4,6,7};
    const float unit[]{.1f,0,0,0,0,.1f,0,0,0,0,.1f,0,0,0,0,1};
    device->SetVertexShaderConstantF(0,unit,4);
    IDirect3DVertexBuffer9* nativeVertices=nullptr;
    IDirect3DIndexBuffer9* nativeIndices=nullptr;
    Check(SUCCEEDED(device->CreateVertexBuffer(sizeof(openMagazine),0,0,D3DPOOL_MANAGED,&nativeVertices,nullptr)),"create native magazine vertex buffer");
    Check(SUCCEEDED(device->CreateIndexBuffer(sizeof(openIndices),0,D3DFMT_INDEX16,D3DPOOL_MANAGED,&nativeIndices,nullptr)),"create native magazine index buffer");
    void* data=nullptr;
    Check(SUCCEEDED(nativeVertices->Lock(0,0,&data,0)),"fill native magazine vertices");
    std::memcpy(data,openMagazine,sizeof(openMagazine));nativeVertices->Unlock();
    Check(SUCCEEDED(nativeIndices->Lock(0,0,&data,0)),"fill native magazine indices");
    std::memcpy(data,openIndices,sizeof(openIndices));nativeIndices->Unlock();
    GPUFrame::Object<IDirect3DIndexBuffer9> packBuffer;
    GPUFrame::Object<IDirect3DVertexBuffer9> bodyStream;
    Check(SUCCEEDED(device->CreateVertexBuffer(sizeof(openMagazine),D3DUSAGE_DYNAMIC,0,D3DPOOL_DEFAULT,
        bodyStream.Put(),nullptr)),"create transient body vertex stream");
    constexpr UINT packStart=3;
    std::uint32_t packIndices[packStart+std::size(openIndices)]{};
    std::copy(std::begin(openIndices),std::end(openIndices),packIndices+packStart);
    Check(SUCCEEDED(device->CreateIndexBuffer(sizeof(packIndices),D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY,
        D3DFMT_INDEX32,D3DPOOL_DEFAULT,packBuffer.Put(),nullptr)), "create native-style dynamic pack index ring");
    IDirect3DSurface9* originalTarget=nullptr;IDirect3DSurface9* composition=nullptr;device->GetRenderTarget(0,&originalTarget);
    Check(SUCCEEDED(device->CreateRenderTarget(128,128,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&composition,nullptr))&&
        SUCCEEDED(device->SetRenderTarget(0,composition)),"game-style scene color surface with deferred coverage alpha");
    GPUFrame::Object<IDirect3DSurface9> sceneDepth,shadowColor,shadowDepth;
    Check(SUCCEEDED(device->GetDepthStencilSurface(sceneDepth.Put()))&&
        SUCCEEDED(device->CreateRenderTarget(128,128,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,shadowColor.Put(),nullptr))&&
        SUCCEEDED(device->CreateDepthStencilSurface(128,128,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,0,FALSE,shadowDepth.Put(),nullptr)),
        "separate depth surfaces for the scene and shadow passes");
    enum class DepthClear { None, Shadow, Scene, Shared };
    enum class FeedFace { None, Before, After };
    const auto magazinePixels=[&](bool close,DWORD mask=7,IDirect3DPixelShader9* material=nullptr,
                                  bool tracked=true,bool wall=false,bool ghost=false,DepthClear intermediate=DepthClear::None,
                                  FeedFace feedFace=FeedFace::None){
        const float armColor[]{.05f,.82f,.18f,1},magazineColor[]{.80f,.29f,.12f,.16f};
        const float background[][3]{{-10,-10,8},{10,-10,8},{-10,10,8},{10,10,8}};
        const float frontHand[][3]{{-3,-3,2},{-1,-3,2},{-3,3,2},{-1,3,2}};
        device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL,0,1,37);device->BeginScene();
        active=false;
        device->SetPixelShader(ps);
        device->SetRenderState(D3DRS_COLORWRITEENABLE,7);
        if(wall){
            const float wallColor[]{.8f,.1f,.05f,1};
            const float z=useWorldDepth?3.f:1.f;
            const float wallPiece[][3]{{-10,-1,z},{1,-1,z},{-10,1,z},{1,1,z}};
            device->SetPixelShaderConstantF(0,wallColor,1);
            Check(SUCCEEDED(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,wallPiece,12)),"world wall in front of both magazine and hand");
        }
        if(material)device->SetPixelShader(material);
        device->SetPixelShaderConstantF(0,magazineColor,1);
        device->SetRenderState(D3DRS_COLORWRITEENABLE,mask);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
        device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
        device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
        const bool recycledIndices=useScenePack||useDraggedBody;
        auto* indices=recycledIndices?packBuffer.p:nativeIndices;
        const auto start=recycledIndices?packStart:0;
        if(recycledIndices){
            void* memory=nullptr;
            Check(SUCCEEDED(indices->Lock(0,sizeof(packIndices),&memory,D3DLOCK_DISCARD)), "lock pack index range");
            std::memcpy(memory,packIndices,sizeof(packIndices));
            Check(SUCCEEDED(indices->Unlock()), "upload pack indices");
            if(useScenePack)PickupOutlineNative::packIndices={indices,packIndices,0,std::size(packIndices)};
        }
        auto* vertices=useDraggedBody?bodyStream.p:nativeVertices;
        if(useDraggedBody){
            void* memory=nullptr;
            Check(SUCCEEDED(vertices->Lock(0,sizeof(openMagazine),&memory,D3DLOCK_DISCARD)),"fill body stream");
            std::memcpy(memory,openMagazine,sizeof(openMagazine));
            Check(SUCCEEDED(vertices->Unlock()),"submit body vertices");
        }
        device->SetStreamSource(0,vertices,0,12);device->SetIndices(indices);
        const auto drawFeedFace=[&]{
            const float brass[]{.9f,.7f,.15f,1};
            device->SetPixelShaderConstantF(0,brass,1);
            PickupOutlineNative::Scope top(0,0x456781);
            Check(SUCCEEDED(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,8,24,2)),"draw the authored cartridge face");
            device->SetPixelShaderConstantF(0,magazineColor,1);
        };
        if(feedFace==FeedFace::Before)drawFeedFace();
        {PickupOutlineNative::Scope magazine(0,close?0x456781:0);
            Check(SUCCEEDED(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,8,start,useScenePack||useDraggedBody?12:8)),
                "draw native ammo mesh with original pixel material");
            if(useScenePack){
                float shifted[16];std::memcpy(shifted,unit,sizeof(shifted));
                shifted[3]=.87f;
                device->SetVertexShaderConstantF(0,shifted,4);
                PickupOutlineNative::Scope neighbor(0,0x456782);
                Check(SUCCEEDED(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,8,start,12)),
                    "draw another pack sharing the same native mesh buffers");
                device->SetVertexShaderConstantF(0,unit,4);
            }
        }
        if(feedFace==FeedFace::After)drawFeedFace();
        PickupOutlineNative::packIndices={};
        if(recycledIndices){
            void* memory=nullptr;
            Check(SUCCEEDED(indices->Lock(0,sizeof(packIndices),&memory,D3DLOCK_DISCARD)), "wrap the native pack index ring before the hands pass");
            std::memset(memory,0,sizeof(packIndices));
            Check(SUCCEEDED(indices->Unlock()), "replace the submitted indices with unrelated geometry");
        }
        if(useDraggedBody){
            void* memory=nullptr;
            Check(SUCCEEDED(vertices->Lock(0,sizeof(openMagazine),&memory,D3DLOCK_DISCARD)),"recycle body vertex ring");
            std::memset(memory,0,sizeof(openMagazine));
            Check(SUCCEEDED(vertices->Unlock()),"replace original body vertices");
        }
        IDirect3DIndexBuffer9* restoredIndices=nullptr;device->GetIndices(&restoredIndices);
        IDirect3DVertexBuffer9* restoredStream=nullptr;UINT offset=99,stride=0;device->GetStreamSource(0,&restoredStream,&offset,&stride);
        Check(restoredStream==vertices&&restoredIndices==indices&&!offset&&stride==12,"cap restores native streams and indices");
        restoredStream->Release();restoredIndices->Release();
        DWORD restoredMask=0;
        device->GetRenderState(D3DRS_COLORWRITEENABLE,&restoredMask);
        Check(restoredMask==mask,"restore the engine color-write mask after the magazine");
        device->SetPixelShader(ps);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);
        if(ghost){
            // A depth-only sleeve sample just outside the real magazine, but
            // still inside its bounding box, has no world colour to preserve.
            const float hiddenSleeve[][3]{{3.75f,-1,5.4f},{4.2f,-1,5.4f},{3.75f,1,5.4f},{4.2f,1,5.4f}};
            device->SetRenderState(D3DRS_COLORWRITEENABLE,0);
            Check(SUCCEEDED(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,hiddenSleeve,12)),"draw world sleeve depth without colour");
        }
        device->SetRenderState(D3DRS_COLORWRITEENABLE,7);
        if(intermediate==DepthClear::Shadow){
            Check(SUCCEEDED(device->SetRenderTarget(0,shadowColor.p))&&
                  SUCCEEDED(device->SetDepthStencilSurface(shadowDepth.p))&&
                  SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0))&&
                  SUCCEEDED(device->SetRenderTarget(0,composition))&&
                  SUCCEEDED(device->SetDepthStencilSurface(sceneDepth.p)),
                  "clear the auxiliary shadow target between the scene and foreground draws");
        }
        if(intermediate==DepthClear::Scene)
            Check(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,.4f,0)),
                "replace scene color and depth before the foreground pass");
        // The real game clears after drawing loose ammo and before drawing both
        // the sleeve behind it and the fingers in front of it.
        trackedHandsPass=tracked;
        if(intermediate==DepthClear::Shared){
            Check(SUCCEEDED(device->SetRenderTarget(0,shadowColor.p))&&
                  SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0))&&
                  SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL,0,1,0)),
                  "keep visible ammo in shared depth across two foreground targets");
            if(useScenePack){
                device->EndScene();
                for(auto pixel:readPixels())Check(!(pixel>>24),"the pack writes coverage only where its color was drawn");
                device->BeginScene();
            }
            Check(SUCCEEDED(device->SetRenderTarget(0,composition)),"return to the ammo color target");
        }
        Check(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL,0,1,0)),"clear foreground stencil");
        trackedHandsPass=false;
        device->SetRenderState(D3DRS_STENCILENABLE,TRUE);
        device->SetRenderState(D3DRS_STENCILFUNC,D3DCMP_EQUAL);
        device->SetRenderState(D3DRS_STENCILREF,0);
        device->SetPixelShaderConstantF(0,armColor,1);
        Check(SUCCEEDED(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,background,12)),"draw sleeve behind magazine in the foreground pass");
        Check(SUCCEEDED(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,frontHand,12)),"draw fingers in front of magazine");
        device->SetRenderState(D3DRS_STENCILENABLE,FALSE);
        device->EndScene();NativeUIDraw::EndEye();return readPixels();
    };
    const auto openPixels=magazinePixels(false),closedPixels=magazinePixels(true);
    const DWORD arm=0x000dd12eu,originalMagazineColor=0x00cc4a1fu;
    for(unsigned y=48;y<80;++y)for(unsigned x=62;x<82;++x){
        const auto index=y*128+x;
        Check((openPixels[index]&0xffffffu)==arm,"open mesh reproduces sleeve visible through the centre");
        Check(closedPixels[index]==(0xff000000u|originalMagazineColor),"original magazine color and opaque coverage survive compositing over the sleeve");
        Check((openPixels[index]&0xff000000u)==0,"native RGB-only pass leaves background coverage outside the held magazine");
    }
    for(unsigned y=48;y<80;++y)for(unsigned x=47;x<54;++x)
        Check((closedPixels[y*128+x]&0xffffffu)==arm,"fingers in front still occlude closed magazine");
    Check(NativeUIDraw::Snapshot().magazineCapTriangles==8&&NativeUIDraw::Snapshot().magazineAlphaDraws==1,
        "two missing faces drawn in color and alpha with native depth");
    const auto translucentRgba=magazinePixels(true,15);
    constexpr DWORD opaqueNative[]{0xffff0200,0x05000051,0xa00f0001,0x3f800000,0,0,0,
        0x02000001,0x800f0000,0xa0e40000,0x02000001,0x80080000,0xa0000001,
        0x02000001,0x800f0800,0x80e40000,0x0000ffff};
    IDirect3DPixelShader9* opaqueMaterial=nullptr;
    Check(SUCCEEDED(device->CreatePixelShader(opaqueNative,&opaqueMaterial)),"create native-style opaque material");
    const auto onePass=magazinePixels(true,7,opaqueMaterial);
    opaqueMaterial->Release();
    for(unsigned y=48;y<80;++y)for(unsigned x=62;x<82;++x){
        const auto index=y*128+x;
        Check(translucentRgba[index]==closedPixels[index],"opaque coverage also replaces alpha supplied by a native RGBA draw");
        Check(onePass[index]==closedPixels[index],"verified opaque native shader writes material and coverage together");
    }
    Check(NativeUIDraw::Snapshot().magazineCapTriangles==20&&NativeUIDraw::Snapshot().magazineAlphaDraws==3,
        "native alpha coverage avoids the second geometry pass");
    const auto nativeClear=magazinePixels(true,7,nullptr,false);
    Check((nativeClear[64*128+64]&0xffffffu)==arm,"outside tracked first person the native clear resets depth");
    const auto withWall=magazinePixels(true,7,nullptr,true,true);
    for(unsigned x:{29u,50u,61u,64u}){
        if((withWall[64*128+x]&0xffffffu)!=arm)
            std::fprintf(stderr,"wall overlap x=%u got %08lx\n",x,static_cast<unsigned long>(withWall[64*128+x]));
        Check((withWall[64*128+x]&0xffffffu)==arm,"wall depth is cleared even where it hides the magazine");
    }
    Check(withWall[55*128+67]==closedPixels[55*128+67],"visible magazine depth survives beside the wall");
    useMagazineBounds=true;
    const auto withBounds=magazinePixels(true,7,nullptr,true,false,true);
    useMagazineBounds=false;
    const auto exactMesh=magazinePixels(true,7,nullptr,true,false,true);
    const auto underGhost=64*128+89;
    Check((withBounds[underGhost]&0xffffffu)==0,"bounding box reproduces an invisible hole beside the magazine");
    Check((exactMesh[underGhost]&0xffffffu)==arm,"retain sleeve colour outside the rendered magazine silhouette");
    Check(exactMesh[64*128+70]==closedPixels[64*128+70]&&NativeUIDraw::Snapshot().magazineDepthReplays>0,
        "exact depth still keeps the visible magazine in front");
    const auto replays=NativeUIDraw::Snapshot().magazineDepthReplays;
    const auto afterShadows=magazinePixels(true,7,nullptr,true,false,true,DepthClear::Shadow);
    Check(afterShadows==exactMesh&&NativeUIDraw::Snapshot().magazineDepthReplays==replays+1,
        "clearing shadow depth retains the exact magazine and the solid hand");
    const auto afterSceneClear=magazinePixels(true,7,nullptr,true,false,false,DepthClear::Scene);
    Check((afterSceneClear[64*128+70]&0xffffffu)==arm&&NativeUIDraw::Snapshot().magazineDepthReplays==replays+1,
        "clearing the scene depth invalidates the old magazine draw");
    const auto acrossColorPasses=magazinePixels(true,7,nullptr,true,false,true,DepthClear::Shared);
    Check(acrossColorPasses==exactMesh&&NativeUIDraw::Snapshot().magazineDepthReplays==replays+3,
        "both foreground targets use the exact depth without punching holes in the sleeve");
    useScenePack=true;
    const auto scenePack=magazinePixels(true,7,nullptr,true,false,true,DepthClear::Shadow);
    Check(scenePack[64*128+70]==closedPixels[64*128+70],"held pack restores full color and coverage when its native material blends and masks alpha");
    Check((scenePack[underGhost]&0xffffffu)==arm,"held pack never retains unrelated depth-only hand polygons");
    Check(scenePack[64*128+106]==arm,"matching template elsewhere cannot mark the held pack stencil or alpha");
    Check((scenePack[64*128+50]&0xffffffu)==arm,"fingers can still pass in front of a held pack");
    Check(magazinePixels(true,7,nullptr,true,false,true,DepthClear::Shared)==scenePack,
        "shared depth preserves the box while its opaque coverage stays on the original target");
    useScenePack=false;
    useDraggedBody=true;
    const auto bodyBefore=NativeUIDraw::Snapshot();
    const auto dragged=magazinePixels(true,7,nullptr,true,false,true,DepthClear::Shadow);
    const auto bodyAfter=NativeUIDraw::Snapshot();
    Check(dragged[64*128+70]==closedPixels[64*128+70]&&bodyAfter.bodyDepthReplays==bodyBefore.bodyDepthReplays+1,
        "a dragged mesh preserves depth when both native buffer rings are recycled before the hands pass");
    Check((dragged[64*128+50]&0xffffffu)==arm&&dragged[underGhost]==arm&&bodyAfter.magazineCapTriangles==bodyBefore.magazineCapTriangles,
        "near fingers keep their depth and the dragged model needs no synthetic faces");
    useDraggedBody=false;
    const auto feedFirst=magazinePixels(true,7,nullptr,true,false,false,DepthClear::None,FeedFace::Before);
    const auto feedLast=magazinePixels(true,7,nullptr,true,false,false,DepthClear::None,FeedFace::After);
    const auto brass=feedFirst[64*128+70];
    Check(feedFirst==feedLast&&((brass>>16)&255)>220&&((brass>>8)&255)>170,
        "the synthesized closure cannot replace the native cartridge texture in either draw order");

    useCartridge=true;
    const auto cartridge=magazinePixels(true,7,nullptr,true,false,false,DepthClear::None,FeedFace::After);
    useCartridge=false;
    const DWORD muted=cartridge[64*128+70];
    Check((muted>>24)==255&&std::abs(int((muted>>16)&255)-int(std::lround(((brass>>16)&255)*181.f/255.f)))<=2&&
          std::abs(int((muted>>8)&255)-int(std::lround(((brass>>8)&255)*181.f/255.f)))<=2,
          "cartridge RGB is subdued with the original material and opaque alpha");
    Check((cartridge[64*128+50]&0xffffffu)==arm&&
          magazinePixels(true,7,nullptr,true,false,false,DepthClear::None,FeedFace::After)==feedLast,
          "fingers occlude the cartridge and subsequent material draws keep their native colour");

    useWorldDepth=true;
    const auto foregroundDepthBefore=NativeUIDraw::Snapshot();
    const auto worldOverlap=magazinePixels(true,7,nullptr,true,true);
    const DWORD occluding=worldOverlap[64*128+64]&0xffffffu;
    Check(((occluding>>16)&255)>190&&((occluding>>8)&255)<40,
        "world foreground occludes the farther player mesh at the same pixel");
    Check((worldOverlap[64*128+50]&0xffffffu)==arm&&(worldOverlap[64*128+92]&0xffffffu)==arm,
        "near fingers and limbs outside the occluding silhouette retain their normal color");
    const auto foregroundDepthAfter=NativeUIDraw::Snapshot();
    Check(foregroundDepthAfter.worldForegroundDepthClears==foregroundDepthBefore.worldForegroundDepthClears+1&&
          foregroundDepthAfter.magazineDepthReplays==foregroundDepthBefore.magazineDepthReplays,
        "use the existing world depth without replaying geometry");
    useScenePack=true;
    const auto packOnWorld=magazinePixels(true,7,nullptr,true,true);
    Check(packOnWorld[64*128+64]==worldOverlap[64*128+64]&&
          packOnWorld[55*128+67]==closedPixels[55*128+67],
        "pack coverage is still restored without replacing nearby world depth");
    useScenePack=useWorldDepth=false;

    device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL,0,1,0);
    device->BeginScene();
    device->SetPixelShader(ps);device->SetVertexShaderConstantF(0,unit,4);
    device->SetRenderState(D3DRS_COLORWRITEENABLE,7);
    const float rejectedFace[]{.95f,.5f,.1f,.10f};
    device->SetPixelShaderConstantF(0,rejectedFace,1);
    device->SetRenderState(D3DRS_ALPHATESTENABLE,TRUE);
    device->SetRenderState(D3DRS_ALPHAFUNC,D3DCMP_GREATER);
    device->SetRenderState(D3DRS_ALPHAREF,127);
    device->SetStreamSource(0,nativeVertices,0,12);device->SetIndices(nativeIndices);
    {
        PickupOutlineNative::Scope top(0,0x456781);
        Check(SUCCEEDED(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,8,24,2)),"draw native cutout with an alpha coverage pass");
    }
    device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);
    device->EndScene();NativeUIDraw::EndEye();
    Check(readPixels()[64*128+70]==0,"rejected cartridge texels cannot write color or forced coverage");
    sceneDepth.Reset();shadowColor.Reset();shadowDepth.Reset();
    device->SetRenderTarget(0,originalTarget);originalTarget->Release();composition->Release();
    device->SetRenderState(D3DRS_COLORWRITEENABLE,15);
    device->SetIndices(nullptr);device->SetStreamSource(0,nullptr,0,0);nativeIndices->Release();nativeVertices->Release();packBuffer.Reset();bodyStream.Reset();
    PickupOutline::shader.Clear();Check(SUCCEEDED(device->Reset(&pp)),"default pool contour resources release before reset");
    PickupOutline::reader=nullptr;PickupOutline::viewReader=nullptr;MH_Uninitialize();decl->Release();vs->Release();ps->Release();device->Release();api->Release();DestroyWindow(window);
    std::printf("Actual D3D9 outline PASS: %u contour pixels, untouched interior, occlusion, configuration off and complete state restoration\n",halo);
}
