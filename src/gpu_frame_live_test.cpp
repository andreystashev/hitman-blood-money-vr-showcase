// Exercise the production ring, bridge and OpenXR upload across x86/x64.
// The older probe supplies only native-device setup helpers and pixel oracle.
#define wmain ResearchProbeEntry
#include "d3d9_on12_probe.cpp"
#undef wmain
#ifdef _WIN64
#define wmain OpenXRHostEntry
#include "openxr_host.cpp"
#undef wmain
#include "gpu_frame_upload_test.cpp"
#else
#include "vr_bridge.cpp"
#endif

struct LiveControl {
  DWORD pid;
  LUID adapter;
  volatile LONG request, ack, error, stop;
  char message[256];
};
struct LiveMap {
  Handle handle;
  LiveControl *p = nullptr;
  ~LiveMap() {
    if (p)
      UnmapViewOfFile(p);
  }
  void Open(DWORD pid, bool create) {
    const auto name =
        L"Local\\BloodMoneyVR-GPURingTest-" + std::to_wstring(pid);
    handle.p =
        create
            ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                 0, sizeof(LiveControl), name.c_str())
            : OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name.c_str());
    Check(handle.p, "live control section");
    p = static_cast<LiveControl *>(MapViewOfFile(handle.p, FILE_MAP_ALL_ACCESS,
                                                 0, 0, sizeof(LiveControl)));
    Check(p, "live control view");
    if (create) {
      std::memset(p, 0, sizeof(*p));
      p->pid = pid;
    }
  }
};
void CheckPeer(LiveControl &control, HANDLE peer, Clock::time_point since) {
  if (Read(control.error))
    throw std::runtime_error(control.message);
  Alive(peer);
  Check(Ms(since) < 10000, "bounded live transport timeout");
}
#ifndef _WIN64
void ChildOutput(STARTUPINFOW &si, Handle &out, Handle &error) {
  si.cb = sizeof(si);
  Check(DuplicateHandle(GetCurrentProcess(), GetStdHandle(STD_OUTPUT_HANDLE),
                         GetCurrentProcess(), &out.p, 0, TRUE, DUPLICATE_SAME_ACCESS) &&
            DuplicateHandle(GetCurrentProcess(), GetStdHandle(STD_ERROR_HANDLE),
                              GetCurrentProcess(), &error.p, 0, TRUE, DUPLICATE_SAME_ACCESS),
        "inheritable fixture output handles");
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdOutput = out.p;
  si.hStdError = error.p;
}
#endif
#ifdef _WIN64
XrResult XRAPI_PTR LiveAcquire(XrSwapchain, const XrSwapchainImageAcquireInfo *,
                               std::uint32_t *index) {
  *index = 0;
  return XR_SUCCESS;
}
XrResult XRAPI_PTR LiveWait(XrSwapchain, const XrSwapchainImageWaitInfo *) {
  return XR_SUCCESS;
}
XrResult XRAPI_PTR LiveRelease(XrSwapchain,
                               const XrSwapchainImageReleaseInfo *) {
  return XR_SUCCESS;
}
int LiveConsume(DWORD pid, bool direct) {
  if (direct)
    Check(UploadBench::Run() == 0, "direct upload oracle and GPU timestamps");
  LiveMap control;
  control.Open(pid, false);
  auto &state = *control.p;
  try {
    Com<IDXGIFactory4> factory;
    Com<IDXGIAdapter1> adapter;
    Hr(CreateDXGIFactory1(__uuidof(IDXGIFactory4), (void **)factory.put()),
       "DXGI factory");
    Hr(factory->EnumAdapterByLuid(state.adapter, __uuidof(IDXGIAdapter1),
                                  (void **)adapter.put()),
       "source adapter");
    OpenXRRenderer renderer;
    D3D_FEATURE_LEVEL level{};
    Hr(D3D11CreateDevice(adapter.p, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                         D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                         D3D11_SDK_VERSION, &renderer.device, &level,
                         &renderer.context),
       "host D3D11");
    renderer.sourcePid = pid;
    renderer.format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    renderer.api.AcquireSwapchainImage = LiveAcquire;
    renderer.api.WaitSwapchainImage = LiveWait;
    renderer.api.ReleaseSwapchainImage = LiveRelease;
    GPUFrame::Consumer gpu;
    Check(gpu.Open(pid, renderer.device, renderer.context, true, direct), gpu.reason);
    Source source;
    Check(source.Open(pid), "production source mapping");
    CapturedEye eyes[2];
    Com<ID3D11Texture2D> target, readback;
    std::shared_ptr<GPUFrame::ImageLease> stale;
    unsigned width = 0, height = 0, verified = 0;
    LONG handled = 0;
    InterlockedExchange(&state.ack, -1);
    const auto start = Clock::now();
    while (!Read(state.stop)) {
      gpu.Tick();
      ReadEyes(*source.shared, eyes, 0, renderer.duplicateMonoReads,
               renderer.duplicateMonoBytes, &gpu);
      const auto request = Read(state.request);
      if (request > handled) {
        const unsigned side = request % 3 == 0 ? 0 : request % 2;
        auto &eye = eyes[side];
        const auto &meta = eye.policy.metadata;
        if (eye.policy.available && meta.frameId == unsigned(request)) {
          if (meta.width != width || meta.height != height) {
            width = meta.width;
            height = meta.height;
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = width;
            desc.Height = height;
            desc.ArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
            desc.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET;
            Hr(renderer.device->CreateTexture2D(&desc, nullptr, target.put()),
               "XR test image");
            desc.Usage = D3D11_USAGE_STAGING;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.BindFlags = 0;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            Hr(renderer.device->CreateTexture2D(&desc, nullptr, readback.put()),
               "pixel oracle");
            renderer.chains[0].images = {
                {XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR, nullptr, target.p}};
            renderer.chains[0].uploaded.Invalidate();
            renderer.chains[0].gpuTargets.clear();
          }
          Check(renderer.Upload(0, eye, side), "production OpenXR upload");
          Control oracle{};
          oracle.width = width;
          oracle.height = height;
          Validate(renderer.context, target.p, readback.p, oracle, request);
          const auto calls = renderer.uploadCalls;
          Check(renderer.Upload(0, eye, side) && renderer.uploadCalls == calls,
                "unchanged GPU image reused");
          if (direct && request != 12 && request != 21) {
            Check(eye.gpuLease && eye.gpuLease->used, "direct shared texture lease");
            auto &slot = gpu.shared->slots[eye.gpuLease->slotIndex];
            Check(GPUFrame::Atomic(slot.state) == GPUFrame::Reading,
                  "GPU upload retains source slot until last use");
            if (request == 7)
              stale = eye.gpuLease;
            if (request == 9) {
              Check(stale && stale->generation != eye.gpuLease->generation,
                    "old resources survive producer reset");
              stale.reset();
              Check(GPUFrame::Atomic(slot.state) == GPUFrame::Reading,
                    "old lease cannot release a new generation slot");
            }
            // Scope/mono may read the same shared image for both eye uploads.
            renderer.chains[0].uploaded.Invalidate();
            Check(renderer.Upload(0, eye, side), "leased image permits repeat upload");
            Validate(renderer.context, target.p, readback.p, oracle, request);
          }
          ++verified;
          handled = request;
          InterlockedExchange(&state.ack, request);
        }
      }
      Check(Ms(start) < 60000, "live consumer time limit");
      Sleep(1);
    }
    Check(verified == 24 && gpu.copies >= 22, "all live ring images validated");
    Check(!direct || (gpu.directReads == gpu.copies &&
                      renderer.gpuDirectUploads > 0 && !renderer.gpuUploadFallbacks),
          "direct mode omits all intermediate host copies");
    std::printf("GPU ring x64: %u complete images verified through production "
                "OpenXR upload; GPU reads=%llu, duplicate skips=%llu, direct uploads=%llu.\n",
                verified, (unsigned long long)gpu.copies,
                (unsigned long long)renderer.skippedUploads,
                (unsigned long long)renderer.gpuDirectUploads);
    return 0;
  } catch (const std::exception &e) {
    std::snprintf(state.message, sizeof(state.message), "%s", e.what());
    InterlockedExchange(&state.error, 1);
    throw;
  }
}
#else
void CheckRingWatchdog() {
  GPUFrame::Producer probe;
  for (DWORD tick = 0; tick < 2000; tick += 100)
    Check(!probe.RingStalled(0, tick), "short busy interval keeps GPU path");
  Check(!probe.RingStalled(1, 2000), "other eye has a separate timeout");
  Check(probe.RingStalled(0, 2000), "continuous stall reaches timeout");
  Check(!probe.RingStalled(0, 3000), "resume restarts watchdog interval");
  probe.Invalidate();
  const DWORD wrap = 0xfffffc00u;
  for (DWORD elapsed = 0; elapsed < 2000; elapsed += 100)
    Check(!probe.RingStalled(0, DWORD(wrap + elapsed)),
          "watchdog tolerates tick counter wrap");
  Check(probe.RingStalled(0, DWORD(wrap + 2000)),
        "wrapped timeout remains bounded");
}
int LiveProduce(const wchar_t *consumer, bool direct) {
  CheckRingWatchdog();
  const DWORD pid = GetCurrentProcessId();
  LiveMap control;
  control.Open(pid, true);
  auto &state = *control.p;
  wchar_t system[MAX_PATH]{};
  Check(GetSystemDirectoryW(system, MAX_PATH) > 0, "system path");
  Library library;
  const auto path = std::wstring(system) + L"\\d3d9.dll";
  library.p =
      LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  Check(library.p, "native D3D9");
  const auto create =
      reinterpret_cast<IDirect3D9 *(WINAPI *)(UINT, Args9On12 *, UINT)>(
          GetProcAddress(library.p, "Direct3DCreate9On12"));
  Check(create, "On12 export");
  Args9On12 args{};
  args.enable = TRUE;
  Com<IDirect3D9> api;
  api.p = create(D3D_SDK_VERSION, &args, 1);
  Check(api.p, "On12 factory");
  Window window;
  window.p =
      CreateWindowExW(0, L"STATIC", L"GPU ring fixture", WS_POPUP, 0, 0, 96, 64,
                      nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  Check(window.p, "hidden window");
  D3DPRESENT_PARAMETERS pp{};
  pp.Windowed = TRUE;
  pp.hDeviceWindow = window.p;
  pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
  pp.BackBufferWidth = 96;
  pp.BackBufferHeight = 64;
  pp.BackBufferFormat = D3DFMT_A8R8G8B8;
  pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
  Com<IDirect3DDevice9> device;
  Hr(api->CreateDevice(0, D3DDEVTYPE_HAL, window.p,
                       D3DCREATE_HARDWARE_VERTEXPROCESSING |
                           D3DCREATE_FPU_PRESERVE | D3DCREATE_NOWINDOWCHANGES,
                       &pp, device.put()),
     "On12 device");
  Com<Device9On12> bridge;
  Com<ID3D12Device> d12;
  Hr(device->QueryInterface(iid9on12, (void **)bridge.put()), "9On12 bridge");
  Hr(bridge->GetD3D12Device(__uuidof(ID3D12Device), (void **)d12.put()),
     "underlying GPU");
  state.adapter = d12->GetAdapterLuid();
  VRBridge::Initialize(L".", nullptr);
  VRBridge::SetGPUTransport(true);
  Check(VRBridge::SetBackend(VRBackend::Kind::OpenXR), "OpenXR backend");
  Check(VRBridge::OpenMapping(), "production frame mappings");
  auto *frames = VRBridge::mapping.load();
  VRBridge::requested = true;
  InterlockedExchange(&frames->captureEnabled, 1);
  Child child;
  Handle out, error;
  STARTUPINFOW si{};
  ChildOutput(si, out, error);
  auto command = L"\"" + std::wstring(consumer) + L"\" --live-consume " +
                 std::to_wstring(pid) + (direct ? L" --direct" : L"");
  Check(CreateProcessW(consumer, command.data(), nullptr, nullptr, TRUE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &si, &child.p),
        "x64 GPU consumer");
  auto wait = Clock::now();
  while (Read(state.ack) != -1) {
    CheckPeer(state, child.p.hProcess, wait);
    Sleep(1);
  }
  Com<IDirect3DSurface9> back;
  Hr(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, back.put()),
     "game backbuffer");
  D3DMULTISAMPLE_TYPE samples = D3DMULTISAMPLE_NONE;
  for (const auto candidate : {D3DMULTISAMPLE_4_SAMPLES,
                               D3DMULTISAMPLE_2_SAMPLES}) {
    DWORD quality = 0;
    if (SUCCEEDED(api->CheckDeviceMultiSampleType(
            0, D3DDEVTYPE_HAL, pp.BackBufferFormat, TRUE, candidate, &quality)) &&
        quality) {
      samples = candidate;
      break;
    }
  }
  for (unsigned frame = 1; frame <= 24; ++frame) {
    if (frame == 9 || frame == 17 || frame == 22) {
      VRBridge::ResetGPU();
      back.p->Release();
      back.p = nullptr;
      pp.BackBufferWidth = frame == 9 ? 2560 : frame == 17 ? 3840 : 96;
      pp.BackBufferHeight = frame == 9 ? 1600 : frame == 17 ? 2160 : 64;
      pp.MultiSampleType = frame == 9 ? samples : D3DMULTISAMPLE_NONE;
      Hr(device->Reset(&pp), "game device Reset");
      Hr(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, back.put()),
         "resized backbuffer");
      D3DSURFACE_DESC desc{};
      Hr(back->GetDesc(&desc), "resized backbuffer description");
      Check(desc.MultiSampleType == pp.MultiSampleType, "actual sample mode");
      if (frame == 9)
        std::printf("GPU pixel verification at 2560x1600, MSAA=%u\n",
                    static_cast<unsigned>(desc.MultiSampleType));
    }
    const auto width = pp.BackBufferWidth, height = pp.BackBufferHeight;
    for (unsigned k = 0; k < 4; ++k) {
      D3DRECT rect{LONG(k % 2 ? width / 2 : 0), LONG(k >= 2 ? height / 2 : 0),
                   LONG(k % 2 ? width : width / 2),
                   LONG(k >= 2 ? height : height / 2)};
      Hr(device->Clear(1, &rect, D3DCLEAR_TARGET, Color(frame, k) & 0x00ffffff,
                       1, 0),
         "draw changing RGB with zero alpha");
    }
    VRIPC::EyeMetadata meta{};
    meta.width = width;
    meta.height = height;
    meta.stride = width * 4;
    meta.frameId = frame;
    meta.headOrientation[3] = 1;
    meta.poseValid = frame % 3 == 0 ? VRIPC::kUiFrame : VRIPC::kSceneFrame;
    for (auto &v : meta.fov)
      v = 1;
    const unsigned mask = frame % 3 == 0 ? 3 : 1u << (frame % 2);
    int result = -1;
    wait = Clock::now();
    if (frame == 1) {
      meta.tick = GetTickCount();
      InterlockedExchange(&frames->hostReady, 1);
      InterlockedExchange(&frames->hostHeartbeatTick, meta.tick);
      Check(VRBridge::PublishGPU(mask, device.p, back.p, meta) == 0 &&
                VRBridge::gpu->preparing && !VRBridge::gpu->active,
            "first capture queues D3D12 allocation without blocking or reading pixels");
      VRBridge::ResetGPU();
      Check(!VRBridge::gpu->active && VRBridge::gpu->preparing->invalidated,
            "reset discards an outstanding GPU generation");
    }
    if (frame == 12 || frame == 21) {
      // A recorder/Bink frame must cross GPU -> CPU -> GPU without
      // mixing cached eyes, even when per-eye sequences repeat.
      meta.tick = GetTickCount();
      InterlockedExchange(&frames->hostHeartbeatTick, meta.tick);
      if (frame == 21)
        Check(VRBridge::PublishGPU(mask, device.p, back.p, meta) == -1,
              "stalled device stays on CPU until reset");
      std::vector<std::uint32_t> pixels(size_t(width) * height);
      for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < width; ++x)
          pixels[size_t(y) * width + x] = Color(
              frame, (y >= height / 2 ? 2 : 0) + (x >= width / 2 ? 1 : 0));
      Check(VRBridge::Publish(
                0, meta,
                reinterpret_cast<const unsigned char *>(pixels.data())) &&
                VRBridge::Publish(
                    1, meta,
                    reinterpret_cast<const unsigned char *>(pixels.data())),
            "CPU compatibility publication");
      result = 1;
    }
    while (result != 1) {
      meta.tick = GetTickCount();
      InterlockedExchange(&frames->hostReady, 1);
      InterlockedExchange(&frames->hostHeartbeatTick, meta.tick);
      result = VRBridge::PublishGPU(mask, device.p, back.p, meta);
      CheckPeer(state, child.p.hProcess, wait);
      if (result != 1)
        Sleep(1);
    }
    Check(VRBridge::Snapshot().gpuActive == (frame != 12 && frame != 21),
          "diagnostics follow the current CPU/GPU transport");
    InterlockedExchange(&state.request, frame);
    wait = Clock::now();
    while (Read(state.ack) != LONG(frame)) {
      CheckPeer(state, child.p.hProcess, wait);
      Sleep(1);
    }
    if (frame == 4) {
      LONG saved[4]{};
      for (unsigned i = 0; i < 4; ++i)
        saved[i] = InterlockedExchange(&VRBridge::gpu->shared->slots[i].state,
                                       GPUFrame::Reading);
      const auto began = Clock::now();
      Check(VRBridge::PublishGPU(mask, device.p, back.p, meta) == 0,
            "busy ring drops without CPU fallback");
      Check(Ms(began) < 100, "render thread does not wait for full ring");
      for (unsigned i = 0; i < 4; ++i)
        InterlockedExchange(&VRBridge::gpu->shared->slots[i].state, saved[i]);
    }
    if (frame == 7) {
      wchar_t name[100];
      VRIPC::RecorderLeaseName(name, 100, pid);
      Handle lease;
      lease.p = CreateEventW(nullptr, TRUE, FALSE, name);
      Check(lease.p, "recorder lease");
      Check(VRBridge::PublishGPU(mask, device.p, back.p, meta) == -1,
            "active recorder requests CPU fallback");
    }
    if (frame == 20) {
      auto &gpu = *VRBridge::gpu;
      for (auto &slot : gpu.shared->slots)
        InterlockedExchange(&slot.state, GPUFrame::Reading);
      Check(VRBridge::PublishGPU(mask, device.p, back.p, meta) == 0,
            "short consumer stall drops without blocking");
      // Advance only the watchdog's history; no wall-clock sleep or driver
      // hang is needed to exercise the actual production failure path.
      const unsigned ring = mask == 2 ? 1 : 0;
      const DWORD now = GetTickCount();
      gpu.busySince[ring] = now - 2000;
      gpu.lastBusyTick[ring] = now;
      const auto failures = gpu.failures;
      const auto began = Clock::now();
      Check(VRBridge::PublishGPU(mask, device.p, back.p, meta) == -1 &&
                gpu.failures == failures + 1 &&
                !std::strcmp(gpu.reason, "gpu_ring_stalled_cpu_fallback"),
            "stalled ring returns to CPU compatibility path");
      Check(Ms(began) < 100, "stall fallback never waits for the GPU");
      Check(VRBridge::PublishGPU(mask, device.p, back.p, meta) == -1 &&
                gpu.failures == failures + 1,
            "failed GPU device is not retried every frame");
      // Frame 21 validates CPU pixels after the stall, then 22..24 validate
      // GPU recovery and pixel contents after reset.
    }
    if (frame == 21)
      VRBridge::ResetGPU();
  }
  Check(VRBridge::gpu->copies == 22 && VRBridge::gpu->busy >= 1,
        "no duplicate mono GPU publications");
  const auto beforePair=VRBridge::Snapshot();
  VRIPC::EyeMetadata pair{};
  pair.width=pp.BackBufferWidth;pair.height=pp.BackBufferHeight;pair.stride=pair.width*4;
  pair.poseValid=VRIPC::kSceneFrame;pair.headOrientation[3]=1;
  for(auto& tangent:pair.fov)tangent=1;
  const auto stageEye=[&](unsigned mask,std::uint64_t frameId){
    pair.frameId=frameId;
    const auto since=Clock::now();
    for(;;){
      pair.tick=GetTickCount();
      InterlockedExchange(&frames->hostHeartbeatTick,pair.tick);
      const auto result=VRBridge::PublishGPU(mask,device.p,back.p,pair,true);
      Check(result>=0&&Ms(since)<200,"stereo eye can reserve a GPU slot");
      if(result==1)break;
      Sleep(1);
    }
  };
  stageEye(1,25);
  Check(VRBridge::Snapshot().leftSequence==beforePair.leftSequence,
        "the published left eye survives a pending right eye");
  VRBridge::FinishScenePair(false);
  Check(VRBridge::PublishGPU(2,device.p,back.p,pair,true)==-1,
        "aborted GPU pair cannot publish a stray right eye");
  stageEye(1,26);
  stageEye(2,27);
  Check(VRBridge::Snapshot().rightSequence==beforePair.rightSequence,
        "only a validated pair is exposed");
  auto& rightSlot=VRBridge::gpu->shared->slots[VRBridge::pendingPair[1].slot];
  const auto fenceValue=rightSlot.value;
  rightSlot.value=UINT64_MAX-1;
  VRBridge::FinishScenePair(true);
  Check(VRBridge::Snapshot().leftSequence==beforePair.leftSequence&&
            VRBridge::Snapshot().rightSequence==beforePair.rightSequence,
        "a replay is withheld until both GPU copies can be read");
  rightSlot.value=fenceValue;
  const auto publishStart=Clock::now();
  while(!VRBridge::PublishReadyOn12Pair(VRBridge::EpochFor(VRIPC::kGPU))){
    Check(Ms(publishStart)<1000,"confirmed stereo copy fence completed");
    Sleep(1);
  }
  Check(frames->eyes[0].metadata.frameId==26&&frames->eyes[1].metadata.frameId==27&&
            VRBridge::Snapshot().leftSequence==beforePair.leftSequence+2&&
            VRBridge::Snapshot().rightSequence==beforePair.rightSequence+2,
        "GPU stereo pair publishes both captured eyes together");
  InterlockedExchange(&state.stop, 1);
  Check(WaitForSingleObject(child.p.hProcess, 10000) == WAIT_OBJECT_0,
        "consumer exits");
  DWORD code = 1;
  GetExitCodeProcess(child.p.hProcess, &code);
  Check(code == 0, "consumer result");
  VRBridge::ResetGPU();
  std::puts("GPU ring x86: stereo/mono, opaque alpha, 2K/4K/reset, recorder "
            "fallback, nonblocking busy ring and stall recovery passed.");
  return 0;
}
#endif
int wmain(int argc, wchar_t **argv) {
  try {
#ifdef _WIN64
    Check((argc == 3 || argc == 4) && std::wcscmp(argv[1], L"--live-consume") == 0,
          "consumer args");
    return LiveConsume(std::wcstoul(argv[2], nullptr, 10), argc == 4);
#else
    Check(argc == 2 || argc == 3, "producer args");
    const auto result = LiveProduce(argv[1], argc == 3);
    if (result || argc == 3)
      return result;
    // Run both modes in separate producer processes so their native device,
    // mappings and counters start clean, within the same serialized fixture.
    Child child;
    Handle out, error;
    STARTUPINFOW si{}; ChildOutput(si, out, error);
    auto command = L"\"" + std::wstring(argv[0]) + L"\" \"" + argv[1] + L"\" --direct";
    Check(CreateProcessW(argv[0], command.data(), nullptr, nullptr, TRUE,
                         CREATE_NO_WINDOW, nullptr, nullptr, &si, &child.p),
          "direct-mode producer process");
    Check(WaitForSingleObject(child.p.hProcess, 60000) == WAIT_OBJECT_0,
          "bounded direct-mode test");
    DWORD code = 1;
    GetExitCodeProcess(child.p.hProcess, &code);
    Check(code == 0, "direct-mode producer result");
    return 0;
#endif
  } catch (const std::exception &e) {
    std::fprintf(stderr, "GPU live test failed: %s\n", e.what());
    return 1;
  }
}
