#include "game_runtime.hpp"
#include <cassert>
#include <initializer_list>
#include <utility>
#include <vector>

namespace {
struct Memory {
    std::vector<unsigned char> bytes=std::vector<unsigned char>(0x5C8000);
    std::uintptr_t unreadable=0;
    unsigned reads=0;
    GameProfile::Kind kind=GameProfile::Kind::Legacy;
    template<class T>void Put(DWORD rva,const T& value){std::memcpy(bytes.data()+rva,&value,sizeof(value));}
    void Bytes(DWORD rva,const unsigned char* value,std::size_t count){std::memcpy(bytes.data()+rva,value,count);}
    bool Read(std::uintptr_t address,void* output,std::size_t count){
        ++reads;
        if(address<GameRuntime::ImageBase||address==unreadable)return false;
        const auto offset=address-GameRuntime::ImageBase;
        if(offset>bytes.size()||count>bytes.size()-offset)return false;
        std::memcpy(output,bytes.data()+offset,count);return true;
    }
    auto Reader(){return [this](auto address,void* output,std::size_t count){return Read(address,output,count);};}
    void Header(const GameProfile::Profile& profile){
        kind=profile.kind;
        IMAGE_DOS_HEADER dos{};dos.e_magic=IMAGE_DOS_SIGNATURE;dos.e_lfanew=0x100;Put(0,dos);
        IMAGE_NT_HEADERS32 nt{};nt.Signature=IMAGE_NT_SIGNATURE;nt.FileHeader.Machine=IMAGE_FILE_MACHINE_I386;
        nt.FileHeader.TimeDateStamp=profile.timestamp;nt.OptionalHeader.Magic=IMAGE_NT_OPTIONAL_HDR32_MAGIC;
        nt.OptionalHeader.ImageBase=0x400000;nt.OptionalHeader.SizeOfImage=profile.imageSize;Put(0x100,nt);
    }
    void NativeLayout(){
        for(const auto word:std::initializer_list<std::pair<DWORD,DWORD>>{
                {0x38DA08,0x5DF0F0},{0x390F74,0x5EB2C0},{0x3A13B4,0x66D570},
                {0x3829B4,0x580410},{0x381D24,0x573AD0},{0x3A1488,0x66BF30},{0x3A13A8,0x66DA80}})
            Put(static_cast<DWORD>(GameAddress::Translate(kind,word.first)),static_cast<DWORD>(GameRuntime::ImageBase+GameAddress::Translate(kind,word.second-GameRuntime::ImageBase)));
        const unsigned char modes[]{0x9A,0xF1,0x5D,0,0xA5,0xF1,0x5D,0,0xB6,0xF1,0x5D,0,0xC7,0xF1,0x5D,0,
            0xF2,0xF1,0x5D,0,0x1D,0xF2,0x5D,0,0x25,0xF2,0x5D,0,0x33,0xF2,0x5D,0};
        const unsigned char visibility[]{0x8A,0x81,0x4C,0x10,0,0,0x84,0xC0,0x74,0x29,0x8A,0x44,0x24,8,
            0x84,0xC0,0x75,0x10,0x8B,0x54,0x24,4,0x8B,1,0x52,0xFF,0x90,0xEC,0,0};
        const auto table=GameAddress::Translate(kind,0x1DF2A8);
        for(unsigned i=0;i<sizeof(modes)/4;++i){DWORD old=0;std::memcpy(&old,modes+i*4,4);
            Put(static_cast<DWORD>(table+i*4),static_cast<DWORD>(GameRuntime::ImageBase+GameAddress::Translate(kind,old-GameRuntime::ImageBase)));}
        Bytes(static_cast<DWORD>(GameAddress::Translate(kind,0x1EB2CF)),visibility,sizeof(visibility));
    }
    void Flip(DWORD rva){bytes[GameAddress::Translate(kind,rva)]^=1;}
};
}

int main(){
    wchar_t selfPath[32768]{};
    assert(GameRuntime::ProcessPath(GetCurrentProcess(),selfPath)&&selfPath[0]);
    assert(!GameRuntime::ProcessPath(nullptr,selfPath));
    using namespace GameRuntime;
    const auto& legacy=*GameProfile::IdentifyDigest(kSupportedSha256);
    const auto& steam=*GameProfile::IdentifyDigest("b45bf59665f98b6547152218f33a0fe006836290f004960a49c37918f22d2713");
    const auto& retail=*GameProfile::IdentifyDigest("bf5fbd3cff9b7e926a38b0719737a43fc96d42d03cfa618ee3b9ce17aee42d23");
    {
        Memory retailMemory;retailMemory.Header(retail);retailMemory.NativeLayout();
        assert(Probe(retail,retailMemory.Reader()));
        assert(!Probe(legacy,retailMemory.Reader())&&!Probe(steam,retailMemory.Reader()));
        for(const DWORD rva:{0x38DA08u,0x390F74u,0x3A13B4u,0x3829B4u,0x381D24u,
                            0x3A1488u,0x3A13A8u,0x1DF2A8u,0x1EB2CFu}) {
            retailMemory.Flip(rva);
            assert(!Probe(retail,retailMemory.Reader())&&"Retail native anchor corruption must refuse attachment");
            retailMemory.Flip(rva);
        }
        auto wrong=retail;wrong.kind=GameProfile::Kind::SteamPacked;
        assert(!Probe(wrong,retailMemory.Reader()));
    }
    const auto& eidos=*GameProfile::IdentifyDigest("957fe9738a10cdc23c371628f36142e4cda65057f59127e277ebb05c68ded7ae");
    {
        Memory eidosMemory;eidosMemory.Header(eidos);eidosMemory.NativeLayout();
        assert(Probe(eidos,eidosMemory.Reader()));
        assert(!Probe(legacy,eidosMemory.Reader())&&!Probe(steam,eidosMemory.Reader()));
        for(const DWORD rva:{0x38DA08u,0x390F74u,0x3A13B4u,0x3829B4u,0x381D24u,
                            0x3A1488u,0x3A13A8u,0x1DF2A8u,0x1EB2CFu}) {
            eidosMemory.Flip(rva);
            assert(!Probe(eidos,eidosMemory.Reader())&&"Eidos native anchor corruption must refuse attachment");
            eidosMemory.Flip(rva);
        }
        auto wrong=eidos;wrong.kind=GameProfile::Kind::SteamPacked;
        assert(!Probe(wrong,eidosMemory.Reader()));
    }
    const auto& alias=*GameProfile::IdentifyDigest("63ac4d021f6541297ff71b15a2cb40cfdcffecdec4c1adc71dbbc20aa28a17a4");
    {Memory m;m.Header(alias);m.NativeLayout();assert(Probe(alias,m.Reader()));assert(!Probe(legacy,m.Reader()));}
    Memory memory;Failure failure{};
    memory.Header(steam);
    assert(!Probe(steam,memory.Reader(),&failure));
    assert(failure.rva==0x38DA08&&!std::strcmp(failure.reason,"anchor_word_mismatch"));
    memory.NativeLayout();assert(Probe(steam,memory.Reader(),&failure));
    assert(!std::strcmp(failure.reason,"ready"));
    memory.Header(legacy);memory.NativeLayout();assert(Probe(legacy,memory.Reader()));
    assert(!Probe(steam,memory.Reader(),&failure)&&!std::strcmp(failure.reason,"pe_profile_mismatch"));
    memory.Header(steam);memory.NativeLayout();
    for(const DWORD rva:{0x38DA08u,0x390F74u,0x3A13B4u,0x3829B4u,0x381D24u,0x3A1488u,0x3A13A8u}){
        memory.Flip(rva);assert(!Probe(steam,memory.Reader(),&failure)&&failure.rva==rva);
        memory.Flip(rva);
    }
    for(const DWORD rva:{0x1DF2A8u,0x1EB2CFu}){
        memory.Flip(rva);assert(!Probe(steam,memory.Reader(),&failure)&&failure.rva==rva);
        assert(!std::strcmp(failure.reason,rva==0x1DF2A8?"camera_table_mismatch":"anchor_bytes_mismatch"));memory.Flip(rva);
    }
    memory.unreadable=ImageBase;assert(!Probe(steam,memory.Reader(),&failure)&&!std::strcmp(failure.reason,"dos_unreadable"));
    memory.unreadable=ImageBase+0x100;assert(!Probe(steam,memory.Reader(),&failure)&&!std::strcmp(failure.reason,"pe_unreadable"));
    memory.unreadable=ImageBase+GameAddress::Translate(steam.kind,0x381D24);assert(!Probe(steam,memory.Reader(),&failure)&&failure.rva==0x381D24);
    memory.unreadable=0;
    IMAGE_DOS_HEADER bad{};bad.e_magic=IMAGE_DOS_SIGNATURE;bad.e_lfanew=-1;memory.Put(0,bad);
    assert(!Probe(steam,memory.Reader(),&failure)&&!std::strcmp(failure.reason,"dos_header_mismatch"));
    bad.e_lfanew=0x100001;memory.Put(0,bad);assert(!Probe(steam,memory.Reader()));
    memory.Header(steam);memory.bytes[0]=0;assert(!Probe(steam,memory.Reader()));memory.Header(steam);
    auto unknown=steam;unknown.kind=GameProfile::Kind::Unknown;
    assert(!Probe(unknown,memory.Reader(),&failure)&&!std::strcmp(failure.reason,"unknown_profile"));
    // Earlier DLLs can patch native entries without invalidating the immutable
    // layout gate. Their actual entry-prefix checks remain their responsibility.
    for(const DWORD rva:{0x1DF0F0u,0x1EB2C0u,0x18E150u}){
        const unsigned char jump[]{0xE9,0x78,0x56,0x34,0x12};memory.Bytes(static_cast<DWORD>(GameAddress::Translate(steam.kind,rva)),jump,sizeof(jump));
    }
    assert(Probe(steam,memory.Reader()));

    DWORD tick=0;unsigned pauses=0;
    auto clock=[&](){return tick;};auto alive=[](){return true;};
    auto pause=[&](DWORD milliseconds){assert(milliseconds>0&&milliseconds<=25);tick+=milliseconds;++pauses;};
    assert(Poll(steam,0,memory.Reader(),clock,alive,pause,&failure)&&pauses==0);
    memory.Flip(0x38DA08);
    assert(!Poll(steam,55,memory.Reader(),clock,alive,pause,&failure));
    assert(tick==55&&pauses==3&&failure.rva==0x38DA08&&!failure.exited);
    tick=0;pauses=0;assert(!Poll(steam,0,memory.Reader(),clock,alive,pause,&failure)&&pauses==0);
    const auto reads=memory.reads;
    assert(!Poll(steam,100,memory.Reader(),clock,[](){return false;},pause,&failure));
    assert(failure.exited&&memory.reads==reads&&pauses==0);
    tick=0;pauses=0;
    assert(!Poll(steam,100,memory.Reader(),clock,[&](){return tick<25;},pause,&failure));
    assert(tick==25&&pauses==1&&failure.exited);
    tick=0;pauses=0;
    const auto finishUnpacking=[&](DWORD milliseconds){pause(milliseconds);if(tick>=50)memory.NativeLayout();};
    assert(Poll(steam,55,memory.Reader(),clock,alive,finishUnpacking,&failure));
    assert(tick==50&&pauses==2&&!failure.exited);
    memory.Flip(0x38DA08);tick=0xFFFFFFF0u;pauses=0;
    const auto wrapFinish=[&](DWORD milliseconds){pause(milliseconds);if(pauses==2)memory.NativeLayout();};
    assert(Poll(steam,55,memory.Reader(),clock,alive,wrapFinish,&failure));
    assert(tick==34&&pauses==2);
    std::puts("Game runtime: bound PE identity, immutable native ABI anchors, packed/unreadable rejection, safe hook coexistence and bounded unpack polling PASS");
}
