#pragma once
#include "../../reload/src/reload_wave.hpp"
#include <cmath>
#include <algorithm>

namespace StunAudioLogic {
using Clip=ReloadWave::Clip;
inline bool Decode(const std::uint8_t* bytes,std::size_t size,Clip& clip){
    clip={};Clip candidate;
    // The dedicated original crackle is mono PCM16, ~383 ms. A malformed,
    // stereo, long or compressed replacement must not seize native playback.
    if(!bytes||size>256*1024||!ReloadWave::Decode(bytes,size,candidate)||candidate.channels!=1||
       candidate.samples.size()>candidate.rate*2)return false;
    clip=std::move(candidate);return true;
}
inline float Gain(float volume,float distance){
    return std::clamp(volume/(1+.4f*std::max(0.f,distance-.5f)),.0001f,1.f);
}
}
