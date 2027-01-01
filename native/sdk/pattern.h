// SPDX-License-Identifier: GPL-3.0-or-later
// Byte-pattern matching. No Windows dependencies, so it can be tested anywhere.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace vareon {
// "48 8B ? ? 90" -> bytes, with -1 for a wildcard. Empty result means the text is malformed.
inline std::vector<int> ParsePattern(const std::string& text) {
    std::vector<int> out;
    for (size_t i = 0; i < text.size();) {
        if (text[i] == ' ') { ++i; continue; }
        size_t end = text.find(' ', i);
        if (end == std::string::npos) end = text.size();
        std::string part = text.substr(i, end - i);
        if (part == "?" || part == "??") out.push_back(-1);
        else {
            char* stop = nullptr; long value = std::strtol(part.c_str(), &stop, 16);
            if (part.size() != 2 || *stop || value < 0) return {};
            out.push_back((int)value);
        }
        i = end;
    }
    if (out.empty() || out.front() < 0) return {};
    return out;
}

// Appends the address of every match, stopping once `limit` have been collected
inline void FindAll(const uint8_t* data, size_t size, const std::vector<int>& pattern,
                    std::vector<const uint8_t*>& out, size_t limit = 64) {
    if (pattern.empty() || size < pattern.size()) return;
    for (size_t i = 0; i + pattern.size() <= size && out.size() < limit; ++i) {
        if (data[i] != pattern[0]) continue;
        size_t j = 1;
        while (j < pattern.size() && (pattern[j] < 0 || data[i + j] == pattern[j])) ++j;
        if (j == pattern.size()) out.push_back(data + i);
    }
}

// Follows a RIP-relative operand: a 32-bit displacement at `at + offset`, relative to the byte after it
inline const uint8_t* Relative(const uint8_t* at, size_t offset) {
    int32_t disp = (int32_t)((uint32_t)at[offset] | (uint32_t)at[offset + 1] << 8 |
                             (uint32_t)at[offset + 2] << 16 | (uint32_t)at[offset + 3] << 24);
    return at + offset + 4 + disp;
}
}
