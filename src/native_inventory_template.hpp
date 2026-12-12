#pragma once
#include <algorithm>
#include <cstdint>
#include <string_view>

namespace NativeInventoryTemplate {
struct Candidate {
    std::uint32_t ref=0,state=0;
    std::uintptr_t object=0,locator=0;
    unsigned priority=0;
};
struct Candidates {
    static constexpr unsigned Capacity=32;
    Candidate entries[Capacity]{};
    unsigned count=0;
};

// ZItem has the exact template REF even while it has no live render geometry.
// ZItemTemplate+0x64 stores a standard REFTAB of [ITEMSTATE, geometry REF].
template<class Resolve,class Reader> Candidates Read(std::uintptr_t object,Resolve resolve,Reader read){
    std::uint32_t ref=0,table=0;
    if(!object||!read(object+0x50,&ref,sizeof(ref))||!ref||(ref&0x40000000u))return {};
    const auto itemTemplate=resolve(ref);
    if(!itemTemplate||!read(itemTemplate+0x64,&table,sizeof(table))||!table)return {};

    struct RefTable {std::uint32_t head,tail,capacity,blockWords,count,width;} refs{};
    constexpr unsigned MaxRefs=64;
    if(!read(table+4,&refs,sizeof(refs))||!refs.head||!refs.tail||refs.width!=2||!refs.capacity||
       refs.capacity>MaxRefs||refs.blockWords!=refs.capacity*2||!refs.count||refs.count>MaxRefs)return {};

    struct RefEntry {std::uint32_t state,ref;};
    struct Block {std::uint32_t prev,next,words,padding;};
    RefEntry raw[MaxRefs]{};
    std::uint32_t previous=0,block=refs.head;
    unsigned count=0;
    while(block&&count<refs.count){
        Block header{};
        if(!read(block,&header,sizeof(header))||header.prev!=previous||!header.words||
           header.words>refs.blockWords||header.words%2)return {};
        const auto used=header.words/2;
        if(used>refs.count-count||!read(block+0x10,raw+count,used*sizeof(RefEntry)))return {};
        count+=used;previous=block;block=header.next;
    }
    if(block||previous!=refs.tail||count!=refs.count)return {};

    Candidates output;
    for(unsigned i=0;i<count;++i){
        const auto entry=raw[i];
        if(!entry.ref||(entry.ref&0x40000000u)||!entry.state||(entry.state&~0x7fu))continue;
        const auto stateObject=resolve(entry.ref);
        std::uint32_t locator=0,owner=0,nameAt=0;
        if(!stateObject||stateObject==object||!read(stateObject+4,&locator,sizeof(locator))||!locator||
           !read(locator+0x60,&owner,sizeof(owner))||owner!=stateObject)continue;

        // Normal ground and preview geometry precedes activated alternatives
        // such as a wire in use or a deployed mine. The mesh reader still
        // validates the actual primitives before retaining any candidate.
        unsigned priority=entry.state&1?1:entry.state&4?3:5;
        if(read(locator+0x6c,&nameAt,sizeof(nameAt))&&nameAt){
            char name[24]{};
            if(read(nameAt,name,sizeof(name))){
                for(auto& c:name)if(c>='A'&&c<='Z')c+='a'-'A';
                const std::string_view prefix(name,6);
                if(prefix=="posbox")continue;
                if(prefix=="ground"||prefix=="invent")--priority;
            }
        }
        auto* const end=output.entries+output.count;
        auto* candidate=std::find_if(output.entries,end,[&](const auto& existing){return existing.ref==entry.ref;});
        if(candidate!=end){if(priority<candidate->priority)*candidate={entry.ref,entry.state,stateObject,locator,priority};continue;}
        if(output.count==Candidates::Capacity)continue;
        output.entries[output.count++]={entry.ref,entry.state,stateObject,locator,priority};
    }
    std::stable_sort(output.entries,output.entries+output.count,[](auto a,auto b){return a.priority<b.priority;});
    return output;
}
}
