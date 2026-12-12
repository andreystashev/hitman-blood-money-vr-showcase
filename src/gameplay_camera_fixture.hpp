#pragma once
#include <cstdint>
#include <cstring>
// Synthetic memory for native adapter tests. No live game process access.
struct GameplayCameraFixture {
    unsigned char controller[0x100]{},camera[8]{},strategy[0x24]{};
    template<class T> static void Put(void* memory,unsigned offset,T value){std::memcpy(static_cast<unsigned char*>(memory)+offset,&value,sizeof(value));}
    void Init(void* exe,void* data,void* player,void* geometry=nullptr) {
        const auto ptr=[](void* p){return reinterpret_cast<std::uintptr_t>(p);};
        if(!geometry)geometry=camera;
        Put(player,0xB50,ptr(controller));Put(data,0x6978,ptr(geometry));
        Put(controller,0,ptr(exe)+0x38D99C);Put(controller,0x24,ptr(geometry));
        Put(controller,0x98,ptr(strategy));Put(controller,0x9C,ptr(strategy));
        Put(controller,0xA0,ptr(strategy));Put(controller,0xA4,ptr(strategy));Mode(2);
        Put(controller,0x21,static_cast<unsigned char>(5));Put(controller,0xC4,static_cast<unsigned char>(1));
    }
    void Mode(int mode){Put(controller,0xD0,mode);}
};
