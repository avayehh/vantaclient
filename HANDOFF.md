# Vanta development notes

Target: Minecraft Bedrock 1.26.71.1. Continue the existing project; don't rebuild it.
Finish the launcher before other client features. No cheats or unfair advantages.

## Layout
- `src/Vanta.App` launcher and injector (WinUI 3), `src/Vanta.Core` its logic
- `native/Vanta.cpp` in-game menu, HUD and input
- `native/sdk` game access: signature scan, version data, hook, command sending
- `native/versions` one data file per Minecraft version
- `native/features` command hotkeys
- User data: `%LOCALAPPDATA%\Vanta` (`vanta.log` lists each signature result)

## 0.16.0
- Command hotkeys (Input > Command Hotkeys), stored in `hotkeys.txt`
- SDK foundation, used only by command sending so far
- Menu text boxes accept any character
- Launcher: custom data folder now used, accurate status text, reset covers new files
- Build output and downloaded packages removed from the repository

## Not yet verified
Nothing native has been built with MSVC or run in Minecraft. Signatures and offsets come from
Latite and have not been checked against the game. The launcher changes have not been built.

## Next
1. User test of 0.16.0
2. Zoom
3. Sprint and crosshair fixes through the SDK (replace the key taps and the resource pack)
4. Snap Look through the SDK, static cape, cloth cape investigation
Later: Microsoft account sign-in and a news feed in the launcher.

Known, not fixed: the client waits for the GPU every frame; only the mouse is hidden from the
game through GameInput, so keys might reach it while the menu is open.
