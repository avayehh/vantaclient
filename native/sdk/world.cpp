// SPDX-License-Identifier: GPL-3.0-or-later
// The renderer calls, actor components and layouts come from Latite Client (GPL-3.0),
// https://github.com/LatiteClient/Latite. Rewritten for Vareon in 2026. See THIRD_PARTY_NOTICES.md.
#include "world.h"
#define NOMINMAX // windows.h would otherwise break EnTT
#include <windows.h>
#include <atomic>
#include <bitset>
#include <cmath>
#include <memory>
#include <mutex>
#include <string_view>
#include <variant>
#include <entt/entt.hpp>

// The game's entity ids and component storage, as EnTT needs them described
struct EntityId {
    uint32_t rawId;
    constexpr bool operator==(const EntityId&) const = default;
    constexpr operator uint32_t() const { return rawId; }
};
struct EntityIdTraits {
    using value_type = EntityId;
    using entity_type = uint32_t;
    using version_type = uint16_t;
    static constexpr entity_type entity_mask = 0x3FFFF, version_mask = 0x3FFF;
};
struct GameComponent {};
template <> struct entt::entt_traits<EntityId> : entt::basic_entt_traits<EntityIdTraits> { static constexpr std::size_t page_size = 2048; };
template <std::derived_from<GameComponent> Type> struct entt::component_traits<Type, EntityId> {
    using element_type = Type;
    using entity_type = EntityId;
    static constexpr bool in_place_delete = true;
    static constexpr std::size_t page_size = 128;
};
template <typename Type> struct entt::storage_type<Type, EntityId> { using type = basic_storage<Type, EntityId>; };
template <std::derived_from<GameComponent> Type> struct entt::type_hash<Type> {
    static consteval id_type value() noexcept { constexpr auto hash = Type::type_hash; return hash; }
    consteval operator id_type() const noexcept { return value(); }
};

namespace vareon::sdk {
namespace {
struct BodyRotation : GameComponent { static constexpr uint32_t type_hash = 0xD7F64BBA; float now, old; };
struct DataFlags : GameComponent { static constexpr uint32_t type_hash = 0xC67426F3; std::bitset<131> flags; };
struct LookRotation : GameComponent { static constexpr uint32_t type_hash = 0x75DF36B7; float pitch, yaw, oldPitch, oldYaw; };
// Numbers as in LeviLamina's ActorFlags and gophertunnel's entity metadata
enum Flag { Sneaking = 1, Invisible = 5, Gliding = 32, Swimming = 57, Crawling = 114 };

struct HashedString { // as the game lays it out
    int64_t hash; std::variant<std::string, std::string_view> text; const void* last = nullptr;
    explicit HashedString(const char* name) : text(std::string(name)) {
        uint64_t h = 0xcbf29ce484222325ull;
        for (const char* c = name; *c; ++c) { h *= 0x100000001b3ull; h ^= (uint64_t)*c; }
        hash = (int64_t)h;
    }
};

WorldAccess at{};
std::atomic<bool> ready{false};
std::atomic<WorldDrawer> drawer{nullptr};
std::atomic<bool> behind{false}; std::atomic<ULONGLONG> behindAt{0}; // is the camera away from your head?
std::mutex lock; std::string status = "Starting...";
std::vector<WorldQuad> quads;
void* material; // a MaterialPtr owned by the game

template <class T> T& At(void* object, size_t offset) { return *reinterpret_cast<T*>(static_cast<char*>(object) + offset); }

struct Seen { WorldPlayer player; bool visible; };

bool ReadComponents(void* actor, float alpha, float& yaw, WorldPlayer& player, bool& hidden) {
    // EntityContext: registry wrapper, then the EnTT registry, then the entity
    const auto* registry = At<const entt::basic_registry<EntityId>*>(actor, 0x10);
    EntityId entity = At<EntityId>(actor, 0x18);
    if (!registry) return false;
    const BodyRotation* body = registry->try_get<BodyRotation>(entity);
    const DataFlags* data = registry->try_get<DataFlags>(entity);
    if (!body || !data) return false;
    float turn = std::fmod(body->now - body->old, 360.0f);
    if (turn > 180) turn -= 360; if (turn < -180) turn += 360;
    yaw = body->old + turn * alpha;
    player.sneaking = data->flags[Sneaking];
    player.prone = data->flags[Swimming] || data->flags[Crawling];
    const LookRotation* look = registry->try_get<LookRotation>(entity);
    // crawling stays level; only a swimmer tips with where they look
    player.pitch = look && data->flags[Swimming] ? look->oldPitch + (look->pitch - look->oldPitch) * alpha : 0;
    if (!(player.pitch >= -91 && player.pitch <= 91)) player.pitch = 0;
    hidden = data->flags[Invisible] || data->flags[Gliding];
    return yaw > -100000 && yaw < 100000;
}

// Returns an error, or nullptr. Nothing here needs unwinding, so it can be guarded.
const char* Read(void* levelRenderer, void* client, Seen& out) {
    out.visible = false;
    void* renderer = At<void*>(levelRenderer, at.levelRendererPlayer);
    using GetPlayer = void* (*)(void*);
    void* actor = (*reinterpret_cast<GetPlayer**>(client))[at.getLocalPlayer](client);
    if (!renderer || !actor) return nullptr;
    void* minecraft = At<void*>(client, at.minecraft);
    void* timer = minecraft ? At<void*>(minecraft, at.timer) : nullptr;
    const float* vectors = At<float*>(actor, at.stateVector); // position, previous position, velocity
    if (!timer || !vectors) return nullptr;
    float alpha = At<float>(timer, 8);
    if (!(alpha >= 0 && alpha <= 1.5f)) return "unexpected timer values";
    alpha = alpha > 1 ? 1 : alpha;
    const float* eye = &At<float>(renderer, at.origin);
    float ex = eye[0] - (vectors[3] + (vectors[0] - vectors[3]) * alpha), ey = eye[1] - (vectors[4] + (vectors[1] - vectors[4]) * alpha),
        ez = eye[2] - (vectors[5] + (vectors[2] - vectors[5]) * alpha); // from your eyes to the camera
    bool firstPerson = ex * ex + ez * ez < 0.5f && ey > -1.6f && ey < 1.0f;
    behind = !firstPerson; behindAt = GetTickCount64();
    bool hidden;
    if (!ReadComponents(actor, alpha, out.player.bodyYaw, out.player, hidden)) return nullptr;
    const float* camera = &At<float>(renderer, at.origin);
    for (int i = 0; i < 3; ++i) {
        float now = vectors[i], old = vectors[3 + i];
        if (!(now > -4e7f && now < 4e7f && camera[i] > -4e7f && camera[i] < 4e7f)) return "unexpected position values";
        out.player.feet[i] = old + (now - old) * alpha;
        out.player.camera[i] = camera[i];
    }
    out.player.feet[1] -= 1.62f; // stored at eye height
    out.visible = !hidden && !firstPerson;
    return nullptr;
}

const char* Prepare() {
    if (material) return nullptr;
    // mce::RenderMaterialGroup::common, second virtual function, looks a material up by name
    static auto* holder = new std::shared_ptr<void>(); // never released: it belongs to the game
    static const HashedString name("selection_box");
    using Lookup = void (*)(const void*, std::shared_ptr<void>&, const HashedString&);
    (*reinterpret_cast<Lookup* const*>(at.materials))[1](at.materials, *holder, name);
    if (!*holder || !*static_cast<void**>(holder->get())) return "material not found";
    material = holder->get();
    return nullptr;
}

const char* Submit(void* screen, const float* camera, const WorldQuad* list, int count) {
    void* tess = At<void*>(screen, at.tessellator);
    float* tint = At<float*>(screen, at.shaderColour);
    if (!tess || !tint) return "unexpected screen context";
    tint[0] = tint[1] = tint[2] = tint[3] = 1;
    reinterpret_cast<void (*)(void*, int, int, int, bool)>(at.begin)(tess, 0, 1 /* quads */, count * 8, false);
    if (At<bool>(tess, 0x254)) return nullptr; // colours are switched off
    auto vertex = reinterpret_cast<void (*)(void*, float, float, float)>(at.vertex);
    for (int q = 0; q < count; ++q) {
        At<uint32_t>(tess, 0x1B0) = list[q].rgba; At<bool>(tess, 0x1B4) = true; // std::optional next colour
        if (!At<bool>(tess, 0)) At<bool>(tess, 0x158 + 1) = true;
        for (int n = 0; n < 8; ++n) { // the front, then the same corners reversed for the back
            const float* p = list[q].p[n < 4 ? n : 7 - n];
            vertex(tess, p[0] - camera[0], p[1] - camera[1], p[2] - camera[2]);
        }
    }
    char unused[0x58]{};
    reinterpret_cast<void (*)(void*, void*, void*, char*)>(at.render)(screen, tess, material, unused);
    return nullptr;
}

const char* Draw(void* levelRenderer, void* screen, void* client) {
    WorldDrawer draw = drawer;
    if (!draw) return nullptr;
    Seen seen;
    if (const char* problem = Read(levelRenderer, client, seen)) return problem;
    if (!seen.visible) return nullptr;
    quads.clear();
    draw(seen.player, quads);
    if (quads.empty()) return nullptr;
    if (const char* problem = Prepare()) return problem;
    return Submit(screen, seen.player.camera, quads.data(), (int)quads.size());
}

// A wrong offset would otherwise close the game. MSVC allows __try only in a function with nothing
// to clean up, so no strings or other objects may be created in here.
const char* DrawGuarded(void* levelRenderer, void* screen, void* client) {
    __try { return Draw(levelRenderer, screen, client); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return "the game rejected it (outdated offsets?)"; }
}

void SetStatus(const std::string& text) { std::lock_guard<std::mutex> g(lock); status = text; }
}

void SetWorldDrawer(WorldDrawer d) { drawer = d; }
int ThirdPerson() { return GetTickCount64() - behindAt > 500 ? -1 : behind ? 1 : 0; }
bool CapesAvailable() { return ready; }
std::string CapeStatus() { std::lock_guard<std::mutex> g(lock); return status; }
void StartWorld(const WorldAccess& access) { at = access; ready = true; SetStatus("Ready"); }
void WorldUnavailable(const std::string& why) { SetStatus(why); }

const char* DrawWorld(void* levelRenderer, void* screenContext, void* client) {
    if (!ready || !screenContext || !client) return nullptr;
    const char* problem = DrawGuarded(levelRenderer, screenContext, client);
    if (problem) { ready = false; SetStatus(std::string("Stopped: ") + problem); }
    return problem;
}
}
