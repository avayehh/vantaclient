// SPDX-License-Identifier: GPL-3.0-or-later
// The game layouts and the way commands are sent come from Latite Client (GPL-3.0),
// https://github.com/LatiteClient/Latite. Rewritten for Vareon in 2026. See THIRD_PARTY_NOTICES.md.
#include "sdk.h"
#include "../features/zoom_math.h"
#include "game_string.h"
#include "pattern.h"
#include "version_data.h"
#include <appmodel.h>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include "MinHook.h"

namespace vareon::sdk {
namespace {
std::mutex lock;
std::string status = "Starting...", zoomStatus = "Starting...";
std::deque<std::pair<std::string, ULONGLONG>> pending;
std::atomic<bool> ready{false}, zoomReady{false}, zoomSmooth{true};
std::atomic<float> zoomTarget{1.0f};
std::atomic<bool> handReady{false}, hideHand{false};
bool (*realGetHideHand)(void*);
bool OnGetHideHand(void* options) { bool own = realGetHideHand(options); return hideHand || own; }
struct CameraLayout { uint32_t player, fovX, fovY; } camera;

struct Layout { uint32_t clients, getLocalPlayer, packetSender, sendToServer, command, originType, internalSource; } layout;
const uint8_t* createPacketAt; const uint8_t* allocatorAt;

void Log(const char* format, ...) {
    static FILE* file = [] {
        wchar_t root[MAX_PATH]{}; GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
        std::wstring dir = std::wstring(root) + L"\\Vareon"; CreateDirectoryW(dir.c_str(), nullptr);
        FILE* f = nullptr; _wfopen_s(&f, (dir + L"\\vareon.log").c_str(), L"w"); return f;
    }();
    if (!file) return;
    va_list args; va_start(args, format); vfprintf(file, format, args); va_end(args);
    fputc('\n', file); fflush(file);
}

void SetStatus(const std::string& text) { { std::lock_guard<std::mutex> g(lock); status = text; } Log("Commands: %s", text.c_str()); }
void SetZoomStatus(const std::string& text) { { std::lock_guard<std::mutex> g(lock); zoomStatus = text; } Log("Zoom: %s", text.c_str()); }

// 1.26.71.1 is packaged as 1.26.7101.0
std::string GameVersion() {
    BYTE buffer[1024]; UINT32 bytes = sizeof(buffer);
    if (GetCurrentPackageId(&bytes, buffer) != ERROR_SUCCESS) return "";
    auto v = reinterpret_cast<PACKAGE_ID*>(buffer)->version;
    char text[48]; snprintf(text, sizeof(text), "%d.%d.%d.%d", v.Major, v.Minor, v.Build / 100, v.Build % 100);
    return text;
}

// Finds a signature in the game's executable sections. Every match must lead to the same place,
// so an ambiguous signature is rejected instead of guessed.
template <class Resolve> const uint8_t* Find(const char* name, const std::string& text, Resolve resolve) {
    auto pattern = ParsePattern(text);
    auto base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    std::vector<const uint8_t*> matches;
    auto section = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section)
        if (section->Characteristics & IMAGE_SCN_MEM_EXECUTE)
            FindAll(base + section->VirtualAddress, section->Misc.VirtualSize, pattern, matches);
    const uint8_t* result = nullptr;
    for (const uint8_t* match : matches) {
        const uint8_t* target = resolve(match);
        if (result && target != result) { Log("%s: ambiguous (%zu matches)", name, matches.size()); return nullptr; }
        result = target;
    }
    if (result) Log("%s: found at +0x%llX (%zu match)", name, (unsigned long long)(result - base), matches.size());
    else Log("%s: not found", name);
    return result;
}

template <class R, class... A> R Virtual(void* object, size_t index, A... args) {
    using Fn = R (*)(void*, A...);
    return (*reinterpret_cast<Fn**>(object))[index](object, args...);
}
template <class T> T& At(void* object, size_t offset) { return *reinterpret_cast<T*>(static_cast<char*>(object) + offset); }

struct ClientEntry { void* unused[3]; std::shared_ptr<void> instance; };
constexpr uint8_t CommandRequest = 0x4D;

// Returns nullptr when sent or when there is no player to send for, otherwise what went wrong
const char* Send(void* game, const std::string& command) {
    auto& clients = At<std::map<uint8_t, ClientEntry>>(game, layout.clients);
    if (clients.size() > 4) return "unexpected client list";
    auto primary = clients.find(0);
    if (primary == clients.end() || !primary->second.instance) return nullptr;
    void* player = Virtual<void*>(primary->second.instance.get(), layout.getLocalPlayer);
    if (!player) return nullptr;
    void* sender = At<void*>(player, layout.packetSender);
    if (!sender) return nullptr;
    auto create = reinterpret_cast<std::shared_ptr<void> (*)(int)>(createPacketAt);
    std::shared_ptr<void> packet = create(CommandRequest);
    // two checks that the layout is what the data file says, before anything is written
    if (!packet || Virtual<uint8_t>(packet.get(), 1) != CommandRequest) return "unexpected packet type";
    GameString& text = At<GameString>(packet.get(), layout.command);
    if (!text.Empty()) return "unexpected packet layout";
    void* allocator = *reinterpret_cast<void* const*>(allocatorAt);
    if (!allocator) return "game allocator not ready";
    if (!text.Assign(command.data(), command.size(), [&](size_t n) { return Virtual<void*>(allocator, 1, n); })) return "command too long";
    At<uint8_t>(packet.get(), layout.originType) = 0; // sent as the player
    At<bool>(packet.get(), layout.internalSource) = true;
    Virtual<void>(sender, layout.sendToServer, packet.get());
    return nullptr;
}

// A wrong offset would otherwise close the game
const char* SendGuarded(void* game, const std::string& command) {
    __try { return Send(game, command); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return "the game rejected it (outdated offsets?)"; }
}

using UpdateFn = void* (*)(void*, void*, void*, void*);
UpdateFn realUpdate;

std::atomic<uint32_t> stateVector{0}, rotation{0};
std::atomic<float> yawNow;
std::atomic<float> posX, posY, posZ;
std::atomic<ULONGLONG> posAt{0};

void ReadPosition(void* game) {
    if (!stateVector) return;
    __try {
        auto* clients = &At<std::map<uint8_t, ClientEntry>>(game, layout.clients);
        if (clients->size() > 4) return;
        void* client = nullptr;
        auto& all = *clients;
        for (auto& entry : all) if (entry.first == 0) client = entry.second.instance.get();
        if (!client) return;
        void* player = Virtual<void*>(client, layout.getLocalPlayer);
        if (!player) return;
        const float* p = At<float*>(player, stateVector);
        if (!p || !(p[0] > -4e7f && p[0] < 4e7f && p[1] > -1e5f && p[1] < 1e5f && p[2] > -4e7f && p[2] < 4e7f)) return;
        posX = p[0]; posY = p[1] - 1.62f; posZ = p[2]; posAt = GetTickCount64(); // stored at eye height
        if (const float* r = rotation ? At<float*>(player, rotation) : nullptr) yawNow = r[1]; // pitch, yaw
    } __except (EXCEPTION_EXECUTE_HANDLER) { stateVector = 0; }
}

void* OnUpdate(void* game, void* b, void* c, void* d) {
    void* result = realUpdate(game, b, c, d);
    if (ready) ReadPosition(game);
    std::string command;
    {
        std::lock_guard<std::mutex> g(lock);
        while (!pending.empty() && command.empty()) {
            // never run a command late
            if (GetTickCount64() - pending.front().second < 1000) command = pending.front().first;
            pending.pop_front();
        }
    }
    if (!command.empty() && ready) if (const char* problem = SendGuarded(game, command)) {
        ready = false;
        SetStatus(std::string("Commands stopped: ") + problem);
    }
    return result;
}
// The game recalculates these two values every frame, so scaling them never builds up
const char* ApplyZoom(void* levelRenderer, float factor) {
    void* player = At<void*>(levelRenderer, camera.player);
    if (!player) return nullptr;
    float& x = At<float>(player, camera.fovX);
    float& y = At<float>(player, camera.fovY);
    // normal values are close to 1; anything else means the offsets are wrong
    if (!(x > 0.05f && x < 30 && y > 0.05f && y < 30)) return "unexpected field of view values";
    x *= factor; y *= factor;
    return nullptr;
}

const char* ApplyZoomGuarded(void* levelRenderer, float factor) {
    __try { return ApplyZoom(levelRenderer, factor); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return "the game rejected it (outdated offsets?)"; }
}

UpdateFn realRenderLevel;

void* OnRenderLevel(void* levelRenderer, void* b, void* c, void* d) {
    void* result = realRenderLevel(levelRenderer, b, c, d);
    static float current = 1; static auto last = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    float seconds = std::chrono::duration<float>(now - last).count(); last = now;
    if (!zoomReady) return result;
    float target = zoomTarget;
    current = zoomSmooth ? Ease(current, target, seconds) : target;
    if (current != 1) if (const char* problem = ApplyZoomGuarded(levelRenderer, current)) {
        zoomReady = false;
        SetZoomStatus(std::string("Stopped: ") + problem);
    }
    return result;
}

template <class Fn> bool Hook(const uint8_t* at, void* replacement, Fn& original) {
    auto target = const_cast<uint8_t*>(at);
    return MH_CreateHook(target, replacement, reinterpret_cast<void**>(&original)) == MH_OK && MH_EnableHook(target) == MH_OK;
}

using Data = std::map<std::string, std::string>;

bool Numbers(Data& data, std::initializer_list<std::pair<const char*, uint32_t*>> numbers) {
    for (auto& [name, target] : numbers)
        if (!ParseNumber(data[name], *target)) { Log("bad offset %s", name); return false; }
    return true;
}

void StartCommands(Data& data) {
    if (!Numbers(data, {{"MinecraftGame::clientInstances", &layout.clients}, {"ClientInstance::getLocalPlayer", &layout.getLocalPlayer},
        {"Player::packetSender", &layout.packetSender}, {"PacketSender::sendToServer", &layout.sendToServer},
        {"CommandRequestPacket::command", &layout.command}, {"CommandRequestPacket::originType", &layout.originType},
        {"CommandRequestPacket::internalSource", &layout.internalSource}})) { SetStatus("Unavailable: bad version data"); return; }
    // a call instruction, a function start, and a function that loads the allocator at +8
    const uint8_t* updateAt = Find("MinecraftGame::_update", data["MinecraftGame::_update"], [](const uint8_t* m) { return Relative(m, 1); });
    createPacketAt = Find("MinecraftPackets::createPacket", data["MinecraftPackets::createPacket"], [](const uint8_t* m) { return m; });
    allocatorAt = Find("operatorNew", data["operatorNew"], [](const uint8_t* m) { return Relative(m, 11); });
    if (!updateAt || !createPacketAt || !allocatorAt) { SetStatus("Unavailable on this version (see vareon.log)"); return; }
    if (!Hook(updateAt, reinterpret_cast<void*>(&OnUpdate), realUpdate)) { SetStatus("Unavailable: could not hook the game"); return; }
    ready = true;
    SetStatus("Ready");
}

void StartCamera(Data& data) {
    if (!Numbers(data, {{"LevelRenderer::player", &camera.player}, {"LevelRendererPlayer::fovX", &camera.fovX},
        {"LevelRendererPlayer::fovY", &camera.fovY}})) { SetZoomStatus("Unavailable: bad version data"); return; }
    const uint8_t* at = Find("LevelRenderer::renderLevel", data["LevelRenderer::renderLevel"], [](const uint8_t* m) { return m; });
    if (!at) { SetZoomStatus("Unavailable on this version (see vareon.log)"); return; }
    if (!Hook(at, reinterpret_cast<void*>(&OnRenderLevel), realRenderLevel)) { SetZoomStatus("Unavailable: could not hook the game"); return; }
    zoomReady = true;
    SetZoomStatus("Ready");
}

// Options::getHideHand, from Latite
void StartHand(Data& data) {
    const uint8_t* at = Find("Options::getHideHand", data["Options::getHideHand"], [](const uint8_t* m) { return m; });
    if (at && Hook(at, reinterpret_cast<void*>(&OnGetHideHand), realGetHideHand)) handReady = true;
    else Log("Hide hand: unavailable");
}

// Sprint: sets the sprint input the game reads, so no key is pressed. The movement system's
// ninth argument is the player's MoveInputComponent (confirmed on 1.26.71.1 with a probe).
using U = uintptr_t;
using InputFn = void (*)(U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U);
InputFn realInput;
std::atomic<bool> sprintReady{false}, wantSprint{false};
constexpr size_t RawInput = 16;
constexpr uint32_t SprintBit = 1u << 8;

bool WriteSprint(U component, bool on) {
    __try {
        uint32_t& raw = *reinterpret_cast<uint32_t*>(component + RawInput);
        if (on) raw |= SprintBit; else raw &= ~SprintBit;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void OnInput(U a, U b, U c, U d, U e, U f, U g, U h, U i, U j, U k, U l, U m, U n, U o, U p, U q, U r) {
    static bool forced;
    bool want = wantSprint;
    // when turning off, release once so the input cannot stay stuck
    if (sprintReady && (want || forced)) {
        if (!WriteSprint(i, want)) { sprintReady = false; Log("Sprint stopped: could not write the input"); }
        forced = want;
    }
    realInput(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, r);
}

void StartSprint(Data& data) {
    const char* name = "ClientInputUpdateSystemInternal::tickUpdateClientInput";
    const uint8_t* at = Find(name, data[name], [](const uint8_t* m) { return m; });
    if (at && Hook(at, reinterpret_cast<void*>(&OnInput), realInput)) { sprintReady = true; Log("Sprint: ready"); }
    else Log("Sprint: unavailable, using key presses");
}

// Hiding the game's crosshair. Hook and signatures from Flarial (AGPL-3.0), see THIRD_PARTY_NOTICES.md
std::atomic<bool> cursorReady{false}, hideCursor{false};
using CursorFn = void* (*)(void*, void*, void*, void*, uintptr_t, void*);
CursorFn realCursor;
void* OnCursor(void* self, void* context, void* client, void* owner, uintptr_t pass, void* area) {
    return hideCursor ? nullptr : realCursor(self, context, client, owner, pass, area);
}

// The launcher reads this file and leaves out its resource pack when the hook works
void StartCursor(Data& data) {
    for (const char* name : {"HudCursorRenderer::render", "HudCursorRenderer::renderOld"}) {
        const uint8_t* at = Find(name, data[name], [](const uint8_t* m) { return m; });
        if (at && Hook(at, reinterpret_cast<void*>(&OnCursor), realCursor)) { cursorReady = true; break; }
    }
    wchar_t root[MAX_PATH]{}; GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
    std::ofstream((std::wstring(root) + L"\\Vareon\\crosshair-hook.txt").c_str()) << (cursorReady ? 1 : 0);
}

void Unavailable(const std::string& why) { SetStatus(why); SetZoomStatus(why); }
}

void Start(HMODULE self) {
    std::string version = GameVersion();
    Log("Vareon SDK, Minecraft %s", version.empty() ? "unknown" : version.c_str());
    wchar_t path[MAX_PATH]{}; GetModuleFileNameW(self, path, MAX_PATH);
    std::wstring file = path;
    file = file.substr(0, file.find_last_of(L'\\')) + L"\\versions\\" + std::wstring(version.begin(), version.end()) + L".json";
    std::ifstream input(file.c_str());
    if (version.empty() || !input) { Unavailable("Unavailable: no data for Minecraft " + version); return; }
    std::stringstream content; content << input.rdbuf();
    auto data = ParseVersionData(content.str());
    if (data["version"] != version) { Unavailable("Unavailable: data file is for another version"); return; }

    if (MH_Initialize() != MH_OK) { Unavailable("Unavailable: could not start the hook manager"); return; }
    StartCommands(data);
    StartCamera(data);
    StartHand(data);
    StartSprint(data);
    StartCursor(data);
    uint32_t offset = 0; if (ParseNumber(data["Actor::stateVector"], offset)) stateVector = offset;
    if (ParseNumber(data["Actor::rotation"], offset)) rotation = offset;
}

bool CommandsAvailable() { return ready; }
std::string Status() { std::lock_guard<std::mutex> g(lock); return status; }
bool ZoomAvailable() { return zoomReady; }
bool HideHandAvailable() { return handReady; }
void SetHideHand(bool hide) { hideHand = hide; }
bool SprintAvailable() { return sprintReady; }
void SetSprint(bool sprint) { wantSprint = sprint; }
bool Facing(float& yaw) {
    if (!rotation || GetTickCount64() - posAt > 500) return false;
    yaw = yawNow; return yaw >= -360 && yaw <= 360;
}
bool Position(float& x, float& y, float& z) {
    if (GetTickCount64() - posAt > 500) return false;
    x = posX; y = posY; z = posZ; return true;
}
void SetHideCrosshair(bool hide) { hideCursor = hide; }
std::string ZoomStatus() { std::lock_guard<std::mutex> g(lock); return zoomStatus; }
void SetZoom(float factor, bool smooth) { zoomSmooth = smooth; zoomTarget = factor; }

void SendCommand(const std::string& command) {
    if (!ready) return;
    std::lock_guard<std::mutex> g(lock);
    if (pending.size() < 8) pending.emplace_back(command, GetTickCount64());
}
}
