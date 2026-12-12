#pragma once
#include "../../src/game_address.hpp"
#include "../../src/game_signature.hpp"
#include "MinHook.h"
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <cstring>

// A native mission can request a fight position while the matching actor
// still has an empty target. This routine dereferences the RefToPtr result
// before checking it, so skip only that missing-target call.
namespace HostageFightGuard {
namespace Detail {
constexpr unsigned UpdateRva = 0x256550;
constexpr unsigned ResolveRva = 0xE5BE0;
constexpr unsigned FightTableRva = 0x39DB9C;
constexpr unsigned MemberCount = 0x4E8;
constexpr unsigned FirstMember = 0x38;
constexpr unsigned MemberSize = 0x18;
constexpr unsigned TargetRef = 0x10; // Serialized as rTarget by ZFightController.
constexpr unsigned MaxMembers = (MemberCount - FirstMember) / MemberSize;

using Update = void(__thiscall*)(void*, std::uint32_t);
using Resolve = std::uintptr_t(__cdecl*)(std::uint32_t);
inline Update original = nullptr;
inline Resolve resolve = nullptr;
inline std::uintptr_t gameFightTable = 0;

template<class T>
bool Read(std::uintptr_t address, T& data) {
    SIZE_T got = 0;
    return address >= 0x10000 && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
        &data, sizeof(data), &got) && got == sizeof(data);
}

template<class Reader, class Resolver>
bool MissingTarget(std::uintptr_t group, std::uint32_t member, Reader read, Resolver lookup) {
    unsigned count = 0;
    if (!group || !read(group + MemberCount, count) || count > MaxMembers) return false;
    for (unsigned index = 0; index < count; ++index) {
        const auto record = group + FirstMember + index * MemberSize;
        std::uint32_t key = 0;
        if (!read(record, key)) return false;
        if (key != member) continue;
        std::uint32_t target = 0;
        return read(record + TargetRef, target) && (!target || !lookup(target));
    }
    return false;
}

inline void __fastcall CheckTarget(void* group, void*, std::uint32_t member) {
    const auto object = reinterpret_cast<std::uintptr_t>(group);
    std::uintptr_t table = 0;
    if (Read(object, table) && table == gameFightTable &&
        MissingTarget(object, member, [](auto at, auto& value) { return Read(at, value); }, resolve)) return;
    original(group, member);
}

template<std::size_t Size>
bool Match(std::uintptr_t image, unsigned rva, const unsigned char (&expected)[Size]) {
    unsigned char bytes[Size]{};
    return Read(GameAddress::At(image,rva),bytes)&&GameSignature::Match(rva,bytes,expected,Size);
}
} // namespace Detail

inline bool Install(std::uintptr_t image) {
    using namespace Detail;
    if (original) return true;
    if(!image||GameAddress::SelectedBase()!=image||
       (GameAddress::SelectedKind()!=GameProfile::Kind::Legacy&&!GameAddress::IsSteam()))
        return false;
    constexpr unsigned char search[]{0x83,0xec,0x28,0x55,0x57,0x8b,0xf9,0x8b,0x97,0xe8,0x04,0x00,0x00,
        0x33,0xed,0x33,0xc0,0x3b,0xd5,0x0f,0x8e,0x1c,0x01,0x00,0x00,0x53,0x8d,0x4f,0x38,0x56,0x8b,0xff,
        0x8b,0x5c,0x24,0x3c,0x3b,0x19,0x74,0x12,0x40,0x83,0xc1,0x18,0x3b,0xc2,0x7c,0xf0};
    constexpr unsigned char select[]{0x83,0xf8,0xff,0x0f,0x84,0xf0,0x00,0x00,0x00,0x33,0xc9,0x8d,0x44,0x40,0x09,
        0x8b,0x04,0xc7,0x8d,0xb7,0xf0,0x04,0x00,0x00};
    constexpr unsigned char use[]{0x50,0x89,0x44,0x24,0x14,0x89,0x4a,0x2c,0xe8,0x0f,0xf6,0xe8,0xff,0x8d,0x56,0x34,
        0x83,0xc4,0x04,0x52,0x8b,0xc8,0x89,0x6a,0x08,0x89,0x6a,0x04,0x89,0x2a,0xe8,0xf9,0x02,0xe9,0xff};
    constexpr unsigned char exit[]{0x5e,0x5b,0x5f,0x5d,0x83,0xc4,0x28,0xc2,0x04,0x00};
    constexpr unsigned char refLookup[]{0xa1,0xc0,0xa0,0x8b,0x00,0x85,0xc0,0x75,0x01,0xcc,0x8b,0x44,0x24,0x04};
    if (!Match(image, UpdateRva, search) || !Match(image, 0x25658A, select) || !Match(image, 0x2565C4, use) ||
        !Match(image, 0x256683, exit) || !Match(image, ResolveRva, refLookup)) return false;

    const auto table=GameAddress::At(image,FightTableRva);
    std::uintptr_t type = 0, save = 0, load = 0;
    if(!table||!Read(table-4,type)||type!=GameAddress::At(image,0x3CF5A4)||
       !Read(table+8,save)||save!=GameAddress::At(image,0x256740)||
       !Read(table+16,load)||load!=GameAddress::At(image,0x256690))return false;

    auto* target=reinterpret_cast<void*>(GameAddress::At(image,UpdateRva));
    gameFightTable = table;
    resolve=reinterpret_cast<Resolve>(GameAddress::At(image,ResolveRva));
    if (MH_CreateHook(target, reinterpret_cast<void*>(&CheckTarget), reinterpret_cast<void**>(&original)) != MH_OK) {
        original = nullptr;
        resolve = nullptr;
        gameFightTable = 0;
        return false;
    }
    if (MH_EnableHook(target) == MH_OK) return true;
    MH_RemoveHook(target);
    original = nullptr;
    resolve = nullptr;
    gameFightTable = 0;
    return false;
}
} // namespace HostageFightGuard
