#pragma once
#include <cstdint>

// Pixel identity is separate from the projection pose/FOV: a compositor frame
// may reuse the last released image while submitting updated layer metadata.
namespace OpenXRUpload {
struct Content {
    std::uint32_t gamePid=0,originEpoch=0,sourceEye=0,sequence=0;
    std::uint64_t frameId=0;
    std::uint32_t tick=0,width=0,height=0,stride=0;
    std::uint32_t transportEpoch=0;
    bool Valid()const{return gamePid&&sourceEye<2&&sequence&&!(sequence&1)&&frameId&&width&&height&&static_cast<std::uint64_t>(width)*4==stride;}
    bool operator==(const Content& b)const {
        return gamePid==b.gamePid&&originEpoch==b.originEpoch&&sourceEye==b.sourceEye&&sequence==b.sequence&&
            frameId==b.frameId&&tick==b.tick&&width==b.width&&height==b.height&&stride==b.stride&&transportEpoch==b.transportEpoch;
    }
};
struct LastReleased {
    bool valid=false;Content content{};
    bool NeedsUpload(const Content& incoming,bool skipUnchanged)const{return !incoming.Valid()||!skipUnchanged||!valid||!(content==incoming);}
    void Uploaded(const Content& incoming){content=incoming;valid=incoming.Valid();}
    void Invalidate(){valid=false;}
};
}
