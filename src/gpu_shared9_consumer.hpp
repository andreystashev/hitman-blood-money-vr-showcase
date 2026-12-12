#pragma once
#include "gpu_shared9_ipc.hpp"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <algorithm>
#include <array>

namespace SharedD3D9 {
// D3D11 owns the shareable textures. A DXVK EVENT makes a source slot
// readable, then a D3D11 EVENT protects it until our private copy is complete.
// Adapted from the Kane & Lynch 2 VR Shared9 consumer.
struct Consumer {
  struct Generation {
    unsigned id = 0, request = 0, width = 0, height = 0;
    GPUFrame::Object<ID3D11Texture2D> texture[Slots], image[4];
    GPUFrame::Object<ID3D11ShaderResourceView> srv[Slots];
    GPUFrame::Object<ID3D11RenderTargetView> rtv[4];
    GPUFrame::Object<ID3D11Query> done[Slots];
    bool pending[Slots]{}, copied[Slots]{};

    HRESULT Poll(ID3D11DeviceContext *context, Shared &shared) {
      HRESULT result = S_OK;
      for (unsigned i = 0; i < Slots; ++i) {
        if (!pending[i])
          continue;
        const auto hr = context->GetData(done[i].p, nullptr, 0,
                                         D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if (FAILED(hr))
          return hr;
        if (hr == S_FALSE) {
          result = S_FALSE;
          continue;
        }
        pending[i] = false;
        // The private image now owns the pixels. Free lets the producer
        // recycle this slot even when the last EyeFrame still announces it.
        if (Change(shared.slots[i], id, ReadPending, Free))
          copied[i] = true;
      }
      return result;
    }
  };

  DWORD pid = 0;
  std::uint64_t creation = 0;
  GPUFrame::Handle process;
  ID3D11Device *device = nullptr;
  ID3D11DeviceContext *context = nullptr;
  LUID adapter{};
  std::shared_ptr<Section> section;
  std::unique_ptr<Generation> active;
  std::array<std::unique_ptr<Generation>, 3> retired;
  unsigned generation = 0, rejected = 0;
  bool capable = false, flushPending = false;
  const char *reason = "shared9_disabled";

  ~Consumer() {
    FlushReads();
    if (section && Load(section->shared->offer.pid) == LONG(GetCurrentProcessId())) {
      auto &offer = section->shared->offer;
      InterlockedExchange(&offer.enabled, 0);
      InterlockedCompareExchange(&offer.pid, 0, GetCurrentProcessId());
    }
  }

  void FlushReads() {
    if (!flushPending)
      return;
    flushPending = false;
    context->Flush();
  }

  template <class Copy>
  bool Open(DWORD gamePid, ID3D11Device *d, ID3D11DeviceContext *c, Copy &copy) {
    pid = gamePid;
    device = d;
    context = c;
    process.p = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                            FALSE, pid);
    if (!process.p || !(creation = Born(process.p))) {
      reason = "shared9_source_process_unavailable";
      return false;
    }
    if (!Connect())
      return false;
    GPUFrame::Object<IDXGIDevice> dxgi;
    GPUFrame::Object<IDXGIAdapter> gpu;
    DXGI_ADAPTER_DESC desc{};
    auto hr = device->QueryInterface(__uuidof(IDXGIDevice),
                                     reinterpret_cast<void **>(dxgi.Put()));
    if (SUCCEEDED(hr))
      hr = dxgi->GetAdapter(gpu.Put());
    if (SUCCEEDED(hr))
      hr = gpu->GetDesc(&desc);
    adapter = desc.AdapterLuid;
    capable = SUCCEEDED(hr) && copy.Create(d);
    reason = capable ? "shared9_waiting_for_source" : "shared9_host_adapter_or_shader_unavailable";
    Tick();
    return capable;
  }

  bool Connect() {
    auto next = OpenSection(pid, creation, false);
    if (!next)
      return false;
    auto &shared = *next->shared;
    auto &offer = shared.offer;
    const LONG own = LONG(GetCurrentProcessId()), previous = Load(offer.pid);
    if (previous && previous != own) {
      GPUFrame::Handle prior;
      prior.p = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                            FALSE, DWORD(previous));
      // Fail closed when the old owner cannot be inspected. A recycled PID
      // is harmless only when its creation time is known to differ.
      if (!prior.p) {
        if (GetLastError() != ERROR_INVALID_PARAMETER)
          return false;
      } else if (WaitForSingleObject(prior.p, 0) != WAIT_OBJECT_0) {
        const auto created = Born(prior.p);
        if (!created || created == offer.creation)
          return false;
      }
    }
    if (InterlockedCompareExchange(&offer.pid, own, previous) != previous)
      return false;
    InterlockedExchange(&offer.enabled, 0);
    // Recover a preceding owner which exited during its seqlock write.
    // The game is the only writer of source.accepted.
    generation = std::max(offer.generation, unsigned(Load(shared.source.accepted)));
    for (const auto &slot : shared.slots)
      generation = std::max(generation, unsigned(slot.generation));
    const LONG sequence = Load(offer.sequence);
    if (!(sequence & 1))
      InterlockedIncrement(&offer.sequence);
    offer.generation = 0;
    offer.creation = Born(GetCurrentProcess());
    MemoryBarrier();
    InterlockedIncrement(&offer.sequence);
    InterlockedExchange(&offer.failedRequest, 0);
    section = std::move(next);
    return true;
  }

  void Reject(unsigned request, const char *why) {
    rejected = request;
    reason = why;
    InterlockedExchange(&section->shared->offer.failedRequest, LONG(request));
  }

  bool Retire(HRESULT completion) {
    auto &offer = section->shared->offer;
    if (offer.generation) {
      InterlockedIncrement(&offer.sequence);
      offer.generation = 0;
      MemoryBarrier();
      InterlockedIncrement(&offer.sequence);
    }
    if (completion == S_OK) {
      active.reset();
      return true;
    }
    for (auto &old : retired) {
      if (!old) {
        old = std::move(active);
        return true;
      }
    }
    return false;
  }

  bool OfferTextures(const Request &request) {
    auto next = std::make_unique<Generation>();
    if (!++generation)
      ++generation;
    next->id = generation;
    next->request = request.id;
    next->width = request.width;
    next->height = request.height;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = request.width;
    desc.Height = request.height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
    D3D11_QUERY_DESC query{D3D11_QUERY_EVENT, 0};
    std::uint64_t handles[Slots]{};
    HRESULT hr = S_OK;
    for (unsigned i = 0; i < Slots && SUCCEEDED(hr); ++i) {
      hr = device->CreateTexture2D(&desc, nullptr, next->texture[i].Put());
      GPUFrame::Object<IDXGIResource> resource;
      if (SUCCEEDED(hr))
        hr = next->texture[i]->QueryInterface(__uuidof(IDXGIResource),
                                              reinterpret_cast<void **>(resource.Put()));
      HANDLE handle = nullptr;
      if (SUCCEEDED(hr))
        hr = resource->GetSharedHandle(&handle);
      if (SUCCEEDED(hr) && (!handle || std::uintptr_t(handle) > UINT32_MAX))
        hr = E_INVALIDARG;
      handles[i] = reinterpret_cast<std::uintptr_t>(handle);
      if (SUCCEEDED(hr))
        hr = device->CreateShaderResourceView(next->texture[i].p, nullptr, next->srv[i].Put());
      if (SUCCEEDED(hr))
        hr = device->CreateQuery(&query, next->done[i].Put());
    }
    desc.MiscFlags = 0;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    for (unsigned i = 0; i < 4 && SUCCEEDED(hr); ++i) {
      hr = device->CreateTexture2D(&desc, nullptr, next->image[i].Put());
      if (SUCCEEDED(hr))
        hr = device->CreateRenderTargetView(next->image[i].p, nullptr, next->rtv[i].Put());
    }
    auto &shared = *section->shared;
    Request checked;
    if (FAILED(hr)) {
      Reject(request.id, "shared9_host_create_failed");
      return false;
    }
    if (!ReadRequest(shared, checked) || request.id != checked.id)
      return false;
    auto &offer = shared.offer;
    InterlockedIncrement(&offer.sequence);
    offer.request = request.id;
    offer.generation = next->id;
    offer.width = request.width;
    offer.height = request.height;
    offer.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    offer.adapter = adapter;
    std::memcpy(offer.handles, handles, sizeof(handles));
    for (auto &slot : shared.slots)
      InterlockedExchange64(reinterpret_cast<volatile LONG64 *>(&slot),
                            LONG64(std::uint64_t(next->id) << 32));
    InterlockedExchange(&offer.failedRequest, 0);
    active = std::move(next);
    MemoryBarrier();
    InterlockedIncrement(&offer.sequence);
    reason = "shared9_textures_offered";
    return true;
  }

  bool Tick() {
    if (!capable)
      return false;
    auto &shared = *section->shared;
    auto &offer = shared.offer;
    if (Load(offer.pid) != LONG(GetCurrentProcessId()))
      return false;
    InterlockedExchange(&offer.tick, LONG(GetTickCount()));
    InterlockedExchange(&offer.enabled, 1);
    for (auto &old : retired)
      if (old && old->Poll(context, shared) == S_OK)
        old.reset();
    Request request;
    if (!ReadRequest(shared, request))
      return false;
    if (active) {
      const auto completion = active->Poll(context, shared);
      if (active->request == request.id) {
        if (FAILED(completion))
          Reject(request.id, "shared9_host_completion_failed");
        return rejected != request.id;
      }
      if (!Retire(completion)) {
        Reject(request.id, "shared9_retirement_limit");
        return false;
      }
    }
    if (!request.id || !ValidSize(request.width, request.height)) {
      reason = "shared9_waiting_for_source";
      return false;
    }
    if (rejected == request.id)
      return false;
    if (!SameAdapter(request.adapter, adapter)) {
      Reject(request.id, "shared9_adapter_mismatch");
      return false;
    }
    return OfferTextures(request);
  }

  template <class Copy>
  bool Read(unsigned eye, unsigned slotIndex, unsigned epoch,
            const VRIPC::EyeMetadata &expected, ID3D11Texture2D *&output,
            ID3D11Texture2D *preserve, Copy &copy, bool opaqueProjection = false) {
    if (eye > 1 || slotIndex >= Slots || !Tick())
      return false;
    auto &slot = section->shared->slots[slotIndex];
    LONG previous = Ready;
    if (!Change(slot, active->id, previous, Reading)) {
      // An EyeFrame seqlock race can require another read of an acknowledged
      // publication. Fresh Free slots may still hold older generations' metadata.
      previous = Free;
      if (!active->copied[slotIndex] || !Change(slot, active->id, previous, Reading))
        return false;
    }
    if (slot.epoch != epoch || !(slot.mask & (1u << eye)) ||
        std::memcmp(&slot.metadata, &expected, sizeof(expected)) ||
        expected.width != active->width || expected.height != active->height) {
      Change(slot, active->id, Reading, previous);
      return false;
    }
    const auto target = eye * 2 + (active->image[eye * 2].p == preserve ? 1 : 0);
    // OpenXR scene projection ignores source alpha. Both textures here are
    // matching single-sample BGRA; a GPU copy avoids a fullscreen draw.
    if (opaqueProjection && expected.poseValid == VRIPC::kSceneFrame)
      context->CopyResource(active->image[target].p, active->texture[slotIndex].p);
    else
      copy.Draw(context, active->srv[slotIndex].p, active->rtv[target].p,
                expected.width, expected.height);
    context->End(active->done[slotIndex].p);
    flushPending = true;
    active->pending[slotIndex] = true;
    if (!Change(slot, active->id, Reading, ReadPending) ||
        FAILED(device->GetDeviceRemovedReason())) {
      FlushReads();
      Reject(active->request, "shared9_host_copy_failed");
      return false;
    }
    output = active->image[target].p;
    reason = "shared9_gpu_active";
    return true;
  }
};
} // namespace SharedD3D9
