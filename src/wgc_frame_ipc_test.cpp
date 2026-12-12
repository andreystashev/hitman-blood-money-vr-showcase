#include "wgc_frame_ipc.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
unsigned checked=0;
void Check(bool good,const char* explanation){
    ++checked;
    if(good)return;
    std::fprintf(stderr,"WGC test failed: %s\n",explanation);
    std::exit(1);
}
}
int main(){
    using namespace BloodMoneyWgc;
    constexpr unsigned generation=37;
    for(const std::uint32_t serial:{1u,0xffffffu,0x1000000u,0xfffffffeu}){
        for(unsigned eye=0;eye<2;++eye){
            std::uint32_t pixels[4]{MarkerPixel(serial,generation,eye,0),MarkerPixel(serial,generation,eye,1),
                                   MarkerPixel(serial,generation,eye,0),MarkerPixel(serial,generation,eye,1)};
            Check(DecodeMarker(pixels,generation,eye)==serial,"full frame serial survives BGRA");
            Check(!DecodeMarker(pixels,generation,1-eye),"other eye marker is rejected");
            Check(!DecodeMarker(pixels,generation+1,eye),"other swapchain generation is rejected");
            pixels[2]^=1;
            Check(!DecodeMarker(pixels,generation,eye),"mismatched corners are rejected");
            pixels[2]=pixels[3]=0;
            Check(!DecodeMarker(pixels,generation,eye),"cropped corner is rejected");
        }
    }
    Mapping producer,consumer;
    const auto pid=GetCurrentProcessId();
    const auto born=ProcessCreation(GetCurrentProcess());
    Check(producer.Open(pid,born,true)&&consumer.Open(pid,born,false),"producer and consumer share an exact bounded section");
    Check(!Compatible(*consumer.view,pid,born+1),"mapping cannot be used for a reused PID");
    Frame pair{};
    const WindowOffer window{generation,3840,2160,{1,2}};
    pair.generation=generation;
    pair.serial=89;
    for(unsigned eye=0;eye<2;++eye){
        auto& item=pair.eyes[eye];
        item.width=window.width;item.height=window.height;item.stride=item.width*4;
        item.frameId=106+eye;item.tick=2170;item.poseValid=VRIPC::kSceneFrame;
    }
    Write(producer.view->windows,window);
    WindowOffer received;
    Check(Read(consumer.view->windows,received)&&received.generation==generation&&received.width==3840,
          "window offer is coherent across mapping views");
    auto& slot=producer.view->frames[pair.serial%SlotCount];
    Write(slot,pair);
    Frame copy;
    Check(ReadFrame(*consumer.view,generation,89,copy)&&PairMetadata(copy,received),"matching stereo pair");
    Check(!ReadFrame(*consumer.view,generation+1,89,copy),"stale generation cannot authorize a pair");
    InterlockedIncrement(&slot.sequence);
    Check(!ReadFrame(*consumer.view,generation,89,copy),"pending metadata write is hidden");
    InterlockedIncrement(&slot.sequence);
    pair.serial+=SlotCount;
    Write(slot,pair);
    Check(!ReadFrame(*consumer.view,generation,89,copy),"expired serial cannot use an overwritten slot");
    Check(ReadFrame(*consumer.view,generation,pair.serial,copy),"new ring occupant is available");
    ++copy.eyes[1].frameId;
    Check(!PairMetadata(copy,received),"mixed stereo pairs must fall back");
    std::printf("WGC protocol %u checks passed (%zu-bit).\n",checked,sizeof(void*)*8);
}
