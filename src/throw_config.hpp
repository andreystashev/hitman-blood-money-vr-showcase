#pragma once
#include <windows.h>
#include <cmath>
#include <cwchar>

// One parser for the [Interaction] throw physics shared by hands and reload,
// so both DLLs can never disagree about the same hands.ini values.
namespace ThrowConfig {
struct State {
    bool enabled=true;
    float minimum=.12f,maximum=14.f,gain=2.2f,upwardGain=1.05f;
};
inline State Load(const wchar_t* ini) {
    State s;
    s.enabled=GetPrivateProfileIntW(L"Interaction",L"ImmersiveThrow",1,ini)!=0;
    wchar_t text[64]{};wchar_t* end=nullptr;
    const auto number=[&](const wchar_t* key,float fallback,float low,float high){
        GetPrivateProfileStringW(L"Interaction",key,L"",text,64,ini);
        if(!text[0])return fallback;
        const float value=std::wcstof(text,&end);
        return end!=text&&!*end&&std::isfinite(value)&&value>=low&&value<=high?value:fallback;
    };
    s.minimum=number(L"ThrowMinimumSpeedMeters",s.minimum,0,2);
    s.maximum=number(L"ThrowMaximumSpeedMeters",s.maximum,2,20);
    s.gain=number(L"ThrowVelocityGain",s.gain,.25f,4);
    s.upwardGain=number(L"ThrowUpwardGain",s.upwardGain,1,3);
    return s;
}
}
