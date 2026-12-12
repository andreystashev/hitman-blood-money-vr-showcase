#include "post_filter_temporal.cpp"
#include <array>
#include <cassert>
#include <cstdio>

namespace {
bool scene=false;
alignas(4) const float nativeZero=0;
PostFilterTemporal::View view=PostFilterTemporal::View::World;
struct Frame {
    bool frozen=true,stereo=true,debug=false,rootUsed=true,projectionUsed=true,anchorFailed=false;
    struct Pose {bool valid=true;std::uint32_t tick=0;} pose;
} frame;
bool StereoScene(){return scene&&PostFilterTemporal::StereoScene(view,frame,GetTickCount());}
template<class T> void Put(void* object,std::size_t offset,T value){std::memcpy(static_cast<unsigned char*>(object)+offset,&value,sizeof(value));}
template<class T> T Get(void* object,std::size_t offset){T value{};std::memcpy(&value,static_cast<unsigned char*>(object)+offset,sizeof(value));return value;}
// The actual x86 entry and reset branch are copied unchanged. Only the GPU
// work after the native decision is replaced by observable counters, followed
// by the real thiscall epilogue (pop ESI; add ESP,24; ret). Thus the regression
// executes the game's fld/fucompp/reset branch and MinHook's x86 trampoline.
void Fixture(unsigned char* entry,bool port){
    std::memcpy(entry,port?PostFilterTemporal::PortEntry:PostFilterTemporal::LegacyEntry,sizeof(PostFilterTemporal::LegacyEntry));
    constexpr unsigned char blend[]{
        0xFF,0x86,0xC4,1,0,0, // ++blendCount
        0x8B,0x86,0xC0,1,0,0,0x89,0x86,0xC8,1,0,0, // historyEye=currentEye
        0x5E,0x83,0xC4,0x24,0xC3};
    constexpr unsigned char fresh[]{
        0xFF,0x86,0xCC,1,0,0, // ++historyRefreshCount
        0x8B,0x86,0xC0,1,0,0,0x89,0x86,0xC8,1,0,0,
        0x5E,0x83,0xC4,0x24,0xC3};
    std::memcpy(entry+sizeof(PostFilterTemporal::LegacyEntry),blend,sizeof(blend));
    std::memcpy(entry+0x1A8,PostFilterTemporal::ResetBranch,sizeof(PostFilterTemporal::ResetBranch));
    std::memcpy(entry+0x1A8+sizeof(PostFilterTemporal::ResetBranch),fresh,sizeof(fresh));
}
}
int main(){
    using namespace PostFilterTemporal;
    for(const auto mode:{View::World,View::ContextList,View::NativeList}){
        Frame valid;valid.pose.tick=1000;
        assert(PostFilterTemporal::StereoScene(mode,valid,1250));
        assert(!PostFilterTemporal::StereoScene(mode,valid,1251));
        const auto reject=[&](auto change){auto invalid=valid;change(invalid);assert(!PostFilterTemporal::StereoScene(mode,invalid,1000));};
        reject([](auto& f){f.frozen=false;});reject([](auto& f){f.stereo=false;});
        reject([](auto& f){f.debug=true;});reject([](auto& f){f.rootUsed=false;});
        reject([](auto& f){f.projectionUsed=false;});reject([](auto& f){f.anchorFailed=true;});
        reject([](auto& f){f.pose.valid=false;});
        valid.pose.tick=0xfffffff0u;assert(PostFilterTemporal::StereoScene(mode,valid,0x10u));
    }
    frame.pose.tick=GetTickCount();
    // The test must not depend on a fixed free address range: the CRT heap
    // and thread stack vary between isolated and full-suite execution.
    auto* image=static_cast<unsigned char*>(VirtualAlloc(nullptr,0xD0000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    assert(image);const auto base=reinterpret_cast<std::uintptr_t>(image);
    for(const auto kind:{GameProfile::Kind::Legacy,GameProfile::Kind::SteamPacked,GameProfile::Kind::Retail10,GameProfile::Kind::Eidos12}){
        GameAddress::Select(kind,base);const auto at=GameAddress::At(base,HistoryRva);
        assert(at==base+(kind==GameProfile::Kind::Legacy?0xABFC0:kind==GameProfile::Kind::SteamPacked?0xAB500:kind==GameProfile::Kind::Retail10?0xAB5C0:0xABFF0));
        const bool port=kind==GameProfile::Kind::SteamPacked||kind==GameProfile::Kind::Retail10;
        auto* entry=reinterpret_cast<unsigned char*>(at);Fixture(entry,port);
        assert(Signature(base));
        entry[14]^=1;assert(!Signature(base));entry[14]^=1; // Coefficient member mismatch.
        entry[0x1AA]^=1;assert(!Signature(base));entry[0x1AA]^=1; // Reset member mismatch.
        const auto saved=entry[0];entry[0]=0x90;assert(!Install(base,StereoScene));entry[0]=saved;
        assert(!Install(0,StereoScene)&&!Install(base,nullptr));
        assert(MH_Initialize()==MH_OK);assert(Install(base,StereoScene));
        // Signature checks and MinHook consume the exact native bytes first.
        // Relocate only the trampoline's initial absolute FLD zero operand,
        // as a PE loader would relocate a constant reference. Native decision
        // instructions, offsets, branches and thiscall epilogue stay intact.
        auto* trampoline=reinterpret_cast<unsigned char*>(original);
        assert(trampoline[0]==0xD9&&trampoline[1]==0x05);
        assert(Get<std::uint32_t>(trampoline,2)==(port?0x751974u:0x752974u));
        DWORD oldProtection=0;
        assert(VirtualProtect(trampoline,6,PAGE_EXECUTE_READWRITE,&oldProtection));
        Put(trampoline,2,static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&nativeZero)));
        assert(FlushInstructionCache(GetCurrentProcess(),trampoline,6));
        DWORD ignored=0;assert(VirtualProtect(trampoline,6,oldProtection,&ignored));
        auto call=reinterpret_cast<History>(at);
        alignas(4) std::array<unsigned char,0x1D0> object{};Put(object.data(),CoefficientOffset,.35f);
        scene=false;call(object.data()); // Ordinary mono/menu path blends as before.
        assert(Get<unsigned>(object.data(),0x1C4)==1&&Get<unsigned>(object.data(),ResetOffset)==0);
        const auto nativeAfter=object;
        scene=true;unsigned refresh=0;
        // Enter both in-world menus and return to gameplay. The regression
        // executes the real blend/reset branch for alternating eye images.
        for(const auto mode:{View::World,View::ContextList,View::NativeList,View::World})
        for(unsigned eye=0;eye<4;++eye){
            view=mode;frame.pose.tick=GetTickCount();
            Put(object.data(),0x1C0,eye%2);call(object.data());++refresh;
            assert(Get<unsigned>(object.data(),0x1C4)==1); // No previous-eye blend.
            assert(Get<unsigned>(object.data(),0x1C8)==eye%2); // Native history still refreshed.
            assert(Get<unsigned>(object.data(),ResetOffset)==0); // Scope restored native state.
            assert(Get<float>(object.data(),CoefficientOffset)==.35f); // Effect configuration untouched.
        }
        assert(Get<unsigned>(object.data(),0x1CC)==refresh);
        for(const auto mode:{View::Flat,View::Scope,View::Observation}){
            view=mode;frame.pose.tick=GetTickCount();
            const auto blends=Get<unsigned>(object.data(),0x1C4);call(object.data());
            assert(Get<unsigned>(object.data(),0x1C4)==blends+1); // Genuine mono paths remain native.
        }
        view=View::World;frame.pose.tick=GetTickCount();
        Put(object.data(),0x1C4,1u);
        scene=false;call(object.data());assert(Get<unsigned>(object.data(),0x1C4)==2); // VR-off restores native blend.
        Put(object.data(),ResetOffset,1u);scene=true;call(object.data());assert(Get<unsigned>(object.data(),ResetOffset)==1); // Existing native reset preserved.
        Put(object.data(),CoefficientOffset,0.f);Put(object.data(),ResetOffset,0u);
        const auto suppressedBefore=Snapshot().suppressed;call(object.data());assert(Snapshot().suppressed==suppressedBefore);
        assert(Get<unsigned>(object.data(),ResetOffset)==1); // Native zero-effect early return untouched.
        Put(object.data(),CoefficientOffset,.35f);Put(object.data(),ResetOffset,7u); // Unknown field state: refuse writes.
        const auto rejectedBefore=Snapshot().rejected;call(object.data());assert(Snapshot().rejected==rejectedBefore+1);
        auto readOnly=static_cast<unsigned char*>(VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));assert(readOnly);
        std::memcpy(readOnly,nativeAfter.data(),nativeAfter.size());DWORD protection=0;
        assert(VirtualProtect(readOnly,4096,PAGE_READONLY,&protection));
        const auto failuresBefore=Snapshot().failures;{ResetScope denied(readOnly);assert(!denied.at);}
        assert(Snapshot().failures==failuresBefore+1);VirtualFree(readOnly,0,MEM_RELEASE);
        auto stats=Snapshot();assert(stats.installed&&stats.suppressed==stats.restored);
        assert(MH_DisableHook(MH_ALL_HOOKS)==MH_OK&&MH_Uninitialize()==MH_OK);
        original=nullptr;active=nullptr;installed=false;
    }
    GameAddress::Select(GameProfile::Kind::Unknown,base);assert(!Install(base,StereoScene));
    GameAddress::Select(GameProfile::Kind::Legacy,base);assert(!Signature(base+0x600000));
    VirtualFree(image,0,MEM_RELEASE);
    std::puts("Post Filter temporal history: gameplay/context/item menu transitions, native flat/scope/observation paths, invalid frame rejection, four exact x86 layouts and restored state PASS");
}
