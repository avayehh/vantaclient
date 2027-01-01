// SPDX-License-Identifier: GPL-3.0-or-later
// Zoom: settings, activation and mouse behaviour
#pragma once
#include <windows.h>

namespace vareon::zoom {
void Load();
void Save();
bool& Enabled();
int Key();
bool Update(bool canZoom); // once per frame; true while zoomed
void Scrolled(long long wheel); // wheel movement taken from the game while zoomed
bool TakesWheel();
double Sensitivity(); // share of mouse movement the game should see
void Settings(const char* keyWarning);
}
