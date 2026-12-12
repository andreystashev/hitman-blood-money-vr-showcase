#include "game_layout.hpp"
#include "game_ui.hpp"
#include "scripted_camera.hpp"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <map>

namespace {
struct Memory {
    std::map<std::uintptr_t,unsigned char> bytes;
    template<class T> void Put(std::uintptr_t address,const T& value) {
        const auto* input=reinterpret_cast<const unsigned char*>(&value);
        for(std::size_t i=0;i<sizeof(value);++i)bytes[address+i]=input[i];
    }
    template<class T> bool Read(std::uintptr_t address,T& value) const {
        auto* output=reinterpret_cast<unsigned char*>(&value);
        for(std::size_t i=0;i<sizeof(value);++i){
            const auto found=bytes.find(address+i);if(found==bytes.end())return false;
            output[i]=found->second;
        }
        return true;
    }
};
}

int main() {
    using Kind=GameProfile::Kind;
    constexpr std::uintptr_t exe=0x400000,system=0x1000000,engine=0x2000000,
        renderer=0x3000000,sound=0x4000000,scene=0x5000000;
    const auto originalKind=GameAddress::SelectedKind();const auto originalBase=GameAddress::SelectedBase();
    struct Layout {Kind kind;std::size_t engine,renderer,sound;};
    for(const auto expected:{Layout{Kind::Legacy,0xB8,0x97C,0xB0C},
            Layout{Kind::SteamPacked,0xB8,0x97C,0xB0C},Layout{Kind::Retail10,0xB4,0x978,0xB08},
            Layout{Kind::Eidos12,0xB8,0x97C,0xB0C}}){
        GameAddress::Select(expected.kind,exe);
        assert(GameLayout::SystemEngineOffset()==expected.engine);
        assert(GameLayout::SystemRendererOffset()==expected.renderer);
        assert(GameLayout::SystemSoundOffset()==expected.sound);
        Memory memory;
        const auto read=[&](std::uintptr_t address,auto& value){return memory.Read(address,value);};
        memory.Put(GameAddress::At(exe,0x420820),system);
        memory.Put(system+expected.engine,engine);memory.Put(engine+0xBC,std::uint8_t(0));
        memory.Put(engine+0x90,scene);
        auto screen=GameUI::Read(exe,read);
        assert(screen.pauseKnown&&!screen.paused);
        memory.Put(engine+0xBC,std::uint8_t(1));screen=GameUI::Read(exe,read);
        assert(screen.pauseKnown&&screen.paused);
        // The scene remains an engine member +90. Only System's engine pointer
        // moved; translating all same-numbered members would corrupt the chain.
        std::uintptr_t foundEngine=0,foundScene=0,foundSound=0;
        assert(read(system+GameLayout::SystemEngineOffset(),foundEngine)&&foundEngine==engine);
        assert(read(foundEngine+0x90,foundScene)&&foundScene==scene);
        memory.Put(system+expected.renderer,renderer);
        const auto rendererTable=GameAddress::At(exe,0x3638EC);assert(rendererTable);
        memory.Put(renderer,rendererTable);memory.Put(renderer+0x300,std::int32_t(2));
        assert(ScriptedCamera::CutsequenceDepth(exe,read)==2);
        memory.Put(system+expected.sound,sound);
        assert(read(system+GameLayout::SystemSoundOffset(),foundSound)&&foundSound==sound);
        // A different selected module base cannot change object member layout.
        GameAddress::Select(expected.kind,0x500000);
        assert(GameLayout::SystemEngineOffset()==expected.engine&&GameLayout::SystemRendererOffset()==expected.renderer&&
            GameLayout::SystemSoundOffset()==expected.sound);
    }
    // Retail with only the legacy field populated must remain unreadable;
    // silently using the old pointer could read an embedded System subobject.
    GameAddress::Select(Kind::Retail10,exe);Memory wrong;
    wrong.Put(GameAddress::At(exe,0x420820),system);wrong.Put(system+0xB8,engine);
    wrong.Put(engine+0xBC,std::uint8_t(0));
    const auto wrongRead=[&](std::uintptr_t address,auto& value){return wrong.Read(address,value);};
    assert(!GameUI::Read(exe,wrongRead).pauseKnown);
    GameAddress::Select(originalKind,originalBase);
    std::puts("Game layout: legacy/Steam/retail System pointers, production pause/cutscene readers, unchanged scene member and stale layout refusal PASS");
}
