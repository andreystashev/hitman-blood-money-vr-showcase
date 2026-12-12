#include "native_action_events.hpp"
#include <map>
#include <cassert>
#include <cstdio>
#include <cstring>
struct Memory {
    std::map<std::uintptr_t,unsigned char> bytes;
    template<class T> void Put(std::uintptr_t at,const T& v){const auto* p=reinterpret_cast<const unsigned char*>(&v);for(unsigned i=0;i<sizeof(v);++i)bytes[at+i]=p[i];}
    template<class T> bool Read(std::uintptr_t at,T& v){auto* p=reinterpret_cast<unsigned char*>(&v);for(unsigned i=0;i<sizeof(v);++i){const auto it=bytes.find(at+i);if(it==bytes.end())return false;p[i]=it->second;}return true;}
};
int main(){
    Memory m;constexpr std::uintptr_t exe=0x400000,owner=0x1000,list=0x2000,system=0x3000,pool=0x4000,objects=0x5000,serials=0x6000,storage=0x7000,block=0x8000;
    m.Put(owner+8,unsigned(list));m.Put(exe+0x4BA0B8,unsigned(system));m.Put(system+4,unsigned(pool));
    m.Put(pool+8,4u);m.Put(pool+4,4u);m.Put(pool+12,unsigned(objects));m.Put(pool+16,unsigned(serials));
    m.Put(objects,0xA000u);m.Put(objects+4,0xB000u);m.Put(serials,std::uint16_t(0));m.Put(serials+2,std::uint16_t(0));
    auto read=[&](auto at,auto& v){return m.Read(at,v);};unsigned count=0;std::uintptr_t found=0;
    auto visit=[&](auto object){++count;found=object;};
    m.Put(list+2,std::uint8_t(2));const std::uint8_t one[3]{1,0,0};m.Put(list+3,one);
    assert(NativeActionEvents::Each(exe,owner,read,visit)&&count==1&&found==0xA000);
    m.Put(serials,std::uint16_t(1));count=0;
    assert(NativeActionEvents::Each(exe,owner,read,visit)&&!count); // stale serial
    m.Put(serials,std::uint16_t(0));m.Put(list+2,std::uint8_t(3));m.Put(list+3,std::uint16_t(0));
    m.Put(exe+0x572974,unsigned(storage));m.Put(storage+0x104,unsigned(block));
    m.Put(block+3,one);m.Put(block+6,std::uint16_t(0x100));
    const std::uint8_t two[3]{2,0,0};m.Put(block+8,two);m.Put(block+11,std::uint16_t(0xFF00));
    count=0;assert(NativeActionEvents::Each(exe,owner,read,visit)&&count==2&&found==0xB000);
    m.Put(block+11,std::uint16_t(0));count=0;
    assert(!NativeActionEvents::Each(exe,owner,read,visit)&&count==2); // bounded cycle
    m.Put(list+2,std::uint8_t(1));count=0;
    assert(NativeActionEvents::Each(exe,owner,read,visit)&&!count);
    m.Put(list+2,std::uint8_t(4));assert(!NativeActionEvents::Each(exe,owner,read,visit));
    std::puts("Native action events: single/list traversal, exact serials, multiple actions, stale handles, cycles and empty lists PASS");
}
