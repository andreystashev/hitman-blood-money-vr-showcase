#pragma once
#include <cstdint>
#include <iterator>
#include <vector>
namespace PickupOutlineShader {
struct Program {std::vector<std::uint32_t> words;unsigned constant=0;};
inline unsigned Type(std::uint32_t t){return ((t>>28)&7)|((t>>8)&24);}
// Retain all native position calculations, redirect oPos to a spare temporary,
// then shift X/Y by offset*W. No assumptions about material matrix registers.
inline bool Patch(const std::vector<std::uint32_t>& source,unsigned caps,Program& output){
    output={};if(source.size()<4||(source[0]!=0xfffe0101u&&source[0]!=0xfffe0200u&&source[0]!=0xfffe0300u))return false;
    const bool v3=source[0]==0xfffe0300u,v2=v3||source[0]==0xfffe0200u;
    const unsigned tempLimit=v3?32:12;
    bool temps[32]{},constants[256]{};std::vector<unsigned> positions;
    unsigned at=1,instructions=0,positionRegister=v3?32:0;bool ended=false;
    while(at<source.size()){
        const auto token=source[at],op=token&0xffff;
        if(op==0xffff){ended=at+1==source.size();break;}
        if(op==0xfffe){const auto n=(token>>16)&0x7fff;if(n>=source.size()-at)return false;at+=n+1;continue;}
        if(op==25||op==26||op==28||op==30||(token&0x10000000))return false;
        unsigned n=v2?(token>>24)&15:0;
        if(!v2){
            if(op==0)n=0;
            else if(op==1||(op>=6&&op<=7)||(op>=14&&op<=16)||op==19||op==35||op==36)n=2;
            else if(op==4||op==18||op==34||op==37)n=4;
            else if((op>=2&&op<=24)||op==32||op==33)n=3;
            else if(op==31)n=2;
            else if(op==81)n=5;
            else return false;
        }
        if((!n&&op!=0)||n>=source.size()-at)return false;
        if(v3&&op==31&&(source[at+1]&0x000f001f)==0&&Type(source[at+2])==6)positionRegister=source[at+2]&0x7ff;
        for(unsigned p=op==31?2:1;p<=n;++p){
            if(op==81&&p>1)break;
            const auto parameter=source[at+p];if(!(parameter&0x80000000u))continue;
            if(parameter&0x2000u)return false;
            const auto type=Type(parameter),index=parameter&0x7ff;
            if(type==0){if(index>=tempLimit)return false;temps[index]=true;}
            if(type==2){if(index>=256)return false;constants[index]=true;
                if(op>=20&&op<=24)for(unsigned i=index;i<index+4&&i<256;++i)constants[i]=true;}
            if(p==1&&op!=31&&type==(v3?6u:4u)&&index==positionRegister)positions.push_back(at+p);
        }
        ++instructions;at+=n+1;
    }
    if(!ended||positions.empty()||instructions+2>(v3?512u:v2?256u:128u))return false;
    unsigned temp=tempLimit;for(unsigned i=tempLimit;i--;)if(!temps[i]){temp=i;break;}
    unsigned constant=256;const auto limit=caps<(v2?256u:96u)?caps:(v2?256u:96u);
    for(unsigned i=limit;i--;)if(!constants[i]){constant=i;break;}
    if(temp==tempLimit||constant==256)return false;
    output.words=source;output.words.pop_back();output.constant=constant;
    for(auto i:positions)output.words[i]=(output.words[i]&~0x70001fffu)|temp;
    const auto outputType=v3?0xe0000000u:0xc0000000u;
    const std::uint32_t tail[]{(v2?0x04000000u:0)|4u,outputType|0x00030000u|positionRegister,0x80ff0000u|temp,0xa0e40000u|constant,0x80e40000u|temp,
        (v2?0x02000000u:0)|1u,outputType|0x000c0000u|positionRegister,0x80e40000u|temp,0x0000ffffu};
    output.words.insert(output.words.end(),std::begin(tail),std::end(tail));return true;
}
}
