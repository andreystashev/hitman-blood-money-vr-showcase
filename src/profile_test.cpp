#include "profile.hpp"
#include <cassert>
#include <string>

namespace {
IMAGE_NT_HEADERS32 Header(const GameProfile::Profile& profile) {
    IMAGE_NT_HEADERS32 header{};
    header.Signature=IMAGE_NT_SIGNATURE;
    header.FileHeader.Machine=IMAGE_FILE_MACHINE_I386;
    header.FileHeader.TimeDateStamp=profile.timestamp;
    header.OptionalHeader.Magic=IMAGE_NT_OPTIONAL_HDR32_MAGIC;
    header.OptionalHeader.ImageBase=0x400000;
    header.OptionalHeader.SizeOfImage=profile.imageSize;
    return header;
}
}

int main() {
    using namespace GameProfile;
    const auto legacy=IdentifyDigest(kSupportedSha256);
    const auto steam=IdentifyDigest("b45bf59665f98b6547152218f33a0fe006836290f004960a49c37918f22d2713");
    const auto retail=IdentifyDigest("bf5fbd3cff9b7e926a38b0719737a43fc96d42d03cfa618ee3b9ce17aee42d23");
    assert(legacy&&legacy->kind==Kind::Legacy);
    assert(steam&&steam->kind==Kind::SteamPacked);
    assert(legacy!=steam);
    assert(retail&&retail->kind==Kind::Retail10&&retail!=steam&&retail!=legacy);
    const auto alias=IdentifyDigest("63ac4d021f6541297ff71b15a2cb40cfdcffecdec4c1adc71dbbc20aa28a17a4");
    const auto eidos=IdentifyDigest("957fe9738a10cdc23c371628f36142e4cda65057f59127e277ebb05c68ded7ae");
    assert(alias&&alias->kind==Kind::Legacy&&alias!=legacy&&alias->imageSize==0xA051D1);
    assert(eidos&&eidos->kind==Kind::Eidos12&&eidos->timestamp==0x44B632D9);
    assert(!SupportedHash("4ab1b52098dfe89836f9bcce9a20c34fcf2db23b9ed93094c1fa1e1b7f06f478"));
    for(const auto& expected:Profiles) {
        const auto header=Header(expected);
        assert(HeaderMatches(header)&&HeaderMatches(header,&expected));
        for(const auto& other:Profiles)
            assert(HeaderMatches(header,&other)==(&expected==&other));
        auto changed=header;changed.OptionalHeader.SizeOfImage^=0x1000;
        assert(!HeaderMatches(changed,&expected));
        changed=header;changed.FileHeader.TimeDateStamp^=1;
        assert(!HeaderMatches(changed,&expected));
    }
    std::string upper=steam->sha256;
    for(auto& c:upper)if(c>='a'&&c<='f')c=char(c-'a'+'A');
    assert(IdentifyDigest(upper.c_str())==steam);
    assert(!IdentifyDigest(nullptr)&&!SupportedHash("")&&!SupportedHash("c834"));
    assert(!SupportedHash(std::string(64,'0').c_str()));
    auto malformed=std::string(legacy->sha256);
    malformed[4]='g';assert(!SupportedHash(malformed.c_str()));
    malformed=legacy->sha256;malformed[10]=' ';assert(!SupportedHash(malformed.c_str()));
    assert(!SupportedHash((std::string(legacy->sha256)+"0").c_str()));
    assert(!SupportedHash((" "+std::string(legacy->sha256)).c_str()));

    const auto legacyHeader=Header(*legacy),steamHeader=Header(*steam);
    assert(HeaderMatches(legacyHeader)&&HeaderMatches(steamHeader));
    assert(HeaderMatches(legacyHeader,legacy)&&HeaderMatches(steamHeader,steam));
    assert(!HeaderMatches(legacyHeader,steam)&&!HeaderMatches(steamHeader,legacy));
    auto bad=legacyHeader;bad.FileHeader.TimeDateStamp=steam->timestamp;assert(!HeaderMatches(bad));
    bad=legacyHeader;bad.OptionalHeader.SizeOfImage=steam->imageSize;assert(!HeaderMatches(bad));
    bad=legacyHeader;bad.FileHeader.TimeDateStamp=0;assert(!HeaderMatches(bad));
    bad=steamHeader;bad.OptionalHeader.SizeOfImage+=0x1000;assert(!HeaderMatches(bad));
    bad=legacyHeader;bad.Signature=0;assert(!HeaderMatches(bad));
    bad=legacyHeader;bad.FileHeader.Machine=IMAGE_FILE_MACHINE_AMD64;assert(!HeaderMatches(bad));
    bad=legacyHeader;bad.OptionalHeader.Magic=IMAGE_NT_OPTIONAL_HDR64_MAGIC;assert(!HeaderMatches(bad));
    bad=steamHeader;bad.OptionalHeader.ImageBase=0x500000;assert(!HeaderMatches(bad));
    Profile unknown{Kind::Unknown,"unknown",legacy->sha256,legacy->timestamp,legacy->imageSize};
    assert(!HeaderMatches(legacyHeader,&unknown));
    auto forged=*steam;forged.timestamp=legacy->timestamp;assert(!HeaderMatches(legacyHeader,&forged));
    forged=*legacy;forged.sha256=steam->sha256;assert(!HeaderMatches(legacyHeader,&forged));
    forged=*legacy;forged.sha256=nullptr;assert(!HeaderMatches(legacyHeader,&forged));
    std::puts("Game profiles: exact legacy/Steam/retail disk identity, malformed/unknown rejection, paired PE metadata and selected-profile guards PASS");
}
