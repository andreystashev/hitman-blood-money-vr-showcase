#include <windows.h>
#include <d3d9.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>
#include "world_sprite_gpu.hpp"
#include "world_scatter_shader.hpp"
#include "world_scatter_shader_fixture.hpp"
namespace {
constexpr unsigned Size=128;
struct Vec {float x=0,y=0,z=0;};
Vec operator+(Vec a,Vec b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
Vec operator-(Vec a,Vec b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vec operator*(Vec a,float s){return {a.x*s,a.y*s,a.z*s};}
float Dot(Vec a,Vec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
float Length(Vec a){return std::sqrt(Dot(a,a));}
Vec Cross(Vec a,Vec b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
Vec Unit(Vec a){return a*(1/Length(a));}
struct Vertex {float position[4],color[4],info[4];};
struct Reference {float clip[4],color[4],uv[2];};
struct Camera {
    Vec forward,up,right,eye,centre;
    float basis[9]{};
    Camera(float yaw,float pitch,float roll,float eyeOffset=0,Vec centreEye={0,1.2f,0}):centre(centreEye){
        forward={std::sin(yaw)*std::cos(pitch),std::sin(pitch),std::cos(yaw)*std::cos(pitch)};
        const Vec r{std::cos(yaw),0,-std::sin(yaw)},u=Cross(forward,r);
        right=r*std::cos(roll)+u*std::sin(roll);up=u*std::cos(roll)-r*std::sin(roll);
        eye=centre+right*eyeOffset;
        const Vec axes[]{forward,up,right};for(unsigned i=0;i<3;++i){basis[i*3]=axes[i].x;basis[i*3+1]=axes[i].y;basis[i*3+2]=axes[i].z;}
    }
    Vec View(Vec world)const{const Vec d=world-eye;return {Dot(d,right),Dot(d,up),Dot(d,forward)};}
};
WorldSpriteGPU::View view;bool enabled=true;
bool Read(WorldSpriteGPU::View& output){output=view;return enabled;}
void Check(bool ok,const char* message){if(!ok){std::fprintf(stderr,"FAIL: %s (%lu)\n",message,GetLastError());std::exit(1);}}
void Hr(HRESULT result,const char* message){if(FAILED(result)){std::fprintf(stderr,"HRESULT %lx\n",static_cast<unsigned long>(result));Check(false,message);}}
void Equal(const std::vector<unsigned char>& actual,const std::vector<unsigned char>& expected,const char* message){
    Check(actual.size()==expected.size(),"image dimensions");unsigned mismatched=0,largest=0;
    for(unsigned i=0;i<actual.size();i+=4){bool different=false;for(unsigned b=0;b<3;++b){const unsigned d=static_cast<unsigned>(std::abs(int(actual[i+b])-int(expected[i+b])));largest=std::max(largest,d);different|=d>1;}mismatched+=different;}
    if(mismatched>2){std::fprintf(stderr,"%s: %u pixels differ (max %u)\n",message,mismatched,largest);Check(false,message);}
}
std::array<Vertex,4> Card(Vec centre,bool flip){
    std::array<Vertex,4> out{};
    for(unsigned i=0;i<4;++i){auto& v=out[i];v.position[0]=centre.x;v.position[1]=centre.y;v.position[2]=centre.z;v.position[3]=1;
        v.color[0]=.82f;v.color[1]=.63f;v.color[2]=.39f;v.color[3]=.75f;
        v.info[0]=float(i);v.info[1]=137;v.info[2]=flip?1.f:0.f;v.info[3]=1;}
    return out;
}
constexpr float Width=1.8f,Height=3.3f,RandomHeight=.8f;
// Deliberately asymmetric projection, independent of the GPU patch helper.
void Project(const Camera& camera,Vec point,float clip[4]){
    const Vec p=camera.View(point);clip[0]=.92f*p.x+.13f*p.z;clip[1]=1.07f*p.y-.08f*p.z;
    clip[2]=(30.f/29.9f)*p.z-.1f*30.f/29.9f;clip[3]=p.z;
}
std::array<Reference,4> Expected(const Camera& camera,const std::array<Vertex,4>& vertices,bool zpass){
    std::array<Reference,4> out{};const Vec centre{vertices[0].position[0],vertices[0].position[1],vertices[0].position[2]};
    const Vec horizontal{centre.x-camera.centre.x,0,centre.z-camera.centre.z};
    const Vec right=Length(horizontal)<.001f?camera.right:Unit(Cross({0,1,0},horizontal));
    const float x[4]{-.5f,-.5f,.5f,.5f},y[4]{0,1,1,0};
    const float uv[4][2]{{.125f,.8f},{.125f,.2f},{.875f,.2f},{.875f,.8f}};
    for(unsigned i=0;i<4;++i){const auto& v=vertices[i];auto& r=out[i];
        const Vec point=centre+right*(x[i]*Width*v.color[3])+Vec{0,y[i]*(Height+v.info[1]*RandomHeight/255.f)*v.color[3],0};
        Project(camera,point,r.clip);
        const float fog=std::clamp((Length(centre-camera.eye)-1.f)/19.f,0.f,1.f);
        for(unsigned j=0;j<3;++j)r.color[j]=zpass?fog:v.color[j];r.color[3]=1;
        const unsigned index=v.info[2]>0?3-i:i;r.uv[0]=uv[index][0];r.uv[1]=uv[index][1];
    }return out;
}
}
int main(){
    for(const auto* code:{&NativeScatterAmbientFixture,&NativeScatterZPassFixture}){
        std::vector<std::uint32_t> patched,other;unsigned family=0;
        Check(WorldScatterShader::Patch(*code,patched,&family)&&family==unsigned(code==&NativeScatterAmbientFixture?1:2),"recognize exact native Scatter family");
        auto commented=*code;commented.insert(commented.begin()+1,{0x0002fffeu,0x42415443u,0x12345678u});
        Check(WorldScatterShader::Patch(commented,other)&&other==patched,"CTAB-independent Scatter recognition");
        other=*code;other[8]^=1;Check(!WorldScatterShader::Patch(other,commented,&family)&&family==0&&commented.empty(),"reject altered native program");
    }
    std::vector<std::uint32_t> ignored;Check(!WorldScatterShader::Patch({0xfffe0101u,0xfffffffEu},ignored),"reject invalid comment span");
    Camera initial(0,0,0);Check(WorldScatterShader::Columns(initial.basis,&initial.eye.x,&initial.centre.x,view.upright),"derive no-roll upright view");
    auto invalid=initial;invalid.basis[4]=std::numeric_limits<float>::quiet_NaN();Check(!WorldScatterShader::Columns(invalid.basis,&invalid.eye.x,&invalid.centre.x,view.upright),"reject invalid view");
    view.roll=false; // Scatter must remain active when the HMD has no roll.
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"BMScatterGPUFixture";
    RegisterClassW(&wc);HWND window=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPED,0,0,Size,Size,nullptr,nullptr,wc.hInstance,nullptr);
    Check(window!=nullptr,"hidden window");auto* api=Direct3DCreate9(D3D_SDK_VERSION);Check(api!=nullptr,"D3D9");
    D3DPRESENT_PARAMETERS present{};present.Windowed=TRUE;present.SwapEffect=D3DSWAPEFFECT_DISCARD;present.hDeviceWindow=window;
    present.BackBufferWidth=present.BackBufferHeight=Size;present.BackBufferFormat=D3DFMT_X8R8G8B8;present.EnableAutoDepthStencil=TRUE;present.AutoDepthStencilFormat=D3DFMT_D24S8;
    IDirect3DDevice9* device=nullptr;Hr(api->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&present,&device),"create device");
    IDirect3DVertexShader9* native[2]{},*referenceShader=nullptr;
    const std::vector<std::uint32_t>* originals[]{&NativeScatterAmbientFixture,&NativeScatterZPassFixture};
    for(unsigned i=0;i<2;++i){Hr(device->CreateVertexShader(reinterpret_cast<const DWORD*>(originals[i]->data()),native+i),"compile native Scatter");
        std::vector<std::uint32_t> patched;Check(WorldScatterShader::Patch(*originals[i],patched),"patch Scatter");IDirect3DVertexShader9* compiled=nullptr;
        Hr(device->CreateVertexShader(reinterpret_cast<const DWORD*>(patched.data()),&compiled),"compile corrected Scatter vs_1_1");compiled->Release();}
    const DWORD referenceCode[]{0xfffe0101,0x1f,0x80000000,0x900f0000,0x1f,0x8000000a,0x900f0001,0x1f,0x80000005,0x900f0002,0x1,0xc00f0000,0x90e40000,0x1,0xd00f0000,0x90e40001,0x1,0xe0030000,0x90e40002,0xffff};
    Hr(device->CreateVertexShader(referenceCode,&referenceShader),"reference projection shader");
    const DWORD pixelCode[]{0xffff0200,0x0200001f,0x80000000,0xb0030000,0x0200001f,0x80000000,0x900f0000,0x0200001f,0x90000000,0xa00f0800,0x03000042,0x800f0000,0xb0e40000,0xa0e40800,0x03000005,0x800f0000,0x80e40000,0x90e40000,0x02000001,0x800f0800,0x80e40000,0xffff};
    IDirect3DPixelShader9* pixel=nullptr;Hr(device->CreatePixelShader(pixelCode,&pixel),"textured colour shader");device->SetPixelShader(pixel);
    const D3DVERTEXELEMENT9 nativeElements[]{{0,0,D3DDECLTYPE_FLOAT4,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,0},
        {0,16,D3DDECLTYPE_FLOAT4,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_COLOR,0},{0,32,D3DDECLTYPE_FLOAT4,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,1},D3DDECL_END()};
    const D3DVERTEXELEMENT9 referenceElements[]{{0,0,D3DDECLTYPE_FLOAT4,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,0},
        {0,16,D3DDECLTYPE_FLOAT4,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_COLOR,0},{0,32,D3DDECLTYPE_FLOAT2,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_TEXCOORD,0},D3DDECL_END()};
    IDirect3DVertexDeclaration9 *declaration=nullptr,*referenceDeclaration=nullptr;
    Hr(device->CreateVertexDeclaration(nativeElements,&declaration),"native declaration");Hr(device->CreateVertexDeclaration(referenceElements,&referenceDeclaration),"reference declaration");
    device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);device->SetRenderState(D3DRS_ZENABLE,TRUE);device->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
    device->SetRenderState(D3DRS_LIGHTING,FALSE);device->SetRenderState(D3DRS_FOGENABLE,FALSE);device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);
    IDirect3DTexture9* texture=nullptr;Hr(device->CreateTexture(8,8,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture,nullptr),"reference texture");
    D3DLOCKED_RECT textureRect{};Hr(texture->LockRect(0,&textureRect,nullptr,0),"texture lock");
    for(unsigned y=0;y<8;++y)for(unsigned x=0;x<8;++x)reinterpret_cast<DWORD*>(static_cast<unsigned char*>(textureRect.pBits)+y*textureRect.Pitch)[x]=0xff000000u|((x*29+17)<<16)|((y*27+23)<<8)|((x+y)%2?0xf1:0x29);
    texture->UnlockRect(0);device->SetTexture(0,texture);device->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_POINT);device->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
    device->SetSamplerState(0,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);device->SetSamplerState(0,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
    IDirect3DSurface9 *target=nullptr,*readback=nullptr;Hr(device->GetRenderTarget(0,&target),"target");Hr(device->CreateOffscreenPlainSurface(Size,Size,D3DFMT_X8R8G8B8,D3DPOOL_SYSTEMMEM,&readback,nullptr),"readback");
    const WORD indices[]{0,1,2,0,2,3};
    // Mission changes create new shader objects on the same D3D device. A
    // full negative cache must not permanently exclude newly loaded plants.
    auto fillCache=[&](unsigned seed){
        for(unsigned i=0;i<260;++i){
            std::vector<DWORD> unrelated(std::begin(referenceCode),std::end(referenceCode));
            float value=float(seed+i);DWORD bits=0;std::memcpy(&bits,&value,sizeof(bits));
            unrelated.insert(unrelated.begin()+1,{0x51u,0xa00f0028u,bits,0,0,0});
            IDirect3DVertexShader9* shader=nullptr;Hr(device->CreateVertexShader(unrelated.data(),&shader),"unrelated mission shader");
            Hr(device->SetVertexShader(shader),"unrelated shader binding");
            {WorldSpriteGPU::Scope scope(device);Check(scope.ready,"unrelated shader remains native");}
            shader->Release();
        }
    };
    auto constantsFor=[&](const Camera& camera){
        float constants[96][4]{};
        const float uv[4][2]{{.125f,.8f},{.125f,.2f},{.875f,.2f},{.875f,.8f}};
        for(unsigned i=0;i<4;++i){constants[4+i][0]=uv[i][0];constants[4+i][1]=uv[i][1];}
        const Vec axes[]{camera.right,camera.up,camera.forward};
        for(unsigned row=0;row<3;++row){constants[20][row]=axes[row].x;constants[21][row]=axes[row].y;constants[22][row]=axes[row].z;constants[23][row]=-Dot(camera.eye,axes[row]);}
        constants[23][3]=1;constants[24][0]=.92f;constants[24][2]=.13f;constants[25][1]=1.07f;constants[25][2]=-.08f;
        constants[26][2]=30.f/29.9f;constants[26][3]=-.1f*30.f/29.9f;constants[27][2]=1;
        constants[28][0]=camera.eye.x;constants[28][1]=camera.eye.y;constants[28][2]=camera.eye.z;constants[29][0]=20.f/19.f;constants[29][1]=1.f/19.f;
        constants[30][0]=Width;constants[31][0]=Height;constants[32][0]=RandomHeight;
        for(unsigned i=0;i<8;++i)constants[94+i/4][i%4]=10.f+i;
        Hr(device->SetVertexShaderConstantF(0,&constants[0][0],96),"view/model/projection constants");
        Check(WorldScatterShader::Columns(camera.basis,&camera.eye.x,&camera.centre.x,view.upright),"upright and stereo-centre constants");
    };
    auto capture=[&](){Hr(device->EndScene(),"end");Hr(device->GetRenderTargetData(target,readback),"read pixels");D3DLOCKED_RECT rect{};Hr(readback->LockRect(&rect,nullptr,D3DLOCK_READONLY),"lock pixels");
        std::vector<unsigned char> result(Size*Size*4);for(unsigned y=0;y<Size;++y)std::memcpy(result.data()+y*Size*4,static_cast<unsigned char*>(rect.pBits)+y*rect.Pitch,Size*4);readback->UnlockRect();return result;};
    auto begin=[&](bool occlude){Hr(device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff000000,1,0),"clear");Hr(device->BeginScene(),"begin");
        if(occlude){Reference blocker[4]{};const float xy[4][2]{{-.8f,-.8f},{-.8f,.8f},{.8f,.8f},{.8f,-.8f}};
            for(unsigned i=0;i<4;++i){blocker[i].clip[0]=xy[i][0];blocker[i].clip[1]=xy[i][1];blocker[i].clip[2]=(30.f/29.9f)-(.1f*30.f/29.9f)/8;blocker[i].clip[3]=1;
                blocker[i].color[0]=.16f;blocker[i].color[1]=.28f;blocker[i].color[2]=.4f;blocker[i].color[3]=1;blocker[i].uv[0]=blocker[i].uv[1]=.4f;}
            Hr(device->SetVertexShader(referenceShader),"occluder shader");Hr(device->SetVertexDeclaration(referenceDeclaration),"occluder declaration");
            Hr(device->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST,0,4,2,indices,D3DFMT_INDEX16,blocker,sizeof(Reference)),"depth occluder");}
    };
    auto drawNative=[&](unsigned family,const std::array<Vertex,4>& vertices,bool correct,bool occlude=false,bool nested=false){
        begin(occlude);Hr(device->SetVertexShader(native[family]),"native shader");Hr(device->SetVertexDeclaration(declaration),"native declaration");
        if(correct){WorldSpriteGPU::Scope scope(device);Check(scope.ready,"Scatter scope ready");if(nested){WorldSpriteGPU::Scope inner(device);Check(inner.ready,"nested Scatter scope");}
            Hr(scope.Finish(device->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST,0,4,2,indices,D3DFMT_INDEX16,vertices.data(),sizeof(Vertex))),"corrected Scatter draw");}
        else Hr(device->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST,0,4,2,indices,D3DFMT_INDEX16,vertices.data(),sizeof(Vertex)),"native Scatter draw");
        IDirect3DVertexShader9* restoredShader=nullptr;Hr(device->GetVertexShader(&restoredShader),"restored shader");Check(restoredShader==native[family],"native Scatter shader restored");restoredShader->Release();
        float saved[8]{};Hr(device->GetVertexShaderConstantF(94,saved,2),"restored constants");for(unsigned i=0;i<8;++i)Check(saved[i]==10.f+i,"c94/c95 restored exactly");return capture();
    };
    auto drawReference=[&](const std::array<Reference,4>& vertices,bool occlude=false){begin(occlude);Hr(device->SetVertexShader(referenceShader),"reference shader");Hr(device->SetVertexDeclaration(referenceDeclaration),"reference declaration");
        Hr(device->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST,0,4,2,indices,D3DFMT_INDEX16,vertices.data(),sizeof(Reference)),"independent world geometry");return capture();};
    WorldSpriteGPU::Configure(Read);
    fillCache(1);
    const float poses[][3]{{0,0,0},{.27f,0,0},{-.34f,0,0},{0,.22f,0},{0,-.24f,0},{0,0,.51f},{.24f,-.19f,-.41f}};
    unsigned correctedDraws=0;bool changed=false;
    for(unsigned family=0;family<2;++family)for(const auto& pose:poses)for(float offset:{-.032f,.032f}){
        const Camera camera(pose[0],pose[1],pose[2],offset);constantsFor(camera);const auto vertices=Card({1.4f,.3f,7.6f},family==1);
        const auto expected=Expected(camera,vertices,family==1);const auto result=drawNative(family,vertices,true,false,correctedDraws==0);++correctedDraws;
        Equal(result,drawReference(expected),"upright per-card world geometry, yaw/pitch/roll and stereo");
        changed|=result!=drawNative(family,vertices,false);
        Equal(drawNative(family,vertices,true,true),drawReference(expected,true),"depth-tested corners agree with world geometry");++correctedDraws;
    }
    Check(changed,"native camera-facing cards differ from corrected world-up cards");
    // Nearly vertical gaze and an exactly overhead plant must stay finite, even
    // though the horizontal facing direction is undefined at that location.
    const Camera vertical(.2f,1.57079632679f,.4f);constantsFor(vertical);const auto overhead=Card({0,6,0},false);
    Equal(drawNative(0,overhead,true),drawReference(Expected(vertical,overhead,false)),"vertical-gaze stable fallback");++correctedDraws;
    // Positive entries must also be evictable; retain only the 256 recently
    // observed objects, then recognize the exact native program again.
    fillCache(1000);constantsFor(initial);const auto afterMission=Card({1.4f,.3f,7.6f},false);
    Equal(drawNative(0,afterMission,true),drawReference(Expected(initial,afterMission,false)),"Scatter after positive and negative cache eviction");++correctedDraws;
    constantsFor(initial);const auto vertices=Card({1.4f,.3f,7.6f},false);enabled=false;
    const auto vanilla=drawNative(0,vertices,false);Check(drawNative(0,vertices,true)==vanilla,"auxiliary/inactive pass remains native");
    const auto stats=WorldSpriteGPU::Snapshot();Check(stats.recognized==3&&stats.scatterAmbientRecognized==2&&stats.scatterZPassRecognized==1,"both Scatter families and post-mission recognition counted");
    Check(stats.draws==correctedDraws&&stats.restored==correctedDraws&&stats.failed==0&&stats.viewRejected==1,"draw/restoration counters and clean pass gating");
    Check(stats.scatterAmbientDraws+stats.scatterZPassDraws==correctedDraws&&stats.scatterAmbientRestored==stats.scatterAmbientDraws&&stats.scatterZPassRestored==stats.scatterZPassDraws,"per-family restoration counters");
    WorldSpriteGPU::Configure(nullptr);readback->Release();target->Release();texture->Release();referenceDeclaration->Release();declaration->Release();pixel->Release();referenceShader->Release();native[0]->Release();native[1]->Release();device->Release();api->Release();DestroyWindow(window);
    std::puts("Scatter Ambient/ZPass actual GPU raster vs independent world geometry; yaw/pitch/roll, stereo centre, asymmetric projection, random size, flipped UV, fog colour, depth, vertical fallback and exact state restoration: PASS");
}
