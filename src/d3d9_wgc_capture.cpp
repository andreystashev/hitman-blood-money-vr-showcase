#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <atomic>
#include "d3d9_wgc_capture.hpp"

namespace BloodMoneyWgc {
namespace {
using GPUFrame::Object;

struct PhysicalCoordinates {
    using SetDpi=HANDLE(WINAPI*)(HANDLE);
    static inline const auto set=reinterpret_cast<SetDpi>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"),"SetThreadDpiAwarenessContext"));
    HANDLE previous=set?set(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2):nullptr;
    ~PhysicalCoordinates(){if(previous)set(previous);}
};
struct EyeWindow {
    HWND window=nullptr;
    Object<IDirect3DSwapChain9> chain;
    Object<IDirect3DSurface9> buffer;
    void Close(){
        buffer.Reset();
        chain.Reset();
        if(window){
            if(GetWindowThreadProcessId(window,nullptr)==GetCurrentThreadId())DestroyWindow(window);
            else PostMessageW(window,WM_CLOSE,0,0);
        }
        window=nullptr;
    }
};

LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM w,LPARAM l){
    if(message==WM_NCHITTEST)return HTTRANSPARENT;
    if(message==WM_MOUSEACTIVATE)return MA_NOACTIVATEANDEAT;
    if(message==WM_WINDOWPOSCHANGING){
        auto& position=*reinterpret_cast<WINDOWPOS*>(l);
        position.flags|=SWP_NOACTIVATE;
        if(!(position.flags&SWP_NOZORDER))position.hwndInsertAfter=HWND_BOTTOM;
    }
    if(message==WM_NCDESTROY)RemovePropW(window,WindowGeneration);
    return DefWindowProcW(window,message,w,l);
}

Mapping mapping;
EyeWindow eyes[2];
Object<IDirect3DSurface9> stamp;
IDirect3DDevice9* owner=nullptr;
HWND focus=nullptr;
RECT screen{};
WindowOffer offer{};
Frame frame{};
bool staged[2]{},selected=false;
D3DFORMAT format=D3DFMT_UNKNOWN;
unsigned generation=0,serial=0;
DWORD offeredAt=0,lastScene=0,displayCheck=0,retryAt=0;
DWORD lastProbe=0,timeoutRetryMs=2000;
std::atomic<bool> active{false};
std::atomic<Fault> lastFault{Fault::Inactive};
std::atomic<HRESULT> lastResult{S_OK};
std::atomic<std::uint64_t> submitted{0},failed{0},fallbacks{0};
std::atomic<HWND> gameWindow{nullptr};

void Stop(){
    if(active.exchange(false))++fallbacks;
    if(offer.generation&&mapping.view)Write(mapping.view->windows,WindowOffer{});
    frame={};
    offer={};staged[0]=staged[1]=false;
    for(auto& eye:eyes)eye.Close();
    stamp.Reset();
    owner=nullptr;
    focus=nullptr;
}
bool Fail(Fault fault,HRESULT result){
    lastFault=fault;
    lastResult=result;
    ++failed;
    Stop();
    const auto delay=fault==Fault::ConsumerTimeout?timeoutRetryMs:2000;
    if(fault==Fault::ConsumerTimeout&&timeoutRetryMs<16000)timeoutRetryMs*=2;
    retryAt=GetTickCount()+delay;
    return false;
}
bool Check(HRESULT hr,Fault fault){return SUCCEEDED(hr)||Fail(fault,hr);}

bool MonitorRect(RECT& rect){
    MONITORINFO monitor{};
    monitor.cbSize=sizeof(monitor);
    if(!GetMonitorInfoW(MonitorFromWindow(focus,MONITOR_DEFAULTTOPRIMARY),&monitor))return false;
    rect=monitor.rcMonitor;
    return true;
}
bool Fits(const RECT& rect,unsigned width,unsigned height){
    return rect.right>rect.left&&rect.bottom>rect.top&&width<=unsigned(rect.right-rect.left)&&
        height<=unsigned(rect.bottom-rect.top);
}

bool Open(IDirect3DDevice9* device,const D3DSURFACE_DESC& desc,DWORD now){
    Stop();
    if(!ValidSize(desc.Width,desc.Height)||(desc.Format!=D3DFMT_A8R8G8B8&&desc.Format!=D3DFMT_X8R8G8B8))
        return Fail(Fault::Backbuffer,E_INVALIDARG);
    D3DDEVICE_CREATION_PARAMETERS params{};
    if(SUCCEEDED(device->GetCreationParameters(&params)))focus=params.hFocusWindow;
    Object<IDirect3DSwapChain9> mainChain;
    D3DPRESENT_PARAMETERS present{};
    if(FAILED(device->GetSwapChain(0,mainChain.Put()))||FAILED(mainChain->GetPresentParameters(&present)))
        return Fail(Fault::Display,E_NOTIMPL);
    if(present.hDeviceWindow)focus=present.hDeviceWindow;
    gameWindow.store(focus,std::memory_order_relaxed);
    if(!present.Windowed)return Fail(Fault::Display,E_NOTIMPL);
    if(!MonitorRect(screen)||!Fits(screen,desc.Width,desc.Height))return Fail(Fault::Display,E_INVALIDARG);
    const auto pid=GetCurrentProcessId();
    const auto birth=ProcessCreation(GetCurrentProcess());
    if(!mapping.Open(pid,birth,true))return Fail(Fault::Window,E_FAIL);
    if(!++generation)++generation;
    const auto instance=GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc=WindowProc;
    wc.hInstance=instance;
    wc.lpszClassName=WindowClass;
    if(!RegisterClassW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)
        return Fail(Fault::Window,HRESULT_FROM_WIN32(GetLastError()));

    WindowOffer next{generation,desc.Width,desc.Height,{}};
    for(unsigned side=0;side<2;++side){
        auto& eye=eyes[side];
        eye.window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,WindowClass,
            side?L"Blood Money VR - right eye":L"Blood Money VR - left eye",
            WS_POPUP|WS_DISABLED,screen.left,screen.top,desc.Width,desc.Height,nullptr,nullptr,instance,nullptr);
        if(!eye.window||!SetPropW(eye.window,WindowGeneration,reinterpret_cast<HANDLE>(std::uintptr_t(generation))))
            return Fail(Fault::Window,E_FAIL);
        next.handles[side]=reinterpret_cast<std::uintptr_t>(eye.window);

        D3DPRESENT_PARAMETERS swap{};
        swap.Windowed=TRUE;
        swap.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
        swap.BackBufferCount=1;
        swap.hDeviceWindow=eye.window;
        swap.SwapEffect=D3DSWAPEFFECT_DISCARD;
        swap.BackBufferWidth=desc.Width;
        swap.BackBufferHeight=desc.Height;
        swap.BackBufferFormat=desc.Format;
        if(!Check(device->CreateAdditionalSwapChain(&swap,eye.chain.Put()),Fault::Swapchain)||
           !Check(eye.chain->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,eye.buffer.Put()),Fault::Swapchain))
            return false;
    }
    // Keep both swapchains off the desktop until their windows can be shown
    // at the bottom and without activation in a single operation per eye.
    for(const auto& eye:eyes)
        if(!SetWindowPos(eye.window,HWND_BOTTOM,0,0,0,0,SWP_SHOWWINDOW|SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE)||
           !IsWindowVisible(eye.window))return Fail(Fault::Window,E_FAIL);
    if(!Check(device->CreateOffscreenPlainSurface(MarkerWidth,1,desc.Format,D3DPOOL_SYSTEMMEM,stamp.Put(),nullptr),Fault::Swapchain))return false;
    owner=device;
    format=desc.Format;
    offeredAt=displayCheck=now;
    lastProbe=0;
    offer=next;
    lastFault=Fault::None;
    lastResult=S_OK;
    Write(mapping.view->windows,offer);
    return true;
}

bool ReceiverAlive(DWORD now){
    Receiver reply{};
    const bool replied=Read(mapping.view->receiver,reply)&&reply.generation==offer.generation;
    if(replied&&reply.fault!=Fault::None)return Fail(reply.fault,reply.result);
    const bool receiving=replied&&reply.tick&&DWORD(now-reply.tick)<=MaxAgeMs;
    if(receiving)timeoutRetryMs=2000;
    if(active.exchange(receiving)&&!receiving)++fallbacks;
    const auto since=replied&&reply.tick?reply.tick:offeredAt;
    return DWORD(now-since)<=StartupMs||Fail(Fault::ConsumerTimeout,HRESULT_FROM_WIN32(WAIT_TIMEOUT));
}

bool TagEye(unsigned side){
    D3DLOCKED_RECT locked{};
    if(!Check(stamp->LockRect(&locked,nullptr,0),Fault::Marker))return false;
    if(!locked.pBits||locked.Pitch<LONG(MarkerWidth*4)){
        stamp->UnlockRect();
        return Fail(Fault::Marker,E_FAIL);
    }
    auto* bits=static_cast<std::uint32_t*>(locked.pBits);
    for(unsigned x=0;x<MarkerWidth;++x)bits[x]=MarkerPixel(frame.serial,offer.generation,side,x);
    const HRESULT unlock=stamp->UnlockRect();
    if(!Check(unlock,Fault::Marker))return false;
    const RECT one{0,0,MarkerWidth,1};
    const POINT offsets[MarkerCount]{
        {LONG(MarkerX(offer.width,0)),LONG(MarkerY(offer.height,0))},
        {LONG(MarkerX(offer.width,1)),LONG(MarkerY(offer.height,1))}
    };
    for(const auto& offset:offsets)
        if(!Check(owner->UpdateSurface(stamp.p,&one,eyes[side].buffer.p,&offset),Fault::Marker))return false;
    return true;
}
}

void Stage(IDirect3DDevice9* device,IDirect3DSurface9* back,unsigned eye){
    const DWORD now=GetTickCount();
    if(eye==0){
        frame={};staged[0]=staged[1]=false;selected=false;
        if(VRIPC::RecorderActive(GetCurrentProcessId())){if(owner)Stop();return;}
        if(retryAt&&static_cast<LONG>(now-retryAt)<0)return;
    }else if(!owner||!staged[0])return;
    PhysicalCoordinates coordinates;
    D3DSURFACE_DESC desc{};
    if(!back||!Check(back->GetDesc(&desc),Fault::Backbuffer))return;
    const bool changed=device!=owner||desc.Width!=offer.width||desc.Height!=offer.height||desc.Format!=format;
    if(changed&&(eye!=0||!Open(device,desc,now)))return;
    if(eye==0&&DWORD(now-displayCheck)>=500){
        RECT current{};
        displayCheck=now;
        if(!MonitorRect(current)||!EqualRect(&current,&screen)){Fail(Fault::Display,E_INVALIDARG);return;}
    }
    if(eye==0){
        if(!ReceiverAlive(now))return;
        lastScene=now;
        // While CPU supplies every scene pair, sample WGC for recovery
        // without paying for two additional copies and Presents every frame.
        if(!active.load()){
            if(lastProbe&&DWORD(now-lastProbe)<40)return;
            lastProbe=now;
        }
    }
    staged[eye]=Check(device->StretchRect(back,nullptr,eyes[eye].buffer.p,nullptr,D3DTEXF_NONE),Fault::Copy);
    if(eye==0)selected=staged[0]&&active.load();
}

bool Selected(){return selected;}
void Metadata(unsigned eye,const VRIPC::EyeMetadata& metadata){
    if(!staged[eye])return;
    frame.eyes[eye]=metadata;
    if(eye)frame.eyes[eye].tick=frame.eyes[0].tick;
}

bool Finish(bool complete,Present present){
    const bool ready=complete&&staged[0]&&staged[1]&&PairMetadata(frame,offer);
    staged[0]=staged[1]=false;
    if(!ready)return false;
    if(!++serial)++serial;
    frame.serial=serial;frame.generation=offer.generation;
    if(!TagEye(0)||!TagEye(1))return false;
    Write(mapping.view->frames[frame.serial%SlotCount],frame);
    for(auto& window:eyes)
        if(!Check(present(window.chain.p),Fault::Present))return false;
    ++submitted;
    return true;
}
void Idle(){
    if(owner&&DWORD(GetTickCount()-lastScene)>900)Stop();
}
void Reset(){
    Stop();
    retryAt=0;timeoutRetryMs=2000;selected=false;
}
ProducerStats ProducerSnapshot(){
    return {submitted.load(),failed.load(),fallbacks.load(),active.load(),lastFault.load(),lastResult.load()};
}
HWND GameWindow(){return gameWindow.load(std::memory_order_relaxed);}
}
