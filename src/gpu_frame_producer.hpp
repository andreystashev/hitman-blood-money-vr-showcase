#pragma once
#include "d3d9_on12_api.hpp"
#include "gpu_frame_ipc.hpp"
#include "gpu_frame_objects.hpp"
#include <atomic>
#include <memory>
#include <vector>

namespace GPUFrame {
enum class PublishResult { Fallback, Busy, Published };
enum class CaptureStage { Unwrap, Submit, Return };
struct UntimedCapture {
  explicit UntimedCapture(CaptureStage) {}
};
struct Producer {
  struct Generation {
    Object<Device9On12> bridge;
    Object<ID3D12Device> device;
    Object<ID3D12CommandQueue> queue;
    Object<ID3D12Fence> ready, done[SlotCount];
    Object<ID3D12Resource> texture[SlotCount], source[SlotCount];
    Object<ID3D12CommandAllocator> allocator[SlotCount];
    Object<ID3D12GraphicsCommandList> list[SlotCount];
    Handle readyHandle, textureHandle[SlotCount], doneHandle[SlotCount];
    std::uint64_t next = 0, value[SlotCount]{};
    IDirect3DDevice9 *identity = nullptr;
    unsigned width = 0, height = 0;
    D3DMULTISAMPLE_TYPE samples = D3DMULTISAMPLE_NONE;
    DWORD announced = 0;
    bool unfenced = false;
    bool Finished() const {
      return !ready.p || (unfenced ? FAILED(device->GetDeviceRemovedReason())
                                   : ready->GetCompletedValue() >= next);
    }
  };
  struct Preparation {
    std::unique_ptr<Generation> source;
    HMODULE module = nullptr;
    DWORD started = 0;
    bool invalidated = false;
    std::atomic<bool> ready{false};
    HRESULT result = E_PENDING;
  };
  Handle mapping;
  Shared *shared = nullptr;
  std::unique_ptr<Generation> active;
  std::shared_ptr<Preparation> preparing;
  Object<Device9On12> preparingBridge;
  std::vector<std::unique_ptr<Generation>> retired;
  IDirect3DDevice9 *rejected = nullptr;
  std::uint32_t generation = 0;
  LONG host = 0;
  const char *reason = "disabled";
  std::uint64_t copies = 0, busy = 0, failures = 0;
  DWORD busySince[2]{}, lastBusyTick[2]{};
  bool busyPending[2]{};
  // Each eye has its own pair of slots. Progress in the other eye must not
  // hide a stalled pair. Discontinuous attempts (pause/minimize/suspend) start
  // a fresh interval rather than disabling a healthy transport on resume.
  bool RingStalled(unsigned ring, DWORD now) {
    if (!busyPending[ring] || DWORD(now - lastBusyTick[ring]) > 500) {
      busyPending[ring] = true;
      busySince[ring] = now;
    }
    lastBusyTick[ring] = now;
    return DWORD(now - busySince[ring]) >= 2000;
  }
  // The bridge owns this object for the lifetime of the game; Open/Tick do
  // not call D3D9. Invalidate/Try run only on the presentation thread.
  bool Open(DWORD pid) {
    if (shared)
      return Compatible(shared, pid);
    wchar_t name[100];
    Name(name, 100, pid);
    mapping.p = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr,
                                   PAGE_READWRITE, 0, sizeof(Shared), name);
    if (!mapping.p || GetLastError() == ERROR_ALREADY_EXISTS) {
      mapping.Reset();
      reason = "gpu_mapping_unavailable";
      return false;
    }
    shared = static_cast<Shared *>(
        MapViewOfFile(mapping.p, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
    if (!shared) {
      mapping.Reset();
      reason = "gpu_mapping_failed";
      return false;
    }
    std::memset(shared, 0, sizeof(*shared));
    shared->version = Version;
    shared->bytes = sizeof(*shared);
    shared->gamePid = pid;
    MemoryBarrier();
    shared->magic = Magic;
    reason = "waiting_for_gpu_consumer";
    return true;
  }
  void Collect() {
    for (auto i = retired.begin(); i != retired.end();)
      if ((*i)->Finished())
        i = retired.erase(i);
      else
        ++i;
  }
  void Invalidate() {
    busyPending[0] = busyPending[1] = false;
    if (shared) {
      InterlockedExchange(&shared->acceptedGeneration, 0);
      InterlockedIncrement(&shared->headerSequence);
      shared->generation = 0;
      MemoryBarrier();
      InterlockedIncrement(&shared->headerSequence);
    }
    if (preparing) {
      preparing->invalidated = true;
      preparingBridge.Reset();
    }
    if (active)
      retired.push_back(std::move(active));
    rejected = nullptr;
    Collect();
    reason = "gpu_source_reset";
  }
  bool HostReady() const {
    return shared && Atomic(shared->consumerEnabled) &&
           Atomic(shared->consumerPid) &&
           GetTickCount() - DWORD(Atomic(shared->consumerTick)) < 1000 &&
           !Atomic(shared->cpuRequested);
  }
  static HRESULT Allocate(Generation *g) {
    D3D12_COMMAND_QUEUE_DESC q{};
    q.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    HRESULT hr = g->device->CreateCommandQueue(
        &q, __uuidof(ID3D12CommandQueue),
        reinterpret_cast<void **>(g->queue.Put()));
    if (SUCCEEDED(hr))
      hr = g->device->CreateFence(0, D3D12_FENCE_FLAG_SHARED,
                                  __uuidof(ID3D12Fence),
                                  reinterpret_cast<void **>(g->ready.Put()));
    if (SUCCEEDED(hr))
      hr = g->device->CreateSharedHandle(g->ready.p, nullptr, GENERIC_ALL,
                                         nullptr, &g->readyHandle.p);
    D3D12_RESOURCE_DESC image{};
    image.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    image.Width = g->width;
    image.Height = g->height;
    image.DepthOrArraySize = image.MipLevels = image.SampleDesc.Count = 1;
    image.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    image.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET |
                  D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    for (unsigned i = 0; i < SlotCount && SUCCEEDED(hr); ++i) {
      hr = g->device->CreateCommittedResource(
          &heap, D3D12_HEAP_FLAG_SHARED, &image, D3D12_RESOURCE_STATE_COMMON,
          nullptr, __uuidof(ID3D12Resource),
          reinterpret_cast<void **>(g->texture[i].Put()));
      if (SUCCEEDED(hr))
        hr =
            g->device->CreateSharedHandle(g->texture[i].p, nullptr, GENERIC_ALL,
                                          nullptr, &g->textureHandle[i].p);
      if (SUCCEEDED(hr))
        hr = g->device->CreateFence(
            0, D3D12_FENCE_FLAG_SHARED, __uuidof(ID3D12Fence),
            reinterpret_cast<void **>(g->done[i].Put()));
      if (SUCCEEDED(hr))
        hr = g->device->CreateSharedHandle(g->done[i].p, nullptr, GENERIC_ALL,
                                           nullptr, &g->doneHandle[i].p);
      if (SUCCEEDED(hr))
        hr = g->device->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator),
            reinterpret_cast<void **>(g->allocator[i].Put()));
      if (SUCCEEDED(hr))
        hr = g->device->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, g->allocator[i].p, nullptr,
            __uuidof(ID3D12GraphicsCommandList),
            reinterpret_cast<void **>(g->list[i].Put()));
      if (SUCCEEDED(hr))
        hr = g->list[i]->Close();
    }
    return hr;
  }
  static DWORD WINAPI PrepareOnWorker(void *opaque) {
    HMODULE module = nullptr;
    {
      std::unique_ptr<std::shared_ptr<Preparation>> job(
          static_cast<std::shared_ptr<Preparation> *>(opaque));
      auto &work = **job;
      module = work.module;
      // D3D9 interface acquisition and use stay on the game thread. The
      // worker owns only allocation of thread-safe D3D12 resources.
      work.result = Allocate(work.source.get());
      work.ready.store(true, std::memory_order_release);
    }
    FreeLibraryAndExitThread(module, 0);
  }
  bool BeginPreparation(IDirect3DDevice9 *source, const D3DSURFACE_DESC &desc) {
    auto g = std::make_unique<Generation>();
    g->identity = source;
    g->width = desc.Width;
    g->height = desc.Height;
    g->samples = desc.MultiSampleType;
    Object<Device9On12> bridge;
    HRESULT hr = source->QueryInterface(
        iid9on12, reinterpret_cast<void **>(bridge.Put()));
    if (FAILED(hr)) {
      reason = "source_is_not_d3d9on12";
      return false;
    }
    hr = bridge->GetD3D12Device(__uuidof(ID3D12Device),
                               reinterpret_cast<void **>(g->device.Put()));
    if (FAILED(hr)) {
      reason = "d3d12_device_unavailable";
      return false;
    }
    auto work = std::make_shared<Preparation>();
    work->source = std::move(g);
    work->started = GetTickCount();
    auto job = std::make_unique<std::shared_ptr<Preparation>>(work);
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                           reinterpret_cast<LPCWSTR>(&PrepareOnWorker), &work->module)) {
      // Release ownership before launch. The worker may finish before
      // CreateThread returns its handle.
      auto *context = job.release();
      if (auto thread = CreateThread(nullptr, 0, PrepareOnWorker, context, 0, nullptr)) {
        CloseHandle(thread);
        preparingBridge.p = bridge.p;
        bridge.p = nullptr;
        preparing = std::move(work);
        return true;
      }
      job.reset(context);
      FreeLibrary(work->module);
    }
    reason = "gpu_allocator_thread_unavailable";
    return false;
  }
  void Advertise(std::unique_ptr<Generation> g) {
    const auto width = g->width, height = g->height;
    g->announced = GetTickCount();
    active = std::move(g);
    ++generation;
    if (!generation)
      ++generation;
    InterlockedExchange(&shared->acceptedGeneration, 0);
    InterlockedIncrement(&shared->headerSequence);
    shared->generation = generation;
    shared->width = width;
    shared->height = height;
    shared->format = 87;
    shared->adapter = active->device->GetAdapterLuid();
    shared->readyHandle =
        reinterpret_cast<std::uintptr_t>(active->readyHandle.p);
    for (unsigned i = 0; i < SlotCount; ++i) {
      shared->textureHandle[i] =
          reinterpret_cast<std::uintptr_t>(active->textureHandle[i].p);
      shared->doneHandle[i] =
          reinterpret_cast<std::uintptr_t>(active->doneHandle[i].p);
      InterlockedExchange(&shared->slots[i].state, Free);
    }
    MemoryBarrier();
    InterlockedIncrement(&shared->headerSequence);
    reason = "waiting_for_gpu_generation_ack";
  }
  static bool Matches(const Generation &g, IDirect3DDevice9 *device,
                      const D3DSURFACE_DESC &desc) {
    return g.identity == device && g.width == desc.Width && g.height == desc.Height &&
        g.samples == desc.MultiSampleType;
  }
  template<class StageScope=UntimedCapture>
  PublishResult Try(IDirect3DDevice9 *device, IDirect3DSurface9 *back,
                    unsigned mask, const VRIPC::EyeMetadata &meta,
                    unsigned epoch, unsigned &selected,
                    unsigned protectedReadySlots = 0) {
    Collect();
    if (!HostReady()) {
      busyPending[0] = busyPending[1] = false;
      reason = "cpu_requested_or_gpu_consumer_unavailable";
      return PublishResult::Fallback;
    }
    const auto pid = Atomic(shared->consumerPid);
    if (host != pid) {
      Invalidate();
      host = pid;
    }
    if (VRIPC::RecorderActive(shared->gamePid)) {
      reason = "cpu_recorder_active";
      return PublishResult::Fallback;
    }
    D3DSURFACE_DESC desc{};
    if (FAILED(back->GetDesc(&desc)) || desc.Width != meta.width ||
        desc.Height != meta.height || desc.Format != D3DFMT_A8R8G8B8 ||
        desc.Width > VRIPC::kMaxWidth || desc.Height > VRIPC::kMaxHeight) {
      reason = "source_requires_cpu_compatibility_path";
      return PublishResult::Fallback;
    }
    if (active && !Matches(*active, device, desc))
      Invalidate();
    if (rejected == device)
      return PublishResult::Fallback;
    if (!active) {
      if (preparing && preparing->ready.load(std::memory_order_acquire)) {
        auto completed = std::move(preparing);
        if (!completed->invalidated && Matches(*completed->source, device, desc)) {
          if (FAILED(completed->result)) {
            preparingBridge.Reset();
            reason = "gpu_resource_creation_failed";
            ++failures;
            rejected = device;
            return PublishResult::Fallback;
          }
          completed->source->bridge.p = preparingBridge.p;
          preparingBridge.p = nullptr;
          Advertise(std::move(completed->source));
        } else {
          preparingBridge.Reset();
        }
      }
      if (!active) {
        if (!preparing && !BeginPreparation(device, desc)) {
          rejected = device;
          return PublishResult::Fallback;
        }
        reason = "preparing_gpu_generation";
        return DWORD(GetTickCount() - preparing->started) < 150
            ? PublishResult::Busy : PublishResult::Fallback;
      }
    }
    if (Atomic(shared->acceptedGeneration) != LONG(generation)) {
      reason = "waiting_for_gpu_generation_ack";
      // Keep displaying the most recent image during the short IPC handoff.
      // An unresponsive or incompatible consumer still gets the CPU path.
      return DWORD(GetTickCount() - active->announced) < 150
          ? PublishResult::Busy : PublishResult::Fallback;
    }
    auto &g = *active;
    const auto completed = g.ready->GetCompletedValue();
    selected = SlotCount;
    const unsigned first = mask == 2 ? 2 : 0;
    for (LONG state : {LONG(Free), LONG(Ready)}) {
      for (unsigned i = first; i < first + 2 && selected == SlotCount; ++i) {
        const auto consumed = g.done[i]->GetCompletedValue();
        if (completed == UINT64_MAX || consumed == UINT64_MAX) {
          reason = "gpu_device_removed";
          ++failures;
          Invalidate();
          return PublishResult::Fallback;
        }
        if (completed < g.value[i] ||
            (state == Free && consumed < g.value[i]) ||
            (state == Ready && (protectedReadySlots & (1u << i))))
          continue;
        if (InterlockedCompareExchange(&shared->slots[i].state, Writing,
                                       state) == state)
          selected = i;
      }
      if (selected != SlotCount)
        break;
    }
    if (selected == SlotCount) {
      ++busy;
      if (RingStalled(first / 2, GetTickCount())) {
        ++failures;
        Invalidate();
        // Keep resources alive until their submitted copies finish, but stop
        // retrying this device every frame. Reset or a new host permits retry.
        rejected = device;
        reason = "gpu_ring_stalled_cpu_fallback";
        return PublishResult::Fallback;
      }
      return PublishResult::Busy;
    }
    busyPending[first / 2] = false;
    const auto i = selected;
    auto &slot = shared->slots[i];
    g.source[i].Reset();
    HRESULT hr;
    {
      StageScope timing(CaptureStage::Unwrap);
      hr = g.bridge->UnwrapUnderlyingResource(
          back, g.queue.p, __uuidof(ID3D12Resource),
          reinterpret_cast<void **>(g.source[i].Put()));
    }
    const bool checked = SUCCEEDED(hr);
    const bool resolve = desc.MultiSampleType != D3DMULTISAMPLE_NONE;
    if (checked && resolve) {
      // The shared texture is single-sampled. Resolve into it on the same
      // queue that owns the unwrapped image, then return that image with the
      // usual completion fence. Keep CPU capture for incompatible surfaces.
      const auto source = g.source[i]->GetDesc();
      if (source.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
          source.Width != desc.Width || source.Height != desc.Height ||
          source.SampleDesc.Count <= 1 || source.DepthOrArraySize != 1 ||
          source.MipLevels != 1 ||
          (source.Format != DXGI_FORMAT_B8G8R8A8_UNORM &&
           source.Format != DXGI_FORMAT_B8G8R8A8_TYPELESS))
        hr = D3DERR_NOTAVAILABLE;
    }
    if (SUCCEEDED(hr))
      hr = g.allocator[i]->Reset();
    if (SUCCEEDED(hr))
      hr = g.list[i]->Reset(g.allocator[i].p, nullptr);
    if (SUCCEEDED(hr)) {
      D3D12_RESOURCE_BARRIER b[2]{};
      for (auto &v : b) {
        v.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        v.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        v.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
      }
      b[0].Transition.pResource = g.source[i].p;
      b[0].Transition.StateAfter = resolve ? D3D12_RESOURCE_STATE_RESOLVE_SOURCE
                                           : D3D12_RESOURCE_STATE_COPY_SOURCE;
      b[1].Transition.pResource = g.texture[i].p;
      b[1].Transition.StateAfter = resolve ? D3D12_RESOURCE_STATE_RESOLVE_DEST
                                           : D3D12_RESOURCE_STATE_COPY_DEST;
      g.list[i]->ResourceBarrier(2, b);
      if (resolve)
        g.list[i]->ResolveSubresource(g.texture[i].p, 0, g.source[i].p, 0,
                                      DXGI_FORMAT_B8G8R8A8_UNORM);
      else
        g.list[i]->CopyResource(g.texture[i].p, g.source[i].p);
      for (auto &v : b) {
        v.Transition.StateBefore = v.Transition.StateAfter;
        v.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
      }
      g.list[i]->ResourceBarrier(2, b);
      hr = g.list[i]->Close();
    }
    bool queued = false;
    UINT64 value = 0;
    if (SUCCEEDED(hr)) {
      StageScope timing(CaptureStage::Submit);
      ID3D12CommandList *lists[]{g.list[i].p};
      g.queue->ExecuteCommandLists(1, lists);
      value = ++g.next;
      hr = g.queue->Signal(g.ready.p, value);
      queued = SUCCEEDED(hr);
      if (queued)
        g.value[i] = value;
      else
        g.unfenced = true;
    }
    if (checked) {
      StageScope timing(CaptureStage::Return);
      ID3D12Fence *fences[]{g.ready.p};
      const auto returned = g.bridge->ReturnUnderlyingResource(
          back, queued ? 1 : 0, queued ? &value : nullptr,
          queued ? fences : nullptr);
      if (SUCCEEDED(hr))
        hr = returned;
    }
    if (FAILED(hr)) {
      ++failures;
      Invalidate();
      reason = "gpu_capture_failed";
      rejected = device;
      return PublishResult::Fallback;
    }
    slot.generation = generation;
    slot.transportEpoch = epoch;
    slot.eyeMask = mask;
    slot.value = value;
    slot.metadata = meta;
    MemoryBarrier();
    InterlockedExchange(&slot.state, Ready);
    ++copies;
    reason = "gpu_active";
    return PublishResult::Published;
  }
};
} // namespace GPUFrame
