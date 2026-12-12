#include "game_signature.hpp"
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace {
unsigned failures=0;
void Check(bool condition,const char* message) {
    if(!condition){std::printf("FAIL: %s\n",message);++failures;}
}
}

int main() {
    const auto previousKind=GameAddress::SelectedKind();
    const auto previousBase=GameAddress::SelectedBase();
    constexpr unsigned char legacyRef[]{0xA1,0xC0,0xA0,0x8B,0,0x85,0xC0,0x75,1};
    constexpr unsigned char steamRef[]{0xA1,0xC0,0x90,0x8B,0,0x85,0xC0,0x75,1};
    constexpr unsigned char legacyJump[]{0x8B,0x49,4,0xE9,0xE8,0xB5,0xF4,0xFF};
    constexpr unsigned char steamJump[]{0x8B,0x49,4,0xE9,0x28,0xC1,0xF4,0xFF};
    constexpr unsigned char legacyOptionBounds[]{0xA1,0x20,0x08,0x82,0x00};
    constexpr unsigned char steamOptionBounds[]{0xA1,0x20,0xF8,0x81,0x00};
    constexpr unsigned char selectInventory[]{0x83,0xEC,0x10,0x53,0x55,0x8B,0xE9,0x8A,0x85,0x24,0x14,0,0};
    constexpr unsigned char meshBatch[]{0x55,0x8B,0xEC,0x83,0xEC,0x68,0x53,0x56,0x57,0x8B,0xD9};
    constexpr unsigned char indexUnlock[]{0x56,0x8B,0xF1,0x8B,0x46,0x04,0x85,0xC0,0x75,0x01,0xCC,0x8B,0x06};

    GameAddress::Select(GameProfile::Kind::Legacy,0x400000);
    Check(GameSignature::Match(0xDEAD,legacyRef,legacyRef,sizeof(legacyRef)),"legacy comparison preserves raw bytes at arbitrary RVA");
    Check(!GameSignature::Match(0xE5BE0,steamRef,legacyRef,sizeof(legacyRef)),"legacy does not accept Steam bytes");
    Check(GameSignature::Byte(0xDEAD,0xAB)==0xAB,"legacy byte identity");
    Check(GameSignature::MatchPointer(legacyJump,legacyJump,sizeof(legacyJump)),"legacy pointer comparison preserved");

    GameAddress::Select(GameProfile::Kind::SteamPacked,0x400000);
    Check(GameSignature::Match(0x205600,selectInventory,selectInventory,sizeof(selectInventory)),"Steam stock medicine selection is available");
    Check(GameSignature::Match(0xE5BE0,steamRef,legacyRef,sizeof(legacyRef)),"Steam reference-buffer absolute operand");
    Check(GameSignature::Match(0xE5E40,steamJump,legacyJump,sizeof(legacyJump)),"Steam rel32 target");
    Check(GameSignature::Match(0x294A90,steamOptionBounds,legacyOptionBounds,sizeof(legacyOptionBounds)),"Steam Options bounds uses relocated System operand");
    Check(!GameSignature::Match(0x294A90,legacyOptionBounds,legacyOptionBounds,sizeof(legacyOptionBounds)),"Steam Options bounds rejects legacy System operand");
    Check(GameSignature::MatchAddress(GameAddress::At(0x400000,0x9E1A0),meshBatch,meshBatch,sizeof(meshBatch)),"Steam world batching for pickup and ammo");
    Check(GameSignature::MatchAddress(GameAddress::At(0x400000,0x900B0),indexUnlock,indexUnlock,sizeof(indexUnlock)),"Steam index unlock for world batching");
    Check(!GameSignature::Match(0xE5BE0,legacyRef,legacyRef,sizeof(legacyRef)),"Steam rejects old absolute operand");
    Check(GameSignature::Match(0xE5BE2,steamRef+2,legacyRef+2,3),"interior prefix slice exact comparison");
    Check(GameSignature::Byte(0xE5BE2,0xA0)==0x90,"Steam absolute operand byte translation");
    Check(GameSignature::Byte(0xE5BE2,0x91)==0x100,"wrong legacy byte rejected");
    Check(GameSignature::Byte(0xE5BE2,0x1A0)==0x100,"non-byte legacy value rejected");
    Check(GameSignature::Byte(0x600000,0xA1)==0x100,"unknown legacy byte rejected");

    unsigned char changed[sizeof(steamRef)];std::memcpy(changed,steamRef,sizeof(changed));changed[5]^=1;
    Check(!GameSignature::Match(0xE5BE0,changed,legacyRef,sizeof(changed)),"mutated actual instruction rejected");
    unsigned char wrongExpected[sizeof(legacyRef)];std::memcpy(wrongExpected,legacyRef,sizeof(wrongExpected));wrongExpected[3]^=1;
    Check(!GameSignature::Match(0xE5BE0,steamRef,wrongExpected,sizeof(wrongExpected)),"incorrect legacy reference rejected");
    Check(!GameSignature::Match(0x600000,steamRef,legacyRef,sizeof(legacyRef)),"unknown Steam signature rejected");
    Check(!GameSignature::Match(0xE5BE0,nullptr,legacyRef,sizeof(legacyRef)),"null actual rejected");
    Check(!GameSignature::Match(0xE5BE0,steamRef,nullptr,sizeof(legacyRef)),"null reference rejected");
    Check(!GameSignature::Match(0xE5BE0,steamRef,legacyRef,0),"empty signature rejected");
    Check(GameSignature::MatchAddress(0x4E5110,steamRef,legacyRef,sizeof(legacyRef)),"actual-address plus local-buffer comparison");
    Check(!GameSignature::MatchAddress(0xA00000,steamRef,legacyRef,sizeof(legacyRef)),"unknown actual Steam target rejected");
    Check(!GameSignature::MatchAddress(0x4E5110,changed,legacyRef,sizeof(changed)),"actual-address mutated buffer rejected");

    // Relocate only the diagnostic's base reference to a real local fixture;
    // MatchPointer must derive the RVA from the selected image base.
    // The offset also keeps the fixture address above the Steam RVA when the
    // x86 test's ordinary stack happens to be below 0xE5110.
    auto allocation=std::make_unique<unsigned char[]>(0xF00000+0x10000);
    auto* pointerFixture=allocation.get()+0xF00000;
    std::memcpy(pointerFixture,steamRef,sizeof(steamRef));
    const auto fixtureBase=reinterpret_cast<std::uintptr_t>(pointerFixture)-0xE5110;
    GameAddress::Select(GameProfile::Kind::SteamPacked,fixtureBase);
    Check(GameSignature::MatchPointer(pointerFixture,legacyRef,sizeof(legacyRef)),"pointer helper delegates through selected image base");

    GameAddress::Select(GameProfile::Kind::Retail10,0x400000);
    Check(sizeof(Retail10SignatureData::Legacy)==sizeof(Retail10SignatureData::Retail10),"Retail1.0 exact byte arrays have equal size");
    std::uintptr_t previousEnd=0;
    for(const auto& segment:Retail10SignatureData::Segments) {
        Check(segment.size&&segment.offset<=sizeof(Retail10SignatureData::Legacy)&&
              segment.size<=sizeof(Retail10SignatureData::Legacy)-segment.offset,"Retail1.0 segment stays within exact arrays");
        Check(segment.legacyRva>=previousEnd,"Retail1.0 legacy regions are sorted and nonoverlapping");
        previousEnd=segment.legacyRva+segment.size;
        Check(GameAddress::Translate(GameProfile::Kind::Retail10,segment.legacyRva)==segment.targetRva,
              "Retail1.0 strict segment origin agrees with the address map");
        const auto* reference=Retail10SignatureData::Legacy+segment.offset;
        const auto* target=Retail10SignatureData::Retail10+segment.offset;
        Check(GameSignature::Match(segment.legacyRva,target,reference,segment.size),"Retail1.0 accepts whole verified segment");
        Check(GameSignature::MatchAddress(0x400000+segment.targetRva,target,reference,segment.size),"Retail1.0 accepts verified actual address");
        Check(!GameSignature::Match(segment.legacyRva,target,reference,segment.size+1),"Retail1.0 rejects crossing strict segment boundary");
        for(std::size_t i=0;i<segment.size;++i) {
            Check(GameSignature::Byte(segment.legacyRva+i,reference[i])==target[i],"Retail1.0 byte translation is exact");
            Check(GameSignature::Byte(segment.legacyRva+i,reference[i]^1)==0x100,"Retail1.0 rejects incorrect source byte");
        }
        std::vector<unsigned char> mutation(target,target+segment.size);mutation[segment.size/2]^=1;
        Check(!GameSignature::Match(segment.legacyRva,mutation.data(),reference,segment.size),"Retail1.0 rejects mutated target bytes");
        Check(!GameSignature::MatchAddress(0x400000+segment.targetRva,mutation.data(),reference,segment.size),"Retail1.0 rejects mutated actual-address bytes");
        std::vector<unsigned char> wrong(reference,reference+segment.size);wrong[segment.size/2]^=1;
        Check(!GameSignature::Match(segment.legacyRva,target,wrong.data(),segment.size),"Retail1.0 rejects incorrect reference bytes");
    }
    Check(!GameSignature::Match(0x600000,legacyRef,legacyRef,sizeof(legacyRef)),"Retail1.0 rejects unmapped legacy region");
    Check(!GameSignature::MatchAddress(0xA00000,legacyRef,legacyRef,sizeof(legacyRef)),"Retail1.0 rejects unmapped actual region");
    Check(GameSignature::Byte(0x600000,0xA1)==0x100,"Retail1.0 rejects unmapped byte");
    Check(GameSignature::Byte(0xE5BE0,0x1A1)==0x100,"Retail1.0 rejects nonbyte reference value");
    Check(!GameSignature::Match(0xE5BE0,nullptr,legacyRef,sizeof(legacyRef)),"Retail1.0 rejects null actual");
    Check(!GameSignature::Match(0xE5BE0,legacyRef,nullptr,sizeof(legacyRef)),"Retail1.0 rejects null reference");
    Check(!GameSignature::Match(0xE5BE0,legacyRef,legacyRef,0),"Retail1.0 rejects empty signature");
    const auto& firstRetail=Retail10SignatureData::Segments[0];
    std::memcpy(pointerFixture,Retail10SignatureData::Retail10+firstRetail.offset,firstRetail.size);
    GameAddress::Select(GameProfile::Kind::Retail10,reinterpret_cast<std::uintptr_t>(pointerFixture)-firstRetail.targetRva);
    Check(GameSignature::MatchPointer(pointerFixture,Retail10SignatureData::Legacy+firstRetail.offset,firstRetail.size),"Retail1.0 pointer derives target RVA from selected base");

    GameAddress::Select(GameProfile::Kind::Eidos12,0x400000);
    Check(sizeof(Eidos12SignatureData::Legacy)==sizeof(Eidos12SignatureData::Eidos12),"Eidos12 exact byte arrays have equal size");
    previousEnd=0;
    for(const auto& segment:Eidos12SignatureData::Segments) {
        Check(segment.size&&segment.offset<=sizeof(Eidos12SignatureData::Legacy)&&
              segment.size<=sizeof(Eidos12SignatureData::Legacy)-segment.offset,"Eidos12 segment stays within exact arrays");
        Check(segment.legacyRva>=previousEnd,"Eidos12 legacy regions are sorted and nonoverlapping");
        previousEnd=segment.legacyRva+segment.size;
        Check(GameAddress::Translate(GameProfile::Kind::Eidos12,segment.legacyRva)==segment.targetRva,
              "Eidos12 strict segment origin agrees with the address map");
        const auto* reference=Eidos12SignatureData::Legacy+segment.offset;
        const auto* target=Eidos12SignatureData::Eidos12+segment.offset;
        Check(GameSignature::Match(segment.legacyRva,target,reference,segment.size),"Eidos12 accepts whole verified segment");
        Check(GameSignature::MatchAddress(0x400000+segment.targetRva,target,reference,segment.size),"Eidos12 accepts verified actual address");
        Check(!GameSignature::Match(segment.legacyRva,target,reference,segment.size+1),"Eidos12 rejects crossing strict segment boundary");
        for(std::size_t i=0;i<segment.size;++i) {
            Check(GameSignature::Byte(segment.legacyRva+i,reference[i])==target[i],"Eidos12 byte translation is exact");
            Check(GameSignature::Byte(segment.legacyRva+i,reference[i]^1)==0x100,"Eidos12 rejects incorrect source byte");
        }
        std::vector<unsigned char> mutation(target,target+segment.size);mutation[segment.size/2]^=1;
        Check(!GameSignature::Match(segment.legacyRva,mutation.data(),reference,segment.size),"Eidos12 rejects mutated target bytes");
        Check(!GameSignature::MatchAddress(0x400000+segment.targetRva,mutation.data(),reference,segment.size),"Eidos12 rejects mutated actual-address bytes");
        std::vector<unsigned char> wrong(reference,reference+segment.size);wrong[segment.size/2]^=1;
        Check(!GameSignature::Match(segment.legacyRva,target,wrong.data(),segment.size),"Eidos12 rejects incorrect reference bytes");
    }
    Check(!GameSignature::Match(0x600000,legacyRef,legacyRef,sizeof(legacyRef)),"Eidos12 rejects unmapped legacy region");
    Check(!GameSignature::MatchAddress(0xA00000,legacyRef,legacyRef,sizeof(legacyRef)),"Eidos12 rejects unmapped actual region");
    Check(GameSignature::Byte(0x600000,0xA1)==0x100,"Eidos12 rejects unmapped byte");
    Check(GameSignature::Byte(0xE5BE0,0x1A1)==0x100,"Eidos12 rejects nonbyte reference value");
    Check(!GameSignature::Match(0xE5BE0,nullptr,legacyRef,sizeof(legacyRef)),"Eidos12 rejects null actual");
    Check(!GameSignature::Match(0xE5BE0,legacyRef,nullptr,sizeof(legacyRef)),"Eidos12 rejects null reference");
    Check(!GameSignature::Match(0xE5BE0,legacyRef,legacyRef,0),"Eidos12 rejects empty signature");
    const auto& firstEidos=Eidos12SignatureData::Segments[0];
    std::memcpy(pointerFixture,Eidos12SignatureData::Eidos12+firstEidos.offset,firstEidos.size);
    GameAddress::Select(GameProfile::Kind::Eidos12,reinterpret_cast<std::uintptr_t>(pointerFixture)-firstEidos.targetRva);
    Check(GameSignature::MatchPointer(pointerFixture,Eidos12SignatureData::Legacy+firstEidos.offset,firstEidos.size),"Eidos12 pointer derives target RVA from selected base");

    GameAddress::Select(GameProfile::Kind::Unknown,0x400000);
    Check(!GameSignature::Match(0xE5BE0,legacyRef,legacyRef,sizeof(legacyRef)),"unknown profile cannot use legacy fallback");
    Check(GameSignature::Byte(0xE5BE0,0xA1)==0x100,"unknown profile byte rejected");

    // The harmless physical flinch uses these two existing, relocated native
    // entries. A new guard must be covered on every supported EXE profile.
    constexpr unsigned char lookup[]{0x51,0x8B,0x44,0x24,0x08,0x56,0x8B,0xF1,0x50,0x8D,0x4C,0x24,0x08,0x51};
    constexpr unsigned char play[]{0x56,0x57,0x8B,0x7C,0x24,0x0C,0x85,0xFF,0x8B,0xF1,0x75,0x07,0x5F,0x33,0xC0,0x5E};
    for(const auto kind:{GameProfile::Kind::Legacy,GameProfile::Kind::SteamPacked,GameProfile::Kind::Retail10,GameProfile::Kind::Eidos12}){
        GameAddress::Select(kind,0x400000);
        for(unsigned i=0;i<sizeof(lookup);++i)Check(GameSignature::Byte(0x119AE0+i,lookup[i])<256,"named hurt animation guard supported");
        for(unsigned i=0;i<sizeof(play);++i)Check(GameSignature::Byte(0x102A80+i,play[i])<256,"hurt segment guard supported");
        Check(GameAddress::At(0x400000,0x119AE0)&&GameAddress::At(0x400000,0x102A80),"hurt animation addresses mapped");
    }
    GameAddress::Select(previousKind,previousBase);
    std::printf("Game signature tests: %u failure(s).\n",failures);
    return failures?1:0;
}
