#include "reload_wave.hpp"
#include <cassert>
#include <fstream>
#include <iterator>
int main(int argc,char** argv){
    std::vector<std::uint8_t> wav={'R','I','F','F',40,0,0,0,'W','A','V','E',
        'f','m','t',' ',16,0,0,0,1,0,1,0,0x22,0x56,0,0,0x44,0xac,0,0,2,0,16,0,
        'd','a','t','a',4,0,0,0,0,0,1,0};
    ReloadWave::Clip clip;assert(ReloadWave::Decode(wav.data(),wav.size(),clip));
    assert(clip.rate==22050&&clip.channels==1&&clip.samples.size()==4);
    // Every truncated file must fail, including a partial chunk header/payload.
    for(unsigned size=0;size<wav.size();++size)assert(!ReloadWave::Decode(wav.data(),size,clip));
    auto bad=wav;bad[20]=3;assert(!ReloadWave::Decode(bad.data(),bad.size(),clip)); // Float PCM.
    bad=wav;bad[40]=255;assert(!ReloadWave::Decode(bad.data(),bad.size(),clip));
    bad=wav;bad[32]=4;assert(!ReloadWave::Decode(bad.data(),bad.size(),clip));
    bad=wav;bad[22]=2;bad[32]=4;bad[28]=0x88;bad[29]=0x58;bad[30]=1;
    assert(ReloadWave::Decode(bad.data(),bad.size(),clip)&&clip.channels==2);
    // Unknown odd-sized chunks are skipped with their RIFF padding.
    bad=wav;bad.insert(bad.begin()+12,{'J','U','N','K',1,0,0,0,42,0});bad[4]=50;
    assert(ReloadWave::Decode(bad.data(),bad.size(),clip));
    bad.pop_back();assert(!ReloadWave::Decode(bad.data(),bad.size(),clip)&&clip.samples.empty());
    for(int i=1;i<argc;++i){
        std::ifstream file(argv[i],std::ios::binary);assert(file);
        const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)),{});
        assert(ReloadWave::Decode(bytes.data(),bytes.size(),clip));
    }
}
