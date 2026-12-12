#include "runtime_cost.hpp"
#include <cassert>
#include <cstdio>
int main(){
    RuntimeCost::Counter counter;
    assert(!counter.Snapshot().samples);
    for(unsigned i=0;i<100;++i)counter.Record(100);
    counter.Record(20000);const auto spike=counter.Snapshot();
    assert(spike.samples==101&&spike.lastUs==20000&&spike.peakUs==20000&&spike.overBudget==1&&spike.recentUs>100);
    for(unsigned i=0;i<300;++i)counter.Record(100);
    const auto recovered=counter.Snapshot();
    assert(recovered.samples==401&&recovered.lastUs==100&&recovered.recentUs<=101&&recovered.peakUs==20000&&recovered.overBudget==1);
    RuntimeCost::traceSpikes=true;
    RuntimeCost::Counter timed;
    timed.Record(2700,10000);timed.Record(1900,11000);
    RuntimeCost::Spikes spikes{};timed.ReadSpikes(spikes);
    assert(spikes[0].endUs==10000&&spikes[0].durationUs==2700&&!spikes[1].endUs);
    RuntimeCost::traceSpikes=false;
    const auto before=RuntimeCost::Now();{RuntimeCost::Scope scope(counter);}
    assert(RuntimeCost::Now()>=before&&counter.Snapshot().samples==402);
    std::puts("Runtime cost: transient stalls remain visible, recent cost recovers, scopes publish without game-memory or file access PASS");
}
