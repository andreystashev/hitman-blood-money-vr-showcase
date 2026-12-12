#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <limits>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace FrameCopy {
inline bool ValidLayout(std::uint32_t width,std::uint32_t height,std::size_t stride) {
    if(!width||!height)return false;
    const std::size_t row=std::size_t(width)*4;
    if(row/4!=width)return false; // multiplication overflow on a 32-bit producer
    return stride>=row&&stride<=std::numeric_limits<std::size_t>::max()/height;
}
// Large IPC images immediately leave the producer's cache. Stream complete
// cache lines so alpha normalization does not pollute the game's working set.
// Keep first/last partial lines cached: the first can share an IPC metadata
// cache line, which must never mix cached and non-temporal pixel stores.
inline bool OpaqueStreaming(std::uint8_t* dest,const std::uint8_t* source,
                            std::uint32_t width,std::uint32_t height,std::size_t stride) {
#if defined(__SSE2__)
    const auto row=std::size_t(width)*4,bytes=row*height;
    const auto dst=reinterpret_cast<std::uintptr_t>(dest),src=reinterpret_cast<std::uintptr_t>(source);
    const auto sourceBytes=stride*(height-1)+row;
    const bool separate=dst<src?src-dst>=bytes:dst-src>=sourceBytes;
    if(bytes<2u*1024u*1024u||(dst&15)||width<16||!separate)return false;
    const auto alpha=_mm_set1_epi32(static_cast<int>(0xff000000u));
    for(std::uint32_t y=0;y<height;++y){
        auto* out=dest+std::size_t(y)*row;const auto* in=source+std::size_t(y)*stride;
        std::uint32_t x=0;
        const auto pixel=[&](std::uint32_t at){std::uint32_t value;std::memcpy(&value,in+std::size_t(at)*4,4);
            value|=0xff000000u;std::memcpy(out+std::size_t(at)*4,&value,4);};
        // Row starts may be unaligned even when the allocation itself is aligned.
        while(x<width&&(reinterpret_cast<std::uintptr_t>(out+std::size_t(x)*4)&63)){pixel(x);++x;}
        for(;width-x>=16;x+=16){
            const auto* input=in+std::size_t(x)*4;auto* output=out+std::size_t(x)*4;
            const auto a=_mm_or_si128(_mm_loadu_si128(reinterpret_cast<const __m128i*>(input)),alpha);
            const auto b=_mm_or_si128(_mm_loadu_si128(reinterpret_cast<const __m128i*>(input+16)),alpha);
            const auto c=_mm_or_si128(_mm_loadu_si128(reinterpret_cast<const __m128i*>(input+32)),alpha);
            const auto d=_mm_or_si128(_mm_loadu_si128(reinterpret_cast<const __m128i*>(input+48)),alpha);
            _mm_stream_si128(reinterpret_cast<__m128i*>(output),a);_mm_stream_si128(reinterpret_cast<__m128i*>(output+16),b);
            _mm_stream_si128(reinterpret_cast<__m128i*>(output+32),c);_mm_stream_si128(reinterpret_cast<__m128i*>(output+48),d);
        }
        for(;x<width;++x)pixel(x);
    }
    // Every streamed pixel must be visible before the caller publishes the
    // even seqlock sequence to a reader in another process.
    _mm_sfence();return true;
#else
    (void)dest;(void)source;(void)width;(void)height;(void)stride;return false;
#endif
}
// Source is borrowed and never mutated. Destination is tightly packed BGRA8.
// Normalize undefined X8/transparent A8 alpha while publishing, rather than
// materializing an extra full image in the capture module.
inline bool BGRA(std::uint8_t* dest,const std::uint8_t* source,
                 std::uint32_t width,std::uint32_t height,std::size_t stride,bool forceOpaque) {
    if(!dest||!source||!ValidLayout(width,height,stride))return false;
    const std::size_t row=std::size_t(width)*4;
    if(!forceOpaque&&stride==row){std::memcpy(dest,source,row*height);return true;}
    if(forceOpaque&&OpaqueStreaming(dest,source,width,height,stride))return true;
    for(std::uint32_t y=0;y<height;++y){
        auto* out=dest+std::size_t(y)*row;
        const auto* in=source+std::size_t(y)*stride;
        if(!forceOpaque){std::memcpy(out,in,row);continue;}
        for(std::uint32_t x=0;x<width;++x){
            const auto offset=std::size_t(x)*4;
            std::uint32_t pixel;std::memcpy(&pixel,in+offset,4);
            pixel|=0xff000000u;std::memcpy(out+offset,&pixel,4);
        }
    }
    return true;
}
}
