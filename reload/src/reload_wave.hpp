#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
namespace ReloadWave {
struct Clip { unsigned rate=0,channels=0;std::vector<std::uint8_t> samples; };
inline unsigned U16(const std::uint8_t* p){return p[0]|unsigned(p[1])<<8;}
inline unsigned U32(const std::uint8_t* p){return U16(p)|U16(p+2)<<16;}
// Accept bounded PCM assets only; unsupported or damaged files keep the fallback.
inline bool Decode(const std::uint8_t* p,std::size_t size,Clip& output){
    output={};
    if(size<12||std::memcmp(p,"RIFF",4)||std::memcmp(p+8,"WAVE",4))return false;
    const auto length=U32(p+4);if(length<4||length>size-8)return false;
    const std::size_t end=std::size_t(length)+8;
    Clip next;bool format=false,data=false;
    for(std::size_t at=12;at<end;){
        if(end-at<8)return false;
        const auto bytes=U32(p+at+4);const auto* chunk=p+at+8;
        if(bytes>end-at-8)return false;
        if(!std::memcmp(p+at,"fmt ",4)){
            if(format||bytes<16||U16(chunk)!=1||U16(chunk+14)!=16)return false;
            next.channels=U16(chunk+2);next.rate=U32(chunk+4);
            if((next.channels!=1&&next.channels!=2)||next.rate<8000||next.rate>96000||
               U16(chunk+12)!=next.channels*2||U32(chunk+8)!=next.rate*next.channels*2)return false;
            format=true;
        }else if(!std::memcmp(p+at,"data",4)){
            if(data||!bytes||bytes>2*1024*1024)return false;
            next.samples.assign(chunk,chunk+bytes);data=true;
        }
        const std::size_t advance=8+std::size_t(bytes)+(bytes&1);
        if(advance>end-at)return false;
        at+=advance;
    }
    if(!format||!data||next.samples.size()%(next.channels*2)||
       next.samples.size()>next.rate*next.channels*2*5)return false;
    output=std::move(next);return true;
}
}
