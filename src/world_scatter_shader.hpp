#pragma once
#include <cmath>
#include <cstdint>
#include <iterator>
#include <vector>

namespace WorldScatterShader {
// ScatterBillboard.fx expands vegetation corners along view X/Y after the
// world centre is transformed. Correct the corner stage in BOTH colour and
// depth/postfilter passes; every other native instruction stays byte-identical.
inline bool Patch(const std::vector<std::uint32_t>& source,std::vector<std::uint32_t>& output,unsigned* family=nullptr){
    if(family)*family=0;
    output.clear();if(source.empty()||source[0]!=0xfffe0101u)return false;
    std::vector<std::uint32_t> code;
    for(unsigned at=1;at<source.size();){
        if((source[at]&0xffffu)==0xfffeu){
            const auto n=(source[at]>>16)&0x7fffu;if(n>=source.size()-at)return false;at+=n+1;
        }else code.push_back(source[at++]);
    }
    if(code.size()!=155&&code.size()!=160)return false;
    std::uint64_t hash=1469598103934665603ull;
    for(auto word:code)for(unsigned b=0;b<4;++b)hash=(hash^((word>>(8*b))&255u))*1099511628211ull;
    const bool ambient=code.size()==155&&hash==0xa2a667601af829c2ull;
    const bool zpass=code.size()==160&&hash==0x43fdb8f3cf280a19ull;
    if(!ambient&&!zpass)return false;
    // r4..r6/c94..c95 are unused by either exact native program. Preserve native
    // random height, alpha scale and width in r2/r3 (Ambient), r1/r2 (ZPass).
    // Build right = normalize(cross(worldUp, centre - centreEye)) in view space.
    // Looking directly along world-up uses view X to avoid zero/NaN width.
    const std::uint32_t ambientCode[]{
        0x00000005u,0x80080002u,0x80ff0002u,0xa0552010u,0x00000005u,0x80080003u,0x80ff0003u,0x90ff0001u,
        0x00000004u,0x80080003u,0x80ff0002u,0x90ff0001u,0x80ff0003u,0x00000005u,0x80080002u,0x80000001u,
        0xa000001eu,0x00000005u,0x80080002u,0x80ff0002u,0x90ff0001u,0x00000002u,0x80070004u,0x80e40000u,
        0xa0e4005fu,0x00000005u,0x80070005u,0xa0c9005eu,0x80d20004u,0x00000004u,0x80070005u,0xa1d2005eu,
        0x80c90004u,0x80e40005u,0x00000008u,0x80010006u,0x80e40005u,0x80e40005u,0x0000000bu,0x80020006u,
        0x80000006u,0xa0ff005eu,0x00000007u,0x80020006u,0x80550006u,0x00000005u,0x80070005u,0x80e40005u,
        0x80550006u,0x0000000cu,0x80010006u,0x80000006u,0xa0ff005eu,0x00000004u,0x80070005u,0x81e40005u,
        0x80000006u,0x80e40005u,0x00000002u,0x80010005u,0x80000005u,0x80000006u,0x00000004u,0x80070000u,
        0x80e40005u,0x80ff0002u,0x80e40000u,0x00000004u,0x80070000u,0xa0e4005eu,0x80ff0003u,0x80e40000u,
    };
    const std::uint32_t zpassCode[]{
        0x00000005u,0x80080001u,0x80ff0001u,0xa0552010u,0x00000005u,0x80080002u,0x80ff0002u,0x90ff0001u,
        0x00000004u,0x80080002u,0x80ff0001u,0x90ff0001u,0x80ff0002u,0x00000005u,0x80080001u,0x80000001u,
        0xa000001eu,0x00000005u,0x80080001u,0x80ff0001u,0x90ff0001u,0x00000002u,0x80070004u,0x80e40000u,
        0xa0e4005fu,0x00000005u,0x80070005u,0xa0c9005eu,0x80d20004u,0x00000004u,0x80070005u,0xa1d2005eu,
        0x80c90004u,0x80e40005u,0x00000008u,0x80010006u,0x80e40005u,0x80e40005u,0x0000000bu,0x80020006u,
        0x80000006u,0xa0ff005eu,0x00000007u,0x80020006u,0x80550006u,0x00000005u,0x80070005u,0x80e40005u,
        0x80550006u,0x0000000cu,0x80010006u,0x80000006u,0xa0ff005eu,0x00000004u,0x80070005u,0x81e40005u,
        0x80000006u,0x80e40005u,0x00000002u,0x80010005u,0x80000005u,0x80000006u,0x00000004u,0x80070000u,
        0x80e40005u,0x80ff0001u,0x80e40000u,0x00000004u,0x80070000u,0xa0e4005eu,0x80ff0002u,0x80e40000u,
    };
    const unsigned at=ambient?84:70; // verified complete native-stream hashes above
    output.reserve(source.size()+72);output.push_back(source[0]);
    output.insert(output.end(),code.begin(),code.begin()+at);
    if(ambient)output.insert(output.end(),std::begin(ambientCode),std::end(ambientCode));
    else output.insert(output.end(),std::begin(zpassCode),std::end(zpassCode));
    output.insert(output.end(),code.begin()+at+23,code.end());
    if(family)*family=ambient?1u:2u;return true;
}
// The supplied basis is the current render view. The centre location comes
// from its frozen stereo pair, so the two eyes face the SAME vegetation plane.
inline bool Columns(const float basis[9],const float renderEye[3],const float centreEye[3],float columns[8]){
    for(unsigned i=0;i<9;++i)if(!std::isfinite(basis[i]))return false;
    float delta[3]{};
    for(unsigned i=0;i<3;++i){
        if(!std::isfinite(renderEye[i])||!std::isfinite(centreEye[i]))return false;
        delta[i]=renderEye[i]-centreEye[i];
    }
    float next[8]{basis[7],basis[4],basis[1],1e-6f,0,0,0,0};
    const float length=next[0]*next[0]+next[1]*next[1]+next[2]*next[2];
    if(!std::isfinite(length)||std::fabs(length-1)>.01f)return false;
    for(unsigned col=0;col<3;++col)for(unsigned axis=0;axis<3;++axis)
        next[4+col]+=delta[axis]*basis[(2-col)*3+axis];
    for(unsigned i=0;i<8;++i)if(!std::isfinite(next[i]))return false;
    for(unsigned i=0;i<8;++i)columns[i]=next[i];return true;
}
}
