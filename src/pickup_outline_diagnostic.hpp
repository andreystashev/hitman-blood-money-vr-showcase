#pragma once
#include <cstdio>
#include "runtime_paths.hpp"
#include "pickup_outline_bridge.hpp"
#include "pickup_outline_view.hpp"
namespace PickupOutline {
inline void RecordShader(IDirect3DDevice9* device,const std::vector<std::uint32_t>& code,bool patched,
                         const PickupOutlineBridge::Frame& frame,const View& view){
    static const auto path=RuntimePaths::TraceFromFile(RuntimePaths::ModuleFile(reinterpret_cast<const void*>(&RecordShader)),L"pickup-outline-diagnostic.jsonl");
    static thread_local unsigned count=0;if(path.empty()||count>=8)return;++count;
    FILE* file=RuntimePaths::OpenLog(path);if(!file)return;
    const auto floats=[&](const char* name,const float* values,unsigned n){
        std::fprintf(file,"\"%s\":[",name);for(unsigned i=0;i<n;++i){if(i)std::fputc(',',file);
            if(std::isfinite(values[i]))std::fprintf(file,"%.9g",values[i]);else std::fputs("null",file);}std::fputs("],",file);
    };
    float constants[16]{};device->GetVertexShaderConstantF(0,constants,4);
    std::fprintf(file,"{\"pid\":%lu,\"tick\":%lu,\"patched\":%s,\"nativeObject\":%u,\"objects\":[%u,%u],",
        GetCurrentProcessId(),GetTickCount(),patched?"true":"false",PickupOutlineNative::object,frame.items[0].object,frame.items[1].object);
    floats("cameraBasis",view.basis,9);floats("eye",view.position,3);floats("fov",view.fov,4);floats("c0",constants,16);
    std::fputs("\"shader\":[",file);for(unsigned i=0;i<code.size();++i)std::fprintf(file,"%s%u",i?",":"",code[i]);
    std::fputs("]}\n",file);std::fclose(file);
}
}
