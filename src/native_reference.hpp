#pragma once
#include <cstdint>
// Verified locator stride and bounds check in PC REFBuf::GetRef (462C10).
inline bool CompressedReferenceInPool(std::uint32_t ref,std::uint32_t capacity){
    return !(ref&0x40000000u)||((ref&0x3FFFFFFFu)/0x70u<capacity);
}
