#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
namespace NativeToolSound {
// Glacier .SND resource IDs are offsets into the current loaded bank, not
// persistent numeric sample IDs. Validate a named random set and its children
// before allowing the native sound engine to consume that offset.
inline std::uint32_t FindSet(const unsigned char* bank,std::size_t size,const char* name){
    if(!bank||!name||size<32||size>8*1024*1024)return 0;
    const auto length=std::strlen(name);if(length+1>size)return 0;
    const auto u32=[&](std::size_t at){std::uint32_t value=0;if(at+4<=size)std::memcpy(&value,bank+at,4);return value;};
    const auto u16=[&](std::size_t at){std::uint16_t value=0;if(at+2<=size)std::memcpy(&value,bank+at,2);return value;};
    std::uint32_t text=0;
    for(std::size_t i=1;i+length<size;++i)if(bank[i]==static_cast<unsigned char>(*name)&&!std::memcmp(bank+i,name,length+1)){text=static_cast<std::uint32_t>(i);break;}
    if(!text)return 0;
    for(std::uint32_t packed=4;packed+36<=size;packed+=4){
        if(u32(packed)!=2||u32(packed+8)!=text)continue;
        const auto entries=u32(packed+20);const auto count=u16(packed+24),capacity=u16(packed+26);
        if(!count||count>32||capacity<count||entries>size||std::size_t(count)*4>size-entries)continue;
        bool valid=true;
        for(unsigned i=0;i<count&&valid;++i){const auto sound=u32(entries+i*4);
            valid=sound>0&&sound+24<=size&&u32(sound)==1;
            if(valid){const auto wave=u32(sound+20);valid=wave>0&&wave+24<=size&&u32(wave)==4;}}
        if(valid)return packed;
    }
    return 0;
}
}
