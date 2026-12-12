#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>
#include "melee_audio.hpp"
#include "melee_audio_logic.hpp"
#include "stun_audio_logic.hpp"
#include "retail_action_audio_files.hpp"
#include <string>
#include <atomic>
namespace MeleeAudio { namespace {
IDirectSound* device=nullptr;IDirectSoundBuffer* voices[8]{};unsigned cursor=0;
IDirectSoundBuffer* stunVoices[2]{};StunAudioLogic::Clip stunClip;
constexpr auto inventoryCueCount=unsigned(InventoryCue::Count);
IDirectSoundBuffer* inventoryVoices[inventoryCueCount][2]{};
ReloadWave::Clip inventoryClips[inventoryCueCount];
IDirectSound* inventoryDevice=nullptr;
DWORD inventoryRetry=0;
SRWLOCK inventoryQueueLock=SRWLOCK_INIT;
unsigned inventoryPending[2]{};
bool inventoryWorkerActive=false;
StunAudioLogic::Clip impactClips[3];DWORD voiceBytes[8]{},voiceRates[8]{};
std::atomic<float> volume{.65f};DWORD retry=0;
bool LoadClip(const std::wstring& path,StunAudioLogic::Clip& clip){
    clip={};HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    LARGE_INTEGER size{};bool loaded=false;
    if(GetFileSizeEx(file,&size)&&size.QuadPart>=12&&size.QuadPart<=256*1024){
        std::vector<std::uint8_t> data(std::size_t(size.QuadPart));DWORD count=0;
        loaded=ReadFile(file,data.data(),DWORD(data.size()),&count,nullptr)&&count==data.size()&&StunAudioLogic::Decode(data.data(),data.size(),clip);
    }CloseHandle(file);return loaded;
}
bool Ready(IDirectSound*& output,DWORD& retryAt){
    if(output)return true;
    const auto now=GetTickCount();if(retryAt&&now-retryAt<1000)return false;retryAt=now;
    IDirectSound* next=nullptr;
    if(FAILED(DirectSoundCreate(nullptr,&next,nullptr)))return false;
    if(FAILED(next->SetCooperativeLevel(GetDesktopWindow(),DSSCL_NORMAL))){next->Release();return false;}
    output=next;return true;
}
bool CreateVoice(IDirectSound* sound,IDirectSoundBuffer*& buffer,DWORD rate,DWORD bytes){
    WAVEFORMATEX format{};format.wFormatTag=WAVE_FORMAT_PCM;format.nChannels=1;format.nSamplesPerSec=rate;
    format.wBitsPerSample=16;format.nBlockAlign=2;format.nAvgBytesPerSec=rate*2;
    DSBUFFERDESC desc{};desc.dwSize=sizeof(desc);desc.dwBufferBytes=bytes;
    desc.dwFlags=DSBCAPS_CTRLVOLUME|DSBCAPS_CTRLPAN|DSBCAPS_GLOBALFOCUS|DSBCAPS_GETCURRENTPOSITION2;desc.lpwfxFormat=&format;
    return SUCCEEDED(sound->CreateSoundBuffer(&desc,&buffer,nullptr));
}
bool Upload(IDirectSoundBuffer& buffer,const void* samples,DWORD bytes){
    void* first=nullptr;void* second=nullptr;DWORD firstBytes=0,secondBytes=0;
    auto result=buffer.Lock(0,bytes,&first,&firstBytes,&second,&secondBytes,0);
    if(result==DSERR_BUFFERLOST){buffer.Restore();result=buffer.Lock(0,bytes,&first,&firstBytes,&second,&secondBytes,0);}
    if(FAILED(result))return false;
    std::memcpy(first,samples,firstBytes);
    if(secondBytes)std::memcpy(second,static_cast<const char*>(samples)+firstBytes,secondBytes);
    buffer.Unlock(first,firstBytes,second,secondBytes);return true;
}
}
void Configure(float level){volume=std::isfinite(level)?std::clamp(level,0.f,1.f):.65f;}
unsigned ImpactAssets(){unsigned mask=0;for(unsigned i=0;i<3;++i)if(!impactClips[i].samples.empty())mask|=1u<<i;return mask;}
bool LoadStunAsset(const wchar_t* ini){
    for(auto*& voice:stunVoices)if(voice){voice->Stop();voice->Release();voice=nullptr;}stunClip={};
    for(auto& clip:impactClips)clip={};
    if(!ini)return false;std::wstring path=ini;const auto slash=path.find_last_of(L"/\\");
    if(slash==std::wstring::npos)return false;path.resize(slash+1);path+=L"interaction-audio\\";
    const wchar_t* names[]{L"hit-fist.wav",L"hit-weapon.wav",L"hit-blade.wav"};
    const char* sources[]{"Character/Punch/Punch_Body2.wav","Character/Punch/Punch_Body_Weapon1.wav",
        "Weapons/Knives/Knife_Stab/Knife_Stab_002.wav"};
    for(unsigned i=0;i<3;++i)if(!LoadClip(path+names[i],impactClips[i]))RetailActionAudio::Load(sources[i],impactClips[i]);
    return LoadClip(path+L"stungun-crackle.wav",stunClip)||
        RetailActionAudio::Load("Machines/Electric_ShortCircut/Machine_El_ShortCircuit_010.wav",stunClip);
}
bool TickStun(unsigned hand,bool active,float pan,float distance,bool& started){
    started=false;if(hand>1)return false;auto*& buffer=stunVoices[hand];
    const bool handled=!stunClip.samples.empty();
    if(!active||volume<=0||!std::isfinite(pan)||!std::isfinite(distance)){
        if(buffer)buffer->Stop();return handled;
    }
    if(!handled)return false;
    if(!Ready(device,retry))return true;
    if(!buffer){
        WAVEFORMATEX format{};format.wFormatTag=WAVE_FORMAT_PCM;format.nChannels=1;format.nSamplesPerSec=stunClip.rate;
        format.wBitsPerSample=16;format.nBlockAlign=2;format.nAvgBytesPerSec=format.nSamplesPerSec*2;
        DSBUFFERDESC desc{};desc.dwSize=sizeof(desc);desc.dwBufferBytes=DWORD(stunClip.samples.size());
        desc.dwFlags=DSBCAPS_CTRLVOLUME|DSBCAPS_CTRLPAN|DSBCAPS_GLOBALFOCUS|DSBCAPS_GETCURRENTPOSITION2;desc.lpwfxFormat=&format;
        if(FAILED(device->CreateSoundBuffer(&desc,&buffer,nullptr)))return true;
    }
    buffer->SetVolume(static_cast<LONG>(2000*std::log10(StunAudioLogic::Gain(volume,distance))));
    buffer->SetPan(static_cast<LONG>(std::clamp(pan,-1.f,1.f)*1800));
    DWORD status=0;if(FAILED(buffer->GetStatus(&status)))return true;
    if(status&DSBSTATUS_PLAYING)return true;
    // Restore/upload only between finite plays. No looping flag and no new
    // voice while the old one is playing; pause/tracking loss can stop it.
    void* first=nullptr;void* second=nullptr;DWORD firstBytes=0,secondBytes=0;
    auto result=buffer->Lock(0,DWORD(stunClip.samples.size()),&first,&firstBytes,&second,&secondBytes,0);
    if(result==DSERR_BUFFERLOST){buffer->Restore();result=buffer->Lock(0,DWORD(stunClip.samples.size()),&first,&firstBytes,&second,&secondBytes,0);}
    if(FAILED(result))return true;
    std::memcpy(first,stunClip.samples.data(),firstBytes);
    if(secondBytes)std::memcpy(second,stunClip.samples.data()+firstBytes,secondBytes);
    buffer->Unlock(first,firstBytes,second,secondBytes);buffer->SetCurrentPosition(0);
    started=SUCCEEDED(buffer->Play(0,0,0));return true;
}
bool Play(PhysicalMeleeLogic::Family family,float strength,float pan,float distance){
    if(family==PhysicalMeleeLogic::Family::None||volume<=0||!std::isfinite(strength)||!std::isfinite(pan)||!std::isfinite(distance)||!Ready(device,retry))return false;
    const unsigned variation=cursor++,slot=variation%8;auto*& buffer=voices[slot];
    const unsigned asset=family==PhysicalMeleeLogic::Family::Fist?0:family==PhysicalMeleeLogic::Family::Blade?2:1;
    const auto& clip=impactClips[asset];const bool native=!clip.samples.empty();
    const DWORD rate=native?clip.rate:MeleeAudioLogic::Rate;
    std::int16_t generated[MeleeAudioLogic::Count]{};
    if(!native)MeleeAudioLogic::Generate(family,generated,variation);
    const void* samples=native?static_cast<const void*>(clip.samples.data()):static_cast<const void*>(generated);
    const DWORD bytes=native?DWORD(clip.samples.size()):DWORD(sizeof(generated));
    if(buffer&&(voiceBytes[slot]!=bytes||voiceRates[slot]!=rate)){buffer->Stop();buffer->Release();buffer=nullptr;}
    if(!buffer){
        if(!CreateVoice(device,buffer,rate,bytes))return false;
        voiceBytes[slot]=bytes;voiceRates[slot]=rate;
    }
    buffer->Stop();
    if(!Upload(*buffer,samples,bytes))return false;
    const float gain=std::clamp(volume*(.45f+.55f*std::clamp(strength,0.f,1.f))/(1+.4f*std::max(0.f,distance-.5f)),.0001f,1.f);
    buffer->SetVolume(static_cast<LONG>(2000*std::log10(gain)));buffer->SetPan(static_cast<LONG>(std::clamp(pan,-1.f,1.f)*1800));
    buffer->SetCurrentPosition(0);return SUCCEEDED(buffer->Play(0,0,0));
}
void LoadInventoryAssets(){
    const char* names[]{"Osd/Ingame_Open_Iventory.wav","Osd/Ingame_Close_Inventory.wav",
        "Osd/Inventory_Scroll_1.wav","Osd/Menu_Cancel.wav"};
    for(auto& voices:inventoryVoices)for(auto*& buffer:voices)if(buffer){buffer->Release();buffer=nullptr;}
    for(unsigned cue=0;cue<std::size(names);++cue){
        RetailActionAudio::Load(names[cue],inventoryClips[cue]);
    }
    RetailActionAudio::Load("Action/PickUp/PickUpItem/Action_PickUp_Item_003.wav",inventoryClips[unsigned(InventoryCue::Painkillers)]);
    // kill_syringe_01 uses this impact cue for the injection beat.
    RetailActionAudio::Load("Impacts_Bullet/Snow/impact_snow_1.wav",inventoryClips[unsigned(InventoryCue::Adrenaline)]);
}
namespace {
const ReloadWave::Clip& InventoryClip(InventoryCue cue){
    return inventoryClips[unsigned(cue==InventoryCue::AmmoReach?InventoryCue::Scroll:cue)];
}
void PlayQueuedInventoryCue(unsigned hand,InventoryCue cue){
    const auto index=unsigned(cue);
    if(hand>=2||index>=inventoryCueCount||volume<=0)return;
    const auto& clip=InventoryClip(cue);
    if(clip.samples.empty()||!Ready(inventoryDevice,inventoryRetry))return;
    auto*& buffer=inventoryVoices[index][hand];
    const DWORD bytes=DWORD(clip.samples.size());
    if(!buffer){
        if(!CreateVoice(inventoryDevice,buffer,clip.rate,bytes))return;
        if(!Upload(*buffer,clip.samples.data(),bytes)){buffer->Release();buffer=nullptr;return;}
    }
    buffer->Stop();buffer->SetPan(hand?800:-800);
    const float gain=volume*(cue==InventoryCue::AmmoReach?.24f:.65f);
    buffer->SetVolume(static_cast<LONG>(2000*std::log10(std::clamp(gain,.0001f,1.f))));
    buffer->SetCurrentPosition(0);
    if(buffer->Play(0,0,0)==DSERR_BUFFERLOST&&Upload(*buffer,clip.samples.data(),bytes))buffer->Play(0,0,0);
}
void CALLBACK InventoryPlayback(PTP_CALLBACK_INSTANCE,void*){
    for(;;){
        unsigned cues[2]{};
        AcquireSRWLockExclusive(&inventoryQueueLock);
        for(unsigned h=0;h<2;++h){cues[h]=inventoryPending[h];inventoryPending[h]=0;}
        if(!(cues[0]|cues[1]))inventoryWorkerActive=false;
        ReleaseSRWLockExclusive(&inventoryQueueLock);
        if(!(cues[0]|cues[1]))return;
        for(unsigned h=0;h<2;++h)for(unsigned cue=0;cue<inventoryCueCount;++cue)
            if(cues[h]&(1u<<cue))PlayQueuedInventoryCue(h,static_cast<InventoryCue>(cue));
    }
}
}
void PlayInventoryCue(unsigned hand,InventoryCue cue){
    const auto index=unsigned(cue);
    if(hand>=2||index>=inventoryCueCount||volume<=0||InventoryClip(cue).samples.empty())return;
    // Opening a DirectSound device or restoring a voice can block on the
    // audio driver. Keep this out of native input and render callbacks.
    AcquireSRWLockExclusive(&inventoryQueueLock);
    inventoryPending[hand]|=1u<<index;
    if(!inventoryWorkerActive){
        inventoryWorkerActive=TrySubmitThreadpoolCallback(InventoryPlayback,nullptr,nullptr)!=FALSE;
        if(!inventoryWorkerActive)inventoryPending[0]=inventoryPending[1]=0;
    }
    ReleaseSRWLockExclusive(&inventoryQueueLock);
}
}
