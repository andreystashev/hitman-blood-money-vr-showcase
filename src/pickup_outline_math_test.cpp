#include "pickup_outline_math.hpp"
#include "pickup_outline_shader.hpp"
#include "pickup_outline_native.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
#include <map>
int main(){
    std::map<std::uintptr_t,std::uint32_t> memory{{0x1008,0x2000},{0x2060,0x3000},{0x3004,0x2000}};
    const auto read=[&](std::uintptr_t address,std::uint32_t& value){const auto at=memory.find(address);if(at==memory.end())return false;value=at->second;return true;};
    assert(PickupOutlineNative::Source(0x1000,read)==0x3000);
    memory[0x3004]=0x4000;assert(!PickupOutlineNative::Source(0x1000,read));memory[0x3004]=0x2000;
    assert(!PickupOutlineNative::Source(0x9000,read));
    const std::uint32_t targets[]{0x5000,0};memory[0x2050]=0x4000;memory[0x4060]=0x5000;memory[0x5004]=0x4000;
    assert(PickupOutlineNative::Match(0x1000,targets,read)==0x5000);
    memory[0x4060]=0x6000;assert(!PickupOutlineNative::Match(0x1000,targets,read));
    memory[0x4050]=0x2000;assert(!PickupOutlineNative::Match(0x1000,targets,read)); // Bounded cyclic hierarchy.
    memory[0x2060]=0x6000;memory[0x2050]=0;memory[0x6004]=0x2000;memory[0x6090]=0x940;memory[0x5050]=0x940;
    const std::uint32_t ammoTargets[]{0x9000,0x5000};
    // A gun using the same ammo template at +90 is a separate draw owner.
    assert(!PickupOutlineNative::Match(0x1000,ammoTargets,read));
    {PickupOutlineNative::Scope outer(0x3000);{PickupOutlineNative::Scope inner(0);assert(!PickupOutlineNative::object);}assert(PickupOutlineNative::object==0x3000);}assert(!PickupOutlineNative::object);
    const std::vector<std::uint32_t> native{0xfffe0101,0x1f,0x80000000,0x900f0000,
        0x9,0xc0010000,0x90e40000,0xa0e40008,0x9,0xc0020000,0x90e40000,0xa0e40009,
        0x9,0xc0040000,0x90e40000,0xa0e4000a,0x9,0xc0080000,0x90e40000,0xa0e4000b,0xffff};
    PickupOutlineShader::Program program;assert(PickupOutlineShader::Patch(native,256,program)&&program.constant==95);
    assert(program.words[5]==0x8001000b&&program.words[9]==0x8002000b); // oPos -> unused r11.
    auto truncated=native;truncated.pop_back();assert(!PickupOutlineShader::Patch(truncated,256,program));
    auto relative=native;relative[7]|=0x2000;assert(!PickupOutlineShader::Patch(relative,256,program));
    auto flow=native;flow[4]=25;assert(!PickupOutlineShader::Patch(flow,256,program));
    auto unsupported=native;unsupported[0]=0xfffe0400;assert(!PickupOutlineShader::Patch(unsupported,256,program));
    const float basis[9]{0,0,1,0,1,0,1,0,0},eye[3]{0,0,0},origin[3]{2,1,10},fov[4]{1,1,1,1};
    float rows[16]{},shifted[16]{};
    assert(PickupOutlineMath::Expected(basis,origin,basis,eye,fov,rows));
    assert(rows[0]==1&&rows[3]==2&&rows[5]==1&&rows[7]==1&&rows[14]==1&&rows[15]==10);
    assert(PickupOutlineMath::Matches(rows,rows));
    PickupOutlineMath::Offset(rows,.01f,-.02f,shifted);
    assert(std::fabs(shifted[3]-2.1f)<1e-5f&&std::fabs(shifted[7]-.8f)<1e-5f);
    for(int c=0;c<4;++c){assert(shifted[8+c]==rows[8+c]);assert(shifted[12+c]==rows[12+c]);}
    assert(!PickupOutlineMath::Matches(shifted,rows)); // Nearby screen position is not object identity.
    const float other[3]{2.1f,1,10};float unrelated[16]{};
    assert(PickupOutlineMath::Expected(basis,other,basis,eye,fov,unrelated));
    assert(!PickupOutlineMath::Matches(rows,unrelated));
    unrelated[0]=std::numeric_limits<float>::quiet_NaN();assert(!PickupOutlineMath::Matches(unrelated,rows));
    const float behind[3]{0,0,-2};assert(!PickupOutlineMath::Expected(basis,behind,basis,eye,fov,unrelated));
    std::puts("Pickup contour matching: exact selected model, per-eye transforms, preserved depth and unrelated draw rejection PASS");
}
