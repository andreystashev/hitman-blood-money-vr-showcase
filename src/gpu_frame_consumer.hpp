#pragma once
#include "gpu_frame_ipc.hpp"
#include "gpu_frame_objects.hpp"
#include "gpu_shared9_consumer.hpp"
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <string>
#include <memory>

namespace GPUFrame {
// The copy shader preserves BGRA bytes and makes alpha opaque, matching CPU
// publication. The recorder can request a filtered downsample before readback.
struct OpaqueCopy {
  Object<ID3D11VertexShader> vs;
  Object<ID3D11PixelShader> ps;
  Object<ID3D11SamplerState> sampler;
  bool Create(ID3D11Device *device, bool scale = false) {
    if (vs.p && ps.p && (!scale || sampler.p))
      return true;
    wchar_t system[MAX_PATH]{};
    if (!GetSystemDirectoryW(system, MAX_PATH))
      return false;
    const auto path = std::wstring(system) + L"\\d3dcompiler_47.dll";
    HMODULE dll =
        LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll)
      return false;
    auto compile = reinterpret_cast<decltype(&D3DCompile)>(
        GetProcAddress(dll, "D3DCompile"));
    constexpr char text[] =
        "Texture2D<float4> image:register(t0);float4 VS(uint "
        "id:SV_VertexID):SV_POSITION{float2 p=float2((id<<1)&2,id&2);return "
        "float4(p*float2(2,-2)+float2(-1,1),0,1);}float4 PS(float4 "
        "p:SV_POSITION):SV_Target{return "
        "float4(image.Load(int3(int2(p.xy),0)).rgb,1);}";
    // Keep position and UV in the same signature order for both stages.
    constexpr char filtered[] =
        "Texture2D<float4> image:register(t0);SamplerState linearClamp:register(s0);"
        "struct Vertex{float4 position:SV_POSITION;float2 uv:TEXCOORD0;};"
        "Vertex VS(uint id:SV_VertexID){Vertex v;v.uv=float2((id<<1)&2,id&2);"
        "v.position=float4(v.uv*float2(2,-2)+float2(-1,1),0,1);return v;}"
        "float4 PS(Vertex v):SV_Target{return float4(image.Sample(linearClamp,v.uv).rgb,1);}";
    const auto* source = scale ? filtered : text;
    const auto length = scale ? sizeof(filtered) - 1 : sizeof(text) - 1;
    Object<ID3DBlob> vertex, pixel, errors;
    HRESULT hr =
        compile ? compile(source, length, nullptr, nullptr, nullptr,
                          "VS", "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                          vertex.Put(), errors.Put())
                : E_FAIL;
    if (SUCCEEDED(hr))
      hr = compile(source, length, nullptr, nullptr, nullptr, "PS",
                   "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, pixel.Put(),
                   errors.Put());
    if (SUCCEEDED(hr))
      hr = device->CreateVertexShader(vertex->GetBufferPointer(),
                                      vertex->GetBufferSize(), nullptr,
                                      vs.Put());
    if (SUCCEEDED(hr))
      hr = device->CreatePixelShader(pixel->GetBufferPointer(),
                                     pixel->GetBufferSize(), nullptr, ps.Put());
    if (scale && SUCCEEDED(hr)) {
      D3D11_SAMPLER_DESC desc{};
      desc.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
      desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
      desc.MaxAnisotropy = 1;
      desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
      hr = device->CreateSamplerState(&desc, sampler.Put());
    }
    // Release compiler-owned blobs before unloading their implementation.
    errors.Reset();
    pixel.Reset();
    vertex.Reset();
    FreeLibrary(dll);
    return SUCCEEDED(hr);
  }
  void Draw(ID3D11DeviceContext *context, ID3D11ShaderResourceView *source,
            ID3D11RenderTargetView *target, unsigned width, unsigned height) {
    D3D11_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
    context->RSSetViewports(1, &viewport);
    context->RSSetState(nullptr);
    context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    context->OMSetDepthStencilState(nullptr, 0);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vs.p, nullptr, 0);
    context->PSSetShader(ps.p, nullptr, 0);
    context->PSSetShaderResources(0, 1, &source);
    if (sampler.p)
      context->PSSetSamplers(0, 1, &sampler.p);
    context->OMSetRenderTargets(1, &target, nullptr);
    context->Draw(3, 0);
    ID3D11ShaderResourceView *empty = nullptr;
    context->PSSetShaderResources(0, 1, &empty);
    context->OMSetRenderTargets(0, nullptr, nullptr);
  }
};
struct Section {
  Handle mapping;
  Shared *shared = nullptr;
  ~Section() {
    if (shared)
      UnmapViewOfFile(shared);
  }
};
// Keep the shared slot claimed until the last GPU read has been queued. A
// lease owns its handles/context/view independently of Consumer generations.
struct ImageLease {
  std::shared_ptr<Section> section;
  std::shared_ptr<OpaqueCopy> opaque;
  Object<ID3D11Texture2D> texture;
  Object<ID3D11ShaderResourceView> srv;
  Object<ID3D11Fence> done;
  Object<ID3D11DeviceContext4> context;
  unsigned slotIndex = 0, generation = 0;
  std::uint64_t value = 0;
  bool used = false;
  // State+generation occupy the first aligned eight bytes. Compare both in
  // one operation: releasing an old lease must never free a new generation's
  // Reading slot, even when Reset races this destructor.
  static bool ChangeSlot(Slot &slot, unsigned generation, LONG from, LONG to) {
    static_assert(offsetof(Slot, state) == 0 && offsetof(Slot, generation) == 4,
                  "atomic slot identity");
    const auto identity = std::uint64_t(generation) << 32;
    const auto expected = LONG64(identity | std::uint32_t(from));
    return InterlockedCompareExchange64(reinterpret_cast<volatile LONG64 *>(&slot),
                                        LONG64(identity | std::uint32_t(to)),
                                        expected) == expected;
  }
  static void ReleaseSlot(Slot &slot, unsigned generation, LONG state) {
    ChangeSlot(slot, generation, Reading, state);
  }
  ~ImageLease() {
    HRESULT hr = S_OK;
    if (used) {
      hr = context->Signal(done.p, value);
      context->Flush();
    }
    if (FAILED(hr)) {
      auto &s = *section->shared;
      if (s.generation == generation &&
          Atomic(s.consumerPid) == LONG(GetCurrentProcessId()))
        InterlockedExchange(&s.cpuRequested, 1);
      return; // An unfenced read cannot make the slot reusable.
    }
    ReleaseSlot(section->shared->slots[slotIndex], generation,
                used ? Free : Ready);
  }
  void Draw(ID3D11RenderTargetView *target, unsigned width, unsigned height) {
    used = true;
    opaque->Draw(context.p, srv.p, target, width, height);
  }
  void CopyTo(ID3D11Texture2D *target) {
    used = true;
    context->CopyResource(target, texture.p);
  }
};
struct UploadTarget {
  Object<ID3D11RenderTargetView> rtv;
  Object<ID3D11Texture2D> intermediate;
  bool Create(ID3D11Device *device, ID3D11Texture2D *target) {
    D3D11_TEXTURE2D_DESC desc{};
    target->GetDesc(&desc);
    if (desc.ArraySize != 1 || desc.MipLevels != 1 || desc.SampleDesc.Count != 1 ||
        (desc.Format != DXGI_FORMAT_B8G8R8A8_TYPELESS &&
         desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM &&
         desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM_SRGB))
      return false;
    // Source RGB already contains the game's display-encoded bytes. An UNORM
    // view prevents a second sRGB encode when the runtime uses an sRGB chain.
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    view.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    if (SUCCEEDED(device->CreateRenderTargetView(target, &view, rtv.Put())))
      return true;
    // Retain the two-pass path if a runtime disallows the required view.
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    desc.CPUAccessFlags = desc.MiscFlags = 0;
    return SUCCEEDED(device->CreateTexture2D(&desc, nullptr, intermediate.Put())) &&
           SUCCEEDED(device->CreateRenderTargetView(intermediate.p, &view, rtv.Put()));
  }
};
struct Consumer {
  Handle process;
  std::shared_ptr<Section> section;
  Shared *shared = nullptr;
  DWORD pid = 0;
  Object<ID3D11Device1> device1;
  Object<ID3D11Device5> device5;
  Object<ID3D11DeviceContext4> context4;
  Object<ID3D11Fence> ready, done[SlotCount];
  Object<ID3D11Texture2D> texture[SlotCount], image[4];
  Object<ID3D11ShaderResourceView> srv[SlotCount];
  Object<ID3D11RenderTargetView> rtv[4];
  ID3D11Device *device = nullptr;
  ID3D11DeviceContext *context = nullptr;
  LUID adapter{};
  std::shared_ptr<OpaqueCopy> opaque = std::make_shared<OpaqueCopy>();
  std::uint32_t generation = 0, rejected = 0;
  bool capable = false, direct = false;
  SharedD3D9::Consumer shared9;
  const char *reason = "disabled";
  std::uint64_t copies = 0, bytesAvoided = 0, rejections = 0, directReads = 0;
  ~Consumer() {
    if (shared && Atomic(shared->consumerPid) == LONG(GetCurrentProcessId())) {
      InterlockedExchange(&shared->consumerEnabled, 0);
      InterlockedCompareExchange(&shared->consumerPid, 0,
                                 GetCurrentProcessId());
    }
  }
  bool Open(DWORD gamePid, ID3D11Device *d, ID3D11DeviceContext *c,
            bool enabled, bool directUpload = false) {
    direct = directUpload;
    if (!enabled) {
      reason = "disabled";
      return false;
    }
    device = d;
    context = c;
    pid = gamePid;
    const bool legacy = shared9.Open(pid, d, c, *opaque);
    const bool on12 = OpenOn12();
    if (legacy && !on12)
      reason = shared9.reason;
    return on12 || legacy;
  }
  bool OpenOn12() {
    wchar_t name[100];
    Name(name, 100, pid);
    section = std::make_shared<Section>();
    section->mapping.p = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
    if (!section->mapping.p) {
      reason = "gpu_source_not_enabled";
      return false;
    }
    shared = static_cast<Shared *>(
        MapViewOfFile(section->mapping.p, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
    section->shared = shared;
    if (!Compatible(shared, pid)) {
      reason = "gpu_protocol_mismatch";
      return false;
    }
    const LONG own = LONG(GetCurrentProcessId()),
               previous = Atomic(shared->consumerPid);
    if (previous && previous != own) {
      Handle prior;
      prior.p = OpenProcess(SYNCHRONIZE, FALSE, DWORD(previous));
      const bool dead = prior.p
                            ? WaitForSingleObject(prior.p, 0) == WAIT_OBJECT_0
                            : GetLastError() == ERROR_INVALID_PARAMETER;
      if (!dead) {
        reason = "gpu_consumer_already_owned";
        return false;
      }
    }
    if (InterlockedCompareExchange(&shared->consumerPid, own, previous) !=
        previous) {
      reason = "gpu_consumer_claim_failed";
      return false;
    }
    process.p = OpenProcess(PROCESS_DUP_HANDLE | SYNCHRONIZE, FALSE, pid);
    if (!process.p) {
      reason = "gpu_source_process_unavailable";
      return false;
    }
    Object<IDXGIDevice> dxgi;
    Object<IDXGIAdapter> gpu;
    DXGI_ADAPTER_DESC desc{};
    HRESULT hr = device->QueryInterface(__uuidof(IDXGIDevice),
                                        reinterpret_cast<void **>(dxgi.Put()));
    if (SUCCEEDED(hr))
      hr = dxgi->GetAdapter(gpu.Put());
    if (SUCCEEDED(hr))
      hr = gpu->GetDesc(&desc);
    adapter = desc.AdapterLuid;
    if (SUCCEEDED(hr))
      hr = device->QueryInterface(__uuidof(ID3D11Device1),
                                  reinterpret_cast<void **>(device1.Put()));
    if (SUCCEEDED(hr))
      hr = device->QueryInterface(__uuidof(ID3D11Device5),
                                  reinterpret_cast<void **>(device5.Put()));
    if (SUCCEEDED(hr))
      hr = context->QueryInterface(__uuidof(ID3D11DeviceContext4),
                                   reinterpret_cast<void **>(context4.Put()));
    capable = SUCCEEDED(hr) && opaque->Create(device);
    reason = capable ? "waiting_for_gpu_source"
                     : "gpu_fence_or_copy_shader_unavailable";
    TickOn12();
    return capable;
  }
  void RequestCPU(const char *why) {
    reason = why;
    ++rejections;
    if (shared)
      InterlockedExchange(&shared->cpuRequested, 1);
  }
  bool Duplicate(std::uint64_t remote, Handle &local) {
    return remote &&
           DuplicateHandle(
               process.p, reinterpret_cast<HANDLE>(std::uintptr_t(remote)),
               GetCurrentProcess(), &local.p, 0, FALSE, DUPLICATE_SAME_ACCESS);
  }
  void ClearImages() {
    ready.Reset();
    for (unsigned i = 0; i < SlotCount; ++i) {
      srv[i].Reset();
      texture[i].Reset();
      done[i].Reset();
      rtv[i].Reset();
      image[i].Reset();
    }
    generation = 0;
  }
  bool Tick() {
    const bool legacy = shared9.Tick();
    const bool on12 = TickOn12();
    if (shared9.section && !on12)
      reason = shared9.reason;
    return legacy || on12;
  }
  // Both eyes queue their Shared9 copies on the same immediate context.
  void FlushShared9Reads() { shared9.FlushReads(); }
  bool TickOn12() {
    if (!shared || Atomic(shared->consumerPid) != LONG(GetCurrentProcessId()))
      return false;
    InterlockedExchange(&shared->consumerTick, GetTickCount());
    Header h{};
    if (!ReadHeader(*shared, h) || !h.generation) {
      if (rejected) {
        rejected = 0;
        InterlockedExchange(&shared->cpuRequested, 0);
      }
      InterlockedExchange(&shared->consumerEnabled, capable);
      return false;
    }
    InterlockedExchange(&shared->consumerEnabled,
                        capable && rejected != h.generation);
    if (!capable || rejected == h.generation)
      return false;
    if (generation == h.generation)
      return true;
    ClearImages();
    if (!ValidHeader(h) || !SameAdapter(h.adapter, adapter)) {
      rejected = h.generation;
      RequestCPU("gpu_adapter_or_description_mismatch");
      return false;
    }
    Handle handle;
    HRESULT hr =
        Duplicate(h.readyHandle, handle)
            ? device5->OpenSharedFence(handle.p, __uuidof(ID3D11Fence),
                                       reinterpret_cast<void **>(ready.Put()))
            : E_FAIL;
    for (unsigned i = 0; i < SlotCount && SUCCEEDED(hr); ++i) {
      handle.Reset();
      if (!Duplicate(h.textureHandle[i], handle)) {
        hr = E_FAIL;
        break;
      }
      hr = device1->OpenSharedResource1(
          handle.p, __uuidof(ID3D11Texture2D),
          reinterpret_cast<void **>(texture[i].Put()));
      D3D11_TEXTURE2D_DESC desc{};
      if (SUCCEEDED(hr)) {
        texture[i]->GetDesc(&desc);
        if (desc.Width != h.width || desc.Height != h.height ||
            desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM || desc.MipLevels != 1 ||
            desc.ArraySize != 1 || desc.SampleDesc.Count != 1)
          hr = E_INVALIDARG;
      }
      if (SUCCEEDED(hr))
        hr = device->CreateShaderResourceView(texture[i].p, nullptr,
                                              srv[i].Put());
      handle.Reset();
      if (SUCCEEDED(hr) && !Duplicate(h.doneHandle[i], handle))
        hr = E_FAIL;
      if (SUCCEEDED(hr))
        hr = device5->OpenSharedFence(handle.p, __uuidof(ID3D11Fence),
                                      reinterpret_cast<void **>(done[i].Put()));
    }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = h.width;
    desc.Height = h.height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    for (unsigned i = 0; !direct && i < 4 && SUCCEEDED(hr); ++i) {
      hr = device->CreateTexture2D(&desc, nullptr, image[i].Put());
      if (SUCCEEDED(hr))
        hr = device->CreateRenderTargetView(image[i].p, nullptr, rtv[i].Put());
    }
    Header verified{};
    if (FAILED(hr) || !ReadHeader(*shared, verified) ||
        verified.generation != h.generation) {
      ClearImages();
      rejected = h.generation;
      RequestCPU("gpu_resource_open_failed");
      return false;
    }
    generation = h.generation;
    InterlockedExchange(&shared->cpuRequested, 0);
    MemoryBarrier();
    InterlockedExchange(&shared->acceptedGeneration, generation);
    reason = "gpu_resources_ready";
    return true;
  }
  struct On12Claim {
    Slot *slot = nullptr;
    unsigned generation = 0;
    On12Claim() = default;
    On12Claim(const On12Claim &) = delete;
    On12Claim &operator=(const On12Claim &) = delete;
    ~On12Claim() { Release(Ready); }
    void Release(LONG state) {
      if (slot)
        ImageLease::ReleaseSlot(*slot, generation, state);
      slot = nullptr;
    }
  };

  static bool ClaimOn12(Slot &slot, unsigned generation, unsigned eye,
                        unsigned epoch, const VRIPC::EyeMetadata &expected,
                        std::uint64_t completed, On12Claim &claim) {
    if (!ImageLease::ChangeSlot(slot, generation, Ready, Reading))
      return false;
    claim.slot = &slot;
    claim.generation = generation;
    return slot.transportEpoch == epoch && (slot.eyeMask & (1u << eye)) &&
           !std::memcmp(&slot.metadata, &expected, sizeof(expected)) &&
           slot.value <= completed;
  }

  struct On12Read {
    unsigned slot, epoch;
    VRIPC::EyeMetadata metadata;
    ID3D11Texture2D *preserve;
    ID3D11Texture2D *output = nullptr;
    std::shared_ptr<ImageLease> lease;
    bool cached = false;
  };

  bool ReadOn12Pair(On12Read (&eyes)[2]) {
    if (eyes[0].cached && eyes[1].cached)
      return true;
    if (!TickOn12())
      return false;
    const auto completed = ready->GetCompletedValue();
    if (completed == UINT64_MAX) {
      RequestCPU("gpu_source_device_removed");
      return false;
    }
    // Reserve both ready inputs before consuming either GPU texture. A right
    // copy whose fence hasn't signaled leaves the left slot available to retry.
    On12Claim claims[2];
    for (unsigned eye = 0; eye < 2; ++eye) {
      const auto &read = eyes[eye];
      if (!read.cached &&
          (read.slot >= SlotCount ||
           !ClaimOn12(shared->slots[read.slot], generation, eye, read.epoch,
                      read.metadata, completed, claims[eye])))
        return false;
    }
    for (unsigned eye = 0; eye < 2; ++eye) {
      auto &read = eyes[eye];
      if (!read.cached &&
          !ReadClaimedOn12(eye, read.slot, read.metadata, read.output,
                           read.preserve, &read.lease, claims[eye]))
        return false;
    }
    return true;
  }

  bool Read(unsigned eye, unsigned slotIndex, unsigned epoch,
            const VRIPC::EyeMetadata &expected, ID3D11Texture2D *&output,
            ID3D11Texture2D *preserve = nullptr,
            std::shared_ptr<ImageLease> *lease = nullptr, bool opaqueProjection = false) {
    output = nullptr;
    if (lease)
      lease->reset();
    if (slotIndex & SharedD3D9::SlotTag) {
      const bool copied = shared9.Read(eye, slotIndex & ~SharedD3D9::SlotTag,
                                       epoch, expected, output, preserve, *opaque, opaqueProjection);
      reason = shared9.reason;
      if (copied) {
        ++copies;
        bytesAvoided += std::uint64_t(expected.stride) * expected.height;
      }
      return copied;
    }
    if (direct && !lease)
      return false;
    if (eye > 1 || slotIndex >= SlotCount || !TickOn12())
      return false;
    const auto complete = ready->GetCompletedValue();
    if (complete == UINT64_MAX) {
      RequestCPU("gpu_source_device_removed");
      return false;
    }
    On12Claim claim;
    if (!ClaimOn12(shared->slots[slotIndex], generation, eye, epoch,
                   expected, complete, claim))
      return false;
    return ReadClaimedOn12(eye, slotIndex, expected, output, preserve, lease, claim);
  }

  bool ReadClaimedOn12(unsigned eye, unsigned slotIndex,
                      const VRIPC::EyeMetadata &expected, ID3D11Texture2D *&output,
                      ID3D11Texture2D *preserve, std::shared_ptr<ImageLease> *lease,
                      On12Claim &claim) {
    const auto value = claim.slot->value;
    if (direct) {
      std::shared_ptr<ImageLease> held;
      try { held = std::make_shared<ImageLease>(); }
      catch (...) {
        RequestCPU("gpu_lease_allocation_failed");
        return false;
      }
      held->section = section;
      held->opaque = opaque;
      held->slotIndex = slotIndex;
      held->generation = generation;
      held->value = value;
      held->texture.p = texture[slotIndex].p; held->texture->AddRef();
      held->srv.p = srv[slotIndex].p; held->srv->AddRef();
      held->done.p = done[slotIndex].p; held->done->AddRef();
      held->context.p = context4.p; held->context->AddRef();
      output = held->texture.p;
      *lease = std::move(held);
      claim.slot = nullptr; // The lease now owns the slot.
      ++directReads;
      ++copies;
      bytesAvoided += std::uint64_t(expected.stride) * expected.height;
      reason = "gpu_direct_ready";
      return true;
    }
    const auto target = eye * 2 + (image[eye * 2].p == preserve ? 1 : 0);
    opaque->Draw(context, srv[slotIndex].p, rtv[target].p, expected.width,
                expected.height);
    HRESULT hr = context4->Signal(done[slotIndex].p, value);
    context->Flush();
    if (FAILED(hr) || FAILED(device->GetDeviceRemovedReason())) {
      claim.Release(Free);
      RequestCPU("gpu_consumer_copy_failed");
      return false;
    }
    MemoryBarrier();
    claim.Release(Free);
    output = image[target].p;
    ++copies;
    bytesAvoided += std::uint64_t(expected.stride) * expected.height;
    reason = "gpu_active";
    return true;
  }
};
} // namespace GPUFrame
