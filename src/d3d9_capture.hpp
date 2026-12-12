#pragma once
#include <cstdint>
#include "gpu_interop_probe.hpp"
#include "frame_pacing.hpp"

namespace VRIPC { struct EyeMetadata; }

struct IDirect3DDevice9;
struct IDirect3DSurface9;
struct IDirect3DSwapChain9;

// Hooks an existing D3D9 game's presentation methods. MinHook must already be
// initialized. No D3D calls occur on the worker thread after Install returns.
namespace D3D9Capture {
// Pixels are borrowed until the synchronous callback returns. Stride may
// include row padding; forceOpaque requests alpha normalization by the sink.
using FrameCallback = bool (*)(const std::uint8_t* bgra, bool forceOpaque,
                              std::uint32_t width, std::uint32_t height,
                              std::uint32_t stride, std::uint64_t frameId,
                              std::uint32_t tick, void* user);
using FrameBoundaryCallback = void (*)(void* user);
using OverlayCallback=void (*)(IDirect3DDevice9*,IDirect3DSurface9*,void* user);
using PresentPolicy=bool (*)(void* user);
using PresentResultCallback=void (*)(std::int32_t result,void* user);
using GPUCallback=int (*)(IDirect3DDevice9*,IDirect3DSurface9*,std::uint32_t,std::uint32_t,std::uint32_t,void*);
enum class PairedEye { None, Left, Right };
struct PairedReadbackCallbacks {
    PairedEye (*eye)();
    bool (*stage)(PairedEye eye,std::uint32_t width,std::uint32_t height,std::uint32_t tick,VRIPC::EyeMetadata& metadata);
    bool (*publish)(const VRIPC::EyeMetadata& left,const VRIPC::EyeMetadata& right,
                    const std::uint8_t* leftPixels,const std::uint8_t* rightPixels,std::uint32_t stride);
};
// Capture two non-MSAA eyes in one transfer. Metadata belongs to the draw
// that queued the pixels, even if the GPU finishes on a later game update.
void SetPairedReadback(PairedReadbackCallbacks callbacks);
bool FinishPairedReadback(bool complete);
// Configure before Install: -1 falls back to pixels, 0 drops, 1 publishes.
void SetGPUCallbacks(GPUCallback capture,FrameBoundaryCallback reset);
// Research-only render reentry: capture/boundary still run when native
// desktop Present is suppressed. Configure before Install; nullptr is baseline.
void SetPresentPolicy(PresentPolicy policy,PresentResultCallback result=nullptr);
std::int32_t PresentAuxiliary(IDirect3DSwapChain9* swapchain);

struct Stats {
    bool installed;
    bool enabled;
    bool swapPresentHook;
    bool devicePresentHook;
    bool resetHook;
    std::uint64_t presents;
    std::uint64_t swapPresents;
    std::uint64_t devicePresents;
    std::uint64_t resets;
    std::uint64_t captured;
    std::uint64_t callbackDrops;
    std::uint64_t failures;
    std::uint32_t width;
    std::uint32_t height;
    std::int32_t lastCaptureResult;
    std::int32_t lastPresentResult;
    std::int32_t installResult;
    bool fastPath;
    std::uint64_t directReadbacks, borrowedFrames, timedAttempts;
    std::uint64_t readbackUs, publishUs, captureUs, captureMaxUs;
    std::uint64_t readbackTotalUs, publishTotalUs, captureTotalUs;
    double captureHz;
    std::uint64_t sourceChanges;
    std::uintptr_t sourceDevice;
    std::uint32_t sourceWidth,sourceHeight,sourceFormat,sourceMultisample;
    bool gpuInteropProbeEnabled;
    GPUInteropProbe::Result gpuInteropProbe;
    FramePacing::Summary framePacing;
    std::uint32_t framePacingAgeMs;
    std::uint64_t pairedReadbacks;
};

// boundary runs once after each top-level Present, including a failed
// capture/Present. It can clear a frame's frozen camera pose for the next frame.
// Prefer the game's live device, especially in exclusive fullscreen: this path
// only retains the existing device and reads its swapchain/vtables. A null
// device uses a hidden temporary device for discovery (useful in standalone tests).
bool Install(FrameCallback callback, void* user, FrameBoundaryCallback boundary = nullptr,
             IDirect3DDevice9* existingDevice = nullptr,OverlayCallback overlay=nullptr);
void SetEnabled(bool enabled);
// Queue release of VR surfaces on the next native Present (or Reset).
void RequestResourceRelease();
void SetFastPath(bool enabled);
// Opt-in capability research only; CPU pixel capture remains the transport.
void SetGPUInteropProbe(bool enabled);
// Follows the live PerformanceLogging switch. No per-frame file writes.
void SetFrameTiming(bool enabled);
Stats Snapshot();
} // namespace D3D9Capture
