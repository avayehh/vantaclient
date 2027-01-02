// SPDX-License-Identifier: GPL-3.0-or-later
// The game layouts and the way commands are sent come from Latite Client (GPL-3.0),
// https://github.com/LatiteClient/Latite. Rewritten for Vareon in 2026. See THIRD_PARTY_NOTICES.md.
#include "sdk.h"
#include "world.h"
#include "../features/zoom_math.h"
#include "game_string.h"
#include "pattern.h"
#include "version_data.h"
#include <appmodel.h>
#include <atomic>
#include <vector>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <memory>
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
std::atomic<void*> gameInstance{nullptr}; // for the render thread
UpdateFn realUpdate;

std::atomic<uint32_t> stateVector{0}, rotation{0};
std::atomic<float> yawNow;
std::atomic<float> posX, posY, posZ;
std::atomic<ULONGLONG> posAt{0};

// The tab list. Offsets and layouts from Latite.
struct { uint32_t minecraft, session, players, selfName; } listAt{};
std::atomic<bool> playersWanted{false}, playersSeen{false}; // seen: the tab list has been opened
std::mutex namesLock;
std::vector<Player> players;
struct Raw { char name[64]; uint32_t face[64]; bool hasFace; void* entry; };

bool CopyString(const void* text, char* out, size_t room) { // the game's std::string
    size_t size = At<size_t>(const_cast<void*>(text), 16), capacity = At<size_t>(const_cast<void*>(text), 24);
    if (!size || size > capacity || capacity > 4096) return false;
    size_t n = size < room - 1 ? size : room - 1;
    memcpy(out, capacity > 15 ? *static_cast<const char* const*>(text) : static_cast<const char*>(text), n); out[n] = 0;
    return true;
}

// The 8x8 face with the hat layer over it, as RGBA
bool CopyFace(void* entry, uint32_t (&face)[64]) {
    __try {
        uint8_t* skin = At<uint8_t*>(entry, 0xA0);
        if (!skin) return false;
        uint8_t* image = skin + 0x80;
        uint32_t w = At<uint32_t>(image, 4), h = At<uint32_t>(image, 8);
        const uint32_t* pixels = At<const uint32_t*>(image, 32);
        if (!pixels || w < 64 || w > 512 || h < 32 || h > 512 || At<size_t>(image, 40) < size_t(w) * h * 4) return false;
        uint32_t k = w / 64;
        for (uint32_t y = 0; y < 8; ++y) for (uint32_t x = 0; x < 8; ++x) {
            uint32_t base = pixels[(8 + y) * k * w + (8 + x) * k], hat = pixels[(8 + y) * k * w + (40 + x) * k];
            face[y * 8 + x] = ((hat >> 24) > 127 ? hat : base) | 0xFF000000u;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void* FindLevel(void* client) {
    __try {
        void* minecraft = At<void*>(client, listAt.minecraft);
        void* session = minecraft ? At<void*>(minecraft, listAt.session) : nullptr;
        if (!session || At<uint8_t>(session, 0x28) != 1) return nullptr;
        uint8_t* control = At<uint8_t*>(session, 0x30);
        return control && *control == 1 ? At<void*>(session, 0x40) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

int CopyPlayers(void* level, Raw (&out)[100]) {
    __try {
        void* map = At<void*>(level, listAt.players);
        if (!map || At<size_t>(map, 16) > 1000) return 0;
        void* head = At<void*>(map, 8);
        int count = 0;
        for (void* node = At<void*>(head, 0); node != head && count < 100; node = At<void*>(node, 0)) {
            uint8_t* entry = static_cast<uint8_t*>(node) + 32; // after the node links and id
            if (!CopyString(entry + 0x18, out[count].name, 64)) continue;
            out[count].hasFace = CopyFace(entry, out[count].face);
            out[count].entry = entry;
            ++count;
        }
        return count;
    } __except (EXCEPTION_EXECUTE_HANDLER) { listAt.players = 0; return 0; }
}

bool CopySelf(void* player, char (&out)[64]) {
    __try { return listAt.selfName && CopyString(&At<char>(player, listAt.selfName), out, 64); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The last colour code before the player's name in a tag, or 'f' (white)
char TagColour(const std::string& tag, const std::string& name) {
    std::string plain; std::vector<char> colours; char colour = 'f';
    for (size_t i = 0; i < tag.size(); ++i) {
        if (i + 2 < tag.size() && tag.compare(i, 2, "\xC2\xA7") == 0) {
            char code = tag[i += 2];
            // 0-9, a-j, m, n, p-u are colours; k, l and o only change the style
            if (strchr("0123456789abcdefghijmnpqstu", code) && code) colour = code; else if (code == 'r') colour = 'f';
        } else { plain += tag[i]; colours.push_back(colour); }
    }
    // the whole name, so "Al" doesn't pick up the colour of "Alex"
    auto part = [&](size_t i) { return i < plain.size() && (isalnum((unsigned char)plain[i]) || plain[i] == '_'); };
    for (size_t at = plain.find(name); !name.empty() && at != std::string::npos; at = plain.find(name, at + 1))
        if ((at == 0 || !part(at - 1)) && !part(at + name.size())) return colours[at];
    return 0;
}

// Name tags are collected as the game reads them itself, so nothing is called into the game
std::mutex tagsLock;
std::map<void*, std::string> tags;
using NameTagFn = const void* (*)(void*);
NameTagFn realNameTag;

bool CopyTag(const void* tag, char (&out)[256]) {
    __try { return tag && CopyString(tag, out, 256); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
const void* OnNameTag(void* actor) {
    const void* tag = realNameTag(actor);
    char text[256];
    // Collected from the start, so colours are already known when the list is first opened
    if (CopyTag(tag, text) && text[0]) {
        std::lock_guard<std::mutex> guard(tagsLock);
        auto found = tags.find(actor);
        if (found == tags.end()) { if (tags.size() > 500) tags.clear(); tags[actor] = text; }
        else if (found->second != text) found->second = text;
    }
    return tag;
}

// Your whole skin, scaled to 64x64 (64x32 skins leave the lower half clear)
bool CopySkin(void* entry, uint32_t* out) {
    __try {
        uint8_t* skin = At<uint8_t*>(entry, 0xA0);
        if (!skin) return false;
        uint32_t w = At<uint32_t>(skin, 0x84), h = At<uint32_t>(skin, 0x88);
        const uint32_t* pixels = At<const uint32_t*>(skin, 0xA0);
        if (!pixels || (w != 64 && w != 128 && w != 256) || (h != w && h != w / 2) || At<size_t>(skin, 0xA8) < size_t(w) * h * 4) return false;
        uint32_t k = w / 64;
        for (uint32_t y = 0; y < h / k; ++y) for (uint32_t x = 0; x < 64; ++x) out[y * 64 + x] = pixels[y * k * w + x * k];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Read-only: finds 2:1 images in your own skin data, to locate the cape image
int FindImages(void* entry, uint32_t (&at)[8]) {
    int count = 0;
    __try {
        uint8_t* skin = At<uint8_t*>(entry, 0xA0);
        for (uint32_t off = 0x80; skin && off < 0x280 && count < 8; off += 8) {
            uint32_t w = At<uint32_t>(skin, off + 4), h = At<uint32_t>(skin, off + 8);
            if (w >= 16 && w <= 1024 && h >= 16 && h <= 1024 && At<size_t>(skin, off + 40) == size_t(w) * h * 4) at[count++] = off; // any picture
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return count;
}

void ReadPlayers(void* client, void* self) {
    static ULONGLONG last; static Raw raw[100]; static bool logged;
    if (!playersWanted || !listAt.players || GetTickCount64() - last < 200) return; // only while the list is open
    if (!logged) Log("Tab list: reading players");
    last = GetTickCount64();
    void* level = FindLevel(client);
    int count = level ? CopyPlayers(level, raw) : 0;
    if (!logged) { logged = true; Log("Tab list: first read finished"); }
    char me[64]{}; bool known = CopySelf(self, me);
    std::vector<Player> next(count);
    for (int i = 0; i < count; ++i) {
        Player& p = next[i]; p.name = raw[i].name; p.self = known && p.name == me; p.hasFace = raw[i].hasFace;
        memcpy(p.face, raw[i].face, sizeof(p.face));
        if (p.self) { p.skin.assign(4096, 0); if (!CopySkin(raw[i].entry, p.skin.data())) p.skin.clear(); }
        static bool probed;
        if (p.self && !probed) {
            probed = true; uint32_t at[8]; int found = FindImages(raw[i].entry, at);
            for (int j = 0; j < found; ++j) Log("Cape probe: image at +0x%X", at[j]);
            Log("Cape probe: %d found", found);
        }
        // Remembered by name, so it stays after that player is out of sight
        static std::map<std::string, char> known;
        std::lock_guard<std::mutex> guard(tagsLock);
        for (const auto& tag : tags) if (char found = TagColour(tag.second, p.name)) {
            if (known.size() > 2000) known.clear();
            known[p.name] = found;
            if (found != 'f') break; // a coloured tag wins over a plain one
        }
        if (auto seen = known.find(p.name); seen != known.end()) p.colour = seen->second;
    }
    std::lock_guard<std::mutex> guard(namesLock);
    players = std::move(next);
}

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
        ReadPlayers(client, player);
        const float* p = At<float*>(player, stateVector);
        if (!p || !(p[0] > -4e7f && p[0] < 4e7f && p[1] > -1e5f && p[1] < 1e5f && p[2] > -4e7f && p[2] < 4e7f)) return;
        posX = p[0]; posY = p[1] - 1.62f; posZ = p[2]; posAt = GetTickCount64(); // stored at eye height
        if (const float* r = rotation ? At<float*>(player, rotation) : nullptr) yawNow = r[1]; // pitch, yaw
    } __except (EXCEPTION_EXECUTE_HANDLER) { stateVector = 0; }
}

void* OnUpdate(void* game, void* b, void* c, void* d) {
    void* result = realUpdate(game, b, c, d);
    gameInstance = game;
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

void* PrimaryClient() {
    void* game = gameInstance;
    if (!game) return nullptr;
    __try {
        auto& clients = At<std::map<uint8_t, ClientEntry>>(game, layout.clients);
        if (clients.size() > 4) return nullptr;
        for (auto& entry : clients) if (entry.first == 0) return entry.second.instance.get();
        return nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

void* OnRenderLevel(void* levelRenderer, void* b, void* c, void* d) {
    void* result = realRenderLevel(levelRenderer, b, c, d);
    if (CapesAvailable()) if (const char* problem = DrawWorld(levelRenderer, b, PrimaryClient())) Log("Capes stopped: %s", problem);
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
std::atomic<bool> hideCursor{false};
using CursorFn = void* (*)(void*, void*, void*, void*, uintptr_t, void*);
CursorFn realCursor;
void* OnCursor(void* self, void* context, void* client, void* owner, uintptr_t pass, void* area) {
    return hideCursor ? nullptr : realCursor(self, context, client, owner, pass, area);
}

// The HUD is a tree of controls. The crosshair is one of them, so it can simply be moved off the screen.
// ScreenView::setupAndRender and the control layout are from Latite.
struct Control {
    char head[0x10]; float position[2]; uint64_t flags; std::string name; float relative[2], bounds[2];
    char middle[0x98 - 0x50]; std::vector<std::shared_ptr<Control>> children;
};
static_assert(offsetof(Control, children) == 0x98);
using ScreenFn = void* (*)(void*, void*, void*, void*);
ScreenFn realScreen;
std::atomic<bool> screenBroken{false};

Control* FindControl(Control* from, const char* name, int depth) {
    if (!from || depth > 12) return nullptr;
    if (from->name == name) return from;
    if (from->children.size() > 500) return nullptr;
    for (const auto& child : from->children)
        if (Control* found = FindControl(child.get(), name, depth + 1)) return found;
    return nullptr;
}
bool MoveCrosshair(void* view) {
    static float position[2], relative[2];
    __try {
        uint8_t* tree = At<uint8_t*>(view, 0x50);
        Control* root = tree ? At<Control*>(tree, 8) : nullptr;
        if (!root || !(root->name == "hud_screen")) return false;
        Control* crosshair = FindControl(root, "cursor_renderer", 0);
        if (!crosshair) return false;
        const bool moved = crosshair->relative[0] < -9000;
        if (hideCursor) {
            if (!moved) for (int i = 0; i < 2; ++i) { position[i] = crosshair->position[i]; relative[i] = crosshair->relative[i]; }
            for (int i = 0; i < 2; ++i) crosshair->position[i] = crosshair->relative[i] = -10000;
        } else if (moved) {
            for (int i = 0; i < 2; ++i) { crosshair->position[i] = position[i]; crosshair->relative[i] = relative[i]; }
            crosshair->flags |= 1; // ask the game to lay it out again
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { screenBroken = true; return false; }
}
void* OnScreen(void* view, void* context, void* c, void* d) {
    static std::atomic<bool> seen{false};
    if (!screenBroken && MoveCrosshair(view) && !seen.exchange(true)) Log("Crosshair: found in the HUD");
    return realScreen(view, context, c, d);
}

// Two ways to hide the game's crosshair; either is enough
void StartCursor(Data& data) {
    const uint8_t* screen = Find("ScreenView::setupAndRender", data["ScreenView::setupAndRender"], [](const uint8_t* m) { return Relative(m, 1); });
    if (screen && Hook(screen, reinterpret_cast<void*>(&OnScreen), realScreen)) Log("Crosshair: watching the HUD");
    for (const char* name : {"HudCursorRenderer::render", "HudCursorRenderer::renderOld"}) {
        const uint8_t* at = Find(name, data[name], [](const uint8_t* m) { return m; });
        if (at && Hook(at, reinterpret_cast<void*>(&OnCursor), realCursor)) break;
    }
}

// Pack switching while in a world isn't built. This only records which of the published signatures
// (Flarial's, for older versions) still match, so vareon.log shows what is missing.
void ProbePacks(Data& data) {
    for (const auto& entry : data)
        if (entry.first.rfind("probe:", 0) == 0) Find(entry.first.c_str(), entry.second, [](const uint8_t* m) { return m; });
}

// Capes need the two hooks above (the game object and the render call) and four renderer functions
void StartCapes(Data& data) {
    auto fail = [](const char* why) { WorldUnavailable(why); Log("Capes: %s", why); };
    if (!realRenderLevel || !realUpdate) { fail("Unavailable on this version (see vareon.log)"); return; }
    WorldAccess access{};
    access.levelRendererPlayer = camera.player; access.getLocalPlayer = layout.getLocalPlayer;
    if (!Numbers(data, {{"ScreenContext::shaderColor", &access.shaderColour}, {"ScreenContext::tessellator", &access.tessellator},
        {"LevelRendererPlayer::origin", &access.origin}, {"ClientInstance::minecraft", &access.minecraft},
        {"Minecraft::timer", &access.timer}, {"Actor::stateVector", &access.stateVector}})) { fail("Unavailable: bad version data"); return; }
    auto here = [](const uint8_t* m) { return m; };
    access.begin = Find("Tessellator::begin", data["Tessellator::begin"], here);
    access.vertex = Find("Tessellator::vertex", data["Tessellator::vertex"], here);
    access.render = Find("MeshHelpers::renderMeshImmediately", data["MeshHelpers::renderMeshImmediately"], here);
    access.materials = Find("RenderMaterialGroup::common", data["RenderMaterialGroup::common"], [](const uint8_t* m) { return Relative(m, 3); });
    if (!access.begin || !access.vertex || !access.render || !access.materials) { fail("Unavailable on this version (see vareon.log)"); return; }
    StartWorld(access);
    Log("Capes: ready");
}

void Unavailable(const std::string& why) { SetStatus(why); SetZoomStatus(why); WorldUnavailable(why); }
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
    StartCapes(data);
    StartHand(data);
    StartSprint(data);
    StartCursor(data);
    uint32_t offset = 0; if (ParseNumber(data["Actor::stateVector"], offset)) stateVector = offset;
    if (ParseNumber(data["Actor::rotation"], offset)) rotation = offset;
    if (!ParseNumber(data["ClientInstance::minecraft"], listAt.minecraft) || !ParseNumber(data["Minecraft::gameSession"], listAt.session) ||
        !ParseNumber(data["Level::playerList"], listAt.players)) listAt.players = 0;
    const uint8_t* tagAt = Find("Actor::getNameTag", data["Actor::getNameTag"], [](const uint8_t* m) { return m; });
    if (tagAt && Hook(tagAt, reinterpret_cast<void*>(&OnNameTag), realNameTag)) Log("Name colours: ready");
    if (!ParseNumber(data["Player::name"], listAt.selfName)) listAt.selfName = 0;
    ProbePacks(data);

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
void WantPlayers(bool wanted) { playersWanted = wanted; if (wanted) playersSeen = true; }
std::vector<Player> Players() {
    std::lock_guard<std::mutex> guard(namesLock);
    return GetTickCount64() - posAt < 500 ? players : std::vector<Player>{};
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
