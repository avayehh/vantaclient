// SPDX-License-Identifier: GPL-3.0-or-later
#include "command_hotkeys.h"
#include "hotkey_rules.h"
#include "../sdk/sdk.h"
#include "imgui.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>

namespace vareon::hotkeys {
std::atomic<bool> capturing{false};
namespace {
std::mutex lock; // the keyboard hook and the render thread both use what follows
std::vector<Hotkey> all;
std::vector<ULONGLONG> lastFired;
std::map<int, std::string> gameBindings;
bool enabled = true;
int capturedKey, capturedMods;

// editor state, render thread only
bool editing; int editIndex = -1; char text[MaxCommand + 1]; Hotkey draft;

std::wstring File() {
    wchar_t root[MAX_PATH]{}; GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
    std::wstring dir = std::wstring(root) + L"\\Vareon"; CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\hotkeys.txt";
}

// Written beside the real file and then swapped in, so a crash can't leave half a file
bool Store() {
    std::wstring temp = File() + L".tmp";
    {
        std::ofstream out(temp.c_str(), std::ios::trunc);
        out << "enabled " << (enabled ? 1 : 0) << "\n";
        for (const Hotkey& h : all) out << WriteHotkey(h) << "\n";
        if (!out.flush()) return false;
    }
    return MoveFileExW(temp.c_str(), File().c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

std::string KeyName(int mods, int vk) {
    std::string name = std::string(mods & Ctrl ? "Ctrl + " : "") + (mods & Alt ? "Alt + " : "") + (mods & Shift ? "Shift + " : "");
    UINT scan = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC_EX); char key[64] = "";
    if (!GetKeyNameTextA(((scan & 0xFF) << 16) | ((scan & 0xE000) ? 1 << 24 : 0), key, 64)) snprintf(key, 64, "Key %d", vk);
    return name + key;
}

// Keys that may never be a hotkey
const char* Blocked(int mods, int vk, const Keys& keys) {
    if (vk == keys.menu) return "That key opens the Vareon menu.";
    if (vk == keys.snapLook) return "That key is used by Snap Look.";
    if (vk == keys.zoom) return "That key is used by Zoom.";
    if (vk == VK_F3) return "F3 toggles the debug screen.";
    if ((mods & Alt) && (vk == VK_F4 || vk == VK_TAB)) return "Windows uses that combination.";
    return nullptr;
}
}

void Load() {
    std::lock_guard<std::mutex> g(lock);
    std::ifstream in(File().c_str()); std::string line;
    all.clear();
    while (std::getline(in, line)) {
        Hotkey h; int on = 0;
        if (sscanf_s(line.c_str(), "enabled %d", &on) == 1) enabled = on != 0;
        else if (ReadHotkey(line, h) && FindHotkey(all, h.mods, h.key) < 0) all.push_back(h);
    }
    lastFired.assign(all.size(), 0);
}

bool& Enabled() { return enabled; }
void SaveEnabled() { std::lock_guard<std::mutex> g(lock); Store(); }

void Capture(int vk, int mods) {
    std::lock_guard<std::mutex> g(lock);
    if (vk != VK_ESCAPE) { capturedKey = vk; capturedMods = mods; }
    capturing = false;
}

bool Press(int vk, int mods, const Keys& keys) {
    std::string command;
    {
        std::lock_guard<std::mutex> g(lock);
        if (!enabled || !sdk::CommandsAvailable()) return false;
        int movement = 0;
        for (int key : {keys.sprint, keys.sneak}) {
            if (key == VK_LCONTROL || key == VK_RCONTROL) movement |= Ctrl;
            if (key == VK_LSHIFT || key == VK_RSHIFT) movement |= Shift;
        }
        int i = MatchHotkey(all, mods, vk, movement);
        if (i < 0 || Blocked(all[i].mods, vk, keys)) return false;
        ULONGLONG now = GetTickCount64();
        if (now - lastFired[i] >= 1000) { lastFired[i] = now; command = all[i].command; }
    }
    if (!command.empty()) sdk::SendCommand(command);
    return true;
}

void ClearGameBindings() { std::lock_guard<std::mutex> g(lock); gameBindings.clear(); }
void SetGameBinding(int vk, const std::string& action) { std::lock_guard<std::mutex> g(lock); gameBindings[vk] = action; }

void Closed() { capturing = false; editing = false; }

void Editor(const Keys& keys) {
    std::lock_guard<std::mutex> g(lock);
    if (ImGui::Checkbox("Enabled", &enabled)) Store();
    std::string status = sdk::Status();
    ImGui::TextWrapped("Sending: %s", status.c_str());

    if (!editing) {
        if (ImGui::Button("New hotkey")) { editing = true; editIndex = -1; draft = {}; text[0] = 0; capturedKey = 0; }
        ImGui::BeginChild("list");
        int remove = -1;
        for (int i = 0; i < (int)all.size(); ++i) {
            ImGui::PushID(i);
            if (ImGui::Button("Edit")) {
                editing = true; editIndex = i; draft = all[i]; capturedKey = 0;
                snprintf(text, sizeof(text), "%s", all[i].command.c_str());
            }
            ImGui::SameLine(); if (ImGui::Button("Delete")) remove = i;
            ImGui::SameLine(); ImGui::Text("%s", KeyName(all[i].mods, all[i].key).c_str());
            ImGui::SameLine(); ImGui::TextUnformatted(all[i].command.c_str());
            if (const char* why = Blocked(all[i].mods, all[i].key, keys)) ImGui::TextWrapped("Not active: %s", why);
            ImGui::PopID();
        }
        if (all.empty()) ImGui::TextUnformatted("No hotkeys yet");
        ImGui::EndChild();
        if (remove >= 0) { all.erase(all.begin() + remove); lastFired.assign(all.size(), 0); Store(); }
        return;
    }

    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##command", "/command", text, sizeof(text));
    if (capturedKey && !capturing) { draft.mods = capturedMods; draft.key = capturedKey; capturedKey = 0; }
    std::string label = capturing ? "Press a key (Esc cancels)" : draft.key ? "Key: " + KeyName(draft.mods, draft.key) : "Assign key";
    label += "###key";
    if (ImGui::Button(label.c_str())) { capturedKey = 0; capturing = true; }

    std::string command = CleanCommand(text);
    const char* blocked = draft.key ? Blocked(draft.mods, draft.key, keys) : nullptr;
    int taken = draft.key ? FindHotkey(all, draft.mods, draft.key, editIndex) : -1;
    if (blocked) ImGui::TextWrapped("%s", blocked);
    if (taken >= 0) ImGui::TextWrapped("Already runs %s. Saving replaces that hotkey.", all[taken].command.c_str());
    auto binding = gameBindings.find(draft.key);
    if (draft.key && binding != gameBindings.end())
        ImGui::TextWrapped("Minecraft uses this key (%s). While the hotkey works, the game won't see it.", binding->second.c_str());

    ImGui::BeginDisabled(command.empty() || !draft.key || blocked || capturing);
    if (ImGui::Button(taken >= 0 ? "Replace" : "Save")) {
        draft.command = command;
        if (editIndex >= 0) all[editIndex] = draft; else all.push_back(draft);
        if (taken >= 0) all.erase(all.begin() + taken);
        lastFired.assign(all.size(), 0); Store(); editing = false;
    }
    ImGui::EndDisabled();
    ImGui::SameLine(); if (ImGui::Button("Cancel")) { editing = false; capturing = false; }
}
}
