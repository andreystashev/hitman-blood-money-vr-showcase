#pragma once
#include <cstdint>
namespace NativeMapInput {
// Route the action-menu request through the same native keyboard lifecycle
// as M. Opening CIngameMap's XML window directly bypasses that lifecycle.
struct Pulse {
    bool down=false;std::uint32_t since=0;
    template<class Emit> void Tick(bool request,bool allowed,std::uint32_t now,Emit emit){
        if(down&&(!allowed||now-since>=70)){if(emit(false))down=false;}
        if(request&&allowed&&!down&&emit(true)){down=true;since=now;}
    }
};
}
