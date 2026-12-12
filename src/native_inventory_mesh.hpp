#pragma once
#include "game_address.hpp"
#include "native_inventory_template.hpp"
#include "../reload/src/cylinder_rounds.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace NativeInventoryMesh {
using ResolveRef=std::uintptr_t(__cdecl*)(std::uint32_t);
struct Source {std::uintptr_t exe=0,scene=0;ResolveRef resolve=nullptr;};
struct Vertex {float position[3]{},normal[3]{},uv[2]{};std::uint32_t color=0xffffffff;};
struct Part {
    std::uint16_t material=0,texture=0;
    std::vector<Vertex> vertices;
    std::vector<std::uint16_t> indices;
};
struct Model {
    std::vector<Part> parts;
    float center[3]{},size[3]{};
};

namespace Detail {
constexpr unsigned MaxParts=48,MaxVertices=8192,MaxIndices=32768;
using Matrix=std::array<float,12>;
constexpr Matrix Identity{0,0,1,0,1,0,1,0,0,0,0,0};

inline constexpr std::uintptr_t LocatorPoolRva=0x4BA0C0,PrimitiveTableRva=0x4C3E08;
template<class Reader> struct Inspect {
    std::uintptr_t exe=0;
    Reader read;
    std::uintptr_t locators=0;
    unsigned locatorCount=0,vertexTotal=0,indexTotal=0;
    std::vector<std::uintptr_t> visited{};

    template<class T> bool Read(std::uintptr_t address,T& out)const{
        return address&&read(address,&out,sizeof(T));
    }

    std::uintptr_t Primitive(std::uint32_t handle)const{
        if(handle&0x80000000u)return handle&0x7fffffffu;
        const auto table=GameAddress::At(exe,PrimitiveTableRva);
        std::uintptr_t data=0;
        if(!table||!handle||handle>0x100000||!Read(table+handle*4,data)||data<0x10000)return 0;
        return data;
    }

    std::uintptr_t Follow(std::uintptr_t address)const{
        std::uint32_t handle=0;
        return Read(address,handle)?Primitive(handle):0;
    }

    void LoadLocatorPool(){
        std::uintptr_t top=0,pool=0;unsigned stride=0;
        if(!Read(GameAddress::At(exe,LocatorPoolRva),top)||!top||!Read(top+0xC,pool)||!pool||
           !Read(pool+4,stride)||stride!=0x70||!Read(pool+8,locatorCount)||locatorCount>0x10000||
           !Read(pool+0xC,locators))locators=0;
    }

    std::uintptr_t Locator(std::uintptr_t object)const{
        std::uintptr_t locator=0,owner=0;
        return object&&Read(object+4,locator)&&locator&&Read(locator+0x60,owner)&&owner==object?locator:0;
    }

    bool Ground(std::uintptr_t locator)const{
        std::uintptr_t pointer=0;char name[9]{};
        if(!Read(locator+0x6C,pointer)||!Read(pointer,name))return false;
        for(char& c:name)if(c>='A'&&c<='Z')c+=char('a'-'A');
        return !std::memcmp(name,"ground01",sizeof(name));
    }

    std::uintptr_t GroundChild(std::uintptr_t object,std::uintptr_t root)const{
        std::uintptr_t child=0,parent=0;
        if(!locators||!root||!Read(object+0x3C,child))return 0;
        for(unsigned n=0;child&&n<24;++n){
            if(!Read(child+0x50,parent)||parent!=root)break;
            if(Ground(child))return child;
            std::uint16_t next=0;
            if(!Read(child+0x5E,next)||!next||next>locatorCount)break;
            child=locators+(next-1u)*0x70u;
        }
        return 0;
    }

    static bool ValidMatrix(const Matrix& matrix){
        for(unsigned i=0;i<12;++i)if(!std::isfinite(matrix[i])||std::fabs(matrix[i])>(i<9?3.f:10000.f))return false;
        for(unsigned i=0;i<9;i+=3)if(matrix[i]*matrix[i]+matrix[i+1]*matrix[i+1]+matrix[i+2]*matrix[i+2]<.025f)return false;
        return true;
    }

    static void Transform(const Matrix& matrix,const float in[3],float out[3],bool vector){
        for(unsigned a=0;a<3;++a)out[a]=in[0]*matrix[6+a]+in[1]*matrix[3+a]+in[2]*matrix[a]+(vector?0.f:matrix[9+a]);
    }

    static Matrix Compose(const Matrix& parent,const Matrix& child){
        Matrix result{};
        for(unsigned i=0;i<4;++i)Transform(parent,child.data()+3*i,result.data()+3*i,i!=3);
        return result;
    }

    bool Indices(std::uintptr_t address,unsigned vertexCount,bool triangleList,std::vector<std::uint16_t>& indices)const{
        std::uint16_t count=0;
        if(!Read(address,count)||!count||count>1024)return false;
        address+=2;
        std::vector<std::uint16_t> range;
        for(unsigned i=0;i<count;++i){
            std::uint16_t length=0;
            if(!Read(address,length)||length<2||length>MaxIndices)return false;
            const unsigned used=triangleList?length/3u*3u:3u*(length-2);
            if(indices.size()+used>MaxIndices-indexTotal)return false;
            address+=2;range.resize(length);
            if(!read(address,range.data(),2u*length))return false;
            address+=2u*length;
            if(std::any_of(range.begin(),range.end(),[&](auto index){return index>=vertexCount;}))return false;
            // PTMESH uses grouped triangle lists on PC. Each range starts
            // a new draw, with no triangles joining consecutive triples.
            if(triangleList){indices.insert(indices.end(),range.begin(),range.begin()+used);continue;}
            for(unsigned k=2;k<length;++k){
                const auto a=range[k-2],b=range[k-1],c=range[k];
                if(a==b||a==c||b==c)continue;
                indices.push_back(a);indices.push_back(k&1?c:b);indices.push_back(k&1?b:c);
            }
        }
        return !indices.empty();
    }

    bool Vertices(std::uintptr_t address,unsigned count,unsigned stride,bool packed,const Matrix& transform,
                  std::vector<Vertex>& out)const{
        std::vector<unsigned char> bytes(count*stride);
        if(!read(address,bytes.data(),bytes.size()))return false;
        out.resize(count);
        float bounds[2][3]{{1e6f,1e6f,1e6f},{-1e6f,-1e6f,-1e6f}};
        for(unsigned i=0;i<count;++i){
            const auto* entry=bytes.data()+i*stride;
            float xyz[3]{},normal[3]{};std::memcpy(xyz,entry,12);
            for(float value:xyz)if(!std::isfinite(value)||std::fabs(value)>300.f)return false;
            if(packed){
                std::uint32_t n=0;std::memcpy(&n,entry+12,4);
                for(unsigned a=0;a<3;++a)normal[a]=float((n>>(16-8*a))&255u)/127.5f-1.f;
            }else std::memcpy(normal,entry+12,12);
            float length=0;
            for(float value:normal){if(!std::isfinite(value)||std::fabs(value)>1.2f)return false;length+=value*value;}
            if(length<.12f||length>2.25f)return false;
            auto& target=out[i];
            Transform(transform,xyz,target.position,false);
            Transform(transform,normal,target.normal,true);
            std::memcpy(&target.color,entry+(packed?16:24),4);
            std::memcpy(target.uv,entry+(packed?20:28),8);
            for(float value:target.uv)if(!std::isfinite(value)||std::fabs(value)>128.f)return false;
            for(unsigned a=0;a<3;++a){bounds[0][a]=std::min(bounds[0][a],target.position[a]);bounds[1][a]=std::max(bounds[1][a],target.position[a]);}
        }
        for(unsigned a=0;a<3;++a)if(bounds[1][a]-bounds[0][a]>340.f)return false;
        return true;
    }

    void Add(std::uintptr_t primitive,const Matrix& transform,Model& model,std::uint32_t hidden=0){
        if(model.parts.size()>=MaxParts)return;
        std::uint16_t type=0;
        if(!Read(primitive+2,type))return;
        std::uint32_t vertices=0,indices=0,count=0;
        Part part;
        if(type==8){
            struct SubMesh {std::uint32_t count,vertices,indexFlags,indices;};
            SubMesh sub{};
            std::uint8_t kind=0;
            std::uint32_t mode=0;
            if(!Read(primitive+0xC,kind)||kind>2||!Read(primitive+0x1C,mode)||(mode&0x802000u)||
               !Read(primitive+0x12,part.material))return;
            if(kind==2&&hidden){
                std::uint32_t bone=0;
                if(!Read(primitive+0x3C,bone)||(bone<32&&(hidden&(1u<<bone))))return;
            }
            const auto table=Follow(primitive+0x28);
            if(!table||!Read(Follow(table),sub))return;
            count=sub.count;vertices=sub.vertices;indices=sub.indices;
            // Rigid mesh vertices are already in bind model space. Glacier
            // applies only the deformation from bind to the animated pose.
            // The neutral preview therefore uses the locator transform alone.
        }else if(type==0||type==6){
            std::uint16_t entries=0;
            if(!Read(primitive+0x1E,entries)||!Read(primitive+0x20,vertices)||!Read(primitive+0x3C,indices))return;
            count=entries;
        }else return;
        Read(primitive+4,part.texture);
        if(count<3||count>MaxVertices-vertexTotal||!Indices(Primitive(indices),count,type==8,part.indices))return;
        const auto address=Primitive(vertices);
        if(!address||((type==0&&!Vertices(address,count,36,false,transform,part.vertices))||
           (type!=0&&!Vertices(address,count,40,true,transform,part.vertices)&&!Vertices(address,count,36,false,transform,part.vertices))))return;
        vertexTotal+=count;indexTotal+=unsigned(part.indices.size());
        model.parts.push_back(std::move(part));
    }

    std::uint32_t HiddenBones(std::uintptr_t primitive,std::uintptr_t owner,bool firearm)const{
        std::uint32_t flags=0,described=0,hidden=0;
        if(!Read(primitive+0xC,flags)||!(flags&1))return 0;
        const auto property=Follow(primitive+0x10);
        const auto definition=property?Follow(property+4):0;
        if(!definition||!Read(definition,described)||!described||described>32)return 0;
        std::uintptr_t modifier=0,instance=0;
        std::uint16_t active=0;
        if(Read(owner+0x6C,instance)&&instance&&Read(owner+0x84,modifier)&&modifier&&
           Read(modifier+0x10,active)&&active&&active<=described)Read(modifier+4,hidden);
        if(!firearm||described>31)return hidden;

        // The wheel displays a closed, neutral weapon. Individual rounds
        // used by the open-cylinder reload can protrude in the bind mesh.
        WeaponParts::Model skeleton{};
        skeleton.count=described;
        skeleton.definitions=Follow(definition+4);
        if(!skeleton.definitions)return hidden;
        for(unsigned bone=1;bone<described;++bone){
            WeaponParts::Definition entry{};
            if(!Read(skeleton.definitions+bone*sizeof(entry),entry))return hidden;
            if(!std::memcmp(entry.name,"w_bone_cylinder",sizeof("w_bone_cylinder")))skeleton.cylinder=bone;
        }
        if(skeleton.cylinder){
            const auto readDefinition=[&](auto at,auto& value){return Read(at,value);};
            unsigned rounds=0;
            for(unsigned capacity:{6u,5u,7u})if(CylinderRounds::Mask(skeleton,capacity,0,readDefinition,rounds))return hidden|rounds;
        }
        return hidden;
    }

    void PrimitiveTree(std::uintptr_t primitive,const Matrix& pose,std::uintptr_t owner,Model& model,bool firearm){
        std::uint16_t type=0;
        if(!Read(primitive+2,type))return;
        if(type!=7){
            for(unsigned n=0;primitive&&n<MaxParts;++n){Add(primitive,pose,model);const auto next=Follow(primitive+8);if(next==primitive)break;primitive=next;}
            return;
        }
        std::uint32_t count=0;
        if(!Read(primitive+0x14,count)||!count||count>240)return;
        const auto table=Follow(primitive+0x18);
        if(!table)return;
        std::vector<std::uint32_t> parts(count);
        if(!read(table,parts.data(),count*4u))return;
        unsigned mask=0;
        for(const auto handle:parts){std::uint8_t lod=0;const auto data=Primitive(handle);if(data&&Read(data+0xE,lod))mask|=lod;}
        const unsigned high=mask&(~mask+1);
        const auto hidden=HiddenBones(primitive,owner,firearm);
        for(const auto handle:parts){
            std::uint8_t lod=0;const auto data=Primitive(handle);
            if(data&&Read(data+0xE,lod)&&(!lod||!high||(lod&high)))Add(data,pose,model,hidden);
        }
    }

    std::vector<std::uintptr_t> excludedOwners{};
    template<class Resolve> bool ExcludeCaseContents(std::uintptr_t box,Resolve resolve){
        std::uint32_t table=0;
        if(!Read(box+0x8C,table))return false;
        if(!table)return true;
        struct RefTable {std::uint32_t head,tail,capacity,blockWords,count,width;} contents{};
        if(!Read(table+4,contents)||contents.count>16||!contents.capacity||contents.capacity>4096||
           !contents.width||contents.width>16||contents.blockWords!=contents.capacity*contents.width)return false;
        std::uint32_t block=contents.head,previous=0;
        unsigned remaining=contents.count;
        while(remaining&&block){
            struct Block {std::uint32_t prev,next,words,padding;} part{};
            if(!Read(block,part)||part.prev!=previous||!part.words||part.words>contents.blockWords||part.words%contents.width)return false;
            const unsigned entries=part.words/contents.width;
            if(entries>remaining)return false;
            for(unsigned i=0;i<entries;++i){
                std::uint32_t ref=0;
                if(!Read(block+0x10+i*contents.width*4,ref))return false;
                const auto item=ref?resolve(ref):0;
                if(!item||item==box)return false;
                excludedOwners.push_back(item);
                std::uint32_t main=0;
                if(Read(item+0x5C,main)&&main){const auto model=resolve(main);if(model)excludedOwners.push_back(model);}
                std::uintptr_t art=0;
                const auto nativeItem=NativeInventoryTemplate::Read(item,resolve,read);
                for(unsigned state=0;state<nativeItem.count;++state)excludedOwners.push_back(nativeItem.entries[state].object);
                if(Read(item+0x124,art)&&Locator(art))excludedOwners.push_back(art);
            }
            remaining-=entries;previous=block;block=part.next;
        }
        return !remaining&&!block&&previous==contents.tail;
    }
    void Visit(std::uintptr_t locator,const Matrix& pose,unsigned depth,Model& model,bool firearm){
        if(!locator||depth>5||visited.size()>=40||std::find(visited.begin(),visited.end(),locator)!=visited.end())return;
        visited.push_back(locator);
        std::uintptr_t name=0;char marker[6]{};
        if(Read(locator+0x6C,name)&&Read(name,marker)){
            for(auto& letter:marker)if(letter>='A'&&letter<='Z')letter+=char('a'-'A');
            if(!std::memcmp(marker,"posbox",sizeof(marker)))return;
        }
        std::uintptr_t owner=0;
        Read(locator+0x60,owner);
        if(!excludedOwners.empty()&&std::find(excludedOwners.begin(),excludedOwners.end(),owner)!=excludedOwners.end())return;
        const auto primitive=Follow(locator+0x68);
        if(primitive)PrimitiveTree(primitive,pose,owner,model,firearm);
        if(!locators)return;
        std::uintptr_t child=0,parent=0;
        if(!owner||!Read(owner+0x3C,child)||!child||!Read(child+0x50,parent)||parent!=locator)return;
        for(unsigned n=0;child&&n<24;++n){
            if(!Read(child+0x50,parent)||parent!=locator)break;
            Matrix local{};
            if(Read(child,local)&&ValidMatrix(local))Visit(child,Compose(pose,local),depth+1,model,firearm);
            std::uint16_t next=0;
            if(!Read(child+0x5E,next)||!next||next>locatorCount)break;
            const auto sibling=locators+(next-1u)*0x70u;
            if(sibling==child)break;
            child=sibling;
        }
    }
};
}

template<class Reader> bool Read(const Source& source,std::uintptr_t object,bool firearm,Reader reader,Model& out,bool foldedWire=false,bool caseShell=false){
    Detail::Inspect<Reader> inspect{source.exe,reader};
    const auto root=inspect.Locator(object);
    if(!root&&!caseShell)return false;
    inspect.LoadLocatorPool();
    Model model;
    std::uintptr_t art=0;
    if(firearm||foldedWire)inspect.Read(object+0x124,art);
    if(art){
        const auto ground=inspect.Locator(art);
        if(ground)inspect.Visit(ground,Detail::Identity,0,model,firearm);
    }
    // The deployed wire and its handles are siblings of the folded model.
    // Reading the item root would include the whole stretched wire.
    if(foldedWire&&model.parts.empty()){
        inspect.Visit(inspect.GroundChild(object,root),Detail::Identity,0,model,false);
        if(model.parts.empty()&&source.resolve){
            const auto states=NativeInventoryTemplate::Read(object,source.resolve,reader);
            for(unsigned i=0;i<states.count&&model.parts.empty();++i){
                const auto state=states.entries[i];
                if(inspect.Ground(state.locator))inspect.Visit(state.locator,Detail::Identity,0,model,false);
            }
        }
        if(model.parts.empty())return false;
    }
    if(caseShell){
        if(!source.resolve||!inspect.ExcludeCaseContents(object,source.resolve))return false;
        const auto states=NativeInventoryTemplate::Read(object,source.resolve,reader);
        for(unsigned i=0;i<states.count&&model.parts.empty();++i){
            const auto state=states.entries[i];
            if(state.state&1)inspect.Visit(state.locator,Detail::Identity,0,model,false);
        }
    }
    if(model.parts.empty())inspect.Visit(root,Detail::Identity,0,model,firearm);
    if(model.parts.empty()&&source.resolve){
        std::uint32_t main=0;
        if(inspect.Read(object+0x5C,main)&&main)inspect.Visit(inspect.Locator(source.resolve(main)),Detail::Identity,0,model,firearm);
    }
    if(model.parts.empty()&&source.resolve){
        const auto states=NativeInventoryTemplate::Read(object,source.resolve,reader);
        for(unsigned i=0;i<states.count&&model.parts.empty();++i)inspect.Visit(states.entries[i].locator,Detail::Identity,0,model,firearm);
    }
    if(model.parts.empty())return false;
    float low[3]{1e6f,1e6f,1e6f},high[3]{-1e6f,-1e6f,-1e6f};
    for(const auto& part:model.parts)for(const auto& vertex:part.vertices)
        for(unsigned a=0;a<3;++a){low[a]=std::min(low[a],vertex.position[a]);high[a]=std::max(high[a],vertex.position[a]);}
    float length=0;
    for(unsigned a=0;a<3;++a){model.center[a]=(high[a]+low[a])*.5f;model.size[a]=high[a]-low[a];length=std::max(length,model.size[a]);}
    if(!(length>.02f&&length<350.f))return false;
    out=std::move(model);
    return true;
}
}
