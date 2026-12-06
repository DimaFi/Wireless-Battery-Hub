#pragma once
#include <map>
#include <string>
#include <cstdint>

// Protocol metadata lives with the receiver and is released on removal.
struct DriverCache {
    std::map<unsigned short, std::uint64_t> audezeFirstSeen;
    std::map<unsigned short, std::wstring> jabraNames;
    const wchar_t* endgameName = nullptr;
};
