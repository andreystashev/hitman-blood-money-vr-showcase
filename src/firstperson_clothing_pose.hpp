#pragma once

#include "native_ui_draw.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <d3d9.h>

namespace FirstPersonClothingPose {

class Shader {
    IDirect3DVertexShader9* previous=nullptr;
    bool known=false;

public:
    ~Shader(){if(previous)previous->Release();}
    bool Check(IDirect3DDevice9* device) {
        IDirect3DVertexShader9* shader=nullptr;
        if(FAILED(device->GetVertexShader(&shader))||!shader)return false;
        if(previous==shader){shader->Release();return known;}
        if(previous)previous->Release();
        previous=shader;
        known=false;
        UINT bytes=0;
        std::uint32_t code[2048];
        if(FAILED(shader->GetFunction(nullptr,&bytes))||bytes<8||bytes>sizeof(code)||bytes%4||
           FAILED(shader->GetFunction(code,&bytes))||code[0]!=0xfffe0200u)return false;
        const unsigned words=bytes/4;
        unsigned i=1;
        while(i<words&&(code[i]&0xffffu)==0xfffeu){
            const auto count=(code[i]>>16)&0x7fffu;
            if(count>=words-i)return false;
            i+=count+1;
        }
        // Verify the actual stock skinned shader instructions. Compiler
        // metadata can vary without changing the palette or vertex inputs.
        if(words-i!=517)return false;
        std::uint64_t hash=1469598103934665603ull;
        const auto* instructions=reinterpret_cast<const unsigned char*>(code+i);
        for(unsigned b=0;b<(words-i)*4;++b)hash=(hash^instructions[b])*1099511628211ull;
        return known=hash==0xf9265420fce3098aull;
    }
};

class Scope {
    IDirect3DDevice9* device=nullptr;
    struct Matrix {
        unsigned row=78;
        float original[3][4]{};
    } adjusted[4];
    unsigned count=0;
    bool sleeve=false,collar=false;

    static bool Row(unsigned row){return row<78&&row%3==0;}
    template<class Adjust>
    bool Change(IDirect3DDevice9* candidate,unsigned row,Adjust adjust) {
        if(!Row(row)||count==4)return false;
        for(unsigned i=0;i<count;++i)if(adjusted[i].row==row)return false;
        auto& saved=adjusted[count];
        if(FAILED(candidate->GetVertexShaderConstantF(row,saved.original[0],3)))return false;
        float next[3][4];
        std::memcpy(next,saved.original,sizeof(next));
        adjust(next);
        if(FAILED(candidate->SetVertexShaderConstantF(row,next[0],3)))return false;
        saved.row=row;
        ++count;device=candidate;
        return true;
    }

public:
    Scope(IDirect3DDevice9* candidate,const NativeUIDraw::ClothingView& view) {
        if(!candidate)return;
        thread_local Shader shader;
        if(!shader.Check(candidate))return;
        for(unsigned side=0;side<2;++side){
            const auto& shoulder=view.shoulder[side];
            if(!(shoulder.strength>0&&shoulder.strength<=1.5f))continue;
            // Move only the opening at the shoulder down and outward. The
            // current outfit identifies which matrix controls those vertices.
            sleeve|=Change(candidate,shoulder.row,[&](auto& next){
                next[0][3]+=(side?-5.f:5.f)*shoulder.strength;
                next[1][3]-=10.f*shoulder.strength;
            });
        }
        float chest[3][4]{};
        if(Row(view.spine)&&SUCCEEDED(candidate->GetVertexShaderConstantF(view.spine,chest[0],3))){
            // The jacket's neckline follows the upper spine. Keep its bind
            // shape on the chest while the actual head and neck can turn.
            for(const auto row:view.collar)if(row!=view.spine)
                collar|=Change(candidate,row,[&](auto& next){
                    std::memcpy(next,chest,sizeof(chest));
                    // Follow the chest's up axis to keep the neckline away
                    // from the eye when looking down without changing the rig.
                    for(unsigned a=0;a<3;++a)next[a][3]-=chest[a][1]*view.collarDrop;
                });
        }
    }
    Scope(const Scope&)=delete;
    Scope& operator=(const Scope&)=delete;
    ~Scope(){Restore();}
    bool Sleeve() const {return sleeve;}
    bool Collar() const {return collar;}
    HRESULT Restore() {
        if(!device)return D3D_OK;
        auto* saved=device;
        device=nullptr;
        HRESULT status=D3D_OK;
        for(unsigned i=0;i<count;++i){
            const auto& matrix=adjusted[i];
            const auto result=saved->SetVertexShaderConstantF(matrix.row,matrix.original[0],3);
            if(FAILED(result))status=result;
        }
        return status;
    }
};

} // namespace FirstPersonClothingPose
