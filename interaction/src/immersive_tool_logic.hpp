#pragma once
#include <cmath>
#include <cstdint>
namespace ImmersiveToolLogic {
struct Trigger {
    std::uintptr_t player=0;std::uint64_t scene=0;unsigned ref=0;
    bool armed=false,down=false;
    bool Update(bool allowed,std::uintptr_t owner,std::uint64_t generation,unsigned item,float value){
        if(!allowed||!owner||!item||!std::isfinite(value)||value<0||value>1.05f){*this={};return false;}
        if(player!=owner||scene!=generation||ref!=item){*this={};player=owner;scene=generation;ref=item;}
        if(value<=.45f){armed=true;down=false;}
        else if(armed&&value>=(down?.45f:.65f))down=true;
        return down;
    }
};
inline bool WireReady(bool ownerGrip,bool supportGrip,bool support,bool ownerValid,bool supportValid,float separation){
    return ownerGrip&&supportGrip&&support&&ownerValid&&supportValid&&std::isfinite(separation)&&separation>=.08f&&separation<=1.5f;
}
struct WireVisual {
    std::uintptr_t player=0,scene=0,object=0;unsigned ref=0;
    template<class Send> void Tick(std::uintptr_t who,std::uintptr_t level,unsigned item,std::uintptr_t instance,bool ready,bool safe,Send send){
        if(player!=who||scene!=level){*this={};player=who;scene=level;}
        if(!safe)return;
        if(ref&&(!ready||ref!=item||object!=instance)){
            if(!send(ref,object,false))return;
            ref=0;object=0;
        }
        if(ready&&item&&instance&&!ref&&send(item,instance,true)){ref=item;object=instance;}
    }
};
}
