// SPDX-License-Identifier: GPL-3.0-or-later
// Tests for the parts of the client that don't need Windows. From this folder:
//   g++ -std=c++20 portable_tests.cpp -o tests && ./tests     (or cl /std:c++20 /EHsc portable_tests.cpp)
// Windows headers define these as macros, so the client's headers must not use them as names
#include <cstring>
#include <string>
#include <vector>
#include <map>
#define small char
#define hyper long long
#define near
#define far
#define interface struct
#include "../../native/features/hotkey_rules.h"
#include "../../native/features/zoom_math.h"
#include "../../native/sdk/game_string.h"
#include "../../native/sdk/pattern.h"
#include "../../native/sdk/version_data.h"
#include "../../native/features/cape_sim.h"
#include "../../native/features/cosmetics_state.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

using namespace vareon;
static int failures;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

// Runs a cape through a movement script and checks it stays whole, outside the body and finite
template <class Sim> static void CapeMoves(const char* label) {
    using namespace vareon::cape;
    Sim sim; Wearer w; Shape s; int bad = 0; float trail = 0;
    for (float rate : {30.0f, 60.0f, 240.0f}) {
        sim.Reset(); float dt = 1 / rate; w = {};
        for (float t = 0; t < 16; t += dt) {
            Vec f = Forward(w.yaw); w.sneaking = t > 9 && t < 11;
            w.prone = t > 13 && t < 15; w.pitch = w.prone ? 60 * std::sin((t - 13) * 3) : 0;
            if (t > 1 && t < 5) w.feet = w.feet + f * (5.6f * dt);          // sprint
            if (t > 5 && t < 6) w.feet.y += (t < 5.5f ? 4 : -4) * dt;       // jump
            if (t > 6 && t < 7) w.feet.y -= 30 * dt;                        // long fall
            if (t > 7 && t < 9) w.yaw += 540 * dt;                          // spin
            if (t > 11 && t < 12) w.feet = w.feet - f * (4 * dt);           // backwards
            if (t > 12 && t < 12.0f + dt) w.feet.x += 500;                  // teleport
            s = sim.Update(w, dt);
            if (rate == 60 && t > 4.5f && t < 4.5f + dt) trail = -Dot(s.point[Segments] - s.point[0], Forward(w.yaw));
            for (int i = 1; i <= Segments; ++i) {
                float length = Length(s.point[i] - s.point[i - 1]);
                if (!(length > SegmentLength * 0.6f && length < SegmentLength * 1.4f)) ++bad;
                if (Dot(s.point[i] - s.point[0], Pose(w).out) < -0.06f) ++bad; // inside the body
                if (!w.prone && s.point[i].y - s.point[0].y > 0.4f) ++bad;
            }
        }
        Vec last = s.point[Segments];
        for (int i = 0; i < rate; ++i) s = sim.Update(w, dt);
        CHECK(Length(s.point[Segments] - last) < 0.03f); // settles, no shaking
        CHECK(s.point[Segments].y < s.point[0].y - 0.7f); // hangs down at rest
    }
    for (bool prone : {false, true}) { // at rest the cape lies on a sneaking or swimming back
        Sim still; Wearer posed; posed.sneaking = !prone; posed.prone = prone;
        for (int i = 0; i < 400; ++i) s = still.Update(posed, 1.0f / 60);
        Vec tip = s.point[Segments] - s.point[0]; Body body = Pose(posed);
        CHECK(Dot(tip, body.down) > 0.7f && Dot(tip, body.out) > -0.03f && Dot(tip, body.out) < 0.35f);
        if (prone) CHECK(std::fabs(tip.y) < 0.35f && Anchor(posed).y < 0.6f); // low and flat, not floating
    }
    if (bad) std::printf("%s: %d bad rows\n", label, bad);
    CHECK(bad == 0);
    CHECK(trail > 0.2f); // streams behind while sprinting
    std::printf("%s: tip trails %.2f blocks when sprinting\n", label, trail);
}

int main() {
    CapeMoves<vareon::cape::Classic>("default");
    CapeMoves<vareon::cape::Cloth>("physics");
    {
        using namespace vareon::cosmetics;
        auto items = ParseCatalogue("# x\nvareon|Vareon|vareon.png|1\r\nlocked|Locked|l.png|0\nbad|Bad|../x.png|1\nshort|x\n");
        CHECK(items.size() == 2 && Owned(items, "vareon") && !Owned(items, "locked") && !Owned(items, "nothing"));
        CHECK(ParseState("1").cape == "vareon" && ParseState("0").cape.empty() && ParseState("").cape.empty());
        State s{"crimson", true}; State back = ParseState(WriteState(s));
        std::vector<int> delays = ParseDelays("50\r\n200\njunk\n5\n", 4);
        CHECK(delays.size() == 4 && delays[0] == 50 && delays[1] == 200 && delays[2] == 100 && delays[3] == 20);
        CHECK(FrameAt(delays, 0) == 0 && FrameAt(delays, 49) == 0 && FrameAt(delays, 50) == 1 && FrameAt(delays, 250) == 2 && FrameAt(delays, 370) == 0);
        CHECK(FrameAt({}, 5) == 0);
        CHECK(back.cape == "crimson" && back.physics && ParseState(WriteState({})).cape.empty());
    }
    auto p = ParsePattern("48 ? 90");
    CHECK(p.size() == 3 && p[0] == 0x48 && p[1] == -1 && p[2] == 0x90);
    CHECK(ParsePattern("").empty()); CHECK(ParsePattern("? 48").empty()); CHECK(ParsePattern("4 90").empty()); CHECK(ParsePattern("ZZ").empty());

    const uint8_t data[] = {0x48, 1, 0x90, 0, 0x48, 2, 0x90};
    std::vector<const uint8_t*> found;
    FindAll(data, sizeof(data), p, found);
    CHECK(found.size() == 2 && found[0] == data && found[1] == data + 4);
    found.clear(); FindAll(data, 2, p, found); CHECK(found.empty());

    const uint8_t call[] = {0xE8, 0x05, 0, 0, 0}, back[] = {0xE8, 0xFB, 0xFF, 0xFF, 0xFF};
    CHECK(Relative(call, 1) == call + 10); CHECK(Relative(back, 1) == back);

    std::ifstream file("../../native/versions/1.26.71.1.json"); std::stringstream content; content << file.rdbuf();
    auto v = ParseVersionData(content.str());
    CHECK(v["version"] == "1.26.71.1");
    for (const char* name : {"MinecraftGame::_update", "MinecraftPackets::createPacket", "operatorNew", "LevelRenderer::renderLevel"}) CHECK(!ParsePattern(v[name]).empty());
    for (const char* name : {"MinecraftGame::clientInstances", "ClientInstance::getLocalPlayer", "Player::packetSender",
             "PacketSender::sendToServer", "CommandRequestPacket::command", "CommandRequestPacket::originType", "CommandRequestPacket::internalSource",
             "LevelRenderer::player", "LevelRendererPlayer::fovX", "LevelRendererPlayer::fovY"}) {
        uint32_t n; CHECK(ParseNumber(v[name], n));
    }
    uint32_t n; CHECK(ParseNumber("0x838", n) && n == 0x838); CHECK(!ParseNumber("", n)); CHECK(!ParseNumber("12x", n)); CHECK(!ParseNumber("-1", n));

    int allocations = 0;
    auto allocate = [&](size_t size) { ++allocations; return std::malloc(size); };
    GameString s{}; s.capacity = 15;
    CHECK(s.Assign("/time set day", 13, allocate) && allocations == 0 && s.size == 13 && !std::strcmp(s.local, "/time set day"));
    CHECK(!s.Assign("/x", 2, allocate)); // not empty any more
    GameString l{}; l.capacity = 15;
    CHECK(l.Assign("/gamemode creative", 18, allocate) && allocations == 1 && l.capacity == 18 && !std::strcmp(l.large, "/gamemode creative"));
    std::free(l.large);
    GameString f{}; f.capacity = 15;
    CHECK(!f.Assign("/gamemode creative", 18, [](size_t) -> void* { return nullptr; }) && f.Empty());
    std::string huge(2000, 'a'); CHECK(!f.Assign(huge.data(), huge.size(), allocate));

    CHECK(CleanCommand("  time set day ") == "/time set day"); CHECK(CleanCommand("/tp ~ ~1 ~") == "/tp ~ ~1 ~");
    CHECK(CleanCommand("") == ""); CHECK(CleanCommand(" / ") == ""); CHECK(CleanCommand("/say a\r\n") == "/say a");
    CHECK(CleanCommand(std::string(300, 'a')) == "");

    Hotkey h; CHECK(ReadHotkey(WriteHotkey({Ctrl | Alt, 'G', "/gamemode creative"}), h));
    CHECK(h.mods == (Ctrl | Alt) && h.key == 'G' && h.command == "/gamemode creative");
    CHECK(ReadHotkey("0 71 /say hi\r", h) && h.command == "/say hi");
    CHECK(!ReadHotkey("", h)); CHECK(!ReadHotkey("0 71", h)); CHECK(!ReadHotkey("9 71 /a", h)); CHECK(!ReadHotkey("0 16 /a", h)); CHECK(!ReadHotkey("0 999 /a", h));

    std::vector<Hotkey> all{{0, 'G', "/a"}, {Ctrl, 'G', "/b"}};
    CHECK(MatchHotkey(all, 0, 'G', 0) == 0); CHECK(MatchHotkey(all, Ctrl, 'G', Ctrl) == 1); // an exact match wins
    CHECK(MatchHotkey(all, Shift, 'G', Shift) == 0); // sneaking doesn't block a plain hotkey
    CHECK(MatchHotkey(all, Alt, 'G', Ctrl | Shift) == -1); CHECK(MatchHotkey(all, 0, 'H', 0) == -1);
    CHECK(FindHotkey(all, Ctrl, 'G', 1) == -1);

    CHECK(ClampZoom(0) == MinZoom); CHECK(ClampZoom(NAN) == MinZoom); CHECK(ClampZoom(99) == MaxZoom);
    CHECK(ScrollZoom(4, 1) > 4 && ScrollZoom(4, -1) < 4 && ScrollZoom(4, 0) == 4 && ScrollZoom(MaxZoom, 5) == MaxZoom);
    float z = 1; for (int i = 0; i < 120; ++i) z = Ease(z, 4, 1 / 120.f); CHECK(z == 4);
    CHECK(Ease(1, 4, 0) == 1); CHECK(Ease(1, 4, 10) == 4);

    MouseAxis axis;
    CHECK(axis.Filter(1000, 1) == 1000); CHECK(axis.Filter(1100, 1) == 1100);
    CHECK(axis.Filter(1200, 0) == 1100); CHECK(axis.Filter(1210, 1) == 1110); // frozen, then no jump
    CHECK(axis.Filter(1250, 0.25) == 1120); CHECK(axis.Filter(1250, 0.25) == 1120);
    CHECK(axis.Filter(1210, 0.25) == 1110); CHECK(axis.Filter(1250, 0.25) == 1120); // re-reading an older report
    MouseAxis fine; fine.Filter(0, 1); for (int i = 1; i <= 100; ++i) fine.Filter(i, 0.1); CHECK(fine.Filter(100, 0.1) == 10);

    std::printf(failures ? "%d failed\n" : "All tests passed\n", failures);
    return failures != 0;
}
