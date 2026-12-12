// Test-only host: synthetic head pose, no runtime/headset. Never packaged as
// the real OpenXR host. Reuses production readers to inspect actual game
// frames.
#define wmain RealOpenXRHostEntry
#include "openxr_host.cpp"
#undef wmain

int wmain(int argc, wchar_t **argv) {
  DWORD pid = 0;
  unsigned seconds = 600;
  for (int i = 1; i < argc; ++i) {
    if (!std::wcscmp(argv[i], L"--probe"))
      return 0;
    if (!std::wcscmp(argv[i], L"--pid") && i + 1 < argc)
      pid = std::wcstoul(argv[++i], nullptr, 10);
    else if (!std::wcscmp(argv[i], L"--output") && i + 1 < argc)
      outputDirectory = argv[++i];
    else if (!std::wcscmp(argv[i], L"--seconds") && i + 1 < argc)
      seconds = std::min(600u, unsigned(std::wcstoul(argv[++i], nullptr, 10)));
  }
  if (!pid || outputDirectory.empty())
    return 2;
  if (outputDirectory.back() != L'\\')
    outputDirectory += L'\\';
  Source source;
  TrackingPublisher tracking;
  OpenXRRenderer renderer;
  if (!source.Open(pid) || !tracking.Open(pid))
    return 3;
  D3D_FEATURE_LEVEL level{};
  if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                               D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                               D3D11_SDK_VERSION, &renderer.device, &level,
                               &renderer.context)))
    return 4;
  GPUFrame::Consumer gpu;
  gpu.Open(pid, renderer.device, renderer.context, true);
  for (unsigned eye = 0; eye < 2; ++eye) {
    source.shared->eyeOffset[eye][0] = eye ? .032f : -.032f;
    for (auto &f : source.shared->eyeFov[eye])
      f = 1;
  }
  CapturedEye eyes[2];
  std::uint64_t skips = 0, bytes = 0, readbacks = 0, nonblack = 0, checksum = 0;
  std::uint64_t sceneReads[2]{}, lastSceneId[2]{};
  unsigned width = 0, height = 0;
  DWORD statusTick = 0;
  const DWORD start = GetTickCount();
  GPUFrame::Object<ID3D11Texture2D> staging;
  while (source.Running() && GetTickCount() - start < seconds * 1000) {
    const auto now = GetTickCount();
    Hands::TrackingFrame pose{};
    pose.tick = pose.head.tick = now;
    pose.present = pose.mounted = true;
    pose.head.orientationValid = pose.head.positionValid = true;
    pose.head.position[1] = 1.7f;
    pose.head.sensorTime = now / 1000.0;
    pose.head.rotation[0] = pose.head.rotation[4] = pose.head.rotation[8] = 1;
    tracking.Publish(pose, true, 0,
                     "HEADLESS GPU TEST: synthetic pose, no HMD.");
    InterlockedExchange(&source.shared->hostHeartbeatTick, now);
    InterlockedExchange(&source.shared->hostReady, 1);
    gpu.Tick();
    const auto previous = gpu.copies;
    ReadEyes(*source.shared, eyes, 0, skips, bytes, &gpu);
    for (unsigned i = 0; i < 2; ++i)
      if (eyes[i].policy.available && eyes[i].gpuTexture &&
          eyes[i].policy.metadata.poseValid == VRIPC::kSceneFrame &&
          eyes[i].policy.metadata.frameId != lastSceneId[i]) {
        lastSceneId[i] = eyes[i].policy.metadata.frameId;
        ++sceneReads[i];
      }
    if (gpu.copies != previous && (!readbacks || now - statusTick > 1000)) {
      for (auto &eye : eyes)
        if (eye.policy.available && eye.gpuTexture) {
          const auto &m = eye.policy.metadata;
          if (width != m.width || height != m.height || !staging.p) {
            width = m.width;
            height = m.height;
            D3D11_TEXTURE2D_DESC desc{};
            eye.gpuTexture->GetDesc(&desc);
            desc.Usage = D3D11_USAGE_STAGING;
            desc.BindFlags = desc.MiscFlags = 0;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(renderer.device->CreateTexture2D(&desc, nullptr,
                                                        staging.Put())))
              return 5;
          }
          renderer.context->CopyResource(staging.p, eye.gpuTexture.get());
          D3D11_MAPPED_SUBRESOURCE data{};
          if (FAILED(renderer.context->Map(staging.p, 0, D3D11_MAP_READ, 0,
                                           &data)))
            return 6;
          nonblack = 0;
          checksum = 14695981039346656037ull;
          for (unsigned y = 0; y < height; ++y) {
            const auto *row = static_cast<const unsigned char *>(data.pData) +
                              size_t(y) * data.RowPitch;
            for (unsigned x = 0; x < width; ++x) {
              if (row[x * 4] || row[x * 4 + 1] || row[x * 4 + 2])
                ++nonblack;
              for (unsigned c = 0; c < 4; ++c) {
                checksum ^= row[x * 4 + c];
                checksum *= 1099511628211ull;
              }
            }
          }
          renderer.context->Unmap(staging.p, 0);
          ++readbacks;
          break;
        }
    }
    if (now - statusTick > 1000) {
      statusTick = now;
      std::wstring path, temp;
      FILE *f = RuntimePaths::OpenStatus(
          outputDirectory, L"BloodMoneyGPU-headless-status.json", path, temp);
      if (f) {
        std::fprintf(
            f,
            "{\"testOnly\":true,\"syntheticPose\":true,\"gamePid\":%lu,"
            "\"reason\":\"%s\",\"gpuCopies\":%llu,\"bytesAvoided\":%llu,"
            "\"sourceWidth\":%u,\"sourceHeight\":%u,\"validationReadbacks\":%"
            "llu,\"nonblackPixels\":%llu,\"checksum\":\"%016llx\","
            "\"sceneReads\":[%llu,%llu],\"lastSceneFrameId\":[%llu,%llu]}\n",
            pid, gpu.reason, (unsigned long long)gpu.copies,
            (unsigned long long)gpu.bytesAvoided, width, height,
            (unsigned long long)readbacks, (unsigned long long)nonblack,
            (unsigned long long)checksum, (unsigned long long)sceneReads[0],
            (unsigned long long)sceneReads[1],
            (unsigned long long)lastSceneId[0],
            (unsigned long long)lastSceneId[1]);
        std::fclose(f);
        RuntimePaths::PublishStatus(temp, path);
      }
    }
    Sleep(2);
  }
  InterlockedExchange(&source.shared->hostReady, 0);
  return gpu.copies && readbacks && nonblack ? 0 : 7;
}
