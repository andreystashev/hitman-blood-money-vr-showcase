#pragma once
#include <cstdint>

namespace NativeModifiers {
bool Install(std::uintptr_t exe,void (*log)(const char*));
}
