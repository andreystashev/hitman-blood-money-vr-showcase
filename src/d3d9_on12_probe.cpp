// Opt-in headless experiment, not the live VR transport.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "d3d9_on12_api.hpp"
#include "frame_copy.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <d3d11_4.h>
#include <d3d12.h>
#include <d3d9.h>
#include <dxgi1_4.h>
#include <stdexcept>
#include <string>
#include <vector>
#include <windows.h>
template <class T> struct Com {
  T *p = nullptr;
  Com() = default;
  Com(const Com &) = delete;
  Com &operator=(const Com &) = delete;
  ~Com() {
    if (p)
      p->Release();
  }
  T **put() {
    if (p) {
      p->Release();
      p = nullptr;
    }
    return &p;
  }
  T *operator->() const { return p; }
};
struct Handle {
  HANDLE p = nullptr;
  Handle() = default;
  Handle(const Handle &) = delete;
  Handle &operator=(const Handle &) = delete;
  ~Handle() {
    if (p && p != INVALID_HANDLE_VALUE)
      CloseHandle(p);
  }
};
struct Library {
  HMODULE p = nullptr;
  ~Library() {
    if (p)
      FreeLibrary(p);
  }
};
struct Window {
  HWND p = nullptr;
  ~Window() {
    if (p)
      DestroyWindow(p);
  }
};
void Check(bool v, const char *s) {
  if (!v)
    throw std::runtime_error(s);
}
void Hr(HRESULT h, const char *s) {
  if (FAILED(h)) {
    char msg[220];
    std::snprintf(msg, sizeof(msg), "%s: 0x%08lx", s, (unsigned long)h);
    throw std::runtime_error(msg);
  }
}
using Clock = std::chrono::steady_clock;
double Ms(Clock::time_point t) {
  return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}
// Probe-only control block: no live VRIPC changes or pixel mappings.
struct alignas(8) Control {
  std::uint32_t magic, pid, width, height, format, frames;
  LUID adapter;
  std::uint64_t handles[3];
  volatile LONG published, ready, error, finished;
  std::uint32_t cpuMode, validated;
  std::uint64_t consumerSubmitUs;
  std::uint32_t fault, reserved;
  char errorText[256];
};
static_assert(sizeof(Control) == 352,
              "probe control must agree between x86 and x64");
static_assert(offsetof(Control, handles) == 32 &&
                  offsetof(Control, published) == 56 &&
                  offsetof(Control, consumerSubmitUs) == 80,
              "probe control field offsets");
struct Mapping {
  Handle h;
  Control *p = nullptr;
  ~Mapping() {
    if (p)
      UnmapViewOfFile(p);
  }
};
LONG Read(volatile LONG &v) { return InterlockedCompareExchange(&v, 0, 0); }
struct Child {
  PROCESS_INFORMATION p{};
  ~Child() {
    if (p.hProcess) {
      if (WaitForSingleObject(p.hProcess, 0) == WAIT_TIMEOUT) {
        TerminateProcess(p.hProcess, 99);
        WaitForSingleObject(p.hProcess, 2000);
      }
      CloseHandle(p.hProcess);
    }
    if (p.hThread)
      CloseHandle(p.hThread);
  }
};
void Alive(HANDLE process) {
  Check(WaitForSingleObject(process, 0) == WAIT_TIMEOUT, "peer process exited");
}
void WaitCPU(ID3D12Fence *fence, UINT64 value, HANDLE peer, Control &control) {
  const auto t = Clock::now();
  while (fence->GetCompletedValue() < value) {
    if (Read(control.error))
      throw std::runtime_error(control.errorText);
    Alive(peer);
    Check(Ms(t) < 5000, "bounded GPU fence wait timed out");
    Sleep(1);
  }
  Check(fence->GetCompletedValue() != UINT64_MAX, "D3D12 device removed");
}
std::uint32_t Color(unsigned frame, unsigned quadrant) {
  return 0xff000000u | ((frame * 31 + quadrant * 47) & 255u) << 16 |
         ((frame * 17 + quadrant * 61) & 255u) << 8 |
         ((frame * 7 + quadrant * 29) & 255u);
}
void Validate(ID3D11DeviceContext *ctx, ID3D11Texture2D *target,
              ID3D11Texture2D *read, const Control &c, unsigned frame) {
  ctx->CopyResource(read, target);
  D3D11_MAPPED_SUBRESOURCE map{};
  Hr(ctx->Map(read, 0, D3D11_MAP_READ, 0, &map), "validation readback");
  bool ok = true;
  for (unsigned y = 0; y < c.height; ++y)
    for (unsigned x = 0; x < c.width; ++x) {
      auto expected = Color(frame, (y >= c.height / 2 ? 2 : 0) +
                                       (x >= c.width / 2 ? 1 : 0));
      auto actual = reinterpret_cast<const std::uint32_t *>(
          static_cast<const char *>(map.pData) + size_t(y) * map.RowPitch)[x];
      if (actual != expected)
        ok = false;
    }
  ctx->Unmap(read, 0);
  Check(ok, "full-image pixel mismatch, stale/torn frame or wrong row pitch");
}
int Consume(const wchar_t *name) {
  Check(sizeof(void *) == 8, "the consumer must be x64");
  Mapping map;
  map.h.p = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
  Check(map.h.p, "open probe metadata");
  map.p = static_cast<Control *>(
      MapViewOfFile(map.h.p, FILE_MAP_ALL_ACCESS, 0, 0, 0));
  Check(map.p && map.p->magic == 0x12349abc, "probe identity");
  auto &c = *map.p;
  Check(c.width >= 16 && c.width <= 4096 && c.height >= 16 &&
            c.height <= 4096 && c.frames >= 1 && c.frames <= 1000 &&
            c.format == DXGI_FORMAT_B8G8R8A8_UNORM && c.cpuMode <= 1 &&
            c.fault <= 2,
        "probe control values");
  Handle producer;
  producer.p = OpenProcess(PROCESS_DUP_HANDLE | SYNCHRONIZE, FALSE, c.pid);
  Check(producer.p, "open x86 producer");
  Handle resources[3];
  for (unsigned i = 0; i < 3; ++i)
    Check(DuplicateHandle(producer.p,
                          reinterpret_cast<HANDLE>(
                              static_cast<std::uintptr_t>(c.handles[i])),
                          GetCurrentProcess(), &resources[i].p, 0, FALSE,
                          DUPLICATE_SAME_ACCESS),
          "duplicate NT resource/fence handle");
  Com<IDXGIFactory4> factory;
  Hr(CreateDXGIFactory1(__uuidof(IDXGIFactory4), (void **)factory.put()),
     "factory");
  Com<IDXGIAdapter1> adapter;
  Hr(factory->EnumAdapterByLuid(c.adapter, __uuidof(IDXGIAdapter1),
                                (void **)adapter.put()),
     "match producer adapter LUID");
  Com<ID3D11Device> device;
  Com<ID3D11DeviceContext> ctx;
  D3D_FEATURE_LEVEL feature{};
  Hr(D3D11CreateDevice(adapter.p, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                       D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                       D3D11_SDK_VERSION, device.put(), &feature, ctx.put()),
     "native x64 D3D11 device");
  Com<ID3D11Device1> d1;
  Hr(device->QueryInterface(__uuidof(ID3D11Device1), (void **)d1.put()),
     "device1");
  Com<ID3D11Device5> d5;
  Hr(device->QueryInterface(__uuidof(ID3D11Device5), (void **)d5.put()),
     "shared fence support");
  Com<ID3D11DeviceContext4> ctx4;
  Hr(ctx->QueryInterface(__uuidof(ID3D11DeviceContext4), (void **)ctx4.put()),
     "GPU wait/signal support");
  Com<ID3D11Texture2D> shared;
  Hr(d1->OpenSharedResource1(resources[0].p, __uuidof(ID3D11Texture2D),
                             (void **)shared.put()),
     "open shared D3D12 texture in x64 D3D11");
  Com<ID3D11Fence> ready, done;
  Hr(d5->OpenSharedFence(resources[1].p, __uuidof(ID3D11Fence),
                         (void **)ready.put()),
     "open producer fence");
  Hr(d5->OpenSharedFence(resources[2].p, __uuidof(ID3D11Fence),
                         (void **)done.put()),
     "open consumer fence");
  D3D11_TEXTURE2D_DESC desc{};
  shared->GetDesc(&desc);
  Check(desc.Width == c.width && desc.Height == c.height &&
            unsigned(desc.Format) == c.format && desc.MipLevels == 1 &&
            desc.ArraySize == 1 && desc.SampleDesc.Count == 1,
        "shared texture description");
  desc.MiscFlags = 0;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.CPUAccessFlags = 0;
  desc.BindFlags = D3D11_BIND_RENDER_TARGET;
  Com<ID3D11Texture2D> target;
  Hr(device->CreateTexture2D(&desc, nullptr, target.put()),
     "private compositor target");
  desc.Usage = D3D11_USAGE_STAGING;
  desc.BindFlags = 0;
  desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  Com<ID3D11Texture2D> read;
  Hr(device->CreateTexture2D(&desc, nullptr, read.put()),
     "validation-only readback");
  std::printf("Consumer x%u: native D3D11, adapter LUID matched, format=%u "
              "size=%ux%u\n",
              unsigned(sizeof(void *) * 8), c.format, c.width, c.height);
  std::fflush(stdout);
  InterlockedExchange(&c.ready, LONG(sizeof(void *) * 8));
  // Negative fixtures: prove a bad image is rejected and an unresponsive
  // consumer cannot leave the producer waiting forever.
  if (c.fault == 2)
    Sleep(7000);
  double total = 0;
  unsigned validated = 0;
  std::vector<unsigned char> scratch;
  if (c.cpuMode)
    scratch.resize(size_t(c.width) * c.height * 4);
  for (unsigned frame = 1; frame <= c.frames; ++frame) {
    auto t = Clock::now();
    while (Read(c.published) < LONG(frame)) {
      Alive(producer.p);
      Check(Ms(t) < 5000, "producer publication timeout");
      Sleep(1);
    }
    Check(Read(c.published) == LONG(frame), "unexpected frame overwrite");
    const auto start = Clock::now();
    if (c.cpuMode) {
      std::memcpy(scratch.data(),
                  reinterpret_cast<const unsigned char *>(&c) + sizeof(Control),
                  scratch.size());
      ctx->UpdateSubresource(target.p, 0, nullptr, scratch.data(), c.width * 4,
                             0);
    } else {
      Hr(ctx4->Wait(ready.p, frame), "consumer GPU wait");
      ctx->CopyResource(target.p, shared.p);
    }
    Hr(ctx4->Signal(done.p, frame), "consumer GPU acknowledgement");
    ctx->Flush();
    total += Ms(start);
    // CPU readback is an oracle, never part of the transfer path or submit
    // timer.
    if (c.width <= 128 || frame == 1 || frame == c.frames || frame % 30 == 0) {
      Validate(ctx.p, target.p, read.p, c, frame + (c.fault == 1 ? 1 : 0));
      ++validated;
    }
  }
  c.validated = validated;
  c.consumerSubmitUs = std::uint64_t(total * 1000);
  InterlockedExchange(&c.finished, 1);
  return 0;
}
int Produce(const wchar_t *consumer, unsigned width, unsigned height,
            unsigned frames, bool cpu, unsigned fault) {
  Check(sizeof(void *) == 4, "the producer must be x86");
  wchar_t sys[MAX_PATH]{};
  Check(GetSystemDirectoryW(sys, MAX_PATH) > 0, "system directory");
  std::wstring dll = std::wstring(sys) + L"\\d3d9.dll";
  Library runtime;
  runtime.p =
      LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  Check(runtime.p, "load native D3D9");
  auto create =
      reinterpret_cast<IDirect3D9 *(WINAPI *)(UINT, Args9On12 *, UINT)>(
          GetProcAddress(runtime.p, "Direct3DCreate9On12"));
  Check(create, "system D3D9On12 export unavailable");
  Args9On12 args{};
  args.enable = TRUE;
  Com<IDirect3D9> api;
  api.p = create(D3D_SDK_VERSION, &args, 1);
  Check(api.p, "create 9On12 API");
  Window window;
  window.p = CreateWindowExW(0, L"STATIC", L"Blood Money GPU transport fixture",
                             WS_POPUP, 0, 0, 128, 128, nullptr, nullptr,
                             GetModuleHandleW(nullptr), nullptr);
  Check(window.p, "hidden window");
  D3DPRESENT_PARAMETERS pp{};
  pp.Windowed = TRUE;
  pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
  pp.hDeviceWindow = window.p;
  pp.BackBufferWidth = width;
  pp.BackBufferHeight = height;
  pp.BackBufferFormat = D3DFMT_A8R8G8B8;
  pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
  Com<IDirect3DDevice9> device;
  Hr(api->CreateDevice(0, D3DDEVTYPE_HAL, window.p,
                       D3DCREATE_HARDWARE_VERTEXPROCESSING |
                           D3DCREATE_FPU_PRESERVE | D3DCREATE_NOWINDOWCHANGES,
                       &pp, device.put()),
     "create regular 9On12 device");
  Com<IDirect3DTexture9> managed;
  Hr(device->CreateTexture(16, 16, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED,
                           managed.put(), nullptr),
     "MANAGED texture");
  Com<IDirect3DVertexBuffer9> vb;
  Hr(device->CreateVertexBuffer(64, 0, 0, D3DPOOL_MANAGED, vb.put(), nullptr),
     "MANAGED VB");
  Com<IDirect3DIndexBuffer9> ib;
  Hr(device->CreateIndexBuffer(64, 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, ib.put(),
                               nullptr),
     "MANAGED IB");
  Com<Device9On12> bridge;
  Hr(device->QueryInterface(iid9on12, (void **)bridge.put()), "QI9On12");
  Com<ID3D12Device> gpu;
  Hr(bridge->GetD3D12Device(__uuidof(ID3D12Device), (void **)gpu.put()),
     "underlying D3D12 device");
  D3D12_COMMAND_QUEUE_DESC qd{};
  qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  Com<ID3D12CommandQueue> queue;
  Hr(gpu->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue),
                             (void **)queue.put()),
     "capture queue");
  Com<IDirect3DSurface9> back;
  Hr(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, back.put()),
     "actual backbuffer");
  Com<ID3D12Resource> initial;
  Hr(bridge->UnwrapUnderlyingResource(back.p, queue.p, __uuidof(ID3D12Resource),
                                      (void **)initial.put()),
     "unwrap backbuffer");
  auto desc = initial->GetDesc();
  Hr(bridge->ReturnUnderlyingResource(back.p, 0, nullptr, nullptr),
     "return initial backbuffer");
  desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET |
               D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  Com<ID3D12Resource> shared;
  Hr(gpu->CreateCommittedResource(
         &heap, D3D12_HEAP_FLAG_SHARED, &desc, D3D12_RESOURCE_STATE_COMMON,
         nullptr, __uuidof(ID3D12Resource), (void **)shared.put()),
     "create dedicated shareable GPU texture");
  Com<ID3D12Fence> ready, done;
  Hr(gpu->CreateFence(0, D3D12_FENCE_FLAG_SHARED, __uuidof(ID3D12Fence),
                      (void **)ready.put()),
     "producer fence");
  Hr(gpu->CreateFence(0, D3D12_FENCE_FLAG_SHARED, __uuidof(ID3D12Fence),
                      (void **)done.put()),
     "consumer fence");
  Handle handles[3];
  Hr(gpu->CreateSharedHandle(shared.p, nullptr, GENERIC_ALL, nullptr,
                             &handles[0].p),
     "share GPU texture");
  Hr(gpu->CreateSharedHandle(ready.p, nullptr, GENERIC_ALL, nullptr,
                             &handles[1].p),
     "share ready fence");
  Hr(gpu->CreateSharedHandle(done.p, nullptr, GENERIC_ALL, nullptr,
                             &handles[2].p),
     "share done fence");
  std::wstring name = L"Local\\BloodMoneyOn12Probe-" +
                      std::to_wstring(GetCurrentProcessId()) + L"-" +
                      std::to_wstring(GetTickCount64());
  Mapping map;
  const auto bytes = sizeof(Control) + (cpu ? size_t(width) * height * 4 : 0);
  map.h.p = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                               DWORD(bytes), name.c_str());
  Check(map.h.p && GetLastError() != ERROR_ALREADY_EXISTS,
        "private probe mapping");
  map.p = static_cast<Control *>(
      MapViewOfFile(map.h.p, FILE_MAP_ALL_ACCESS, 0, 0, bytes));
  Check(map.p, "map probe control");
  auto &c = *map.p;
  std::memset(&c, 0, sizeof(c));
  c.magic = 0x12349abc;
  c.pid = GetCurrentProcessId();
  c.width = width;
  c.height = height;
  c.format = unsigned(desc.Format);
  c.frames = frames;
  c.cpuMode = cpu;
  c.fault = fault;
  c.adapter = gpu->GetAdapterLuid();
  for (unsigned i = 0; i < 3; ++i)
    c.handles[i] = reinterpret_cast<std::uintptr_t>(handles[i].p);
  std::wstring command =
      L"\"" + std::wstring(consumer) + L"\" --consume \"" + name + L"\"";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  Child child;
  Check(CreateProcessW(consumer, command.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &si, &child.p),
        "launch x64 consumer");
  auto t = Clock::now();
  while (!Read(c.ready)) {
    if (Read(c.error))
      throw std::runtime_error(c.errorText);
    Alive(child.p.hProcess);
    Check(Ms(t) < 10000, "consumer initialization timeout");
    Sleep(1);
  }
  Com<ID3D12CommandAllocator> alloc;
  Hr(gpu->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                 __uuidof(ID3D12CommandAllocator),
                                 (void **)alloc.put()),
     "allocator");
  Com<ID3D12GraphicsCommandList> list;
  Hr(gpu->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.p, nullptr,
                            __uuidof(ID3D12GraphicsCommandList),
                            (void **)list.put()),
     "command list");
  Hr(list->Close(), "initial close");
  double total = 0;
  Com<IDirect3DSurface9> system;
  if (cpu)
    Hr(device->CreateOffscreenPlainSurface(width, height, D3DFMT_A8R8G8B8,
                                           D3DPOOL_SYSTEMMEM, system.put(),
                                           nullptr),
       "CPU baseline system surface");
  for (unsigned frame = 1; frame <= frames; ++frame) {
    if (frame > 1)
      WaitCPU(done.p, frame - 1, child.p.hProcess, c);
    for (unsigned k = 0; k < 4; ++k) {
      D3DRECT r{LONG(k % 2 ? width / 2 : 0), LONG(k >= 2 ? height / 2 : 0),
                LONG(k % 2 ? width : width / 2),
                LONG(k >= 2 ? height : height / 2)};
      Hr(device->Clear(1, &r, D3DCLEAR_TARGET, Color(frame, k), 1, 0),
         "D3D9 quadrant draw");
    }
    const auto start = Clock::now();
    if (cpu) {
      Hr(device->GetRenderTargetData(back.p, system.p),
         "CPU baseline GetRenderTargetData");
      D3DLOCKED_RECT lock{};
      Hr(system->LockRect(&lock, nullptr, D3DLOCK_READONLY),
         "CPU baseline LockRect");
      Check(FrameCopy::BGRA(reinterpret_cast<unsigned char *>(&c) +
                                sizeof(Control),
                            static_cast<const unsigned char *>(lock.pBits),
                            width, height, lock.Pitch, true),
            "CPU IPC publication");
      Hr(system->UnlockRect(), "CPU baseline UnlockRect");
      InterlockedExchange(&c.published, LONG(frame));
      total += Ms(start);
      continue;
    }
    Com<ID3D12Resource> source;
    Hr(bridge->UnwrapUnderlyingResource(
           back.p, queue.p, __uuidof(ID3D12Resource), (void **)source.put()),
       "unwrap rendered frame");
    Hr(alloc->Reset(), "reset allocator");
    Hr(list->Reset(alloc.p, nullptr), "reset command list");
    D3D12_RESOURCE_BARRIER barriers[2]{};
    for (auto &b : barriers) {
      b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
      b.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
    }
    barriers[0].Transition.pResource = source.p;
    barriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    barriers[1].Transition.pResource = shared.p;
    barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
    list->ResourceBarrier(2, barriers);
    list->CopyResource(shared.p, source.p);
    for (auto &b : barriers) {
      b.Transition.StateBefore = b.Transition.StateAfter;
      b.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
    }
    list->ResourceBarrier(2, barriers);
    Hr(list->Close(), "close capture list");
    ID3D12CommandList *lists[]{list.p};
    queue->ExecuteCommandLists(1, lists);
    Hr(queue->Signal(ready.p, frame), "signal captured pixels");
    UINT64 value = frame;
    ID3D12Fence *fences[]{ready.p};
    Hr(bridge->ReturnUnderlyingResource(back.p, 1, &value, fences),
       "return backbuffer with capture fence");
    InterlockedExchange(&c.published, LONG(frame));
    total += Ms(start);
  }
  WaitCPU(done.p, frames, child.p.hProcess, c);
  Check(WaitForSingleObject(child.p.hProcess, 10000) == WAIT_OBJECT_0,
        "consumer exit timeout");
  DWORD code = 99;
  Check(GetExitCodeProcess(child.p.hProcess, &code) && code == 0 &&
            Read(c.finished),
        "consumer validation failed");
  std::printf(
      "{\"producerBits\":%u,\"consumerBits\":%ld,\"width\":%u,\"height\":%u,"
      "\"frames\":%u,\"mode\":\"%s\",\"producerSubmitMeanMs\":%.4f,"
      "\"consumerSubmitMeanMs\":%.4f,\"validatedFullImages\":%u,"
      "\"cpuTransportPixelBytesPerFrame\":%llu,\"pixels\":\"PASS\",\"managed\":"
      "\"PASS\",\"adapterLuidMatched\":true}\n",
      unsigned(sizeof(void *) * 8), Read(c.ready), width, height, frames,
      cpu ? "cpu" : "gpu", total / frames,
      c.consumerSubmitUs / (1000.0 * frames), c.validated,
      (unsigned long long)(cpu ? size_t(width) * height * 4 : 0));
  std::fflush(stdout);
  return 0;
}
int wmain(int argc, wchar_t **argv) {
  try {
    if (argc == 3 && !std::wcscmp(argv[1], L"--consume"))
      return Consume(argv[2]);
    Check(argc == 6 || argc == 7,
          "usage: probe CONSUMER WIDTH HEIGHT FRAMES gpu|cpu [corrupt|stall]");
    const auto w = std::wcstoul(argv[2], nullptr, 10),
               h = std::wcstoul(argv[3], nullptr, 10),
               frames = std::wcstoul(argv[4], nullptr, 10);
    Check(w >= 16 && w <= 4096 && h >= 16 && h <= 4096 && frames >= 1 &&
              frames <= 1000,
          "dimensions/frame limits");
    Check(!std::wcscmp(argv[5], L"cpu") || !std::wcscmp(argv[5], L"gpu"),
          "invalid transport mode");
    unsigned fault = 0;
    if (argc == 7) {
      Check(!std::wcscmp(argv[6], L"corrupt") ||
                !std::wcscmp(argv[6], L"stall"),
            "invalid injected fault");
      fault = !std::wcscmp(argv[6], L"corrupt") ? 1 : 2;
    }
    return Produce(argv[1], w, h, frames, !std::wcscmp(argv[5], L"cpu"), fault);
  } catch (const std::exception &e) {
    if (argc == 3 && !std::wcscmp(argv[1], L"--consume")) {
      Mapping m;
      m.h.p = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, argv[2]);
      if (m.h.p) {
        m.p = static_cast<Control *>(
            MapViewOfFile(m.h.p, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Control)));
        if (m.p) {
          std::snprintf(m.p->errorText, sizeof(m.p->errorText), "%s", e.what());
          InterlockedExchange(&m.p->error, 1);
        }
      }
    }
    if (argc == 7 &&
        ((!std::wcscmp(argv[6], L"corrupt") &&
          std::strstr(e.what(), "full-image pixel mismatch")) ||
         (!std::wcscmp(argv[6], L"stall") &&
          std::strstr(e.what(), "bounded GPU fence wait timed out")))) {
      std::fprintf(stderr, "EXPECTED_FAULT: %s\n", e.what());
      return 17;
    }
    std::fprintf(stderr, "GPU transport probe FAIL: %s\n", e.what());
    return 1;
  }
}
