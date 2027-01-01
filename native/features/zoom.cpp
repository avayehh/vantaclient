// SPDX-License-Identifier: GPL-3.0-or-later
#include "zoom.h"
#include "zoom_math.h"
#include "../sdk/sdk.h"
#include "imgui.h"
#include <atomic>
#include <cstdio>
#include <string>

namespace vareon::zoom {
namespace {
bool enabled = true, scroll = true, smooth = true, slow = true, hand = false;
std::atomic<int> key{'C'};
int mode = 0; // 0 hold, 1 toggle
float amount = 4;
float live = 4; // scrolling changes this until the zoom ends

std::atomic<bool> takesWheel{false};
std::atomic<double> sensitivity{1.0};
std::atomic<long long> wheelMoved{0};

std::wstring File() {
    wchar_t root[MAX_PATH]{}; GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
    std::wstring dir = std::wstring(root) + L"\\Vareon"; CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\zoom.txt";
}
}

void Load() {
    FILE* f = nullptr; if (_wfopen_s(&f, File().c_str(), L"r") || !f) return;
    int on, k, m, sc, sm, sl, hh = 0; float a;
    if (fscanf_s(f, "%d %d %d %f %d %d %d %d", &on, &k, &m, &a, &sc, &sm, &sl, &hh) >= 7) { // older files have 7
        hand = hh != 0;
        enabled = on != 0; if (k >= 'A' && k <= 'Z') key = k; mode = m == 1; amount = ClampZoom(a);
        scroll = sc != 0; smooth = sm != 0; slow = sl != 0;
    }
    fclose(f);
}

void Save() {
    FILE* f = nullptr; if (_wfopen_s(&f, File().c_str(), L"w") || !f) return;
    fprintf(f, "%d %d %d %f %d %d %d %d\n", (int)enabled, key.load(), mode, amount, (int)scroll, (int)smooth, (int)slow, (int)hand);
    fclose(f);
}

bool& Enabled() { return enabled; }
int Key() { return key; }

bool Update(bool canZoom) {
    static bool toggled, wasDown, active;
    bool down = (GetAsyncKeyState(key) & 0x8000) != 0;
    if (canZoom && mode == 1 && down && !wasDown) toggled = !toggled;
    wasDown = down;
    if (!enabled || mode == 0) toggled = false;
    bool now = enabled && canZoom && sdk::ZoomAvailable() && (mode == 1 ? toggled : down);

    long long moved = wheelMoved.exchange(0);
    static long long remainder;
    if (!active) { live = amount; remainder = 0; }
    else if (now) {
        remainder += moved;
        int notches = (int)(remainder / 120); remainder -= notches * 120;
        live = ScrollZoom(live, notches);
    }
    active = now;
    takesWheel = now && scroll;
    sensitivity = now && slow ? 1.0 / live : 1.0;
    sdk::SetZoom(now ? live : 1.0f, smooth);
    sdk::SetHideHand(now && hand);
    return now;
}

void Scrolled(long long wheel) { wheelMoved += wheel; }
bool TakesWheel() { return takesWheel; }
double Sensitivity() { return sensitivity; }

void Settings(const char* keyWarning) {
    static bool binding;
    bool changed = ImGui::Checkbox("Enabled", &enabled);
    std::string status = sdk::ZoomStatus();
    ImGui::TextWrapped("Camera: %s", status.c_str());
    char label[32]; snprintf(label, sizeof(label), binding ? "Press a letter###zoomkey" : "Key: %c###zoomkey", key.load());
    if (ImGui::Button(label)) binding = true;
    for (int k = 'A'; binding && k <= 'Z'; ++k) if (GetAsyncKeyState(k) & 0x8000) { key = k; binding = false; changed = true; }
    if (keyWarning) ImGui::TextWrapped("%s", keyWarning);
    changed |= ImGui::Combo("Mode", &mode, "Hold\0Toggle\0");
    ImGui::SliderFloat("Zoom", &amount, MinZoom, MaxZoom, "%.1fx", ImGuiSliderFlags_Logarithmic);
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    changed |= ImGui::Checkbox("Scroll to adjust while zoomed", &scroll);
    changed |= ImGui::Checkbox("Smooth", &smooth);
    changed |= ImGui::Checkbox("Lower sensitivity while zoomed", &slow);
    changed |= ImGui::Checkbox("Hide hand and held item while zoomed", &hand);
    if (!sdk::HideHandAvailable()) ImGui::TextWrapped("Hiding the hand is unavailable (see vareon.log).");
    if (ImGui::Button("Reset to defaults")) { // stays enabled or disabled
        key = 'C'; mode = 0; amount = live = 4; scroll = smooth = slow = true; hand = false; binding = false; changed = true;
    }
    amount = ClampZoom(amount);
    if (changed) Save();
}
}
