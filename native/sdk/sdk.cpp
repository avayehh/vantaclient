// SPDX-License-Identifier: GPL-3.0-or-later
// The game layouts and the way commands are sent come from Latite Client (GPL-3.0),
// https://github.com/LatiteClient/Latite. Rewritten for Vanta in 2026. See THIRD_PARTY_NOTICES.md.
#include "sdk.h"
#include "game_string.h"
#include "pattern.h"
#include "version_data.h"
#include <appmodel.h>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include "MinHook.h"

namespace vanta::sdk {
namespace {
std::mutex lock;
std::string status = "Starting...";
std::deque<std::pair<std::string, ULONGLONG>> pending;
std::atomic<bool> ready{false};

struct Layout { uint32_t clients, getLocalPlayer, packetSender, sendToServer, command, originType, internalSource; } layout;
const uint8_t* updateAt; const uint8_t* createPacketAt; const uint8_t* allocatorAt;

void Log(const char* format, ...) {
    static FILE* file = [] {
        wchar_t root[MAX_PATH]{}; GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
        std::wstring dir = std::wstring(root) + L"\\Vanta"; CreateDirectoryW(dir.c_str(), nullptr);
        FILE* f = nullptr; _wfopen_s(&f, (dir + L"\\vanta.log").c_str(), L"w"); return f;
    }();
    if (!file) return;
    va_list args; va_start(args, format); vfprintf(file, format, args); va_end(args);
    fputc('\n', file); fflush(file);
}

void SetStatus(const std::string& text) { { std::lock_guard<std::mutex> g(lock); status = text; } Log("%s", text.c_str()); }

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

void* OnUpdate(void* game, void* b, void* c, void* d) {
    void* result = realUpdate(game, b, c, d);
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
}

void Start(HMODULE self) {
    std::string version = GameVersion();
    Log("Vanta SDK, Minecraft %s", version.empty() ? "unknown" : version.c_str());
    wchar_t path[MAX_PATH]{}; GetModuleFileNameW(self, path, MAX_PATH);
    std::wstring file = path;
    file = file.substr(0, file.find_last_of(L'\\')) + L"\\versions\\" + std::wstring(version.begin(), version.end()) + L".json";
    std::ifstream input(file.c_str());
    if (version.empty() || !input) { SetStatus("Unavailable: no data for Minecraft " + version); return; }
    std::stringstream content; content << input.rdbuf();
    auto data = ParseVersionData(content.str());
    if (data["version"] != version) { SetStatus("Unavailable: data file is for another version"); return; }

    const std::pair<const char*, uint32_t*> numbers[] = {
        {"MinecraftGame::clientInstances", &layout.clients}, {"ClientInstance::getLocalPlayer", &layout.getLocalPlayer},
        {"Player::packetSender", &layout.packetSender}, {"PacketSender::sendToServer", &layout.sendToServer},
        {"CommandRequestPacket::command", &layout.command}, {"CommandRequestPacket::originType", &layout.originType},
        {"CommandRequestPacket::internalSource", &layout.internalSource}};
    for (auto& [name, target] : numbers)
        if (!ParseNumber(data[name], *target)) { SetStatus(std::string("Unavailable: bad offset ") + name); return; }

    // a call instruction, a function start, and a function that loads the allocator at +8
    updateAt = Find("MinecraftGame::_update", data["MinecraftGame::_update"], [](const uint8_t* m) { return Relative(m, 1); });
    createPacketAt = Find("MinecraftPackets::createPacket", data["MinecraftPackets::createPacket"], [](const uint8_t* m) { return m; });
    allocatorAt = Find("operatorNew", data["operatorNew"], [](const uint8_t* m) { return Relative(m, 11); });
    if (!updateAt || !createPacketAt || !allocatorAt) { SetStatus("Unavailable on this version (see vanta.log)"); return; }

    auto target = const_cast<uint8_t*>(updateAt);
    if (MH_Initialize() != MH_OK ||
        MH_CreateHook(target, reinterpret_cast<void*>(&OnUpdate), reinterpret_cast<void**>(&realUpdate)) != MH_OK ||
        MH_EnableHook(target) != MH_OK) { SetStatus("Unavailable: could not hook the game"); return; }
    ready = true;
    SetStatus("Ready");
}

bool CommandsAvailable() { return ready; }
std::string Status() { std::lock_guard<std::mutex> g(lock); return status; }

void SendCommand(const std::string& command) {
    if (!ready) return;
    std::lock_guard<std::mutex> g(lock);
    if (pending.size() < 8) pending.emplace_back(command, GetTickCount64());
}
}
