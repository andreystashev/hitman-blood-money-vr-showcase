#pragma once
#include "game_address.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace WorldBillboard {
// Native 477AB0 obtains even its axis-locked modes (1/2/4) from camera
// axes. All nonzero kind-8 modes need a world-facing basis for vegetation;
// mode zero is ordinary authored geometry and must retain its transform.
inline bool CameraFacing(unsigned kind,unsigned mode) {
    return kind==8&&mode>0&&mode<=7;
}
template<unsigned N> bool Vegetation(const char (&name)[N]) {
    unsigned length=0;while(length<N&&name[length])++length;
    // Material names are not a uniform Plants/Billboard_ namespace. Native
    // mission assets also use All_Level/.../billboard_tree(SUNNY),
    // Backdrop/.../Treeline and Plants/.../PlantBackdrop. Match the category,
    // independent of mission number, case and path separator.
    char normalized[N]{};
    for(unsigned i=0;i<length;++i){const unsigned char c=name[i];
        normalized[i]=c=='\\'?'/':c>='A'&&c<='Z'?char(c+'a'-'A'):char(c);}
    const std::string_view text(normalized,length);
    const auto has=[&](std::string_view word){return text.find(word)!=text.npos;};
    const auto category=[&](std::string_view word){
        for(auto at=text.find(word);at!=text.npos;at=text.find(word,at+1))if(!at||text[at-1]=='/')return true;
        return false;};
    if(category("effects/")||category("particles/")||category("hud/")||category("ui/"))return false;
    if(category("plants/")||category("vegetation/")||category("foliage/"))return true;
    const auto plantWord=[&](std::string_view word){
        for(auto at=text.find(word);at!=text.npos;at=text.find(word,at+1))
            if(!at||text[at-1]<'a'||text[at-1]>'z')return true;
        return false;};
    const bool plant=plantWord("tree")||plantWord("palm")||plantWord("bush")||plantWord("plant")||plantWord("forest")||plantWord("foliage");
    return plant&&(has("billboard")||category("backdrop/")||category("trees/")||category("bushes/"));
}
// Kind 8's +4 is a primitive ID, NOT a texture ID (it is zero on the real
// palms). Resolve the render object's named material through resource+4/+4.
// Live training palm: Plants/M05/Billboard_Palm_M05_01a, mode 3.
template<class Reader>
bool Candidate(std::uintptr_t exe,std::uintptr_t instance,Reader read) {
    std::uint32_t resource=0,handle=0,primitive=0;
    if(!instance||!read(instance+4,resource)||!resource||!read(resource+8,handle)||!handle)return false;
    if(handle&0x80000000u)primitive=handle&0x7fffffffu;
    else if(!read(GameAddress::At(exe,0x4c3e08)+std::uintptr_t(handle)*4,primitive))return false;
    std::uint16_t kind=0;std::uint8_t flags=0;
    if(!primitive||!read(primitive+2,kind)||kind!=8||!read(primitive+0xd,flags)||
       !CameraFacing(kind,flags&7))return false;
    std::uint32_t material=0,namePointer=0;
    if(!read(resource+4,material)||!material||!read(material+4,namePointer)||!namePointer)return false;
    char name[96]{};
    return read(namePointer,name)&&Vegetation(name);
}
inline bool Upright(const float eye[3],float model[12]) {
    for(unsigned i=0;i<3;++i)if(!std::isfinite(eye[i]))return false;
    for(unsigned i=0;i<12;++i)if(!std::isfinite(model[i]))return false;
    // Face the viewer's LOCATION, not the HMD's forward axis. Projecting
    // camera.forward onto the floor still rotates every palm when looking
    // left/right without moving. Both eyes must use the same centre position.
    float x=model[9]-eye[0],z=model[11]-eye[2],length=std::hypot(x,z);
    if(length<.1f)return false;
    x/=length;z/=length;
    const float next[9]{x,0,z,0,1,0,z,0,-x};
    std::memcpy(model,next,sizeof(next)); // Keep the native object centre.
    return true;
}
}
