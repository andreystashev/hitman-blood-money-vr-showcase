#pragma once
#include "vr_context_ui.hpp"
#include <cwchar>
namespace VRContextUILabels {
struct Label {const wchar_t* key;const wchar_t* verb;};
inline void MenuCaption(const wchar_t (&source)[160],wchar_t (&out)[160]){
    unsigned size=0;
    for(unsigned i=0;i<159&&source[i];++i){
        wchar_t c=source[i];
        if(c==L'\r'||c==L'\n'||c==L'\t'||c==0x00a0)c=L' ';
        if(c<L' '||c==0x7f||c==0xfeff||(c==L' '&&(!size||out[size-1]==L' ')))continue;
        out[size++]=c;
    }
    if(size&&out[size-1]==L' ')--size;
    out[size]=0;
}
inline Label Describe(VRContextUI::Action action){
    using A=VRContextUI::Action;
    switch(action){
    case A::PickupWeapon:return {L"GRIP",L"Pick up weapon"};
    case A::PickupItem:return {L"GRIP",L"Pick up item"};
    case A::Collect:return {L"GRIP",L"Collect"};
    case A::Drag:return {L"GRIP",L"Drag body"};
    case A::Clothes:return {L"Y",L""}; // Selected in the same held native menu.
    case A::Hide:return {L"Y",L"Hide body"};
    case A::ReloadRight:return {L"A",L"Reload"};
    case A::MoveRightForReload:return {L"GRIP",L"Move to right hand"};
    case A::Release:return {L"GRIP",L"Release body"};
    case A::Support:return {L"GRIP",L"Support weapon"};
    case A::Open:case A::Close:case A::Use:case A::Talk:return {L"Y",L""};
    case A::Stow:return {L"A",L"Store in inventory"};
    case A::TakeMagazine:return {L"A",L"Take magazine"};
    case A::Climb:case A::StoreWeapon:return {L"Y",L""};
    case A::RackSlide:return {L"GRIP",L"Rack slide"};
    default:return {L"",L""};
    }
}
inline Label Describe(const VRContextUI::Hint& hint,unsigned row){
    if(row>1)return {L"",L""};
    auto label=Describe(row?hint.secondary:hint.primary);
    if(hint.caption[row][0]&&std::wmemchr(hint.caption[row],0,160))label.verb=hint.caption[row];
    switch(hint.key[row]){
    case VRContextUI::Key::X:label.key=L"X";break;
    case VRContextUI::Key::Y:label.key=L"Y";break;
    case VRContextUI::Key::Grip:label.key=L"GRIP";break;
    case VRContextUI::Key::A:label.key=L"A";break;
    case VRContextUI::Key::GripA:label.key=L"GRIP + A";break;
    case VRContextUI::Key::GripX:label.key=L"GRIP + X";break;
    case VRContextUI::Key::ReleaseGrip:label.key=L"RELEASE GRIP";break;
    default:break;
    }
    return label;
}
inline const wchar_t* Text(VRContextUI::Action action){return Describe(action).verb;}
inline constexpr const wchar_t* Alarm=L"ALERT";
}
