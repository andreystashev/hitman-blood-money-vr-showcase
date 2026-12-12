#pragma once
#include <cstdint>
namespace StereoPose {
struct Frame {
    std::uint32_t pair=0,eye=0;
    bool enabled=false,sameSimulation=false;
};
// Sequential eye renders must share a physical pose, but a dropped eye must
// never freeze controls indefinitely. Identities/recenter invalidate the pair.
template<class T> class Latch {
    T value_{};std::uint64_t owner_=0,reference_=0;
    std::uint32_t pair_=0,tick_=0;bool valid_=false;
public:
    bool Read(Frame frame,std::uint64_t owner,std::uint64_t reference,std::uint32_t now,T& value)const{
        if(!frame.enabled||!frame.pair||frame.eye>1||!valid_||owner_!=owner||reference_!=reference||
           pair_!=frame.pair||now-tick_>75)return false;
        value=value_;
        return true;
    }
    bool Resolve(Frame frame,std::uint64_t owner,std::uint64_t reference,std::uint32_t now,T& value){
        if(!frame.enabled||!frame.pair||frame.eye>1){valid_=false;return false;}
        if(Read(frame,owner,reference,now,value))return true;
        value_=value;owner_=owner;reference_=reference;pair_=frame.pair;tick_=now;valid_=true;return false;
    }
};
}
