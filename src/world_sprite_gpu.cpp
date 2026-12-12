#include "world_sprite_gpu.hpp"
#include "world_sprite_shader.hpp"
#include "world_scatter_shader.hpp"
#include <d3d9.h>
#include <atomic>
#include <vector>
namespace WorldSpriteGPU {
namespace {
std::atomic<ReadView> reader{nullptr};
std::atomic<std::uint64_t> recognized{0},draws{0},restored{0},failed{0},viewRejected{0};
std::atomic<std::uint64_t> scatterRecognized[2]{},scatterDraws[2]{},scatterRestored[2]{};
thread_local unsigned depth=0;
struct Cache {
    struct Entry {
        IDirect3DVertexShader9* source=nullptr,*patched=nullptr;unsigned scatter=0;
        std::uint64_t used=0;
        void Release(){if(patched)patched->Release();if(source)source->Release();}
    };
    IDirect3DDevice9* device=nullptr;std::vector<Entry> entries;
    std::uint64_t clock=0;
    ~Cache(){Clear();}
    void Clear(){for(auto& e:entries)e.Release();entries.clear();clock=0;}
    Entry Get(IDirect3DDevice9* candidate){
        if(candidate!=device){Clear();device=candidate;}
        IDirect3DVertexShader9* current=nullptr;
        if(FAILED(device->GetVertexShader(&current))||!current)return {};
        for(auto& e:entries)if(e.source==current){current->Release();e.used=++clock;return e;}
        Entry entry{current,nullptr,0,++clock};UINT bytes=0;D3DCAPS9 caps{};
        if(SUCCEEDED(current->GetFunction(nullptr,&bytes))&&bytes&&bytes<=65536&&bytes%4==0&&
           SUCCEEDED(device->GetDeviceCaps(&caps))&&caps.MaxVertexShaderConst>=96){
            std::vector<std::uint32_t> code(bytes/4),patched;
            if(SUCCEEDED(current->GetFunction(code.data(),&bytes))&&bytes==code.size()*4&&
               (WorldScatterShader::Patch(code,patched,&entry.scatter)||WorldSpriteShader::Patch(code,patched))){
                ++recognized;
                if(entry.scatter)++scatterRecognized[entry.scatter-1];
                if(FAILED(device->CreateVertexShader(reinterpret_cast<const DWORD*>(patched.data()),&entry.patched)))++failed;
            }
        }
        // A permanent first-256 cache silently disabled corrections in later
        // missions. Keep both positive and negative results bounded by recency.
        // Get runs only in the outer Scope (thread-local depth == 1); nested
        // draws cannot evict the source/patched pair borrowed by an active draw.
        if(entries.size()<256)entries.push_back(entry);
        else{
            auto oldest=entries.begin();
            for(auto it=entries.begin()+1;it!=entries.end();++it)if(it->used<oldest->used)oldest=it;
            oldest->Release();*oldest=entry;
        }
        return entry;
    }
};
thread_local Cache cache;
}
void Configure(ReadView read){reader=read;}
Stats Snapshot(){return {recognized.load(),draws.load(),restored.load(),failed.load(),viewRejected.load(),
    scatterRecognized[0].load(),scatterRecognized[1].load(),scatterDraws[0].load(),scatterDraws[1].load(),
    scatterRestored[0].load(),scatterRestored[1].load()};}
Scope::Scope(IDirect3DDevice9* candidate){
    outer=depth++==0;const auto read=reader.load();if(!outer||!candidate||!read)return;
    const auto shader=cache.Get(candidate);if(!shader.patched)return;
    View view{};if(!read(view)||(!shader.scatter&&!view.roll)){++viewRejected;return;}
    device=candidate;source=shader.source;
    if(FAILED(device->GetVertexShaderConstantF(94,constants,2))){++failed;return;}
    if(FAILED(device->SetVertexShaderConstantF(94,shader.scatter?view.upright:view.columns,2))){
        ready=SUCCEEDED(device->SetVertexShaderConstantF(94,constants,2));++failed;return;
    }
    if(FAILED(device->SetVertexShader(shader.patched))){
        const auto shaderRestore=device->SetVertexShader(shader.source);
        const auto constantsRestore=device->SetVertexShaderConstantF(94,constants,2);
        ready=SUCCEEDED(shaderRestore)&&SUCCEEDED(constantsRestore);++failed;return;
    }
    scatter=shader.scatter;active=true;++draws;if(scatter)++scatterDraws[scatter-1];
}
long Scope::Finish(long result){
    if(!active)return result;active=false;
    const auto shader=device->SetVertexShader(static_cast<IDirect3DVertexShader9*>(source));
    const auto constantsResult=device->SetVertexShaderConstantF(94,constants,2);
    if(FAILED(shader)||FAILED(constantsResult)){++failed;return FAILED(shader)?shader:constantsResult;}
    ++restored;if(scatter)++scatterRestored[scatter-1];return result;
}
Scope::~Scope(){Finish(D3D_OK);--depth;}
}
