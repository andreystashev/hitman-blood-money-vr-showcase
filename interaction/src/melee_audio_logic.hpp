#pragma once
#include "physical_melee_logic.hpp"
namespace MeleeAudioLogic {
constexpr unsigned Rate=22050,Count=4410;
inline void Generate(PhysicalMeleeLogic::Family family,std::int16_t (&samples)[Count],unsigned variation=0){
    using F=PhysicalMeleeLogic::Family;
    std::uint32_t random=0x97157u+variation*747796405u;float low=0,previous=0;
    const float tuning=.94f+float(variation%7)*.02f;
    for(unsigned i=0;i<Count;++i){
        random=random*1664525u+1013904223u;
        const float noise=static_cast<float>((random>>8)&65535u)/32767.5f-1;
        low+=.16f*(noise-low);const float high=noise-previous;previous=noise;
        const float t=static_cast<float>(i)/Rate;
        const float attack=std::min(1.f,t/.0015f),release=std::min(1.f,(Count-1-i)/220.f);
        const float pitch=(family==F::Hammer?115.f:family==F::Bat?84.f:family==F::Heavy?66.f:130.f)*tuning;
        // Give every confirmed hit a body thump and a brief contact layer.
        // Quiet filtered noise alone was easily masked by speech and music.
        const float body=(std::sin(6.2831853f*(pitch*t-100*t*t))+
            .28f*std::sin(6.2831853f*(pitch*1.83f*t)))*std::exp(-32*t);
        const float flesh=.48f*low*std::exp(-25*t);
        const float transient=family==F::Blade?.27f*high*std::exp(-75*t)+flesh+.32f*body:
            .30f*noise*std::exp(-80*t)+.58f*body+flesh*.45f;
        const float value=family==F::None?0:transient*attack*release;
        samples[i]=static_cast<std::int16_t>(std::clamp(value,-.9f,.9f)*32767);
    }
}
}
