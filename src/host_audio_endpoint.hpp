#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <array>
#include <cwchar>
#include <new>
#include <string>
#include "audio_endpoint_names.hpp"

namespace HostAudioEndpoint {
namespace Detail {
template<class T> struct Object {
    T* value=nullptr;
    ~Object(){if(value)value->Release();}
    Object()=default;Object(const Object&)=delete;Object& operator=(const Object&)=delete;
};
struct Apartment {
    HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~Apartment(){if(SUCCEEDED(result))CoUninitialize();}
    bool Available()const{return SUCCEEDED(result)||result==RPC_E_CHANGED_MODE;}
};
}

// Read the host's playback endpoint on the worker that owns this apartment.
class DefaultEndpointReader {
    struct NameCache {
        std::wstring id;
        DWORD checked=0;
        bool headset=false;
    };
    Detail::Apartment apartment;
    Detail::Object<IMMDeviceEnumerator> enumerator;
    NameCache names[2];

    std::wstring ForRole(ERole role,NameCache& cache){
        Detail::Object<IMMDevice> device;
        if(FAILED(enumerator.value->GetDefaultAudioEndpoint(eRender,role,&device.value)))return {};
        DWORD state=0;if(FAILED(device.value->GetState(&state))||!(state&DEVICE_STATE_ACTIVE))return {};
        LPWSTR id=nullptr;const auto result=device.value->GetId(&id);
        const std::wstring endpoint=SUCCEEDED(result)&&id?std::wstring(id):std::wstring{};
        if(id)CoTaskMemFree(id);
        if(endpoint.empty())return {};
        const auto now=GetTickCount();
        if(endpoint!=cache.id||now-cache.checked>=30000){
            Detail::Object<IPropertyStore> properties;
            if(FAILED(device.value->OpenPropertyStore(STGM_READ,&properties.value)))return {};
            PROPVARIANT value{};
            const auto property=properties.value->GetValue(PKEY_Device_FriendlyName,&value);
            if(SUCCEEDED(property)&&value.vt==VT_LPWSTR&&value.pwszVal){
                cache={endpoint,now,AudioEndpointNames::Family(value.pwszVal)!=0};
            }
            PropVariantClear(&value);
        }
        return endpoint==cache.id&&cache.headset?endpoint:std::wstring{};
    }
public:
    std::wstring Read(){
        if(!apartment.Available())return {};
        if(!enumerator.value&&FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,
            __uuidof(IMMDeviceEnumerator),reinterpret_cast<void**>(&enumerator.value))))return {};
        auto endpoint=ForRole(eMultimedia,names[0]);
        return endpoint.empty()?ForRole(eConsole,names[1]):endpoint;
    }
};

// Endpoint discovery and COM teardown may block. Publish a fixed-size result
// under a short lock so the frame loop can poll it without waiting.
template<class Reader=DefaultEndpointReader> class Monitor {
    struct State {
        HANDLE stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        volatile LONG references=1;
        SRWLOCK lock=SRWLOCK_INIT;
        std::array<wchar_t,128> endpoint{};
        DWORD interval=2000;
        bool changed=false;
        ~State(){if(stop)CloseHandle(stop);}
        void Release(){if(InterlockedDecrement(&references)==0)delete this;}
    };
    State* state=nullptr;
    bool running=false;

    static DWORD WINAPI Run(void* context){
        auto& monitor=*static_cast<State*>(context);
        try {
            Reader reader;
            while(WaitForSingleObject(monitor.stop,0)==WAIT_TIMEOUT){
                const auto current=reader.Read();
                const auto* value=current.size()<monitor.endpoint.size()?current.c_str():L"";
                AcquireSRWLockExclusive(&monitor.lock);
                if(std::wcscmp(monitor.endpoint.data(),value)){
                    std::wcsncpy(monitor.endpoint.data(),value,monitor.endpoint.size()-1);
                    monitor.changed=true;
                }
                ReleaseSRWLockExclusive(&monitor.lock);
                if(WaitForSingleObject(monitor.stop,monitor.interval)!=WAIT_TIMEOUT)break;
            }
        }catch(...){}
        monitor.Release();
        return 0;
    }
public:
    Monitor()=default;
    Monitor(const Monitor&)=delete;
    Monitor& operator=(const Monitor&)=delete;
    ~Monitor(){
        // The old host can close/recenter even if Core Audio is stalled. The
        // worker retains its cache until it exits and never touches XR/IPC.
        if(state){if(running)SetEvent(state->stop);state->Release();}
    }
    void Start(DWORD pollInterval=2000){
        if(running)return;
        if(!state)state=new(std::nothrow) State;
        if(!state)return;
        if(!state->stop){state->Release();state=nullptr;return;}
        state->interval=pollInterval;
        InterlockedIncrement(&state->references);
        if(auto worker=CreateThread(nullptr,0,Run,state,0,nullptr)){running=true;CloseHandle(worker);}
        else state->Release();
    }
    bool ReadChanged(std::wstring& result){
        if(!running||!TryAcquireSRWLockExclusive(&state->lock))return false;
        if(!state->changed){ReleaseSRWLockExclusive(&state->lock);return false;}
        const auto snapshot=state->endpoint;
        state->changed=false;
        ReleaseSRWLockExclusive(&state->lock);
        result=snapshot.data();
        return true;
    }
};
}
