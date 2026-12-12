#pragma once
#include <cwchar>
#include <initializer_list>
namespace RendererIdentity {
enum class Kind { Original, DXVK, D3D9On12, OriginalWgc, Unknown };
inline bool SystemD3D9(Kind kind){return kind==Kind::Original||kind==Kind::OriginalWgc;}
inline const wchar_t* Name(Kind kind){
    switch(kind){case Kind::Original:return L"Original";case Kind::OriginalWgc:return L"Original (WGC)";case Kind::DXVK:return L"DXVK";case Kind::D3D9On12:return L"D3D9On12";default:return L"Unknown";}
}
inline Kind Parse(const wchar_t* text){
    for(auto kind:{Kind::Original,Kind::OriginalWgc,Kind::DXVK,Kind::D3D9On12})if(!_wcsicmp(text,Name(kind)))return kind;
    return Kind::Unknown;
}
// vendor/dxvk-x86/provenance.json: pinned DXVK 3.1.1 x86 D3D9 DLL.
inline constexpr const char* DXVKDllSha256="265888c31ca78dffa290c39cb7e50bfb02762590e41927906e46fb32f01497fa";
inline constexpr const char* On12DllSha256="c5334b75bb6d3af9d955aa50b7bb38ee93b62265e4fad0c35e7772bd05a149c3";
}
