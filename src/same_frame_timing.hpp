#pragma once
#include "frame_pacing.hpp"

// Whole, successfully captured native stereo attempts only. Present cadence
// also includes the synthetic left Present and cannot describe pair jitter.
// Collection is bounded/allocation-free; sort a copy on the status worker.
namespace SameFrameTiming {
struct Stall {
    std::uint32_t tick=0,gap=0,before=0,left=0,between=0,right=0,finish=0,present=0;
    std::uint64_t outer=0,skipped=0;
    bool complete=false;
};
class StallWatch {
    std::uint64_t previousOuter=0;
    std::uint32_t previousEnd=0;
public:
    static constexpr std::uint32_t ThresholdMs=250;
    Stall Observe(std::uint64_t outer,std::uint32_t start,std::uint32_t leftEnd,
                  std::uint32_t rightStart,std::uint32_t rightEnd,std::uint32_t end,
                  std::uint32_t present,bool complete){
        const auto gap=previousOuter?end-previousEnd:end-start;
        const auto before=previousOuter?start-previousEnd:0;
        const auto skipped=previousOuter?outer-previousOuter-1:0;
        previousOuter=outer;previousEnd=end;
        if(gap<ThresholdMs)return {};
        return {end,gap,before,leftEnd-start,rightStart-leftEnd,rightEnd-rightStart,
                end-rightEnd,present,outer,skipped,complete};
    }
};

class Samples {
    std::array<std::uint64_t,256> values{};
    unsigned count=0,next=0;
public:
    void Add(std::uint64_t us){values[next]=us;next=(next+1)%values.size();count=std::min(unsigned(values.size()),count+1);}
    unsigned Count()const{return count;}
    FramePacing::Distribution Describe()const{
        if(!count)return {};
        auto sorted=values;std::sort(sorted.begin(),sorted.begin()+count);
        const auto rank=[&](unsigned percent){return sorted[(count*percent+99)/100-1];};
        return {sorted[0],rank(50),rank(95),rank(99),sorted[count-1]};
    }
};
struct Summary {
    unsigned pairs=0,intervals=0,cpuSamples=0;
    std::uint64_t totalPairs=0,totalWallUs=0,totalCpuUs=0,totalCpuSamples=0;
    FramePacing::Distribution pair,left,right,between,interval,startInterval,cpu;
};
class Window {
    Samples pair,left,right,between,interval,startInterval,cpu;
    std::uint64_t previousStart=0,previousReady=0,totalPairs=0,totalWallUs=0,totalCpuUs=0,totalCpuSamples=0;
    bool initialized=false;
public:
    void Reset(){*this={};}
    bool Observe(std::uint64_t start,std::uint64_t leftEnd,std::uint64_t rightStart,std::uint64_t ready,std::uint64_t end,
                 bool cpuValid=false,std::uint64_t cpuUs=0){
        if(leftEnd<start||rightStart<leftEnd||ready<rightStart||end<ready){Reset();return false;}
        if(initialized&&(start<previousStart||ready<previousReady))Reset();
        if(initialized){interval.Add(ready-previousReady);startInterval.Add(start-previousStart);}
        previousStart=start;previousReady=ready;initialized=true;
        pair.Add(end-start);left.Add(leftEnd-start);right.Add(end-rightStart);between.Add(rightStart-leftEnd);
        ++totalPairs;totalWallUs+=end-start;
        if(cpuValid){cpu.Add(cpuUs);totalCpuUs+=cpuUs;++totalCpuSamples;}
        return true;
    }
    Summary Describe()const{
        return {pair.Count(),interval.Count(),cpu.Count(),totalPairs,totalWallUs,totalCpuUs,totalCpuSamples,
            pair.Describe(),left.Describe(),right.Describe(),between.Describe(),interval.Describe(),startInterval.Describe(),cpu.Describe()};
    }
};
// GetThreadTimes counters are in 100 ns units and can advance in coarse
// scheduler quanta. Aggregate samples; zero on one pair does not mean idle.
struct CPUStamp {std::uint64_t kernel=0,user=0;bool valid=false;};
inline bool CPUDelta(const CPUStamp& begin,const CPUStamp& end,std::uint64_t& us){
    if(!begin.valid||!end.valid||end.kernel<begin.kernel||end.user<begin.user)return false;
    const auto kernel=end.kernel-begin.kernel,user=end.user-begin.user;
    us=kernel/10+user/10+(kernel%10+user%10)/10;return true;
}
}
