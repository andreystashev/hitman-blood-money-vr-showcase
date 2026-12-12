#include "scene_item_scan.hpp"
#include "traversal_world.hpp"
#include <cassert>
#include <cstdio>

int main(){
    {TraversalWorld::Cache cache;cache.Begin(47,1);cache.Observe(12);cache.Observe(12);assert(cache.count==1);
     cache.Begin(47,1);assert(cache.count==1);cache.Begin(47,2);assert(cache.count==0);
     assert(TraversalWorld::Type(13)&&TraversalWorld::Type(32)&&!TraversalWorld::Type(17)&&!TraversalWorld::Type(8));}

    // Large flat mission: 20,000 locators, duplicate refs and a native link cycle.
    static SceneItemScan::Cursor scan;
    constexpr std::uintptr_t pool=0x100000;
    std::size_t calls=0;
    auto group=[&](std::uintptr_t,std::uintptr_t& first){++calls;first=pool;return true;};
    auto read=[&](std::uintptr_t at,std::uintptr_t& object,std::uint16_t& next){
        ++calls;const auto i=(at-pool)/0x70;object=i+1;next=i==19999?1:std::uint16_t(i+2);return true;};
    auto item=[](std::uintptr_t object){return SceneItemScan::Node{false,std::uint32_t(object%1000+1)};};
    scan.Start(1,pool);
    assert(scan.Advance(128,group,read,item,[]{return false;})==0&&calls==0&&scan.Active());
    unsigned allowance=4;
    assert(scan.Advance(128,group,read,item,[&](){return allowance-->0;})==4&&calls==4&&scan.Active());
    std::size_t slices=0;
    while(scan.Active()){
        calls=0;assert(scan.Advance(128,group,read,item,[]{return true;})<=128);
        assert(calls<=128&&++slices<200);
    }
    assert(slices>150&&scan.Count()==1000);
    for(std::size_t i=0;i<scan.Count();++i)for(std::size_t j=0;j<i;++j)assert(scan.Ref(i)!=scan.Ref(j));
    // Restart cancels old progress and receipts. No inherited seen-locator bits.
    scan.Start(1,pool);calls=0;scan.Advance(3,group,read,item,[]{return true;});
    scan.Start(1,pool);assert(scan.Count()==0);
    // More than 1024 nested groups: never truncate a larger real mission.
    auto nestedGroup=[](std::uintptr_t g,std::uintptr_t& first){first=pool+(g-1)*0x70;return true;};
    auto nestedRead=[](std::uintptr_t at,std::uintptr_t& object,std::uint16_t& next){object=(at-pool)/0x70+2;next=0;return true;};
    auto nested=[](std::uintptr_t object){return SceneItemScan::Node{object<1601,object<1601?0u:77u};};
    slices=0;while(scan.Active()){scan.Advance(128,nestedGroup,nestedRead,nested,[]{return true;});assert(++slices<30);}
    assert(scan.Count()==1&&scan.Ref(0)==77&&slices>20);
    // Live RTTI: item 0xB1D also matches ZGROUP (id5/mask7).
    // The same node must be collected AND traversed, not discarded as a group.
    scan.Start(1,pool);
    auto groupedItem=[](std::uintptr_t object){return SceneItemScan::Node{object<1601,object==2?42u:0u};};
    while(scan.Active())scan.Advance(128,nestedGroup,nestedRead,groupedItem,[]{return true;});
    assert(scan.Count()==1&&scan.Ref(0)==42);
    // Storage cap remains finite, including references differing in high bits.
    scan.Start(1,pool);
    auto unique=[](std::uintptr_t object){return SceneItemScan::Node{false,std::uint32_t(object<<16)};};
    slices=0;while(scan.Active()){scan.Advance(128,group,read,unique,[]{return true;});assert(++slices<40);}
    assert(scan.Count()==4096);
    // Misaligned / out-of-pool links fail closed without reading them.
    for(const auto bad:{pool+1,pool-1,pool+65535*0x70}){
        scan.Start(1,pool);calls=0;
        auto invalid=[&](std::uintptr_t,std::uintptr_t& first){first=bad;return true;};
        scan.Advance(128,invalid,read,item,[]{return true;});assert(!scan.Active()&&calls==0&&scan.Count()==0);
    }
    std::puts("Incremental scene scan: bounded slices, deadlines, 20000 locators, 1600 groups, cycles, deduplication, reset and capacity passed.");
}
