#include "world_billboard.hpp"
#include "world_sprite.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
#include <map>

struct Memory {
    std::map<std::uintptr_t,unsigned char> bytes;
    template<class T> void Put(std::uintptr_t at,const T& value){
        const auto* p=reinterpret_cast<const unsigned char*>(&value);
        for(unsigned i=0;i<sizeof(value);++i)bytes[at+i]=p[i];
    }
    template<class T> bool Read(std::uintptr_t at,T& value){
        auto* p=reinterpret_cast<unsigned char*>(&value);
        for(unsigned i=0;i<sizeof(value);++i){const auto found=bytes.find(at+i);if(found==bytes.end())return false;p[i]=found->second;}return true;
    }
};
int main(){
    const std::uintptr_t exe=0x400000,object=0x1000000,resource=0x1100000,primitive=0x1200000,material=0x1300000,namePointer=0x1400000;
    Memory memory;
    memory.Put(object+4,std::uint32_t(resource));memory.Put(resource+8,std::uint32_t(0x80000000u|primitive));
    memory.Put(primitive+2,std::uint16_t(8));memory.Put(primitive+0xd,std::uint8_t(3));
    memory.Put(primitive+4,std::uint32_t(0)); // Actual live palm: primitive ID is zero, not a texture.
    memory.Put(resource+4,std::uint32_t(material));memory.Put(material+4,std::uint32_t(namePointer));
    const char name[96]="Plants/M05/Billboard_Palm_M05_01a";
    memory.Put(namePointer,name);
    const auto read=[&](std::uintptr_t at,auto& v){return memory.Read(at,v);};
    assert(WorldBillboard::Candidate(exe,object,read)); // Real sampled palm texture + static mesh path.
    memory.Put(resource+8,std::uint32_t(123));memory.Put(exe+0x4c3e08+123*4,std::uint32_t(primitive));
    assert(WorldBillboard::Candidate(exe,object,read));
    memory.Put(primitive+0xd,std::uint8_t(0));assert(!WorldBillboard::Candidate(exe,object,read));
    for(unsigned mode=1;mode<=7;++mode){memory.Put(primitive+0xd,std::uint8_t(mode));assert(WorldBillboard::Candidate(exe,object,read));}
    memory.Put(primitive+0xd,std::uint8_t(0xff));assert(WorldBillboard::Candidate(exe,object,read));
    memory.Put(primitive+2,std::uint16_t(7));assert(!WorldBillboard::Candidate(exe,object,read));
    memory.Put(primitive+2,std::uint16_t(8));
    const char smoke[96]="Effects/Steam/Steam_01_FX_H3";
    memory.Put(namePointer,smoke);assert(!WorldBillboard::Candidate(exe,object,read));
    const char glow[96]="Effects/Glow/Billboard_Glow_01";
    memory.Put(namePointer,glow);assert(!WorldBillboard::Candidate(exe,object,read));
    const char tree[96]="Plants/M04/Billboard_Tree_01";
    memory.Put(namePointer,tree);
    assert(WorldBillboard::Candidate(exe,object,read));
    // Actual mission material namespaces omitted by the old palm-only gate.
    const char missionMaterials[][96]={
        "All_Level/Bushes_and_Tr_sunny/billboard_tree(SUNNY)",
        "Backdrop/M04/Treeline_M04_01a",
        "Backdrop/M04/Treeline_Mammoth_M04_Sort03",
        "Backdrop/M08/Scatter_Trees",
        "Backdrop/M09/TreeLine_01",
        "Backdrop/M09/Treeline_FARTHEST",
        "Plants/M11/PlantBackdrop_M11_02a",
        "pLaNtS\\M04\\BILLBOARD_TREE_01",
        "Vegetation/M00/Shrub_01",
        "Props/Trees/Tree_01"};
    for(const auto& materialName:missionMaterials){
        memory.Put(namePointer,materialName);
        // Rehab's actual billboard_tree(SUNNY) uses mode zero. Its shader
        // path is corrected separately; the native authored basis stays put.
        memory.Put(primitive+0xd,std::uint8_t(0));assert(!WorldBillboard::Candidate(exe,object,read));
        for(unsigned mode=1;mode<=7;++mode){memory.Put(primitive+0xd,std::uint8_t(mode));assert(WorldBillboard::Candidate(exe,object,read));}
    }
    const char otherMaterials[][96]={"Effects/Plants/Billboard_Tree", "Particles/Billboard_Palm", "HUD/Plants/Tree",
        "UI/Billboard_Tree", "Backdrop/M04/Cloud", "Buildings/M04/Treehouse_Wall", "Props/NotPlants/Billboard_Glow"};
    for(const auto& materialName:otherMaterials){memory.Put(namePointer,materialName);assert(!WorldBillboard::Candidate(exe,object,read));}
    memory.Put(material+4,std::uint32_t(0));assert(!WorldBillboard::Candidate(exe,object,read));
    memory.Put(material+4,std::uint32_t(namePointer));memory.Put(resource+4,std::uint32_t(0));assert(!WorldBillboard::Candidate(exe,object,read));
    const char unterminated[24]={'P','l','a','n','t','s','/','B','i','l','l','b','o','a','r','d','_','P','a','l','m','0','1','x'};
    assert(WorldBillboard::Vegetation(unterminated));
    // Recorded from the live palm draw: the native model rotation equals the
    // camera, rather than the persistent geometry's upright identity basis.
    const float camera[9]={-.269285738f,-.736861408f,-.620097756f,-.046486676f,.653076887f,-.755863607f,-.961938262f,.174716845f,.210118622f};
    const float inverse[12]={.210118622f,-.755863607f,-.620097756f,.174716845f,.653076887f,-.736861408f,-.961938262f,-.046486676f,-.269285738f,0,0,0};
    const float eye[3]{};assert(WorldSprite::MatchesView(inverse,camera,eye));
    // The native inverse belongs to an individual eye, but both eyes must
    // construct the same tree plane, including non-horizontal eye offsets.
    const float center[3]{15,170,-20};float recovered[2][3]{};
    for(unsigned side=0;side<2;++side){
        const float offset[3]{side? .032f:-.032f,.003f,-.004f};float actualEye[3]{};
        for(unsigned a=0;a<3;++a)actualEye[a]=center[a]+100*(camera[6+a]*offset[0]+camera[3+a]*offset[1]-camera[a]*offset[2]);
        assert(WorldSprite::CenterEye(actualEye,camera,offset,100,recovered[side]));
        for(unsigned a=0;a<3;++a)assert(std::fabs(recovered[side][a]-center[a])<2e-5f);
    }
    float sharedModels[2][12]{{0,0,0,0,0,0,0,0,0,120,466,-500},{0,0,0,0,0,0,0,0,0,120,466,-500}};
    for(unsigned side=0;side<2;++side)assert(WorldBillboard::Upright(recovered[side],sharedModels[side]));
    for(unsigned a=0;a<12;++a)assert(std::fabs(sharedModels[0][a]-sharedModels[1][a])<1e-6f);
    const float badOffset[3]{0,std::numeric_limits<float>::quiet_NaN(),0};
    float untouched[3]{1,2,3};assert(!WorldSprite::CenterEye(center,camera,badOffset,100,untouched));
    assert(untouched[0]==1&&untouched[1]==2&&untouched[2]==3);
    assert(!WorldSprite::CenterEye(center,camera,eye,0,untouched));
    float model[12]{};std::memcpy(model,camera,sizeof(camera));model[9]=-8853.620117f;model[10]=466.135986f;model[11]=2132.489990f;
    float before[12];std::memcpy(before,model,sizeof(model));assert(WorldBillboard::Upright(eye,model));
    assert(model[3]==0&&model[4]==1&&model[5]==0);
    assert(model[1]==0&&model[7]==0&&std::fabs(std::hypot(model[0],model[2])-1)<1e-6f);
    assert(!std::memcmp(model+9,before+9,3*sizeof(float)));
    const float x=model[0],z=model[2];
    // Replay arbitrary yaw/pitch/roll from the native camera-facing model.
    // A fixed viewer location must give the identical world orientation.
    for(unsigned i=0;i<100;++i){const float yaw=i*.1f;model[0]=std::sin(yaw);model[2]=std::cos(yaw);
        assert(WorldBillboard::Upright(eye,model)&&model[0]==x&&model[2]==z);}
    const float movedEye[3]{model[9]-100,170,model[11]};assert(WorldBillboard::Upright(movedEye,model));
    assert(model[0]==1&&model[2]==0&&model[6]==0&&model[8]==-1);
    float invalid[3]{model[9],170,model[11]};std::memcpy(before,model,sizeof(model));assert(!WorldBillboard::Upright(invalid,model));
    assert(!std::memcmp(before,model,sizeof(model)));
    invalid[0]=std::numeric_limits<float>::quiet_NaN();assert(!WorldBillboard::Upright(invalid,model));
    std::puts("Mission vegetation materials, all native camera-facing axes, stereo centre, particle isolation, recorded world-up replay: PASS");
}
