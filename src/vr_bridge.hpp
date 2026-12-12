#pragma once
#include "vr_ipc.hpp"
#include "vr_backend.hpp"
struct IDirect3DDevice9;
struct IDirect3DSurface9;

namespace VRBridge {
using LogCallback=void(*)(const char*);
struct Stats {
    bool requested,running,ready;
    LONG error,submitted,visible,hmdPresent;
    std::uint32_t leftSequence,rightSequence;
    float ipdMeters;
    bool gpuRequested,gpuActive;
    const char* gpuReason="disabled";
    std::uint64_t gpuCopies=0,gpuBusyDrops=0,gpuFailures=0;
    const char* shared9Reason="shared9_disabled";
    std::uint64_t shared9Published=0,shared9Queued=0,shared9Ready=0,shared9Busy=0,shared9EventQueries=0;
    std::uint64_t shared9ProducerBusy=0,shared9ConsumerBusy=0,shared9ProtectedBusy=0;
};
void Initialize(const wchar_t* folder,LogCallback log);
void SetGPUTransport(bool enabled,bool sharedD3D9=true);
bool GPUEnabled();
// -1: use CPU capture, 0: drop without waiting, 1: GPU capture queued.
int PublishGPU(unsigned eyeMask,IDirect3DDevice9* device,IDirect3DSurface9* back,
               const VRIPC::EyeMetadata& metadata,bool stageScenePair=false);
bool FinishScenePair(bool complete);
void ResetGPU();
// Select only with a fully stopped compositor. Auto is resolved by the camera.
bool SetBackend(VRBackend::Kind backend);
bool Stopped();
bool Requested();
void Request(bool enable);
void Tick();
void SetPanelSize(unsigned widthMm,unsigned distanceMm);
bool Ready();
bool EyeConfig(int eye,float* offset,float* fov);
bool Publish(int eye,const VRIPC::EyeMetadata& metadata,const std::uint8_t* pixels,
             std::uint32_t sourceStride=0,bool forceOpaque=false,bool stageScenePair=false);
bool PublishCpuScenePair(const VRIPC::EyeMetadata& left,const VRIPC::EyeMetadata& right,
                         const std::uint8_t* leftPixels,const std::uint8_t* rightPixels,std::uint32_t sourceStride);
Stats Snapshot();
}
