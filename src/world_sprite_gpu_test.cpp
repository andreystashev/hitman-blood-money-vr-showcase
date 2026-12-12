#include <windows.h>
#include <d3d9.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <cstring>
#include "world_sprite_gpu.hpp"
#include "world_sprite_shader.hpp"
#include "world_sprite_shader_fixture.hpp"
namespace {
bool active=true;WorldSpriteGPU::View view;
bool Read(WorldSpriteGPU::View& output){output=view;return active;}
void Check(bool ok,const char* message){if(!ok){std::fprintf(stderr,"FAIL: %s (%lu)\n",message,GetLastError());std::exit(1);}}
void Hr(HRESULT result,const char* message){Check(SUCCEEDED(result),message);}
struct Vertex {float position[3],size,uv[4];};
}
int main(){
    std::vector<std::uint32_t> patched;
    Check(WorldSpriteShader::Patch(NativeSpriteBoxFixture,patched),"identify native shader");
    auto commented=NativeSpriteBoxFixture;commented.insert(commented.begin()+1,{0x0002fffe,0x42415443,0x12345678});
    std::vector<std::uint32_t> other;
    Check(WorldSpriteShader::Patch(commented,other)&&other==patched,"CTAB-independent recognition");
    other=NativeSpriteBoxFixture;other[6]^=1;Check(!WorldSpriteShader::Patch(other,commented),"reject unrelated shader");
    const float fov[4]={1.5f,.5f,.8f,.6f};const float angle=.47f,s=std::sin(angle),c=std::cos(angle);
    const float basis[9]={0,0,1,-s,c,0,c,s,0};
    Check(WorldSpriteShader::Columns(basis,fov,view.columns),"derive projected world up");
    const float inverse[12]={0,0,1,1,0,0,0,-1,0,-20,10,-30};
    const float rolled[9]={0,0,1,-1,0,0,0,1,0},eye[3]={10,20,30};
    Check(WorldSprite::MatchesView(inverse,rolled,eye),"native eye matrix convention");
    const float differentEye[3]={10,20,31};Check(!WorldSprite::MatchesView(inverse,rolled,differentEye),"reject auxiliary camera");
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"BMSpriteGPUFixture";
    RegisterClassW(&wc);HWND window=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPED,0,0,64,64,nullptr,nullptr,wc.hInstance,nullptr);
    Check(window!=nullptr,"hidden window");auto* api=Direct3DCreate9(D3D_SDK_VERSION);Check(api!=nullptr,"D3D9");
    D3DPRESENT_PARAMETERS present{};present.Windowed=TRUE;present.SwapEffect=D3DSWAPEFFECT_DISCARD;
    present.hDeviceWindow=window;present.BackBufferWidth=present.BackBufferHeight=64;present.BackBufferFormat=D3DFMT_X8R8G8B8;
    IDirect3DDevice9* device=nullptr;
    Hr(api->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&present,&device),"create device");
    IDirect3DVertexShader9 *native=nullptr,*compiled=nullptr;IDirect3DPixelShader9* pixel=nullptr;
    Hr(device->CreateVertexShader(reinterpret_cast<const DWORD*>(NativeSpriteBoxFixture.data()),&native),"compile native SpriteBox");
    Hr(device->CreateVertexShader(reinterpret_cast<const DWORD*>(patched.data()),&compiled),"compile corrected vs_1_1");compiled->Release();
    const DWORD pixelCode[]{0xffff0200,0x02000001,0x800f0800,0xa0e40000,0xffff};
    Hr(device->CreatePixelShader(pixelCode,&pixel),"pixel shader");
    const D3DVERTEXELEMENT9 elements[]{
        {0,0,D3DDECLTYPE_FLOAT3,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,0},
        {0,12,D3DDECLTYPE_FLOAT1,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_BLENDWEIGHT,0},
        {0,16,D3DDECLTYPE_FLOAT4,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_BLENDINDICES,0},D3DDECL_END()};
    IDirect3DVertexDeclaration9* declaration=nullptr;Hr(device->CreateVertexDeclaration(elements,&declaration),"vertex declaration");
    device->SetVertexDeclaration(declaration);device->SetPixelShader(pixel);
    const float white[4]={1,1,1,1};device->SetPixelShaderConstantF(0,white,1);
    device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);device->SetRenderState(D3DRS_ZENABLE,FALSE);
    device->SetRenderState(D3DRS_LIGHTING,FALSE);device->SetRenderState(D3DRS_FOGENABLE,FALSE);
    float constants[96][4]{};
    for(unsigned i=0;i<8;++i)constants[i][2]=.5f;
    for(unsigned i=0;i<4;++i)constants[8+i][i]=1;
    constants[12][2]=-1;constants[13][0]=1;constants[14][0]=10;
    for(unsigned i=0;i<4;++i)constants[15][i]=1;
    constants[16][0]=1;constants[16][1]=.625f;
    for(unsigned i=0;i<8;++i)constants[94+i/4][i%4]=10.f+i;
    Hr(device->SetVertexShaderConstantF(0,&constants[0][0],96),"shader constants");
    Vertex vertices[4]{};for(unsigned i=0;i<4;++i){vertices[i].size=.8f;vertices[i].uv[0]=float(i%2);vertices[i].uv[1]=float(i/2);}
    IDirect3DSurface9 *target=nullptr,*readback=nullptr;
    Hr(device->GetRenderTarget(0,&target),"target");
    Hr(device->CreateOffscreenPlainSurface(64,64,D3DFMT_X8R8G8B8,D3DPOOL_SYSTEMMEM,&readback,nullptr),"readback");
    auto draw=[&](const Vertex* input,bool correct,bool nesting=false){
        Hr(device->Clear(0,nullptr,D3DCLEAR_TARGET,0xff000000,1,0),"clear");Hr(device->BeginScene(),"begin");
        Hr(device->SetVertexShader(native),"source shader");
        if(correct){WorldSpriteGPU::Scope scope(device);Check(scope.ready,"correction ready");
            if(nesting){WorldSpriteGPU::Scope inner(device);Check(inner.ready,"nested scope");}
            Hr(scope.Finish(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,input,sizeof(Vertex))),"corrected draw");
        }else Hr(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,input,sizeof(Vertex)),"native draw");
        Hr(device->EndScene(),"end");IDirect3DVertexShader9* restored=nullptr;
        Hr(device->GetVertexShader(&restored),"restored shader");Check(restored==native,"shader restored");restored->Release();
        float saved[8]{};device->GetVertexShaderConstantF(94,saved,2);
        Check(!std::memcmp(saved,constants[94],sizeof(saved)),"c94/c95 restored");
        Hr(device->GetRenderTargetData(target,readback),"read pixels");D3DLOCKED_RECT rect{};
        Hr(readback->LockRect(&rect,nullptr,D3DLOCK_READONLY),"lock pixels");std::vector<unsigned char> pixels(64*64*4);
        for(unsigned y=0;y<64;++y)std::memcpy(pixels.data()+y*256,static_cast<unsigned char*>(rect.pBits)+y*rect.Pitch,256);
        readback->UnlockRect();return pixels;
    };
    WorldSpriteGPU::Configure(Read);const auto baseline=draw(vertices,false);
    const auto result=draw(vertices,true,true);Check(result!=baseline,"rotation changes the card");
    Vertex reference[4];std::memcpy(reference,vertices,sizeof(vertices));
    for(auto& v:reference){const float x=(v.uv[0]-.5f),y=(v.uv[1]-.5f)*.625f;
        v.uv[0]=.5f+view.columns[0]*x+view.columns[4]*y;
        v.uv[1]=.5f+(view.columns[1]*x+view.columns[5]*y)/.625f;}
    Check(draw(reference,false)==result,"GPU pixels equal independently rotated native vertices");
    active=false;Check(draw(vertices,true)==baseline,"inactive/auxiliary pass unchanged");
    const auto stats=WorldSpriteGPU::Snapshot();Check(stats.recognized==1&&stats.draws==1&&stats.restored==1&&stats.failed==0&&stats.viewRejected==1,"GPU counters");
    WorldSpriteGPU::Configure(nullptr);readback->Release();target->Release();declaration->Release();pixel->Release();native->Release();device->Release();api->Release();DestroyWindow(window);
    std::puts("SpriteBox GPU shader compilation, real raster comparison, FOV/roll, pass gating, nested draws and state restoration: PASS");
}
