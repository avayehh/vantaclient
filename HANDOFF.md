# Vareon development notes

Target: Minecraft Bedrock 1.26.71.1. Continue the existing project; don't rebuild it.
Finish the launcher before other client features. No cheats or unfair advantages.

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

- Tab list (hold Tab): added, not yet built with MSVC or tested.
- Tab list: widening columns, skin faces, name tag colours (loaded players only), own row in black. Not yet tested. Later: mark other Vareon users (needs a server).
- User reported a crash on joining with the tab list build. Removed the actor list call (name colours are white); cause not yet confirmed.
- Crash fix confirmed by user. Added, untested: name colours via a getNameTag hook, own row first, player count, Memory, Nether Coords, Distance and Battery HUD. Later: pin other Vareon users (needs a server).
- Menu: categories moved to a sidebar, cards scroll; Music: artist and timestamp toggles; assets/capes/default-cape.png. None built with MSVC or tested.
- From the expansion brief, still open: armour, potion effects, low fire, no hurtcam, freelook, ping, performance options, distant terrain, static and cloth capes, accounts.
- Capes: no skin packs (user wants them visible to Vareon users only). Plan: write the cape image into skin data in memory; cape probe added. Other users need a server.
- Menu wheel scrolling, Cosmetics page, Nether option in Coordinates, Memory module removed; untested.

## Capes (branch `vareon-capes`, 0 parts run in game yet)
- `native/features/cape_sim.h` movement (Default copies Minecraft's swing, Physics is a 16-link chain)
- `native/features/capes.cpp` catalogue, equipped state, mesh; `cosmetics_page.cpp` the in-game tab
- `native/sdk/world.cpp` draws with the game's renderer (Latite signatures, EnTT for actor components)
- `assets/cosmetics/capes` textures and `catalogue.txt`; shared by launcher and DLL
- `%LOCALAPPDATA%\Vareon\cosmetics.txt` equipped cape and movement, written by both
- Checked: native movement/state tests, C# tests, mingw syntax check. Not checked: MSVC build, XAML, in game.
- Check in game: cape position (standing, sneaking), hidden in first person, walls hide it, world lighting
  (none yet, so it is full bright), flags for invisible/gliding/swimming.
- Missing: other players seeing capes (needs a server), real ownership (needs accounts), elytra and
  vanilla-cape detection (both will overlap the Vareon cape).

### 0.18.0
- Sneak, swim and crawl poses come from Mojang's bedrock-samples player animations. Swimming flag is 57.
- Cape files: PNG of 2:1 frames stacked downwards (64 to 512 wide) plus optional `<name>.anim` (ms per line).
  The launcher converts imported PNG, GIF and JPG to this (`Vareon.Core/CapeArt.cs`). World drawing is capped at 4x.
- The client writes `game-skin.raw` every few seconds when the skin changes; the Play page shows it.
- `features/game_icon.cpp` sets Minecraft's window/taskbar icon from `vareon.ico` (only when the DLL is loaded).
- Play page server slots are placeholders. Quick launch is not built.

### 0.19.0
- Crosshair: no resource pack. `sdk.cpp` moves the HUD's `cursor_renderer` control off screen
  (ScreenView::setupAndRender, from Latite). The old HudCursorRenderer hook is still tried. Not yet seen in game.
- The custom crosshair hides when the camera is away from the player's head.
- Tab list: tags are collected from start, colours remembered by name, all Bedrock colour codes handled.
- Play page: up to 10 saved servers (`servers.json`), joined with `minecraft://connect`.
  Icons: api.mcsrvstat.us, then the domain's favicon. Private addresses are never sent.
- NOT BUILT: pack switching in a world, and its loading screen (`assets/brand/vareon-animated.mp4`).
  The public method (Flarial's PackChanger) needs byte patches whose signatures are only published for older
  versions. At startup the DLL logs which of them match ("probe:" lines in vareon.log).
