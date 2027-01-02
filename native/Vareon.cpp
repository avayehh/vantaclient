// Vareon in-game client (DirectX 12): mod menu and HUD
// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <GameInput.h>
#include <atomic>
#include <cmath>
#include <mutex>
#include <filesystem>
#include <appmodel.h>
#include <psapi.h>
#pragma comment(lib, "advapi32.lib")
#include <vector>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <utility>
#include <cstdio>
#include <ctime>
#include <deque>
#include <string>
#include "imgui.h"
#include "imgui_impl_dx12.h"
#include <algorithm>
#include <psapi.h>
#include "sdk/sdk.h"
#include "sdk/world.h"
#include "features/capes.h"
#include "features/cosmetics_page.h"
#include "features/game_icon.h"
#include "features/command_hotkeys.h"
#include "features/zoom.h"
#include "features/zoom_math.h"

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ExecuteFn = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);
static PresentFn realPresent; static Present1Fn realPresent1; static ExecuteFn realExecute;
static std::atomic<ID3D12CommandQueue*> queue{nullptr};
static std::atomic<bool> menuOpen{false};
static std::atomic<bool> overMusic{false}, menuKey{false}, menuAllowed{false};
static std::atomic<int> view{0}, perspectiveKey{VK_F5}, menuVk{VK_RSHIFT};
static std::atomic<bool> bindingMenu{false};
static int freeze; // frames left to hold the picture
static const int CROSS[15] = {0,0,0,128,128,128,128,8184,128,128,128,128,0,0,0};
static int crossSaved[15] = {0,0,0,128,128,128,128,8184,128,128,128,128,0,0,0};
static float crossColor[4] = {1, 1, 1, 1};
static ImDrawList* layer; static ImFont* mono; static int snapKey = 'X', snapMode = 2;
static std::atomic<int> sprintKey{VK_LCONTROL}, forwardKey{'W'}, sneakKey{VK_LSHIFT};
static std::mutex typedLock; static std::wstring typed; // characters for the menu's text boxes
static HWND game; static WNDPROC realProc;

struct Place { float x, y, scale = 1, opacity = 0.25f; };
static int layout = 0;
struct Module { const char* name; const char* category; bool on = false, pinned = false; bool background = true, hours24 = true, artist = true, times = true, nether = false, artwork = true, progress = true, buttons = true, wasd = true, space = true, mouse = true, showState = true; int mode = 0; Place places[3]{}; Place& p() { return places[layout]; } const Place& p() const { return places[layout]; } };
static Module mods[] = {{"FPS Counter","HUD"},{"Clock","HUD"},{"CPS Counter","Input"},{"Keystrokes","Input"},{"Crosshair","Visual"},{"Music Display","HUD"},{"Toggle Sprint","Input"},{"Debug Screen","HUD"},{"Snap Look","Input"},{"Command Hotkeys","Input"},{"Zoom","Visual"},{"Coordinates","HUD"},{"Direction","HUD"},{"Speed","HUD"},{"Session Timer","HUD"},{"Tab List","HUD"},{"Memory","HUD"},{"Nether Coords","HUD"},{"Distance","HUD"},{"Battery","HUD"}};
static vareon::hotkeys::Keys HotkeyKeys() { return {menuVk, mods[8].on ? snapKey : 0, sprintKey, sneakKey, mods[10].on ? vareon::zoom::Key() : 0}; }

static std::atomic<long long> menuWheel{0}; // wheel movement while the menu is open
static bool previewOpen; // the Cosmetics page is showing
static bool IsHud(int i) { return i < 8 || (i >= 11 && i < 15) || i >= 18; }
static const Place defaults[20] = {{0.01f,0.02f},{0.01f,0.09f},{0.01f,0.16f},{0.01f,0.95f},{0.5f,0.5f},{0.99f,0.02f},{0.01f,0.23f},{0.01f,0.35f},{},{},{},{0.01f,0.45f},{0.01f,0.52f},{0.01f,0.59f},{0.01f,0.66f},{},{0.99f,0.02f},{0.99f,0.09f},{0.99f,0.16f},{0.99f,0.23f}};
static bool hudEditor, snap = true; static int grid = 16, selected = -1; static Place backup[20][3];
static std::wstring VareonFile(const wchar_t* name) {
    wchar_t root[MAX_PATH]{}; GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
    std::wstring dir = std::wstring(root) + L"\\Vareon"; CreateDirectoryW(dir.c_str(), nullptr); return dir + L"\\" + name;
}
static void WriteNumber(const wchar_t* name, int value) { FILE* f = nullptr; if (!_wfopen_s(&f, VareonFile(name).c_str(), L"w") && f) { fprintf(f, "%d", value); fclose(f); } }
static void ReadMenuKey() {
    FILE* f = nullptr; if (_wfopen_s(&f, VareonFile(L"menu-key.txt").c_str(), L"r") || !f) return;
    int k = 0; if (fscanf_s(f, "%d", &k) == 1 && k > 0 && k < 256 && k != VK_ESCAPE) menuVk = k; fclose(f);
}
static bool Down(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }
static bool Pressed(int key) { static bool last[256]; bool now = Down(key), hit = now && !last[key]; last[key] = now; return hit; }

// Heuristic: Minecraft hides the mouse cursor during gameplay and shows it in its menus
static bool InGame() {
    CURSORINFO c{sizeof(c)};
    return GetForegroundWindow() == game && GetCursorInfo(&c) && (!(c.flags & CURSOR_SHOWING) || !c.hCursor);
}

static void Input(ImGuiIO& io, float width, float height) {
    POINT p{}; RECT r{}; GetCursorPos(&p); ScreenToClient(game, &p); GetClientRect(game, &r);
    if (r.right && r.bottom) io.AddMousePosEvent(p.x * width / r.right, p.y * height / r.bottom);
    io.AddMouseButtonEvent(0, Down(VK_LBUTTON)); io.AddMouseButtonEvent(1, Down(VK_RBUTTON));
    {
        std::lock_guard<std::mutex> g(typedLock);
        for (wchar_t c : typed) io.AddInputCharacterUTF16(c);
        typed.clear();
    }
    io.AddKeyEvent(ImGuiMod_Ctrl, Down(VK_CONTROL)); io.AddKeyEvent(ImGuiMod_Shift, Down(VK_SHIFT));
    const std::pair<int, ImGuiKey> edits[] = {{VK_RETURN, ImGuiKey_Enter}, {VK_BACK, ImGuiKey_Backspace}, {VK_DELETE, ImGuiKey_Delete},
        {VK_LEFT, ImGuiKey_LeftArrow}, {VK_RIGHT, ImGuiKey_RightArrow}, {VK_HOME, ImGuiKey_Home}, {VK_END, ImGuiKey_End},
        {'A', ImGuiKey_A}, {'C', ImGuiKey_C}, {'V', ImGuiKey_V}, {'X', ImGuiKey_X}};
    for (auto& [vk, key] : edits) io.AddKeyEvent(key, menuOpen && Down(vk));
}

static bool Hit(const char* id, ImVec2 at, ImVec2 size) { ImGui::SetCursorScreenPos(at); return ImGui::InvisibleButton(id, size); }

static Module* editing;

static void Save(bool load) {
    wchar_t root[MAX_PATH]{}; if (!GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH)) return;
    std::wstring dir = std::wstring(root) + L"\\Vareon"; CreateDirectoryW(dir.c_str(), nullptr);
    if (load) for (int i = 0; i < 20; ++i) for (Place& p : mods[i].places) p = defaults[i];
    FILE* file = nullptr; if (_wfopen_s(&file, (dir + L"\\client-v2.cfg").c_str(), load ? L"r" : L"w") || !file) return;
    int sn = snap;
    if (!load) fprintf(file, "%d %d %d\n", layout, sn, grid);
    else if (fscanf_s(file, "%d %d %d", &layout, &sn, &grid) == 3) { snap = sn; if (layout < 0 || layout > 2) layout = 0; if (grid < 4 || grid > 64) grid = 16; }
    auto entry = [&](int i) {
        Module& m = mods[i]; int v[4] = {m.on, m.pinned, m.background, m.hours24};
        if (!load) fprintf(file, "%d %d %d %d\n", v[0], v[1], v[2], v[3]);
        else if (fscanf_s(file, "%d %d %d %d", &v[0], &v[1], &v[2], &v[3]) == 4) { m.on = v[0]; m.pinned = v[1]; m.background = v[2]; m.hours24 = v[3]; }
        for (Place& p : m.places) {
            if (!load) fprintf(file, "%f %f %f %f\n", p.x, p.y, p.scale, p.opacity);
            else { Place q; if (fscanf_s(file, "%f %f %f %f", &q.x, &q.y, &q.scale, &q.opacity) == 4) p = q; }
        }
    };
    for (int i = 0; i < 7; ++i) entry(i);
    FILE* extra = nullptr;
    if (!_wfopen_s(&extra, VareonFile(L"hud-extra.txt").c_str(), load ? L"r" : L"w") && extra) {
        for (int i = 11; i < 20; ++i) {
            Module& m = mods[i]; int on = m.on, back = m.background;
            if (!load) fprintf(extra, "%d %d\n", on, back); else if (fscanf_s(extra, "%d %d", &on, &back) == 2) { m.on = on; m.background = back; }
            for (Place& p : m.places) {
                if (!load) fprintf(extra, "%f %f %f %f\n", p.x, p.y, p.scale, p.opacity);
                else { Place q; if (fscanf_s(extra, "%f %f %f %f", &q.x, &q.y, &q.scale, &q.opacity) == 4) p = q; }
            }
        }
        fclose(extra);
    }
    FILE* more = nullptr;
    if (!_wfopen_s(&more, (dir + L"\\music-extra.txt").c_str(), load ? L"r" : L"w") && more) {
        int artist = mods[5].artist, times = mods[5].times, nether = mods[11].nether;
        if (!load) fprintf(more, "%d %d %d", artist, times, nether); else if (fscanf_s(more, "%d %d %d", &artist, &times, &nether) >= 2) { mods[11].nether = nether; mods[5].artist = artist; mods[5].times = times; }
        fclose(more);
    }
    Module& music = mods[5]; int b[3] = {music.artwork, music.progress, music.buttons};
    if (!load) fprintf(file, "%d %d %d\n", b[0], b[1], b[2]);
    else if (fscanf_s(file, "%d %d %d", &b[0], &b[1], &b[2]) == 3) { music.artwork = b[0]; music.progress = b[1]; music.buttons = b[2]; }
    Module &keys = mods[3], &run = mods[6]; int k[5] = {keys.wasd, keys.space, keys.mouse, run.mode, run.showState};
    if (!load) fprintf(file, "%d %d %d %d %d\n", k[0], k[1], k[2], k[3], k[4]);
    else if (fscanf_s(file, "%d %d %d %d %d", &k[0], &k[1], &k[2], &k[3], &k[4]) == 5) { keys.wasd = k[0]; keys.space = k[1]; keys.mouse = k[2]; run.mode = k[3]; run.showState = k[4]; }
    if (!load) WriteNumber(L"crosshair-on.txt", mods[4].on);
    entry(7);
    Module& snapLook = mods[8]; int look[4] = {snapLook.on, snapLook.pinned, snapMode, snapKey};
    if (!load) fprintf(file, "%d %d %d %d\n", look[0], look[1], look[2], look[3]);
    else if (fscanf_s(file, "%d %d %d %d", &look[0], &look[1], &look[2], &look[3]) == 4) { snapLook.on = look[0]; snapLook.pinned = look[1]; snapMode = look[2]; snapKey = look[3]; }
    int format = 0; // older files used a higher default opacity
    if (!load) fprintf(file, "1\n");
    else if (fscanf_s(file, "%d", &format) != 1) for (Module& m : mods) for (Place& p : m.places) p.opacity = 0.25f;
    char tag[8] = "grid1";
    if (!load) { fprintf(file, "%s %f %f %f %f", tag, crossColor[0], crossColor[1], crossColor[2], crossColor[3]); for (int row : crossSaved) fprintf(file, " %d", row); fprintf(file, "\n"); }
    else if (fscanf_s(file, "%7s", tag, 8) == 1 && !strcmp(tag, "grid1")) {
        for (float& c : crossColor) if (fscanf_s(file, "%f", &c) != 1) c = 1;
        for (int& row : crossSaved) if (fscanf_s(file, "%d", &row) != 1) row = 0;
    }
    fclose(file);
}

static void Card(Module& m, ImVec2 a, float u) {
    ImDrawList* d = ImGui::GetWindowDrawList(); ImGui::PushID(m.name);
    auto at = [&](float x, float y) { return ImVec2{a.x + x * u, a.y + y * u}; };
    d->AddRectFilled(a, at(340, 52), m.on ? IM_COL32(70,70,70,235) : IM_COL32(32,32,32,215), 8 * u);
    if (Hit("pin", at(10, 14), {24 * u, 24 * u})) m.pinned = !m.pinned;
    if (m.pinned) d->AddCircleFilled(at(22, 26), 5 * u, IM_COL32_WHITE); else d->AddCircle(at(22, 26), 5 * u, IM_COL32(150,150,150,255));
    d->AddText(at(44, 16), IM_COL32_WHITE, m.name);
    if (Hit("gear", at(244, 14), {28 * u, 24 * u})) editing = &m;
    d->AddCircle(at(258, 26), 6 * u, IM_COL32(205,205,205,255), 0, 3 * u);
    for (int i = 0; i < 8; ++i) { float x = cosf(i * 0.785f), y = sinf(i * 0.785f);
        d->AddLine(at(258 + 7 * x, 26 + 7 * y), at(258 + 10 * x, 26 + 10 * y), IM_COL32(205,205,205,255), 2.5f * u); }
    if (Hit("toggle", at(286, 16), {40 * u, 20 * u})) {
        m.on = !m.on;
        if (&m == &mods[9]) { vareon::hotkeys::Enabled() = m.on; vareon::hotkeys::SaveEnabled(); }
        if (&m == &mods[10]) { vareon::zoom::Enabled() = m.on; vareon::zoom::Save(); }
    }
    d->AddRectFilled(at(286, 16), at(326, 36), m.on ? IM_COL32_WHITE : IM_COL32(80,80,80,255), 10 * u);
    d->AddCircleFilled(at(m.on ? 316.f : 296.f, 26), 7 * u, m.on ? IM_COL32(20,20,20,255) : IM_COL32_WHITE);
    ImGui::PopID();
}

static void CrosshairEditor(Module& m) {
    ImGui::BeginGroup();
    ImVec2 o = ImGui::GetCursorScreenPos(); float cell = floorf(270 * ImGui::GetStyle().FontScaleMain / 15);
    ImGui::InvisibleButton("grid", {cell * 15, cell * 15}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    ImGuiIO& io = ImGui::GetIO(); ImDrawList* d = ImGui::GetWindowDrawList();
    int x = (int)floorf((io.MousePos.x - o.x) / cell), y = (int)floorf((io.MousePos.y - o.y) / cell);
    if (ImGui::IsItemActive() && x >= 0 && x < 15 && y >= 0 && y < 15) { if (io.MouseDown[1]) crossSaved[y] &= ~(1 << x); else crossSaved[y] |= 1 << x; }
    ImU32 paint = ImGui::ColorConvertFloat4ToU32({crossColor[0], crossColor[1], crossColor[2], crossColor[3]});
    for (int r = 0; r < 15; ++r) for (int c = 0; c < 15; ++c) {
        ImVec2 a{o.x + c * cell, o.y + r * cell}, b{a.x + cell - 1, a.y + cell - 1};
        d->AddRectFilled(a, b, (r == 7 || c == 7) ? IM_COL32(60,60,60,255) : IM_COL32(38,38,38,255));
        if (crossSaved[r] & (1 << c)) d->AddRectFilled(a, b, paint);
    }
    if (ImGui::Button("Clear")) memset(crossSaved, 0, sizeof(crossSaved));
    ImGui::SameLine(); if (ImGui::Button("Default")) memcpy(crossSaved, CROSS, sizeof(crossSaved));
    ImGui::TextUnformatted("Left draws, right erases. Saved automatically.");
    ImGui::EndGroup(); ImGui::SameLine(0, 24); ImGui::BeginGroup();
    ImGui::Checkbox("Enabled", &m.on);
    float width = 210 * ImGui::GetStyle().FontScaleMain;
    ImGui::SetNextItemWidth(width); ImGui::SliderFloat("Size", &m.p().scale, 0.5f, 3.0f, "%.2f");
    ImGui::SetNextItemWidth(width); ImGui::ColorPicker4("##colour", crossColor, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoSidePreview);
    if (ImGui::Button("Reset to defaults")) { memcpy(crossSaved, CROSS, sizeof(crossSaved)); for (float& c : crossColor) c = 1; m.p().scale = 1; }
    ImGui::EndGroup();
}

static void Settings(Module& m) {
    if (ImGui::Button("< Back")) { editing = nullptr; vareon::hotkeys::Closed(); }
    ImGui::SameLine(); ImGui::TextUnformatted(m.name); ImGui::Separator();
    if (&m == &mods[4]) { CrosshairEditor(m); return; }
    if (&m == &mods[9]) { vareon::hotkeys::Editor(HotkeyKeys()); m.on = vareon::hotkeys::Enabled(); return; }
    if (&m == &mods[10]) {
        int key = vareon::zoom::Key();
        const char* warning = key == menuVk ? "The menu key can't also zoom." : mods[8].on && key == snapKey ? "Snap Look uses this key too." : nullptr;
        vareon::zoom::Settings(warning); m.on = vareon::zoom::Enabled(); return;
    }
    ImGui::Checkbox("Enabled", &m.on);
    if (&m == &mods[8]) {
        static bool binding;
        ImGui::Combo("Perspective", &snapMode, "First person\0Third person back\0Third person front\0");
        char label[32]; snprintf(label, 32, binding ? "Press a letter" : "Key: %c", snapKey);
        if (ImGui::Button(label)) binding = true;
        ImGui::TextUnformatted("Hold the key to look, release to return.");
        for (int key = 'A'; binding && key <= 'Z'; ++key) if (Down(key)) { snapKey = key; binding = false; }
        int now = view;
        if (ImGui::Combo("Your view right now", &now, "First person\0Third person back\0Third person front\0")) view = now;
        ImGui::TextUnformatted("If Snap Look shows the wrong view, set this to what you normally see.");
        if (ImGui::Button("Reset to defaults")) { snapMode = 2; snapKey = 'X'; binding = false; } // "view" is game state, not a setting
        return;
    }
    ImGui::SliderFloat("Scale", &m.p().scale, 0.5f, 3.0f, "%.2f");
    ImGui::SliderFloat("Opacity", &m.p().opacity, 0.1f, 1.0f, "%.2f");
    if (&m != &mods[4]) ImGui::Checkbox("Background", &m.background);
    if (&m == &mods[1]) ImGui::Checkbox("24-hour time", &m.hours24);
    if (&m == &mods[11]) ImGui::Checkbox("Nether and Overworld conversion", &m.nether);
    if (&m == &mods[5]) { ImGui::Checkbox("Artist name", &m.artist); ImGui::Checkbox("Timestamps", &m.times); ImGui::Checkbox("Album artwork", &m.artwork); ImGui::Checkbox("Progress bar", &m.progress); ImGui::Checkbox("Playback buttons", &m.buttons);
        ImGui::TextUnformatted("Playback buttons can be clicked while the Vareon menu is open."); }
    if (&m == &mods[3]) { ImGui::Checkbox("WASD", &m.wasd); ImGui::Checkbox("Space bar", &m.space); ImGui::Checkbox("Mouse buttons", &m.mouse); }
    if (&m == &mods[6]) { ImGui::Combo("Mode", &m.mode, "Toggle (tap sprint key)\0Hold (normal sprint)\0Always sprint\0"); ImGui::Checkbox("Show state", &m.showState);
        char name[64] = "unknown"; GetKeyNameTextA(MapVirtualKeyA(sprintKey, MAPVK_VK_TO_VSC) << 16, name, 64);
        ImGui::Text("Your sprint key: %s", name); }
    if (ImGui::Button("Reset to defaults")) { m.p().scale = 1; m.p().opacity = 0.25f; m.nether = false; m.background = m.hours24 = m.artist = m.times = m.artwork = m.progress = m.buttons = m.wasd = m.space = m.mouse = m.showState = true; m.mode = 0; }
}

static int tab = 1; static char search[32] = "";
static void Menu(ImVec2 screen, float u) {
    if (long long moved = menuWheel.exchange(0)) ImGui::GetIO().AddMouseWheelEvent(0, moved / 120.0f);
    static int page = 0; // Mods or Cosmetics
    const char* tabs[] = {"Quick Access","All","Visual","HUD","Input"};
    ImGui::SetNextWindowPos({screen.x / 2, screen.y / 2}, ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({880 * u, 600 * u});
    ImGui::Begin("Vareon", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
    if (editing) { Settings(*editing); ImGui::End(); return; }
    for (int i = 0; i < 2; ++i) {
        ImGui::PushStyleColor(ImGuiCol_Button, page == i ? IM_COL32(242,242,242,255) : IM_COL32(0,0,0,0));
        ImGui::PushStyleColor(ImGuiCol_Text, page == i ? IM_COL32(14,14,14,255) : IM_COL32(170,170,170,255));
        if (ImGui::Button(i ? "Cosmetics" : "Mods", {132 * u, 30 * u})) page = i;
        ImGui::PopStyleColor(2); ImGui::SameLine();
    }
    ImGui::NewLine(); ImGui::Separator();
    previewOpen = false;
    if (page == 1) {
        previewOpen = true; vareon::cosmetics_page::Draw(u); ImGui::End(); return;
    }
    ImGui::BeginChild("##side", {140 * u, -ImGui::GetFrameHeight() - 12});
    for (int i = 0; i < 5; ++i) {
        ImGui::PushStyleColor(ImGuiCol_Button, tab == i ? IM_COL32(242,242,242,255) : IM_COL32(0,0,0,0));
        ImGui::PushStyleColor(ImGuiCol_Text, tab == i ? IM_COL32(14,14,14,255) : IM_COL32(170,170,170,255));
        if (ImGui::Button(tabs[i], {132 * u, 34 * u})) tab = i;
        ImGui::PopStyleColor(2);
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginGroup();
        if (ImGui::Button("Edit HUD")) { hudEditor = true; selected = -1; for (int i = 0; i < 20; ++i) for (int l = 0; l < 3; ++l) backup[i][l] = mods[i].places[l]; }
    ImGui::SameLine(); ImGui::SetNextItemWidth(200 * u);
    ImGui::InputTextWithHint("##search", "Search", search, sizeof(search));
    ImGui::BeginChild("##cards", {0, -ImGui::GetFrameHeight() - 12}); // scrolls on its own
    ImVec2 origin = ImGui::GetCursorScreenPos(); int shown = 0;
    for (Module& m : mods) {
        std::string name = m.name, find = search;
        for (char& c : name) c = (char)tolower(c);
        for (char& c : find) c = (char)tolower(c);
        if (name.find(find) == std::string::npos || (tab == 0 && !m.pinned) || (tab > 1 && std::string(m.category) != tabs[tab])) continue;
        if (&m == &mods[16] || &m == &mods[17]) continue;
        Card(m, {origin.x + (shown % 2) * 352 * u, origin.y + (8 + (shown / 2) * 60) * u}, u); ++shown;
    }
    if (!shown) ImGui::TextUnformatted("No modules here");
    else { ImGui::SetCursorScreenPos(origin); ImGui::Dummy({1, (8 + ((shown + 1) / 2) * 60) * u}); }
    ImGui::EndChild();
    ImGui::EndGroup();
    char keyName[64] = "?", label[96]; UINT scan = MapVirtualKeyA(menuVk, MAPVK_VK_TO_VSC_EX);
    GetKeyNameTextA(((scan & 0xFF) << 16) | ((scan & 0xE000) ? 1 << 24 : 0), keyName, 64);
    snprintf(label, 96, bindingMenu ? "Press a key (Esc cancels)###bind" : "Menu key: %s###bind", keyName);
    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - ImGui::GetFrameHeight() - 8);
    if (ImGui::Button(label)) bindingMenu = true;
    ImGui::End();
}

// Text is rasterised at its final size, so it stays sharp at any scale
static void Box(ImVec2 at, const Module& m, const char* text, float k, bool lit = false, float minWidth = 0) {
    ImDrawList* d = layer;
    float size = 18 * k; ImVec2 t = ImGui::GetFont()->CalcTextSizeA(size, 10000, 0, text);
    float w = t.x + 16 * k < minWidth ? minWidth : t.x + 16 * k;
    int alpha = (int)(255 * m.p().opacity);
    if (m.background || lit) d->AddRectFilled(at, {at.x + w, at.y + t.y + 8 * k}, lit ? IM_COL32(230,230,230,alpha) : IM_COL32(14,14,14,alpha), 4 * k);
    d->AddText(ImGui::GetFont(), size, {at.x + (w - t.x) / 2, at.y + 4 * k}, lit ? IM_COL32(14,14,14,255) : IM_COL32_WHITE, text);
}

static int cps, rcps; static bool sprinting;
static void CountClicks() {
    static std::deque<ULONGLONG> clicks[2]; static bool was[2];
    ULONGLONG now = GetTickCount64();
    for (int b = 0; b < 2; ++b) {
        bool click = Down(b ? VK_RBUTTON : VK_LBUTTON);
        if (click && !was[b] && !menuOpen) clicks[b].push_back(now);
        was[b] = click;
        while (!clicks[b].empty() && now - clicks[b].front() > 1000) clicks[b].pop_front();
    }
    cps = (int)clicks[0].size(); rcps = (int)clicks[1].size();
}

LUID adapterId{};
static std::atomic<bool> sprintDown{false}, sprintReleased{false};

static int Modifiers() {
    return (Down(VK_CONTROL) ? vareon::Ctrl : 0) | (Down(VK_SHIFT) ? vareon::Shift : 0) | (Down(VK_MENU) ? vareon::Alt : 0);
}

// Turns a key press into text using the game window's keyboard layout
static void Type(const KBDLLHOOKSTRUCT& k) {
    BYTE state[256]{};
    for (int vk : {VK_SHIFT, VK_LSHIFT, VK_RSHIFT, VK_CONTROL, VK_LCONTROL, VK_RCONTROL, VK_MENU, VK_LMENU, VK_RMENU})
        if (Down(vk)) state[vk] = 0x80;
    if (GetKeyState(VK_CAPITAL) & 1) state[VK_CAPITAL] = 1;
    wchar_t out[8]; // flag 4 leaves the system's dead-key state alone
    int n = ToUnicodeEx(k.vkCode, k.scanCode, state, out, 8, 4, GetKeyboardLayout(GetWindowThreadProcessId(game, nullptr)));
    std::lock_guard<std::mutex> g(typedLock);
    for (int i = 0; i < n; ++i) if (out[i] >= 32 && out[i] != 127) typed += out[i];
}

// Returns true when a command hotkey used the key, so the game must not see it
static bool HotkeyEvent(const KBDLLHOOKSTRUCT& k) {
    static bool held[256], swallowed[256];
    int vk = (int)k.vkCode; if (vk <= 0 || vk > 255) return false;
    if (k.flags & LLKHF_UP) { held[vk] = false; bool eat = swallowed[vk]; swallowed[vk] = false; return eat; }
    bool repeat = held[vk]; held[vk] = true;
    if (repeat) return swallowed[vk];
    if (vareon::IsModifierKey(vk) || GetForegroundWindow() != game) return false;
    if (vareon::hotkeys::capturing && menuOpen) { vareon::hotkeys::Capture(vk, Modifiers()); return swallowed[vk] = true; }
    if (menuOpen) { Type(k); return false; }
    if (InGame() && vareon::hotkeys::Press(vk, Modifiers(), HotkeyKeys())) return swallowed[vk] = true;
    return false;
}

// Sees only whether the sprint key is physically pressed; Vareon's own key presses are ignored
static LRESULT CALLBACK Keys(int code, WPARAM wp, LPARAM lp) {
    auto* k = reinterpret_cast<KBDLLHOOKSTRUCT*>(lp);
    if (code == HC_ACTION && !(k->flags & LLKHF_INJECTED)) {
        static bool shift, perspective; bool up = (k->flags & LLKHF_UP) != 0;
        if (bindingMenu && !up) { if (k->vkCode != VK_ESCAPE) { menuVk = (int)k->vkCode; WriteNumber(L"menu-key.txt", menuVk); } bindingMenu = false; return 1; }
        if ((int)k->vkCode == menuVk && (shift || (!up && menuAllowed))) { // swallowed, so the game never sneaks
            if (!up && !shift) menuKey = true;
            shift = !up; return 1;
        }
        if (HotkeyEvent(*k)) return 1;
        if ((int)k->vkCode == perspectiveKey) { if (!up && !perspective && menuAllowed) view = (view + 1) % 3; perspective = !up; }
    }
    if (code == HC_ACTION && !(k->flags & LLKHF_INJECTED) && (int)k->vkCode == sprintKey) {
        sprintDown = !(k->flags & LLKHF_UP);
        if (k->flags & LLKHF_UP) sprintReleased = true;
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

// Reads the player's own bindings from Minecraft's newest options.txt
static void ReadBindings() {
    namespace fs = std::filesystem; std::error_code error;
    wchar_t roaming[MAX_PATH]{}; if (!GetEnvironmentVariableW(L"APPDATA", roaming, MAX_PATH)) return;
    fs::path newest; fs::file_time_type when{};
    for (fs::directory_iterator it(fs::path(roaming) / L"Minecraft Bedrock" / L"Users", error), end; !error && it != end; it.increment(error)) {
        fs::path file = it->path() / L"games/com.mojang/minecraftpe/options.txt"; std::error_code missing;
        auto time = fs::last_write_time(file, missing);
        if (!missing && (newest.empty() || time > when)) { newest = file; when = time; }
    }
    FILE* file = nullptr; if (newest.empty() || _wfopen_s(&file, newest.c_str(), L"r") || !file) return;
    auto map = [](int k) { return k == VK_CONTROL ? VK_LCONTROL : k == VK_SHIFT ? VK_LSHIFT : k == VK_MENU ? VK_LMENU : k; };
    char line[512]; static bool viewRead;
    vareon::hotkeys::ClearGameBindings();
    while (fgets(line, sizeof(line), file)) {
        if (!viewRead) if (const char* v = strstr(line, "game_thirdperson:")) { int n = atoi(v + 17); if (n >= 0 && n < 3) view = n; }
        if (!strstr(line, "keyboard_type_0_")) continue;
        if (const char* name = strstr(line, "key.")) if (const char* value = strchr(name, ':')) {
            int k = atoi(value + 1); if (k > 0 && k < 256) vareon::hotkeys::SetGameBinding(map(k), std::string(name + 4, value));
        }
        if (const char* v = strstr(line, "key.sneak:")) { int k = atoi(v + 10); if (k > 0 && k < 256) sneakKey = map(k); }
        if (const char* v = strstr(line, "key.sprint:")) { int k = atoi(v + 11); if (k > 0 && k < 256) sprintKey = map(k); }
        if (const char* v = strstr(line, "key.togglePerspective:")) { int k = atoi(v + 22); if (k > 0 && k < 256) perspectiveKey = k; }
        if (const char* v = strstr(line, "key.forward:")) { int k = atoi(v + 12); if (k > 0 && k < 256) forwardKey = map(k); }
    }
    fclose(file); viewRead = true;
}

static DWORD WINAPI Keyboard(LPVOID) {
    ReadBindings(); ReadMenuKey(); vareon::hotkeys::Load(); mods[9].on = vareon::hotkeys::Enabled(); vareon::zoom::Load(); mods[10].on = vareon::zoom::Enabled();
    HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, Keys, GetModuleHandleW(nullptr), 0);
    SetTimer(nullptr, 0, 5000, nullptr);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) if (msg.message == WM_TIMER) { ReadBindings(); ReadMenuKey(); }
    if (hook) UnhookWindowsHookEx(hook);
    return 0;
}

// Toggle and Always hold the player's sprint key while moving forward. Hold is the game's normal sprint.
static void Sprint(bool inGame) {
    static bool toggled, last; static int held = 0;
    Module& m = mods[6]; bool down = sprintDown;
    if (m.on && m.mode == 0 && down && !last && inGame && !menuOpen) toggled = !toggled;
    last = down;
    sprinting = m.on && (m.mode == 2 || (m.mode == 1 ? down : toggled));
    if (sprintReleased.exchange(false)) held = 0; // the real key-up also released ours
    bool direct = vareon::sdk::SprintAvailable();
    vareon::sdk::SetSprint(sprinting && m.mode != 1 && inGame && !menuOpen);
    if (direct && !held) return; // key presses are only the fallback
    static ULONGLONG at; ULONGLONG now = GetTickCount64();
    bool want = !direct && sprinting && m.mode != 1 && inGame && !menuOpen && Down(forwardKey) && !Down(VK_ESCAPE) && !Down('Q');
    auto send = [](int key, bool up) {
        INPUT in{}; in.type = INPUT_KEYBOARD; in.ki.wScan = (WORD)MapVirtualKeyW(key, MAPVK_VK_TO_VSC);
        in.ki.dwFlags = KEYEVENTF_SCANCODE | (key == VK_RCONTROL || key == VK_RMENU ? KEYEVENTF_EXTENDEDKEY : 0) | (up ? KEYEVENTF_KEYUP : 0);
        return SendInput(1, &in, sizeof(in)) == 1; };
    if (held) { if ((!want || now - at > 40) && !down && send(held, true)) held = 0; return; }
    if (!want) { at = 0; return; }
    if (!down && now - at > 600 && send(sprintKey, false)) { held = sprintKey; at = now; }
}

// Taps the game's perspective key until the wanted view is reached
static void SnapLook(bool inGame) {
    static bool active, down; static int home, age; static ULONGLONG last;
    bool want = mods[8].on && inGame && !menuOpen && Down(snapKey);
    if (want && !active) { home = view; active = true; }
    ULONGLONG now = GetTickCount64(); if (++age < 2 || now - last < 16) return;
    INPUT in{}; in.type = INPUT_KEYBOARD; in.ki.wScan = (WORD)MapVirtualKeyW(perspectiveKey, MAPVK_VK_TO_VSC);
    in.ki.dwFlags = KEYEVENTF_SCANCODE;
    if (down) { in.ki.dwFlags |= KEYEVENTF_KEYUP; SendInput(1, &in, sizeof(in)); down = false; age = 0; last = now; return; }
    if (!active) return;
    int steps = ((want ? snapMode : home) - view + 3) % 3;
    if (!steps) { if (!want) active = false; return; }
    // each tap is held long enough for the game to see it
    if (inGame && SendInput(1, &in, sizeof(in))) { down = true; view = (view + 1) % 3; age = 0; last = now; if (steps == 2) freeze = 30; else if (freeze) freeze = 3; }
}

static void DebugScreen(float u) {
    static char gpu[128] = "Unknown", cpu[128] = "Unknown", version[48] = "Unknown"; static bool once;
    if (!once) {
        once = true; DWORD length = sizeof(cpu);
        RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", "ProcessorNameString", RRF_RT_REG_SZ, nullptr, cpu, &length);
        BYTE buffer[1024]; UINT32 bytes = sizeof(buffer);
        if (GetCurrentPackageId(&bytes, buffer) == ERROR_SUCCESS) {
            auto v = reinterpret_cast<PACKAGE_ID*>(buffer)->version;
            snprintf(version, 48, "%d.%d.%d.%d", v.Major, v.Minor, v.Build / 100, v.Build % 100);
        }
    }
    static LUID seen{}; static int w, h;
    IDXGIFactory4* factory = nullptr; IDXGIAdapter1* adapter = nullptr;
    if (memcmp(&seen, &adapterId, sizeof(LUID)) && SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        if (SUCCEEDED(factory->EnumAdapterByLuid(adapterId, IID_PPV_ARGS(&adapter)))) {
            DXGI_ADAPTER_DESC1 d{}; adapter->GetDesc1(&d); WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, gpu, 128, nullptr, nullptr); adapter->Release();
        }
        factory->Release(); seen = adapterId;
    }
    ImGuiIO& io = ImGui::GetIO(); PROCESS_MEMORY_COUNTERS memory{}; GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory));
    MEMORYSTATUSEX total{sizeof(total)}; GlobalMemoryStatusEx(&total);
    w = (int)io.DisplaySize.x; h = (int)io.DisplaySize.y;
    char left[256], right[512]; SYSTEM_INFO system{}; GetSystemInfo(&system);
    snprintf(left, 256, "Minecraft %s (Vareon 0.19pre)\n%.0f fps (%.1f ms)", version, io.Framerate, 1000 / io.Framerate);
    snprintf(right, 512, "Direct3D 12\nMem: %llu%% %llu/%lluMB\n \nCPU: %lux %s\n \nDisplay: %dx%d\n%s",
        (unsigned long long)(memory.WorkingSetSize * 100 / total.ullTotalPhys), (unsigned long long)(memory.WorkingSetSize >> 20),
        (unsigned long long)(total.ullTotalPhys >> 20), system.dwNumberOfProcessors, cpu, w, h, gpu);
    Module& m = mods[7]; float size = 18 * m.p().scale * u; ImFont* font = mono ? mono : ImGui::GetFont();
    ImDrawList* d = layer; ImU32 shade = IM_COL32(80,80,80,(int)(180 * m.p().opacity));
    auto column = [&](char* text, bool alignRight) {
        float y = 4;
        for (char* line = text; line; y += size) {
            char* end = strchr(line, '\n'); if (end) *end = 0;
            if (strcmp(line, " ")) {
                float width = font->CalcTextSizeA(size, 10000, 0, line).x, x = alignRight ? io.DisplaySize.x - width - 6 : 6;
                if (m.background) d->AddRectFilled({x - 2, y}, {x + width + 2, y + size}, shade);
                d->AddText(font, size, {x, y}, IM_COL32(224,224,224,255), line);
            }
            line = end ? end + 1 : nullptr;
        }
    };
    column(left, false); column(right, true);
}

namespace media = winrt::Windows::Media::Control;
namespace imaging = winrt::Windows::Graphics::Imaging;
struct Track { std::string title, artist; std::vector<ImU32> art; double position = 0, length = 0; ULONGLONG read = 0; double rate = 1; bool session = false, playing = false, canPrev = false, canNext = false, canSeek = false; };
static Track track; static std::mutex trackLock;
static std::atomic<int> command{0}; static std::atomic<double> seekTo{0};
constexpr int ART = 96;

// Reads the current Windows media session on its own thread
static DWORD WINAPI Media(LPVOID) {
    winrt::init_apartment();
    media::GlobalSystemMediaTransportControlsSessionManager manager{nullptr};
    for (int tick = 0;; ++tick) {
        Sleep(100);
        int cmd = command.exchange(0);
        if (!cmd && tick % 5) continue;
        try {
            if (!manager) manager = media::GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            auto session = manager.GetCurrentSession();
            Track next;
            if (session) {
                if (cmd == 1) session.TrySkipPreviousAsync().get();
                if (cmd == 2) session.TryTogglePlayPauseAsync().get();
                if (cmd == 3) session.TrySkipNextAsync().get();
                auto line = session.GetTimelineProperties();
                if (cmd == 4) session.TryChangePlaybackPositionAsync(line.StartTime().count() + (int64_t)(seekTo * 1e7)).get();
                auto info = session.GetPlaybackInfo(); auto controls = info.Controls();
                auto props = session.TryGetMediaPropertiesAsync().get();
                next.session = true;
                next.title = winrt::to_string(props.Title()); next.artist = winrt::to_string(props.Artist());
                next.playing = info.PlaybackStatus() == media::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                next.canPrev = controls.IsPreviousEnabled(); next.canNext = controls.IsNextEnabled(); next.canSeek = controls.IsPlaybackPositionEnabled();
                next.length = (line.EndTime() - line.StartTime()).count() / 1e7;
                next.position = (line.Position() - line.StartTime()).count() / 1e7;
                double age = (winrt::clock::now() - line.LastUpdatedTime()).count() / 1e7;
                if (info.PlaybackRate()) next.rate = info.PlaybackRate().Value();
                if (next.playing && age > 0 && age < 86400) next.position += age * next.rate;
                next.read = GetTickCount64();
                if (next.position > next.length) next.position = next.length;
                { std::lock_guard<std::mutex> g(trackLock); if (next.title == track.title && next.artist == track.artist) next.art = track.art; }
                if (next.art.empty() && props.Thumbnail()) try {
                    auto stream = props.Thumbnail().OpenReadAsync().get();
                    auto decoder = imaging::BitmapDecoder::CreateAsync(stream).get();
                    imaging::BitmapTransform size; size.ScaledWidth(ART); size.ScaledHeight(ART); size.InterpolationMode(imaging::BitmapInterpolationMode::Fant);
                    auto data = decoder.GetPixelDataAsync(imaging::BitmapPixelFormat::Rgba8, imaging::BitmapAlphaMode::Straight, size,
                        imaging::ExifOrientationMode::IgnoreExifOrientation, imaging::ColorManagementMode::DoNotColorManage).get().DetachPixelData();
                    if (data.size() == ART * ART * 4) { next.art.resize(ART * ART); memcpy(next.art.data(), data.data(), data.size()); }
                } catch (winrt::hresult_error const&) {} // unsupported image: show the placeholder
            }
            std::lock_guard<std::mutex> g(trackLock); track = std::move(next);
        } catch (winrt::hresult_error const&) { std::lock_guard<std::mutex> g(trackLock); track = Track{}; }
    }
}

static void Music(Module& m, float k, ImVec2 screen, ImVec2& at, ImVec2& size) {
    Track t; { std::lock_guard<std::mutex> g(trackLock); t = track; }
    if (t.playing && t.length > 0) { t.position += (GetTickCount64() - t.read) / 1000.0 * t.rate; if (t.position > t.length) t.position = t.length; }
    float artSpace = m.artwork ? 64.f : 0.f;
    size = {(artSpace + 228) * k, (72.f + (m.progress ? 18 : 0)) * k};
    at = {m.p().x * (screen.x - size.x), m.p().y * (screen.y - size.y)};
    ImDrawList* d = ImGui::GetForegroundDrawList(); ImGuiIO& io = ImGui::GetIO();
    int a = (int)(255 * m.p().opacity);
    ImU32 white = IM_COL32_WHITE, grey = IM_COL32(165,165,165,255), dim = IM_COL32(70,70,70,255);
    auto P = [&](float x, float y) { return ImVec2{at.x + x * k, at.y + y * k}; };
    if (m.background) d->AddRectFilled(at, {at.x + size.x, at.y + size.y}, IM_COL32(14,14,14,a), 8 * k);
    if (m.artwork) {
        if (t.art.empty()) d->AddRectFilled(P(8, 8), P(64, 64), dim, 4 * k);
        else for (int y = 0; y < ART; ++y) for (int x = 0; x < ART; ++x) {
            ImU32 c = (t.art[y * ART + x] & 0x00FFFFFF) | 0xFF000000; float cell = 56.f / ART;
            d->AddRectFilled(P(8 + x * cell, 8 + y * cell), P(8 + (x + 1) * cell, 8 + (y + 1) * cell), c);
        }
    }
    float left = artSpace + 8, right = artSpace + 220;
    ImVec4 clip{P(left, 0).x, at.y, P(right, 0).x, at.y + size.y};
    const char* title = !t.session ? "Nothing playing" : t.title.empty() ? "Unknown title" : t.title.c_str();
    float titleWidth = ImGui::GetFont()->CalcTextSizeA(18 * k, 10000, 0, title).x, room = (right - left) * k, shift = 0;
    float loop = titleWidth + 40 * k; // one full pass, then rest at the start for three seconds
    if (titleWidth > room) { float time = (float)fmod(GetTickCount64() / 1000.0, 3 + loop / (40 * k)); if (time > 3) shift = (time - 3) * 40 * k; }
    ImVec2 start = P(left, 6);
    d->AddText(ImGui::GetFont(), 18 * k, {start.x - shift, start.y}, white, title, nullptr, 0, &clip);
    if (titleWidth > room) d->AddText(ImGui::GetFont(), 18 * k, {start.x - shift + loop, start.y}, white, title, nullptr, 0, &clip);
    if (t.session && m.artist) d->AddText(ImGui::GetFont(), 15 * k, P(left, 28), grey, t.artist.empty() ? "Unknown artist" : t.artist.c_str(), nullptr, 0, &clip);
    bool usable = menuOpen || !InGame();
    overMusic = !menuOpen && usable && ImGui::IsMouseHoveringRect(at, {at.x + size.x, at.y + size.y}, false);
    bool clicked = usable && !hudEditor && io.MouseClicked[0] && !io.WantCaptureMouse;
    auto over = [&](float x0, float y0, float x1, float y1) { return clicked && ImGui::IsMouseHoveringRect(P(x0, y0), P(x1, y1), false); };
    float y = 72, width = size.x / k - 16;
    if (m.progress) {
        float done = t.length > 0 ? (float)(t.position / t.length) : 0;
        d->AddRectFilled(P(8, y), P(8 + width, y + 4), dim); d->AddRectFilled(P(8, y), P(8 + width * done, y + 4), white);
        char now[16] = "--:--", end[16] = "--:--";
        if (t.length > 0) { auto clock = [](char* out, int v) { if (v >= 3600) snprintf(out, 16, "%d:%02d:%02d", v / 3600, v / 60 % 60, v % 60); else snprintf(out, 16, "%d:%02d", v / 60, v % 60); };
            clock(now, (int)t.position); clock(end, (int)t.length); }
        if (m.times) d->AddText(ImGui::GetFont(), 13 * k, P(8, y + 5), grey, now);
        if (m.times) d->AddText(ImGui::GetFont(), 13 * k, P(8 + width - 30, y + 5), grey, end);
        d->AddCircleFilled(P(8 + width * done, y + 2), 5 * k, white);
        static bool seeking = false; static double target = 0;
        if (t.canSeek && t.length > 0 && over(8, y - 8, 8 + width, y + 14)) seeking = true;
        if (seeking) {
            float f = (io.MousePos.x - P(8, 0).x) / (width * k); f = f < 0 ? 0 : f > 1 ? 1 : f; target = t.length * f;
            d->AddCircleFilled(P(8 + width * f, y + 2), 7 * k, white);
            if (!io.MouseDown[0]) { seeking = false; seekTo = target; command = 4; std::lock_guard<std::mutex> g(trackLock); track.position = target; track.read = GetTickCount64(); }
        }
    }
    if (m.buttons) {
        float c = left + 70, mid = 56; y = 46;
        ImU32 prev = t.canPrev ? white : dim, next = t.canNext ? white : dim, play = t.session ? white : dim;
        d->AddTriangleFilled(P(c - 52, mid), P(c - 40, mid - 7), P(c - 40, mid + 7), prev); d->AddRectFilled(P(c - 55, mid - 7), P(c - 52, mid + 7), prev);
        if (t.playing) { d->AddRectFilled(P(c - 6, mid - 8), P(c - 2, mid + 8), play); d->AddRectFilled(P(c + 2, mid - 8), P(c + 6, mid + 8), play); }
        else d->AddTriangleFilled(P(c - 5, mid - 8), P(c + 8, mid), P(c - 5, mid + 8), play);
        d->AddTriangleFilled(P(c + 52, mid), P(c + 40, mid + 7), P(c + 40, mid - 7), next); d->AddRectFilled(P(c + 52, mid - 7), P(c + 55, mid + 7), next);
        if (t.canPrev && over(c - 62, y, c - 34, y + 20)) command = 1;
        if (t.session && over(c - 14, y, c + 14, y + 20)) command = 2;
        if (t.canNext && over(c + 34, y, c + 62, y + 20)) command = 3;
    }
}

// Draws one element and reports its rectangle. Position is a fraction of the free space, so it stays on screen.
static void Element(int i, ImVec2 screen, float u, ImVec2& at, ImVec2& size) {
    Module& m = mods[i]; Place& p = m.p(); float k = p.scale * u;
    if (i == 5) { Music(m, k, screen, at, size); return; }
    char text[512] = "";
    if (i == 7) { DebugScreen(u); at = size = {}; return; }
    if (i == 0) snprintf(text, 32, "%.0f FPS", ImGui::GetIO().Framerate);
    if (i == 1) { time_t t = time(nullptr); tm local{}; localtime_s(&local, &t); strftime(text, 32, m.hours24 ? "%H:%M" : "%I:%M %p", &local); }
    if (i == 2) snprintf(text, 32, "%d | %d CPS", cps, rcps);
    if (i == 11) { float x, y, z; if (vareon::sdk::Position(x, y, z)) snprintf(text, 96, "XYZ: %d, %d, %d", (int)floorf(x), (int)floorf(y + 0.01f), (int)floorf(z)); else snprintf(text, 32, "XYZ: -"); }
    if (i == 11 && m.nether) { float x, y, z; if (vareon::sdk::Position(x, y, z)) { size_t used = strlen(text); snprintf(text + used, sizeof(text) - used, "\nNether: %d, %d\nOverworld: %d, %d", (int)floorf(x / 8), (int)floorf(z / 8), (int)floorf(x * 8), (int)floorf(z * 8)); } }
    if (i == 12) {
        float yaw; const char* names[] = {"South (+Z)", "South West", "West (-X)", "North West", "North (-Z)", "North East", "East (+X)", "South East"};
        snprintf(text, 32, "%s", vareon::sdk::Facing(yaw) ? names[((int)floorf(yaw / 45 + 0.5f) % 8 + 8) % 8] : "Direction: -");
    }
    if (i == 13) { // horizontal distance over the last quarter second
        static float lastX, lastZ, speed; static ULONGLONG at; float x, y, z; ULONGLONG now = GetTickCount64();
        if (now - at >= 250) {
            if (vareon::sdk::Position(x, y, z)) { float v = now - at < 600 ? hypotf(x - lastX, z - lastZ) * 1000 / (now - at) : 0; speed = v < 200 ? v : 0; lastX = x; lastZ = z; } else speed = 0;
            at = now;
        }
        snprintf(text, 32, "%.1f blocks/s", speed);
    }
    if (i == 14) { static const ULONGLONG start = GetTickCount64(); ULONGLONG t = (GetTickCount64() - start) / 1000; snprintf(text, 32, "%llu:%02llu:%02llu", t / 3600, t / 60 % 60, t % 60); }
    if (i == 18) { // walked this session; jumps of 20 blocks or more are teleports
        static float lastX, lastZ, total; static bool have; float x, y, z;
        if (vareon::sdk::Position(x, y, z)) { float step = have ? hypotf(x - lastX, z - lastZ) : 0; if (step < 20) total += step; lastX = x; lastZ = z; have = true; } else have = false;
        snprintf(text, 32, "Walked: %.0f m", total);
    }
    if (i == 19) { SYSTEM_POWER_STATUS power{}; if (GetSystemPowerStatus(&power) && power.BatteryLifePercent <= 100) snprintf(text, 32, "Battery: %d%%%s", power.BatteryLifePercent, power.ACLineStatus == 1 ? " +" : ""); else snprintf(text, 32, "Battery: -"); }
    if (i == 6) snprintf(text, 32, "%s", !m.showState ? "Sprint" : sprinting ? "Sprint: On" : "Sprint: Off");
    ImVec2 t = ImGui::GetFont()->CalcTextSizeA(18 * k, 10000, 0, i == 3 ? "W" : text);
    float line = t.y + 8 * k, rows = (m.wasd ? 72.f : 0) + (m.space ? 36.f : 0) + (m.mouse ? 36.f : 0);
    size = i == 3 ? ImVec2{104 * k, rows * k} : i == 4 ? ImVec2{30 * k, 30 * k} : ImVec2{t.x + 16 * k, t.y + 8 * k};
    at = {p.x * (screen.x - size.x), p.y * (screen.y - size.y)};
    if (i < 3 || i >= 6) Box(at, m, text, k);
    else if (i == 3) {
        float y = at.y;
        if (m.wasd) {
            Box({at.x + 36 * k, y}, m, "W", k, Down('W'), 32 * k);
            Box({at.x, y + 36 * k}, m, "A", k, Down('A'), 32 * k);
            Box({at.x + 36 * k, y + 36 * k}, m, "S", k, Down('S'), 32 * k);
            Box({at.x + 72 * k, y + 36 * k}, m, "D", k, Down('D'), 32 * k); y += 72 * k;
        }
        if (m.space) { Box({at.x, y}, m, "Space", k, Down(VK_SPACE), 104 * k); y += 36 * k; }
        if (m.mouse) { Box({at.x, y}, m, "LMB", k, Down(VK_LBUTTON), 50 * k); Box({at.x + 54 * k, y}, m, "RMB", k, Down(VK_RBUTTON), 50 * k); }
    } else {
        float px = 2 * k; ImU32 col = ImGui::ColorConvertFloat4ToU32({crossColor[0], crossColor[1], crossColor[2], crossColor[3]});
        for (int r = 0; r < 15; ++r) for (int c = 0; c < 15; ++c)
            if (crossSaved[r] & (1 << c)) layer->AddRectFilled({floorf(at.x + c * px), floorf(at.y + r * px)}, {floorf(at.x + (c + 1) * px), floorf(at.y + (r + 1) * px)}, col);
    }
}

// Shown while Tab is held, centred at the top. Gets wider as more players join.
static void TabList(ImVec2 screen, float u) {
    std::vector<vareon::sdk::Player> list = vareon::sdk::Players();
    if (list.empty()) return;
    std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.self != b.self ? a.self : a.name < b.name; });
    static const ImU32 colours[] = {IM_COL32(0,0,0,255), IM_COL32(0,0,170,255), IM_COL32(0,170,0,255), IM_COL32(0,170,170,255), IM_COL32(170,0,0,255), IM_COL32(170,0,170,255), IM_COL32(255,170,0,255), IM_COL32(170,170,170,255),
        IM_COL32(85,85,85,255), IM_COL32(85,85,255,255), IM_COL32(85,255,85,255), IM_COL32(85,255,255,255), IM_COL32(255,85,85,255), IM_COL32(255,85,255,255), IM_COL32(255,255,85,255), IM_COL32(255,255,255,255), IM_COL32(221,214,5,255),
        IM_COL32(227,212,209,255), IM_COL32(206,202,202,255), IM_COL32(68,58,59,255), IM_COL32(151,22,7,255), IM_COL32(180,104,77,255), IM_COL32(222,177,45,255), IM_COL32(71,160,54,255), IM_COL32(44,186,168,255), IM_COL32(33,73,123,255), IM_COL32(154,92,198,255)};
    Place& p = mods[15].p(); float size = 18 * p.scale * u, row = size + 6 * u, face = size, column = 180 * p.scale * u;
    for (const auto& e : list) column = (std::max)(column, ImGui::GetFont()->CalcTextSizeA(size, 10000, 0, e.name.c_str()).x + face + 24 * u);
    int count = (int)list.size(), columns = (std::min)((count + 9) / 10, 5), rows = (count + columns - 1) / columns;
    ImVec2 at{(screen.x - column * columns) / 2, 40 * u};
    ImDrawList* d = ImGui::GetBackgroundDrawList();
    char title[32]; snprintf(title, sizeof(title), "Players: %d", count);
    d->AddText(ImGui::GetFont(), size, {(screen.x - ImGui::GetFont()->CalcTextSizeA(size, 10000, 0, title).x) / 2, at.y - 8 * u - row}, IM_COL32_WHITE, title);
    if (mods[15].background) d->AddRectFilled({at.x - 8 * u, at.y - 8 * u}, {at.x + column * columns + 8 * u, at.y + rows * row + 8 * u}, IM_COL32(40,40,40,(int)(255 * p.opacity)), 8 * u);
    for (int i = 0; i < count; ++i) {
        const auto& e = list[i];
        ImVec2 c{at.x + (i / rows) * column, at.y + (i % rows) * row};
        if (e.self) d->AddRectFilled(c, {c.x + column - 4 * u, c.y + row - 2 * u}, IM_COL32(0,0,0,255), 4 * u);
        float px = face / 8, fx = c.x + 4 * u, fy = c.y + 2 * u;
        if (e.hasFace) for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x)
            d->AddRectFilled({fx + x * px, fy + y * px}, {fx + (x + 1) * px, fy + (y + 1) * px}, e.face[y * 8 + x]);
        const char* codes = "0123456789abcdefghijmnpqstu"; const char* code = e.colour ? strchr(codes, e.colour) : nullptr;
        int colour = code ? (int)(code - codes) : 15;
        d->AddText(ImGui::GetFont(), size, {fx + face + 8 * u, fy}, colours[colour], e.name.c_str());
    }
}

// Only the music player shows over menus; the rest appear during gameplay
// From the camera where possible; otherwise from counting presses of the perspective key
static bool ThirdPersonView() { int camera = vareon::sdk::ThirdPerson(); return camera < 0 ? view != 0 : camera == 1; }

static void Hud(ImVec2 screen, float u, bool gameplay) {
    ImVec2 at, size; overMusic = false;
    for (int i = 0; i < 20; ++i)
        if (IsHud(i) && mods[i].on && (gameplay || i == 5) && !(i == 6 && !mods[6].showState) && !(i == 4 && ThirdPersonView())) {
            layer = i == 5 ? ImGui::GetForegroundDrawList() : ImGui::GetBackgroundDrawList();
            Element(i, screen, u, at, size);
        }
}

static float Clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void CloseEditor(bool keep) {
    if (!keep) for (int i = 0; i < 20; ++i) for (int l = 0; l < 3; ++l) mods[i].places[l] = backup[i][l];
    hudEditor = false; Save(false);
}

static void Editor(ImVec2 screen, float u) {
    static ImVec2 grab; static bool dragging;
    ImGuiIO& io = ImGui::GetIO(); ImDrawList* back = ImGui::GetBackgroundDrawList();
    float step = grid * screen.y / 1080;
    back->AddRectFilled({0, 0}, screen, IM_COL32(0,0,0,110));
    if (snap) {
        for (float x = step; x < screen.x; x += step) back->AddLine({x, 0}, {x, screen.y}, IM_COL32(255,255,255,22));
        for (float y = step; y < screen.y; y += step) back->AddLine({0, y}, {screen.x, y}, IM_COL32(255,255,255,22));
    }
    if (!io.MouseDown[0]) dragging = false;
    static bool resizing, leftSide, topSide; static ImVec2 anchor; static float startDistance, startScale;
    if (!io.MouseDown[0]) resizing = false;
    for (int i = 0; i < 20; ++i) {
        if (!IsHud(i) || !mods[i].on || i == 7 || (i == 6 && !mods[6].showState)) continue;
        ImVec2 at, size; layer = ImGui::GetForegroundDrawList(); Element(i, screen, u, at, size);
        ImVec2 end{at.x + size.x, at.y + size.y};
        ImGui::GetForegroundDrawList()->AddRect({at.x - 3, at.y - 3}, {end.x + 3, end.y + 3}, IM_COL32(255,255,255, i == selected ? 255 : 90));
        auto distance = [&] { return hypotf(io.MousePos.x - anchor.x, io.MousePos.y - anchor.y); };
        if (i == selected) for (int corner = 0; corner < 4; ++corner) {
            ImVec2 h{corner & 1 ? end.x + 3 : at.x - 3, corner & 2 ? end.y + 3 : at.y - 3}, lo{h.x - 6, h.y - 6}, hi{h.x + 6, h.y + 6};
            ImGui::GetForegroundDrawList()->AddRectFilled(lo, hi, IM_COL32_WHITE);
            if (io.MouseClicked[0] && !io.WantCaptureMouse && ImGui::IsMouseHoveringRect(lo, hi, false)) {
                resizing = true; leftSide = !(corner & 1); topSide = !(corner & 2);
                anchor = {leftSide ? end.x : at.x, topSide ? end.y : at.y};
                startDistance = distance(); startScale = mods[i].p().scale;
            }
        }
        if (resizing && i == selected && startDistance > 1) {
            Place& p = mods[i].p(); float scale = startScale * distance() / startDistance;
            scale = scale < 0.5f ? 0.5f : scale > 3 ? 3 : scale;
            float w = size.x * scale / p.scale, h = size.y * scale / p.scale; p.scale = scale;
            p.x = Clamp01((leftSide ? anchor.x - w : anchor.x) / (screen.x - w)); p.y = Clamp01((topSide ? anchor.y - h : anchor.y) / (screen.y - h));
        }
        if (!resizing && io.MouseClicked[0] && !io.WantCaptureMouse && ImGui::IsMouseHoveringRect(at, end, false)) {
            selected = i; dragging = true; grab = {io.MousePos.x - at.x, io.MousePos.y - at.y};
        }
        if (dragging && !resizing && i == selected) {
            float x = io.MousePos.x - grab.x, y = io.MousePos.y - grab.y;
            if (snap) { x = roundf(x / step) * step; y = roundf(y / step) * step; }
            mods[i].p().x = Clamp01(x / (screen.x - size.x)); mods[i].p().y = Clamp01(y / (screen.y - size.y));
        }
    }
    ImGui::SetNextWindowPos({screen.x / 2, 24}, ImGuiCond_Appearing, {0.5f, 0});
    ImGui::Begin("HUD editor", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse);
    ImGui::Text("Layout"); for (int l = 0; l < 3; ++l) { char n[2] = {char('1' + l), 0}; ImGui::SameLine(); if (ImGui::RadioButton(n, layout == l)) layout = l; }
    ImGui::Checkbox("Snap to grid", &snap); ImGui::SetNextItemWidth(200 * u); ImGui::SliderInt("Grid size", &grid, 4, 64);
    if (selected >= 0 && mods[selected].on) {
        Place& p = mods[selected].p(); ImGui::SeparatorText(mods[selected].name);
        ImGui::TextUnformatted("Drag a corner to resize");
        ImGui::SetNextItemWidth(200 * u); ImGui::SliderFloat("Opacity", &p.opacity, 0.1f, 1.0f, "%.2f");
        if (ImGui::Button("Left")) p.x = 0; ImGui::SameLine(); if (ImGui::Button("Centre")) p.x = 0.5f; ImGui::SameLine(); if (ImGui::Button("Right")) p.x = 1;
        if (ImGui::Button("Top")) p.y = 0; ImGui::SameLine(); if (ImGui::Button("Middle")) p.y = 0.5f; ImGui::SameLine(); if (ImGui::Button("Bottom")) p.y = 1;
        if (ImGui::Button("Reset element")) p = defaults[selected];
    } else ImGui::TextUnformatted("Drag an enabled element to move it");
    ImGui::Separator();
    if (ImGui::Button("Reset layout")) for (int i = 0; i < 20; ++i) mods[i].p() = defaults[i];
    ImGui::SameLine(); if (ImGui::Button("Cancel")) CloseEditor(false);
    ImGui::SameLine(); if (ImGui::Button("Save")) CloseEditor(true);
    ImGui::End();
}

using namespace GameInput::v2;
using MouseFn = bool(STDMETHODCALLTYPE*)(IGameInputReading*, GameInputMouseState*);
static MouseFn realMouse;

// While the menu is open the game sees a still mouse, and while zoomed a slower one.
// Keeping a second running total stops the camera jumping afterwards.
static bool STDMETHODCALLTYPE OnMouse(IGameInputReading* reading, GameInputMouseState* m) {
    if (!realMouse(reading, m)) return false;
    static std::mutex lock; static vareon::MouseAxis axes[4]; std::lock_guard<std::mutex> guard(lock);
    int64_t* value[4] = {&m->positionX, &m->positionY, &m->wheelX, &m->wheelY};
    bool zoomWheel = !menuOpen && vareon::zoom::TakesWheel();
    if (zoomWheel && axes[3].started) vareon::zoom::Scrolled(*value[3] - axes[3].last);
    if (menuOpen && axes[3].started) menuWheel += *value[3] - axes[3].last;
    double speed = vareon::zoom::Sensitivity();
    for (int i = 0; i < 4; ++i) *value[i] = axes[i].Filter(*value[i], menuOpen ? 0 : i < 2 ? speed : zoomWheel ? 0 : 1);
    if (menuOpen || overMusic) m->buttons = static_cast<GameInputMouseButtons>(0);
    return true;
}

// Finds GetMouseState's vtable slot from the header by calling it on a table of numbered stubs
static int slot = -1;
template <int N> static bool STDMETHODCALLTYPE Stub(IGameInputReading*, GameInputMouseState*) { slot = N; return false; }
template <int... N> static int MouseSlot(std::integer_sequence<int, N...>) {
    void* table[] = {reinterpret_cast<void*>(&Stub<N>)...}; void** object = table; GameInputMouseState state{};
    reinterpret_cast<IGameInputReading*>(&object)->GetMouseState(&state);
    return slot;
}

static DWORD WINAPI HookMouse(LPVOID) {
    IGameInput* input = nullptr; IGameInputReading* reading = nullptr;
    if (FAILED(GameInputCreate(&input))) return 0;
    while (FAILED(input->GetCurrentReading(GameInputKindMouse, nullptr, &reading))) Sleep(250);
    void** table = *reinterpret_cast<void***>(reading); int index = MouseSlot(std::make_integer_sequence<int, 40>());
    DWORD old;
    if (index >= 0 && VirtualProtect(&table[index], sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) {
        realMouse = reinterpret_cast<MouseFn>(table[index]); table[index] = reinterpret_cast<void*>(&OnMouse);
        VirtualProtect(&table[index], sizeof(void*), old, &old);
    }
    reading->Release(); // the input object stays alive so the hooked table stays loaded
    return 0;
}

static LRESULT CALLBACK Proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (menuOpen) {
        if (msg == WM_INPUT) return DefWindowProcW(w, msg, wp, lp);
        if ((msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || msg == WM_KEYDOWN || msg == WM_CHAR) return 0;
    }
    if (msg == WM_MOUSEWHEEL && vareon::zoom::TakesWheel()) return 0;
    if (overMusic && msg >= WM_LBUTTONDOWN && msg <= WM_MBUTTONDBLCLK) return 0;
    return CallWindowProcW(realProc, w, msg, wp, lp);
}

static ID3D12Device* device; static ID3D12CommandAllocator* allocator; static ID3D12GraphicsCommandList* list;
static ID3D12DescriptorHeap *rtv, *srv; static ID3D12Fence* fence; static HANDLE done; static DXGI_FORMAT format;

// Repeats the frame from before a perspective change until the new view is ready
static void Freeze(ID3D12Resource* buffer, D3D12_RESOURCE_DESC desc) {
    static ID3D12Resource* hold; static bool held; static UINT64 w; static UINT h;
    if (freeze <= 0) { held = false; return; }
    --freeze;
    if (!hold || w != desc.Width || h != desc.Height) {
        if (hold) hold->Release();
        hold = nullptr; held = false; w = desc.Width; h = desc.Height; desc.Flags = D3D12_RESOURCE_FLAG_NONE;
        D3D12_HEAP_PROPERTIES heapType{D3D12_HEAP_TYPE_DEFAULT};
        if (FAILED(device->CreateCommittedResource(&heapType, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&hold)))) return;
    }
    auto move = [&](ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
        D3D12_RESOURCE_BARRIER b{}; b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to}; list->ResourceBarrier(1, &b); };
    ID3D12Resource* from = held ? hold : buffer; ID3D12Resource* to = held ? buffer : hold;
    auto fromRest = held ? D3D12_RESOURCE_STATE_COMMON : D3D12_RESOURCE_STATE_PRESENT;
    auto toRest = held ? D3D12_RESOURCE_STATE_PRESENT : D3D12_RESOURCE_STATE_COMMON;
    move(from, fromRest, D3D12_RESOURCE_STATE_COPY_SOURCE); move(to, toRest, D3D12_RESOURCE_STATE_COPY_DEST);
    list->CopyResource(to, from);
    move(from, D3D12_RESOURCE_STATE_COPY_SOURCE, fromRest); move(to, D3D12_RESOURCE_STATE_COPY_DEST, toRest);
    held = true;
}

static bool Setup(IDXGISwapChain* chain, ID3D12CommandQueue* q) {
    static int state = 0; if (state) return state > 0;
    state = -1;
    DXGI_SWAP_CHAIN_DESC sc{}; chain->GetDesc(&sc); game = sc.OutputWindow; format = sc.BufferDesc.Format;
    if (!game) EnumWindows([](HWND h, LPARAM) -> BOOL { DWORD pid; GetWindowThreadProcessId(h, &pid);
        if (pid == GetCurrentProcessId() && IsWindowVisible(h)) { game = h; return FALSE; } return TRUE; }, 0);
    vareon::game_icon::Apply(game);
    D3D12_DESCRIPTOR_HEAP_DESC r{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1}, s{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 32, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE};
    if (FAILED(chain->GetDevice(IID_PPV_ARGS(&device))) ||
        FAILED(device->CreateDescriptorHeap(&r, IID_PPV_ARGS(&rtv))) || FAILED(device->CreateDescriptorHeap(&s, IID_PPV_ARGS(&srv))) ||
        FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))) ||
        FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr, IID_PPV_ARGS(&list))) ||
        FAILED(list->Close()) || FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) return false;
    done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); io.IniFilename = nullptr;
    io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 18);
    mono = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\consola.ttf", 18);
    ImGui::StyleColorsDark();
    ImGuiStyle& st = ImGui::GetStyle(); st.WindowRounding = 10; st.FrameRounding = 4; st.WindowPadding = {16, 16};
    for (ImVec4& c : st.Colors) c.x = c.y = c.z = (c.x + c.y + c.z) / 3; // greys only, no accent colour
    Save(true);
    st.Colors[ImGuiCol_WindowBg] = {0.055f, 0.055f, 0.06f, 0.82f};
    ImGui_ImplDX12_InitInfo info;
    info.Device = device; info.CommandQueue = q; info.NumFramesInFlight = 2; info.RTVFormat = format; info.SrvDescriptorHeap = srv;
    static bool used[32];
    info.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE* c, D3D12_GPU_DESCRIPTOR_HANDLE* g) {
        int i = 0; while (i < 31 && used[i]) ++i; used[i] = true;
        UINT step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        c->ptr = srv->GetCPUDescriptorHandleForHeapStart().ptr + (SIZE_T)i * step;
        g->ptr = srv->GetGPUDescriptorHandleForHeapStart().ptr + (UINT64)i * step; };
    info.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE c, D3D12_GPU_DESCRIPTOR_HANDLE) {
        used[(c.ptr - srv->GetCPUDescriptorHandleForHeapStart().ptr) / device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)] = false; };
    if (!ImGui_ImplDX12_Init(&info)) return false;
    realProc = (WNDPROC)SetWindowLongPtrW(game, GWLP_WNDPROC, (LONG_PTR)Proc);
    state = 1; return true;
}

// Every few seconds the game is asked for your skin, so the launcher can show the one you're wearing
static bool ShareSkinDue(bool inGame) {
    if (!inGame || GetTickCount64() % 5000 >= 1200) return false;
    for (const auto& p : vareon::sdk::Players()) if (p.self) vareon::capes::ShareSkin(p.skin);
    return true;
}

static void Frame(IDXGISwapChain* chain) {
    static bool broken; ID3D12CommandQueue* q = queue;
    if (broken || !q || !Setup(chain, q)) return;
    IDXGISwapChain3* c3; if (FAILED(chain->QueryInterface(IID_PPV_ARGS(&c3)))) return;
    ID3D12Resource* buffer = nullptr; c3->GetBuffer(c3->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&buffer)); c3->Release();
    if (!buffer) return;
    D3D12_RESOURCE_DESC desc = buffer->GetDesc();
    if (desc.Format != format) { buffer->Release(); return; }
    vareon::capes::Poll();
    bool inGame = InGame();
    menuAllowed = inGame || menuOpen;
    if (menuKey.exchange(false) && (menuOpen || inGame)) { menuOpen = !menuOpen; if (menuOpen) { editing = nullptr; tab = 1; search[0] = 0; } else if (hudEditor) CloseEditor(true); else Save(false); }
    if (menuOpen && (Pressed(VK_ESCAPE) || GetForegroundWindow() != game)) { if (hudEditor) CloseEditor(true); menuOpen = false; bindingMenu = false; Save(false); }
    if (!menuOpen) vareon::hotkeys::Closed();
    if (menuOpen) ClipCursor(nullptr);
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 screen{(float)desc.Width, (float)desc.Height};
    io.DisplaySize = screen; io.MouseDrawCursor = menuOpen;
    static LARGE_INTEGER last; LARGE_INTEGER now, hz; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&hz);
    io.DeltaTime = last.QuadPart ? (float)(now.QuadPart - last.QuadPart) / hz.QuadPart : 1 / 60.f; last = now;
    Input(io, screen.x, screen.y);
    ImGui_ImplDX12_NewFrame(); ImGui::NewFrame();
    float u = screen.y / 900; if (u < 0.8f) u = 0.8f;
    ImGui::GetStyle().FontScaleMain = u;
    vareon::sdk::SetHideCrosshair(mods[4].on);
    CountClicks(); Sprint(inGame); SnapLook(inGame); vareon::zoom::Update(inGame && !menuOpen);
    if (Pressed(VK_F3) && inGame) mods[7].on = !mods[7].on;
    adapterId = device->GetAdapterLuid(); if (menuOpen) overMusic = false;
    if (menuOpen && hudEditor) Editor(screen, u);
    else { if (menuOpen) Menu(screen, u); else menuWheel = 0; Hud(screen, u, inGame || menuOpen); bool tab = mods[15].on && inGame && !menuOpen && Down(VK_TAB); bool skinDue = ShareSkinDue(inGame); vareon::sdk::WantPlayers(tab || skinDue || (menuOpen && previewOpen)); if (!menuOpen) previewOpen = false; if (tab) TabList(screen, u); }
    if (menuOpen && !hudEditor && ImGui::IsMouseReleased(0)) Save(false);
    ImGui::Render();
    allocator->Reset(); list->Reset(allocator, nullptr);
    Freeze(buffer, desc);
    auto view = rtv->GetCPUDescriptorHandleForHeapStart(); device->CreateRenderTargetView(buffer, nullptr, view);
    D3D12_RESOURCE_BARRIER b{}; b.Transition = {buffer, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET};
    list->ResourceBarrier(1, &b);
    list->OMSetRenderTargets(1, &view, FALSE, nullptr); list->SetDescriptorHeaps(1, &srv);
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), list);
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET; b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    list->ResourceBarrier(1, &b); list->Close();
    ID3D12CommandList* lists[] = {list}; realExecute(q, 1, lists);
    static UINT64 ticket; q->Signal(fence, ++ticket); fence->SetEventOnCompletion(ticket, done);
    if (WaitForSingleObject(done, 1000) != WAIT_OBJECT_0) { broken = true; return; }
    buffer->Release();
}

static void STDMETHODCALLTYPE OnExecute(ID3D12CommandQueue* q, UINT n, ID3D12CommandList* const* l) {
    if (q->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT && !queue) { q->AddRef(); queue = q; }
    realExecute(q, n, l);
}
static HRESULT STDMETHODCALLTYPE OnPresent(IDXGISwapChain* c, UINT s, UINT f) { if (!(f & DXGI_PRESENT_TEST)) Frame(c); return realPresent(c, s, f); }
static HRESULT STDMETHODCALLTYPE OnPresent1(IDXGISwapChain1* c, UINT s, UINT f, const DXGI_PRESENT_PARAMETERS* p) { if (!(f & DXGI_PRESENT_TEST)) Frame(c); return realPresent1(c, s, f, p); }

template <class T> static void Hook(void** table, int index, T replacement, T& original) {
    DWORD old; original = reinterpret_cast<T>(table[index]);
    if (!VirtualProtect(&table[index], sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return;
    table[index] = reinterpret_cast<void*>(replacement);
    VirtualProtect(&table[index], sizeof(void*), old, &old);
}

// Temporary objects reveal the vtables shared with the game's queue and swap chain
static DWORD WINAPI Run(LPVOID) {
    ID3D12Device* d = nullptr; ID3D12CommandQueue* q = nullptr; IDXGIFactory4* factory = nullptr; IDXGISwapChain1* chain = nullptr;
    D3D12_COMMAND_QUEUE_DESC qd{};
    HWND w = CreateWindowW(L"STATIC", L"", WS_OVERLAPPED, 0, 0, 8, 8, nullptr, nullptr, nullptr, nullptr);
    DXGI_SWAP_CHAIN_DESC1 sd{}; sd.Width = sd.Height = 8; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 2; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (SUCCEEDED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&d))) && SUCCEEDED(d->CreateCommandQueue(&qd, IID_PPV_ARGS(&q))) &&
        SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) && SUCCEEDED(factory->CreateSwapChainForHwnd(q, w, &sd, nullptr, nullptr, &chain))) {
        void** queueTable = *reinterpret_cast<void***>(q); void** chainTable = *reinterpret_cast<void***>(chain);
        Hook(queueTable, 10, &OnExecute, realExecute);
        Hook(chainTable, 8, &OnPresent, realPresent);
        Hook(chainTable, 22, &OnPresent1, realPresent1);
    }
    if (chain) chain->Release(); if (factory) factory->Release(); if (q) q->Release(); if (d) d->Release();
    DestroyWindow(w);
    return 0;
}

static DWORD WINAPI GameAccess(LPVOID self) { vareon::capes::Start(static_cast<HMODULE>(self)); vareon::sdk::Start(static_cast<HMODULE>(self)); return 0; }

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH)
        if (HANDLE t = CreateThread(nullptr, 0, Run, self, 0, nullptr)) CloseHandle(t);
    if (reason == DLL_PROCESS_ATTACH)
        if (HANDLE t = CreateThread(nullptr, 0, HookMouse, nullptr, 0, nullptr)) CloseHandle(t);
    if (reason == DLL_PROCESS_ATTACH)
        if (HANDLE t = CreateThread(nullptr, 0, Media, nullptr, 0, nullptr)) CloseHandle(t);
    if (reason == DLL_PROCESS_ATTACH)
        if (HANDLE t = CreateThread(nullptr, 0, Keyboard, nullptr, 0, nullptr)) CloseHandle(t);
    if (reason == DLL_PROCESS_ATTACH)
        if (HANDLE t = CreateThread(nullptr, 0, GameAccess, self, 0, nullptr)) CloseHandle(t);
    return TRUE;
}
