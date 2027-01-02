// SPDX-License-Identifier: GPL-3.0-or-later
// Game access for features. Features use this and never touch signatures or offsets themselves.
#pragma once
#include <windows.h>
#include <string>
#include <cstdint>
#include <vector>

namespace vareon::sdk {
// Reads the data file for the running Minecraft version and installs what it can.
// Slow (scans the game), so call it from its own thread.
void Start(HMODULE self);

bool CommandsAvailable();
std::string Status(); // plain text for the menu
void SendCommand(const std::string& command); // thread safe; runs on the game's thread

// Camera. Works or fails separately from commands.
bool ZoomAvailable();
std::string ZoomStatus();
void SetZoom(float factor, bool smooth); // 1 is the game's own view

// Hand and held item
bool HideHandAvailable();
void SetHideHand(bool hide); // false leaves the game's own option

bool SprintAvailable();
void SetHideCrosshair(bool hide);
bool Facing(float& yaw); // degrees, 0 is south
struct Player {
    std::string name;
    char colour = 'f';        // Minecraft colour code from the name tag
    bool self = false, hasFace = false;
    uint32_t face[64]{};      // 8x8 RGBA
    std::vector<uint32_t> skin; // your own only: 64x64 RGBA
};
void WantPlayers(bool wanted); // the game is only read while this is true
std::vector<Player> Players(); // everyone in the world or server; thread safe
bool Position(float& x, float& y, float& z); // the player's feet; false when not known
void SetSprint(bool sprint); // false leaves the player's own input
}
