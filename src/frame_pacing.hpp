#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

// Render thread: bounded, allocation-free collection only. The diagnostics
// worker copies the window under its lock, then sorts the copy outside it.
namespace FramePacing {
struct Distribution {
    std::uint64_t minUs=0,medianUs=0,p95Us=0,p99Us=0,maxUs=0;
};
struct Summary {
    unsigned intervals=0,waits=0;
    Distribution interval,wait;
};
class Window {
    static constexpr unsigned capacity=256;
    std::array<std::uint64_t,capacity> intervals{},waits{};
    unsigned intervalCount=0,waitCount=0,nextInterval=0,nextWait=0;
    std::uint64_t previousStart=0;
    bool initialized=false;
    static Distribution Describe(std::array<std::uint64_t,capacity> values,unsigned count){
        if(!count)return {};
        std::sort(values.begin(),values.begin()+count);
        // Nearest rank, including small and partially filled windows.
        const auto rank=[&](unsigned percent){return values[(count*percent+99)/100-1];};
        return {values[0],rank(50),rank(95),rank(99),values[count-1]};
    }
public:
    void Observe(std::uint64_t startUs,std::uint64_t nativeStartUs,std::uint64_t endUs){
        if(nativeStartUs<startUs||endUs<nativeStartUs){*this={};return;}
        if(initialized&&startUs>=previousStart){
            intervals[nextInterval]=startUs-previousStart;
            nextInterval=(nextInterval+1)%capacity;intervalCount=std::min(capacity,intervalCount+1);
        }else if(initialized){*this={};}
        previousStart=startUs;initialized=true;
        waits[nextWait]=endUs-nativeStartUs;
        nextWait=(nextWait+1)%capacity;waitCount=std::min(capacity,waitCount+1);
    }
    Summary Snapshot()const{return {intervalCount,waitCount,Describe(intervals,intervalCount),Describe(waits,waitCount)};}
};
}
