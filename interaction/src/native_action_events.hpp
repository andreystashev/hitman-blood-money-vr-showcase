#pragma once
#include "../../src/game_address.hpp"
#include <cstdint>
#include <cstddef>

// Read-only equivalent of Glacier's packed ZEntity event iterator (4C52D0,
// 4E8E30, 4614E0). GetAction(type) returns only the first matching event,
// including hidden events; opening and closing a lid can share that type.
namespace NativeActionEvents {
template<class Read, class Visit>
bool Each(std::uintptr_t exe,std::uintptr_t owner,Read read,Visit visit){
    std::uint32_t list=0,system=0,pool=0,capacity=0,stride=0,objects=0,serials=0;
    std::uint8_t tag=0;
    if(!owner||!read(owner+8,list)||!list||!read(list+2,tag))return false;
    if(tag==1)return true;
    if((tag!=2&&tag!=3)||!read(GameAddress::At(exe,0x4BA0B8),system)||!system||!read(system+4,pool)||!pool||
       !read(pool+8,capacity)||!capacity||capacity>1048576||!read(pool+4,stride)||stride<4||stride>256||
       !read(pool+12,objects)||!objects||!read(pool+16,serials)||!serials)return false;
    auto event=[&](std::uintptr_t at){
        std::uint8_t bytes[3]{};if(!read(at,bytes))return false;
        const std::uint32_t id=bytes[0]|(unsigned(bytes[1])<<8)|(unsigned(bytes[2])<<16);
        if(!id)return true;
        const auto index=(id-1)%capacity,serial=(id-1)/capacity;
        std::uint16_t live=0;std::uint32_t object=0;
        if(!read(serials+index*2,live))return false;
        if(live!=serial)return true; // Deleted/recycled event: never follow it.
        if(!read(objects+std::uintptr_t(index)*stride,object))return false;
        if(object)visit(std::uintptr_t(object));return true;
    };
    if(tag==2)return event(list+3);
    std::uint32_t storage=0;std::uint16_t index=0,visited[256]{};unsigned count=0;
    if(!read(GameAddress::At(exe,0x572974),storage)||!storage||!read(list+3,index))return false;
    while((index>>8)!=255){
        if(count==256)return false;
        for(unsigned i=0;i<count;++i)if(visited[i]==index)return false;
        visited[count++]=index;
        std::uint32_t block=0;
        if(!read(storage+0x104+(index&255)*4,block)||!block)return false;
        const auto entry=std::uintptr_t(block)+3+(index>>8)*5;
        if(!event(entry)||!read(entry+3,index))return false;
    }
    return true;
}
}
