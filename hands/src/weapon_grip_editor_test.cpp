#include "weapon_grip_editor.hpp"
#include <cassert>
#include <cstdio>
#include <string>
namespace {
GripBridge::State Read(){GripBridge::State s;assert(GripEditor::Read(&s));return s;}
void DoCommand(unsigned c){assert(GripEditor::Command(GripBridge::Version,c));GripEditor::Tick();}
void Row(unsigned n){while(Read().row!=n)DoCommand(GripBridge::Next);}
void Observe(int type=4,unsigned ref=55,std::uint32_t variant=0){WeaponGrip::Frame f;f.origin[1]=140;GripEditor::Observe(type,ref,1,{},f,100,GetTickCount(),true,variant);}
void TuneCases(const wchar_t* folder){
    wchar_t ini[MAX_PATH]{},status[MAX_PATH]{};swprintf(ini,MAX_PATH,L"%ls\\grip-tuning.ini",folder);swprintf(status,MAX_PATH,L"%ls\\grip-tuning-status.ini",folder);
    auto write=[&](const char* text){FILE* f=_wfopen(ini,L"wb");assert(f);std::fputs(text,f);std::fclose(f);};
    auto tick=[](){Sleep(260);GripEditor::Tick();};
    auto wrist=[](){HandsMath::Transform value{};const float basis[9]{0,0,1,0,1,0,1,0,0};std::memcpy(value.rotation,basis,sizeof(basis));return value;};
    GripEditor::Initialize(folder);write("[Live]\nEnabled=1\n[LeftForegrip]\nRightCm=2\n[RightForegrip]\nRightCm=-3\n");tick();
    WeaponGrip::Frame frame{};auto left=wrist(),right=wrist();assert(GripEditor::TuneForegrip(6,0,frame,100,left)&&left.position[0]==2);
    assert(GripEditor::TuneForegrip(6,1,frame,100,right)&&right.position[0]==-3);
    write("[LeftForegrip]\nRightCm=5\n");tick();left=wrist();assert(GripEditor::TuneForegrip(6,0,frame,100,left)&&left.position[0]==5);
    write("[LeftForegrip]\nRightCm=nan\n");tick();left=wrist();assert(GripEditor::TuneForegrip(6,0,frame,100,left)&&left.position[0]==5);
    assert(GetPrivateProfileIntW(L"Status",L"Revision",0,status)==2);
    Observe();DoCommand(GripBridge::Direct);left=wrist();assert(!GripEditor::TuneForegrip(6,0,frame,100,left));DoCommand(GripBridge::Close);
    write("[Live]\nEnabled=0\n");tick();left=wrist();assert(!GripEditor::TuneForegrip(6,0,frame,100,left)&&left.position[0]==0);
    DeleteFileW(ini);DeleteFileW(status);GripEditor::Initialize(folder);
}
void DirectCases(const wchar_t* folder){
    for(int owner=0;owner<2;++owner)for(int contact=0;contact<2;++contact)for(bool support:{false,true}){
        GripEditor::Initialize(folder);WeaponGrip::Frame weapon;weapon.origin[1]=140;
        GripEditor::Observe(4,55,owner,{},weapon,100,GetTickCount(),true);DoCommand(GripBridge::Direct);
        GripEditor::DirectSample sample;sample.player=47;sample.calibration=7;sample.type=4;sample.ref=55;sample.owner=owner;
        sample.contact=contact;sample.supporting=support;sample.allowed=true;sample.weapon=weapon;sample.tick=GetTickCount();
        WeaponGrip::Profile pose;for(int h=0;h<2;++h){sample.active[h]=true;HandsMath::ControllerGripAxes(h,sample.axes[h]);
            assert(WeaponGrip::Wrist(pose,h==owner?contact:1-contact,h,weapon,100,sample.hands[h]));}
        WeaponGrip::Profile profile;WeaponGrip::Frame frozen;int hand=-1,socket=-1;
        // Native weapon attacher axes can differ from the physical controller axes.
        for(auto& axes:sample.axes){const float native[9]{0,0,1,0,1,0,1,0,0};std::memcpy(axes,native,sizeof(native));}
        sample.weapon.origin[0]+=34; // First frame after opening may already lose two-hand aim.
        assert(GripEditor::DirectPose(sample,profile,frozen,hand,socket));
        assert(frozen.origin[0]==weapon.origin[0]);
        HandsMath::Transform rendered{};assert(WeaponGrip::Wrist(profile,socket,hand,frozen,100,rendered));
        for(int a=0;a<9;++a)assert(std::fabs(rendered.rotation[a]-sample.hands[hand].rotation[a])<.001f);
        assert(hand==(support&&contact==0?1-owner:owner)&&socket==(support?1:contact));
        const auto before=Read();sample.weapon.origin[0]+=200;sample.hands[hand].position[0]+=5;sample.tick=GetTickCount();
        assert(GripEditor::DirectPose(sample,profile,frozen,hand,socket));assert(frozen.origin[0]==weapon.origin[0]);
        assert(Read().dirty&&Read().directValid&&Read().profile.sockets[socket].hands[hand].offset[0]>.049f&&Read().profile.sockets[socket].position[0]==0);
        DoCommand(GripBridge::SwitchHand);assert(Read().hand!=before.hand&&!Read().directValid);
        assert(GripEditor::DirectPose(sample,profile,frozen,hand,socket));
        GripEditor::SuspendDirect();assert(!GripEditor::Open()&&!Read().direct); // Focus/menu cancellation rolls back session edits.
        WeaponGrip::Profile restored;assert(!GripEditor::Profile(4,restored)||!Read().dirty);
    }
    GripEditor::Initialize(folder);Observe();DoCommand(GripBridge::Direct);
    GripEditor::DirectSample sample;sample.player=47;sample.calibration=7;sample.type=4;sample.ref=55;sample.owner=1;sample.allowed=true;sample.tick=GetTickCount();
    sample.weapon.origin[1]=140;
    for(int h=0;h<2;++h){sample.active[h]=true;HandsMath::ControllerGripAxes(h,sample.axes[h]);WeaponGrip::Profile p;assert(WeaponGrip::Wrist(p,h==1?0:1,h,sample.weapon,100,sample.hands[h]));}
    WeaponGrip::Profile profile;WeaponGrip::Frame frozen;int hand=-1,socket=-1;
    assert(GripEditor::DirectPose(sample,profile,frozen,hand,socket));DoCommand(GripBridge::Direct);
    assert(Read().status==1&&!Read().open&&!Read().dirty);GripEditor::Initialize(folder);Observe();assert(GripEditor::Profile(4,profile));
    DoCommand(GripBridge::Direct);assert(GripEditor::DirectPose(sample,profile,frozen,hand,socket));
    sample.calibration++;assert(!GripEditor::DirectPose(sample,profile,frozen,hand,socket)&&!GripEditor::Open());
}
}
int main(){
    wchar_t temp[MAX_PATH]{},folder[MAX_PATH]{},file[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);swprintf(folder,MAX_PATH,L"%lsGripEditor-%lu",temp,GetCurrentProcessId());assert(CreateDirectoryW(folder,nullptr));swprintf(file,MAX_PATH,L"%ls\\weapon-grips.ini",folder);
    GripEditor::Initialize(folder);Observe();assert(!GripEditor::Open()&&!GripEditor::LegacyUI()&&!Read().showZones);
    TuneCases(folder);Observe();
    WeaponGrip::Profile lateSeed;lateSeed.sockets[1].position[2]=.44f;
    GripEditor::Observe(4,55,1,lateSeed,{},100,GetTickCount(),true);
    assert(Read().profile.sockets[1].position[2]==.44f);Observe();
    DoCommand(GripBridge::Toggle);assert(!GripEditor::Open());DoCommand(GripBridge::Direct);assert(GripEditor::Open()&&Read().direct);
    DoCommand(GripBridge::Toggle);assert(!GripEditor::Open()); // F4 remains a cancel key, never opens legacy UI.
    wchar_t controls[MAX_PATH]{};swprintf(controls,MAX_PATH,L"%ls\\hands.ini",folder);
    assert(WritePrivateProfileStringW(L"GripEditor",L"LegacyUI",L"1",controls));
    GripEditor::Initialize(folder);Observe();assert(GripEditor::LegacyUI());WeaponGrip::Profile p;assert(!GripEditor::Profile(4,p));
    assert(!GripEditor::Command(GripBridge::Version+1,GripBridge::Toggle));assert(!GripEditor::Command(GripBridge::Version,512));
    DoCommand(GripBridge::Toggle);assert(GripEditor::Open()&&GripEditor::Profile(4,p));
    // Held inputs on entry/focus return cannot silently edit a weapon.
    GripEditor::Input(1,0,1,true,GetTickCount());GripEditor::Tick();assert(Read().row==0);
    GripEditor::Input(0,0,0,true,GetTickCount());GripEditor::Input(0,-1,0,true,GetTickCount()+1);GripEditor::Tick();assert(Read().row==1);
    Row(4);DoCommand(GripBridge::Increase);assert(Read().dirty&&Read().profile.sockets[1].position[2]>.30f);
    Row(17);Observe();DoCommand(GripBridge::Accept);assert(Read().status==1&&!Read().dirty&&GetFileAttributesW(file)!=INVALID_FILE_ATTRIBUTES);
    GripEditor::Initialize(folder);Observe();assert(GripEditor::Profile(4,p)&&p.sockets[1].position[2]>.30f);
    DoCommand(GripBridge::Toggle);Row(4);const float saved=p.sockets[1].position[2];DoCommand(GripBridge::Increase);Row(18);Observe();DoCommand(GripBridge::Accept);assert(Read().profile.sockets[1].position[2]==saved);
    // Object/weapon change while open invalidates the preview, never retargets edits.
    const auto old=Read();Observe(5,77);assert(!Read().valid&&Read().type==4);DoCommand(GripBridge::Increase);assert(Read().profile.sockets[1].position[2]==old.profile.sockets[1].position[2]);DoCommand(GripBridge::Close);
    // Saving a different fore-end on the same weapon preserves the
    // existing profile and cannot retarget an open editing session.
    Observe(4,55,401);DoCommand(GripBridge::Toggle);Row(4);DoCommand(GripBridge::Increase);
    Row(17);Observe(4,55,401);DoCommand(GripBridge::Accept);assert(Read().status==1&&!Read().dirty);
    GripEditor::Initialize(folder);
    bool exact=false;
    assert(GripEditor::Profile(4,p,401,&exact)&&exact&&p.sockets[1].position[2]>saved);
    assert(GripEditor::Profile(4,p,402,&exact)&&!exact&&p.sockets[1].position[2]==saved);
    Observe(4,55,401);DoCommand(GripBridge::Toggle);Observe(4,55,402);
    assert(!Read().valid);DoCommand(GripBridge::Close);
    DeleteFileW(file);DirectCases(folder);
    FILE* f=_wfopen(file,L"wb");assert(f);std::fputs("[GripProfiles]\nVersion=999\n",f);std::fclose(f);GripEditor::Initialize(folder);Observe();DoCommand(GripBridge::Toggle);Row(17);DoCommand(GripBridge::Accept);assert(Read().status==3);f=_wfopen(file,L"rb");assert(f);char bytes[99]{};std::fread(bytes,1,98,f);std::fclose(f);assert(std::string(bytes).find("999")!=std::string::npos);
    DeleteFileW(file);DeleteFileW(controls);assert(RemoveDirectoryW(folder));std::puts("Grip editor: legacy UI disabled by default, direct keys, atomic save/reload, explicit save/cancel, invalid file protection, object lock and neutral input PASS");
}
