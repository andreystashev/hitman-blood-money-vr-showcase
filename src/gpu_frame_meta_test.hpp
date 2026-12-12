#pragma once
// Production Meta reader/upload oracle with real D3D9On12/D3D12/D3D11 work.
// Only the LibOVR swapchain-index/commit callbacks are fixtures; no HMD needed.
#include "gpu_frame_producer.hpp"
#include <dxgi1_4.h>

namespace MetaGPUFixture {
ovrResult OVR_CDECL Index(ovrSession,ovrTextureSwapChain,int* index){*index=0;return ovrSuccess;}
ovrResult OVR_CDECL Commit(ovrSession,ovrTextureSwapChain){return ovrSuccess;}
unsigned Color(unsigned frame,unsigned corner){return 0xff000000u|((frame*17+corner*31)&255u)|(((frame*29+corner*11)&255u)<<8)|(((frame*7+corner*47)&255u)<<16);}
void Run(bool direct){
    struct Native {HMODULE p=LoadLibraryExW(L"d3d9.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);~Native(){if(p)FreeLibrary(p);}} native;
    assert(native.p);
    const auto create=reinterpret_cast<IDirect3D9*(WINAPI*)(UINT,Args9On12*,UINT)>(GetProcAddress(native.p,"Direct3DCreate9On12"));
    assert(create);Args9On12 args{};args.enable=TRUE;
    GPUFrame::Object<IDirect3D9> api;api.p=create(D3D_SDK_VERSION,&args,1);assert(api.p);
    struct HiddenWindow {HWND p=CreateWindowExW(0,L"STATIC",L"Meta GPU fixture",WS_POPUP,0,0,96,64,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);~HiddenWindow(){if(p)DestroyWindow(p);}} window;
    assert(window.p);D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.hDeviceWindow=window.p;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
    pp.BackBufferWidth=96;pp.BackBufferHeight=64;pp.BackBufferFormat=D3DFMT_A8R8G8B8;pp.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
    GPUFrame::Object<IDirect3DDevice9> game;
    assert(SUCCEEDED(api->CreateDevice(0,D3DDEVTYPE_HAL,window.p,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_FPU_PRESERVE|D3DCREATE_NOWINDOWCHANGES,&pp,game.Put())));
    GPUFrame::Object<Device9On12> bridge;GPUFrame::Object<ID3D12Device> d12;
    assert(SUCCEEDED(game->QueryInterface(iid9on12,reinterpret_cast<void**>(bridge.Put()))));
    assert(SUCCEEDED(bridge->GetD3D12Device(__uuidof(ID3D12Device),reinterpret_cast<void**>(d12.Put()))));
    GPUFrame::Object<IDXGIFactory4> factory;GPUFrame::Object<IDXGIAdapter1> adapter;
    assert(SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory4),reinterpret_cast<void**>(factory.Put()))));
    assert(SUCCEEDED(factory->EnumAdapterByLuid(d12->GetAdapterLuid(),__uuidof(IDXGIAdapter1),reinterpret_cast<void**>(adapter.Put()))));
    MetaRenderer renderer;D3D_FEATURE_LEVEL level{};
    assert(SUCCEEDED(D3D11CreateDevice(adapter.p,D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&renderer.device,&level,&renderer.context)));
    renderer.chainIndex=Index;renderer.commitChain=Commit;
    GPUFrame::Producer producer;assert(producer.Open(GetCurrentProcessId()));
    {
        GPUFrame::Consumer consumer;assert(consumer.Open(GetCurrentProcessId(),renderer.device,renderer.context,true,direct));
        VRIPCFixture frames;CapturedEye eyes[2];bool changed[2]{};
        GPUFrame::Object<IDirect3DSurface9> back;
        assert(SUCCEEDED(game->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,back.Put())));
        GPUFrame::Object<ID3D11Texture2D> target,staging;
        std::shared_ptr<GPUFrame::ImageLease> oldLease;
        unsigned epoch=1,verified=0;
        auto resetEpoch=[&](){for(auto& eye:frames.shared->eyes){eye.sequence=0;eye.transportEpoch=epoch;}};
        resetEpoch();
        for(unsigned frame=1;frame<=12;++frame){
            if(frame==4||frame==8||frame==11){
                producer.Invalidate();back.Reset();pp.BackBufferWidth=frame==4?2560:frame==8?3840:96;pp.BackBufferHeight=frame==4?1600:frame==8?2160:64;
                assert(SUCCEEDED(game->Reset(&pp))&&SUCCEEDED(game->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,back.Put())));
                ++epoch;resetEpoch();
            }
            const unsigned width=pp.BackBufferWidth,height=pp.BackBufferHeight;
            if(renderer.width!=width||renderer.height!=height){
                renderer.CloseChains();D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
                desc.Format=DXGI_FORMAT_B8G8R8A8_TYPELESS;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
                assert(SUCCEEDED(renderer.device->CreateTexture2D(&desc,nullptr,target.Put())));
                target->AddRef();renderer.textures[0]={target.p};renderer.width=width;renderer.height=height;
                desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                assert(SUCCEEDED(renderer.device->CreateTexture2D(&desc,nullptr,staging.Put())));
            }
            for(unsigned corner=0;corner<4;++corner){
                D3DRECT rect{LONG(corner%2?width/2:0),LONG(corner>=2?height/2:0),LONG(corner%2?width:width/2),LONG(corner>=2?height:height/2)};
                assert(SUCCEEDED(game->Clear(1,&rect,D3DCLEAR_TARGET,Color(frame,corner)&0x00ffffffu,1,0)));
            }
            VRIPC::EyeMetadata meta{};meta.width=width;meta.height=height;meta.stride=width*4;meta.frameId=frame;meta.tick=GetTickCount();meta.headOrientation[3]=1;
            meta.poseValid=frame%3?VRIPC::kSceneFrame:VRIPC::kUiFrame;for(auto& f:meta.fov)f=1;
            const unsigned mask=frame%3?1u<<(frame%2):3,side=mask==2?1:0;
            unsigned selected=0;
            if(frame==6){
                ++epoch;resetEpoch();
            }else{
                if(frame==7){++epoch;resetEpoch();}
                const DWORD begin=GetTickCount();GPUFrame::PublishResult result;
                do{consumer.Tick();result=producer.Try(game.p,back.p,mask,meta,epoch,selected);assert(GetTickCount()-begin<5000);if(result!=GPUFrame::PublishResult::Published)Sleep(1);}while(result!=GPUFrame::PublishResult::Published);
            }
            for(unsigned eye=0;eye<2;++eye)if(mask&(1u<<eye)){
                auto& out=frames.shared->eyes[eye];InterlockedIncrement(&out.sequence);out.metadata=meta;out.transportEpoch=epoch;
                out.transport=frame==6?VRIPC::kCPU:VRIPC::kGPU;out.gpuSlot=selected;
                if(frame==6){auto* cpu=frames.Eye(eye,size_t(width)*height*4);
                    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){const auto color=Color(frame,(y>=height/2?2:0)+(x>=width/2?1:0));std::memcpy(cpu->pixels+(size_t(y)*width+x)*4,&color,4);}}
                MemoryBarrier();InterlockedIncrement(&out.sequence);
            }
            const DWORD begin=GetTickCount();
            do{ReadEyes(*frames.shared,eyes,0,changed,&consumer);assert(GetTickCount()-begin<5000);if(eyes[side].metadata.frameId!=frame)Sleep(1);}while(eyes[side].metadata.frameId!=frame);
            auto& image=eyes[side];ovrPosef pose{};pose.Orientation.w=1;
            assert(renderer.Upload(0,image.pixels.data(),width*4,pose,{1,1,1,1},image.gpuTexture.get(),image.gpuLease));
            renderer.context->CopyResource(staging.p,target.p);D3D11_MAPPED_SUBRESOURCE pixels{};
            assert(SUCCEEDED(renderer.context->Map(staging.p,0,D3D11_MAP_READ,0,&pixels)));
            bool exact=true;for(unsigned y=0;y<height;++y){const auto* row=reinterpret_cast<const unsigned*>(static_cast<const unsigned char*>(pixels.pData)+size_t(y)*pixels.RowPitch);
                for(unsigned x=0;x<width;++x)exact&=row[x]==Color(frame,(y>=height/2?2:0)+(x>=width/2?1:0));}
            renderer.context->Unmap(staging.p,0);assert(exact);++verified;
            if(direct&&frame==2)oldLease=image.gpuLease;
            if(direct&&frame==4){assert(oldLease&&oldLease->generation!=image.gpuLease->generation);oldLease.reset();assert(GPUFrame::Atomic(consumer.shared->slots[image.gpuLease->slotIndex].state)==GPUFrame::Reading);}
        }
        assert(verified==12&&consumer.copies==11&&renderer.gpuUploads==11&&renderer.cpuUploads==1);
        assert(!direct||(consumer.directReads==11&&renderer.gpuDirectUploads==11&&!renderer.gpuUploadFallbacks));
        if(direct){
            // A missed left read lets the right eye lease a mono image from
            // the LEFT ring. The next left image must not pin its other slot
            // beside that now-omitted right cache and deadlock the producer.
            eyes[0]={};eyes[1]={};producer.Invalidate();++epoch;resetEpoch();
            auto publishMono=[&](unsigned id,bool immediate=false){
                VRIPC::EyeMetadata metadata{};metadata.width=pp.BackBufferWidth;metadata.height=pp.BackBufferHeight;
                metadata.stride=metadata.width*4;metadata.frameId=id;metadata.tick=GetTickCount();metadata.poseValid=VRIPC::kUiFrame;
                unsigned selected=0;const DWORD begin=GetTickCount();GPUFrame::PublishResult result;
                do{consumer.Tick();result=producer.Try(game.p,back.p,3,metadata,epoch,selected);
                    assert(!immediate||result==GPUFrame::PublishResult::Published);
                    assert(GetTickCount()-begin<5000);if(result!=GPUFrame::PublishResult::Published)Sleep(1);
                }while(result!=GPUFrame::PublishResult::Published);
                for(auto& eye:frames.shared->eyes){InterlockedIncrement(&eye.sequence);eye.metadata=metadata;
                    eye.transportEpoch=epoch;eye.transport=VRIPC::kGPU;eye.gpuSlot=selected;MemoryBarrier();InterlockedIncrement(&eye.sequence);}
                return selected;
            };
            const auto oldSlot=publishMono(101);DWORD begin=GetTickCount();
            // Model the actual race through ReadEyes so its epoch handshake
            // initializes both caches even though the left seqlock is busy.
            InterlockedIncrement(&frames.shared->eyes[0].sequence);
            do{ReadEyes(*frames.shared,eyes,0,changed,&consumer);assert(GetTickCount()-begin<5000);
                if(eyes[1].metadata.frameId!=101)Sleep(1);
            }while(eyes[1].metadata.frameId!=101);
            InterlockedDecrement(&frames.shared->eyes[0].sequence);
            assert(eyes[1].gpuLease&&oldSlot<2&&GPUFrame::Atomic(consumer.shared->slots[oldSlot].state)==GPUFrame::Reading);
            const std::weak_ptr<GPUFrame::ImageLease> omitted=eyes[1].gpuLease;
            const auto currentSlot=publishMono(102);assert(currentSlot<2&&currentSlot!=oldSlot);begin=GetTickCount();
            do{ReadEyes(*frames.shared,eyes,0,changed,&consumer);assert(GetTickCount()-begin<5000);
                if(eyes[0].metadata.frameId!=102)Sleep(1);
            }while(eyes[0].metadata.frameId!=102);
            assert(eyes[1].omittedMono&&eyes[1].sequence==0&&!eyes[1].gpuTexture&&!eyes[1].gpuLease&&omitted.expired());
            assert(eyes[1].metadata.frameId==101); // Metadata/CPU cache lifetime is separate.
            const auto skipped=eyes[1].duplicateMonoReads,bytes=eyes[1].duplicateMonoBytes;
            ReadEyes(*frames.shared,eyes,0,changed,&consumer);
            assert(eyes[1].duplicateMonoReads==skipped&&eyes[1].duplicateMonoBytes==bytes);
            assert(GPUFrame::Atomic(consumer.shared->slots[oldSlot].state)==GPUFrame::Ready);
            begin=GetTickCount();while(producer.active->ready->GetCompletedValue()<producer.active->next){assert(GetTickCount()-begin<5000);Sleep(1);}
            const auto busy=producer.busy;publishMono(103,true);assert(producer.busy==busy);
            // With the left publication temporarily unavailable, the omitted
            // right GPU cache must be read again, never exposed without pixels.
            eyes[0].gpuTexture.reset();eyes[0].gpuLease.reset();eyes[0].sequence=0;
            InterlockedIncrement(&frames.shared->eyes[0].sequence);begin=GetTickCount();
            do{ReadEyes(*frames.shared,eyes,0,changed,&consumer);assert(GetTickCount()-begin<5000);
                if(eyes[1].metadata.frameId!=103)Sleep(1);
            }while(eyes[1].metadata.frameId!=103);
            assert(!eyes[1].omittedMono&&eyes[1].gpuTexture&&eyes[1].gpuLease);
            for(bool used:{false,true}){
                // A valid old left image plus a newer right-only mono read
                // occupies BOTH left-ring slots. The left cache must adopt
                // the right lease, not wait to claim its Reading slot again.
                eyes[0]={};eyes[1]={};producer.Invalidate();++epoch;resetEpoch();
                const auto previousSlot=publishMono(201);begin=GetTickCount();
                do{ReadEyes(*frames.shared,eyes,0,changed,&consumer);assert(GetTickCount()-begin<5000);
                    if(eyes[0].metadata.frameId!=201)Sleep(1);
                }while(eyes[0].metadata.frameId!=201);
                assert(eyes[0].gpuLease&&eyes[1].omittedMono);
                const std::weak_ptr<GPUFrame::ImageLease> previous=eyes[0].gpuLease;
                ovrPosef pose{};pose.Orientation.w=1;
                if(used)assert(renderer.Upload(0,nullptr,pp.BackBufferWidth*4,pose,{1,1,1,1},eyes[0].gpuTexture.get(),eyes[0].gpuLease));
                const auto newerSlot=publishMono(202);assert(newerSlot!=previousSlot);begin=GetTickCount();
                InterlockedIncrement(&frames.shared->eyes[0].sequence);
                do{ReadEyes(*frames.shared,eyes,0,changed,&consumer);assert(GetTickCount()-begin<5000);
                    if(eyes[1].metadata.frameId!=202)Sleep(1);
                }while(eyes[1].metadata.frameId!=202);
                InterlockedDecrement(&frames.shared->eyes[0].sequence);
                assert(eyes[0].metadata.frameId==201&&eyes[1].gpuLease);
                assert(GPUFrame::Atomic(consumer.shared->slots[previousSlot].state)==GPUFrame::Reading&&
                    GPUFrame::Atomic(consumer.shared->slots[newerSlot].state)==GPUFrame::Reading);
                if(used)assert(renderer.Upload(0,nullptr,pp.BackBufferWidth*4,pose,{1,1,1,1},eyes[1].gpuTexture.get(),eyes[1].gpuLease));
                const std::weak_ptr<GPUFrame::ImageLease> newer=eyes[1].gpuLease;
                ReadEyes(*frames.shared,eyes,0,changed,&consumer);
                assert(changed[0]&&eyes[0].metadata.frameId==202&&eyes[0].gpuLease==newer.lock()&&previous.expired());
                assert(eyes[1].omittedMono&&!eyes[1].gpuLease&&!eyes[1].gpuTexture&&eyes[1].sequence==0);
                assert(GPUFrame::Atomic(consumer.shared->slots[previousSlot].state)==(used?GPUFrame::Free:GPUFrame::Ready)&&
                    GPUFrame::Atomic(consumer.shared->slots[newerSlot].state)==GPUFrame::Reading);
                // Used leases fence their queued draws before the slot can be
                // overwritten. No CPU fallback or watchdog delay is needed.
                begin=GetTickCount();while(producer.active->ready->GetCompletedValue()<producer.active->next||
                    (used&&producer.active->done[previousSlot]->GetCompletedValue()<producer.active->value[previousSlot])){
                    assert(GetTickCount()-begin<5000);Sleep(1);
                }
                const auto beforeBusy=producer.busy;assert(publishMono(203,true)==previousSlot&&producer.busy==beforeBusy);
            }
            eyes[0]={};eyes[1]={};producer.Invalidate();
            std::puts("Meta GPU mono omission/handoff: stale right lease release and newer right-to-left handoff passed with unused and uploaded leases.");
        }
        // A different compositor GPU must reject sharing and request CPU.
        consumer.adapter.LowPart^=1;producer.Invalidate();consumer.Tick();
        VRIPC::EyeMetadata meta{};meta.width=pp.BackBufferWidth;meta.height=pp.BackBufferHeight;meta.stride=meta.width*4;
        unsigned slot=0;++epoch;
        const DWORD rejectionStarted=GetTickCount();
        while(!GPUFrame::Atomic(consumer.shared->cpuRequested)){
            producer.Try(game.p,back.p,1,meta,epoch,slot);consumer.Tick();
            assert(GetTickCount()-rejectionStarted<5000);
            if(!GPUFrame::Atomic(consumer.shared->cpuRequested))Sleep(1);
        }
        assert(GPUFrame::Atomic(consumer.shared->cpuRequested)&&producer.Try(game.p,back.p,1,meta,epoch,slot)==GPUFrame::PublishResult::Fallback);
        eyes[0]={};eyes[1]={};producer.Invalidate();
        std::printf("Meta GPU: %u full images verified; direct=%d, GPU uploads=%llu, CPU fallback uploads=%llu; mono/stereo, 2K/4K/Reset, retained lease, epoch changes and adapter mismatch passed.\n",
            verified,direct,static_cast<unsigned long long>(renderer.gpuUploads),static_cast<unsigned long long>(renderer.cpuUploads));
    }
    UnmapViewOfFile(producer.shared);producer.shared=nullptr;
}
} // namespace MetaGPUFixture
