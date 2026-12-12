#pragma once
#include "prop_grab_logic.hpp"
namespace PropGrab {
struct Stats {bool installed=false,enabled=false;PropGrip::Stats grip{};
    unsigned scanned=0,physical=0,eligible=0;std::uint32_t nearestRef=0;
    float nearestMeters=-1;unsigned nearestReason=0,nearestTypeId=0;char nearestName[96]{};};
bool Initialize(std::uintptr_t exe,const wchar_t* ini);
void Tick(const PropGrip::Frame&);
Stats Snapshot();
}
