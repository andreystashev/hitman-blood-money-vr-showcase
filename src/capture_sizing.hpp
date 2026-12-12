#pragma once
#include "vr_ipc.hpp"
#include <cstdint>

// Preserve the actual presented image within the bounded transport dimensions.
// Pixel memory is committed on demand; high-resolution frames do not require
// lowering the game's display mode or allocating the maximum at startup.
// The headset's recommended eye texture size is a separate compositor hint;
// it must not force a game resolution, stretch the source or enlarge the IPC.
namespace CaptureSizing {
struct Size {std::uint32_t width=0,height=0;};
constexpr Size Fit(std::uint32_t width,std::uint32_t height) {
    if(!width||!height)return {};
    if(width<=VRIPC::kMaxWidth&&height<=VRIPC::kMaxHeight)return {width,height};
    // Products fit in uint64_t even for the largest uint32_t input. Integer
    // division rounds the unconstrained edge down; never upscale either edge.
    if(std::uint64_t(width)*VRIPC::kMaxHeight>=std::uint64_t(height)*VRIPC::kMaxWidth){
        const auto fitted=std::uint32_t(std::uint64_t(height)*VRIPC::kMaxWidth/width);
        return {VRIPC::kMaxWidth,fitted?fitted:1};
    }
    const auto fitted=std::uint32_t(std::uint64_t(width)*VRIPC::kMaxHeight/height);
    return {fitted?fitted:1,VRIPC::kMaxHeight};
}
}
