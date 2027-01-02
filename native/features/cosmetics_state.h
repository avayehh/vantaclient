// SPDX-License-Identifier: GPL-3.0-or-later
// The two small text files shared with the launcher. Keep in step with src/Vareon.Core/Cosmetics.cs.
#pragma once
#include <sstream>
#include <string>
#include <vector>

namespace vareon::cosmetics {
struct Item { std::string id, name, file; bool owned = false; };
struct State { std::string cape; bool physics = false; }; // an empty cape means none

inline std::string Trim(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}

// catalogue.txt: id|name|file|owned
inline std::vector<Item> ParseCatalogue(const std::string& text) {
    std::vector<Item> items; std::istringstream lines(text); std::string line;
    while (std::getline(lines, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == '#') continue;
        std::istringstream fields(line); std::string id, name, file, owned;
        if (!std::getline(fields, id, '|') || !std::getline(fields, name, '|') || !std::getline(fields, file, '|') || !std::getline(fields, owned, '|')) continue;
        if (id.empty() || id == "none" || file.find_first_of("/\\:") != std::string::npos) continue;
        items.push_back({id, name, file, owned == "1"});
    }
    return items;
}

// cosmetics.txt: cape=<id or none> and movement=<static or physics>.
// Earlier builds wrote a single number: 0 for no cape, 1 for the Vareon cape.
inline State ParseState(const std::string& text) {
    State s; std::istringstream lines(text); std::string line;
    while (std::getline(lines, line)) {
        line = Trim(line);
        if (line == "1") s.cape = "vareon";
        else if (line.rfind("cape=", 0) == 0) s.cape = line.substr(5) == "none" ? "" : line.substr(5);
        else if (line.rfind("movement=", 0) == 0) s.physics = line.substr(9) == "physics";
    }
    return s;
}
inline std::string WriteState(const State& s) {
    return "cape=" + (s.cape.empty() ? std::string("none") : s.cape) + "\nmovement=" + (s.physics ? "physics" : "static") + "\n";
}
// Animated capes: one delay in milliseconds per line, one line per frame
inline std::vector<int> ParseDelays(const std::string& text, int frames) {
    std::vector<int> delays; std::istringstream lines(text); std::string line;
    while ((int)delays.size() < frames) {
        int value = 100;
        if (std::getline(lines, line)) { std::istringstream number(line); if (!(number >> value)) value = 100; }
        delays.push_back(value < 20 ? 20 : value > 60000 ? 60000 : value);
    }
    return delays;
}
inline int FrameAt(const std::vector<int>& delays, unsigned long long ms) {
    unsigned long long total = 0; for (int d : delays) total += d;
    if (!total) return 0;
    ms %= total;
    for (int i = 0; i < (int)delays.size(); ++i) { if (ms < (unsigned long long)delays[i]) return i; ms -= delays[i]; }
    return 0;
}
inline bool Owned(const std::vector<Item>& items, const std::string& id) {
    for (const auto& item : items) if (item.id == id) return item.owned;
    return false;
}
}
