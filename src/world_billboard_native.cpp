#include "game_address.hpp"
#include "game_signature.hpp"
#include "world_billboard_native.hpp"
#include "world_billboard.hpp"
#include <windows.h>
#include <atomic>
#include "MinHook.h"
namespace WorldBillboardNative {
namespace {
static_assert(sizeof(void*)==4,"Native billboard transforms are x86.");
using Prepare=void (__thiscall*)(void*,void*,void*);
Prepare original=nullptr;
ReadView viewReader=nullptr;
std::atomic<Draw> drawScene{nullptr};
std::atomic<bool> drawReady{false};
std::uintptr_t executable=0;
std::atomic<std::uint64_t> recognized{0},corrected{0},viewRejected{0},failed{0},seen{0};
template<class T> bool Read(std::uintptr_t at,T& value) {
    SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);
}
void __fastcall Hook(void* geometry,void*,void* context,void* instance) {
    original(geometry,context,instance);
    if(const auto draw=drawScene.load(std::memory_order_relaxed))draw(geometry,context);
    if(!viewReader)return;
    ++seen;
    if(!WorldBillboard::Candidate(executable,reinterpret_cast<std::uintptr_t>(instance),
        [](std::uintptr_t at,auto& value){return Read(at,value);}))return;
    ++recognized;
    const auto at=reinterpret_cast<std::uintptr_t>(context);
    float inverse[12]{},eye[3]{},model[12]{};
    if(!Read(at+0x5c,inverse)||!viewReader||!viewReader(inverse,eye)){++viewRejected;return;}
    if(!Read(at+0x2c,model)||!WorldBillboard::Upright(eye,model)){++failed;return;}
    // This per-draw context is consumed by the material binder immediately
    // after Prepare. Never write the persistent geometry or any camera.
    std::memcpy(reinterpret_cast<void*>(at+0x2c),model,9*sizeof(float));++corrected;
}
}
bool Install(ReadView read) {
    if(original)return false;
    executable=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    auto* target=reinterpret_cast<unsigned char*>(GameAddress::At(executable,0x77ab0));
    const unsigned char signature[]{0x8b,0x44,0x24,0x08,0x83,0xec,0x30,0x53,0x55,0x8b,0xe9};
    if(!GameSignature::MatchPointer(target,signature,sizeof(signature)))return false;
    if(MH_CreateHook(target,reinterpret_cast<void*>(&Hook),reinterpret_cast<void**>(&original))!=MH_OK)return false;
    viewReader=read;
    if(MH_EnableHook(target)==MH_OK){drawReady=true;return true;}
    MH_RemoveHook(target);original=nullptr;viewReader=nullptr;return false;
}
bool SetDraw(Draw draw){
    if(!draw||!drawReady.load())return false;
    Draw empty=nullptr;
    return drawScene.compare_exchange_strong(empty,draw)||empty==draw;
}
Stats Snapshot(){return {recognized.load(),corrected.load(),viewRejected.load(),failed.load(),seen.load()};}
}
