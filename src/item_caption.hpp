#pragma once
#include "game_address.hpp"
#include <cstdint>
#include <cstring>
#include <initializer_list>
namespace ItemCaption {
template<class Read> bool Get(std::uintptr_t exe,int type,wchar_t (&out)[64],Read read){
    out[0]=0;if(type<0||type>0x200)return false;
    const wchar_t* custom=nullptr;
    switch(type){case 2:case 3:custom=L"Silverballer";break;case 4:custom=L"W2000";break;case 5:custom=L"SMG Tactical";break;case 6:custom=L"M4";break;case 7:custom=L"SP12";break;}
    if(custom){unsigned i=0;while(custom[i]&&i<63){out[i]=custom[i];++i;}out[i]=0;return true;}
    for(unsigned i=0;i<512;++i){std::uint32_t id=0,address=0;
        if(!read(GameAddress::At(exe,0x4031E0)+i*8,id)||!read(GameAddress::At(exe,0x4031E4)+i*8,address)||id>0x200||address<exe||address>GameAddress::At(exe,0x500000))return false;
        if(id!=static_cast<unsigned>(type))continue;
        char name[96]{};unsigned length=0;
        for(;length<95;++length){if(!read(address+length,name[length]))return false;if(!name[length])break;if(name[length]<32||name[length]>126)return false;}
        if(length==95)return false;
        const char* start=name;for(const char* prefix:{"Gun_","Rifle_","SniperRifle_","SMG_","CC_","Item_","Equip_","Container_","Food_","Scope_"}){
            const auto n=std::strlen(prefix);if(!std::strncmp(start,prefix,n)){start+=n;break;}}
        length=static_cast<unsigned>(std::strlen(start));
        if(length>3&&start[length-3]=='_'&&start[length-2]>='0'&&start[length-2]<='9'&&start[length-1]>='0'&&start[length-1]<='9')length-=3;
        if(length>63)length=63;for(unsigned j=0;j<length;++j)out[j]=start[j]=='_'?L' ':static_cast<unsigned char>(start[j]);out[length]=0;return length!=0;
    }return false;
}
}
