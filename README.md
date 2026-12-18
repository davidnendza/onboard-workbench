# Onboard Workbench

Put an **Onboard Workbench** block on a ship and it carries its own workbench. Stand at the block, press **Return To
Workbench**, edit, and respawn: the ship comes back where it was, out at sea, instead of at the dock.

An SWML mod (Stormworks Mod Loader). The zip contains the mod and the block.

## Who installs it

Your PC only. **Single player.** Multiplayer is not supported: the host can't see when a client is in the editor.

## How to use it

1. Install [SWML](https://swml.kivts.net/install) and install the mod from the **Community** tab in the SWML window.
   Or download the zip from the GitHub releases, click **Add Mods...** in the SWML window and pick the zip.
2. Start Stormworks from Steam. In a new world, enable the **Onboard Workbench** data mod. For an existing world, see
   "Existing worlds" below.
3. In the vehicle editor, place the **Onboard Workbench** block (a small workbench) on a floor of your ship and spawn
   the ship.
4. A few seconds after spawning you see "vehicle N has its own workbench". The ship now has a workbench area that
   moves with it.
5. More than 300 m from the workbench it was spawned at, stand within 3 m of the block and look at the ship:
   **Return To Workbench** appears. Away from the block, and anywhere within 300 m of its home workbench, the ship
   belongs to its home workbench as usual (that prompt shows within 250 m of it).
6. Edit and spawn. The ship respawns where it was, and you land on top of it.

The workbench area is sized to the ship: its hull, room for it to roll and pitch, plus 2 m on every side to build on
(never smaller than the dock's 7.5 x 7.5 x 15 m). It grows after the respawn if you made the ship bigger.

**F8** turns every onboard workbench off (ships go back to their normal workbench) and on again. It does nothing
while you're in the editor.

## Settings

Change these on the mod's Settings tab in the SWML window. The value shown is the default.

- `[workbench] hotkey=f8`: the on/off key. A key name like f8, insert, or with modifiers: ctrl+f8. Symbol keys go by name
  (slash, minus, comma, period); a typed `/` isn't understood and the mod keeps f8.
- `[workbench] reach=3`: Return To Workbench only within this many metres of the block. 0 = anywhere on the ship. 0 to 100.
- `[workbench] margin=2`: free space (metres) around the ship on every side of its workbench area. 0.5 to 20.

## Good to know

- Returning to a workbench rebuilds the ship from its design, like at a dock: damage is repaired and tanks and
  batteries start as set in the editor.
- The ship respawns exactly where it was. Close to shore, part of it can end up in the ground.
- After a respawn you land just above the ship's highest point. With a tall mast, that is a drop onto the deck.
- Fast Spawn older than 1.9.1 can drop turrets and other parts on pivots at respawn; update it.
- Made for Stormworks v1.15.33 (game exe build 0x6b21ad68, the 2026-12-16 update; v1.15.32 needs version 0.7.7). The mod finds the game's code by name and code pattern,
  but the layout of the game's data it reads is checked per game version: after a game update it turns itself off and
  says so on the Mods tab until a new version is out, instead of risking your saves.
- 0.7.10: the mod no longer asks Windows for the game's module handle (GetModuleHandle) when it starts its address
  search; it uses the SWML SDK's game_base() instead, which SWML's publishing checks require. Nothing else changed.
- 0.7.9: the game code address it hooks is now found at run time instead of being fixed. The data-layout check above
  still applies, so after a game update the mod still stays off until a new version is out.

## Existing worlds

Stormworks only loads data mods a world was created with. To add the block to an existing world, add the mod to the
world's `scene.xml` (`<active_mods>` → `<mod_path value=".../Stormworks/data/mods/onboard_workbench"/>`), with the
game closed and a backup made.

## Building from source

- `src/`: the mod (C++, built against the [SWML](https://github.com/kiVts/swml) SDK 5.0.0 or later). The mod finds functions at run time (names, code patterns) instead of through SWML's
  address tables; its data-layout offsets are in `src/anchor.h` and `src/setup.cpp`.
- `game/`: the Onboard Workbench block (definition and model), installed by SWML as the mod's game data.
- `build.bat`: set `SWML_SDK_DIR` to the SDK folder and `VCVARS` to your `vcvars64.bat`; needs CMake and Ninja.
- `tools/package.py`: builds the release zip in `dist/` (`--install` also installs it locally).
- The other `tools/` scripts are the Python probes used to find the game structures the mod uses (read-only memory
  scans of a running game, disassembly helpers), plus `repair_tiles.py`, which repairs save tiles damaged by builds
  before 0.5.6.

## Licence

MIT (see `LICENSE`). The block's model (`game/meshes/onboard_workbench.mesh`) is a scaled copy of Stormworks' own
workbench model, which belongs to Geometa; the licence covers only the original work in this repository.

## Something wrong?

Its log is `onboard_workbench.log` in `%LOCALAPPDATA%\swml\logs\mods`, or use **Open logs** in the SWML window.
