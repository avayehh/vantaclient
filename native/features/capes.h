// SPDX-License-Identifier: GPL-3.0-or-later
// Vareon capes: the catalogue, what is equipped, and the cape drawn on your player.
// Only this client draws them. Nothing is added to your skin or to any resource pack.
#pragma once
#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "cosmetics_state.h"

namespace vareon::capes {
// The usual Minecraft cape layout at 1x to 8x (64 to 512 wide), RGBA, animation frames stacked downwards
struct Texture {
    int width = 64;
    std::vector<uint32_t> pixels;
    std::vector<int> delays; // one per frame
    int Scale() const { return width / 64; }
    // x and y are in the enlarged layout: 0 to width - 1 and 0 to width / 2 - 1
    uint32_t At(int frame, int x, int y) const { return pixels[(size_t)(frame * (width / 2) + y) * width + x]; }
};
int Frame(const Texture& texture); // the animation frame to show now

void Start(HMODULE self);
void Poll(); // once a frame; picks up changes made in the launcher
std::vector<cosmetics::Item> Items();
std::shared_ptr<const Texture> Image(const std::string& id); // null for none or unreadable
cosmetics::State Current();
bool Equip(const std::string& id); // empty unequips; false if you don't own it
void SetPhysics(bool on);
void ShareSkin(const std::vector<uint32_t>& skin); // 64x64 RGBA, so the launcher can show it
}
