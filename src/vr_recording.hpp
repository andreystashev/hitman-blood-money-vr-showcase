#pragma once

#include "gpu_frame_consumer.hpp"
#include "runtime_cost.hpp"
#include "vr_ipc.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

// The recorder owns this optional one-eye channel. The existing VR frame
// mapping and GPU transport are independent of the demand for video.
namespace VRRecording {
constexpr std::uint32_t Magic=0x524d4248,Version=1;
constexpr DWORD IdleMs=2000;
struct Request {
    volatile LONG sequence;
    std::uint32_t session,eye,fps,tick,fullResolutionSession;
};
struct Response {
    volatile LONG sequence;
    std::uint32_t session,hostPid,tick,width,height,stride,kind;
    float fov[4];
};
struct alignas(64) Shared {
    std::uint32_t magic,version,bytes,gamePid;
    Request request;
    std::uint32_t padding[6];
    Response response;
    std::uint32_t framePadding[4];
    std::uint8_t pixels[VRIPC::kMaxImageBytes];
};
// The optional resolution request uses a reserved word and matches the active session.
static_assert(sizeof(Request)==24&&sizeof(Response)==48&&
    offsetof(Shared,request)==16&&offsetof(Shared,response)==64&&offsetof(Shared,pixels)==128&&
    sizeof(Shared)==67108992,"VR recorder mapping ABI");

inline void MappingName(wchar_t* name,std::size_t count,DWORD pid){
    std::swprintf(name,count,L"Local\\BloodMoneyVR-Recording-%lu",pid);
}
inline bool Compatible(const Shared& shared,DWORD pid){
    return shared.magic==Magic&&shared.version==Version&&shared.bytes==sizeof(Shared)&&shared.gamePid==pid;
}
struct Eye {
    VRIPC::EyeMetadata metadata{};
    ID3D11Texture2D* texture=nullptr;
    GPUFrame::ImageLease* lease=nullptr;
};
class Capture {
    struct Slot {
        GPUFrame::Object<ID3D11Texture2D> texture;
        D3D11_TEXTURE2D_DESC description{};
        VRIPC::EyeMetadata metadata{};
    };
    DWORD gamePid,nextPoll=0;
    HANDLE mapping=nullptr;
    Shared* shared=nullptr;
    std::uint32_t session=0;
    double nextFrame=0;
    std::uint64_t lastFrameId=0;
    DWORD lastFrameTick=0;
    std::array<Slot,2> slots;
    GPUFrame::OpaqueCopy scaler;
    GPUFrame::Object<ID3D11Texture2D> scaledEye;
    GPUFrame::Object<ID3D11RenderTargetView> scaledView;
    unsigned scaledWidth=0,scaledHeight=0;
    DXGI_FORMAT scaledFormat=DXGI_FORMAT_UNKNOWN;
    bool triedScaler=false;
    unsigned oldest=0,pending=0;

    void ResetFrames(){
        for(auto& slot:slots)slot.texture.Reset();
        scaledView.Reset();
        scaledEye.Reset();
        oldest=pending=0;
        lastFrameId=lastFrameTick=0;
        nextFrame=0;
    }
    void Close(){
        ResetFrames();
        session=0;
        if(shared){UnmapViewOfFile(shared);shared=nullptr;}
        if(mapping){CloseHandle(mapping);mapping=nullptr;}
    }
    bool Listen(DWORD now){
        if(shared)return true;
        if(static_cast<LONG>(now-nextPoll)<0&&nextPoll)return false;
        nextPoll=now+250;
        wchar_t name[100]{};
        MappingName(name,std::size(name),gamePid);
        mapping=OpenFileMappingW(FILE_MAP_WRITE,FALSE,name);
        if(!mapping)return false;
        shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,sizeof(Shared)));
        if(shared&&Compatible(*shared,gamePid))return true;
        Close();
        return false;
    }
    void Publish(DWORD now,const VRIPC::EyeMetadata& metadata,const D3D11_MAPPED_SUBRESOURCE* mapped){
        auto& response=shared->response;
        // Recover an odd sequence if the previous host exited during a copy.
        const auto before=std::uint32_t(response.sequence);
        InterlockedExchange(&response.sequence,LONG((before+1)|1));
        response.session=session;
        response.hostPid=GetCurrentProcessId();
        response.tick=now;
        response.width=metadata.width;
        response.height=metadata.height;
        response.stride=metadata.width*4;
        response.kind=metadata.poseValid;
        std::memcpy(response.fov,metadata.fov,sizeof(response.fov));
        if(mapped){
            const auto* input=static_cast<const std::uint8_t*>(mapped->pData);
            if(mapped->RowPitch==response.stride)
                std::memcpy(shared->pixels,input,std::size_t(response.stride)*response.height);
            else
                for(unsigned row=0;row<metadata.height;++row)
                    std::memcpy(shared->pixels+std::size_t(row)*response.stride,
                        input+std::size_t(row)*mapped->RowPitch,response.stride);
        }
        MemoryBarrier();
        InterlockedIncrement(&response.sequence);
    }
    void ReadCompleted(ID3D11DeviceContext* context,DWORD now){
        if(!pending)return;
        auto& slot=slots[oldest];
        D3D11_MAPPED_SUBRESOURCE mapped{};
        const auto hr=context->Map(slot.texture.p,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return;
        if(SUCCEEDED(hr)){
            if(mapped.pData&&mapped.RowPitch>=slot.metadata.width*4)
                Publish(now,slot.metadata,&mapped);
            context->Unmap(slot.texture.p,0);
        }
        oldest=(oldest+1)%slots.size();
        --pending;
    }
    bool ScaleEye(ID3D11Device* device,ID3D11DeviceContext* context,const Eye& eye,
                  D3D11_TEXTURE2D_DESC& output) {
        constexpr unsigned maxWidth=1920,maxHeight=1080;
        if(output.Width<=maxWidth&&output.Height<=maxHeight)return false;
        if(!eye.lease&&!(output.BindFlags&D3D11_BIND_SHADER_RESOURCE))return false;
        if(!triedScaler){
            triedScaler=true;
            scaler.Create(device,true);
        }
        if(!scaler.sampler.p)return false;
        GPUFrame::Object<ID3D11ShaderResourceView> view;
        if(!eye.lease){
            D3D11_SHADER_RESOURCE_VIEW_DESC source{};
            source.Format=output.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS?
                DXGI_FORMAT_B8G8R8A8_UNORM:output.Format;
            source.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
            source.Texture2D.MipLevels=1;
            if(FAILED(device->CreateShaderResourceView(eye.texture,&source,view.Put())))return false;
        }
        const auto ratio=std::min(double(maxWidth)/output.Width,double(maxHeight)/output.Height);
        const unsigned width=std::max(1u,unsigned(std::lround(output.Width*ratio)));
        const unsigned height=std::max(1u,unsigned(std::lround(output.Height*ratio)));
        // Pair sRGB sampling and output encoding to preserve display colours.
        const auto format=output.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB?
            output.Format:DXGI_FORMAT_B8G8R8A8_UNORM;
        if(!scaledView.p||scaledWidth!=width||scaledHeight!=height||scaledFormat!=format){
            auto desc=output;
            desc.Width=width;
            desc.Height=height;
            desc.Format=format;
            desc.Usage=D3D11_USAGE_DEFAULT;
            desc.BindFlags=D3D11_BIND_RENDER_TARGET;
            desc.MiscFlags=desc.CPUAccessFlags=0;
            scaledView.Reset();
            if(FAILED(device->CreateTexture2D(&desc,nullptr,scaledEye.Put()))||
               FAILED(device->CreateRenderTargetView(scaledEye.p,nullptr,scaledView.Put())))return false;
            scaledWidth=width;
            scaledHeight=height;
            scaledFormat=format;
        }
        if(eye.lease)eye.lease->used=true;
        scaler.Draw(context,eye.lease?eye.lease->srv.p:view.p,scaledView.p,width,height);
        scaledEye->GetDesc(&output);
        return true;
    }
    bool Queue(ID3D11Device* device,ID3D11DeviceContext* context,const Eye& eye,bool fullResolution){
        auto& slot=slots[(oldest+pending)%slots.size()];
        D3D11_TEXTURE2D_DESC desc{};
        eye.texture->GetDesc(&desc);
        std::size_t bytes=0;
        if(!VRIPC::ImageBytes(eye.metadata.width,eye.metadata.height,eye.metadata.stride,bytes)||
           desc.Width!=eye.metadata.width||desc.Height!=eye.metadata.height||
           desc.MipLevels!=1||desc.ArraySize!=1||desc.SampleDesc.Count!=1||
           (desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM&&desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB&&
            desc.Format!=DXGI_FORMAT_B8G8R8A8_TYPELESS))return false;
        const bool scaled=!fullResolution&&ScaleEye(device,context,eye,desc);
        if(!slot.texture.p||desc.Width!=slot.description.Width||desc.Height!=slot.description.Height||
           desc.Format!=slot.description.Format){
            desc.Usage=D3D11_USAGE_STAGING;
            desc.BindFlags=desc.MiscFlags=0;
            desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(FAILED(device->CreateTexture2D(&desc,nullptr,slot.texture.Put())))return false;
            slot.description=desc;
        }
        if(scaled)context->CopyResource(slot.texture.p,scaledEye.p);
        else if(eye.lease)eye.lease->CopyTo(slot.texture.p);
        else context->CopyResource(slot.texture.p,eye.texture);
        slot.metadata=eye.metadata;
        slot.metadata.width=desc.Width;
        slot.metadata.height=desc.Height;
        slot.metadata.stride=desc.Width*4;
        ++pending;
        return true;
    }
public:
    explicit Capture(DWORD pid):gamePid(pid){}
    ~Capture(){Close();}
    Capture(const Capture&)=delete;
    Capture& operator=(const Capture&)=delete;

    template<class GetEye>
    void Tick(ID3D11Device* device,ID3D11DeviceContext* context,DWORD now,GetEye getEye){
        if(!Listen(now))return;
        const auto sequence=shared->request.sequence;
        if(sequence&1)return;
        MemoryBarrier();
        Request request{};
        std::memcpy(&request,&shared->request,sizeof(request));
        MemoryBarrier();
        if(sequence!=shared->request.sequence)return;
        const auto age=static_cast<LONG>(now-request.tick);
        if(!sequence||!request.session||request.eye>=2||!request.fps||request.fps>60||
           !request.tick||age>LONG(IdleMs)||age<-250){Close();return;}
        if(!context||!device)return;
        if(request.session!=session){
            ResetFrames();
            session=request.session;
            Publish(now,{},nullptr);
        }
        ReadCompleted(context,now);
        const auto eye=getEye(request.eye);
        // CPU frames remain available in the primary eye mapping.
        if(!eye.texture||pending==slots.size()||
           (eye.metadata.frameId==lastFrameId&&eye.metadata.tick==lastFrameTick))return;
        const double timestamp=static_cast<double>(RuntimeCost::Now());
        if(timestamp<nextFrame||!Queue(device,context,eye,request.fullResolutionSession==request.session))return;
        lastFrameId=eye.metadata.frameId;
        lastFrameTick=eye.metadata.tick;
        // Keep the original sampling phase after a late frame and queue only
        // once. The millisecond IPC heartbeat is too coarse to pace video.
        const double interval=1'000'000.0/request.fps;
        if(nextFrame==0)nextFrame=timestamp;
        nextFrame+=(std::floor((timestamp-nextFrame)/interval)+1)*interval;
    }
};
}
