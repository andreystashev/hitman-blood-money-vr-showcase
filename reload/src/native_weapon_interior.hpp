#pragma once
#include <d3d9.h>
#include <cmath>
#include <algorithm>
#include <cstring>
#include "weapon_parts.hpp"
namespace NativeInterior {
struct Box {float center[3]{},basis[9]{},half[3]{};bool visible=false,followsSlide=true,backWall=false;};
inline D3DMATRIX Matrix(const WeaponParts::Bone& bone){
    D3DMATRIX m{};for(unsigned row=0;row<3;++row)for(unsigned a=0;a<3;++a)m.m[row][a]=bone.basis[(2-row)*3+a];
    for(unsigned a=0;a<3;++a)m.m[3][a]=bone.position[a];m._44=1;return m;
}
// Runs in the native geometry pass, with its actual eye view/projection and
// depth surface. Unlike interaction hints, this must be occluded by the gun.
inline HRESULT Draw(IDirect3DDevice9* device,const Box& box,const WeaponParts::Bone& root,
                    const WeaponParts::Bone& view,const D3DMATRIX& projection,float viewScale=1){
    if(!device||!box.visible)return S_FALSE;
    for(const auto* bone:{&root,&view}){
        for(float v:bone->basis)if(!std::isfinite(v)||std::fabs(v)>1.01f)return S_FALSE;
        for(float v:bone->position)if(!std::isfinite(v)||std::fabs(v)>1e6f)return S_FALSE;
    }
    for(float v:box.half)if(!std::isfinite(v)||v<=0||v>30)return S_FALSE;
    if(!std::isfinite(viewScale)||viewScale<.05f||viewScale>4)return S_FALSE;
    for(const auto& row:projection.m)for(float v:row)if(!std::isfinite(v))return S_FALSE;
    struct Vertex {float position[3];DWORD color;};Vertex corners[8]{},vertices[36]{};
    for(unsigned c=0;c<8;++c){float local[3]{};for(unsigned a=0;a<3;++a)local[a]=box.half[a]*((c&(1u<<a))?1.f:-1.f);
        WeaponParts::Vector(local,box.basis,corners[c].position);
        for(unsigned a=0;a<3;++a)corners[c].position[a]+=box.center[a];corners[c].color=0xFF101115;}
    constexpr unsigned indices[]{0,1,3,0,3,2,4,6,7,4,7,5,0,4,5,0,5,1,2,3,7,2,7,6,0,2,6,0,6,4,1,5,7,1,7,3};
    constexpr unsigned wallIndices[]{0,2,6,0,6,4};
    for(unsigned i=0;i<(box.backWall?6u:36u);++i)vertices[i]=corners[box.backWall?wallIndices[i]:indices[i]];
    IDirect3DStateBlock9* saved=nullptr;HRESULT result=device->CreateStateBlock(D3DSBT_ALL,&saved);
    if(FAILED(result)||!saved)return FAILED(result)?result:E_FAIL;
    auto check=[&](HRESULT next){if(SUCCEEDED(result)&&FAILED(next))result=next;};
    check(device->SetVertexShader(nullptr));check(device->SetPixelShader(nullptr));
    check(device->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE));check(device->SetStreamSourceFreq(0,1));
    check(device->SetRenderState(D3DRS_VERTEXBLEND,D3DVBF_DISABLE));check(device->SetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE,FALSE));
    const auto world=Matrix(root);auto camera=Matrix(view);
    for(unsigned row=0;row<4;++row)for(unsigned a=0;a<3;++a)camera.m[row][a]*=viewScale;
    check(device->SetTransform(D3DTS_WORLD,&world));check(device->SetTransform(D3DTS_VIEW,&camera));check(device->SetTransform(D3DTS_PROJECTION,&projection));
    check(device->SetTexture(0,nullptr));
    check(device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));check(device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE));
    check(device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));check(device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE));
    check(device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    check(device->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID));check(device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE));
    check(device->SetRenderState(D3DRS_ZENABLE,D3DZB_TRUE));check(device->SetRenderState(D3DRS_ZWRITEENABLE,TRUE));check(device->SetRenderState(D3DRS_ZFUNC,box.backWall?D3DCMP_LESS:D3DCMP_LESSEQUAL));
    check(device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE));check(device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE));
    check(device->SetRenderState(D3DRS_STENCILENABLE,FALSE));check(device->SetRenderState(D3DRS_LIGHTING,FALSE));check(device->SetRenderState(D3DRS_FOGENABLE,FALSE));
    check(device->SetRenderState(D3DRS_DEPTHBIAS,0));check(device->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS,0));
    check(device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE));check(device->SetRenderState(D3DRS_CLIPPLANEENABLE,0));check(device->SetRenderState(D3DRS_COLORWRITEENABLE,15));
    if(SUCCEEDED(result))check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,box.backWall?2:12,vertices,sizeof(Vertex)));
    check(saved->Apply());saved->Release();return result;
}
template<class Read>bool Shape(const WeaponParts::Model& part,Read read,Box& out){
    WeaponParts::Definition d{};WeaponParts::Bone slide{},frame{};
    if(!part.slide||!part.frame||!read(part.definitions+part.slide*64,d)||!read(part.rest+part.slide*48,slide)||
       !read(part.rest+part.frame*48,frame)||!WeaponParts::Finite(slide)||!WeaponParts::Finite(frame))return false;
    Box b{};WeaponParts::Vector(d.center,slide.basis,b.center);
    for(unsigned a=0;a<3;++a){
        if(!std::isfinite(d.size[a])||d.size[a]<=.05f||d.size[a]>30)return false;
        b.center[a]+=slide.position[a]-frame.basis[a]*2.f+frame.basis[3+a]*.85f+frame.basis[6+a]*.65f;
    }
    std::memcpy(b.basis,frame.basis,sizeof(b.basis));
    // Measured native right-side port: model X 13.26..16.67, Y 9.4..10.29,
    // right lip around Z -1.29. Recess the liner behind that lip, ABOVE the
    // grip; the old centre was ~1cm below the opening. Follow slide travel.
    b.half[0]=std::min(.4f,d.size[0]*.3f);
    b.half[1]=.48f;b.half[2]=1.85f;
    b.visible=true;out=b;return true;
}
// The Dragunov's moving bolt uncovers the receiver. Put the dark back wall
// inside the overlap of the closed bolt and receiver, in receiver space.
template<class Read>bool ReceiverShape(const WeaponParts::Model& part,Read read,Box& out){
    if(!part.frame||!part.slide||part.frame>=part.count||part.slide>=part.count)return false;
    WeaponParts::Definition receiver{},bolt{};
    WeaponParts::Bone frame{},closed{};
    if(!read(part.definitions+part.frame*sizeof(receiver),receiver)||
       !read(part.definitions+part.slide*sizeof(bolt),bolt)||
       !read(part.rest+part.frame*sizeof(frame),frame)||
       !read(part.rest+part.slide*sizeof(closed),closed)||
       !WeaponParts::Finite(frame)||!WeaponParts::Finite(closed))return false;
    float worldCenter[3]{},local[3]{};
    WeaponParts::Vector(bolt.center,closed.basis,worldCenter);
    for(unsigned a=0;a<3;++a)worldCenter[a]+=closed.position[a]-frame.position[a];
    Box box{};
    constexpr float caps[]{.05f,.84f,7.8f};
    for(unsigned axis=0;axis<3;++axis){
        if(!std::isfinite(receiver.center[axis])||!std::isfinite(receiver.size[axis])||receiver.size[axis]<=0)return false;
        const auto* basis=frame.basis+(2-axis)*3;
        float center=0,radius=0;
        for(unsigned a=0;a<3;++a)center+=worldCenter[a]*basis[a];
        for(unsigned k=0;k<3;++k){
            if(!std::isfinite(bolt.size[k])||bolt.size[k]<=0||bolt.size[k]>30)return false;
            const auto* boltAxis=closed.basis+(2-k)*3;
            float dot=0;for(unsigned a=0;a<3;++a)dot+=boltAxis[a]*basis[a];
            radius+=std::fabs(dot)*bolt.size[k];
        }
        // Longitudinally the visible opening reaches the rear of the closed
        // bolt shadow. Give the liner a small extra overlap behind that edge.
        const float rearOverlap=axis==2?1.5f:0.f;
        const float low=std::max(receiver.center[axis]-receiver.size[axis],center-radius-rearOverlap);
        const float high=std::min(receiver.center[axis]+receiver.size[axis],center+radius);
        if(!std::isfinite(low)||!std::isfinite(high)||high-low<.15f)return false;
        local[axis]=(low+high)*.5f;
        box.half[axis]=std::min(caps[axis],(high-low)*.45f);
    }
    // The visible bolt is off-centre on the ejection side. Recess the
    // liner near the receiver centreline, past the tapered lip of the port.
    local[0]=receiver.center[0]+std::clamp(local[0]-receiver.center[0],-.25f,.25f);
    WeaponParts::Vector(local,frame.basis,box.center);
    for(unsigned a=0;a<3;++a)box.center[a]+=frame.position[a];
    std::memcpy(box.basis,frame.basis,sizeof(box.basis));
    box.visible=true;box.followsSlide=false;box.backWall=true;out=box;return true;
}
// The SP12 slide bone contains the pump and tube as well as the bolt.
// Centre the side-port liner above the native shell seat instead of using
// the centre of that combined moving mesh.
template<class Read>bool ShellPortShape(const WeaponParts::Model& part,Read read,Box& out){
    if(!part.frame||!part.loading||part.frame>=part.count||part.loading>=part.count)return false;
    WeaponParts::Definition receiver{},shell{};
    WeaponParts::Bone frame{},seat{};
    if(!read(part.definitions+part.frame*sizeof(receiver),receiver)||
       !read(part.definitions+part.loading*sizeof(shell),shell)||
       !read(part.rest+part.frame*sizeof(frame),frame)||
       !read(part.rest+part.loading*sizeof(seat),seat)||
       !WeaponParts::Finite(frame)||!WeaponParts::Finite(seat))return false;
    Box box{};
    float anchor[3]{},local[3]{};
    WeaponParts::Vector(shell.center,seat.basis,anchor);
    for(unsigned a=0;a<3;++a)anchor[a]+=seat.position[a]-frame.position[a];
    constexpr float offset[]{0,2.0f,1.0f},half[]{.65f,1.45f,6.0f};
    for(unsigned axis=0;axis<3;++axis){
        const auto* basis=frame.basis+(2-axis)*3;
        float center=offset[axis];
        for(unsigned a=0;a<3;++a)center+=anchor[a]*basis[a];
        const auto low=receiver.center[axis]-receiver.size[axis]+.15f;
        const auto high=receiver.center[axis]+receiver.size[axis]-.15f;
        if(!std::isfinite(center)||!std::isfinite(low)||!std::isfinite(high)||center<=low||center>=high)return false;
        local[axis]=center;
        box.half[axis]=std::min({half[axis],center-low,high-center});
    }
    WeaponParts::Vector(local,frame.basis,box.center);
    for(unsigned a=0;a<3;++a)box.center[a]+=frame.position[a];
    std::memcpy(box.basis,frame.basis,sizeof(box.basis));
    box.visible=true;box.followsSlide=false;out=box;return true;
}
template<class Read>bool Ejection(const WeaponParts::Model& part,Read read,WeaponParts::Bone& out){
    WeaponParts::Definition d{};WeaponParts::Bone slide{},frame{};
    if(!part.slide)return false;
    if(!read(part.definitions+part.slide*64,d)||!read(part.rest+part.slide*48,slide)||
       !read(part.rest+part.frame*48,frame)||!WeaponParts::Finite(slide)||!WeaponParts::Finite(frame))return false;
    out=frame;WeaponParts::Vector(d.center,slide.basis,out.position);
    for(unsigned a=0;a<3;++a)out.position[a]+=slide.position[a]+frame.basis[6+a]*(d.size[0]+.25f)+frame.basis[3+a]*.25f;
    return true;
}
}
