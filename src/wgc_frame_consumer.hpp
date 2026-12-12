#pragma once
#include "wgc_frame_ipc.hpp"
#include <d3d11_4.h>
#include <dxgi.h>
#include <roapi.h>
#include <winstring.h>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
// The SDK header supplied by llvm-mingw aliases WinRT Boolean to BYTE.
#ifndef ____FIReference_1_boolean_INTERFACE_DEFINED__
#define ____FIReference_1_boolean_INTERFACE_DEFINED__
#endif
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

namespace BloodMoneyWgc {
namespace CaptureApi=ABI::Windows::Graphics::Capture;
namespace WinD3D=ABI::Windows::Graphics::DirectX::Direct3D11;
using Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess;
using GPUFrame::Object;

template<class T,class S> HRESULT QueryInterface(S* object,Object<T>& out){
    return object->QueryInterface(__uuidof(T),reinterpret_cast<void**>(out.Put()));
}

class Runtime {
    HMODULE module=nullptr;
    bool initialized=false;
    decltype(&RoGetActivationFactory) activate=nullptr;
    decltype(&RoUninitialize) uninitialize=nullptr;
    decltype(&WindowsCreateString) makeString=nullptr;
    decltype(&WindowsDeleteString) freeString=nullptr;
public:
    ~Runtime(){
        if(initialized)uninitialize();
        if(module)FreeLibrary(module);
    }
    HRESULT Initialize(){
        if(initialized)return S_OK;
        if(!module)module=LoadLibraryExW(L"combase.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!module)return HRESULT_FROM_WIN32(GetLastError());
        const auto initialize=reinterpret_cast<decltype(&RoInitialize)>(GetProcAddress(module,"RoInitialize"));
        uninitialize=reinterpret_cast<decltype(uninitialize)>(GetProcAddress(module,"RoUninitialize"));
        activate=reinterpret_cast<decltype(activate)>(GetProcAddress(module,"RoGetActivationFactory"));
        makeString=reinterpret_cast<decltype(makeString)>(GetProcAddress(module,"WindowsCreateString"));
        freeString=reinterpret_cast<decltype(freeString)>(GetProcAddress(module,"WindowsDeleteString"));
        if(!initialize||!uninitialize||!activate||!makeString||!freeString)return E_NOTIMPL;
        auto hr=initialize(RO_INIT_MULTITHREADED);
        if(hr==RPC_E_CHANGED_MODE)hr=initialize(RO_INIT_SINGLETHREADED);
        initialized=SUCCEEDED(hr);
        return hr;
    }
    template<class T> HRESULT Factory(const wchar_t* name,Object<T>& value){
        HSTRING string=nullptr;
        HRESULT hr=makeString(name,static_cast<UINT32>(std::wcslen(name)),&string);
        if(FAILED(hr))return hr;
        hr=activate(string,__uuidof(T),reinterpret_cast<void**>(value.Put()));
        freeString(string);
        return hr;
    }
};

inline void ConfigureSession(CaptureApi::IGraphicsCaptureSession* session){
    Object<CaptureApi::IGraphicsCaptureSession2> cursor;
    if(SUCCEEDED(QueryInterface(session,cursor)))cursor->put_IsCursorCaptureEnabled(false);

    // GraphicsCaptureSession5.MinUpdateInterval was added in Windows 11 24H2.
    // This is the public WinRT ABI, missing from the version of the SDK we build with.
    struct Interval : IInspectable {
        virtual HRESULT STDMETHODCALLTYPE Get(ABI::Windows::Foundation::TimeSpan*)=0;
        virtual HRESULT STDMETHODCALLTYPE Put(ABI::Windows::Foundation::TimeSpan)=0;
    };
    constexpr GUID iid{0x67c0ea62,0x1f85,0x5061,{0x92,0x5a,0x23,0x9b,0xe0,0xac,0x09,0xcb}};
    Object<Interval> interval;
    if(SUCCEEDED(session->QueryInterface(iid,reinterpret_cast<void**>(interval.Put()))))interval->Put({});
}

constexpr unsigned PendingFrames=3;
using FramePool=CaptureApi::IDirect3D11CaptureFramePool;
struct CapturePools {
    Receiver status{};
    FramePool* eyes[2]{};
};

class CaptureSessions {
    Runtime runtime;
    Object<FramePool> pools[2];
    Object<CaptureApi::IGraphicsCaptureSession> sessions[2];
    static HWND VerifiedWindow(DWORD pid,const WindowOffer& offer,unsigned side){
        if(!offer.handles[side]||offer.handles[side]>UINT32_MAX)return nullptr;
        const auto target=reinterpret_cast<HWND>(static_cast<std::uintptr_t>(offer.handles[side]));
        DWORD owner=0;
        wchar_t name[64]{};
        GetWindowThreadProcessId(target,&owner);
        if(owner!=pid||!IsWindowVisible(target)||GetClassNameW(target,name,std::size(name))<=0||
           std::wcscmp(name,WindowClass)||reinterpret_cast<std::uintptr_t>(GetPropW(target,WindowGeneration))!=offer.generation)
            return nullptr;
        // Win32 client coordinates can be virtualized for a host on a
        // different DPI context. The capture item supplies physical pixels.
        return target;
    }
    template<class T> static void CloseObject(Object<T>& object){
        Object<ABI::Windows::Foundation::IClosable> close;
        if(object.p&&SUCCEEDED(QueryInterface(object.p,close)))close->Close();
        object.Reset();
    }
public:
    ~CaptureSessions(){Close();}
    void Close(){
        for(auto& session:sessions)CloseObject(session);
        for(auto& pool:pools)CloseObject(pool);
    }
    CapturePools Open(DWORD pid,ID3D11Device* device,const WindowOffer& offer){
        CapturePools result{{offer.generation}};
        const auto check=[&](HRESULT hr,Fault fault){
            if(SUCCEEDED(hr))return true;
            result.status.fault=fault;result.status.result=hr;
            return false;
        };
        if(!ValidSize(offer.width,offer.height)||offer.handles[0]==offer.handles[1])
            {check(E_INVALIDARG,Fault::CaptureWindow);return result;}
        const HWND windows[2]{VerifiedWindow(pid,offer,0),VerifiedWindow(pid,offer,1)};
        if(!windows[0]||!windows[1]){check(E_HANDLE,Fault::CaptureWindow);return result;}
        if(!check(runtime.Initialize(),Fault::CaptureApi))return result;
        Object<CaptureApi::IGraphicsCaptureSessionStatics> api;
        boolean supported=false;
        if(!check(runtime.Factory(L"Windows.Graphics.Capture.GraphicsCaptureSession",api),Fault::CaptureApi)||
           !check(api->IsSupported(&supported),Fault::CaptureApi))return result;
        if(!supported){check(E_NOTIMPL,Fault::CaptureApi);return result;}

        Object<IDXGIDevice> dxgi;
        if(!check(QueryInterface(device,dxgi),Fault::CaptureApi))return result;
        using Wrap=HRESULT(WINAPI*)(IDXGIDevice*,IInspectable**);
        const auto wrap=reinterpret_cast<Wrap>(
            GetProcAddress(GetModuleHandleW(L"d3d11.dll"),"CreateDirect3D11DeviceFromDXGIDevice"));
        if(!wrap){check(E_NOTIMPL,Fault::CaptureApi);return result;}
        Object<IInspectable> wrapper;
        Object<WinD3D::IDirect3DDevice> wrappedDevice;
        if(!check(wrap(dxgi.p,wrapper.Put()),Fault::CaptureApi)||
           !check(QueryInterface(wrapper.p,wrappedDevice),Fault::CaptureApi))return result;

        Object<IGraphicsCaptureItemInterop> interop;
        Object<CaptureApi::IDirect3D11CaptureFramePoolStatics2> poolFactory;
        if(!check(runtime.Factory(L"Windows.Graphics.Capture.GraphicsCaptureItem",interop),Fault::CaptureApi)||
           !check(runtime.Factory(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool",poolFactory),Fault::CaptureApi))
            return result;
        using PixelFormat=ABI::Windows::Graphics::DirectX::DirectXPixelFormat;
        for(unsigned side=0;side<2;++side){
            Object<CaptureApi::IGraphicsCaptureItem> item;
            if(!check(interop->CreateForWindow(windows[side],__uuidof(CaptureApi::IGraphicsCaptureItem),
                         reinterpret_cast<void**>(item.Put())),Fault::CaptureWindow))return result;
            ABI::Windows::Graphics::SizeInt32 size{};
            if(!check(item->get_Size(&size),Fault::CaptureWindow))return result;
            if(size.Width!=int(offer.width)||size.Height!=int(offer.height)){
                check(E_INVALIDARG,Fault::CaptureWindow);return result;
            }
            if(!check(poolFactory->CreateFreeThreaded(wrappedDevice.p,static_cast<PixelFormat>(DXGI_FORMAT_B8G8R8A8_UNORM),
                         PendingFrames+1,size,pools[side].Put()),Fault::CaptureApi)||
               !check(pools[side]->CreateCaptureSession(item.p,sessions[side].Put()),Fault::CaptureApi))return result;
            ConfigureSession(sessions[side].p);
        }
        for(auto& session:sessions)
            if(!check(session->StartCapture(),Fault::CaptureWindow))return result;
        for(unsigned side=0;side<2;++side)result.eyes[side]=pools[side].p;
        return result;
    }
};

template<class Sessions=CaptureSessions>
class CaptureWorker {
    struct State {
        Object<ID3D11Device> device;
        DWORD pid=0;
        std::mutex mutex;
        std::condition_variable changed;
        WindowOffer request{};
        CapturePools result{};
        unsigned revision=0;
        bool stopped=false;
    };
    std::shared_ptr<State> state;
    static void Run(std::shared_ptr<State> state){
        Sessions sessions;
        unsigned seen=0;
        for(;;){
            WindowOffer offer;
            {
                std::unique_lock lock(state->mutex);
                state->changed.wait(lock,[&]{return state->stopped||seen!=state->revision;});
                if(state->stopped)break;
                seen=state->revision;offer=state->request;
            }
            // WGC teardown is synchronous RPC and can remain blocked after a
            // target window disappears. It must never run on a VR frame thread.
            sessions.Close();
            {
                std::lock_guard lock(state->mutex);
                if(state->stopped||seen!=state->revision)continue;
            }
            if(!offer.generation)continue;
            const auto result=sessions.Open(state->pid,state->device.p,offer);
            std::lock_guard lock(state->mutex);
            if(!state->stopped&&seen==state->revision)state->result=result;
        }
    }
public:
    ~CaptureWorker(){Stop();}
    bool Start(DWORD pid,ID3D11Device* device){
        try{
            auto next=std::make_shared<State>();
            next->pid=pid;next->device.p=device;
            if(device)device->AddRef();
            std::thread(Run,next).detach();
            state=std::move(next);
            return true;
        }catch(...){return false;}
    }
    void Stop(){
        if(!state)return;
        {
            std::lock_guard lock(state->mutex);
            state->stopped=true;
        }
        state->changed.notify_one();
        // State and device stay alive until the worker returns. An OS call
        // that never returns must not keep the host from exiting.
        state.reset();
    }
    void Request(const WindowOffer& offer){
        std::lock_guard lock(state->mutex);
        state->request=offer;state->result={};++state->revision;
        state->changed.notify_one();
    }
    CapturePools Latest(){
        std::lock_guard lock(state->mutex);
        return state->result;
    }
};

class Consumer {
    struct Sample {
        Object<CaptureApi::IDirect3D11CaptureFrame> frame;
        Object<ID3D11Texture2D> texture,marker;
        Frame metadata{};
        DWORD queued=0;
        void Release(){
            texture.Reset();frame.Reset();metadata={};queued=0;
        }
    };
    struct Eye {
        FramePool* pool=nullptr;
        Sample samples[PendingFrames];
        Object<ID3D11Texture2D> images[3];
        void Clear(){
            for(auto& s:samples){s.Release();s.marker.Reset();}
            for(auto& image:images)image.Reset();
            pool=nullptr;
        }
    };
    Runtime frameRuntime;
    Mapping mapping;
    WindowOffer offer{};
    Eye eyes[2];
    DWORD pid=0,lastConnect=0;
    std::uint64_t creation=0,lastSeen=0;
    ID3D11Device* device=nullptr;
    ID3D11DeviceContext* context=nullptr;
    CaptureWorker<> worker;
    bool workerStarted=false,running=false;

    void Clear(){
        for(auto& eye:eyes)eye.Clear();
        running=false;
    }
    bool Reject(Fault reason,HRESULT hr){
        if(mapping.view&&offer.generation)Write(mapping.view->receiver,Receiver{offer.generation,0,reason,hr});
        Clear();
        if(workerStarted)worker.Request({});
        return false;
    }
    bool Check(HRESULT hr,Fault reason){return SUCCEEDED(hr)||Reject(reason,hr);}
    bool Connect(DWORD gamePid,ID3D11Device* d,ID3D11DeviceContext* c,DWORD now){
        if(pid!=gamePid||device!=d||context!=c){
            Clear();worker.Stop();workerStarted=false;mapping.Close();
            pid=gamePid;device=d;context=c;offer={};lastSeen=0;lastConnect=0;
            GPUFrame::Handle process;
            process.p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
            creation=process.p?ProcessCreation(process.p):0;
        }
        if(mapping.view)return true;
        if(lastConnect&&DWORD(now-lastConnect)<250)return false;
        lastConnect=now;
        return mapping.Open(pid,creation,false);
    }
    bool StartWorker(){
        if(!Check(frameRuntime.Initialize(),Fault::CaptureApi))return false;
        Object<ID3D11Multithread> threading;
        if(!Check(QueryInterface(context,threading),Fault::CaptureApi))return false;
        threading->SetMultithreadProtected(TRUE);
        workerStarted=worker.Start(pid,device);
        return workerStarted||Reject(Fault::CaptureApi,E_FAIL);
    }
    bool Open(const CapturePools& capture){
        if(capture.status.fault!=Fault::None)return Reject(capture.status.fault,capture.status.result);
        D3D11_TEXTURE2D_DESC staging{};
        staging.Width=MarkerWidth*MarkerCount;
        staging.Height=staging.ArraySize=staging.MipLevels=staging.SampleDesc.Count=1;
        staging.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        staging.Usage=D3D11_USAGE_STAGING;
        staging.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        for(unsigned side=0;side<2;++side){
            eyes[side].pool=capture.eyes[side];
            for(auto& s:eyes[side].samples)
                if(!Check(device->CreateTexture2D(&staging,nullptr,s.marker.Put()),Fault::CaptureTexture))return false;
        }
        return running=true;
    }
    bool Decode(Eye& eye,unsigned side,DWORD now){
        for(auto& sample:eye.samples){
            if(!sample.frame.p)continue;
            const DWORD tick=sample.metadata.serial?sample.metadata.eyes[0].tick:sample.queued;
            if(DWORD(now-tick)>MaxAgeMs){sample.Release();continue;}
            if(sample.metadata.serial)continue;
            D3D11_MAPPED_SUBRESOURCE bits{};
            const auto hr=context->Map(sample.marker.p,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&bits);
            if(hr==DXGI_ERROR_WAS_STILL_DRAWING)continue;
            if(!Check(hr,Fault::CaptureTexture))return false;
            const auto id=DecodeMarker(bits.pData,offer.generation,side);
            context->Unmap(sample.marker.p,0);
            Frame metadata;
            if(!ReadFrame(*mapping.view,offer.generation,id,metadata)||!PairMetadata(metadata,offer)||
               metadata.eyes[0].frameId<=lastSeen||DWORD(now-metadata.eyes[0].tick)>MaxAgeMs){
                sample.Release();
                continue;
            }
            sample.metadata=metadata;
        }
        return true;
    }
    bool Queue(Eye& eye,DWORD now,bool& pending){
        Object<CaptureApi::IDirect3D11CaptureFrame> frame;
        if(!Check(eye.pool->TryGetNextFrame(frame.Put()),Fault::CaptureWindow))return false;
        if(!frame.p)return true;
        ABI::Windows::Graphics::SizeInt32 size{};
        if(!Check(frame->get_ContentSize(&size),Fault::CaptureWindow))return false;
        if(size.Width!=int(offer.width)||size.Height!=int(offer.height))return Reject(Fault::CaptureWindow,E_INVALIDARG);

        Sample* slot=&eye.samples[0];
        for(auto& candidate:eye.samples){
            if(!candidate.frame.p){slot=&candidate;break;}
            if(DWORD(now-candidate.queued)>DWORD(now-slot->queued))slot=&candidate;
        }
        slot->Release();
        Object<WinD3D::IDirect3DSurface> surface;
        Object<IDirect3DDxgiInterfaceAccess> access;
        if(!Check(frame->get_Surface(surface.Put()),Fault::CaptureTexture)||
           !Check(QueryInterface(surface.p,access),Fault::CaptureTexture)||
           !Check(access->GetInterface(__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(slot->texture.Put())),Fault::CaptureTexture))
            return false;
        D3D11_TEXTURE2D_DESC desc{};
        slot->texture->GetDesc(&desc);
        if(desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM||desc.Width!=offer.width||desc.Height!=offer.height)
            return Reject(Fault::CaptureTexture,E_INVALIDARG);
        for(unsigned corner=0;corner<MarkerCount;++corner){
            const auto x=MarkerX(desc.Width,corner),y=MarkerY(desc.Height,corner);
            const D3D11_BOX source{x,y,0,x+MarkerWidth,y+1,1};
            context->CopySubresourceRegion(slot->marker.p,0,corner*MarkerWidth,0,0,slot->texture.p,0,&source);
        }
        slot->frame.p=frame.p;frame.p=nullptr;
        slot->queued=now;
        pending=true;
        return true;
    }
    ID3D11Texture2D* Output(Eye& eye,ID3D11Texture2D* preserve,ID3D11Texture2D* presented){
        for(auto& image:eye.images){
            if(image.p&&(image.p==preserve||image.p==presented))continue;
            if(!image.p){
                D3D11_TEXTURE2D_DESC info{};
                info.Width=offer.width;info.Height=offer.height;
                info.MipLevels=info.ArraySize=info.SampleDesc.Count=1;
                info.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
                info.BindFlags=D3D11_BIND_SHADER_RESOURCE;
                if(!Check(device->CreateTexture2D(&info,nullptr,image.Put()),Fault::CaptureTexture))return nullptr;
            }
            return image.p;
        }
        return nullptr;
    }
    void CopyEye(ID3D11Texture2D* output,ID3D11Texture2D* source){
        context->CopyResource(output,source);
        // Replace only the transport stamp pixels using the neighbouring row.
        for(unsigned corner=0;corner<MarkerCount;++corner){
            const auto x=MarkerX(offer.width,corner),y=MarkerY(offer.height,corner);
            const D3D11_BOX clean{x,y-1,0,x+MarkerWidth,y,1};
            context->CopySubresourceRegion(output,0,x,y,0,source,0,&clean);
        }
    }
public:
    ~Consumer(){Clear();worker.Stop();}
    void InvalidMetadata(){Reject(Fault::Marker,E_INVALIDARG);}
    bool ReadPair(DWORD gamePid,ID3D11Device* d,ID3D11DeviceContext* c,bool gameplay,const DWORD minimum[2],
                  VRIPC::EyeMetadata meta[2],ID3D11Texture2D* output[2],
                  ID3D11Texture2D* const preserve[2],ID3D11Texture2D* const presented[2]){
        const auto now=GetTickCount();
        if(!Connect(gamePid,d,c,now))return false;
        WindowOffer latest;
        if(!Read(mapping.view->windows,latest))return false;
        if(latest.generation!=offer.generation){
            Clear();offer=latest;
            if(offer.generation&&!workerStarted&&!StartWorker())return false;
            if(workerStarted)worker.Request(offer);
        }
        if(!running){
            if(!offer.generation||!workerStarted)return false;
            const auto capture=worker.Latest();
            if(capture.status.generation!=offer.generation||!Open(capture))return false;
        }
        bool pending=false;
        for(unsigned side=0;side<2;++side){
            if(!Decode(eyes[side],side,now)||!Queue(eyes[side],now,pending))return false;
        }
        if(pending)context->Flush();
        if(!gameplay)return false;

        Sample* selected[2]{};
        auto newest=lastSeen;
        for(auto& left:eyes[0].samples){
            if(!left.metadata.serial||left.metadata.eyes[0].frameId<=newest)continue;
            for(auto& right:eyes[1].samples){
                if(right.metadata.serial!=left.metadata.serial)continue;
                newest=left.metadata.eyes[0].frameId;
                selected[0]=&left;selected[1]=&right;
                break;
            }
        }
        if(!selected[0])return false;
        const Frame pair=selected[0]->metadata;
        const bool timely=static_cast<LONG>(pair.eyes[0].tick-minimum[0])>=0&&
                          static_cast<LONG>(pair.eyes[1].tick-minimum[1])>=0;
        if(timely){
            for(unsigned side=0;side<2;++side){
                output[side]=Output(eyes[side],preserve[side],presented?presented[side]:nullptr);
                if(!output[side])return false;
            }
            for(unsigned side=0;side<2;++side){
                CopyEye(output[side],selected[side]->texture.p);
                meta[side]=pair.eyes[side];
            }
        }
        // A matched pair qualifies the path even while CPU is still ahead.
        Write(mapping.view->receiver,Receiver{offer.generation,now,Fault::None,S_OK});
        lastSeen=newest;
        for(auto& eye:eyes)for(auto& sample:eye.samples)
            if(sample.metadata.serial&&sample.metadata.eyes[0].frameId<=lastSeen)sample.Release();
        return timely;
    }
};

inline bool ReadLatest(Consumer& consumer,DWORD pid,ID3D11Device* device,ID3D11DeviceContext* context,
                       const DWORD minimum[2],const VRIPC::EyeMetadata current[2],
                       ID3D11Texture2D* const keep[2],VRIPC::EyeMetadata metadata[2],ID3D11Texture2D* output[2]){
    if(!consumer.ReadPair(pid,device,context,true,minimum,metadata,output,keep,nullptr))return false;
    // An asynchronous window capture can arrive after a newer CPU menu or
    // scene pair. Compare the stream's shared frame IDs on both eyes.
    return metadata[0].frameId>current[0].frameId&&metadata[1].frameId>current[1].frameId;
}
}
