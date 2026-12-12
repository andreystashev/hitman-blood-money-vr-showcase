#pragma once
#include <cstdint>
#include <vector>
#include <iterator>
#include <cmath>
#include "world_sprite.hpp"
namespace WorldSpriteShader {
// The game's SpriteBox shader interpolates the world centre, projects it,
// then adds square corners directly in clip X/Y. That last step follows roll.
// Identify its entire instruction stream, excluding optional CTAB comments.
inline bool Patch(const std::vector<std::uint32_t>& source,std::vector<std::uint32_t>& output){
    output.clear();if(source.empty()||source[0]!=0xfffe0101u)return false;
    std::vector<std::uint32_t> code;
    for(unsigned at=1;at<source.size();){
        if((source[at]&0xffffu)==0xfffeu){
            const auto n=(source[at]>>16)&0x7fffu;if(n>=source.size()-at)return false;at+=n+1;
        }else code.push_back(source[at++]);
    }
    if(code.size()!=170)return false;
    std::uint64_t hash=1469598103934665603ull;
    for(auto word:code)for(unsigned b=0;b<4;++b)hash=(hash^((word>>(8*b))&255u))*1099511628211ull;
    if(hash!=0xd746f36288c3b354ull)return false;
    // Only r0..r3 and c0..c18 are used by this exact native program.
    // Rotate just the offset, keeping the projected centre, Z/W, fog and UV.
    const std::uint32_t native[]{4,0xc0030000,0x80e40001,0xa0e40010,0x80e40002};
    const std::uint32_t replacement[]{
        5,0x8003000a,0x80e40001,0xa0e40010, // mul r10.xy,r1,c16
        5,0x8003000b,0x8000000a,0xa0e4005e, // mul r11.xy,r10.x,c94
        4,0x8003000b,0x8055000a,0xa0e4005f,0x80e4000b, // mad r11.xy,r10.y,c95,r11
        2,0xc0030000,0x80e4000b,0x80e40002}; // add oPos.xy,r11,r2
    unsigned found=0;output.push_back(source[0]);
    for(unsigned at=0;at<code.size();){
        bool match=at+5<=code.size();
        for(unsigned i=0;match&&i<5;++i)match=code[at+i]==native[i];
        if(match){output.insert(output.end(),std::begin(replacement),std::end(replacement));at+=5;++found;}
        else output.push_back(code[at++]);
    }
    if(found!=1){output.clear();return false;}return true;
}
inline bool Columns(const float basis[9],const float fov[4],float columns[8]){
    WorldSprite::Rotation roll;
    float inverse[9]{0,0,0,basis[7],basis[4],basis[1],0,0,0};
    if(!roll.FromInverse(inverse)||!roll.active)return false;
    for(unsigned i=0;i<4;++i)if(!std::isfinite(fov[i])||fov[i]<=.05f||fov[i]>5)return false;
    const float ratio=(fov[2]+fov[3])/(fov[0]+fov[1]); // projection X scale / Y scale
    const float next[8]={roll.upY,-roll.upX/ratio,0,0,roll.upX*ratio,roll.upY,0,0};
    for(unsigned i=0;i<8;++i)columns[i]=next[i];return true;
}
}
