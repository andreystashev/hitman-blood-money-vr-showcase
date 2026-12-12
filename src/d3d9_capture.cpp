#include "gpu_buffer_profile.hpp"
#include "d3d9_capture.hpp"
#include <windows.h>
#include <d3d9.h>
#include <atomic>
#include <algorithm>
#include <cstring>
#include <vector>
#include "MinHook.h"
#include "cpu_timer.hpp"
#include "frame_metrics.hpp"
#include "capture_sizing.hpp"
#include "pickup_outline.hpp"

namespace D3D9Capture {
namespace {
static_assert(sizeof(void*) == 4, "The game capture DLL must be x86");
using DevicePresent = HRESULT (STDMETHODCALLTYPE *)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using SwapPresent = HRESULT (STDMETHODCALLTYPE *)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);
using DeviceReset = HRESULT (STDMETHODCALLTYPE *)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
DevicePresent originalDevicePresent = nullptr;
SwapPresent originalSwapPresent = nullptr;
DeviceReset originalReset = nullptr;
FrameCallback callback = nullptr;
FrameBoundaryCallback boundaryCallback = nullptr;
OverlayCallback overlayCallback=nullptr;
GPUCallback gpuCallback=nullptr;FrameBoundaryCallback gpuReset=nullptr;
PairedReadbackCallbacks pairedReadback{};
PresentPolicy presentPolicy=nullptr;
PresentResultCallback presentResultCallback=nullptr;
void* callbackUser = nullptr;
std::atomic<bool> installed{false}, enabled{false};
std::atomic<bool> resourceReleaseRequested{false};
std::atomic<bool> fastPath{true};
std::atomic<bool> gpuInteropProbeEnabled{false};
IDirect3DDevice9* gpuProbeDevice=nullptr; // Identity only; guarded by resourceLock.
GPUInteropProbe::Result gpuProbe;
std::atomic<bool> hasSwapHook{false}, hasDeviceHook{false}, hasResetHook{false};
std::atomic<std::uint64_t> presents{0}, swapPresents{0}, devicePresents{0}, resets{0};
std::atomic<std::uint64_t> captured{0}, callbackDrops{0}, failures{0};
std::atomic<std::uint32_t> lastWidth{0}, lastHeight{0};
std::atomic<std::uint32_t> lastSourceWidth{0},lastSourceHeight{0},lastSourceFormat{0},lastSourceMultisample{0};
std::atomic<std::int32_t> lastCaptureResult{S_OK}, lastPresentResult{S_OK}, installResult{S_OK};
std::atomic<std::uint64_t> directReadbacks{0},borrowedFrames{0},timedAttempts{0};
std::atomic<std::uint64_t> pairedReadbacks{0};
std::atomic<std::uint64_t> readbackUs{0},publishUs{0},captureUs{0},captureMaxUs{0};
std::atomic<std::uint64_t> readbackTotalUs{0},publishTotalUs{0},captureTotalUs{0};
FrameMetrics::RateWindow captureRate;
std::atomic<bool> frameTiming{false};
SRWLOCK timingLock=SRWLOCK_INIT;
FramePacing::Window pacing;
DWORD pacingTick=0;
SRWLOCK resourceLock = SRWLOCK_INIT;
thread_local bool insidePresent = false;
// Record the actual presentation source for diagnostics. Hook discovery may
// use another device, and the game may present an additional swapchain.
std::atomic<IDirect3DDevice9*> monitoredDevice{nullptr};
std::atomic<std::uint64_t> sourceChanges{0};
IDirect3DDevice9* resourceDevice = nullptr; // Owned indirectly by the surfaces.
IDirect3DSurface9* resolveSurface = nullptr;
IDirect3DSurface9* multisampleResolveSurface = nullptr;
IDirect3DSurface9* systemSurface = nullptr;
UINT resourceWidth = 0, resourceHeight = 0;
UINT resourceSourceWidth = 0, resourceSourceHeight = 0;
D3DFORMAT resourceFormat = D3DFMT_UNKNOWN;
D3DMULTISAMPLE_TYPE resourceMultisampleType = D3DMULTISAMPLE_NONE;
DWORD resourceMultisampleQuality = 0;
std::vector<std::uint8_t> pixels;
DWORD gpuCaptureSince=0;
bool directReadbackDisabled=false;
bool pointScale=false;

constexpr unsigned PairedSlots=2;
constexpr DWORD MaxPairedReadbackAge=200;
struct PairedSlot {
    IDirect3DSurface9* target=nullptr;
    IDirect3DSurface9* system=nullptr;
    IDirect3DQuery9* ready=nullptr;
    VRIPC::EyeMetadata metadata[2]{};
    DWORD queuedAt=0;
    bool pending=false,confirmed=false,fenced=false;
};
struct PairedSurfaces {
    IDirect3DDevice9* device=nullptr;
    PairedSlot slots[PairedSlots];
    UINT width=0,height=0;
    D3DFORMAT format=D3DFMT_UNKNOWN;
    bool rejected=false,synchronous=false;
    const IDirect3DSurface9* stagedSource=nullptr;
    unsigned staged=PairedSlots,awaitingConfirmation=PairedSlots;
} pairedSurfaces;

struct CaptureTimer {
    const std::uint64_t start=FrameMetrics::Counter();
    std::uint64_t read{},publish{};
    ~CaptureTimer(){
        const auto elapsed=FrameMetrics::Microseconds(start);
        readbackUs=read;publishUs=publish;captureUs=elapsed;
        readbackTotalUs+=read;publishTotalUs+=publish;captureTotalUs+=elapsed;++timedAttempts;
        auto maximum=captureMaxUs.load();
        while(maximum<elapsed&&!captureMaxUs.compare_exchange_weak(maximum,elapsed)){}
    }
};

template<typename T> void Release(T*& object) {
    if (object) { object->Release(); object = nullptr; }
}
void ReleaseSingleReadback() {
    Release(systemSurface);
    Release(resolveSurface);
    Release(multisampleResolveSurface);
    resourceDevice = nullptr;
    resourceWidth = resourceHeight = 0;
    resourceSourceWidth = resourceSourceHeight = 0;
    resourceFormat = D3DFMT_UNKNOWN;
    resourceMultisampleType = D3DMULTISAMPLE_NONE;
    resourceMultisampleQuality = 0;
    directReadbackDisabled=false;
    pointScale=false;
}
void ReleasePairedSlots(){
    for(auto& slot:pairedSurfaces.slots){
        Release(slot.ready);
        Release(slot.system);
        Release(slot.target);
        slot={};
    }
    pairedSurfaces.staged=pairedSurfaces.awaitingConfirmation=PairedSlots;
    pairedSurfaces.stagedSource=nullptr;
}
void ReleaseResources() {
    gpuCaptureSince=0;
    ReleaseSingleReadback();
    ReleasePairedSlots();
    pairedSurfaces={};
}
void ReleaseRequestedResources(){
    if(!resourceReleaseRequested.exchange(false))return;
    AcquireSRWLockExclusive(&resourceLock);
    ReleaseResources();
    if(gpuReset)gpuReset(callbackUser);
    ReleaseSRWLockExclusive(&resourceLock);
}
unsigned BytesPerPixel(D3DFORMAT format) {
    switch (format) {
    case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8:
    case D3DFMT_A8B8G8R8: case D3DFMT_X8B8G8R8: case D3DFMT_A2R10G10B10: return 4;
    case D3DFMT_R5G6B5: case D3DFMT_A1R5G5B5: case D3DFMT_X1R5G5B5: return 2;
    case D3DFMT_R8G8B8: return 3;
    default: return 0;
    }
}
// Normalize every supported backbuffer to opaque BGRA8. Alpha in X8 formats is
// undefined and cannot safely be forwarded to a compositor that blends layers.
void ConvertRow(std::uint8_t* output, const std::uint8_t* input, UINT width, D3DFORMAT format) {
    for (UINT x = 0; x < width; ++x, output += 4) {
        switch (format) {
        case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8:
            output[0] = input[0]; output[1] = input[1]; output[2] = input[2]; input += 4; break;
        case D3DFMT_A8B8G8R8: case D3DFMT_X8B8G8R8:
            output[0] = input[2]; output[1] = input[1]; output[2] = input[0]; input += 4; break;
        case D3DFMT_R8G8B8:
            output[0] = input[0]; output[1] = input[1]; output[2] = input[2]; input += 3; break;
        case D3DFMT_R5G6B5: {
            std::uint16_t value; std::memcpy(&value, input, sizeof(value)); input += 2;
            output[0] = static_cast<std::uint8_t>(((value & 31) * 255 + 15) / 31);
            output[1] = static_cast<std::uint8_t>((((value >> 5) & 63) * 255 + 31) / 63);
            output[2] = static_cast<std::uint8_t>((((value >> 11) & 31) * 255 + 15) / 31);
            break;
        }
        case D3DFMT_A1R5G5B5: case D3DFMT_X1R5G5B5: {
            std::uint16_t value; std::memcpy(&value, input, sizeof(value)); input += 2;
            output[0] = static_cast<std::uint8_t>(((value & 31) * 255 + 15) / 31);
            output[1] = static_cast<std::uint8_t>((((value >> 5) & 31) * 255 + 15) / 31);
            output[2] = static_cast<std::uint8_t>((((value >> 10) & 31) * 255 + 15) / 31);
            break;
        }
        case D3DFMT_A2R10G10B10: {
            std::uint32_t value; std::memcpy(&value, input, sizeof(value)); input += 4;
            output[0] = static_cast<std::uint8_t>(((value & 1023) * 255 + 511) / 1023);
            output[1] = static_cast<std::uint8_t>((((value >> 10) & 1023) * 255 + 511) / 1023);
            output[2] = static_cast<std::uint8_t>((((value >> 20) & 1023) * 255 + 511) / 1023);
            break;
        }
        default: output[0] = output[1] = output[2] = 0; break;
        }
        output[3] = 255;
    }
}
void DiscardPairedImages(){
    pairedSurfaces.staged=pairedSurfaces.awaitingConfirmation=PairedSlots;
    pairedSurfaces.stagedSource=nullptr;
    for(auto& slot:pairedSurfaces.slots)slot.confirmed=false;
}
void NoteGpuCapture(DWORD tick) {
    if(!systemSurface&&!pairedSurfaces.slots[0].target&&!pairedSurfaces.slots[1].target&&pixels.empty())return;
    if(!gpuCaptureSince)gpuCaptureSince=tick;
    if(DWORD(tick-gpuCaptureSince)<2000)return;
    // Negotiating a GPU transport can allocate a 4K CPU fallback. Retire
    // it after a sustained GPU run so transient fallback can still reuse it.
    ReleaseResources();
    std::vector<std::uint8_t>().swap(pixels);
}
bool PublishReadyPairedImage(DWORD now){
    auto& pair=pairedSurfaces;
    PairedSlot* selected=nullptr;
    for(auto& slot:pair.slots){
        if(!slot.pending)continue;
        if(now-slot.queuedAt>=MaxPairedReadbackAge)slot.confirmed=false;
        if(slot.fenced){
            const auto fence=slot.ready->GetData(nullptr,0,0);
            if(fence==S_FALSE)continue;
            if(FAILED(fence)){
                pair.synchronous=true;
                ReleasePairedSlots();
                return false;
            }
        }
        if(!slot.confirmed){slot.pending=false;continue;}
        if(!selected||slot.metadata[1].frameId>selected->metadata[1].frameId)selected=&slot;
    }
    if(!selected)return false;
    D3DLOCKED_RECT lock{};
    const DWORD flags=D3DLOCK_READONLY|(selected->fenced?D3DLOCK_DONOTWAIT:0);
    const auto result=GPUBufferProfile::Timed(GPUBufferProfile::PixelMap,[&](){
        return selected->system->LockRect(&lock,nullptr,flags);
    });
    if(result==D3DERR_WASSTILLDRAWING)return false;
    if(FAILED(result)){
        pair.synchronous=true;
        ReleasePairedSlots();
        return false;
    }
    const auto* pixels=static_cast<const std::uint8_t*>(lock.pBits);
    const bool accepted=pixels&&lock.Pitch>=static_cast<INT>(pair.width*4)&&GPUBufferProfile::Timed(GPUBufferProfile::Publish,[&](){
        return pairedReadback.publish(selected->metadata[0],selected->metadata[1],pixels,
            pixels+std::size_t(lock.Pitch)*pair.height,lock.Pitch);
    });
    if(accepted){++captured;++pairedReadbacks;}
    else ++callbackDrops;
    const auto id=selected->metadata[1].frameId;
    if(FAILED(selected->system->UnlockRect()))pair.rejected=true;
    selected->pending=selected->confirmed=false;
    // A later GPU fence is ordered after the older copy on the same device.
    for(auto& slot:pair.slots)if(slot.pending&&slot.metadata[1].frameId<id)slot.confirmed=false;
    return accepted;
}
bool CapturePaired(IDirect3DDevice9* device,IDirect3DSurface9* source,const D3DSURFACE_DESC& description,
                   DWORD tick,CaptureTimer& timer) {
    if(!pairedReadback.eye||!fastPath.load()||description.MultiSampleType!=D3DMULTISAMPLE_NONE||
       description.Width>VRIPC::kMaxWidth||description.Height>VRIPC::kMaxHeight||
       (description.Format!=D3DFMT_A8R8G8B8&&description.Format!=D3DFMT_X8R8G8B8)){
        DiscardPairedImages();return false;
    }
    const auto eye=pairedReadback.eye();
    if(eye==PairedEye::None){DiscardPairedImages();return false;}
    auto& pair=pairedSurfaces;
    const auto width=description.Width,height=description.Height;
    if(pair.device!=device||pair.width!=width||pair.height!=height||pair.format!=description.Format){
        ReleasePairedSlots();pair={};
        pair.device=device;pair.width=width;pair.height=height;pair.format=description.Format;
        if(eye==PairedEye::Right)return false;
    }
    if(pair.rejected)return false;
    const auto readStart=FrameMetrics::Counter();
    if(eye==PairedEye::Left){
        PublishReadyPairedImage(tick);
        if(pair.rejected)return false;
        pair.staged=PairedSlots;
        for(unsigned i=0;i<(pair.synchronous?1u:PairedSlots);++i)if(!pair.slots[i].pending){pair.staged=i;break;}
        if(pair.staged==PairedSlots){
            if(tick-pair.slots[0].queuedAt<MaxPairedReadbackAge||tick-pair.slots[1].queuedAt<MaxPairedReadbackAge){
                ++callbackDrops;return true;
            }
            // An unavailable event-query implementation must not hold the
            // stream indefinitely. Retry once with synchronous readback.
            ReleasePairedSlots();pair.synchronous=true;pair.staged=0;
        }
        auto& slot=pair.slots[pair.staged];
        if(!slot.target&&FAILED(device->CreateRenderTarget(width,height*2,pair.format,D3DMULTISAMPLE_NONE,0,FALSE,&slot.target,nullptr))){
            pair.rejected=true;return false;
        }
        slot.metadata[0]=slot.metadata[1]={};
        pair.stagedSource=nullptr;
    }else if(pair.staged==PairedSlots||pair.stagedSource!=source){
        pair.staged=PairedSlots;pair.stagedSource=nullptr;return false;
    }
    auto& slot=pair.slots[pair.staged];
    const LONG y=eye==PairedEye::Left?0:static_cast<LONG>(height);
    const RECT area{0,y,static_cast<LONG>(width),y+static_cast<LONG>(height)};
    const auto blit=GPUBufferProfile::Timed(GPUBufferProfile::PairBlit,[&](){
        return device->StretchRect(source,nullptr,slot.target,&area,D3DTEXF_NONE);
    });
    if(FAILED(blit)){pair.rejected=true;return false;}
    timer.read=FrameMetrics::Microseconds(readStart);
    if(eye==PairedEye::Left){
        if(!pairedReadback.stage(eye,width,height,tick,slot.metadata[0]))return false;
        pair.stagedSource=source;
        ++captured;
    }else{
        const auto index=pair.staged;
        pair.staged=PairedSlots;pair.stagedSource=nullptr;
        if(pairedReadback.stage(eye,width,height,tick,slot.metadata[1]))pair.awaitingConfirmation=index;
    }
    lastWidth=width;lastHeight=height;
    return true;
}
HRESULT Capture(IDirect3DDevice9* device, IDirect3DSurface9* backbuffer) {
    if(gpuInteropProbeEnabled.load()&&gpuProbeDevice!=device){
        gpuProbeDevice=device;const auto attempts=gpuProbe.attempts+1;
        gpuProbe=GPUInteropProbe::Run(device);gpuProbe.attempts=attempts;
    }
    CaptureTimer timer;
    // Includes readback/publish in the host's frame age. Previously the tick
    // was taken after blocking readback, hiding that part of the bridge delay.
    const DWORD captureTick=GetTickCount();
    D3DSURFACE_DESC description{};
    HRESULT result = backbuffer->GetDesc(&description);
    if (FAILED(result)) return result;
    lastSourceWidth=description.Width;lastSourceHeight=description.Height;
    lastSourceFormat=description.Format;lastSourceMultisample=description.MultiSampleType;
    if (!description.Width || !description.Height || !BytesPerPixel(description.Format)) return D3DERR_NOTAVAILABLE;
    const auto fitted=CaptureSizing::Fit(description.Width,description.Height);
    const UINT width=fitted.width,height=fitted.height;
    if(gpuCallback){
        const auto start=FrameMetrics::Counter();
        const int gpuResult=gpuCallback(device,backbuffer,description.Width,description.Height,captureTick,callbackUser);
        if(gpuResult>=0){
            DiscardPairedImages();
            timer.publish=FrameMetrics::Microseconds(start);lastWidth=width;lastHeight=height;
            if(gpuResult){
                ++captured;
                NoteGpuCapture(captureTick);
            }else ++callbackDrops;
            return S_OK;
        }
    }
    gpuCaptureSince=0;
    if(CapturePaired(device,backbuffer,description,captureTick,timer))return S_OK;
    // Readback requires a non-multisampled render target and an identically sized,
    // identically formatted system-memory surface. Keep these across frames.
    if (resourceDevice != device || resourceWidth != width || resourceHeight != height ||
        resourceFormat != description.Format || resourceSourceWidth != description.Width ||
        resourceSourceHeight != description.Height || resourceMultisampleType != description.MultiSampleType ||
        resourceMultisampleQuality != description.MultiSampleQuality || !systemSurface) {
        ReleaseSingleReadback();
        result = device->CreateOffscreenPlainSurface(width, height, description.Format,
                                                      D3DPOOL_SYSTEMMEM, &systemSurface, nullptr);
        if (FAILED(result)) { ReleaseSingleReadback(); return result; }
        resourceDevice = device; resourceWidth = width; resourceHeight = height; resourceFormat = description.Format;
        resourceSourceWidth = description.Width; resourceSourceHeight = description.Height;
        resourceMultisampleType = description.MultiSampleType;
        resourceMultisampleQuality = description.MultiSampleQuality;
    }
    const bool scaled=width!=description.Width||height!=description.Height;
    const auto readStart=FrameMetrics::Counter();
    const bool direct=fastPath.load()&&!directReadbackDisabled&&
        description.MultiSampleType==D3DMULTISAMPLE_NONE&&width==description.Width&&height==description.Height;
    result=direct?GPUBufferProfile::Timed(GPUBufferProfile::Readback,[&](){return device->GetRenderTargetData(backbuffer,systemSurface);}):D3DERR_NOTAVAILABLE;
    if(direct&&SUCCEEDED(result))++directReadbacks;
    else {
        // Some wrappers refuse direct backbuffer readback. Fall back once and
        // remember for this device/size/format; Reset re-enables discovery.
        if(direct)directReadbackDisabled=true;
        if(!resolveSurface){
            result=device->CreateRenderTarget(width,height,description.Format,D3DMULTISAMPLE_NONE,
                0,FALSE,&resolveSurface,nullptr);
            if(FAILED(result)){timer.read=FrameMetrics::Microseconds(readStart);return result;}
        }
        auto* source=backbuffer;
        // D3D9 requires an MSAA resolve to preserve the source size. Resolve a
        // large backbuffer first, then scale its non-MSAA copy for readback.
        // Neither operation changes the game's render targets or AA settings.
        if(description.MultiSampleType!=D3DMULTISAMPLE_NONE&&scaled){
            if(!multisampleResolveSurface){
                result=device->CreateRenderTarget(description.Width,description.Height,description.Format,
                    D3DMULTISAMPLE_NONE,0,FALSE,&multisampleResolveSurface,nullptr);
                if(FAILED(result)){timer.read=FrameMetrics::Microseconds(readStart);return result;}
            }
            result=device->StretchRect(backbuffer,nullptr,multisampleResolveSurface,nullptr,D3DTEXF_NONE);
            if(FAILED(result)){timer.read=FrameMetrics::Microseconds(readStart);return result;}
            source=multisampleResolveSurface;
        }
        result = device->StretchRect(source, nullptr, resolveSurface, nullptr,
                                    scaled ? (pointScale?D3DTEXF_POINT:D3DTEXF_LINEAR) : D3DTEXF_NONE);
        // A driver can support readback and point scaling but reject linear
        // filtering for this format. Retry only that compatibility failure,
        // after the full-size MSAA resolve, and cache success for this source.
        // Lost-device/memory failures must propagate without more GPU calls.
        if(scaled&&!pointScale&&(result==D3DERR_INVALIDCALL||result==D3DERR_NOTAVAILABLE)){
            result=device->StretchRect(source,nullptr,resolveSurface,nullptr,D3DTEXF_POINT);
            if(SUCCEEDED(result))pointScale=true;
        }
        if(SUCCEEDED(result))result = GPUBufferProfile::Timed(GPUBufferProfile::Readback,[&](){return device->GetRenderTargetData(resolveSurface, systemSurface);});
    }
    timer.read=FrameMetrics::Microseconds(readStart);
    if (FAILED(result)) return result;
    D3DLOCKED_RECT lock{};
    result = GPUBufferProfile::Timed(GPUBufferProfile::PixelMap,[&](){return systemSurface->LockRect(&lock, nullptr, D3DLOCK_READONLY);});
    // Drivers may defer GPU synchronization until LockRect. Count that wait
    // as readback, otherwise the transport report hides most of its cost.
    timer.read=FrameMetrics::Microseconds(readStart);
    if (FAILED(result)) return result;
    if (!lock.pBits || lock.Pitch < static_cast<INT>(width * BytesPerPixel(description.Format))) {
        systemSurface->UnlockRect(); return D3DERR_INVALIDCALL;
    }
    const auto publishStart=FrameMetrics::Counter();
    if(fastPath.load()&&(description.Format==D3DFMT_A8R8G8B8||description.Format==D3DFMT_X8R8G8B8)) {
        lastWidth=width;lastHeight=height;
        const auto frameId=captured.fetch_add(1)+1;
        ++borrowedFrames;
        const bool accepted=callback(static_cast<const std::uint8_t*>(lock.pBits),true,
            width,height,static_cast<std::uint32_t>(lock.Pitch),frameId,captureTick,callbackUser);
        if(!accepted)++callbackDrops;
        timer.publish=FrameMetrics::Microseconds(publishStart);
        // Sink finished consuming the borrowed surface before UnlockRect.
        return systemSurface->UnlockRect();
    }
    try { pixels.resize(static_cast<std::size_t>(width) * height * 4); }
    catch (...) { systemSurface->UnlockRect(); return E_OUTOFMEMORY; }
    for (UINT y = 0; y < height; ++y) {
        auto* output = pixels.data() + static_cast<std::size_t>(y) * width * 4;
        auto* input = static_cast<const std::uint8_t*>(lock.pBits) + static_cast<std::size_t>(y) * lock.Pitch;
        ConvertRow(output, input, width, description.Format);
    }
    result = systemSurface->UnlockRect();
    if (FAILED(result)) return result;
    lastWidth = width; lastHeight = height;
    const auto frameId = captured.fetch_add(1) + 1;
    if (!callback(pixels.data(), false,width, height, width * 4, frameId, captureTick, callbackUser)) ++callbackDrops;
    timer.publish=FrameMetrics::Microseconds(publishStart);
    return S_OK;
}
void CaptureDevice(IDirect3DDevice9* device, IDirect3DSwapChain9* swapchain) {
    GPUBufferProfile::DeviceFrame<9,IDirect3DDevice9,IDirect3DVertexBuffer9,IDirect3DIndexBuffer9>(device,D3DPOOL_DEFAULT,D3DFMT_INDEX16);
    GPUBufferProfile::Scope bufferCapture(GPUBufferProfile::Capture);
    if (!enabled.load() || !callback) return;
    AcquireSRWLockExclusive(&resourceLock);
    auto* previousDevice=monitoredDevice.exchange(device);
    if(previousDevice&&previousDevice!=device)++sourceChanges;
    IDirect3DSurface9* backbuffer = nullptr;
    HRESULT result = swapchain ? swapchain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &backbuffer)
                               : device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backbuffer);
    if (SUCCEEDED(result) && backbuffer) {
        if(overlayCallback)overlayCallback(device,backbuffer,callbackUser);
        const auto previous=captured.load();
        result = Capture(device, backbuffer);
        captureRate.Observe(GetTickCount(),static_cast<unsigned>(captured.load()-previous));
    }
    else if (SUCCEEDED(result)) result = D3DERR_INVALIDCALL;
    Release(backbuffer);
    lastCaptureResult = result;
    if (FAILED(result)) ++failures;
    ReleaseSRWLockExclusive(&resourceLock);
}
void AfterPresent(HRESULT result) {
    lastPresentResult = result;
    if (result == D3DERR_DEVICELOST || result == D3DERR_DEVICENOTRESET) {
        AcquireSRWLockExclusive(&resourceLock);
        ReleaseResources();
        if(gpuReset)gpuReset(callbackUser);
        ReleaseSRWLockExclusive(&resourceLock);
    }
}
void RecordTiming(std::uint64_t start,std::uint64_t nativeStart,std::uint64_t end){
    if(!start)return;
    AcquireSRWLockExclusive(&timingLock);
    pacing.Observe(FrameMetrics::CounterMicroseconds(start),FrameMetrics::CounterMicroseconds(nativeStart),FrameMetrics::CounterMicroseconds(end));
    pacingTick=GetTickCount();
    ReleaseSRWLockExclusive(&timingLock);
}
HRESULT STDMETHODCALLTYPE DevicePresentHook(IDirect3DDevice9* device, const RECT* source, const RECT* dest,
                                             HWND window, const RGNDATA* dirty) {
    ++devicePresents;
    if (insidePresent) return GPUBufferProfile::Timed(GPUBufferProfile::NativePresent,[&](){return originalDevicePresent(device, source, dest, window, dirty);});
    insidePresent = true; ++presents;
    const auto start=frameTiming.load()?FrameMetrics::Counter():0;
    ReleaseRequestedResources();
    CaptureDevice(device, nullptr);
    const auto nativeStart=start?FrameMetrics::Counter():0;
    HRESULT result = !presentPolicy||presentPolicy(callbackUser)?GPUBufferProfile::Timed(GPUBufferProfile::NativePresent,[&](){return originalDevicePresent(device, source, dest, window, dirty);}):S_OK;
    if(presentResultCallback)presentResultCallback(result,callbackUser);
    if(start)RecordTiming(start,nativeStart,FrameMetrics::Counter());
    if (boundaryCallback) boundaryCallback(callbackUser);
    AfterPresent(result); insidePresent = false;
    return result;
}
HRESULT STDMETHODCALLTYPE SwapPresentHook(IDirect3DSwapChain9* swapchain, const RECT* source, const RECT* dest,
                                           HWND window, const RGNDATA* dirty, DWORD flags) {
    ++swapPresents;
    if (insidePresent) return GPUBufferProfile::Timed(GPUBufferProfile::NativePresent,[&](){return originalSwapPresent(swapchain, source, dest, window, dirty, flags);});
    insidePresent = true; ++presents;
    const auto start=frameTiming.load()?FrameMetrics::Counter():0;
    ReleaseRequestedResources();
    if (enabled.load()) {
        IDirect3DDevice9* device=nullptr;
        const HRESULT getDevice=swapchain->GetDevice(&device);
        if(SUCCEEDED(getDevice)&&device)CaptureDevice(device,swapchain);
        else {lastCaptureResult=FAILED(getDevice)?getDevice:D3DERR_INVALIDCALL;++failures;}
        Release(device);
    }
    const auto nativeStart=start?FrameMetrics::Counter():0;
    HRESULT result = !presentPolicy||presentPolicy(callbackUser)?GPUBufferProfile::Timed(GPUBufferProfile::NativePresent,[&](){return originalSwapPresent(swapchain, source, dest, window, dirty, flags);}):S_OK;
    if(presentResultCallback)presentResultCallback(result,callbackUser);
    if(start)RecordTiming(start,nativeStart,FrameMetrics::Counter());
    if (boundaryCallback) boundaryCallback(callbackUser);
    AfterPresent(result); insidePresent = false;
    return result;
}
HRESULT STDMETHODCALLTYPE ResetHook(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* params) {
    GPUBufferProfile::ResetDevices();
    ++resets;
    AcquireSRWLockExclusive(&timingLock);pacing={};pacingTick=0;ReleaseSRWLockExclusive(&timingLock);
    PickupOutline::shader.Clear();
    // Default-pool surfaces must be released before Reset or Reset fails.
    AcquireSRWLockExclusive(&resourceLock);
    resourceReleaseRequested.exchange(false);
    ReleaseResources();
    if(gpuReset)gpuReset(callbackUser);
    gpuProbeDevice=nullptr;
    ReleaseSRWLockExclusive(&resourceLock);
    return originalReset(device, params);
}
} // namespace

bool FinishPairedReadback(bool complete){
    AcquireSRWLockExclusive(&resourceLock);
    auto& pair=pairedSurfaces;
    const auto index=pair.awaitingConfirmation;
    pair.awaitingConfirmation=PairedSlots;
    bool published=false;
    if(index<PairedSlots&&complete&&enabled.load()){
        auto& slot=pair.slots[index];
        // An interrupted replay only needs the GPU atlas. Allocate a CPU
        // destination once both eyes are confirmed and Present has returned.
        if(!slot.system&&FAILED(pair.device->CreateOffscreenPlainSurface(
            pair.width,pair.height*2,pair.format,D3DPOOL_SYSTEMMEM,&slot.system,nullptr))){
            pair.rejected=true;
            ReleaseSRWLockExclusive(&resourceLock);
            return false;
        }
        if(!pair.synchronous&&!slot.ready&&FAILED(pair.device->CreateQuery(D3DQUERYTYPE_EVENT,&slot.ready)))
            pair.synchronous=true;
        const auto copy=GPUBufferProfile::Timed(GPUBufferProfile::Readback,[&](){
            return pair.device->GetRenderTargetData(slot.target,slot.system);
        });
        if(SUCCEEDED(copy)){
            slot.fenced=!pair.synchronous&&slot.ready&&SUCCEEDED(slot.ready->Issue(D3DISSUE_END));
            if(!slot.fenced)pair.synchronous=true;
            slot.pending=slot.confirmed=true;slot.queuedAt=slot.metadata[1].tick;
            published=PublishReadyPairedImage(GetTickCount());
            if(published)captureRate.Observe(GetTickCount(),1);
        }else pair.rejected=true;
    }
    ReleaseSRWLockExclusive(&resourceLock);
    return published;
}

bool Install(FrameCallback onFrame, void* user, FrameBoundaryCallback onBoundary, IDirect3DDevice9* existingDevice,OverlayCallback overlay) {
    if (installed.load()) return true;
    if (!onFrame) { installResult = E_INVALIDARG; return false; }
    installResult = S_OK;
    HINSTANCE module = GetModuleHandleW(nullptr);
    const wchar_t* className = L"BloodMoneyCameraD3D9Probe";
    bool registered = false;
    HWND window = nullptr;
    IDirect3D9* d3d = nullptr;
    IDirect3DDevice9* device = nullptr;
    IDirect3DSwapChain9* swapchain = nullptr;
    HRESULT result = E_FAIL;
    if (existingDevice) {
        device = existingDevice;
        device->AddRef();
        result = device->GetSwapChain(0, &swapchain);
    } else {
        WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = module; wc.lpszClassName = className;
        registered = RegisterClassW(&wc) != 0;
        if (!registered && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) { installResult = HRESULT_FROM_WIN32(GetLastError()); return false; }
        window = CreateWindowExW(0, className, L"", WS_OVERLAPPED, 0, 0, 16, 16, nullptr, nullptr, module, nullptr);
        if (window) d3d = Direct3DCreate9(D3D_SDK_VERSION);
        if (d3d) {
            D3DPRESENT_PARAMETERS pp{}; pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
            pp.hDeviceWindow = window; pp.BackBufferWidth = pp.BackBufferHeight = 16;
            pp.BackBufferFormat = D3DFMT_UNKNOWN; pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
            result = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window,
                                       D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED,
                                       &pp, &device);
            if (FAILED(result)) result = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_NULLREF, window,
                                                           D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED,
                                                           &pp, &device);
            if (SUCCEEDED(result)) result = device->GetSwapChain(0, &swapchain);
        } else if (!window) result = HRESULT_FROM_WIN32(GetLastError());
    }
    void* targets[3]{};
    bool created[3]{}, queued[3]{};
    if (SUCCEEDED(result) && device && swapchain) {
        auto** deviceTable = *reinterpret_cast<void***>(device);
        auto** swapTable = *reinterpret_cast<void***>(swapchain);
        targets[0] = swapTable[3]; targets[1] = deviceTable[17]; targets[2] = deviceTable[16];
        void* detours[3] = {reinterpret_cast<void*>(&SwapPresentHook), reinterpret_cast<void*>(&DevicePresentHook), reinterpret_cast<void*>(&ResetHook)};
        void** originals[3] = {reinterpret_cast<void**>(&originalSwapPresent), reinterpret_cast<void**>(&originalDevicePresent), reinterpret_cast<void**>(&originalReset)};
        for (int i = 0; i < 3; ++i) {
            MH_STATUS status = MH_CreateHook(targets[i], detours[i], originals[i]);
            if (status != MH_OK) { result = E_FAIL; installResult = static_cast<std::int32_t>(status); break; }
            created[i] = true;
        }
        if (SUCCEEDED(result)) {
            callback = onFrame; callbackUser = user; boundaryCallback = onBoundary;overlayCallback=overlay;
            for (int i = 0; i < 3; ++i) {
                MH_STATUS status = MH_QueueEnableHook(targets[i]);
                if (status != MH_OK) { result = E_FAIL; installResult = static_cast<std::int32_t>(status); break; }
                queued[i] = true;
            }
            if (SUCCEEDED(result)) {
                MH_STATUS status = MH_ApplyQueued();
                if (status != MH_OK) { result = E_FAIL; installResult = static_cast<std::int32_t>(status); }
            }
        }
        if (FAILED(result)) {
            for (int i = 0; i < 3; ++i) {
                if (created[i]) { if (queued[i]) MH_DisableHook(targets[i]); MH_RemoveHook(targets[i]); }
            }
            callback = nullptr; callbackUser = nullptr; boundaryCallback = nullptr;overlayCallback=nullptr;
        }
    }
    Release(swapchain); Release(device); Release(d3d);
    if (window) DestroyWindow(window);
    if (registered) UnregisterClassW(className, module);
    if (FAILED(result)) { if (installResult.load() == S_OK) installResult = result; return false; }
    hasSwapHook = hasDeviceHook = hasResetHook = true;
    installResult = S_OK; installed = true;
    return true;
}
void SetEnabled(bool value) { enabled = value && installed.load(); }
void RequestResourceRelease(){resourceReleaseRequested=true;}
void SetGPUCallbacks(GPUCallback capture,FrameBoundaryCallback reset){if(!installed.load()){gpuCallback=capture;gpuReset=reset;}}
void SetPairedReadback(PairedReadbackCallbacks callbacks){
    if(!installed.load()&&callbacks.eye&&callbacks.stage&&callbacks.publish)pairedReadback=callbacks;
}
void SetPresentPolicy(PresentPolicy policy,PresentResultCallback result){if(!installed.load()){presentPolicy=policy;presentResultCallback=result;}}
std::int32_t PresentAuxiliary(IDirect3DSwapChain9* swapchain){
    const bool previous=insidePresent;
    insidePresent=true;
    const auto result=swapchain->Present(nullptr,nullptr,nullptr,nullptr,0);
    insidePresent=previous;
    return result;
}
void SetFastPath(bool value) {fastPath=value;}
void SetGPUInteropProbe(bool value) {gpuInteropProbeEnabled=value;}
void SetFrameTiming(bool value) {
    if(frameTiming.exchange(value)==value)return;
    AcquireSRWLockExclusive(&timingLock);pacing={};pacingTick=0;ReleaseSRWLockExclusive(&timingLock);
}
Stats Snapshot() {
    AcquireSRWLockShared(&resourceLock);
    const double hz=enabled.load()?captureRate.Hz(GetTickCount()):0;
    const auto probe=gpuProbe;
    ReleaseSRWLockShared(&resourceLock);
    AcquireSRWLockShared(&timingLock);const auto timing=pacing;const auto tick=pacingTick;ReleaseSRWLockShared(&timingLock);
    const auto timingSummary=timing.Snapshot();
    return {installed.load(), enabled.load(), hasSwapHook.load(), hasDeviceHook.load(), hasResetHook.load(),
            presents.load(), swapPresents.load(), devicePresents.load(), resets.load(), captured.load(),
            callbackDrops.load(), failures.load(), lastWidth.load(), lastHeight.load(),
            lastCaptureResult.load(), lastPresentResult.load(), installResult.load(),fastPath.load(),
            directReadbacks.load(),borrowedFrames.load(),timedAttempts.load(),
            readbackUs.load(),publishUs.load(),captureUs.load(),captureMaxUs.load(),
            readbackTotalUs.load(),publishTotalUs.load(),captureTotalUs.load(),hz,
            sourceChanges.load(),reinterpret_cast<std::uintptr_t>(monitoredDevice.load()),
            lastSourceWidth.load(),lastSourceHeight.load(),lastSourceFormat.load(),lastSourceMultisample.load(),
            gpuInteropProbeEnabled.load(),probe,timingSummary,tick?GetTickCount()-tick:0,pairedReadbacks.load()};
}
} // namespace D3D9Capture
