#pragma once
#include "vr_ipc.hpp"

// Mono frames are published to both IPC slots with one frameId, metadata and
// image (menus, Bink, context lists and binocular scope/observer views). Keep
// both wire images for recorders/older hosts, but copy only one in the host.
// Never infer equality from sequence alone: each eye has its own counter.
namespace MonoFrameRead {
inline LONG Duplicate(const VRIPC::EyeFrame& candidate,
                      const VRIPC::EyeMetadata& owned,bool available) {
    if(!available||!owned.frameId||
       (owned.poseValid!=VRIPC::kUiFrame&&owned.poseValid!=VRIPC::kContextFrame&&
        owned.poseValid!=VRIPC::kScopeFrame))return 0;
    auto* counter=const_cast<volatile LONG*>(&candidate.sequence);
    const LONG before=InterlockedCompareExchange(counter,0,0);
    if(!before||(before&1))return 0;
    VRIPC::EyeMetadata metadata{};std::memcpy(&metadata,&candidate.metadata,sizeof(metadata));
    MemoryBarrier();
    return InterlockedCompareExchange(counter,0,0)==before&&
        std::memcmp(&metadata,&owned,sizeof(metadata))==0?before:0;
}
}
