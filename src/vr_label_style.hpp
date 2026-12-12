#pragma once
#include <windows.h>
#include <algorithm>
#include "vr_ui_style.hpp"
namespace VRLabelStyle {
inline int Paint(HDC dc,int y,const wchar_t* key,const wchar_t* caption,int maximum=1000){
    const auto font=CreateFontW(-30,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Tahoma");
    const auto oldFont=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SIZE size{};GetTextExtentPoint32W(dc,caption,lstrlenW(caption),&size);
    SIZE keySize{};GetTextExtentPoint32W(dc,key,lstrlenW(key),&keySize);
    const int chip=lstrlenW(key)>4?int(keySize.cx)+20:lstrlenW(key)>1?82:44,width=std::min(maximum,int(size.cx)+chip+58);
    SetTextColor(dc,VRUIStyle::Ink);RECT text{chip+38,y+8,width-12,y+56};DrawTextW(dc,caption,-1,&text,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
    const auto keyFont=CreateFontW(lstrlenW(key)>1?-23:-28,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Tahoma");
    SelectObject(dc,keyFont);SetTextColor(dc,VRUIStyle::Ink);RECT button{12,y+10,12+chip,y+54};DrawTextW(dc,key,-1,&button,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    SelectObject(dc,oldFont);if(keyFont)DeleteObject(keyFont);if(font)DeleteObject(font);return width;
}
}
