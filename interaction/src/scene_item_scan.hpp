#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

// Incremental traversal of Glacier's group/locator tree. Only the game thread
// may supply readers; no native pointers or engine calls move to a worker.
namespace SceneItemScan {
struct Node {bool group=false;std::uint32_t ref=0;};
class Cursor {
    std::array<std::uintptr_t,65535> groups{};
    std::array<unsigned char,8192> visited{};
    std::array<std::uint32_t,8192> unique{};
    std::array<std::uint32_t,4096> refs{};
    std::uintptr_t locators=0,locator=0;
    std::size_t head=0,tail=0,count=0;
    bool active=false;
    void Insert(std::uint32_t ref){
        if(!ref||count==refs.size())return;
        std::uint32_t hash=ref^(ref>>16);hash*=0x7feb352du;hash^=hash>>15;
        std::size_t slot=hash&(unique.size()-1);
        while(unique[slot]&&unique[slot]!=ref)slot=(slot+1)&(unique.size()-1);
        if(!unique[slot]){unique[slot]=ref;refs[count++]=ref;}
    }
public:
    void Start(std::uintptr_t root,std::uintptr_t pool){
        visited.fill(0);unique.fill(0);locators=pool;locator=0;
        head=0;tail=1;count=0;groups[0]=root;active=root&&pool;
    }
    bool Active()const{return active;}
    std::size_t Count()const{return count;}
    std::uint32_t Ref(std::size_t i)const{return refs[i];}
    // Both group transitions and locator visits consume the hard step budget,
    // including empty/invalid groups. budget() supplies an additional deadline.
    template<class Group,class Locator,class Visit,class Budget>
    std::size_t Advance(std::size_t maximum,Group group,Locator read,Visit visit,Budget budget){
        std::size_t steps=0;
        while(active&&steps<maximum&&budget()){
            if(count==refs.size()||(!locator&&head==tail)){active=false;break;}
            ++steps;
            if(!locator){if(!group(groups[head++],locator))locator=0;continue;}
            if(locator<locators||(locator-locators)%0x70){locator=0;continue;}
            const auto index=(locator-locators)/0x70;
            if(index>=65535||(visited[index/8]&(1u<<(index%8)))){locator=0;continue;}
            visited[index/8]|=static_cast<unsigned char>(1u<<(index%8));
            std::uintptr_t object=0;std::uint16_t next=0;
            if(!read(locator,object,next)){locator=0;continue;}
            locator=next?locators+std::uintptr_t(next-1)*0x70:0;
            const Node node=visit(object);
            if(node.group){if(tail<groups.size())groups[tail++]=object;}
            Insert(node.ref); // ZItem also derives from ZGROUP in the live EXE.
        }
        return steps;
    }
};
}
