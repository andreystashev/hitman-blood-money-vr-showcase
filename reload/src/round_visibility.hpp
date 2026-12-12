#pragma once
#include "reload_visual.hpp"
#include <cstdint>
namespace RoundVisibility {
// Game-thread rays only. Fixed budget; render callbacks consume the result.
struct Cache {
    std::uint32_t updated[32]{};std::uint64_t born[32]{};bool known[32]{},visible[32]{};unsigned cursor=0;
    template<class Born,class Query>void Apply(ReloadVisual::VisualState& visual,std::uint32_t now,Born identity,Query query){
        for(unsigned i=0;i<32;++i){const auto id=identity(i);if(born[i]!=id){born[i]=id;known[i]=visible[i]=false;}}
        unsigned budget=4;
        for(unsigned n=0;n<32&&budget;++n){const unsigned i=cursor++%32;auto& box=i<16?visual.looseRounds[i]:visual.looseCasings[i-16];
            if(!box.visible)continue;if(known[i]&&now-updated[i]<50)continue;
            visible[i]=query(box.center);known[i]=true;updated[i]=now;--budget;
        }
        for(unsigned i=0;i<32;++i){auto& box=i<16?visual.looseRounds[i]:visual.looseCasings[i-16];
            box.visible=box.visible&&known[i]&&visible[i];}
    }
};
}
