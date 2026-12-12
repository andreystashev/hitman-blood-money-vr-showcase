#pragma once
#include "hands_input.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace HandsInputFixture {
inline int assertions=0;
inline void Check(bool pass,const char* message) {
    ++assertions;if(!pass) {std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}
}
class MockSink:public HandsInput::Sink {
public:
    bool available=true,physical[HandsInput::MouseMiddle+1]{};
    bool down[HandsInput::MouseMiddle+1]{};
    int failNext=0,polls=0;
    std::vector<HandsInput::Event> events;
    bool Ready()const override{return available;}
    void Poll()override{++polls;}
    bool PhysicalDown(HandsInput::Code key)const override{return physical[key];}
    bool Emit(const HandsInput::Event& event)override {
        if(failNext) {--failNext;return false;}
        events.push_back(event);
        if(event.kind==HandsInput::Event::Kind::Digital)down[event.code]=event.down;
        return true;
    }
    size_t DigitalCount(HandsInput::Code key,bool pressed)const {
        size_t result=0;for(const auto& event:events)
            if(event.kind==HandsInput::Event::Kind::Digital&&event.code==key&&event.down==pressed)++result;
        return result;
    }
};
inline Hands::TrackingFrame Frame(DWORD tick=100) {
    Hands::TrackingFrame frame{};frame.tick=tick;frame.present=frame.mounted=true;
    frame.head.orientationValid=frame.head.positionValid=true;frame.head.tick=tick;
    for(auto& hand:frame.hands) {
        hand.inputValid=hand.pose.orientationValid=hand.pose.positionValid=true;hand.pose.tick=tick;
    }
    return frame;
}
inline const HandsInput::Gates Active{true,true,true};
inline const HandsInput::Gates Menu{true,true,false,true};
inline void Arm(HandsInput::Engine& engine,DWORD tick=100) {engine.Tick(Frame(tick),Active,tick);}

}
