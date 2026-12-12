#pragma once
#include "game_address.hpp"
#include "steam_signature_data.hpp"
#include "retail10_signature_data.hpp"
#include "eidos12_signature_data.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>

// Profile-specific exact bytes, not masked signatures. The disk/build and live
// layout checks must still succeed before any native adapter installs a hook.
namespace GameSignature {
namespace Detail {
inline bool Legacy() {return GameAddress::SelectedKind()==GameProfile::Kind::Legacy;}
inline bool Inputs(const void* actual,const void* expected,std::size_t size) {
    return actual&&expected&&size;
}
inline std::uint32_t TargetRva(const SteamSignatureData::Segment& segment) {return segment.steamRva;}
inline std::uint32_t TargetRva(const Retail10SignatureData::Segment& segment) {return segment.targetRva;}
inline std::uint32_t TargetRva(const Eidos12SignatureData::Segment& segment) {return segment.targetRva;}
template<class Segment>
inline bool Fits(const Segment& segment,std::uintptr_t rva,
                 std::size_t size,bool target) {
    const auto start=target?TargetRva(segment):segment.legacyRva;
    return rva>=start&&rva-start<segment.size&&size<=segment.size-(rva-start);
}
template<class Segment>
inline bool Compare(const Segment& segment,const unsigned char* legacy,const unsigned char* target,
                    std::size_t offset,const void* actual,const void* legacyExpected,std::size_t size) {
    const auto at=segment.offset+offset;
    return !std::memcmp(legacyExpected,legacy+at,size)&&!std::memcmp(actual,target+at,size);
}
template<class Segment,std::size_t N>
inline bool MatchTable(const Segment (&segments)[N],const unsigned char* legacy,const unsigned char* target,
                       std::uintptr_t legacyRva,const void* actual,const void* legacyExpected,std::size_t size) {
    for(const auto& segment:segments) {
        if(segment.legacyRva>legacyRva)break;
        if(Fits(segment,legacyRva,size,false))
            return Compare(segment,legacy,target,legacyRva-segment.legacyRva,actual,legacyExpected,size);
    }
    return false;
}
template<class Segment,std::size_t N>
inline bool MatchAddressTable(const Segment (&segments)[N],const unsigned char* legacy,const unsigned char* target,
                              std::uintptr_t rva,const void* actual,const void* legacyExpected,std::size_t size) {
    // Function folding can give multiple legacy regions the same target.
    // Each accepted region independently matches BOTH exact byte arrays.
    for(const auto& segment:segments)
        if(Fits(segment,rva,size,true)&&
           Compare(segment,legacy,target,rva-TargetRva(segment),actual,legacyExpected,size))return true;
    return false;
}
template<class Segment,std::size_t N>
inline unsigned ByteTable(const Segment (&segments)[N],const unsigned char* legacy,const unsigned char* target,
                          std::uintptr_t legacyRva,unsigned legacyExpectedByte) {
    for(const auto& segment:segments) {
        if(segment.legacyRva>legacyRva)break;
        if(Fits(segment,legacyRva,1,false)) {
            const auto at=segment.offset+(legacyRva-segment.legacyRva);
            return legacy[at]==legacyExpectedByte?target[at]:0x100;
        }
    }
    return 0x100;
}
} // namespace Detail

inline bool Match(std::uintptr_t legacyRva,const void* actual,
                  const void* legacyExpected,std::size_t size) {
    if(!Detail::Inputs(actual,legacyExpected,size))return false;
    if(Detail::Legacy())return !std::memcmp(actual,legacyExpected,size);
    if(GameAddress::IsSteam())return Detail::MatchTable(SteamSignatureData::Segments,
        SteamSignatureData::Legacy,SteamSignatureData::Steam,legacyRva,actual,legacyExpected,size);
    if(GameAddress::SelectedKind()==GameProfile::Kind::Retail10)return Detail::MatchTable(Retail10SignatureData::Segments,
        Retail10SignatureData::Legacy,Retail10SignatureData::Retail10,legacyRva,actual,legacyExpected,size);
    if(GameAddress::IsEidos12())return Detail::MatchTable(Eidos12SignatureData::Segments,
        Eidos12SignatureData::Legacy,Eidos12SignatureData::Eidos12,legacyRva,actual,legacyExpected,size);
    return false;
}

// For existing native adapters that first read the entry into a local buffer.
inline bool MatchAddress(std::uintptr_t actualAddress,const void* actualBuffer,
                         const void* legacyExpected,std::size_t size) {
    if(!Detail::Inputs(actualBuffer,legacyExpected,size))return false;
    if(Detail::Legacy())return !std::memcmp(actualBuffer,legacyExpected,size);
    const auto base=GameAddress::SelectedBase();
    if(!base||actualAddress<base)return false;
    const auto rva=actualAddress-base;
    if(GameAddress::IsSteam())return Detail::MatchAddressTable(SteamSignatureData::Segments,
        SteamSignatureData::Legacy,SteamSignatureData::Steam,rva,actualBuffer,legacyExpected,size);
    if(GameAddress::SelectedKind()==GameProfile::Kind::Retail10)return Detail::MatchAddressTable(Retail10SignatureData::Segments,
        Retail10SignatureData::Legacy,Retail10SignatureData::Retail10,rva,actualBuffer,legacyExpected,size);
    if(GameAddress::IsEidos12())return Detail::MatchAddressTable(Eidos12SignatureData::Segments,
        Eidos12SignatureData::Legacy,Eidos12SignatureData::Eidos12,rva,actualBuffer,legacyExpected,size);
    return false;
}

inline bool MatchPointer(const void* actual,const void* legacyExpected,std::size_t size) {
    return MatchAddress(reinterpret_cast<std::uintptr_t>(actual),actual,legacyExpected,size);
}

// A value outside the byte range ensures an unknown profile reference cannot
// accidentally equal a byte read from the process by a hex-prefix validator.
inline unsigned Byte(std::uintptr_t legacyByteRva,unsigned legacyExpectedByte) {
    if(Detail::Legacy())return legacyExpectedByte;
    if(legacyExpectedByte>0xFF)return 0x100;
    if(GameAddress::IsSteam())return Detail::ByteTable(SteamSignatureData::Segments,
        SteamSignatureData::Legacy,SteamSignatureData::Steam,legacyByteRva,legacyExpectedByte);
    if(GameAddress::SelectedKind()==GameProfile::Kind::Retail10)return Detail::ByteTable(Retail10SignatureData::Segments,
        Retail10SignatureData::Legacy,Retail10SignatureData::Retail10,legacyByteRva,legacyExpectedByte);
    if(GameAddress::IsEidos12())return Detail::ByteTable(Eidos12SignatureData::Segments,
        Eidos12SignatureData::Legacy,Eidos12SignatureData::Eidos12,legacyByteRva,legacyExpectedByte);
    return 0x100;
}
} // namespace GameSignature
