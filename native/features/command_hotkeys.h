// SPDX-License-Identifier: GPL-3.0-or-later
// Command hotkeys: storage, key handling and the editor
#pragma once
#include <windows.h>
#include "hotkey_rules.h"
#include <atomic>
#include <string>

namespace vareon::hotkeys {
extern std::atomic<bool> capturing; // the editor is waiting for a key

struct Keys { int menu, snapLook, sprint, sneak, zoom; };

void Load();
bool& Enabled();
void SaveEnabled();
void Capture(int vk, int mods); // from the keyboard hook while `capturing`
bool Press(int vk, int mods, const Keys& keys); // true when the key ran a hotkey and should be swallowed
void SetGameBinding(int vk, const std::string& action); // from options.txt, for warnings
void ClearGameBindings();
void Editor(const Keys& keys);
void Closed(); // the menu was closed: drop any half-finished edit
}
