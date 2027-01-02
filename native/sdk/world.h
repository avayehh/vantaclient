// SPDX-License-Identifier: GPL-3.0-or-later
// Drawing in the world with the game's own renderer, so walls and blocks hide what is drawn.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace vareon::sdk {
struct WorldPlayer { float feet[3]; float bodyYaw; float camera[3]; bool sneaking, prone; float pitch; };
struct WorldQuad { float p[4][3]; uint32_t rgba; }; // world coordinates, drawn in order, both sides

// Called on the render thread, only while your own body should be visible
using WorldDrawer = void (*)(const WorldPlayer&, std::vector<WorldQuad>&);
void SetWorldDrawer(WorldDrawer drawer);
bool CapesAvailable();
int ThirdPerson(); // 1 or 0 from where the camera is, -1 if that isn't known
std::string CapeStatus();

// Used by sdk.cpp, which finds the addresses
struct WorldAccess {
    const void *begin, *vertex, *render, *materials;
    uint32_t shaderColour, tessellator, origin, levelRendererPlayer, getLocalPlayer, minecraft, timer, stateVector;
};
void StartWorld(const WorldAccess& access);
void WorldUnavailable(const std::string& why);
// Returns nullptr when fine, otherwise why drawing was stopped
const char* DrawWorld(void* levelRenderer, void* screenContext, void* client);
}
