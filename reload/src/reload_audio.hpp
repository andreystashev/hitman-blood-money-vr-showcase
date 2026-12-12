#pragma once
#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>
#include <cmath>
#include <cstdint>
#include <algorithm>
#include <cstring>
#include "reload_wave.hpp"
#include "../../interaction/src/retail_action_audio_files.hpp"
#include <string>
namespace ReloadAudio {
constexpr unsigned Rate=22050,Count=Rate*12/100;
constexpr unsigned CartridgeIntervalMs=116,CartridgePairCount=Rate*22/100;
inline void Generate(std::int16_t* samples){
    std::uint32_t noise=0x71A0B5u;
    for(unsigned i=0;i<Count;++i){const float t=float(i)/Rate;noise=noise*1664525u+1013904223u;
        const float n=float((noise>>16)&65535)/32767.5f-1;
        const float first=std::exp(-t*150),second=t>.024f?std::exp(-(t-.024f)*220):0;
        const float metal=std::sin(t*6.2831853f*1750)+.4f*std::sin(t*6.2831853f*3200);
        samples[i]=std::int16_t(std::clamp((n*.55f+metal*.22f)*(first+second*.65f),-1.f,1.f)*26000);}
}
enum class Effect {Insert,SlideBack,SlideForward,MagazineRelease,MagazineImpact,CylinderOpen,CylinderClose,Cartridge,CartridgePair,Pickup,StoragePut,DryFire,Count};
inline unsigned SampleCount(Effect effect){return effect==Effect::CartridgePair?CartridgePairCount:Count;}
inline ReloadWave::Clip clips[unsigned(Effect::Count)];
// Startup only, before voices are created. Gestures use cached PCM; archive
// extraction is offline. Resource pipeline: ../AUDIO-ASSETS-RU.txt.
inline unsigned LoadAssets(const wchar_t* folder){
    const wchar_t* names[]={L"magazine-insert.wav",L"slide-back.wav",L"slide-forward.wav",L"magazine-release.wav",L"magazine-impact.wav",L"cylinder-open.wav",L"cylinder-close.wav"};
    unsigned loaded=0;
    for(unsigned i=0;i<sizeof(names)/sizeof(names[0]);++i){
        clips[i]={};const std::wstring path=std::wstring(folder)+L"\\reload-audio\\"+names[i];
        HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)continue;
        LARGE_INTEGER size{};
        if(GetFileSizeEx(file,&size)&&size.QuadPart>=12&&size.QuadPart<=2*1024*1024){
            std::vector<std::uint8_t> bytes(std::size_t(size.QuadPart));DWORD read=0;
            if(ReadFile(file,bytes.data(),DWORD(bytes.size()),&read,nullptr)&&read==bytes.size()&&
               ReloadWave::Decode(bytes.data(),bytes.size(),clips[i]))++loaded;
        }
        CloseHandle(file);
    }
    auto& insert=clips[unsigned(Effect::Insert)];
    auto& release=clips[unsigned(Effect::MagazineRelease)];
    if(insert.samples.empty()&&RetailActionAudio::Load("Weapons/FireArms/Custom_Pistol/Clip_In.wav",insert))++loaded;
    if(release.samples.empty()&&RetailActionAudio::Load("Weapons/FireArms/Custom_Pistol/Clip_Out.wav",release))++loaded;
    if(RetailActionAudio::Load(RetailActionAudio::MineImpact,clips[unsigned(Effect::Pickup)]))++loaded;
    if(RetailActionAudio::Load("Osd/Ingame_Open_Iventory.wav",clips[unsigned(Effect::StoragePut)]))++loaded;
    if(RetailActionAudio::Load("Weapons/FireArms/Handgun_Sixshooter/Empty.wav",clips[unsigned(Effect::DryFire)]))++loaded;
    return loaded;
}
inline void GenerateMechanical(std::int16_t* samples,Effect effect){
    std::uint32_t noise=0x4AB5u+unsigned(effect)*7919;float low=0,prior=0;
    const bool slide=effect==Effect::SlideBack||effect==Effect::SlideForward||effect==Effect::CylinderOpen||effect==Effect::CylinderClose;
    const bool forward=effect==Effect::SlideForward||effect==Effect::CylinderClose;
    for(unsigned i=0;i<SampleCount(effect);++i){const float t=float(i)/Rate;noise=noise*1664525u+1013904223u;
        const float n=float((noise>>16)&65535)/32767.5f-1;low+=.13f*(n-low);
        const float dry=n-low;const float body=low-prior;prior=low;
        // Dry steel rails and spring/latch transients, without a sustained
        // pitched oscillator. Separate impact has a heavier low-frequency body.
        float value=0;
        if(slide){const float drag=std::exp(-t*(forward?65.f:28.f));
            const float stop=t>(forward?.016f:.055f)?std::exp(-(t-(forward?.016f:.055f))*230):0;
            const float teeth=(std::sin(t*6.2831853f*190)>0?.75f:.35f);
            value=dry*(drag*.14f*teeth+stop*.55f)+body*(drag*1.6f+stop*2.5f);
        }else if(effect==Effect::Cartridge||effect==Effect::CartridgePair){
            constexpr float spacing=CartridgeIntervalMs*.001f;
            const float second=effect==Effect::CartridgePair&&t>=spacing?.89f*std::exp(-(t-spacing)*200):0;
            value=(dry*.44f+body*1.6f)*(std::exp(-t*220)+second);
        }else if(effect==Effect::DryFire){value=(dry*.52f+body*1.5f)*std::exp(-t*260);}
        else if(effect==Effect::MagazineRelease){value=(dry*.48f+body*2)*std::exp(-t*170);}
        else {const float bounce=t>.038f?std::exp(-(t-.038f)*105):0;
            value=(low*2.8f+dry*.24f)*(std::exp(-t*75)+bounce*.3f);}
        samples[i]=std::int16_t(std::clamp(value,-1.f,1.f)*26000);
    }
}
inline void GenerateSlide(std::int16_t* samples,bool forward){GenerateMechanical(samples,forward?Effect::SlideForward:Effect::SlideBack);}
// Sound follows manual displacement, never shot recoil or a held grip alone.
// Identity and tracking gaps discard the old gesture without a false release.
struct ManualSlide {
    std::uint64_t weapon=0,generation=0;bool active=false,opened=false,closed=false,recovering=false;
    unsigned Tick(std::uint64_t id,std::uint64_t epoch,bool fresh,bool held,float travel){
        if(id!=weapon||epoch!=generation){*this={};weapon=id;generation=epoch;recovering=held;return 0;}
        if(!fresh){recovering=true;return 0;}
        if(recovering){recovering=false;active=held;opened=held&&travel>=.15f;closed=held&&travel<=.08f;return 0;}
        unsigned events=0;
        if(held){if(!active){active=true;opened=closed=false;}
            if(!opened&&travel>=.15f){opened=true;events|=1;}
            if(opened&&!closed&&travel<=.08f){closed=true;events|=2;}
        }else if(active){if(opened&&!closed)events|=2;active=opened=closed=false;}
        return events;
    }
};
inline IDirectSound* device=nullptr;
inline IDirectSoundBuffer* voices[unsigned(Effect::Count)]{};
inline float volume=.5f,slideVolume=.5f,releaseVolume=.5f,impactVolume=.45f;
inline bool UploadVoice(IDirectSoundBuffer* voice,Effect effect,DWORD bytes){
    void* first=nullptr;void* second=nullptr;DWORD a=0,b=0;
    auto result=voice->Lock(0,bytes,&first,&a,&second,&b,0);
    if(result==DSERR_BUFFERLOST&&SUCCEEDED(voice->Restore()))
        result=voice->Lock(0,bytes,&first,&a,&second,&b,0);
    if(FAILED(result))return false;
    const bool valid=first&&(!b||second)&&a<=bytes&&b==bytes-a;
    if(valid){
        const auto& clip=clips[unsigned(effect)];
        std::int16_t generated[CartridgePairCount];
        const void* pcm=clip.samples.data();
        if(clip.samples.empty()){
            if(effect==Effect::Insert)Generate(generated);else GenerateMechanical(generated,effect);
            pcm=generated;
        }
        std::memcpy(first,pcm,a);
        if(b)std::memcpy(second,static_cast<const char*>(pcm)+a,b);
    }
    return SUCCEEDED(voice->Unlock(first,a,second,b))&&valid;
}
inline bool Play(Effect effect,float strength=1){
    const bool loading=effect==Effect::Insert||effect==Effect::Cartridge||effect==Effect::CartridgePair;
    const bool handSound=effect==Effect::MagazineRelease||effect==Effect::Pickup;
    const float gain=(loading?volume:handSound?releaseVolume:effect==Effect::MagazineImpact?impactVolume:
        effect==Effect::DryFire?.65f:slideVolume)*std::clamp(strength,0.f,1.f);
    if(gain<=0)return false;
    auto& voice=voices[unsigned(effect)];
    if(!device){IDirectSound* next=nullptr;
        if(FAILED(DirectSoundCreate(nullptr,&next,nullptr)))return false;
        if(FAILED(next->SetCooperativeLevel(GetDesktopWindow(),DSSCL_NORMAL))){next->Release();return false;}device=next;}
    const auto& clip=clips[unsigned(effect)];const bool custom=!clip.samples.empty();
    const DWORD bytes=custom?DWORD(clip.samples.size()):SampleCount(effect)*2;
    if(!voice){WAVEFORMATEX f{};f.wFormatTag=WAVE_FORMAT_PCM;f.nChannels=WORD(custom?clip.channels:1);f.nSamplesPerSec=custom?clip.rate:Rate;f.wBitsPerSample=16;f.nBlockAlign=f.nChannels*2;f.nAvgBytesPerSec=f.nSamplesPerSec*f.nBlockAlign;
        DSBUFFERDESC d{};d.dwSize=sizeof(d);d.dwBufferBytes=bytes;d.dwFlags=DSBCAPS_CTRLVOLUME|DSBCAPS_GLOBALFOCUS;d.lpwfxFormat=&f;
        if(FAILED(device->CreateSoundBuffer(&d,&voice,nullptr)))return false;
        if(!UploadVoice(voice,effect,bytes)){voice->Release();voice=nullptr;return false;}
    }
    const auto replay=[&]{
        auto result=voice->Stop();
        if(SUCCEEDED(result))result=voice->SetVolume(LONG(2000*std::log10(std::clamp(gain,.0001f,1.f))));
        if(SUCCEEDED(result))result=voice->SetCurrentPosition(0);
        return SUCCEEDED(result)?voice->Play(0,0,0):result;
    };
    // Each voice has immutable PCM. Only initializing or restoring a lost
    // buffer needs a write; repeated gestures restart the existing clip.
    auto result=replay();
    if(result==DSERR_BUFFERLOST){
        if(FAILED(voice->Restore())||!UploadVoice(voice,effect,bytes)){
            voice->Release();voice=nullptr;return false;
        }
        result=replay();
    }
    return SUCCEEDED(result);
}
inline bool PlayPickup(){return Play(Effect::Pickup,.7f);}
inline bool PlayInsert(){return Play(Effect::Insert);}
inline bool PlayCartridges(int count){return Play(count>1?Effect::CartridgePair:Effect::Cartridge);}
inline void PlaySlide(unsigned events){if(events&1)Play(Effect::SlideBack);if(events&2)Play(Effect::SlideForward);}
}
