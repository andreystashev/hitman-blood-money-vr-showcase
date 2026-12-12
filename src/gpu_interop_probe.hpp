#pragma once
#include <windows.h>
#include <d3d9.h>
#include <d3d11.h>
#include <cstdint>
#include <cwchar>
#include "cpu_timer.hpp"

// Capability research only. Never replaces a game's device, writes its render
// target, skips CPU capture, or treats a legacy shared handle as an NT handle.
namespace GPUInteropProbe {
enum class Stage : std::uint32_t { Pending, SharedCreate, SharedHandle, SystemLibrary,
    NativeDevice, NativeOpen, Description, Supported };
struct Result {
    bool attempted=false,device9Ex=false,sharedHandle=false,systemD3D11=false,descriptionValid=false,supported=false;
    std::int32_t query9Ex=E_PENDING,createShared=E_PENDING,createNative=E_PENDING,openShared=E_PENDING;
    std::uint32_t openedWidth=0,openedHeight=0,openedFormat=0;
    std::uint64_t attempts=0,elapsedUs=0;
    Stage stage=Stage::Pending;
};
inline const char* Reason(const Result& r) {
    switch(r.stage){
    case Stage::SharedCreate:return "shared_texture_creation_failed";
    case Stage::SharedHandle:return "shared_handle_missing";
    case Stage::SystemLibrary:return "system_d3d11_unavailable";
    case Stage::NativeDevice:return "native_d3d11_device_failed";
    case Stage::NativeOpen:return "native_d3d11_open_failed_default_adapter_unverified";
    case Stage::Description:return "shared_texture_description_mismatch";
    case Stage::Supported:return "shared_texture_opened_probe_only";
    default:return "pending_first_capture";
    }
}
template<class T> inline void Release(T*& value){if(value){value->Release();value=nullptr;}}
struct Objects {
    IDirect3DDevice9Ex* ex=nullptr;IDirect3DTexture9* texture9=nullptr;
    ID3D11Device* device11=nullptr;ID3D11DeviceContext* context11=nullptr;ID3D11Texture2D* texture11=nullptr;
    HMODULE module=nullptr;
    ~Objects(){Release(texture11);Release(context11);Release(device11);Release(texture9);Release(ex);if(module)FreeLibrary(module);}
};
inline Result Run(IDirect3DDevice9* device) {
    Result r;r.attempted=true;const auto start=FrameMetrics::Counter();
    {
        Objects o;
        do {
            if(!device){r.stage=Stage::SharedCreate;r.createShared=E_POINTER;break;}
            r.query9Ex=device->QueryInterface(__uuidof(IDirect3DDevice9Ex),reinterpret_cast<void**>(&o.ex));
            r.device9Ex=SUCCEEDED(r.query9Ex)&&o.ex;
            HANDLE shared=nullptr;
            r.stage=Stage::SharedCreate;
            r.createShared=device->CreateTexture(16,16,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,
                D3DPOOL_DEFAULT,&o.texture9,&shared);
            if(FAILED(r.createShared)||!o.texture9)break;
            r.stage=Stage::SharedHandle;r.sharedHandle=shared!=nullptr;if(!shared)break;
            r.stage=Stage::SystemLibrary;
            // The camera is x86. Use the explicit system runtime rather than a
            // game-directory D3D11 wrapper (particularly important with DXVK).
            wchar_t system[MAX_PATH]{};
            UINT length=GetSystemWow64DirectoryW(system,MAX_PATH);
            if(!length)length=GetSystemDirectoryW(system,MAX_PATH);
            if(!length||length+11>=MAX_PATH)break;
            std::wcscat(system,L"\\d3d11.dll");
            o.module=LoadLibraryExW(system,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
            wchar_t loaded[MAX_PATH]{};
            if(!o.module||!GetModuleFileNameW(o.module,loaded,MAX_PATH))break;
            if(_wcsicmp(system,loaded)){
                // WOW64 may report the logical System32 name for the loaded
                // SysWOW64 DLL. Accept only these two OS-supplied system paths.
                wchar_t logical[MAX_PATH]{};const UINT count=GetSystemDirectoryW(logical,MAX_PATH);
                if(!count||count+11>=MAX_PATH)break;
                std::wcscat(logical,L"\\d3d11.dll");if(_wcsicmp(logical,loaded))break;
            }
            const auto create=reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(GetProcAddress(o.module,"D3D11CreateDevice"));
            if(!create)break;r.systemD3D11=true;r.stage=Stage::NativeDevice;
            const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_1,D3D_FEATURE_LEVEL_10_0};
            D3D_FEATURE_LEVEL actual{};
            r.createNative=create(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                levels,3,D3D11_SDK_VERSION,&o.device11,&actual,&o.context11);
            if(FAILED(r.createNative)||!o.device11)break;
            r.stage=Stage::NativeOpen;
            r.openShared=o.device11->OpenSharedResource(shared,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&o.texture11));
            if(FAILED(r.openShared)||!o.texture11)break;
            r.stage=Stage::Description;D3D11_TEXTURE2D_DESC desc{};o.texture11->GetDesc(&desc);
            r.openedWidth=desc.Width;r.openedHeight=desc.Height;r.openedFormat=desc.Format;
            r.descriptionValid=desc.Width==16&&desc.Height==16&&desc.MipLevels==1&&desc.ArraySize==1&&desc.SampleDesc.Count==1&&
                (desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM||desc.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS);
            if(!r.descriptionValid)break;
            r.stage=Stage::Supported;r.supported=true;
        }while(false);
    }
    r.elapsedUs=FrameMetrics::Microseconds(start);return r;
}
}
