#pragma once
#include <cstdint>
namespace HandsNativeLaser {
struct Frame {
    bool configured=false;
    std::uintptr_t player=0,weapons[2]{};
    unsigned mask=0;
    float start[2][3]{},end[2][3]{};
};
using ReadFrame=bool(*)(Frame&);
bool Install(std::uintptr_t exeBase,ReadFrame reader);
bool Installed();
struct Stats {bool installed=false;unsigned long draws=0,rays[2]{},rejected=0;};
Stats Snapshot();
}
