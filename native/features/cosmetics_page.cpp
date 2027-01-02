// SPDX-License-Identifier: GPL-3.0-or-later
// The Cosmetics tab: browse, preview on your own character, and equip
#include "cosmetics_page.h"
#include "capes.h"
#include "../sdk/sdk.h"
#include "../sdk/world.h"
#include "imgui.h"
#include <algorithm>
#include <cctype>
#include <cmath>

namespace vareon::cosmetics_page {
namespace {
// Character preview built from your skin: each texel is a flat quad, drawn back to front
struct Quad { float depth; ImVec2 p[4]; ImU32 colour; };
// Like the inventory doll: shaded, seen slightly from above, with the head following the cursor
struct V3 { float x, y, z; };
static V3 Turn(V3 p, float yaw, float pitch) {
    float c = cosf(yaw), s = sinf(yaw), x = p.x * c + p.z * s, z = p.z * c - p.x * s;
    return {x, p.y * cosf(pitch) + z * sinf(pitch), z * cosf(pitch) - p.y * sinf(pitch)};
}
void Preview(const std::vector<uint32_t>& skin, const vareon::capes::Texture* cape, float swing, float yaw, float headYaw, float headPitch, ImVec2 centre, float scale) {
    static std::vector<Quad> quads; quads.clear();
    bool head = false;
    auto face = [&](V3 o, V3 across, V3 down, int w, int h, V3 normal, auto colour) {
        V3 n = head ? Turn(normal, headYaw, headPitch) : normal; n = Turn(n, yaw, 0.16f);
        if (n.z <= 0) return; // facing away
        float light = 0.55f + 0.45f * (std::max)(0.0f, -0.3f * n.x - 0.55f * n.y + 0.78f * n.z);
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            ImU32 col = colour(x, y); if (!(col >> 24)) continue;
            Quad q; q.depth = 0;
            q.colour = IM_COL32((int)((col & 255) * light), (int)(((col >> 8) & 255) * light), (int)(((col >> 16) & 255) * light), 255);
            const int cx[] = {0,1,1,0}, cy[] = {0,0,1,1};
            for (int i = 0; i < 4; ++i) {
                float a = (float)(x + cx[i]), b = (float)(y + cy[i]);
                V3 p{o.x + across.x * a + down.x * b, o.y + across.y * a + down.y * b, o.z + across.z * a + down.z * b};
                if (head) { p = Turn({p.x, p.y - 8, p.z}, headYaw, headPitch); p.y += 8; } // turns at the neck
                p = Turn({p.x, p.y - 16, p.z}, yaw, 0.16f);
                q.p[i] = {centre.x + p.x * scale, centre.y + p.y * scale}; q.depth += p.z;
            }
            quads.push_back(q);
        }
    };
    auto box = [&](float x0, float y0, float z0, int w, int h, int d, int u, int v, float grow, bool overlay, ImU32 plain) {
        float sx = (w + 2 * grow) / w, sy = (h + 2 * grow) / h, sz = (d + 2 * grow) / d;
        x0 -= grow; y0 -= grow; z0 -= grow; float x1 = x0 + w * sx, z1 = z0 + d * sz;
        auto tex = [&](int tu, int tv) { return [&, tu, tv](int x, int y) -> ImU32 {
            if (skin.size() != 4096) return overlay ? 0 : plain;
            uint32_t p = skin[(tv + y) * 64 + tu + x];
            return overlay ? ((p >> 24) > 127 ? p : 0) : p | 0xFF000000u; }; };
        face({x0, y0, z1}, {sx, 0, 0}, {0, sy, 0}, w, h, {0, 0, 1}, tex(u + d, v + d));
        face({x1, y0, z0}, {-sx, 0, 0}, {0, sy, 0}, w, h, {0, 0, -1}, tex(u + 2 * d + w, v + d));
        face({x0, y0, z0}, {0, 0, sz}, {0, sy, 0}, d, h, {-1, 0, 0}, tex(u, v + d));
        face({x1, y0, z1}, {0, 0, -sz}, {0, sy, 0}, d, h, {1, 0, 0}, tex(u + d + w, v + d));
        face({x0, y0, z0}, {sx, 0, 0}, {0, 0, sz}, w, d, {0, -1, 0}, tex(u + d, v));
    };
    bool full = skin.size() == 4096, modern = full && (skin[52 * 64 + 22] >> 24);
    int arm = modern && !(skin[20 * 64 + 54] >> 24) ? 3 : 4; // slim skins leave that column clear
    const ImU32 flesh = IM_COL32(190,150,120,255), shirt = IM_COL32(70,110,150,255), legs = IM_COL32(50,50,90,255);
    head = true;
    box(-4, 0, -4, 8, 8, 8, 0, 0, 0, false, flesh); box(-4, 0, -4, 8, 8, 8, 32, 0, 0.5f, true, 0);
    head = false;
    box(-4, 8, -2, 8, 12, 4, 16, 16, 0, false, shirt);
    box(-4.0f - arm, 8, -2, arm, 12, 4, 40, 16, 0, false, flesh);
    box(4, 8, -2, arm, 12, 4, modern ? 32 : 40, modern ? 48 : 16, 0, false, flesh);
    box(-4, 20, -2, 4, 12, 4, 0, 16, 0, false, legs);
    box(0, 20, -2, 4, 12, 4, modern ? 16 : 0, modern ? 48 : 16, 0, false, legs);
    if (modern) { // jacket, sleeves, trousers
        box(-4, 8, -2, 8, 12, 4, 16, 32, 0.25f, true, 0);
        box(-4.0f - arm, 8, -2, arm, 12, 4, 40, 32, 0.25f, true, 0);
        box(4, 8, -2, arm, 12, 4, 48, 48, 0.25f, true, 0);
        box(-4, 20, -2, 4, 12, 4, 0, 32, 0.25f, true, 0);
        box(0, 20, -2, 4, 12, 4, 0, 48, 0.25f, true, 0);
    }
    if (cape) { // hangs from the shoulders, swaying a little
        const int scale = cape->Scale(), detail = (std::min)(scale, 4), step = scale / detail, frame = vareon::capes::Frame(*cape);
        const float k = 1.0f / detail;
        auto outer = [&](int x, int y) -> ImU32 { return cape->At(frame, scale + x * step, scale + y * step); };
        auto inner = [&](int x, int y) -> ImU32 { return cape->At(frame, 12 * scale + x * step, scale + y * step); };
        face({5, 8, -3.2f}, {-k, 0, 0}, {0, k, -swing * k}, 10 * detail, 16 * detail, {0, 0, -1}, outer);
        face({-5, 8, -2.4f}, {k, 0, 0}, {0, k, -swing * k}, 10 * detail, 16 * detail, {0, 0, 1}, inner);
    }
    std::sort(quads.begin(), quads.end(), [](const Quad& a, const Quad& b) { return a.depth < b.depth; });
    ImDrawList* d = ImGui::GetWindowDrawList();
    ImDrawListFlags flags = d->Flags; d->Flags &= ~ImDrawListFlags_AntiAliasedFill; // smoothing leaves seams between texels
    for (const Quad& q : quads) d->AddQuadFilled(q.p[0], q.p[1], q.p[2], q.p[3], q.colour);
    d->Flags = flags;
}

std::string Lower(std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }

bool Tab(const char* text, bool on, ImVec2 size) {
    ImGui::PushStyleColor(ImGuiCol_Button, on ? IM_COL32(242,242,242,255) : IM_COL32(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_Text, on ? IM_COL32(14,14,14,255) : IM_COL32(170,170,170,255));
    bool hit = ImGui::Button(text, size);
    ImGui::PopStyleColor(2);
    return hit;
}
}

void Draw(float u) {
    static std::string shown; static int kind = 0, drawn = -10; static float yaw = 3.6f, target = 3.6f;
    static std::vector<uint32_t> skin; static char search[32] = "";
    cosmetics::State state = capes::Current();
    if (ImGui::GetFrameCount() != drawn + 1) shown = state.cape; // just opened: start from what you wear
    drawn = ImGui::GetFrameCount();
    for (const auto& p : sdk::Players()) if (p.self && !p.skin.empty() && p.skin != skin) { skin = p.skin; capes::ShareSkin(skin); }

    const char* kinds[] = {"All capes", "Owned"};
    ImGui::BeginChild("##kinds", {140 * u, 0});
    for (int i = 0; i < 2; ++i) if (Tab(kinds[i], kind == i, {132 * u, 34 * u})) kind = i;
    ImGui::Dummy({1, 16 * u});
    ImGui::TextUnformatted("Cape movement");
    if (Tab("Default", !state.physics, {132 * u, 30 * u})) capes::SetPhysics(false);
    if (Tab("Physics", state.physics, {132 * u, 30 * u})) capes::SetPhysics(true);
    ImGui::EndChild(); ImGui::SameLine();

    ImGui::BeginChild("##items", {344 * u, 0});
    ImGui::SetNextItemWidth(340 * u); ImGui::InputTextWithHint("##find", "Search", search, sizeof(search));
    std::string name = "No cape";
    int listed = 0;
    for (const auto& item : capes::Items()) {
        if (item.id == shown) name = item.name;
        if ((kind == 1 && !item.owned) || Lower(item.name).find(Lower(search)) == std::string::npos) continue;
        ++listed;
        ImGui::PushID(item.id.c_str());
        ImVec2 a = ImGui::GetCursorScreenPos();
        auto at = [&](float x, float y) { return ImVec2{a.x + x * u, a.y + y * u}; };
        bool clicked = ImGui::InvisibleButton("show", {230 * u, 64 * u});
        ImDrawList* d = ImGui::GetWindowDrawList();
        bool on = state.cape == item.id;
        d->AddRectFilled(a, at(340, 64), shown == item.id ? IM_COL32(70,70,70,235) : IM_COL32(32,32,32,215), 8 * u);
        if (auto image = capes::Image(item.id)) { // the back of the cape as a thumbnail
            const int scale = image->Scale(), detail = (std::min)(scale, 2), step = scale / detail, frame = capes::Frame(*image);
            const float size = 3.0f / detail;
            for (int y = 0; y < 16 * detail; ++y) for (int x = 0; x < 10 * detail; ++x) {
                ImU32 c = image->At(frame, scale + x * step, scale + y * step);
                if (c >> 24) d->AddRectFilled(at(14 + x * size, 8 + y * size), at(14 + (x + 1) * size, 8 + (y + 1) * size), c);
            }
        }
        d->AddText(at(58, 13), IM_COL32_WHITE, item.name.c_str());
        d->AddText(at(58, 35), IM_COL32(150,150,155,255), on ? "Equipped" : item.owned ? "Owned" : "Not owned");
        if (clicked) { shown = item.id; target = 3.6f; }
        ImGui::SetCursorScreenPos(at(240, 18));
        if (!item.owned) ImGui::BeginDisabled();
        if (ImGui::Button(on ? "Unequip" : item.owned ? "Equip" : "Locked", {88 * u, 28 * u})) {
            capes::Equip(on ? "" : item.id); shown = on ? "" : item.id; target = 3.6f;
        }
        if (!item.owned) ImGui::EndDisabled();
        ImGui::SetCursorScreenPos(at(0, 70)); ImGui::Dummy({1, 0});
        ImGui::PopID();
    }
    if (!listed) ImGui::TextUnformatted("No capes match");
    ImGui::Spacing();
    if (!sdk::CapesAvailable()) ImGui::TextWrapped("Capes can't be drawn in the world. %s", sdk::CapeStatus().c_str());
    else ImGui::TextWrapped("Only you can see your cape for now. Switch to third person to see it.");
    ImGui::EndChild(); ImGui::SameLine();

    ImGui::BeginChild("##preview", {0, 0});
    ImVec2 at = ImGui::GetCursorScreenPos(), area = ImGui::GetContentRegionAvail(), mouse = ImGui::GetIO().MousePos;
    ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + area.x, at.y + area.y}, IM_COL32(32,32,32,215), 8 * u);
    float footer = 64 * u;
    if (area.x > 1 && area.y > footer + 1) ImGui::InvisibleButton("##turn", {area.x, area.y - footer});
    if (ImGui::IsItemActive()) target = yaw = yaw + ImGui::GetIO().MouseDelta.x * 0.012f;
    yaw += (target - yaw) * (std::min)(1.0f, ImGui::GetIO().DeltaTime * 10);
    ImVec2 centre{at.x + area.x / 2, at.y + (area.y - footer) / 2};
    auto lean = [](float v) { return v < -1 ? -1.0f : v > 1 ? 1.0f : v; };
    float lookX = lean((mouse.x - centre.x) / (260 * u)), lookY = lean((mouse.y - (centre.y - 90 * u)) / (260 * u));
    bool front = cosf(yaw) > 0; // the head only follows while the face is towards you
    auto image = capes::Image(shown);
    float swing = 0.14f + 0.035f * (float)std::sin(ImGui::GetTime() * 1.6);
    Preview(skin, image.get(), swing, yaw, front ? lookX * 0.9f - (yaw - 0.45f) * 0.5f : 0, front ? lookY * 0.45f : 0, centre, (std::min)((area.y - footer) / 38, area.x / 20));
    ImDrawList* d = ImGui::GetWindowDrawList();
    if (skin.empty()) d->AddText({at.x + 10, at.y + 10}, IM_COL32(170,170,170,255), "Join a world to see your skin");
    std::string line = shown == state.cape ? name : "Previewing " + name;
    d->AddText({centre.x - ImGui::CalcTextSize(line.c_str()).x / 2, at.y + area.y - footer}, IM_COL32_WHITE, line.c_str());
    if (shown != state.cape) { // ImGui stops the game if the cursor is moved and nothing is then drawn there
        ImGui::SetCursorScreenPos({centre.x - 60 * u, at.y + area.y - 36 * u});
        if (ImGui::Button("Reset preview", {120 * u, 28 * u})) shown = state.cape;
    }
    ImGui::EndChild();
}
}
