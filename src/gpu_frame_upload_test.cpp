// Exact-byte oracle and GPU timestamp comparison for the host upload passes.
// This is not a headset/game FPS benchmark.
#define NOMINMAX
#include "gpu_frame_consumer.hpp"
#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace UploadBench {
using GPUFrame::Object;
void Check(bool ok, const char *message) {
  if (!ok) throw std::runtime_error(message);
}
void Hr(HRESULT hr, const char *message) { Check(SUCCEEDED(hr), message); }
template <class T>
void Data(ID3D11DeviceContext *context, ID3D11Query *query, T &value) {
  const auto start = GetTickCount();
  HRESULT hr;
  while ((hr = context->GetData(query, &value, sizeof(value), 0)) == S_FALSE) {
    Check(GetTickCount() - start < 10000, "bounded GPU query timeout");
    Sleep(1);
  }
  Hr(hr, "GPU timestamp query");
}
std::uint32_t Color(unsigned x, unsigned y) {
  return (x & 255u) | ((y & 255u) << 8) | (((x + y) & 255u) << 16) |
         (((x ^ y) & 255u) << 24);
}
void Pixels(ID3D11Device *device, ID3D11DeviceContext *context,
            ID3D11Texture2D *texture) {
  D3D11_TEXTURE2D_DESC desc{};
  texture->GetDesc(&desc);
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.Usage = D3D11_USAGE_STAGING;
  desc.BindFlags = desc.MiscFlags = 0;
  desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  Object<ID3D11Texture2D> staging;
  Hr(device->CreateTexture2D(&desc, nullptr, staging.Put()), "oracle texture");
  context->CopyResource(staging.p, texture);
  D3D11_MAPPED_SUBRESOURCE map{};
  Hr(context->Map(staging.p, 0, D3D11_MAP_READ, 0, &map), "oracle map");
  bool exact = true;
  for (unsigned y = 0; y < desc.Height; ++y) {
    const auto *row = reinterpret_cast<const std::uint32_t *>(
        static_cast<const unsigned char *>(map.pData) + size_t(y) * map.RowPitch);
    for (unsigned x = 0; x < desc.Width; ++x)
      exact &= row[x] == (Color(x, y) | 0xff000000u);
  }
  context->Unmap(staging.p, 0);
  Check(exact, "all RGB bytes and opaque alpha match (no gamma conversion)");
}
template <class Draw>
double Time(ID3D11Device *device, ID3D11DeviceContext *context, Draw draw) {
  Object<ID3D11Query> disjoint, begin, end;
  D3D11_QUERY_DESC desc{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
  Hr(device->CreateQuery(&desc, disjoint.Put()), "disjoint query");
  desc.Query = D3D11_QUERY_TIMESTAMP;
  Hr(device->CreateQuery(&desc, begin.Put()), "begin query");
  Hr(device->CreateQuery(&desc, end.Put()), "end query");
  std::vector<double> times;
  for (unsigned run = 0; run < 6; ++run) {
    context->Begin(disjoint.p);
    context->End(begin.p);
    for (unsigned frame = 0; frame < 32; ++frame) draw();
    context->End(end.p);
    context->End(disjoint.p);
    context->Flush();
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
    UINT64 a = 0, b = 0;
    Data(context, disjoint.p, clock);
    Data(context, begin.p, a);
    Data(context, end.p, b);
    Check(!clock.Disjoint && clock.Frequency && b >= a, "valid GPU timestamps");
    if (run) times.push_back(double(b - a) * 1000 / double(clock.Frequency) / 32);
  }
  std::sort(times.begin(), times.end());
  return times[times.size() / 2];
}
void CheckRecordingScale(ID3D11Device *device, ID3D11DeviceContext *context,
                         ID3D11ShaderResourceView *source) {
  constexpr unsigned width=1920, height=1080;
  D3D11_TEXTURE2D_DESC desc{};
  desc.Width=width; desc.Height=height;
  desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
  desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.BindFlags=D3D11_BIND_RENDER_TARGET;
  Object<ID3D11Texture2D> target, staging;
  Object<ID3D11RenderTargetView> view;
  Hr(device->CreateTexture2D(&desc,nullptr,target.Put()), "recording target");
  Hr(device->CreateRenderTargetView(target.p,nullptr,view.Put()), "recording target view");
  desc.Usage=D3D11_USAGE_STAGING;
  desc.BindFlags=0;
  desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
  Hr(device->CreateTexture2D(&desc,nullptr,staging.Put()), "recording readback");
  GPUFrame::OpaqueCopy scaler;
  Check(scaler.Create(device,true), "recording scaler shaders");
  scaler.Draw(context,source,view.p,width,height);
  context->CopyResource(staging.p,target.p);
  D3D11_MAPPED_SUBRESOURCE map{};
  Hr(context->Map(staging.p,0,D3D11_MAP_READ,0,&map), "recording map");
  bool positionsMatch=true;
  // For a 2x downsample the linear tap lies between two texels on each axis.
  // This range avoids wrapping the input colour pattern at 255.
  for (const unsigned y : {3u,23u}) {
    const auto* row=static_cast<const unsigned char*>(map.pData)+size_t(y)*map.RowPitch;
    for (const unsigned x : {7u,31u}) {
      const auto* pixel=row+x*4;
      positionsMatch &= std::abs(int(pixel[0])-int(2*x))<=1 &&
                        std::abs(int(pixel[1])-int(2*y))<=1 &&
                        std::abs(int(pixel[2])-int(2*x+2*y+1))<=1 && pixel[3]==255;
    }
  }
  context->Unmap(staging.p,0);
  Check(positionsMatch, "recording scaler keeps both texture axes and spatial detail");
}
void Compare(ID3D11Device *device, ID3D11DeviceContext *context,
             unsigned width, unsigned height) {
  std::vector<std::uint32_t> pixels(size_t(width) * height);
  for (unsigned y = 0; y < height; ++y)
    for (unsigned x = 0; x < width; ++x)
      pixels[size_t(y) * width + x] = Color(x, y);
  D3D11_TEXTURE2D_DESC desc{};
  desc.Width = width; desc.Height = height;
  desc.ArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  D3D11_SUBRESOURCE_DATA data{pixels.data(), width * 4, 0};
  Object<ID3D11Texture2D> source, privateImage, target, fallbackImage;
  Object<ID3D11ShaderResourceView> srv;
  Hr(device->CreateTexture2D(&desc, &data, source.Put()), "source pixels");
  Hr(device->CreateShaderResourceView(source.p, nullptr, srv.Put()), "source view");
  GPUFrame::UploadTarget owned, direct, fallback;
  desc.BindFlags = D3D11_BIND_RENDER_TARGET;
  Hr(device->CreateTexture2D(&desc, nullptr, privateImage.Put()), "private image");
  Check(owned.Create(device, privateImage.p), "private image target");
  desc.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
  Hr(device->CreateTexture2D(&desc, nullptr, target.Put()), "typeless XR target");
  Check(direct.Create(device, target.p) && !direct.intermediate.p, "direct UNORM view");
  GPUFrame::OpaqueCopy opaque;
  Check(opaque.Create(device), "opaque copy shaders");
  auto baseline = [&] {
    opaque.Draw(context, srv.p, owned.rtv.p, width, height);
    context->CopyResource(target.p, privateImage.p);
  };
  auto optimized = [&] { opaque.Draw(context, srv.p, direct.rtv.p, width, height); };
  baseline(); Pixels(device, context, target.p);
  optimized(); Pixels(device, context, target.p);
  const double oldMs = Time(device, context, baseline);
  const double newMs = Time(device, context, optimized);
  // Simulate a runtime texture that cannot supply the required render view.
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  Hr(device->CreateTexture2D(&desc, nullptr, fallbackImage.Put()), "restricted target");
  Check(fallback.Create(device, fallbackImage.p) && fallback.intermediate.p,
        "unsupported direct view retains the intermediate path");
  opaque.Draw(context, srv.p, fallback.rtv.p, width, height);
  context->CopyResource(fallbackImage.p, fallback.intermediate.p);
  Pixels(device, context, fallbackImage.p);
  if (width==3840 && height==2160)
    CheckRecordingScale(device,context,srv.p);
  std::printf("GPU_UPLOAD {\"width\":%u,\"height\":%u,\"baselineGpuMs\":%.6f,"
              "\"directGpuMs\":%.6f,\"medianRuns\":5,\"batchFrames\":32,"
              "\"exactPixels\":true,\"viewFallback\":true}\n", width, height, oldMs, newMs);
}
int Run() {
  try {
    GPUFrame::Slot slot{};
    slot.generation = 2; slot.state = GPUFrame::Reading;
    GPUFrame::ImageLease::ReleaseSlot(slot, 1, GPUFrame::Free);
    Check(slot.state == GPUFrame::Reading, "old lease leaves new slot claimed");
    GPUFrame::ImageLease::ReleaseSlot(slot, 2, GPUFrame::Ready);
    Check(slot.state == GPUFrame::Ready, "unused current lease becomes reclaimable");
    Check(!GPUFrame::ImageLease::ChangeSlot(slot, 1, GPUFrame::Ready, GPUFrame::Reading) &&
              slot.state == GPUFrame::Ready,
          "reader with stale generation cannot claim a new slot");
    Check(GPUFrame::ImageLease::ChangeSlot(slot, 2, GPUFrame::Ready, GPUFrame::Reading),
          "reader claims state and generation atomically");
    Object<ID3D11Device> device;
    Object<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level{};
    Hr(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                         D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                         D3D11_SDK_VERSION, device.Put(), &level, context.Put()), "D3D11 GPU");
    Compare(device.p, context.p, 2560, 1440);
    Compare(device.p, context.p, 3840, 2160);
    context->ClearState(); context->Flush();
    return 0;
  } catch (const std::exception &e) {
    std::fprintf(stderr, "GPU upload test failed: %s\n", e.what());
    return 1;
  }
}
} // namespace UploadBench
