#pragma once
#include <cstdint>
#include <cstddef>
// Nearby traversal owners discovered by the existing budgeted scene scan.
// Desktop near-action lists deliberately omit automatically blocked traversal.
namespace TraversalWorld {
inline bool Type(unsigned t){return t==13||t==14||t==19||t==32;}
struct Cache {
    std::uintptr_t scene=0;std::uint64_t generation=0;std::uint32_t refs[128]{};std::size_t count=0,next=0;
    void Begin(std::uintptr_t s,std::uint64_t g){if(scene!=s||generation!=g){scene=s;generation=g;count=next=0;}}
    void Observe(std::uint32_t ref){if(!ref)return;for(std::size_t i=0;i<count;++i)if(refs[i]==ref)return;
        if(count<128)refs[count++]=ref;else {refs[next]=ref;next=(next+1)%128;}}
};
inline Cache cache;
}
