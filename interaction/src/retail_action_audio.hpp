#pragma once
#include "../../reload/src/reload_wave.hpp"
#include <algorithm>

// Read a named cue from the user's own retail WHD/WAV, never redistribute it.
// Offsets and counts are validated before the caller reads any archive bytes.
namespace RetailActionAudio {
inline constexpr char ItemPickup[]="Action/PickUp/PickUpItem/Action_PickUp_Item_001.wav";
// hideout_main.SND maps the bomb object material to this cue on dry surfaces.
inline constexpr char MineImpact[]="Action/Drop/DropItem/Action_Drop_Item_001.wav";
struct Record {unsigned rate=0,offset=0,bytes=0,samples=0;};
inline bool Find(const std::uint8_t* header,std::size_t size,const char* name,std::uint64_t archiveSize,Record& out){
    out={};if(!header||!name||size>16*1024*1024)return false;
    const auto length=std::strlen(name)+1;
    for(std::size_t pos=0;pos+length<=size;++pos){
        if(std::memcmp(header+pos,name,length))continue;
        const auto end=pos+length;
        for(auto at=end;at<end+48&&at+40<=size;++at){
            if(at<4||ReloadWave::U32(header+at-4)!=pos)continue;
            const auto* p=header+at;
            const auto rate=ReloadWave::U32(p+4),decoded=ReloadWave::U32(p+12),bytes=ReloadWave::U32(p+16),
                offset=ReloadWave::U32(p+24),samples=ReloadWave::U32(p+28);
            if(ReloadWave::U32(p)!=0x11||ReloadWave::U32(p+8)!=4||ReloadWave::U32(p+20)!=1||
               ReloadWave::U32(p+32)!=1024||ReloadWave::U32(p+36)!=2041||rate<8000||rate>96000||
               !bytes||bytes>128*1024||bytes%1024||!samples||samples>rate||decoded!=std::uint64_t(samples)*2||
               samples>std::uint64_t(bytes/1024)*2041||std::uint64_t(offset)+bytes>archiveSize)return false;
            out={rate,offset,bytes,samples};return true;
        }
    }return false;
}
inline bool Decode(const Record& record,const std::uint8_t* encoded,std::size_t size,ReloadWave::Clip& out){
    out={};if(!encoded||record.rate<8000||record.rate>96000||!record.samples||record.samples>record.rate||
        size!=record.bytes||!size||size>128*1024||size%1024||record.samples>std::uint64_t(size/1024)*2041)return false;
    static constexpr int steps[]{7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,
        88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,
        876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,
        5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767};
    static constexpr int indices[]{-1,-1,-1,-1,2,4,6,8};
    ReloadWave::Clip clip;clip.rate=record.rate;clip.channels=1;clip.samples.reserve(record.samples*2);
    const auto append=[&](int value){clip.samples.push_back(std::uint8_t(value));clip.samples.push_back(std::uint8_t(unsigned(value)>>8));};
    for(std::size_t block=0;block<size&&clip.samples.size()<record.samples*2;block+=1024){
        const auto* p=encoded+block;int value=static_cast<std::int16_t>(ReloadWave::U16(p)),index=p[2];
        if(index>88||p[3])return false;append(value);
        for(unsigned i=4;i<1024&&clip.samples.size()<record.samples*2;++i)for(unsigned half=0;half<2&&clip.samples.size()<record.samples*2;++half){
            const unsigned code=(p[i]>>(4*half))&15;
            // Retail IMA WAV uses the multiplication form (also used by FFmpeg).
            const int delta=((2*int(code&7)+1)*steps[index])>>3;
            value=std::clamp(value+((code&8)?-delta:delta),-32768,32767);
            index=std::clamp(index+indices[code&7],0,88);append(value);
        }
    }
    if(clip.samples.size()!=record.samples*2)return false;out=std::move(clip);return true;
}
}
