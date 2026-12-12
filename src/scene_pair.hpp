#pragma once
#include "vr_ipc.hpp"
#include <string>

// Host-local policy, shared by Meta and OpenXR. No IPC layout change and no
// dependence on the game's renderer or CPU/GPU pixel transport.
namespace ScenePair {
struct Publication {LONG sequence;unsigned epoch;};
// Explicit scene-pair ids remain exact in JSON telemetry and fit the existing
// 64-bit frame number. Legacy producers use the old increasing-id policy.
inline constexpr std::uint64_t Stamp=1ull<<48;
inline bool Stamped(std::uint64_t id){return (id&Stamp)!=0;}
inline bool Required(bool legacyPolicy,std::uint64_t left,std::uint64_t right){
    return legacyPolicy||Stamped(left)||Stamped(right);
}
inline bool Complete(std::uint64_t left,std::uint64_t right,bool stable=true){
    if(!stable||!left||left>=right)return false;
    if(Stamped(left)||Stamped(right))return Stamped(left)&&Stamped(right)&&!(left&1)&&right==left+1;
    return true;
}
struct Pending {
    std::uint64_t left=0;
    std::uint32_t pair=0,reference=0,tick=0;
    std::uintptr_t camera=0,root=0;
    std::uint64_t Right(std::uint32_t expected,std::uint32_t recenter,std::uint32_t now,bool sameUpdate,
                        std::uintptr_t view,std::uintptr_t geometry)const{
        return left&&pair==expected&&reference==recenter&&now-tick<=(sameUpdate?250u:75u)&&
            camera==view&&root==geometry?left+1:0;
    }
};
inline bool Stable(const VRIPC::SharedFrames& shared,const Publication (&source)[2]){
    // Each eye is seqlock-protected, but a slow read can cross two successive
    // publications and otherwise accept cached L(n) with new R(n+1).
    MemoryBarrier();
    for(unsigned eye=0;eye<2;++eye){
        const auto sequence=InterlockedCompareExchange(const_cast<volatile LONG*>(&shared.eyes[eye].sequence),0,0);
        if(!sequence||(sequence&1)||sequence!=source[eye].sequence||shared.eyes[eye].transportEpoch!=source[eye].epoch)return false;
    }
    return source[0].epoch==source[1].epoch;
}
inline bool Enabled(const std::wstring& ini,const wchar_t* backendKey){
    const auto common=GetPrivateProfileIntW(L"VR",L"CompletedScenePairs",1,ini.c_str());
    // Backend overrides retain existing Meta configurations and permit an
    // independent A/B comparison without changing the other runtime's mode.
    return GetPrivateProfileIntW(L"VR",backendKey,common,ini.c_str())!=0;
}
}
