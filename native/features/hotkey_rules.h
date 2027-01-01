// SPDX-License-Identifier: GPL-3.0-or-later
// Command hotkey data, file format and matching. No Windows dependencies.
#pragma once
#include <cstdio>
#include <string>
#include <vector>

namespace vareon {
constexpr int Ctrl = 1, Shift = 2, Alt = 4;
constexpr size_t MaxCommand = 256;

struct Hotkey { int mods = 0, key = 0; std::string command; };

inline bool IsModifierKey(int vk) { return (vk >= 0x10 && vk <= 0x12) || (vk >= 0xA0 && vk <= 0xA5) || vk == 0x5B || vk == 0x5C; }

// Trims, drops control characters and adds the leading slash. Empty means there is no command.
inline std::string CleanCommand(const std::string& text) {
    std::string out;
    for (unsigned char c : text) if (c >= 0x20 && c != 0x7F) out += (char)c;
    size_t first = out.find_first_not_of(' '), last = out.find_last_not_of(' ');
    if (first == std::string::npos) return "";
    out = out.substr(first, last - first + 1);
    if (out[0] != '/') out.insert(out.begin(), '/');
    if (out.size() == 1 || out.size() > MaxCommand) return "";
    return out;
}

// One hotkey per line: "<modifiers> <key> <command>"
inline std::string WriteHotkey(const Hotkey& h) { return std::to_string(h.mods) + " " + std::to_string(h.key) + " " + h.command; }

inline bool ReadHotkey(const std::string& line, Hotkey& h) {
    int mods = 0, key = 0, used = 0;
    if (std::sscanf(line.c_str(), "%d %d %n", &mods, &key, &used) != 2 || !used) return false;
    if (mods < 0 || mods > 7 || key <= 0 || key > 255 || IsModifierKey(key)) return false;
    std::string command = CleanCommand(line.substr(used));
    if (command.empty()) return false;
    h = {mods, key, command}; return true;
}

// Index of the hotkey with exactly these keys, or -1. `skip` ignores the one being edited.
inline int FindHotkey(const std::vector<Hotkey>& all, int mods, int key, int skip = -1) {
    for (int i = 0; i < (int)all.size(); ++i) if (i != skip && all[i].mods == mods && all[i].key == key) return i;
    return -1;
}

// Which hotkey a key press fires. Holding sprint or sneak must not stop a plain hotkey working,
// so those modifiers are ignored when nothing matches with them.
inline int MatchHotkey(const std::vector<Hotkey>& all, int mods, int key, int movement) {
    int found = FindHotkey(all, mods, key);
    return found >= 0 ? found : FindHotkey(all, mods & ~movement, key);
}
}
