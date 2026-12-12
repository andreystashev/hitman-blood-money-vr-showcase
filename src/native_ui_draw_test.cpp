#include "native_ui_draw.cpp"
#include "native_wrist_hud.cpp"
#include <array>
#include <cassert>
#include <cstdio>

namespace {
std::vector<unsigned> releasedTextures;
void __thiscall RecordTextureRelease(void*, unsigned texture) {
    releasedTextures.push_back(texture);
}

void WristMenuResourceLifetime() {
    using namespace NativeWristHud;
    Pass first{};
    first.view.frame = 19;
    auto* widget = reinterpret_cast<void*>(0x1234);
    first.menuFonts[0] = reinterpret_cast<std::uintptr_t>(widget);
    current = &first;
    originalReleaseTexture = RecordTextureRelease;
    QueuedGlyphs::Box boxes[2]{};
    boxes[0][0] = 1.f;
    const QueuedGlyphs::Shape shape{2, 0, boxes};
    const auto* title = Glyphs(19).Copy(&shape);
    ReleaseWidgetTexture(widget, nullptr, 10);
    boxes[0][0] = 3.f;
    const auto* other = Glyphs(19).Copy(&shape);
    ReleaseWidgetTexture(widget, nullptr, 11);
    assert(title && other && title->boxes[0][0] == 1.f && other->boxes[0][0] == 3.f);
    ReleaseWidgetTexture(reinterpret_cast<void*>(0x5678), nullptr, 12);
    RetireWidgetTextures(20);
    assert((releasedTextures == std::vector<unsigned>{12}));
    current = nullptr;
    RetireWidgetTextures(19);
    RetireWidgetTextures(19);
    assert((releasedTextures == std::vector<unsigned>{12, 10, 11}));
    originalReleaseTexture = nullptr;
}
void WristInventoryCaptionPlacement(){
    using namespace NativeWristHud;
    const PixelRect menu{200,95,315,220};
    const PixelRect caption{100,80,240,120};
    assert(ActionMenuOffsetX(menu,caption,500,8)==48.f);
    assert(ActionMenuOffsetX({200,95,315,110},caption,500,8)==48.f);
    assert(ActionMenuOffsetX(menu,{296,80,400,120},500,8)==-27.f);
    assert(ActionMenuOffsetX(menu,{20,80,90,120},500,8)==0.f);
    assert(ActionMenuOffsetX(menu,{100,231,240,271},500,8)==0.f);
    assert(ActionMenuOffsetX(menu,{},500,8)==0.f);
    // The caption stays at its anchor if neither side fits the combined stereo bounds.
    assert(ActionMenuOffsetX({40,112,380,168},{125,140,285,170},420,8)==0.f);
}

void WristCaptionAtlas(){
    using namespace NativeWristHud;
    constexpr unsigned spriteHandle=0x9f87;
    constexpr auto tableRva=NativeInventoryMesh::Detail::PrimitiveTableRva;
    auto* image=static_cast<unsigned char*>(VirtualAlloc(nullptr,tableRva+0xa000*4,
        MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    assert(image);
    const auto base=reinterpret_cast<std::uintptr_t>(image);
    GameAddress::Select(GameProfile::Kind::Legacy,base);
    exe=base;
    std::uint16_t holder[]{0,2,2049};
    const auto pointer=reinterpret_cast<std::uintptr_t>(holder);
    std::memcpy(image+tableRva+spriteHandle*4,&pointer,sizeof(pointer));
    assert(CaptionAtlasSlot(spriteHandle)==1);
    const SpriteBox glyph{0,0,0,.125f,.25f,.75f,.5f};
    assert((CaptionUv(glyph,0)==std::array<float,2>{.125f,.5f}));
    assert((CaptionUv(glyph,3)==std::array<float,2>{.25f,.75f}));
    holder[1]=1;
    assert(!CaptionAtlasSlot(spriteHandle)&&!CaptionAtlasSlot(0xa000));
    GameAddress::Select(GameProfile::Kind::Legacy,0);
    exe=0;
    VirtualFree(image,0,MEM_RELEASE);
}

void WristMenuSteamLayout() {
    using namespace NativeWristHud;
    auto* image = static_cast<unsigned char*>(VirtualAlloc(nullptr, 0x150000,
        MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    assert(image);
    exe = reinterpret_cast<std::uintptr_t>(image);
    GameAddress::Select(GameProfile::Kind::SteamPacked, exe);
    assert(At(BitmapTableRva) == exe + 0x37F094);
    assert(At(WeaponDisplayTableRva) == exe + 0x3A066C);
    const auto steamSystemSlot = static_cast<std::uint32_t>(exe + 0x41F820);
    const auto legacySystemSlot = static_cast<std::uint32_t>(exe + 0x420820);
    unsigned char expected[]{0x51,0xA1,0,0,0,0,0x8B,0x88,0xB8,0,0,0};
    auto* entry = image + 0x14F420;
    std::memcpy(entry, expected, sizeof(expected));
    std::memcpy(entry + 2, &legacySystemSlot, sizeof(legacySystemSlot));
    assert(!ReleaseTextureEntry());
    std::memcpy(entry + 2, &steamSystemSlot, sizeof(steamSystemSlot));
    assert(ReleaseTextureEntry());
    entry[8] ^= 1;
    assert(!ReleaseTextureEntry());
    GameAddress::Select(GameProfile::Kind::Legacy, 0);
    exe = 0;
    VirtualFree(image, 0, MEM_RELEASE);
}

// Instruction fixture read from the supported game's real vs_1_1 shader.
// Compiler comments are deliberately omitted; production matches instructions.
const std::vector<std::uint32_t> nativeCode{
    0xfffe0101,0x1f,0x80000000,0x900f0000,0x1f,0x8000000a,0x900f0001,
    0x1f,0x80000005,0x900f0002,0x9,0xc0010000,0x90e40000,0xa0e40000,
    0x9,0xc0020000,0x90e40000,0xa0e40001,0x9,0xc0040000,0x90e40000,0xa0e40002,
    0x9,0xc0080000,0x90e40000,0xa0e40003,0x4,0xc00f0001,0x91aa0000,0xa0550004,
    0xa0000004,0x1,0xd00f0000,0x90e40001,0x1,0xe0030000,0x90e40002,
    0x1,0xe0030001,0x90e40002,0xffff};
std::array<void*,119> deviceTable{};std::array<void*,5> shaderTable{};
std::array<void*,17> surfaceTable{};
struct Surface {void** table=surfaceTable.data();};Surface back,offscreen;
struct Shader {void** table=shaderTable.data();unsigned refs=1;std::vector<std::uint32_t> code=nativeCode;};
struct Device {void** table=deviceTable.data();Shader* shader=nullptr;float rows[20]{};DWORD states[256]{};};
bool ui=true,expectCorrected=true,nested=false,onBackbuffer=true;
bool suppressHud=false;
HRESULT drawResult=S_OK;unsigned draws=0;bool readFail=false,setFail=false;
UIPlane::View view{};
float nativeMatrix[16]{};
bool MockView(NativeUIDraw::View& output){output.plane=view;output.suppress=suppressHud;std::memcpy(output.nativeProjection,nativeMatrix,64);return ui;}
ULONG STDMETHODCALLTYPE SurfaceRelease(IDirect3DSurface9*){return 1;}
HRESULT STDMETHODCALLTYPE SurfaceDescription(IDirect3DSurface9*,D3DSURFACE_DESC* out){
    *out={};
    out->Format=D3DFMT_X8R8G8B8;
    return S_OK;
}
HRESULT STDMETHODCALLTYPE TargetGet(IDirect3DDevice9*,DWORD index,IDirect3DSurface9** output){
    assert(index==0);*output=reinterpret_cast<IDirect3DSurface9*>(onBackbuffer?&back:&offscreen);return S_OK;
}
HRESULT STDMETHODCALLTYPE BackGet(IDirect3DDevice9*,UINT chain,UINT index,D3DBACKBUFFER_TYPE type,IDirect3DSurface9** output){
    assert(chain==0&&index==0&&type==D3DBACKBUFFER_TYPE_MONO);*output=reinterpret_cast<IDirect3DSurface9*>(&back);return S_OK;
}
ULONG STDMETHODCALLTYPE AddRef(IDirect3DVertexShader9* p){return ++reinterpret_cast<Shader*>(p)->refs;}
ULONG STDMETHODCALLTYPE Release(IDirect3DVertexShader9* p){return --reinterpret_cast<Shader*>(p)->refs;}
HRESULT STDMETHODCALLTYPE Function(IDirect3DVertexShader9* p,void* output,UINT* bytes){
    auto& code=reinterpret_cast<Shader*>(p)->code;
    if(output){assert(*bytes==code.size()*4);std::memcpy(output,code.data(),*bytes);}
    *bytes=static_cast<UINT>(code.size()*4);return S_OK;
}
HRESULT STDMETHODCALLTYPE ShaderGet(IDirect3DDevice9* p,IDirect3DVertexShader9** output){
    auto* shader=reinterpret_cast<Device*>(p)->shader;*output=reinterpret_cast<IDirect3DVertexShader9*>(shader);
    if(shader)++shader->refs;return S_OK;
}
HRESULT STDMETHODCALLTYPE ConstantsGet(IDirect3DDevice9* p,UINT first,float* output,UINT count){
    assert(first==0&&count==4);if(readFail)return E_FAIL;
    std::memcpy(output,reinterpret_cast<Device*>(p)->rows,64);return S_OK;
}
HRESULT STDMETHODCALLTYPE ConstantsSet(IDirect3DDevice9* p,UINT first,const float* input,UINT count){
    assert(first==0&&count==2);if(setFail){setFail=false;return E_FAIL;}
    std::memcpy(reinterpret_cast<Device*>(p)->rows,input,32);return S_OK;
}
bool inspectMagazine=false;
HRESULT STDMETHODCALLTYPE StateGet(IDirect3DDevice9* p,D3DRENDERSTATETYPE key,DWORD* value){
    *value=reinterpret_cast<Device*>(p)->states[key];return S_OK;
}
HRESULT STDMETHODCALLTYPE StateSet(IDirect3DDevice9* p,D3DRENDERSTATETYPE key,DWORD value){
    reinterpret_cast<Device*>(p)->states[key]=value;return S_OK;
}
void InspectDraw(IDirect3DDevice9* p) {
    ++draws;const auto& rows=reinterpret_cast<Device*>(p)->rows;
    if(inspectMagazine){
        const auto& states=reinterpret_cast<Device*>(p)->states;
        assert(states[D3DRS_CULLMODE]==D3DCULL_NONE&&states[D3DRS_ZENABLE]==D3DZB_TRUE&&
            states[D3DRS_ZWRITEENABLE]==TRUE&&states[D3DRS_ALPHABLENDENABLE]==FALSE);
    }
    if(expectCorrected) {
        // Native plane centre is v0=(0,0,10,1). Recover its common X/Y from
        // the actual c0/c1 used during the forwarded GPU call, not a CPU copy.
        const float x=(rows[2]*10+rows[3])/10,y=(rows[6]*10+rows[7])/10;
        const auto* f=view.fov;const float d=view.distance+view.eye[2];
        const float px=view.eye[0]+((x*(f[0]+f[1])-(f[0]-f[1]))*.5f)*d;
        const float py=view.eye[1]+((y*(f[2]+f[3])-(f[3]-f[2]))*.5f)*d;
        assert(std::fabs(px)<1e-5f&&std::fabs(py)<1e-5f);
        assert(std::fabs(rows[0]-2.414213657f)>.1f);
    }else assert(rows[0]==2.414213657f&&rows[2]==0&&rows[5]==3.862741709f);
    assert(rows[10]==1&&rows[11]==-5&&rows[14]==1&&rows[15]==0&&rows[16]==2); // Depth/W/fog untouched.
}
HRESULT STDMETHODCALLTYPE Primitive(IDirect3DDevice9* p,D3DPRIMITIVETYPE type,UINT start,UINT n){
    assert(type==D3DPT_TRIANGLELIST&&start==7&&n==2);InspectDraw(p);return drawResult;
}
HRESULT STDMETHODCALLTYPE Indexed(IDirect3DDevice9* p,D3DPRIMITIVETYPE type,INT base,UINT min,UINT n,UINT start,UINT count){
    assert(type==D3DPT_TRIANGLELIST&&base==-3&&min==2&&n==6&&start==4&&count==2);InspectDraw(p);return drawResult;
}
HRESULT STDMETHODCALLTYPE UP(IDirect3DDevice9* p,D3DPRIMITIVETYPE type,UINT count,const void* vertices,UINT stride){
    assert(type==D3DPT_TRIANGLELIST&&count==2&&vertices==reinterpret_cast<void*>(123)&&stride==24);InspectDraw(p);
    if(nested)assert(NativeUIDraw::PrimitiveHook(p,type,7,2)==drawResult);return drawResult;
}
HRESULT STDMETHODCALLTYPE IndexedUP(IDirect3DDevice9* p,D3DPRIMITIVETYPE type,UINT min,UINT n,UINT count,const void* indices,D3DFORMAT format,const void* vertices,UINT stride){
    assert(type==D3DPT_TRIANGLELIST&&min==2&&n==6&&count==2&&indices==reinterpret_cast<void*>(456)&&
        format==D3DFMT_INDEX16&&vertices==reinterpret_cast<void*>(123)&&stride==24);InspectDraw(p);return drawResult;
}
}
int main(){
    WristMenuSteamLayout();
    WristMenuResourceLifetime();
    WristInventoryCaptionPlacement();
    WristCaptionAtlas();
    using namespace NativeUIDraw;
    assert(KnownProgram(nativeCode,HudShader));auto otherCode=nativeCode;otherCode[13]^=1;assert(!KnownProgram(otherCode,HudShader));
    auto annotated=nativeCode;annotated.insert(annotated.begin()+1,{0x0001fffe,0x12345678});assert(KnownProgram(annotated,HudShader));
    annotated[1]=0x7ffffffe;assert(!KnownProgram(annotated,HudShader));
    deviceTable[93]=reinterpret_cast<void*>(&ShaderGet);deviceTable[95]=reinterpret_cast<void*>(&ConstantsGet);
    deviceTable[94]=reinterpret_cast<void*>(&ConstantsSet);shaderTable[1]=reinterpret_cast<void*>(&AddRef);
    deviceTable[38]=reinterpret_cast<void*>(&TargetGet);deviceTable[18]=reinterpret_cast<void*>(&BackGet);
    surfaceTable[2]=reinterpret_cast<void*>(&SurfaceRelease);
    surfaceTable[12]=reinterpret_cast<void*>(&SurfaceDescription);
    shaderTable[2]=reinterpret_cast<void*>(&Release);shaderTable[4]=reinterpret_cast<void*>(&Function);
    Shader shader,foreign;foreign.code=otherCode;Device device;device.shader=&shader;
    const float nativeRows[20]{2.414213657f,0,0,0,0,3.862741709f,0,0,0,0,1,-5,0,0,1,0,2,.000333333f,0,0};
    std::memcpy(device.rows,nativeRows,sizeof(nativeRows));auto* p=reinterpret_cast<IDirect3DDevice9*>(&device);
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)nativeMatrix[r*4+c]=nativeRows[c*4+r];
    sourceDevice=p;viewReader=MockView;originalPrimitive=Primitive;originalIndexed=Indexed;originalUP=UP;originalIndexedUP=IndexedUP;
    view.width=2.4f;view.distance=2.5f;view.aspect=.625f;
    for(unsigned eye=0;eye<2;++eye) {
        const float f[2][4]{{1.4f,.8f,1.1f,.9f},{.85f,1.45f,1,1.2f}};
        std::memcpy(view.fov,f[eye],sizeof(view.fov));view.eye[0]=eye?.0315f:-.0315f;
        assert(PrimitiveHook(p,D3DPT_TRIANGLELIST,7,2)==S_OK);
        assert(IndexedHook(p,D3DPT_TRIANGLELIST,-3,2,6,4,2)==S_OK);
        assert(UPHook(p,D3DPT_TRIANGLELIST,2,reinterpret_cast<void*>(123),24)==S_OK);
        assert(IndexedUPHook(p,D3DPT_TRIANGLELIST,2,6,2,reinterpret_cast<void*>(456),D3DFMT_INDEX16,reinterpret_cast<void*>(123),24)==S_OK);
        assert(std::memcmp(device.rows,nativeRows,sizeof(nativeRows))==0);
    }
    nested=true;assert(UPHook(p,D3DPT_TRIANGLELIST,2,reinterpret_cast<void*>(123),24)==S_OK);nested=false;
    drawResult=E_FAIL;assert(PrimitiveHook(p,D3DPT_TRIANGLELIST,7,2)==E_FAIL);drawResult=S_OK;
    assert(std::memcmp(device.rows,nativeRows,sizeof(nativeRows))==0);
    expectCorrected=false;ui=false;assert(PrimitiveHook(p,D3DPT_TRIANGLELIST,7,2)==S_OK);ui=true;
    // The running game draws HUD into a scene target before copying it to the
    // swapchain. Surface identity must not suppress a verified HUD projection.
    onBackbuffer=false;expectCorrected=true;assert(PrimitiveHook(p,D3DPT_TRIANGLELIST,7,2)==S_OK);expectCorrected=false;
    nativeMatrix[0]*=2;assert(PrimitiveHook(p,D3DPT_TRIANGLELIST,7,2)==S_OK);nativeMatrix[0]*=.5f;
    device.shader=&foreign;assert(PrimitiveHook(p,D3DPT_TRIANGLELIST,7,2)==S_OK);device.shader=&shader;onBackbuffer=true;
    readFail=true;assert(PrimitiveHook(p,D3DPT_TRIANGLELIST,7,2)==S_OK);readFail=false;
    setFail=true;assert(PrimitiveHook(p,D3DPT_TRIANGLELIST,7,2)==S_OK);
    assert(std::memcmp(device.rows,nativeRows,sizeof(nativeRows))==0);
    const auto stats=Snapshot();assert(stats.corrected==11&&stats.restored==11&&stats.failed==2&&stats.unsupported==1&&stats.projectionRejected==1);
    suppressHud=true;const auto beforeSuppression=draws;
    assert(PrimitiveHook(p,D3DPT_TRIANGLELIST,7,2)==S_OK);
    assert(IndexedHook(p,D3DPT_TRIANGLELIST,-3,2,6,4,2)==S_OK);
    assert(UPHook(p,D3DPT_TRIANGLELIST,2,reinterpret_cast<void*>(123),24)==S_OK);
    assert(IndexedUPHook(p,D3DPT_TRIANGLELIST,2,6,2,reinterpret_cast<void*>(456),D3DFMT_INDEX16,reinterpret_cast<void*>(123),24)==S_OK);
    assert(draws==beforeSuppression&&Snapshot().suppressed==4&&std::memcmp(device.rows,nativeRows,sizeof(nativeRows))==0);
    // The same shader also occurs in other render passes. Suppression must
    // retain foreign projections and foreign shaders, never hide the world.
    nativeMatrix[0]*=2;assert(PrimitiveHook(p,D3DPT_TRIANGLELIST,7,2)==S_OK);nativeMatrix[0]*=.5f;
    device.shader=&foreign;assert(PrimitiveHook(p,D3DPT_TRIANGLELIST,7,2)==S_OK);device.shader=&shader;
    assert(draws==beforeSuppression+2&&Snapshot().suppressed==4);suppressHud=false;
    shaderCache.shader->Release();shaderCache.shader=nullptr;sourceDevice=nullptr;viewReader=nullptr;
    assert(shader.refs==1&&foreign.refs==1&&drawDepth==0&&draws==19);
    sourceDevice=p;ui=false;
    deviceTable[57]=reinterpret_cast<void*>(&StateSet);deviceTable[58]=reinterpret_cast<void*>(&StateGet);
    device.states[D3DRS_COLORWRITEENABLE]=15;
    device.states[D3DRS_CULLMODE]=D3DCULL_CW;
    device.states[D3DRS_ALPHABLENDENABLE]=TRUE;
    device.states[D3DRS_SRCBLEND]=D3DBLEND_SRCALPHA;
    device.states[D3DRS_DESTBLEND]=D3DBLEND_INVSRCALPHA;
    DWORD saved[256];std::memcpy(saved,device.states,sizeof(saved));
    magazineReader.store(+[](std::uintptr_t instance){return instance==314?MagazineDraw::Opaque:MagazineDraw::Other;});
    {
        PickupOutlineNative::Scope draw(0,314);
        inspectMagazine=true;
        assert(IndexedHook(p,D3DPT_TRIANGLELIST,-3,2,6,4,2)==S_OK);
        inspectMagazine=false;
    }
    assert(Snapshot().opaqueMagazineDraws==1&&!std::memcmp(saved,device.states,sizeof(saved)));
    magazineReader=nullptr;sourceDevice=nullptr;
    std::puts("Native UI GPU draw: native shader, both eyes, scene-target HUD, restoration, and independent queued wrist glyphs PASS");
}
