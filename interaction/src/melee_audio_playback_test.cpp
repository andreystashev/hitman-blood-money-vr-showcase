// Exercise the real PCM loader and playback code without an audio device.
#include "melee_audio.cpp"
#include <cassert>
#include <cstdio>
#include <limits>

namespace {
struct Buffer final:IDirectSoundBuffer {
    std::vector<unsigned char> samples;bool playing=false,lost=false;
    unsigned plays=0,stops=0,restores=0,releases=0,rate=0;LONG pan=0,volume=0;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void**)noexcept override{return E_NOINTERFACE;}
    ULONG STDMETHODCALLTYPE AddRef()noexcept override{return 1;}
    ULONG STDMETHODCALLTYPE Release()noexcept override{++releases;return 1;}
    HRESULT STDMETHODCALLTYPE GetCaps(DSBCAPS*)noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetCurrentPosition(DWORD*,DWORD*)noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetFormat(WAVEFORMATEX*,DWORD,DWORD*)noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetVolume(LONG*)noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetPan(LONG*)noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetFrequency(DWORD*)noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetStatus(DWORD* status)noexcept override{*status=playing?DSBSTATUS_PLAYING:0;return S_OK;}
    HRESULT STDMETHODCALLTYPE Initialize(IDirectSound*,const DSBUFFERDESC*)noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Lock(DWORD offset,DWORD size,void** a,DWORD* an,void** b,DWORD* bn,DWORD flags)noexcept override{
        assert(!offset&&!flags&&size==samples.size());if(lost)return DSERR_BUFFERLOST;
        *a=samples.data();*an=size;*b=nullptr;*bn=0;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Play(DWORD a,DWORD b,DWORD flags)noexcept override{assert(!a&&!b&&!flags&&!playing);playing=true;++plays;return S_OK;}
    HRESULT STDMETHODCALLTYPE SetCurrentPosition(DWORD position)noexcept override{assert(!position);return S_OK;}
    HRESULT STDMETHODCALLTYPE SetFormat(const WAVEFORMATEX*)noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetVolume(LONG value)noexcept override{volume=value;return S_OK;}
    HRESULT STDMETHODCALLTYPE SetPan(LONG value)noexcept override{pan=value;return S_OK;}
    HRESULT STDMETHODCALLTYPE SetFrequency(DWORD)noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Stop()noexcept override{playing=false;++stops;return S_OK;}
    HRESULT STDMETHODCALLTYPE Unlock(void* a,DWORD an,void* b,DWORD bn)noexcept override{assert(a==samples.data()&&an==samples.size()&&!b&&!bn);return S_OK;}
    HRESULT STDMETHODCALLTYPE Restore()noexcept override{lost=false;++restores;return S_OK;}
};
struct Device final:IDirectSound {
    Buffer buffers[8];unsigned created=0;bool fail=false;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void**)noexcept override{return E_NOINTERFACE;}
    ULONG STDMETHODCALLTYPE AddRef()noexcept override{return 1;}
    ULONG STDMETHODCALLTYPE Release()noexcept override{return 1;}
    HRESULT STDMETHODCALLTYPE CreateSoundBuffer(const DSBUFFERDESC* desc,IDirectSoundBuffer** out,IUnknown* outer)noexcept override{
        *out=nullptr;if(fail)return E_FAIL;assert(!outer&&created<8&&desc->dwBufferBytes==16886);
        assert(desc->lpwfxFormat->wFormatTag==WAVE_FORMAT_PCM&&desc->lpwfxFormat->nChannels==1&&desc->lpwfxFormat->wBitsPerSample==16);
        assert((desc->dwFlags&(DSBCAPS_CTRLVOLUME|DSBCAPS_CTRLPAN))==(DSBCAPS_CTRLVOLUME|DSBCAPS_CTRLPAN));
        auto& buffer=buffers[created++];buffer.rate=desc->lpwfxFormat->nSamplesPerSec;buffer.samples.resize(desc->dwBufferBytes);*out=&buffer;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCaps(DSCAPS*)noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE DuplicateSoundBuffer(IDirectSoundBuffer*,IDirectSoundBuffer**)noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetCooperativeLevel(HWND,DWORD)noexcept override{return S_OK;}
    HRESULT STDMETHODCALLTYPE Compact()noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetSpeakerConfig(DWORD*)noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetSpeakerConfig(DWORD)noexcept override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Initialize(const GUID*)noexcept override{return E_NOTIMPL;}
};
}
int main(){
    wchar_t temp[MAX_PATH]{},folder[MAX_PATH]{};assert(GetTempPathW(MAX_PATH,temp)&&GetTempFileNameW(temp,L"vrs",0,folder));
    assert(DeleteFileW(folder)&&CreateDirectoryW(folder,nullptr));
    const std::wstring sub=std::wstring(folder)+L"\\interaction-audio";assert(CreateDirectoryW(sub.c_str(),nullptr));
    const std::wstring ini=std::wstring(folder)+L"\\hands.ini",asset=sub+L"\\stungun-crackle.wav";
    Device device;MeleeAudio::device=&device;MeleeAudio::Configure(.65f);bool started=true;
    assert(!MeleeAudio::LoadStunAsset(ini.c_str())&&!MeleeAudio::TickStun(0,true,0,.3f,started)&&!started&&!device.created);
    std::vector<unsigned char> wave(44+16886);auto put16=[&](unsigned at,unsigned v){wave[at]=static_cast<unsigned char>(v);wave[at+1]=static_cast<unsigned char>(v>>8);};
    auto put32=[&](unsigned at,unsigned v){put16(at,v);put16(at+2,v>>16);};
    std::memcpy(wave.data(),"RIFF",4);put32(4,unsigned(wave.size()-8));std::memcpy(wave.data()+8,"WAVEfmt ",8);
    put32(16,16);put16(20,1);put16(22,1);put32(24,22050);put32(28,44100);put16(32,2);put16(34,16);
    std::memcpy(wave.data()+36,"data",4);put32(40,16886);for(unsigned i=44;i<wave.size();++i)wave[i]=static_cast<unsigned char>(i);
    auto write=[&](unsigned size){HANDLE file=CreateFileW(asset.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);assert(file!=INVALID_HANDLE_VALUE);
        DWORD written=0;assert(WriteFile(file,wave.data(),size,&written,nullptr)&&written==size);CloseHandle(file);};
    write(unsigned(wave.size()));assert(MeleeAudio::LoadStunAsset(ini.c_str()));
    device.fail=true;assert(MeleeAudio::TickStun(0,true,0,.3f,started)&&!started&&!device.created);device.fail=false;
    assert(MeleeAudio::TickStun(0,true,.5f,.3f,started)&&started&&device.created==1);
    auto& left=device.buffers[0];assert(left.playing&&left.plays==1&&left.pan==900&&!std::memcmp(left.samples.data(),wave.data()+44,left.samples.size()));
    const auto nearby=left.volume;
    for(unsigned i=0;i<20;++i)assert(MeleeAudio::TickStun(0,true,-.5f,3,started)&&!started&&left.plays==1);
    assert(left.volume<nearby&&left.pan==-900); // Updating a held hand moves the existing finite voice.
    left.playing=false;left.lost=true;assert(MeleeAudio::TickStun(0,true,0,.3f,started)&&started&&left.plays==2&&left.restores==1);
    assert(MeleeAudio::TickStun(1,true,0,.3f,started)&&started&&device.created==2&&device.buffers[1].plays==1);
    assert(MeleeAudio::TickStun(0,false,0,0,started)&&!started&&!left.playing&&device.buffers[1].playing);
    assert(MeleeAudio::TickStun(0,true,0,.3f,started)&&started&&left.plays==3); // Fresh trigger / exact item receipt can restart after Stop.
    assert(MeleeAudio::TickStun(0,true,std::numeric_limits<float>::quiet_NaN(),0,started)&&!started&&!left.playing);
    MeleeAudio::Configure(0);assert(MeleeAudio::TickStun(1,true,0,.3f,started)&&!started&&!device.buffers[1].playing);
    MeleeAudio::Configure(.65f);
    write(20);assert(!MeleeAudio::LoadStunAsset(ini.c_str())&&left.releases==1&&device.buffers[1].releases==1);
    assert(!MeleeAudio::TickStun(0,true,0,.3f,started)&&!started); // Damaged asset restores the native fallback.
    write(unsigned(wave.size()));
    const wchar_t* names[]{L"hit-fist.wav",L"hit-weapon.wav",L"hit-blade.wav"};
    std::vector<unsigned char> original[3];
    for(unsigned i=0;i<3;++i){
        auto bytes=wave;bytes[44]=static_cast<unsigned char>(80+i);original[i].assign(bytes.begin()+44,bytes.end());
        // Actual game cues have differing rates; they must never silently use
        // synthesis or play at the wrong pitch just because they are not 22050.
        const unsigned rates[]{16764,19272,44100};
        for(unsigned b=0;b<4;++b){bytes[24+b]=static_cast<unsigned char>(rates[i]>>(b*8));bytes[28+b]=static_cast<unsigned char>((rates[i]*2)>>(b*8));}
        const auto path=sub+L"\\"+names[i];
        HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);assert(file!=INVALID_HANDLE_VALUE);
        DWORD written=0;assert(WriteFile(file,bytes.data(),DWORD(bytes.size()),&written,nullptr)&&written==bytes.size());CloseHandle(file);
    }
    Device impacts;MeleeAudio::device=&impacts;assert(MeleeAudio::LoadStunAsset(ini.c_str()));
    assert(MeleeAudio::ImpactAssets()==7);
    using Family=PhysicalMeleeLogic::Family;
    const Family families[]{Family::Fist,Family::GunButt,Family::Hammer,Family::Bat,Family::Heavy,Family::Blade};
    const unsigned mapping[]{0,1,1,1,1,2};
    for(unsigned i=0;i<6;++i){
        assert(MeleeAudio::Play(families[i],1,0,.3f)&&impacts.created==i+1);
        assert(impacts.buffers[i].samples==original[mapping[i]]); // Exact asset, never the procedural fallback or another weapon family.
        const unsigned rates[]{16764,19272,44100};assert(impacts.buffers[i].rate==rates[mapping[i]]);
    }
    for(auto*& voice:MeleeAudio::voices)if(voice){assert(voice->Stop()==S_OK);voice=nullptr;}
    for(auto*& voice:MeleeAudio::stunVoices)voice=nullptr;
    for(const auto* name:names)assert(DeleteFileW((sub+L"\\"+name).c_str()));
    MeleeAudio::device=nullptr;assert(DeleteFileW(asset.c_str())&&RemoveDirectoryW(sub.c_str())&&RemoveDirectoryW(folder));
    std::puts("Stungun PCM playback: original bytes, finite per-hand voices, completion-only repetition, spatial updates, immediate cancellation and native fallback PASS");
}
