#pragma once
#include "vr_ipc.hpp"

// Optional v1 side channel. Textures/fences are NT handles, duplicated from the
// producer process; this mapping never contains pixels or process pointers.
namespace GPUFrame {
constexpr std::uint32_t Magic = 0x47564d42, Version = 1, SlotCount = 4;
enum : LONG { Free = 0, Writing = 1, Ready = 2, Reading = 3 };
inline LONG Atomic(volatile LONG &v) {
  return InterlockedCompareExchange(&v, 0, 0);
}
#pragma pack(push, 8)
struct alignas(64) Slot {
  volatile LONG state;
  std::uint32_t generation, transportEpoch, eyeMask;
  std::uint64_t value;
  VRIPC::EyeMetadata metadata;
};
struct alignas(64) Shared {
  std::uint32_t magic, version, bytes, gamePid;
  volatile LONG headerSequence, consumerPid, consumerTick, consumerEnabled;
  volatile LONG acceptedGeneration, cpuRequested;
  std::uint32_t generation, width, height, format;
  LUID adapter;
  std::uint64_t readyHandle, textureHandle[SlotCount], doneHandle[SlotCount];
  std::uint8_t reserved[56]; // Explicit padding: pack(8) caps member alignment.
  Slot slots[SlotCount];
};
struct Header {
  std::uint32_t generation, width, height, format;
  LUID adapter;
  std::uint64_t readyHandle, textureHandle[SlotCount], doneHandle[SlotCount];
};
#pragma pack(pop)
static_assert(sizeof(Slot) == 128 && offsetof(Slot, metadata) == 24,
              "GPU slot ABI");
static_assert(offsetof(Shared, slots) == 192 && sizeof(Shared) == 704,
              "GPU mapping ABI");
inline void Name(wchar_t *out, std::size_t count, DWORD pid) {
  swprintf(out, count, L"Local\\BloodMoneyVR-GPU-%lu", pid);
}
inline bool Compatible(const Shared *p, DWORD pid) {
  return p && p->magic == Magic && p->version == Version &&
         p->bytes == sizeof(Shared) && p->gamePid == pid;
}
inline bool ReadHeader(Shared &p, Header &out) {
  const auto seq = Atomic(p.headerSequence);
  if (!seq || (seq & 1))
    return false;
  Header h{};
  h.generation = p.generation;
  h.width = p.width;
  h.height = p.height;
  h.format = p.format;
  h.adapter = p.adapter;
  h.readyHandle = p.readyHandle;
  std::memcpy(h.textureHandle, p.textureHandle, sizeof(h.textureHandle));
  std::memcpy(h.doneHandle, p.doneHandle, sizeof(h.doneHandle));
  MemoryBarrier();
  if (Atomic(p.headerSequence) != seq)
    return false;
  out = h;
  return true;
}
inline bool SameAdapter(const LUID &a, const LUID &b) {
  return a.HighPart == b.HighPart && a.LowPart == b.LowPart;
}
inline bool ValidHeader(const Header &h) {
  return h.generation && h.width >= 16 && h.height >= 16 &&
         h.width <= VRIPC::kMaxWidth && h.height <= VRIPC::kMaxHeight &&
         h.format == 87 && h.readyHandle;
}
} // namespace GPUFrame
