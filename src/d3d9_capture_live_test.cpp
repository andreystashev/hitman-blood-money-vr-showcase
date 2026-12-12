// Native D3D9/MinHook startup test in a separate process and hidden window.
// No game, headset, controller input or VR runtime is started.
#include "d3d9_capture.cpp"
#include "frame_copy.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
unsigned frames=0,boundaries=0;
D3D9Capture::PairedEye pairEye=D3D9Capture::PairedEye::None;
unsigned leftStages=0,pairedFrames=0;
constexpr D3DCOLOR leftColor=D3DCOLOR_XRGB(38,65,114),rightColor=D3DCOLOR_XRGB(197,103,27);
std::uint32_t expectedWidth=96,expectedHeight=64;
D3DCOLOR expected=D3DCOLOR_XRGB(40,80,120);
void Check(bool ok,const char* message){if(!ok){std::fprintf(stderr,"D3D9 live startup FAIL: %s\n",message);std::exit(1);}}
void Boundary(void*){++boundaries;}
D3D9Capture::PairedEye ReadbackEye(){return pairEye;}
bool StageEye(D3D9Capture::PairedEye eye,std::uint32_t width,std::uint32_t height,std::uint32_t tick,
              VRIPC::EyeMetadata& metadata){
    Check(width==3840&&height==2160,"paired eye metadata retains 4K");
    const bool right=eye==D3D9Capture::PairedEye::Right;
    if(!right)++leftStages;
    metadata.width=width;metadata.height=height;metadata.tick=tick;
    metadata.frameId=2ull*leftStages+right;
    return true;
}
bool PublishPair(const VRIPC::EyeMetadata& leftView,const VRIPC::EyeMetadata& rightView,
                 const std::uint8_t* left,const std::uint8_t* right,std::uint32_t stride){
    const auto width=leftView.width,height=leftView.height;
    Check(width==3840&&height==2160&&width==rightView.width&&height==rightView.height&&stride>=width*4,
          "paired readback retains both 4K eyes");
    Check(leftView.frameId==2ull*(pairedFrames+1)&&rightView.frameId==leftView.frameId+1,
          "deferred pixels keep both original eye identities");
    const D3DCOLOR expectedLeft=pairedFrames?rightColor:leftColor;
    const D3DCOLOR expectedRight=pairedFrames?leftColor:rightColor;
    Check(right==left+std::size_t(stride)*height,"right pixels start on second image");
    for(const auto offset:{std::size_t(0),std::size_t(stride)*(height/2)+(width/2)*4,
                           std::size_t(stride)*(height-1)+(width-1)*4}){
        const auto matches=[&](const std::uint8_t* pixel,D3DCOLOR color){
            return pixel[0]==(color&255)&&pixel[1]==((color>>8)&255)&&pixel[2]==((color>>16)&255);
        };
        Check(matches(left+offset,expectedLeft)&&matches(right+offset,expectedRight),"separate left and right pixels at center and corners");
    }
    ++pairedFrames;return true;
}
bool Sink(const std::uint8_t* pixels,bool opaque,std::uint32_t width,std::uint32_t height,
          std::uint32_t stride,std::uint64_t,std::uint32_t,void*){
    Check(width==expectedWidth&&height==expectedHeight,"real backbuffer dimensions");
    std::vector<std::uint8_t> owned(std::size_t(width)*height*4);
    Check(FrameCopy::BGRA(owned.data(),pixels,width,height,stride,opaque),"real readback pixels");
    for(const auto offset:{std::size_t(0),(std::size_t(height/2)*width+width/2)*4,(std::size_t(width)*height-1)*4})
        Check(owned[offset]==(expected&255)&&owned[offset+1]==((expected>>8)&255)&&owned[offset+2]==((expected>>16)&255)&&owned[offset+3]==255,
            "capture must come from the selected native device, including scaled frame corners");
    ++frames;return true;
}
void Present(IDirect3DDevice9* device,D3DCOLOR color){
    Check(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET,color,1,0)),"native clear");
    Check(SUCCEEDED(device->Present(nullptr,nullptr,nullptr,nullptr)),"native Present");
}
}
int main(int argc,char** argv){
    Check(argc<=2,"expected optional absolute D3D9 backend DLL path");
    HMODULE privateRuntime=nullptr;
    auto createD3D=&Direct3DCreate9;
    if(argc==2){
        std::wstring bundled;
        if(!std::strcmp(argv[1],"--dxvk")){
            wchar_t own[MAX_PATH]{};Check(GetModuleFileNameW(nullptr,own,MAX_PATH)!=0,"fixture executable path");
            bundled=own;bundled.resize(bundled.find_last_of(L"\\/")+1);bundled+=L"dxvk-test-d3d9.dll";
        }
        const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,argv[1],-1,nullptr,0);
        Check(count>1,"backend DLL path is UTF-8");
        std::vector<wchar_t> requested(static_cast<std::size_t>(count));
        Check(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,argv[1],-1,requested.data(),count)!=0,"decode backend DLL path");
        const auto* selected=bundled.empty()?requested.data():bundled.c_str();
        const DWORD capacity=GetFullPathNameW(selected,0,nullptr,nullptr);
        Check(capacity>0,"resolve backend DLL path");
        std::vector<wchar_t> absolute(capacity);
        Check(GetFullPathNameW(selected,capacity,absolute.data(),nullptr)<capacity,"absolute backend DLL path");
        privateRuntime=LoadLibraryExW(absolute.data(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        Check(privateRuntime!=nullptr,"load selected private D3D9 backend");
        createD3D=reinterpret_cast<decltype(createD3D)>(GetProcAddress(privateRuntime,"Direct3DCreate9"));
        Check(createD3D!=nullptr,"selected backend exports Direct3DCreate9");
    }
    const auto module=GetModuleHandleW(nullptr);
    const wchar_t* name=L"BloodMoneyCaptureStartupFixture";
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=module;wc.lpszClassName=name;
    Check(RegisterClassW(&wc)!=0,"hidden window class");
    const auto window=CreateWindowExW(0,name,name,WS_OVERLAPPEDWINDOW,0,0,128,128,nullptr,nullptr,module,nullptr);
    Check(window!=nullptr,"hidden window");
    auto* d3d=createD3D(D3D_SDK_VERSION);Check(d3d!=nullptr,"selected D3D9 runtime");
    D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow=window;pp.BackBufferWidth=96;pp.BackBufferHeight=64;
    pp.BackBufferFormat=D3DFMT_X8R8G8B8;pp.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
    IDirect3DDevice9* initial=nullptr;IDirect3DDevice9* replacement=nullptr;
    const auto create=[&](IDirect3DDevice9** out){return d3d->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,
        D3DCREATE_SOFTWARE_VERTEXPROCESSING|D3DCREATE_MULTITHREADED,&pp,out);};
    Check(SUCCEEDED(create(&initial)),"initial native device");
    Check(MH_Initialize()==MH_OK,"MinHook initialization");
    D3D9Capture::SetPairedReadback({ReadbackEye,StageEye,PublishPair});
    Check(D3D9Capture::Install(Sink,nullptr,Boundary,initial),"actual native Present/Reset hooks");
    D3D9Capture::SetGPUInteropProbe(true);
    D3D9Capture::SetEnabled(true);
    Present(initial,expected);Check(frames==1&&boundaries==1,"first frame and one boundary through actual hooked Present");
    const auto probe=D3D9Capture::Snapshot().gpuInteropProbe;
    Check(probe.attempted&&probe.attempts==1,"one opt-in capability probe on the real capture device");
    Check(!probe.supported||probe.descriptionValid,"GPU capability requires a validated native D3D11 texture");
    std::printf("GPU interop capability only: create=0x%08lx nativeOpen=0x%08lx reason=%s; CPU capture retained.\n",
        static_cast<unsigned long>(probe.createShared),static_cast<unsigned long>(probe.openShared),GPUInteropProbe::Reason(probe));
    Check(SUCCEEDED(create(&replacement)),"replacement native device");
    expected=D3DCOLOR_XRGB(100,150,200);
    Present(replacement,expected);Check(frames==2&&boundaries==2,"recover on first replacement frame without reinstallation");
    Check(D3D9Capture::Snapshot().sourceChanges==1,"native source replacement recorded");
    IDirect3DSwapChain9* extra=nullptr;
    Check(SUCCEEDED(replacement->CreateAdditionalSwapChain(&pp,&extra)),"additional native swapchain");
    IDirect3DSurface9* presented=nullptr;
    Check(SUCCEEDED(extra->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,&presented)),"additional chain backbuffer");
    // A valid presented chain need not be GetSwapChain(0). Give its backbuffer
    // a different colour from the implicit chain to verify the actual source.
    expected=D3DCOLOR_XRGB(10,200,30);
    Check(SUCCEEDED(replacement->ColorFill(presented,nullptr,expected)),"fill presented chain");
    presented->Release();
    Check(SUCCEEDED(extra->Present(nullptr,nullptr,nullptr,nullptr,0)),"additional native swapchain Present");
    Check(frames==3&&boundaries==3,"first additional-chain frame must reach the sink exactly once");extra->Release();
    D3D9Capture::SetFastPath(false);
    Present(replacement,expected);Check(frames==4&&boundaries==4&&D3D9Capture::resolveSurface,"default-pool readback");
    Check(SUCCEEDED(replacement->Reset(&pp)),"active native device Reset releases default-pool resources before the driver");
    Check(!D3D9Capture::resolveSurface,"active capture resources released");
    Present(replacement,expected);Check(frames==5&&boundaries==5,"real capture after Reset");
    D3DMULTISAMPLE_TYPE supported=D3DMULTISAMPLE_NONE;
    for(const auto samples:{D3DMULTISAMPLE_4_SAMPLES,D3DMULTISAMPLE_2_SAMPLES}){
        DWORD quality=0;
        if(SUCCEEDED(d3d->CheckDeviceMultiSampleType(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,pp.BackBufferFormat,TRUE,samples,&quality))&&quality){
            supported=samples;break;
        }
    }
    if(supported!=D3DMULTISAMPLE_NONE){
        auto large=pp;large.BackBufferWidth=2560;large.BackBufferHeight=1600;large.MultiSampleType=supported;
        Check(SUCCEEDED(replacement->Reset(&large)),"high-resolution MSAA backbuffer Reset");
        expectedWidth=2560;expectedHeight=1600;expected=D3DCOLOR_XRGB(30,100,170);
        Present(replacement,expected);Check(frames==6&&boundaries==6,"native-size MSAA reaches the sink through actual Present");
        auto stats=D3D9Capture::Snapshot();
        Check(stats.sourceWidth==2560&&stats.sourceHeight==1600&&stats.sourceMultisample==supported,"actual native source diagnostics");
        Check(D3D9Capture::resolveSurface!=nullptr&&!D3D9Capture::multisampleResolveSurface,"one native-size MSAA resolve without scaling");
        D3D9Capture::SetFastPath(true);expected=D3DCOLOR_XRGB(180,60,20);
        Present(replacement,expected);Check(frames==7&&boundaries==7,"oversized MSAA fast sink path");
        // Present an additional large MSAA chain whose pixels differ from the
        // implicit chain. Capture must still use the actual presented source.
        Check(SUCCEEDED(replacement->CreateAdditionalSwapChain(&large,&extra)),"additional oversized MSAA swapchain");
        Check(SUCCEEDED(extra->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,&presented)),"additional MSAA backbuffer");
        IDirect3DSurface9* implicit=nullptr;
        Check(SUCCEEDED(replacement->GetRenderTarget(0,&implicit)),"retain implicit render target");
        Check(SUCCEEDED(replacement->SetRenderTarget(0,presented)),"select additional MSAA render target");
        expected=D3DCOLOR_XRGB(20,170,90);
        Check(SUCCEEDED(replacement->Clear(0,nullptr,D3DCLEAR_TARGET,expected,1,0)),"clear additional MSAA target");
        Check(SUCCEEDED(replacement->SetRenderTarget(0,implicit)),"restore implicit render target");
        implicit->Release();presented->Release();
        Check(SUCCEEDED(extra->Present(nullptr,nullptr,nullptr,nullptr,0)),"additional oversized MSAA Present");
        Check(frames==8&&boundaries==8,"actual additional MSAA pixels reach the sink exactly once");extra->Release();
        Check(SUCCEEDED(replacement->Reset(&pp)),"Reset releases both native resolve targets");
        Check(!D3D9Capture::multisampleResolveSurface&&!D3D9Capture::resolveSurface&&!D3D9Capture::systemSurface,"all MSAA capture resources released before Reset");
        expectedWidth=96;expectedHeight=64;
        Present(replacement,expected);Check(frames==9&&boundaries==9,"return from large MSAA to native-size non-MSAA capture");
        std::printf("Native-size MSAA PASS: 2560x1600 %ux, real additional-chain pixels, fast/legacy sink and Reset.\n",static_cast<unsigned>(supported));
    }else{
        std::puts("Native-size MSAA SKIP: adapter supports neither 4x nor 2x windowed MSAA.");
    }
    auto fourK=pp;fourK.BackBufferWidth=3840;fourK.BackBufferHeight=2160;
    const auto beforeFourK=frames;
    Check(SUCCEEDED(replacement->Reset(&fourK)),"native 4K backbuffer Reset");
    expectedWidth=3840;expectedHeight=2160;expected=D3DCOLOR_XRGB(90,160,40);
    D3D9Capture::SetFastPath(true);Present(replacement,expected);
    Check(frames==beforeFourK+1&&boundaries==frames,"native 4K fast capture preserves dimensions and frame boundary");
    auto fourKStats=D3D9Capture::Snapshot();
    Check(fourKStats.sourceWidth==3840&&fourKStats.sourceHeight==2160&&fourKStats.width==3840&&fourKStats.height==2160,"4K capture is not downscaled");
    D3D9Capture::SetFastPath(false);expected=D3DCOLOR_XRGB(130,30,170);Present(replacement,expected);
    Check(frames==beforeFourK+2&&boundaries==frames,"native 4K legacy capture");
    D3D9Capture::SetFastPath(true);
    pairEye=D3D9Capture::PairedEye::Left;Present(replacement,leftColor);
    Check(leftStages==1&&pairedFrames==0&&frames==beforeFourK+2,"left Present stages metadata without borrowing pixels");
    Check(!D3D9Capture::pairedSurfaces.slots[0].system,"left-only frame does not allocate CPU readback");
    pairEye=D3D9Capture::PairedEye::Right;Present(replacement,rightColor);
    Check(pairedFrames==0,"the queued transfer cannot publish an unconfirmed render pair");
    D3D9Capture::FinishPairedReadback(true);
    const auto waitForPair=[](unsigned count){
        const DWORD began=GetTickCount();
        while(pairedFrames<count&&GetTickCount()-began<150){
            for(auto& slot:D3D9Capture::pairedSurfaces.slots)
                if(slot.fenced&&slot.pending)slot.ready->GetData(nullptr,0,D3DGETDATA_FLUSH);
            D3D9Capture::PublishReadyPairedImage(GetTickCount());
            if(pairedFrames<count)Sleep(1);
        }
        Check(pairedFrames==count&&D3D9Capture::Snapshot().pairedReadbacks==count,
              "one transfer per complete native 4K pair");
    };
    waitForPair(1);
    pairEye=D3D9Capture::PairedEye::Left;Present(replacement,rightColor);
    Check(leftStages==2&&pairedFrames==1,"another left stage is independent");
    pairEye=D3D9Capture::PairedEye::Right;Present(replacement,leftColor);
    D3D9Capture::FinishPairedReadback(true);
    waitForPair(2);
    pairEye=D3D9Capture::PairedEye::Left;Present(replacement,leftColor);
    Check(SUCCEEDED(replacement->Reset(&pp)),"return from 4K to small backbuffer");
    pairEye=D3D9Capture::PairedEye::Right;
    expectedWidth=96;expectedHeight=64;Present(replacement,expected);
    Check(frames==beforeFourK+3&&boundaries==frames+5&&pairedFrames==2,"capture recovers without pairing across Reset");
    D3D9Capture::NoteGpuCapture(100);
    D3D9Capture::NoteGpuCapture(2099);
    Check(D3D9Capture::systemSurface,"brief GPU warmup retains the CPU fallback");
    D3D9Capture::NoteGpuCapture(2100);
    Check(!D3D9Capture::systemSurface,"a sustained GPU path retires the CPU fallback");
    pairEye=D3D9Capture::PairedEye::None;
    Present(replacement,expected);
    Check(frames==beforeFourK+4&&D3D9Capture::systemSurface,"CPU fallback recreates a retired readback surface");
    D3D9Capture::SetEnabled(false);D3D9Capture::ReleaseResources();
    Check(MH_Uninitialize()==MH_OK,"hook cleanup");
    replacement->Release();initial->Release();d3d->Release();DestroyWindow(window);UnregisterClassW(name,module);
    if(privateRuntime)FreeLibrary(privateRuntime);
    std::puts("D3D9 capture PASS: first frame, device replacement, actual additional-chain pixels, native 4K, one boundary per Present and real Reset recovery.");
}
