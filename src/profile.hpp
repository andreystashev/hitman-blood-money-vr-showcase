#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <cstdio>
#include <cstring>
constexpr const char* kSupportedSha256="c83423b8b5003297869bc1f2cca73ca4336caedd3cd45a3867ab205406dafa8d";
namespace GameProfile {
enum class Kind { Unknown, Legacy, SteamPacked, Retail10, Eidos12 };
struct Profile {
    Kind kind;
    const char* name;
    const char* sha256;
    DWORD timestamp,imageSize;
};
inline constexpr Profile Profiles[]{
    {Kind::Legacy,"legacy",kSupportedSha256,0x4492B845,0x5C0000},
    {Kind::SteamPacked,"steam-packed","b45bf59665f98b6547152218f33a0fe006836290f004960a49c37918f22d2713",0x447EF98A,0x5C8000},
    {Kind::Retail10,"retail-1.0","bf5fbd3cff9b7e926a38b0719737a43fc96d42d03cfa618ee3b9ce17aee42d23",0x445E87C7,0xF5A000},
    {Kind::Legacy,"eidos-legacy-packed","63ac4d021f6541297ff71b15a2cb40cfdcffecdec4c1adc71dbbc20aa28a17a4",0x4492B845,0xA051D1},
    {Kind::Eidos12,"eidos-12-layout","957fe9738a10cdc23c371628f36142e4cda65057f59127e277ebb05c68ded7ae",0x44B632D9,0x5C0000}
};
// Disk identity selects a known distribution, not an unpacked native ABI.
// Native adapters must still validate their live layout and entry signatures.
inline const Profile* IdentifyDigest(const char* digest) {
    if(!digest||std::strlen(digest)!=64)return nullptr;
    char normalized[65]{};
    for(unsigned i=0;i<64;++i){
        const char c=digest[i];
        if(c>='0'&&c<='9')normalized[i]=c;
        else if(c>='a'&&c<='f')normalized[i]=c;
        else if(c>='A'&&c<='F')normalized[i]=char(c-'A'+'a');
        else return nullptr;
    }
    for(const auto& profile:Profiles)if(!std::strcmp(normalized,profile.sha256))return &profile;
    return nullptr;
}
inline bool SupportedHash(const char* digest) { return IdentifyDigest(digest)!=nullptr; }
inline bool HeaderMatches(const IMAGE_NT_HEADERS32& header,const Profile* selected=nullptr) {
    if(header.Signature!=IMAGE_NT_SIGNATURE||header.FileHeader.Machine!=IMAGE_FILE_MACHINE_I386||
       header.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR32_MAGIC||header.OptionalHeader.ImageBase!=0x400000)return false;
    for(const auto& profile:Profiles){
        if(selected&&(selected->kind!=profile.kind||selected->timestamp!=profile.timestamp||
            selected->imageSize!=profile.imageSize||!selected->sha256||std::strcmp(selected->sha256,profile.sha256)))continue;
        if(header.FileHeader.TimeDateStamp==profile.timestamp&&header.OptionalHeader.SizeOfImage==profile.imageSize)return true;
    }
    return false;
}
} // namespace GameProfile
inline bool HashFile(const wchar_t* path, char out[65]) {
    HANDLE f=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if(f==INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE alg=nullptr; BCRYPT_HASH_HANDLE hash=nullptr;
    bool ok=BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
    if(ok) ok=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)>=0;
    unsigned char buf[65536], digest[32]; DWORD n=0;
    while(ok) {
        if(!ReadFile(f,buf,sizeof(buf),&n,nullptr)){ok=false;break;}
        if(!n)break;
        ok=BCryptHashData(hash,buf,n,0)>=0;
    }
    if(ok)ok=BCryptFinishHash(hash,digest,sizeof(digest),0)>=0;
    if(hash)BCryptDestroyHash(hash); if(alg)BCryptCloseAlgorithmProvider(alg,0); CloseHandle(f);
    if(ok)for(int i=0;i<32;++i)std::sprintf(out+i*2,"%02x",digest[i]);
    return ok;
}
