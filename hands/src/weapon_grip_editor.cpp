#include "weapon_grip_editor.hpp"
#include "weapon_grip_direct.hpp"
#include "weapon_grip_tuning.hpp"
#include <atomic>
#include <cstdio>
#include <vector>
namespace GripEditor {namespace {
SRWLOCK lock=SRWLOCK_INIT;
GripBridge::State state{};
WeaponGrip::Library saved,working;
std::map<WeaponGrip::ProfileId,bool> dirty;
wchar_t file[MAX_PATH]{},temporary[MAX_PATH]{};
std::atomic<unsigned> pending{0};
bool loadFailed=false,armed=false;int direction=0;unsigned previousButtons=0;DWORD repeatAt=0;
bool directSaving=false;
GripTuning::Settings tuning;
wchar_t tuningFile[MAX_PATH]{},tuningStatus[MAX_PATH]{};
std::string tuningText,lastTuningStatus;
DWORD tuningReadAt=0;unsigned tuningRevision=0;
const char* tuningResult="missing";
bool tuningParsed=false;
int lastTunedType=-1,lastTunedHand=-1;std::uint32_t observedVariant=0,lastTunedVariant=0,lastObservedVariant=0;int lastObservedType=-1;
// Called only by the input worker. Never read files on the animation thread.
void PollTuning(bool force=false){
    const DWORD now=GetTickCount();if(!force&&now-tuningReadAt<250)return;tuningReadAt=now;
    const HANDLE h=CreateFileW(tuningFile,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h!=INVALID_HANDLE_VALUE){
        LARGE_INTEGER size{};DWORD got=0;std::string bytes;
        const bool bounded=GetFileSizeEx(h,&size)&&size.QuadPart>0&&size.QuadPart<=65536;
        if(bounded)bytes.resize(static_cast<size_t>(size.QuadPart));
        const bool ok=bounded&&ReadFile(h,&bytes[0],static_cast<DWORD>(bytes.size()),&got,nullptr)&&got==bytes.size();CloseHandle(h);
        if(ok){if(force||bytes!=tuningText){GripTuning::Settings next;
            tuningParsed=GripTuning::Parse(bytes,next);
            if(tuningParsed){AcquireSRWLockExclusive(&lock);tuning=next;++tuningRevision;ReleaseSRWLockExclusive(&lock);}
            tuningText=bytes;}tuningResult=tuningParsed?"loaded":"invalid_keep_previous";}
        else tuningResult="unreadable_keep_previous";
    }else tuningResult="missing_keep_previous";
    if(h==INVALID_HANDLE_VALUE&&tuningText.empty())return;
    AcquireSRWLockShared(&lock);
    const auto weaponSection=lastObservedType>=0?"Weapon_"+std::to_string(lastObservedType):std::string("unavailable");
    const auto variantSection=lastObservedVariant?weaponSection+".Variant_"+std::to_string(lastObservedVariant):std::string("unavailable");
    std::ostringstream out;out<<"[Status]\nState="<<tuningResult<<"\nRevision="<<tuningRevision<<"\nEnabled="<<tuning.enabled
        <<"\nObservedWeaponType="<<(state.valid?state.type:-1)<<"\nLastAppliedWeaponType="<<lastTunedType
        <<"\nObservedVariant="<<observedVariant<<"\nLastAppliedVariant="<<lastTunedVariant
        <<"\nLastObservedWeaponType="<<lastObservedType<<"\nLastObservedVariant="<<lastObservedVariant
        <<"\nWeaponSectionLeft="<<weaponSection<<".LeftForegrip"
        <<"\nWeaponSectionRight="<<weaponSection<<".RightForegrip"
        <<"\nVariantSectionLeft="<<variantSection<<".LeftForegrip"
        <<"\nVariantSectionRight="<<variantSection<<".RightForegrip"
        <<"\nLastAppliedHand="<<(lastTunedHand==0?"Left":lastTunedHand==1?"Right":"none")<<"\nRefreshMs=250\n";
    ReleaseSRWLockShared(&lock);const auto status=out.str();
    if(status!=lastTuningStatus){FILE* f=_wfopen(tuningStatus,L"wb");if(f){const auto count=std::fwrite(status.data(),1,status.size(),f);const bool ok=std::fclose(f)==0;if(ok&&count==status.size())lastTuningStatus=status;}}
}
struct DirectState {
    std::uintptr_t player=0;
    std::uint32_t calibration=0;
    int owner=-1,contact=0;
    WeaponGrip::ProfileId id{-1};
    WeaponGrip::Frame frozen{};
    WeaponGrip::Profile before{};
    bool dirty=false,hadProfile=false;
} direct;
WeaponGrip::ProfileId CurrentProfile(){return {state.type,observedVariant};}
WeaponGrip::Profile& EditableProfile(){
    return working.try_emplace(CurrentProfile(),state.profile).first->second;
}
void CancelDirect(){
    if(state.directReady){
        if(direct.hadProfile)working[direct.id]=direct.before;
        else working.erase(direct.id);
        dirty[direct.id]=direct.dirty;state.profile=direct.before;state.dirty=direct.dirty;
    }
    state.direct=state.directReady=state.directValid=state.open=0;direct={};directSaving=false;armed=false;
}
bool Write(const WeaponGrip::Library& values){
    const auto text=WeaponGrip::Serialize(values);const auto h=CreateFileW(temporary,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(h==INVALID_HANDLE_VALUE)return false;
    DWORD written=0;const bool ok=WriteFile(h,text.data(),static_cast<DWORD>(text.size()),&written,nullptr)&&written==text.size()&&FlushFileBuffers(h);CloseHandle(h);
    if(ok&&MoveFileExW(temporary,file,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;DeleteFileW(temporary);return false;
}
}
void Initialize(const wchar_t* folder){
    swprintf(tuningFile,MAX_PATH,L"%ls\\grip-tuning.ini",folder);swprintf(tuningStatus,MAX_PATH,L"%ls\\grip-tuning-status.ini",folder);
    tuning={};tuningParsed=false;tuningText.clear();lastTuningStatus.clear();tuningReadAt=0;tuningRevision=0;lastTunedType=lastTunedHand=-1;observedVariant=lastTunedVariant=lastObservedVariant=0;lastObservedType=-1;
    wchar_t ini[MAX_PATH]{};swprintf(ini,MAX_PATH,L"%ls\\hands.ini",folder);
    const bool legacy=GetPrivateProfileIntW(L"GripEditor",L"LegacyUI",0,ini)!=0;
    swprintf(file,MAX_PATH,L"%ls\\weapon-grips.ini",folder);swprintf(temporary,MAX_PATH,L"%ls\\weapon-grips.ini.tmp",folder);
    FILE* f=_wfopen(file,L"rb");WeaponGrip::Library values;bool failed=false;
    if(f){std::string text;char buffer[4096];std::size_t count=0;while((count=std::fread(buffer,1,sizeof(buffer),f))){text.append(buffer,count);if(text.size()>1024*1024){failed=true;break;}}failed=failed||std::ferror(f);std::fclose(f);failed=failed||!WeaponGrip::Parse(text,values);}
    else failed=GetFileAttributesW(file)!=INVALID_FILE_ATTRIBUTES;
    AcquireSRWLockExclusive(&lock);state={};state.legacyUI=legacy;state.showZones=legacy;direct={};directSaving=false;pending=0;dirty.clear();saved=working=values;loadFailed=failed;state.status=failed?3:0;ReleaseSRWLockExclusive(&lock);
    PollTuning(true);
}
bool TuneForegrip(int type,int hand,const WeaponGrip::Frame& frame,float units,HandsMath::Transform& wrist,std::uint32_t variant){
    AcquireSRWLockExclusive(&lock);
    const bool changed=!state.open&&GripTuning::Apply(tuning,type,hand,frame,units,wrist,variant);
    if(changed){lastTunedType=type;lastTunedHand=hand;lastTunedVariant=variant;}
    ReleaseSRWLockExclusive(&lock);return changed;
}
bool Read(GripBridge::State* out){if(!out||out->bytes!=sizeof(*out)||out->version!=GripBridge::Version)return false;AcquireSRWLockShared(&lock);*out=state;ReleaseSRWLockShared(&lock);return true;}
bool Command(std::uint32_t version,std::uint32_t commands){if(version!=GripBridge::Version||!commands||(commands&~511u))return false;pending.fetch_or(commands);return true;}
bool Open(){AcquireSRWLockShared(&lock);const bool value=state.open;ReleaseSRWLockShared(&lock);return value;}
bool LegacyUI(){AcquireSRWLockShared(&lock);const bool value=state.legacyUI;ReleaseSRWLockShared(&lock);return value;}
bool Profile(int type,WeaponGrip::Profile& out,std::uint32_t variant,bool* exactVariant){
    AcquireSRWLockShared(&lock);
    const WeaponGrip::ProfileId id{type,variant};
    const auto found=WeaponGrip::Find(working,id);
    const bool editing=state.open&&state.type==type&&(!variant||variant==observedVariant);
    const bool ok=found!=working.end()&&(found->second.enabled||editing);
    if(ok)out=found->second;
    if(exactVariant)*exactVariant=ok&&variant&&found->first.variant==variant;
    ReleaseSRWLockShared(&lock);
    return ok;
}
void Observe(int type,std::uint32_t ref,int owner,const WeaponGrip::Profile& seed,const WeaponGrip::Frame& weapon,float units,std::uint32_t tick,bool valid,std::uint32_t variant){
    AcquireSRWLockExclusive(&lock);
    // Lock selection while editing; another item never receives the old edits.
    if(state.open&&state.type>=0&&(type!=state.type||ref!=state.ref||(valid&&variant!=observedVariant))){if(state.direct)CancelDirect();state.valid=0;ReleaseSRWLockExclusive(&lock);return;}
    if(state.open&&!valid){state.valid=0;ReleaseSRWLockExclusive(&lock);return;}
    if(state.type!=type||observedVariant!=variant)state.status=loadFailed?3:0;
    observedVariant=valid?variant:0;if(valid&&type>=0){lastObservedType=type;lastObservedVariant=variant;}state.type=type;state.ref=ref;state.owner=owner;state.tick=tick;state.valid=valid;state.weapon=state.directReady?direct.frozen:weapon;state.units=units;
    if(type>=0&&valid){
        const auto id=CurrentProfile();
        state.dirty=dirty[id];
        const auto found=WeaponGrip::Find(working,id);
        state.profile=found!=working.end()?found->second:WeaponGrip::Valid(seed)?seed:WeaponGrip::Profile{};
        // A newly observed gun may publish its authored fore-end one frame later.
        // Until calibration starts, keep the seed in sync with native geometry.
        if(!state.legacyUI&&!state.open&&!state.dirty&&!state.profile.enabled&&WeaponGrip::Valid(seed))
            for(int socket=0;socket<2;++socket)state.profile.sockets[socket]=seed.sockets[socket];
        if(!state.profile.modelValid&&seed.modelValid){state.profile.modelValid=1;state.profile.model=seed.model;}
        // Keep the native seed current until calibration starts. Copy an
        // inherited profile only if the current variant is actually edited.
        if(found==working.end()||(found->first.variant==id.variant&&!state.dirty))
            working[id]=state.profile;
    }
    ReleaseSRWLockExclusive(&lock);
}
void Tick(){
    PollTuning();
    const auto commands=pending.exchange(0);
    WeaponGrip::Library toSave;bool save=false,finishDirect=false;WeaponGrip::ProfileId saveId{-1};unsigned saveRef=0;
    AcquireSRWLockExclusive(&lock);
    const auto id=CurrentProfile();
    if(state.direct&&GetTickCount()-state.tick>250)CancelDirect();
    const bool cancelled=state.direct&&(commands&(GripBridge::Toggle|GripBridge::Close));
    if(cancelled)CancelDirect();
    if(!cancelled&&state.legacyUI&&(commands&GripBridge::Toggle)){state.open=!state.open;armed=false;direction=0;previousButtons=0;}
    if(commands&GripBridge::Close){state.open=0;armed=false;}
    if(!cancelled&&(commands&GripBridge::Direct)){
        if(state.direct){
            if(state.directReady&&state.directValid&&state.valid&&GetTickCount()-state.tick<=200&&!loadFailed){toSave=saved;toSave[id]=EditableProfile();save=finishDirect=true;}
            else state.status=loadFailed?3:4;
        }else if(state.valid&&state.owner>=0&&GetTickCount()-state.tick<=200){direct.frozen=state.weapon;state.open=state.direct=1;state.directReady=state.directValid=0;state.status=0;armed=false;}
    }
    if(state.direct&&(commands&GripBridge::SwitchHand)&&state.directReady){state.hand=1-state.hand;state.socket=state.hand==static_cast<unsigned>(direct.owner)?direct.contact:1-direct.contact;state.directValid=0;}
    if(state.open&&!state.direct){
        if(commands&GripBridge::Previous)state.row=(state.row+WeaponGrip::Rows-1)%WeaponGrip::Rows;
        if(commands&GripBridge::Next)state.row=(state.row+1)%WeaponGrip::Rows;
        const bool edit=(commands&(GripBridge::Decrease|GripBridge::Increase|GripBridge::Accept))!=0;
        const int d=commands&GripBridge::Decrease?-1:commands&GripBridge::Increase?1:0;
        if(edit&&state.valid&&GetTickCount()-state.tick<=200){
            auto& profile=EditableProfile();
            if(state.row==0)state.socket=1-state.socket;
            else if(state.row==1){} // Read-only weapon identity.
            else if(state.row==6)state.hand=1-state.hand;
            else if(state.row==15)state.fine=!state.fine;
            else if(state.row==17&&(commands&GripBridge::Accept)){
                if(!loadFailed){toSave=saved;toSave[id]=profile;save=true;}else state.status=3;
            }else if(state.row==18&&(commands&GripBridge::Accept)){
                const auto found=WeaponGrip::Find(saved,id);profile=found==saved.end()?WeaponGrip::Profile{}:found->second;state.dirty=0;dirty[id]=false;state.status=0;
            }else if(state.row==19&&(commands&GripBridge::Accept)){
                profile=WeaponGrip::Profile{};state.dirty=1;dirty[id]=true;state.status=0;
            }else if(state.row==20&&(commands&GripBridge::Accept)){state.open=0;armed=false;}
            else if(state.row==21)state.showZones=!state.showZones;
            else if(WeaponGrip::Edit(profile,state.row,state.socket,state.hand,d,state.fine)){if(state.row!=16)profile.enabled=1;state.dirty=1;dirty[id]=true;state.status=0;}
            state.profile=profile;
        }
    }
    if(save){saveId=id;saveRef=state.ref;directSaving=finishDirect;}
    ReleaseSRWLockExclusive(&lock);
    if(save){const bool ok=Write(toSave);AcquireSRWLockExclusive(&lock);
        if(ok){saved=toSave;working[saveId]=toSave[saveId];dirty[saveId]=false;}
        if(state.type==saveId.type&&observedVariant==saveId.variant&&state.ref==saveRef){if(ok){state.dirty=0;state.profile=working[saveId];if(finishDirect){state.direct=state.directReady=state.directValid=state.open=0;direct={};}}state.status=ok?1:2;}
        directSaving=false;ReleaseSRWLockExclusive(&lock);}
}
void SuspendDirect(){AcquireSRWLockExclusive(&lock);if(state.direct)CancelDirect();ReleaseSRWLockExclusive(&lock);}
bool DirectPose(const DirectSample& in,WeaponGrip::Profile& profile,WeaponGrip::Frame& frozen,int& hand,int& socket){
    AcquireSRWLockExclusive(&lock);
    if(!state.direct){ReleaseSRWLockExclusive(&lock);return false;}
    if(!in.allowed||!in.player||in.type!=state.type||in.ref!=state.ref||in.owner<0||in.owner>1||in.contact<0||in.contact>1||
       (state.directReady&&(direct.player!=in.player||direct.calibration!=in.calibration||direct.owner!=in.owner))){CancelDirect();ReleaseSRWLockExclusive(&lock);return false;}
    if(!state.directReady){
        direct.player=in.player;direct.calibration=in.calibration;direct.owner=in.owner;direct.contact=in.contact;
        direct.id=CurrentProfile();direct.hadProfile=working.count(direct.id)!=0;
        direct.before=EditableProfile();direct.dirty=dirty[direct.id];
        state.hand=in.supporting&&in.contact==0?1-in.owner:in.owner;state.socket=in.supporting?1:in.contact;state.directReady=1;
    }
    hand=static_cast<int>(state.hand);socket=static_cast<int>(state.socket);frozen=direct.frozen;
    if(!in.active[hand]){CancelDirect();ReleaseSRWLockExclusive(&lock);return false;}
    auto& current=EditableProfile();
    auto next=current;
    if(!directSaving){
        state.directValid=WeaponGrip::Capture(next,socket,hand,frozen,in.hands[hand],in.units);
        if(state.directValid){current=next;dirty[CurrentProfile()]=true;state.dirty=1;if(state.status!=2&&state.status!=3)state.status=0;}
        else state.status=4;
    }
    profile=current;state.profile=profile;state.weapon=frozen;state.tick=in.tick;state.units=in.units;
    ReleaseSRWLockExclusive(&lock);return true;
}
void Input(float x,float y,unsigned buttons,bool ready,std::uint32_t now){
    if(!Open()||!ready||!std::isfinite(x)||!std::isfinite(y)){armed=false;direction=0;previousButtons=buttons;return;}
    if(!armed){if(!buttons&&std::fabs(x)<.25f&&std::fabs(y)<.25f)armed=true;previousButtons=buttons;return;}
    const int next=std::max(std::fabs(x),std::fabs(y))<.6f?0:std::fabs(y)>=std::fabs(x)?(y>0?1:2):(x<0?3:4);
    if(next&&(next!=direction||now-repeatAt>=180)){Command(GripBridge::Version,next==1?GripBridge::Previous:next==2?GripBridge::Next:next==3?GripBridge::Decrease:GripBridge::Increase);repeatAt=now;}
    direction=next;if((buttons&1)&&!(previousButtons&1))Command(GripBridge::Version,GripBridge::Accept);
    if((buttons&2)&&!(previousButtons&2))Command(GripBridge::Version,GripBridge::Close);previousButtons=buttons;
}
}
