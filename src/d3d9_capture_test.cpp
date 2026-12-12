// COM fixture exercises the real capture implementation without a GPU/window.
#include "d3d9_capture.cpp"
#include "frame_copy.hpp"
#include <cassert>
#include <array>
#include <cstdio>
#include <memory>

namespace {
struct Surface {
    void** vtable{};
    D3DSURFACE_DESC desc{};
    std::vector<std::uint8_t> bytes;
    int pitch{};bool locked{};unsigned releases{};
};
struct Device {void** vtable{};};
struct Swap {void** vtable{};IDirect3DDevice9* device{};};
std::array<void*,10> swapTable{};
bool missingDevice=false,nestedPresent=false;
HRESULT fixturePresentResult=S_OK,observedPresentResult=E_PENDING;
unsigned boundaries=0,forwardedPresents=0,forwardedResets=0;
std::array<void*,17> surfaceTable{};
std::array<void*,119> deviceTable{};
Surface back{},systemMemory{};
std::vector<std::unique_ptr<Surface>> renderTargets;
struct StretchCall {Surface* source;Surface* target;D3DTEXTUREFILTERTYPE filter;};
std::vector<StretchCall> stretchCalls;
unsigned stretches{},reads{},creates{},callbacks{};
unsigned probeQueries{},probeTextures{};
bool refuseDirect{},dropCallback{},callbackBorrowed{};
HRESULT readFailure=S_OK,unlockFailure=S_OK,stretchFailure=S_OK,createFailure=S_OK;
HRESULT linearScaleFailure=S_OK,pointScaleFailure=S_OK;
std::vector<std::uint8_t> received;
Surface* From(IDirect3DSurface9* p){return reinterpret_cast<Surface*>(p);}
IDirect3DSurface9* Interface(Surface& p){return reinterpret_cast<IDirect3DSurface9*>(&p);}
void Setup(Surface& p,UINT width,UINT height,D3DFORMAT format){
    p={};p.vtable=surfaceTable.data();p.desc.Width=width;p.desc.Height=height;
    p.desc.Format=format;p.desc.MultiSampleType=D3DMULTISAMPLE_NONE;
    p.pitch=width*D3D9Capture::BytesPerPixel(format)+5;
    p.bytes.resize(std::size_t(p.pitch)*height,0x55);
}
ULONG STDMETHODCALLTYPE SurfaceRelease(IDirect3DSurface9* p){assert(!From(p)->locked);return ++From(p)->releases;}
HRESULT STDMETHODCALLTYPE Description(IDirect3DSurface9* p,D3DSURFACE_DESC* desc){*desc=From(p)->desc;return S_OK;}
HRESULT STDMETHODCALLTYPE Lock(IDirect3DSurface9* p,D3DLOCKED_RECT* lock,const RECT*,DWORD flags){
    auto& s=*From(p);assert(!s.locked&&flags==D3DLOCK_READONLY);s.locked=true;
    lock->pBits=s.bytes.data();lock->Pitch=s.pitch;return S_OK;
}
HRESULT STDMETHODCALLTYPE Unlock(IDirect3DSurface9* p){assert(From(p)->locked);From(p)->locked=false;return unlockFailure;}
HRESULT STDMETHODCALLTYPE CreateRT(IDirect3DDevice9*,UINT w,UINT h,D3DFORMAT f,D3DMULTISAMPLE_TYPE ms,DWORD,BOOL,IDirect3DSurface9** out,HANDLE*){
    assert(ms==D3DMULTISAMPLE_NONE);++creates;
    if(FAILED(createFailure))return createFailure;
    auto surface=std::make_unique<Surface>();Setup(*surface,w,h,f);*out=Interface(*surface);
    renderTargets.push_back(std::move(surface));return S_OK;
}
HRESULT STDMETHODCALLTYPE CreateSystem(IDirect3DDevice9*,UINT w,UINT h,D3DFORMAT f,D3DPOOL pool,IDirect3DSurface9** out,HANDLE*){
    assert(pool==D3DPOOL_SYSTEMMEM);Setup(systemMemory,w,h,f);*out=Interface(systemMemory);return S_OK;
}
void Copy(Surface& dst,const Surface& src){
    for(unsigned y=0;y<dst.desc.Height;++y){
        for(unsigned x=0;x<dst.desc.Width;++x){
            const unsigned sx=x*src.desc.Width/dst.desc.Width,sy=y*src.desc.Height/dst.desc.Height;
            const unsigned size=D3D9Capture::BytesPerPixel(src.desc.Format);
            std::memcpy(dst.bytes.data()+y*dst.pitch+x*size,src.bytes.data()+sy*src.pitch+sx*size,size);
        }
    }
}
HRESULT STDMETHODCALLTYPE Read(IDirect3DDevice9*,IDirect3DSurface9* src,IDirect3DSurface9* dst){
    ++reads;if(FAILED(readFailure))return readFailure;
    if(refuseDirect&&From(src)==&back)return D3DERR_INVALIDCALL;
    assert(From(src)->desc.MultiSampleType==D3DMULTISAMPLE_NONE);
    assert(From(src)->desc.Width==From(dst)->desc.Width&&From(src)->desc.Height==From(dst)->desc.Height);
    assert(From(src)->desc.Format==From(dst)->desc.Format);Copy(*From(dst),*From(src));return S_OK;
}
HRESULT STDMETHODCALLTYPE Stretch(IDirect3DDevice9*,IDirect3DSurface9* src,const RECT*,IDirect3DSurface9* dst,const RECT*,D3DTEXTUREFILTERTYPE filter){
    ++stretches;stretchCalls.push_back({From(src),From(dst),filter});
    assert(From(src)->desc.Format==From(dst)->desc.Format);
    assert(From(dst)->desc.MultiSampleType==D3DMULTISAMPLE_NONE);
    // Model the D3D9 restriction that triggered the real white-HMD failure:
    // multisample resolve may not resize or filter the source.
    if(From(src)->desc.MultiSampleType!=D3DMULTISAMPLE_NONE){
        assert(From(src)->desc.Width==From(dst)->desc.Width&&From(src)->desc.Height==From(dst)->desc.Height);
        assert(filter==D3DTEXF_NONE);
    }
    if(FAILED(stretchFailure))return stretchFailure;
    const bool scaled=From(src)->desc.Width!=From(dst)->desc.Width||From(src)->desc.Height!=From(dst)->desc.Height;
    if(scaled&&filter==D3DTEXF_LINEAR&&FAILED(linearScaleFailure))return linearScaleFailure;
    if(scaled&&filter==D3DTEXF_POINT&&FAILED(pointScaleFailure))return pointScaleFailure;
    Copy(*From(dst),*From(src));return S_OK;
}
bool Receive(const std::uint8_t* data,bool opaque,std::uint32_t w,std::uint32_t h,std::uint32_t stride,std::uint64_t,std::uint32_t tick,void*){
    ++callbacks;callbackBorrowed=opaque;
    assert(GetTickCount()-tick<1000);if(opaque)assert(systemMemory.locked);
    received.resize(std::size_t(w)*h*4);assert(FrameCopy::BGRA(received.data(),data,w,h,stride,opaque));
    return !dropCallback;
}
ULONG STDMETHODCALLTYPE DeviceRelease(IDirect3DDevice9*){return 1;}
ULONG STDMETHODCALLTYPE SwapRelease(IDirect3DSwapChain9*){return 1;}
HRESULT STDMETHODCALLTYPE GetDevice(IDirect3DSwapChain9* swap,IDirect3DDevice9** out){*out=missingDevice?nullptr:reinterpret_cast<Swap*>(swap)->device;return missingDevice?D3DERR_DEVICELOST:S_OK;}
HRESULT STDMETHODCALLTYPE DeviceBack(IDirect3DDevice9*,UINT chain,UINT index,D3DBACKBUFFER_TYPE,IDirect3DSurface9** out){assert(chain==0&&index==0);*out=Interface(back);return S_OK;}
HRESULT STDMETHODCALLTYPE SwapBack(IDirect3DSwapChain9*,UINT index,D3DBACKBUFFER_TYPE,IDirect3DSurface9** out){assert(index==0);*out=Interface(back);return S_OK;}
HRESULT STDMETHODCALLTYPE PresentDevice(IDirect3DDevice9*,const RECT*,const RECT*,HWND,const RGNDATA*){++forwardedPresents;return fixturePresentResult;}
HRESULT STDMETHODCALLTYPE PresentSwap(IDirect3DSwapChain9* swap,const RECT*,const RECT*,HWND,const RGNDATA*,DWORD){
    ++forwardedPresents;
    if(nestedPresent)D3D9Capture::DevicePresentHook(reinterpret_cast<Swap*>(swap)->device,nullptr,nullptr,nullptr,nullptr);
    return S_OK;
}
HRESULT STDMETHODCALLTYPE ResetDevice(IDirect3DDevice9*,D3DPRESENT_PARAMETERS*){++forwardedResets;return S_OK;}
HRESULT STDMETHODCALLTYPE ProbeQuery(IDirect3DDevice9*,REFIID,void** out){++probeQueries;*out=nullptr;return E_NOINTERFACE;}
HRESULT STDMETHODCALLTYPE ProbeTexture(IDirect3DDevice9*,UINT w,UINT h,UINT levels,DWORD usage,D3DFORMAT format,D3DPOOL pool,IDirect3DTexture9** out,HANDLE* shared){
    assert(w==16&&h==16&&levels==1&&usage==D3DUSAGE_RENDERTARGET&&format==D3DFMT_A8R8G8B8&&pool==D3DPOOL_DEFAULT);
    ++probeTextures;*out=nullptr;*shared=nullptr;return D3DERR_INVALIDCALL;
}
void Boundary(void*){++boundaries;}
}
int main(){
    surfaceTable[2]=reinterpret_cast<void*>(&SurfaceRelease);
    surfaceTable[12]=reinterpret_cast<void*>(&Description);surfaceTable[13]=reinterpret_cast<void*>(&Lock);surfaceTable[14]=reinterpret_cast<void*>(&Unlock);
    deviceTable[28]=reinterpret_cast<void*>(&CreateRT);deviceTable[32]=reinterpret_cast<void*>(&Read);
    deviceTable[34]=reinterpret_cast<void*>(&Stretch);deviceTable[36]=reinterpret_cast<void*>(&CreateSystem);
    Device device{deviceTable.data()};auto* dev=reinterpret_cast<IDirect3DDevice9*>(&device);
    D3D9Capture::callback=Receive;
    Setup(back,3,2,D3DFMT_X8R8G8B8);
    back.bytes={1,2,3,0,4,5,6,127,7,8,9,1,0x55,0x55,0x55,0x55,0x55,
                10,11,12,0,13,14,15,0,16,17,18,0,0x55,0x55,0x55,0x55,0x55};
    const auto original=back.bytes;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert(stretches==0&&reads==1&&creates==0&&callbackBorrowed&&!systemMemory.locked);
    const std::vector<std::uint8_t> expected{1,2,3,255,4,5,6,255,7,8,9,255,10,11,12,255,13,14,15,255,16,17,18,255};
    assert(received==expected&&back.bytes==original);
    D3D9Capture::SetFastPath(false);
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert(stretches==1&&creates==1&&!callbackBorrowed&&received==expected);
    D3D9Capture::ReleaseResources();D3D9Capture::SetFastPath(true);
    refuseDirect=true;reads=stretches=0;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert(reads==2&&stretches==1);
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert(reads==3&&stretches==2); // refusal is cached, no repeated failed call
    D3D9Capture::ReleaseResources();refuseDirect=false;
    reads=stretches=0;back.desc.MultiSampleType=D3DMULTISAMPLE_2_SAMPLES;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert(reads==1&&stretches==1&&received==expected);
    D3D9Capture::ReleaseResources();back.desc.MultiSampleType=D3DMULTISAMPLE_NONE;
    readFailure=D3DERR_DEVICELOST;const auto calls=callbacks;
    assert(D3D9Capture::Capture(dev,Interface(back))==D3DERR_DEVICELOST&&callbacks==calls);
    D3D9Capture::AfterPresent(D3DERR_DEVICELOST);assert(!D3D9Capture::systemSurface&&!D3D9Capture::resolveSurface);
    readFailure=S_OK;dropCallback=true;const auto drops=D3D9Capture::callbackDrops.load();
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert(D3D9Capture::callbackDrops==drops+1&&!systemMemory.locked);dropCallback=false;
    unlockFailure=D3DERR_INVALIDCALL;
    assert(D3D9Capture::Capture(dev,Interface(back))==D3DERR_INVALIDCALL&&!systemMemory.locked);
    unlockFailure=S_OK;D3D9Capture::ReleaseResources();
    // Legacy colour conversion remains available and yields the same BGRA sink.
    Setup(back,1,1,D3DFMT_R5G6B5);back.bytes[0]=0;back.bytes[1]=0xf8;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert((received==std::vector<std::uint8_t>{0,0,255,255})&&!callbackBorrowed);
    D3D9Capture::ReleaseResources();
    // Higher-resolution images fit the transport without scaling. MSAA is
    // resolved once at the native dimensions; 4K non-MSAA uses direct readback.
    {
        Setup(back,2560,1600,D3DFMT_X8R8G8B8);back.desc.MultiSampleType=D3DMULTISAMPLE_8_SAMPLES;
        stretchCalls.clear();reads=0;
        assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
        assert(stretchCalls.size()==1&&reads==1&&stretchCalls[0].filter==D3DTEXF_NONE);
        assert(stretchCalls[0].source==&back&&!D3D9Capture::multisampleResolveSurface);
        assert(stretchCalls[0].target->desc.Width==2560&&stretchCalls[0].target->desc.Height==1600);
        assert(received.size()==2560u*1600*4&&received.front()==0x55&&received.back()==255);
        const auto nativeStats=D3D9Capture::Snapshot();
        assert(nativeStats.width==2560&&nativeStats.height==1600);
        auto* nativeResolve=From(D3D9Capture::resolveSurface);
        Setup(back,3840,2160,D3DFMT_X8R8G8B8);stretchCalls.clear();reads=0;
        assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
        assert(reads==1&&stretchCalls.empty()&&nativeResolve->releases==1);
        assert(received.size()==3840u*2160*4&&callbackBorrowed&&!D3D9Capture::multisampleResolveSurface);
        const auto fourKStats=D3D9Capture::Snapshot();
        assert(fourKStats.sourceWidth==3840&&fourKStats.sourceHeight==2160&&fourKStats.width==3840&&fourKStats.height==2160);
        D3D9Capture::ReleaseResources();
    }
    // Deliberately exceed the transport limit with thin synthetic surfaces.
    // This keeps oversized resolve/filter coverage without huge allocations.
    Setup(back,24576,48,D3DFMT_X8R8G8B8);back.desc.MultiSampleType=D3DMULTISAMPLE_8_SAMPLES;
    stretchCalls.clear();reads=0;
    const auto sourceBytes=back.bytes;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert(stretchCalls.size()==2&&reads==1);
    const auto firstResolve=stretchCalls[0],scaledCopy=stretchCalls[1];
    assert(firstResolve.source==&back&&firstResolve.target==scaledCopy.source);
    assert(firstResolve.target->desc.Width==24576&&firstResolve.target->desc.Height==48);
    assert(firstResolve.filter==D3DTEXF_NONE&&scaledCopy.filter==D3DTEXF_LINEAR);
    assert(scaledCopy.target->desc.Width==4096&&scaledCopy.target->desc.Height==8);
    assert(received.size()==4096u*8*4&&received.front()==0x55&&received.back()==255);
    assert(back.bytes==sourceBytes&&back.desc.MultiSampleType==D3DMULTISAMPLE_8_SAMPLES);
    auto stats=D3D9Capture::Snapshot();
    assert(stats.sourceWidth==24576&&stats.sourceHeight==48&&stats.sourceFormat==D3DFMT_X8R8G8B8);
    assert(stats.sourceMultisample==D3DMULTISAMPLE_8_SAMPLES&&stats.width==4096&&stats.height==8);
    const auto allocations=creates;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK&&creates==allocations); // all three surfaces reused
    auto* oldIntermediate=From(D3D9Capture::multisampleResolveSurface);
    auto* oldScaled=From(D3D9Capture::resolveSurface);
    Setup(back,16384,32,D3DFMT_X8R8G8B8);back.desc.MultiSampleType=D3DMULTISAMPLE_2_SAMPLES;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert(oldIntermediate->releases==1&&oldScaled->releases==1);
    oldIntermediate=From(D3D9Capture::multisampleResolveSurface);oldScaled=From(D3D9Capture::resolveSurface);
    // Both source sizes yield 4096x8. Cache identity must include source size.
    Setup(back,24576,48,D3DFMT_X8R8G8B8);back.desc.MultiSampleType=D3DMULTISAMPLE_2_SAMPLES;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert(oldIntermediate->releases==1&&oldScaled->releases==1);
    assert(From(D3D9Capture::multisampleResolveSurface)->desc.Width==24576);
    oldIntermediate=From(D3D9Capture::multisampleResolveSurface);
    // Returning to non-MSAA leaves only the scaling target and releases the
    // full-size resolve, including when the output size does not change.
    back.desc.MultiSampleType=D3DMULTISAMPLE_NONE;stretchCalls.clear();
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert(stretchCalls.size()==1&&!D3D9Capture::multisampleResolveSurface&&oldIntermediate->releases==1);
    back.desc.MultiSampleType=D3DMULTISAMPLE_4_SAMPLES;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    oldIntermediate=From(D3D9Capture::multisampleResolveSurface);
    back.desc.MultiSampleQuality=1;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK&&oldIntermediate->releases==1);
    oldIntermediate=From(D3D9Capture::multisampleResolveSurface);
    Setup(back,24576,48,D3DFMT_R5G6B5);back.desc.MultiSampleType=D3DMULTISAMPLE_4_SAMPLES;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK&&oldIntermediate->releases==1);
    assert(From(D3D9Capture::multisampleResolveSurface)->desc.Format==D3DFMT_R5G6B5&&!callbackBorrowed);
    const auto published=callbacks;stretchFailure=D3DERR_DEVICELOST;
    assert(D3D9Capture::Capture(dev,Interface(back))==D3DERR_DEVICELOST&&callbacks==published);
    stretchFailure=S_OK;
    D3D9Capture::ReleaseResources();createFailure=D3DERR_OUTOFVIDEOMEMORY;
    assert(D3D9Capture::Capture(dev,Interface(back))==D3DERR_OUTOFVIDEOMEMORY&&callbacks==published);
    createFailure=S_OK;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK&&callbacks==published+1);
    oldIntermediate=From(D3D9Capture::multisampleResolveSurface);
    oldScaled=From(D3D9Capture::resolveSurface);
    D3D9Capture::AfterPresent(D3DERR_DEVICELOST);
    assert(!D3D9Capture::multisampleResolveSurface&&oldIntermediate->releases==1&&oldScaled->releases==1);
    D3D9Capture::ReleaseResources();
    // Limited filter support is independent of resolution and MSAA support.
    // Retry only the scaled copy, cache a successful point path, and retain
    // the same opaque pixels without changing the game's source surface.
    Setup(back,16384,32,D3DFMT_X8R8G8B8);
    linearScaleFailure=D3DERR_INVALIDCALL;stretchCalls.clear();reads=0;
    const auto unscaledBytes=back.bytes;
    auto fallbackBefore=callbacks;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK&&callbacks==fallbackBefore+1);
    assert(stretchCalls.size()==2&&stretchCalls[0].filter==D3DTEXF_LINEAR&&stretchCalls[1].filter==D3DTEXF_POINT);
    assert(D3D9Capture::pointScale&&reads==1&&received.size()==4096u*8*4);
    assert(received.front()==0x55&&received[2]==0x55&&received.back()==255&&back.bytes==unscaledBytes);
    stretchCalls.clear();
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert(stretchCalls.size()==1&&stretchCalls[0].filter==D3DTEXF_POINT);
    Device otherDevice{deviceTable.data()};auto* other=reinterpret_cast<IDirect3DDevice9*>(&otherDevice);
    linearScaleFailure=S_OK;stretchCalls.clear();
    assert(D3D9Capture::Capture(other,Interface(back))==S_OK);
    assert(stretchCalls.size()==1&&stretchCalls[0].filter==D3DTEXF_LINEAR&&!D3D9Capture::pointScale);
    // A new source resets discovery. MSAA is resolved exactly once before
    // either scale attempt; fallback never tries to filter a multisample RT.
    Setup(back,24576,48,D3DFMT_X8R8G8B8);back.desc.MultiSampleType=D3DMULTISAMPLE_2_SAMPLES;
    linearScaleFailure=D3DERR_NOTAVAILABLE;stretchCalls.clear();reads=0;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert(stretchCalls.size()==3&&reads==1);
    assert(stretchCalls[0].filter==D3DTEXF_NONE&&stretchCalls[1].filter==D3DTEXF_LINEAR&&stretchCalls[2].filter==D3DTEXF_POINT);
    assert(stretchCalls[0].target==stretchCalls[1].source&&stretchCalls[1].source==stretchCalls[2].source);
    assert(D3D9Capture::pointScale&&received.size()==4096u*8*4&&received.front()==0x55&&received.back()==255);
    stretchCalls.clear();
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    assert(stretchCalls.size()==2&&stretchCalls[0].filter==D3DTEXF_NONE&&stretchCalls[1].filter==D3DTEXF_POINT);
    D3D9Capture::ReleaseResources();assert(!D3D9Capture::pointScale);
    // Failed point retry is not cached; lost-device and memory failures do
    // not trigger another scale attempt or publish an incomplete frame.
    Setup(back,16384,32,D3DFMT_X8R8G8B8);
    pointScaleFailure=D3DERR_INVALIDCALL;stretchCalls.clear();fallbackBefore=callbacks;
    assert(D3D9Capture::Capture(dev,Interface(back))==D3DERR_INVALIDCALL&&callbacks==fallbackBefore);
    assert(stretchCalls.size()==2&&!D3D9Capture::pointScale);
    pointScaleFailure=D3DERR_DEVICELOST;stretchCalls.clear();reads=0;
    assert(D3D9Capture::Capture(dev,Interface(back))==D3DERR_DEVICELOST&&callbacks==fallbackBefore);
    assert(stretchCalls.size()==2&&reads==0&&!D3D9Capture::pointScale);
    pointScaleFailure=S_OK;linearScaleFailure=D3DERR_DEVICELOST;stretchCalls.clear();
    assert(D3D9Capture::Capture(dev,Interface(back))==D3DERR_DEVICELOST&&callbacks==fallbackBefore);
    assert(stretchCalls.size()==1&&!D3D9Capture::pointScale);
    linearScaleFailure=D3DERR_OUTOFVIDEOMEMORY;stretchCalls.clear();
    assert(D3D9Capture::Capture(dev,Interface(back))==D3DERR_OUTOFVIDEOMEMORY&&callbacks==fallbackBefore);
    assert(stretchCalls.size()==1&&!D3D9Capture::pointScale);
    linearScaleFailure=S_OK;stretchCalls.clear();
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK&&callbacks==fallbackBefore+1);
    assert(stretchCalls.size()==1&&stretchCalls[0].filter==D3DTEXF_LINEAR&&!D3D9Capture::pointScale);
    D3D9Capture::ReleaseResources();
    Setup(back,3,2,D3DFMT_X8R8G8B8);back.desc.MultiSampleType=D3DMULTISAMPLE_2_SAMPLES;
    stretchFailure=D3DERR_INVALIDCALL;stretchCalls.clear();fallbackBefore=callbacks;
    assert(D3D9Capture::Capture(dev,Interface(back))==D3DERR_INVALIDCALL&&callbacks==fallbackBefore);
    assert(stretchCalls.size()==1&&stretchCalls[0].filter==D3DTEXF_NONE&&!D3D9Capture::pointScale);
    stretchFailure=S_OK;D3D9Capture::ReleaseResources();
    deviceTable[2]=reinterpret_cast<void*>(&DeviceRelease);deviceTable[18]=reinterpret_cast<void*>(&DeviceBack);
    swapTable[2]=reinterpret_cast<void*>(&SwapRelease);swapTable[5]=reinterpret_cast<void*>(&SwapBack);swapTable[8]=reinterpret_cast<void*>(&GetDevice);
    Device replacement{deviceTable.data()};auto* next=reinterpret_cast<IDirect3DDevice9*>(&replacement);
    Swap additional{swapTable.data(),dev},nextChain{swapTable.data(),next};
    auto* swap=reinterpret_cast<IDirect3DSwapChain9*>(&additional);
    auto* nextSwap=reinterpret_cast<IDirect3DSwapChain9*>(&nextChain);
    D3D9Capture::enabled=true;D3D9Capture::boundaryCallback=Boundary;
    D3D9Capture::originalDevicePresent=PresentDevice;D3D9Capture::originalSwapPresent=PresentSwap;D3D9Capture::originalReset=ResetDevice;
    D3D9Capture::SetFrameTiming(true);
    Setup(back,3,2,D3DFMT_X8R8G8B8);const auto before=callbacks;
    D3D9Capture::SwapPresentHook(swap,nullptr,nullptr,nullptr,nullptr,0);
    assert(callbacks==before+1&&boundaries==1&&forwardedPresents==1);
    D3D9Capture::DevicePresentHook(dev,nullptr,nullptr,nullptr,nullptr);
    assert(callbacks==before+2&&boundaries==2);
    auto timing=D3D9Capture::Snapshot().framePacing;
    assert(timing.waits==2&&timing.intervals==1);
    Setup(back,16384,32,D3DFMT_X8R8G8B8);back.desc.MultiSampleType=D3DMULTISAMPLE_2_SAMPLES;
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK);
    oldIntermediate=From(D3D9Capture::multisampleResolveSurface);
    Setup(back,3,2,D3DFMT_X8R8G8B8);
    const auto replacementBefore=callbacks;
    D3D9Capture::SwapPresentHook(nextSwap,nullptr,nullptr,nullptr,nullptr,0);
    assert(callbacks==replacementBefore+1&&boundaries==3&&D3D9Capture::sourceChanges==1&&oldIntermediate->releases==1);
    nestedPresent=true;
    D3D9Capture::SwapPresentHook(nextSwap,nullptr,nullptr,nullptr,nullptr,0);
    assert(callbacks==replacementBefore+2&&boundaries==4&&forwardedPresents==5);
    nestedPresent=false;missingDevice=true;
    timing=D3D9Capture::Snapshot().framePacing;
    assert(timing.waits==4&&timing.intervals==3); // Nested forwarding is not another frame.
    const auto failures=D3D9Capture::failures.load();
    D3D9Capture::SwapPresentHook(nextSwap,nullptr,nullptr,nullptr,nullptr,0);
    assert(callbacks==replacementBefore+2&&boundaries==5&&D3D9Capture::failures==failures+1);
    missingDevice=false;
    D3D9Capture::SwapPresentHook(nextSwap,nullptr,nullptr,nullptr,nullptr,0);
    assert(callbacks==replacementBefore+3&&boundaries==6); // failure does not freeze the next camera frame
    D3D9Capture::enabled=false;
    D3D9Capture::SwapPresentHook(nextSwap,nullptr,nullptr,nullptr,nullptr,0);
    assert(callbacks==replacementBefore+3&&boundaries==7&&forwardedPresents==8);
    Setup(back,16384,32,D3DFMT_X8R8G8B8);back.desc.MultiSampleType=D3DMULTISAMPLE_2_SAMPLES;
    linearScaleFailure=D3DERR_INVALIDCALL;
    assert(D3D9Capture::Capture(next,Interface(back))==S_OK);
    assert(D3D9Capture::pointScale);
    oldIntermediate=From(D3D9Capture::multisampleResolveSurface);oldScaled=From(D3D9Capture::resolveSurface);
    D3D9Capture::ResetHook(next,nullptr);
    assert(!D3D9Capture::systemSurface&&!D3D9Capture::multisampleResolveSurface&&!D3D9Capture::resolveSurface);
    assert(oldIntermediate->releases==1&&oldScaled->releases==1);
    assert(forwardedResets==1);
    assert(D3D9Capture::Snapshot().framePacing.waits==0);
    D3D9Capture::SetFrameTiming(false);
    assert(!D3D9Capture::pointScale);
    linearScaleFailure=S_OK;stretchCalls.clear();
    assert(D3D9Capture::Capture(next,Interface(back))==S_OK);
    assert(stretchCalls.size()==2&&stretchCalls[0].filter==D3DTEXF_NONE&&stretchCalls[1].filter==D3DTEXF_LINEAR);
    D3D9Capture::ReleaseResources();
    // Probe failures are research results, never capture failures. Disabled
    // probing must not touch any device methods or change the CPU pixels.
    deviceTable[0]=reinterpret_cast<void*>(&ProbeQuery);deviceTable[23]=reinterpret_cast<void*>(&ProbeTexture);
    Setup(back,3,2,D3DFMT_X8R8G8B8);D3D9Capture::SetGPUInteropProbe(false);
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK&&probeQueries==0&&probeTextures==0);
    const auto probePixels=received;
    D3D9Capture::SetGPUInteropProbe(true);
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK&&received==probePixels&&probeTextures==1);
    auto probe=D3D9Capture::Snapshot().gpuInteropProbe;
    assert(probe.attempted&&probe.attempts==1&&!probe.supported&&!probe.sharedHandle);
    assert(probe.query9Ex==E_NOINTERFACE&&probe.createShared==D3DERR_INVALIDCALL&&probe.openShared==E_PENDING);
    assert(!std::strcmp(GPUInteropProbe::Reason(probe),"shared_texture_creation_failed"));
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK&&probeTextures==1); // once per device
    assert(D3D9Capture::Capture(next,Interface(back))==S_OK&&probeTextures==2);
    D3D9Capture::ResetHook(next,nullptr);
    assert(D3D9Capture::Capture(next,Interface(back))==S_OK&&probeTextures==3); // reset rearms
    D3D9Capture::SetGPUInteropProbe(false);
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK&&probeTextures==3&&received==probePixels);
    // A research left-eye Present must still capture and advance the camera
    // boundary, then the right-eye Present reaches the native implementation.
    D3D9Capture::enabled=true; // This COM fixture does not install real hooks.
    const auto pairCallbacks=callbacks,pairBoundaries=boundaries,pairNative=forwardedPresents;
    D3D9Capture::SetPresentPolicy(+[](void*){return false;});
    assert(D3D9Capture::SwapPresentHook(swap,nullptr,nullptr,nullptr,nullptr,0)==S_OK);
    assert(callbacks==pairCallbacks+1&&boundaries==pairBoundaries+1&&forwardedPresents==pairNative);
    D3D9Capture::SetPresentPolicy(+[](void*){return true;});
    assert(D3D9Capture::DevicePresentHook(dev,nullptr,nullptr,nullptr,nullptr)==S_OK);
    assert(callbacks==pairCallbacks+2&&boundaries==pairBoundaries+2&&forwardedPresents==pairNative+1);
    fixturePresentResult=D3DERR_DEVICELOST;
    D3D9Capture::SetPresentPolicy(+[](void*){return true;},+[](std::int32_t result,void*){observedPresentResult=result;});
    assert(D3D9Capture::DevicePresentHook(dev,nullptr,nullptr,nullptr,nullptr)==D3DERR_DEVICELOST&&observedPresentResult==D3DERR_DEVICELOST);
    fixturePresentResult=S_OK;
    D3D9Capture::SetPresentPolicy(nullptr);
    assert(D3D9Capture::Capture(dev,Interface(back))==S_OK&&D3D9Capture::systemSurface);
    D3D9Capture::SetEnabled(false);
    int gpuReleases=0;D3D9Capture::callbackUser=&gpuReleases;
    D3D9Capture::SetGPUCallbacks(nullptr,+[](void* user){++*static_cast<int*>(user);});
    const auto flatPresents=forwardedPresents,flatCaptures=callbacks;
    D3D9Capture::RequestResourceRelease();
    assert(D3D9Capture::SwapPresentHook(swap,nullptr,nullptr,nullptr,nullptr,0)==S_OK);
    assert(gpuReleases==1&&!D3D9Capture::systemSurface&&callbacks==flatCaptures&&forwardedPresents==flatPresents+1);
    D3D9Capture::DevicePresentHook(dev,nullptr,nullptr,nullptr,nullptr);
    assert(gpuReleases==1&&forwardedPresents==flatPresents+2);
    D3D9Capture::SetGPUCallbacks(nullptr,nullptr);D3D9Capture::callbackUser=nullptr;
    D3D9Capture::ReleaseResources();
    std::puts("D3D9 capture PASS: native 2560x1600 MSAA and 4K readback, two-stage oversized MSAA resolve, cached legal point-filter fallback, GPU failure propagation, source identity/resource recovery, presented chains, device replacement, nested Present, disabled capture, failure boundaries and Reset.");
}
