#pragma once
#include <cstdint>
namespace WorldBillboardNative {
using ReadView=bool (*)(const float inverse[12],float eye[3]);
constexpr std::uint32_t DrawVersion=1;
using Draw=void (__cdecl*)(void* entry,void* context);
using RegisterDraw=int (__cdecl*)(std::uint32_t,Draw);
struct Stats {std::uint64_t recognized,corrected,viewRejected,failed,seen;};
bool Install(ReadView);
bool SetDraw(Draw);
Stats Snapshot();
}
