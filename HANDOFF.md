# Vareon development notes

Target: Minecraft Bedrock 1.26.71.1. Continue the existing project; don't rebuild it.
Finish the launcher before other client features. No cheats or unfair advareonges.

## Layout
- `src/Vareon.App` launcher and injector (WinUI 3), `src/Vareon.Core` its logic
- `native/Vareon.cpp` in-game menu, HUD and input
- `native/sdk` game access: signature scan, version data, hook, command sending
- `native/versions` one data file per Minecraft version
- `native/features` command hotkeys, zoom
- User data: `%LOCALAPPDATA%\Vareon` (`vareon.log` lists each signature result)

## 0.17.0
- Zoom (Visual > Zoom), stored in `zoom.txt`; its hook loads separately from commands
- Menu is taller to fit the new module
- Sprint sets the input directly (key taps remain as fallback); not yet tested in game
- Zoom can hide the hand (Options::getHideHand from Latite); not yet built
- Every module with settings has Reset to defaults (keeps on/off and HUD position); not yet built

## 0.16.0
- Command hotkeys (Input > Command Hotkeys), stored in `hotkeys.txt`
- SDK foundation, used only by command sending so far
- Menu text boxes accept any character
- Launcher: custom data folder now used, accurate status text, reset covers new files
- Build output and downloaded packages removed from the repository

## Verification
0.16.0: the user reported that it worked. 0.17.0 has not been built with MSVC or run in game.
Signatures and offsets come from Latite.

## Next
1. User test of 0.17.0
2. Sprint and crosshair fixes through the SDK (replace the key taps and the resource pack)
3. Snap Look through the SDK, static cape, cloth cape investigation
Later: Microsoft account sign-in and a news feed in the launcher.

Known, not fixed: the client waits for the GPU every frame; only the mouse is hidden from the
game through GameInput, so keys might reach it while the menu is open.
