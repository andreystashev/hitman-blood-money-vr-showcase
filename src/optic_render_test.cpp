#include "optic_render.hpp"
#include <cassert>
#include <map>
#include <type_traits>
#include <cstdio>

int main(){
    constexpr std::uintptr_t exe=0x400000,data=0x1000,player=0x10000,control=0x20000,
        main=0x30000,scope=0x40000,lens=0x50000,root=0x60000;
    std::map<std::uintptr_t,std::uint64_t> memory{
        {exe+0x42083C,data},{data+0xA40,player},{player+0xB50,control},{control,exe+0x38D99C},
        {control+0x21,5},{control+0xC4,1},{control+0xD0,3},{data+0x6978,main},{control+0x24,main},
        {control+0x98,scope},{control+0x9C,scope},{scope,exe+0x38EB50},{scope+0x39,1},
        {control+0xC0,lens},{lens+4,root},{lens+0x2C,0}};
    const auto read=[&](std::uintptr_t address,auto& value){
        const auto it=memory.find(address);if(it==memory.end())return false;
        value=static_cast<std::remove_reference_t<decltype(value)>>(it->second);return true;
    };
    assert(OpticRender::MagnifiedView(3)&&OpticRender::MagnifiedView(9));
    for(unsigned mode:{0u,1u,2u,4u,7u})assert(!OpticRender::MagnifiedView(mode));
    auto camera=OpticRender::Resolve(exe,read);
    assert(camera.Matches(lens,root)); // Lens has no main-camera bit26.
    assert(!camera.Matches(main,root)&&!camera.Matches(lens+1,root));
    assert(!camera.Matches(0,root)&&!camera.Matches(lens,root+1));
    assert(camera.Matches(0,root,root+1)); // Direct renderer read of a unique lens root.
    assert(!camera.Matches(0,root,root)); // A root shared with main cannot identify the source alone.
    memory[lens+0x2C]=0x04000000;assert(OpticRender::Resolve(exe,read).Matches(lens,root));
    memory[lens+0x2C]=1;assert(!OpticRender::Resolve(exe,read).geometry); // Orthographic overlay.
    memory[lens+0x2C]=0;
    for(const auto field:{control+0x21,control+0xC4,control+0x98,control+0x24,scope+0x39,lens+4}){
        const auto saved=memory[field];memory[field]=0;assert(!OpticRender::Resolve(exe,read).geometry);memory[field]=saved;
    }
    for(int mode:{1,2,4,7,9}){memory[control+0xD0]=mode;assert(!OpticRender::Resolve(exe,read).geometry);}
    memory[control+0xD0]=3;memory[control+0xC0]=main;assert(!OpticRender::Resolve(exe,read).geometry);
    memory[control+0xC0]=lens;memory.erase(data+0xA40);assert(!OpticRender::Resolve(exe,read).geometry);
    std::puts("Native textured scope camera: verified owner, strategy, lens/root identity and orthographic/loading gates PASS");
}
