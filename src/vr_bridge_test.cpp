#include "vr_bridge.cpp"
#include <cassert>
#include <memory>
#include <vector>

int main(){
    VRBridge::Initialize(L"C:\\VR",nullptr);
    assert(VRBridge::SetBackend(VRBackend::Kind::OpenXR));
    assert(!std::wcscmp(VRBridge::hostPath,L"C:\\VR\\OpenXRVRHost.exe"));
    assert(!VRBridge::SetBackend(VRBackend::Kind::Auto));
    assert(VRBridge::SetBackend(VRBackend::Kind::Meta));
    assert(!std::wcscmp(VRBridge::hostPath,L"C:\\VR\\MetaVRHost.exe"));
    HANDLE section=nullptr;VRIPC::SharedFrames* shared=nullptr;
    assert(VRIPC::CreateMapping(nullptr,GetCurrentProcessId(),section,shared));
    VRBridge::mapping=shared;VRBridge::requested=true;
    assert(!VRBridge::Stopped());
    assert(!VRBridge::SetBackend(VRBackend::Kind::OpenXR));
    shared->captureEnabled=1;shared->hostReady=1;shared->hostHeartbeatTick=GetTickCount();
    VRBridge::SetGPUTransport(true);assert(VRBridge::GPUEnabled()); // Meta uses the same opt-in producer.
    VRBridge::SetGPUTransport(false);assert(!VRBridge::GPUEnabled());
    VRIPC::EyeMetadata metadata{};
    metadata.width=3;metadata.height=2;metadata.stride=12;metadata.poseValid=VRIPC::kUiFrame;
    std::vector<std::uint8_t> source(32,0x55);
    for(unsigned y=0;y<2;++y)for(unsigned x=0;x<3;++x){
        auto* p=source.data()+y*16+x*4;p[0]=std::uint8_t(x);p[1]=std::uint8_t(y);p[2]=42;p[3]=0;
    }
    const auto original=source;
    assert(VRBridge::Publish(0,metadata,source.data(),16,true));
    assert(shared->eyes[0].sequence==2&&shared->eyes[1].sequence==0&&source==original);
    for(unsigned y=0;y<2;++y)for(unsigned x=0;x<3;++x){
        const auto* p=shared->eyes[0].pixels+(y*3+x)*4;
        assert(p[0]==x&&p[1]==y&&p[2]==42&&p[3]==255);
    }
    assert(shared->eyes[0].metadata.stride==12);
    assert(!VRBridge::Publish(0,metadata,source.data(),11,true)&&shared->eyes[0].sequence==2);
    assert(!VRBridge::Publish(2,metadata,source.data(),16,true));
    std::vector<std::uint8_t> packed(24,0x7f);
    assert(VRBridge::Publish(1,metadata,packed.data())); // original packed ABI
    assert(std::memcmp(shared->eyes[1].pixels,packed.data(),packed.size())==0);
    metadata.poseValid=VRIPC::kContextFrame;
    assert(VRBridge::Publish(1,metadata,packed.data())); // Context remains usable without a head pose/FOV.
    assert(shared->eyes[1].metadata.poseValid==VRIPC::kContextFrame&&shared->eyes[1].sequence==4);
    metadata.poseValid=5;
    assert(!VRBridge::Publish(1,metadata,packed.data())&&shared->eyes[1].sequence==4);
    // Real 4K IPC pixels start in a partial cache line beside metadata. The
    // streaming copy must publish an exact, fully ordered image and retain
    // the source padding and frame identity before making sequence even.
    metadata.width=3840;metadata.height=2160;metadata.stride=3840*4;
    metadata.poseValid=VRIPC::kUiFrame;metadata.frameId=44123;
    const unsigned paddedStride=metadata.stride+7;
    std::vector<std::uint8_t> large(std::size_t(paddedStride)*metadata.height,0x31);
    for(unsigned y=0;y<metadata.height;++y)for(unsigned x=0;x<metadata.width;++x)
        large[std::size_t(y)*paddedStride+x*4+3]=0;
    const auto untouched=large;shared->hostHeartbeatTick=GetTickCount();
    assert(VRBridge::Publish(1,metadata,large.data(),paddedStride,true));
    assert(shared->eyes[1].sequence==6&&shared->eyes[1].metadata.frameId==44123&&
        shared->eyes[1].metadata.width==3840&&shared->eyes[1].metadata.height==2160&&large==untouched);
    for(std::size_t p=0;p<std::size_t(metadata.stride)*metadata.height;++p)
        assert(shared->eyes[1].pixels[p]==(p%4==3?255:0x31));

    VRIPC::EyeMetadata left{},right{};
    left.width=right.width=3;left.height=right.height=2;left.stride=right.stride=12;
    left.frameId=44200;right.frameId=44201;
    left.poseValid=right.poseValid=VRIPC::kSceneFrame;
    for(unsigned i=0;i<4;++i)left.fov[i]=right.fov[i]=1.f;
    shared->hostHeartbeatTick=GetTickCount();
    assert(VRBridge::Publish(0,left,source.data(),16,true,true));
    assert(shared->eyes[0].sequence==2&&shared->eyes[1].sequence==6);
    auto reusedSource=source;
    reusedSource[2]=1;
    assert(VRBridge::Publish(1,right,reusedSource.data(),16,true,true));
    VRBridge::FinishScenePair(true);
    assert(shared->eyes[0].sequence==4&&shared->eyes[1].sequence==8);
    assert(shared->eyes[0].metadata.frameId==left.frameId&&shared->eyes[1].metadata.frameId==right.frameId);
    assert(shared->eyes[0].pixels[2]==42&&shared->eyes[1].pixels[2]==1&&shared->eyes[0].pixels[3]==255);
    left.frameId+=2;right.frameId+=2;
    assert(VRBridge::Publish(0,left,source.data(),16,true,true));
    VRBridge::FinishScenePair(false);
    assert(!VRBridge::Publish(1,right,reusedSource.data(),16,true,true));
    assert(shared->eyes[0].sequence==4&&shared->eyes[1].sequence==8);
    left.width=right.width=metadata.width;left.height=right.height=metadata.height;
    left.stride=right.stride=metadata.stride;
    left.frameId=ScenePair::Stamp+44204;right.frameId=left.frameId+3;
    assert(!VRBridge::PublishCpuScenePair(left,right,large.data(),untouched.data(),paddedStride));
    assert(shared->eyes[0].sequence==4&&shared->eyes[1].sequence==8);
    right.frameId=left.frameId+1;large[0]=0x59;
    assert(VRBridge::PublishCpuScenePair(left,right,large.data(),untouched.data(),paddedStride));
    assert(shared->eyes[0].sequence==6&&shared->eyes[1].sequence==10);
    assert(shared->eyes[0].metadata.frameId==left.frameId&&shared->eyes[1].metadata.frameId==right.frameId);
    assert(shared->eyes[0].pixels[0]==0x59&&shared->eyes[1].pixels[0]==0x31);
    for(const auto& eye:shared->eyes)assert(eye.pixels[3]==255&&eye.pixels[std::size_t(left.stride)*left.height-1]==255);
    shared->shutdown=1;
    assert(!VRBridge::Publish(0,metadata,source.data(),16,true)&&shared->eyes[0].sequence==6);
    VRBridge::requested=false;assert(VRBridge::Stopped());
    shared->hostSubmittedFrames=42;shared->hostError=-6000;shared->hostVisible=1;shared->hostHmdPresent=1;
    VRBridge::bridgeError=-6000;
    assert(VRBridge::SetBackend(VRBackend::Kind::OpenXR));
    const auto reset=VRBridge::Snapshot();
    assert(!reset.ready&&!reset.running&&!reset.requested&&!reset.error&&!reset.submitted&&!reset.visible&&!reset.hmdPresent);
    // Never replace a host while its process handle is still held, including
    // a graceful stop whose process has not exited yet.
    VRBridge::hostProcess=CreateEventW(nullptr,TRUE,FALSE,nullptr);assert(VRBridge::hostProcess);
    assert(!VRBridge::Stopped()&&!VRBridge::SetBackend(VRBackend::Kind::Meta));
    CloseHandle(VRBridge::hostProcess);VRBridge::hostProcess=nullptr;assert(VRBridge::Stopped());
    VRBridge::mapping=nullptr;VRBridge::requested=false;
    UnmapViewOfFile(shared);CloseHandle(section);
    std::puts("Live IPC publication preserves metadata, source rows, alpha and sequences.");
}
