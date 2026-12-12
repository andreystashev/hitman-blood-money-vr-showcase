#pragma once
#include <cstdint>
namespace NativeReloadAction {
// Verified ZLnkActionType: ReloadItem_0/1 = 12/13, ChamberItem_0/1 = 14/15.
// GetItem_0/1 = 7/8 must keep their authored action/view ownership.
inline bool Is(std::uint32_t id){return id>=12&&id<=15;}
template<class Reader> bool Owns(std::uintptr_t player,Reader read){
    std::uintptr_t manager=0,action=0;std::uint32_t id=0;
    return player&&read(player+0x17C,manager)&&manager&&read(manager+4,action)&&action&&read(action+4,id)&&Is(id);
}
template<class Reader> bool SharedView(bool anchored,bool list,bool forced,int mode,std::uintptr_t player,Reader read){
    return anchored&&!list&&!forced&&mode==2&&Owns(player,read);
}
}
