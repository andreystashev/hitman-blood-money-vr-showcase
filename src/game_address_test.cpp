#include "game_address.hpp"
#include <cassert>
#include <initializer_list>
#include <limits>

int main(){
    using namespace GameAddress;
    using Kind=GameProfile::Kind;
    assert(SelectedKind()==Kind::Legacy&&!IsSteam());
    for(const std::uintptr_t rva:{std::uintptr_t(0),std::uintptr_t(0x104D),std::uintptr_t(0x39DE0),
            std::uintptr_t(0x42083C),std::numeric_limits<std::uintptr_t>::max()})
        assert(Translate(Kind::Legacy,rva)==rva);
    assert(Translate(Kind::SteamPacked,0x39DE0)==0x39E30);
    assert(Translate(Kind::SteamPacked,0x33540)==0x335B0);
    assert(Translate(Kind::SteamPacked,0x88F00)==0x88D10);
    assert(Translate(Kind::SteamPacked,0x18E150)==0x18D8E0);
    assert(Translate(Kind::SteamPacked,0xE5BE0)==0xE5110);
    assert(Translate(Kind::SteamPacked,0x1DF0F0)==0x1DE990);
    assert(Translate(Kind::SteamPacked,0x26D570)==0x26D7B0);
    assert(Translate(Kind::SteamPacked,0x1DF19A)==0x1DEA3A);
    assert(Translate(Kind::SteamPacked,0x390E8C)==0x38FE8C);
    assert(Translate(Kind::SteamPacked,0x38D99C)==0x38C99C);
    assert(Translate(Kind::SteamPacked,0x42083C)==0x41F83C);
    assert(Translate(Kind::SteamPacked,0x420820)==0x41F820);
    assert(Translate(Kind::SteamPacked,0x4BA0C0)==0x4B90C0);
    assert(Translate(Kind::SteamPacked,0x4C3E08)==0x4C2E08);
    assert(Translate(Kind::SteamPacked,0x59BF2C)==0x59A92C);
    assert(Translate(Kind::SteamPacked,0x3FE568)==0x3FD570);
    assert(Translate(Kind::SteamPacked,0x3F3228)==0x3F2228);
    assert(Translate(Kind::SteamPacked,0x5A34C4)==0x5A1EC4);
    // These are explicit conservative range bounds, not native entry proofs.
    assert(Translate(Kind::SteamPacked,0x1DF000)==0x1DE880);
    assert(Translate(Kind::SteamPacked,0x340000)==0x33F000);
    assert(Translate(Kind::SteamPacked,0x410000)==0x40F000);
    assert(Translate(Kind::SteamPacked,0x500000)==0x4FF000);
    assert(Translate(Kind::SteamPacked,0x5C0000)==0x5C8000);
    assert(Translate(Kind::SteamPacked,0x600000)==0x600000);
    assert(!Translate(Kind::SteamPacked,0x5C7000));
    assert(!Translate(Kind::Unknown,0x39DE0));
    assert(Translate(Kind::Retail10,0x33540)==0x33500);
    assert(Translate(Kind::Retail10,0x88F00)==0x88ED0);
    assert(Translate(Kind::Retail10,0x68CA0)==0x68D40);
    assert(Translate(Kind::Retail10,0x18E150)==0x18D620);
    assert(Translate(Kind::Retail10,0x420820)==0x41F820);
    assert(!Translate(Kind::Retail10,std::numeric_limits<std::uintptr_t>::max()));
    assert(!Translate(Kind::Retail10,0x700001));
    assert(Translate(Kind::Eidos12,0x33540)==0x33550);
    assert(Translate(Kind::Eidos12,0x68CA0)==0x68CD0);
    assert(Translate(Kind::Eidos12,0x88F00)==0x88F30);
    assert(Translate(Kind::Eidos12,0x18E150)==0x18E3F0);
    assert(Translate(Kind::Eidos12,0x420820)==0x420820);
    assert(Translate(Kind::Eidos12,0x42083C)==0x42083C);
    assert(Translate(Kind::Eidos12,0x1DF2A8)==0x1DF548);
    assert(!Translate(Kind::Eidos12,0x700001));
    assert(!Translate(Kind::Eidos12,std::numeric_limits<std::uintptr_t>::max()));
    // A verified half-open interval does not authorize the unmatched gap.
    assert(Translate(Kind::SteamPacked,0x1074)==0x1074);
    assert(!Translate(Kind::SteamPacked,0x1075));
    assert(!Translate(Kind::SteamPacked,0x10AC));
    assert(Translate(Kind::SteamPacked,0x10AD)==0x10AD);
    for(std::size_t i=1;i<sizeof(SteamAddressMap::Points)/sizeof(SteamAddressMap::Points[0]);++i)
        assert(SteamAddressMap::Points[i-1].legacyRva<SteamAddressMap::Points[i].legacyRva);
    for(std::size_t i=1;i<sizeof(SteamAddressMap::Intervals)/sizeof(SteamAddressMap::Intervals[0]);++i)
        assert(SteamAddressMap::Intervals[i-1].end<=SteamAddressMap::Intervals[i].begin);
    for(std::size_t i=1;i<sizeof(Retail10AddressMap::Points)/sizeof(Retail10AddressMap::Points[0]);++i)
        assert(Retail10AddressMap::Points[i-1].legacyRva<Retail10AddressMap::Points[i].legacyRva);
    for(std::size_t i=1;i<sizeof(Retail10AddressMap::Intervals)/sizeof(Retail10AddressMap::Intervals[0]);++i)
        assert(Retail10AddressMap::Intervals[i-1].end<=Retail10AddressMap::Intervals[i].begin);

    const auto previousKind=SelectedKind();const auto previousBase=SelectedBase();
    for(std::size_t i=1;i<sizeof(Eidos12AddressMap::Points)/sizeof(Eidos12AddressMap::Points[0]);++i)
        assert(Eidos12AddressMap::Points[i-1].legacyRva<Eidos12AddressMap::Points[i].legacyRva);
    for(std::size_t i=1;i<sizeof(Eidos12AddressMap::Intervals)/sizeof(Eidos12AddressMap::Intervals[0]);++i)
        assert(Eidos12AddressMap::Intervals[i-1].end<=Eidos12AddressMap::Intervals[i].begin);
    Select(Kind::Eidos12,0x400000);
    assert(IsEidos12()&&IsRemapped()&&!IsRetail10()&&!IsSteam());
    assert(At(0x400000,0x33540)==0x433550);
    assert(At(0x500000,0x33540)==0x533540);
    const std::uintptr_t eidosRequired[]{0x33540,0x68CA0,0x42083C};
    assert(ReadyInventory(eidosRequired,3));
    assert(!ReadyInventory(Kind::Eidos12,nullptr,1));
    Select(Kind::SteamPacked,0x400000);
    assert(IsSteam()&&SelectedKind()==Kind::SteamPacked&&SelectedBase()==0x400000);
    assert(At(0x400000,0x39DE0)==0x439E30);
    assert(!At(0x400000,0x5C7000));
    assert(At(0x500000,0x39DE0)==0x539DE0);
    // Pure translation must not change the currently selected module profile.
    assert(Translate(Kind::Legacy,0x39DE0)==0x39DE0&&IsSteam());
    const std::uintptr_t required[]{0x39DE0,0x42083C,0x390E8C};std::uintptr_t missing=123;
    assert(ReadyInventory(required,3,&missing)&&missing==0);
    const std::uintptr_t incomplete[]{0x39DE0,0x5C7000,0x42083C};
    assert(!ReadyInventory(incomplete,3,&missing)&&missing==0x5C7000);
    assert(ReadyInventory(Kind::Legacy,incomplete,3,&missing)&&missing==0);
    assert(!ReadyInventory(Kind::Unknown,required,3,&missing));
    assert(!ReadyInventory(Kind::SteamPacked,nullptr,1,&missing));
    Select(Kind::Retail10,0x400000);
    assert(IsRetail10()&&IsRemapped()&&!IsSteam());
    assert(At(0x400000,0x33540)==0x433500);
    assert(At(0x500000,0x33540)==0x533540);
    assert(ReadyInventory(required,3,&missing)&&missing==0);
    const std::uintptr_t unknownRetail[]{0x33540,0x700001};
    assert(!ReadyInventory(unknownRetail,2,&missing)&&missing==0x700001);
    assert(!ReadyInventory(Kind::Retail10,nullptr,1,&missing));
    Select(previousKind,previousBase);
    assert(SelectedKind()==previousKind&&SelectedBase()==previousBase&&!IsSteam());
    assert(At(0x400000,0x39DE0)==0x439DE0);
    assert(!At(std::numeric_limits<std::uintptr_t>::max(),1));
    std::puts("Game addresses: explicit Steam code/data identities, verified interval edges, gap rejection, bound semantics and per-module selection PASS");
}
