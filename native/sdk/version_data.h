// SPDX-License-Identifier: GPL-3.0-or-later
// Reads a version data file. Only "name": "value" string pairs matter, and names are unique.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <map>
#include <string>

namespace vareon {
inline std::map<std::string, std::string> ParseVersionData(const std::string& json) {
    std::map<std::string, std::string> out;
    size_t i = 0;
    auto quoted = [&](std::string& value) {
        if (i >= json.size() || json[i] != '"') return false;
        size_t end = json.find('"', i + 1);
        if (end == std::string::npos) return false;
        value = json.substr(i + 1, end - i - 1); i = end + 1; return true;
    };
    auto space = [&] { while (i < json.size() && (json[i] == ' ' || json[i] == '\n' || json[i] == '\r' || json[i] == '\t')) ++i; };
    while ((i = json.find('"', i)) != std::string::npos) {
        std::string name, value;
        if (!quoted(name)) break;
        space();
        if (i >= json.size() || json[i] != ':') continue;
        ++i; space();
        if (quoted(value)) out[name] = value;
    }
    return out;
}

// Accepts "0x838" or "13". Returns false for anything else.
inline bool ParseNumber(const std::string& text, uint32_t& out) {
    if (text.empty()) return false;
    char* stop = nullptr; unsigned long value = std::strtoul(text.c_str(), &stop, 0);
    if (*stop || value > 0x100000) return false;
    out = (uint32_t)value; return true;
}
}
