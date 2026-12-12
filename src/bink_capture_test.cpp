#include "bink_capture.hpp"
#include <cassert>
#include <initializer_list>
int main(){
    BinkCapture::Region region{};
    assert(BinkCapture::Layout(640,360,4096,768,192,204,0x80000005,region));
    assert(region.offset==204u*4096+192u*4&&region.width==640&&region.height==360&&region.stride==4096);
    assert(BinkCapture::Layout(640,360,2560,360,0,0,5,region));
    for(unsigned flags:{0u,3u,4u,0x80000004u,0x40000005u})
        assert(!BinkCapture::Layout(640,360,2560,360,0,0,flags,region));
    assert(!BinkCapture::Layout(640,360,-2560,360,0,0,5,region));
    assert(!BinkCapture::Layout(640,360,2560,360,1,0,5,region));
    assert(!BinkCapture::Layout(640,360,2560,360,0,1,5,region));
    assert(!BinkCapture::Layout(640,360,2560,0xffffffff,0,0,5,region));
    assert(!BinkCapture::Layout(0xffffffff,360,2560,360,0,0,5,region));
    assert(BinkCapture::UseFrame(true,true,1001,1000,true));
    assert(!BinkCapture::UseFrame(false,true,1001,1000,true));
    assert(!BinkCapture::UseFrame(true,true,1250,1000));
    assert(BinkCapture::UseFrame(true,true,1251,1000));
    assert(!BinkCapture::UseFrame(false,true,1251,1000));
    assert(!BinkCapture::UseFrame(true,false,1251,1000));
    assert(BinkCapture::UseFrame(true,true,100,0xffffff00));
}
