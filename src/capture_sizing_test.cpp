#include "capture_sizing.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
#include <initializer_list>

namespace {
void Check(std::uint32_t width,std::uint32_t height,std::uint32_t expectedWidth,std::uint32_t expectedHeight){
    const auto fitted=CaptureSizing::Fit(width,height);
    assert(fitted.width==expectedWidth&&fitted.height==expectedHeight);
    assert(fitted.width<=width&&fitted.height<=height);
    assert(fitted.width<=VRIPC::kMaxWidth&&fitted.height<=VRIPC::kMaxHeight);
    // Fitting an already fitted source cannot allocate or enlarge it again.
    const auto again=CaptureSizing::Fit(fitted.width,fitted.height);
    assert(again.width==fitted.width&&again.height==fitted.height);
}
}
int main(){
    Check(640,480,640,480);Check(1280,1024,1280,1024);
    Check(2560,1920,2560,1920); // 4:3
    Check(2560,1600,2560,1600); // 16:10
    Check(1920,1080,1920,1080);Check(2560,1440,2560,1440);
    Check(3840,2160,3840,2160);Check(7680,4320,4096,2304);
    Check(3440,1440,3440,1440);Check(5120,1440,4096,1152);
    Check(1080,1920,1080,1920);Check(2160,3840,2160,3840);
    Check(8192,8192,4096,4096);
    Check(16384,8640,4096,2160);Check(8640,16384,2160,4096);
    Check(16384,32,4096,8);Check(32,16384,8,4096);
    Check(17,19,17,19);Check(8193,8193,4096,4096);Check(8191,8191,4096,4096);
    Check(1,1,1,1);
    const auto maximum=std::numeric_limits<std::uint32_t>::max();
    Check(maximum,maximum,4096,4096);
    Check(maximum,1,4096,1);Check(1,maximum,1,4096);
    Check(maximum,maximum-1,4096,4095);
    Check(maximum-1,maximum,4095,4096);
    for(const auto size:{CaptureSizing::Fit(0,0),CaptureSizing::Fit(0,1080),CaptureSizing::Fit(1920,0)})
        assert(!size.width&&!size.height);
    // Exercise ratios across both limiting edges without allocating images.
    for(const auto width:{1u,17u,640u,1920u,3440u,7680u,8192u,8193u,16384u,maximum})
        for(const auto height:{1u,19u,480u,1080u,2160u,7680u,8192u,8193u,16384u,maximum}){
            const auto size=CaptureSizing::Fit(width,height);
            assert(size.width&&size.height&&size.width<=width&&size.height<=height);
            assert(size.width<=VRIPC::kMaxWidth&&size.height<=VRIPC::kMaxHeight);
            const auto horizontal=std::uint64_t(size.width)*height;
            const auto vertical=std::uint64_t(size.height)*width;
            const auto difference=horizontal>vertical?horizontal-vertical:vertical-horizontal;
            assert(difference<=width||difference<=height); // At most one output pixel of rounding.
        }
    std::puts("Capture sizing PASS: native, 4:3, 16:10, 16:9, ultrawide, portrait, 4K/8K, odd and uint32 boundaries; no upscaling.");
}
