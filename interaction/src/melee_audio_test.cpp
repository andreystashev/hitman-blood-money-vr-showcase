#include "melee_audio_logic.hpp"
#include "stun_audio_logic.hpp"
#include "retail_action_audio.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
int main(int argc,char** argv){
    {
        std::vector<std::uint8_t> header(80),encoded(1024);
        std::memcpy(header.data()+4,"cue.wav",8);
        auto put=[&](unsigned at,unsigned value){for(unsigned i=0;i<4;++i)header[at+i]=std::uint8_t(value>>(i*8));};
        put(12,4);put(16,0x11);put(20,22050);put(24,4);put(28,10);put(32,1024);put(36,1);put(40,100);put(44,5);put(48,1024);put(52,2041);
        RetailActionAudio::Record record;StunAudioLogic::Clip clip;
        assert(RetailActionAudio::Find(header.data(),header.size(),"cue.wav",1124,record));
        encoded[0]=0xE8;encoded[1]=3;encoded[4]=0x10;
        assert(RetailActionAudio::Decode(record,encoded.data(),encoded.size(),clip)&&clip.rate==22050&&clip.samples.size()==10);
        assert(ReloadWave::U16(clip.samples.data())==1000&&ReloadWave::U16(clip.samples.data()+2)==1000&&ReloadWave::U16(clip.samples.data()+4)==1002);
        encoded[2]=89;assert(!RetailActionAudio::Decode(record,encoded.data(),encoded.size(),clip)&&clip.samples.empty());encoded[2]=0;
        assert(!RetailActionAudio::Decode(record,encoded.data(),encoded.size()-1,clip));
        assert(!RetailActionAudio::Find(header.data(),header.size(),"missing",1124,record));
        assert(!RetailActionAudio::Find(header.data(),header.size(),"cue.wav",1123,record));
        put(32,0xffffffff);assert(!RetailActionAudio::Find(header.data(),header.size(),"cue.wav",1124,record));
    }
    // Optional local comparison with an independent ADPCM decoder; no game
    // resource is added to Git or required by the synthetic regression.
    if(argc==3){
        const std::string base=argv[1];std::ifstream h(base+".WHD",std::ios::binary),w(base+".WAV",std::ios::binary);assert(h&&w);
        const std::vector<std::uint8_t> header((std::istreambuf_iterator<char>(h)),{});
        w.seekg(0,std::ios::end);const auto size=w.tellg();assert(size>0);
        const char* names[]{"Character/Punch/Punch_Body2.wav","Character/Punch/Punch_Body_Weapon1.wav",
            "Weapons/Knives/Knife_Stab/Knife_Stab_002.wav","Machines/Electric_ShortCircut/Machine_El_ShortCircuit_010.wav"};
        for(unsigned i=0;i<4;++i){
            RetailActionAudio::Record record;StunAudioLogic::Clip clip;
            assert(RetailActionAudio::Find(header.data(),header.size(),names[i],std::uint64_t(size),record));
            std::vector<std::uint8_t> bytes(record.bytes);w.seekg(record.offset);assert(w.read(reinterpret_cast<char*>(bytes.data()),bytes.size()));
            assert(RetailActionAudio::Decode(record,bytes.data(),bytes.size(),clip));
            std::ofstream out(std::string(argv[2])+"/cue-"+std::to_string(i)+".pcm",std::ios::binary);assert(out);
            out.write(reinterpret_cast<const char*>(clip.samples.data()),clip.samples.size());assert(out);
            std::printf("Retail cue %u: %u Hz, %u samples PASS\n",i,record.rate,record.samples);
        }
    }
    using F=PhysicalMeleeLogic::Family;
    std::int16_t previous[MeleeAudioLogic::Count]{};
    for(F family:{F::Blade,F::Hammer,F::Bat,F::Heavy}){
        std::int16_t samples[MeleeAudioLogic::Count]{};MeleeAudioLogic::Generate(family,samples);
        double energy=0,tail=0,sum=0;int peak=0;
        for(unsigned i=0;i<MeleeAudioLogic::Count;++i){const int v=samples[i];energy+=v*v;sum+=v;peak=std::max(peak,std::abs(v));if(i>3000)tail+=v*v;}
        assert(samples[0]==0&&samples[MeleeAudioLogic::Count-1]==0&&energy>1e7&&peak<30000);
        assert(tail<energy*.02&&std::fabs(sum/MeleeAudioLogic::Count)<300);
        assert(std::memcmp(samples,previous,sizeof(samples))!=0);std::memcpy(previous,samples,sizeof(samples));
    }
    {
        std::vector<std::uint8_t> wave(44+16886);auto put16=[&](unsigned at,unsigned v){wave[at]=std::uint8_t(v);wave[at+1]=std::uint8_t(v>>8);};
        auto put32=[&](unsigned at,unsigned v){put16(at,v);put16(at+2,v>>16);};
        std::memcpy(wave.data(),"RIFF",4);put32(4,unsigned(wave.size()-8));std::memcpy(wave.data()+8,"WAVEfmt ",8);
        put32(16,16);put16(20,1);put16(22,1);put32(24,22050);put32(28,44100);put16(32,2);put16(34,16);
        std::memcpy(wave.data()+36,"data",4);put32(40,16886);StunAudioLogic::Clip clip;
        assert(StunAudioLogic::Decode(wave.data(),wave.size(),clip)&&clip.rate==22050&&clip.channels==1&&clip.samples.size()==16886);
        put16(22,2);put16(32,4);put32(28,88200);assert(!StunAudioLogic::Decode(wave.data(),wave.size(),clip)&&clip.samples.empty());
        put16(22,1);put16(32,2);put32(28,44100);put16(34,4);assert(!StunAudioLogic::Decode(wave.data(),wave.size(),clip));
        put16(34,16);assert(!StunAudioLogic::Decode(wave.data(),wave.size()-1,clip));
        put32(24,8000);put32(28,16000);assert(!StunAudioLogic::Decode(wave.data(),wave.size(),clip)); // Too long to own a finite crackle voice.
        assert(!StunAudioLogic::Decode(nullptr,0,clip));
        assert(StunAudioLogic::Gain(.65f,.3f)>StunAudioLogic::Gain(.65f,2));
    }
    MeleeAudioLogic::Generate(F::None,previous);for(auto v:previous)assert(v==0);
    for(F family:{F::Blade,F::Hammer,F::Bat,F::Heavy}){
        std::int16_t a[MeleeAudioLogic::Count]{},b[MeleeAudioLogic::Count]{};
        MeleeAudioLogic::Generate(family,a,1);MeleeAudioLogic::Generate(family,b,2);
        assert(std::memcmp(a,b,sizeof(a))!=0);
        double body=0;for(unsigned i=330;i<1800;++i)body+=double(a[i])*a[i];
        assert(body>1e8); // Audible body after the attack, including blades.
    }
    std::puts("Melee contact cues: distinct tools, bounded levels, no DC/pop and short decay PASS");
}
