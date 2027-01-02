# Third-party notices

Vareon is released under the GNU GPL, version 3 or later. See `LICENSE`.

## Latite Client (GPL-3.0)
https://github.com/LatiteClient/Latite, commit e1ecbe7c49659bc2f794ba1b6bc4bcd9cfcc2e4d.
Copyright the Latite Client contributors.
Used in `native/versions/*.json` (signatures and offsets) and `native/sdk/sdk.cpp`
(finding the local player, the command request packet and the game's allocator).
Rewritten for Vareon in 2026.
Also used in `native/sdk/world.cpp` (world rendering, render material and entity component layouts).

## Downloaded by build.cmd, not stored in this repository
- Dear ImGui 1.92.1, MIT licence, Copyright Omar Cornut
- MinHook 1.3.4, BSD 2-clause licence, Copyright Tsuda Kageyu
- EnTT, commit fe8d7d78c4823e8a66a050bf86f5c6318cf76ce7, MIT licence, Copyright Michele Caini
- Microsoft GameInput 2.0.26100.5334, under Microsoft's own licence (in the downloaded package)

Each download contains its full licence text. Include those texts with any released build.

## Flarial
The crosshair hook (`OnCursor`, `StartCursor` in `native/sdk/sdk.cpp`) and `HudCursorRenderer` signatures come from Flarial, https://github.com/flarialmc/dll, licensed AGPL-3.0: https://www.gnu.org/licenses/agpl-3.0.txt. Those parts remain under AGPL-3.0.
