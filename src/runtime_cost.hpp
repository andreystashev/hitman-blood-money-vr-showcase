#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <algorithm>

// Internal diagnostics, never part of a wire/IPC contract. One small sample
// per operation; no allocations, logging, game queries or locks in a hot hook.
namespace RuntimeCost {
struct Values {std::uint64_t samples=0,lastUs=0,recentUs=0,peakUs=0,overBudget=0;};
struct Spike {std::uint64_t endUs=0,durationUs=0;};
constexpr unsigned SpikeSlots=64;
constexpr std::uint64_t SpikeUs=2000;
using Spikes=Spike[SpikeSlots];
inline std::atomic<bool> traceSpikes{false};
inline std::uint64_t Now(){return std::uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count());}
class Counter {
    std::atomic<std::uint64_t> count{0},last{0},recent{0},peak{0},slow{0};
    struct Sample {std::atomic<std::uint64_t> end{0},length{0};};
    Sample spikes[SpikeSlots];
    std::atomic<unsigned> cursor{0};
public:
    void Record(std::uint64_t us,std::uint64_t endUs=0){
        us=std::min(us,std::uint64_t(60000000));const auto n=count.fetch_add(1,std::memory_order_relaxed);
        last.store(us,std::memory_order_relaxed);if(us>=SpikeUs)slow.fetch_add(1,std::memory_order_relaxed);
        auto old=recent.load(std::memory_order_relaxed);
        while(!recent.compare_exchange_weak(old,n?old-old/32+us:us*32,std::memory_order_relaxed)){}
        old=peak.load(std::memory_order_relaxed);
        while(us>old&&!peak.compare_exchange_weak(old,us,std::memory_order_relaxed)){}
        if(endUs&&us>=SpikeUs&&traceSpikes.load(std::memory_order_relaxed)){
            auto& entry=spikes[cursor.fetch_add(1,std::memory_order_relaxed)%SpikeSlots];
            entry.end.store(0,std::memory_order_release);
            entry.length.store(us,std::memory_order_relaxed);
            entry.end.store(endUs,std::memory_order_release);
        }
    }
    Values Snapshot()const{return {count.load(std::memory_order_relaxed),last.load(std::memory_order_relaxed),
        recent.load(std::memory_order_relaxed)/32,peak.load(std::memory_order_relaxed),slow.load(std::memory_order_relaxed)};}
    void ReadSpikes(Spikes& out)const{
        for(unsigned i=0;i<SpikeSlots;++i){
            const auto end=spikes[i].end.load(std::memory_order_acquire);
            const auto length=spikes[i].length.load(std::memory_order_relaxed);
            out[i]=end&&end==spikes[i].end.load(std::memory_order_acquire)?Spike{end,length}:Spike{};
        }
    }
};
class Scope {
    Counter& counter;std::uint64_t start;
public:
    explicit Scope(Counter& destination):counter(destination),start(Now()){}
    ~Scope(){const auto now=Now();counter.Record(now-start,now);}
    Scope(const Scope&)=delete;Scope& operator=(const Scope&)=delete;
};
}
