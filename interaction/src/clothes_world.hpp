#pragma once
#include <cstdint>
#include <cstddef>
// Game-thread observations from the existing incremental scene scan. A pile
// under an actor can be omitted from Hitman's screen-selected near-action list.
namespace ClothesWorld {
struct Cache {
    std::uintptr_t root=0;std::uint64_t generation=0;
    std::uint32_t refs[128]{};std::size_t count=0;
    void Begin(std::uintptr_t r,std::uint64_t g){if(root!=r||generation!=g){root=r;generation=g;count=0;}}
    void Observe(std::uint32_t ref){if(!ref)return;for(std::size_t i=0;i<count;++i)if(refs[i]==ref)return;
        if(count<128)refs[count++]=ref;}
};
inline Cache cache;
}
