#pragma once
#include "weapon_grip_profile.hpp"
#include <cstdlib>

namespace GripTuning {
struct Pose { float cm[3]{},degrees[3]{}; };
struct Settings { bool enabled=true;Pose hands[2]{};std::map<int,std::map<int,Pose>> weapons;std::map<std::pair<int,std::uint32_t>,std::map<int,Pose>> variants; };
inline std::string Trim(std::string s){const auto a=s.find_first_not_of(" \t\r");return a==s.npos?"":s.substr(a,s.find_last_not_of(" \t\r")-a+1);}
inline bool Parse(const std::string& text,Settings& out){
    if(text.empty()||text.size()>65536)return false;
    Settings next;std::string section,line;std::istringstream in(text.rfind("\xEF\xBB\xBF",0)==0?text.substr(3):text);
    bool seen=false;int type=-1,hand=-1;std::uint32_t variant=0;
    while(std::getline(in,line)){
        line=Trim(line.substr(0,line.find_first_of(";#")));if(line.empty())continue;
        if(line.front()=='['){if(line.back()!=']')return false;section=line.substr(1,line.size()-2);type=hand=-1;variant=0;
            if(section=="Live"){seen=true;continue;}
            auto name=section;
            if(name.rfind("Weapon_",0)==0){const auto dot=name.find('.');if(dot==name.npos)return false;
                const auto id=name.substr(7,dot-7);if(id.empty()||id.find_first_not_of("0123456789")!=id.npos)return false;
                try{type=std::stoi(id);}catch(...){return false;}if(type<0||type>65535)return false;name=name.substr(dot+1);
                if(name.rfind("Variant_",0)==0){const auto end=name.find('.');if(end==name.npos)return false;const auto key=name.substr(8,end-8);
                    if(key.empty()||key.find_first_not_of("0123456789")!=key.npos)return false;
                    try{const auto n=std::stoull(key);if(!n||n>0xffffffffULL)return false;variant=static_cast<std::uint32_t>(n);}catch(...){return false;}name=name.substr(end+1);}}
            if(name=="LeftForegrip")hand=0;else if(name=="RightForegrip")hand=1;else return false;
            if(type>=0){if(variant){if(next.variants.size()>=256&&!next.variants.count({type,variant}))return false;
                    const auto w=next.weapons.find(type);const auto base=w!=next.weapons.end()&&w->second.count(hand)?w->second.at(hand):next.hands[hand];next.variants[{type,variant}][hand]=base;}
                else{if(next.weapons.size()>=256&&!next.weapons.count(type))return false;next.weapons[type][hand]=next.hands[hand];}}
            seen=true;continue;
        }
        const auto eq=line.find('=');if(eq==line.npos)return false;const auto key=Trim(line.substr(0,eq)),value=Trim(line.substr(eq+1));
        std::istringstream number(value);number.imbue(std::locale::classic());float v=0;if(!(number>>v))return false;number>>std::ws;if(!number.eof()||!std::isfinite(v))return false;
        if(section=="Live"){if(key!="Enabled"||(v!=0&&v!=1))return false;next.enabled=v!=0;continue;}
        if(hand<0)return false;auto& p=type<0?next.hands[hand]:variant?next.variants[{type,variant}][hand]:next.weapons[type][hand];bool found=false;
        const char* offsets[]{"RightCm","UpCm","ForwardCm"};const char* angles[]{"RotateXDeg","RotateYDeg","RotateZDeg"};
        for(int a=0;a<3;++a){if(key==offsets[a]){if(std::fabs(v)>25)return false;p.cm[a]=v;found=true;}
            if(key==angles[a]){if(std::fabs(v)>180)return false;p.degrees[a]=v;found=true;}}
        if(!found)return false;
    }
    if(!seen)return false;out=next;return true;
}
inline Pose Select(const Settings& s,int type,int hand,std::uint32_t variant=0){auto v=s.variants.find({type,variant});if(v!=s.variants.end()&&v->second.count(hand))return v->second.at(hand);auto w=s.weapons.find(type);if(w!=s.weapons.end()){auto h=w->second.find(hand);if(h!=w->second.end())return h->second;}return s.hands[hand];}
inline bool Apply(const Settings& settings,int type,int hand,const WeaponGrip::Frame& weapon,float units,HandsMath::Transform& wrist,std::uint32_t variant=0){
    if(!settings.enabled||hand<0||hand>1||!std::isfinite(units)||units<=0||!HandsMath::Detail::ValidTransform(wrist,false))return false;
    const auto pose=Select(settings,type,hand,variant);bool changed=false;for(int a=0;a<3;++a)changed|=pose.cm[a]!=0||pose.degrees[a]!=0;if(!changed)return false;
    if(!HandsMath::Detail::Orthonormal(weapon.basis,false))return false;
    auto next=wrist;float cm[3]{};WeaponGrip::Vector(weapon,pose.cm,cm);for(int a=0;a<3;++a)next.position[a]+=cm[a]*units/100.f;
    for(int row=0;row<3;++row){float local[3]{};WeaponGrip::Local(weapon,wrist.rotation+row*3,local);WeaponGrip::Rotate(local,pose.degrees);WeaponGrip::Vector(weapon,local,next.rotation+row*3);}
    if(!HandsMath::Detail::ValidTransform(next,false))return false;wrist=next;return true;
}
}
