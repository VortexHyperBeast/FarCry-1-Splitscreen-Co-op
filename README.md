<div align="center">

<img src="docs/images/poster.jpg" alt="Far Cry Splitscreen Co-op Mod: four players on a jungle island" width="100%">

<img src="docs/images/header-night.jpg" alt="Four players at night overlooking a lit enemy facility" width="100%">

**Up to four players. One PC. The whole Far Cry campaign, together.**

An unofficial local co-op modification for the original **Far Cry (2004)**, version 1.4.

[![Latest release](https://img.shields.io/github/v/release/VortexHyperBeast/FarCry-1-Splitscreen-Co-op?display_name=release&label=latest%20release)](https://github.com/VortexHyperBeast/FarCry-1-Splitscreen-Co-op/releases/latest)
![Platform](https://img.shields.io/badge/platform-Windows-blue)
![Game](https://img.shields.io/badge/Far%20Cry-1.4%20(Steam)-orange)
![Players](https://img.shields.io/badge/players-2%20to%204%20local-purple)
![Status](https://img.shields.io/badge/status-Stable-brightgreen)

[**Download v1.78**](https://github.com/VortexHyperBeast/FarCry-1-Splitscreen-Co-op/releases/latest) · [**All releases**](https://github.com/VortexHyperBeast/FarCry-1-Splitscreen-Co-op/releases) · [**Changelog**](docs/coop/CHANGELOG.md) · [**Report a bug**](https://github.com/VortexHyperBeast/FarCry-1-Splitscreen-Co-op/issues) · [**Support on Ko-fi**](https://ko-fi.com/vortexhyperbeast)

</div>

---

## The idea

Ever wondered what Far Cry would be like with your friends beside you? This mod adds **two-, three- and four-player local split-screen co-op** to the original Far Cry campaign.

Everyone plays in the same game world, and each player gets their own view of it:

- **Split-screen for 2, 3 or 4 players**, each with their own camera, HUD, health, stamina, weapons, aiming, scopes, binoculars (enemies you spot are tagged in red on every player's radar) and heat goggles.
- **One controller per player**, with keyboard and mouse for player 1.
- **Every player is visible in the world**, with their own character skin.
- **Join and leave at any time**: a free controller presses START to join, and players 2 to 4 hold BACK for 3 seconds to leave. The screen splits again by itself.
- **The whole campaign**, from Training to Volcano, with co-op saves kept apart from your single-player saves.

It is a real co-op mode built into the game, not several game windows side by side. It is local co-op on one PC; there is no online co-op.

## New in v1.78

- **Join and leave during the game**, and **choose your part of the screen** on the players page.
- **Everyone keeps their own weapons, ammo and armor** from one level to the next.
- **Any player can move the story on:** triggers, mission items, explosives and level endings.
- **Story videos play again**, the ending works, and holding A on any controller skips a video, cutscene or the credits.
- **The team stays together:** when the story moves player 1 the others come along, and a player who falls out of the level comes back to a teammate.
- **Menus and the co-op screen work with a controller**, and every player can set their own buttons.
- **Safer reviving**, shared ammo and binoculars, optional shared health packs, and level results for every player.

## Split-screen showcase

<div align="center">

<img src="docs/images/pier-4p.jpg" alt="Four-player split-screen at the start of the Pier level, each view showing teammates" width="100%">

<em>Four players, four views, one island.</em>

</div>

<div align="center">

<img src="docs/images/boat-4p.jpg" alt="Four players riding a boat toward the island, one view each" width="100%">

<em>Everyone gets their own seat and their own view.</em>

</div>

<div align="center">

<table>
<tr>
<td width="50%"><img src="docs/images/gliders-4p.jpg" alt="All four players flying paragliders in Rebellion" width="100%"></td>
<td width="50%"><img src="docs/images/boat-outside.jpg" alt="Outside view of the boat with all four players aboard" width="100%"></td>
</tr>
<tr>
<td align="center"><em>A paraglider for every player.</em></td>
<td align="center"><em>The whole team in one boat.</em></td>
</tr>
</table>

</div>

### Screen layouts

| Players | Layout |
| --- | --- |
| 2 | Top and bottom, or side by side |
| 3 | Player 1 on the top half; players 2 and 3 share the bottom half |
| 4 | Four quarters |

## Project status

<table>
<tr><td><strong>Official release</strong></td><td><a href="https://github.com/VortexHyperBeast/FarCry-1-Splitscreen-Co-op/releases/latest">v1.78</a></td></tr>
<tr><td><strong>Players supported</strong></td><td>2, 3 or 4 local players</td></tr>
<tr><td><strong>Game version</strong></td><td>Far Cry 1.4 (Steam, 1.4.0.1405)</td></tr>
<tr><td><strong>Platform</strong></td><td>Windows</td></tr>
</table>

The campaign has been played through by an automatic test with god mode on and teleports between objectives, on test builds shortly before v1.78. It has not had a full normal playthrough by people, and no real controller was used on this version (see [Known issues](#known-issues)).

---

## Co-op features

### Splitscreen Co-op menu

- A **SPLITSCREEN CO-OP** button sits right below **SINGLEPLAYER** in the main menu, and in the pause menu. You can also press **F2**, or hold **BACK** and press **START** on any controller.
- **Players page:** shows the monitor split for 2, 3 or 4 players, with an icon for every controller. Drag an icon to the part you want with the mouse, or press A on your own controller, move the icon and press A again. Two players swap if the place is taken.
- **Works completely with a controller:** D-pad and A for every option, new game and load.
- **A character skin per player**, picked with left and right on that player's controller.
- **Player settings:** look speed, invert look and rumble, saved per player.
- **Controls page for every player:** under **PLAYERS CONTROLS** (top right on the co-op screen, or LB), each player can put 14 actions on the buttons they like and choose an Xbox, PlayStation or Switch controller picture.
- **Co-op game page:** difficulty, AI auto-balance, enemy health, friendly fire, level select, new co-op game and co-op saves.
- The player setup and pad assignment are remembered for the next session.

Single player stays the game's own: **SINGLEPLAYER** is plain single player with its own saves, and co-op games are started and loaded only from the co-op screen.

### Downed and revive

<div align="center">

<img src="docs/images/revive.jpg" alt="A downed player with the red bleed-out ring while a teammate gets the revive prompt" width="100%">

<em>Down, not out: a teammate holds USE to bring you back.</em>

</div>

- While a teammate is still up, a lethal hit **downs** a player instead of killing them.
- A downed player falls limp, can only look around, takes no more damage and can't shoot or move.
- Stand next to them and hold **USE** (RB on a controller, F on the keyboard). A bar shows the progress in both views.
- A revived player stands up with their weapon and all controls back, with 60% health, and takes no damage for the first 2.5 seconds.
- A red ring shows the **25-second bleed-out**. A bleed-out, or the whole team going down, sends everyone back to the last checkpoint.
- Prefer not to restart? Turn on **BLED-OUT RESPAWN (1 MIN)** on the co-op game page (off by default): who bleeds out comes back next to a teammate (or into their boat or car) after 60 seconds, as long as someone is still up.
- Reaching a checkpoint gets everyone who is down or out back on their feet. After a restart from it nobody has less than 60% health.

### Teammate markers

<div align="center">

<img src="docs/images/markers-down.jpg" alt="Teammate markers with a DOWN marker pointing to a downed player" width="100%">

</div>

- Each view shows every teammate's player number and distance.
- A downed teammate gets a **DOWN** marker, kept at the edge of your view when they are behind you, so you can always find them.
- **PLAYER MARKERS** on the co-op game page turns them on or off (on by default). Off, only the **DOWN** marker is left, so a downed teammate can still be found.

### Weapon swap and binoculars

- **Drop or swap a weapon with the controller:** hold the weapon button (Y / Triangle). If you carry 4 weapons and stand at a new one, you get the new one right away and the old one stays on the ground. Step away and walk over a dropped weapon to take it back.
- On-screen hints show your own button, for example **Hold Y: swap Sniper Rifle for M4 Assault Weapon**.
- **Tag enemies with the binoculars:** point the middle of the view at an enemy and they show up on every player's radar until they die. Leaves don't block it; walls, rocks and wood do.

### Vehicles, boats and gliders

- Boats, jeeps, buggies, Humvees and trucks carry the whole team.
- Extra rider seats for co-op players in vehicles that only have a driver and a gunner seat.
- Press **USE** next to a vehicle to get in and **USE** again to get out. Tap **BACK** to join player 1's vehicle.
- Riders keep their own camera and can look around; their weapon comes back when they get out.
- Riders stay seated while the driver gets out and back in.
- When a level or checkpoint starts with player 1 in a vehicle (such as the opening boat), the others start in it too.
- A **paraglider for every player** where the level has one, and partners can push beached boats back into the water.

### Saves and checkpoints

- Co-op saves are kept apart in `profiles/player/<profile>/savegames_coop`; **your single-player saves are never touched**.
- Load a co-op save from the co-op game page, or a checkpoint from the co-op pause menu.
- Players 2 to 4 keep their loadout when a checkpoint is loaded.

### Difficulty scaling

The game's own difficulty and AI auto-balance work as in the campaign. On top of that, the co-op **enemy health** setting makes enemies tougher for a bigger team:

| Enemy health | 2 players | 3 players | 4 players |
| --- | ---: | ---: | ---: |
| Normal | 100% | 125% | 150% |
| 150% | 150% | 175% | 200% |
| 200% | 200% | 225% | 250% |

The co-op game page shows the value in effect, for example **200% (250% FOR 4)**.

### Playing together

- Enemies fight all four players, not only player 1.
- **Shared mission items:** keycards, objects and explosives picked up by one player work for the whole team.
- Any player can pick up weapons and items, use doors, switches and mounted guns, plant charges, and trigger mission events and level endings.
- Partners spawn next to a living teammate with a copy of their weapons, clear of walls and pillars at every level start.
- A player who starts a level unarmed gets a teammate's weapons, and when everyone starts unarmed the first gun anyone picks up is shared.
- **Friendly fire** on or off.
- **Ammo for the whole team:** ammo and grenades one player picks up go to every teammate too (AMMO PICKUPS on the co-op game page turns it off).
- **Health packs for the whole team:** off by default; turn on HEALTH PACKS on the co-op game page and one pack heals every teammate who is up.
- **Binoculars, flashlight and heat goggles** picked up by one player go to everybody.
- **Level results:** each player's kills, revives and downs are shown when the next level starts.
- **Empty battery?** Press **START** on another controller and it takes over the player whose controller is gone.
- Stuck? Tap **BACK** to teleport to player 1, or, as player 1, press **T** (tap **BACK** twice on a controller) to go to the nearest teammate.
- Borderless window mode for a clean split on one monitor.

---

## Installation

### Requirements

- **Far Cry (2004), version 1.4** — the Steam version (1.4.0.1405) is what the mod is built and tested for.
- Windows PC.
- One Xbox-compatible controller for each player (player 1 can use keyboard and mouse together with a controller).

You do **not** need the Far Cry Mod SDK to play. It was used to build the mod only.

### Install

1. Open the [**latest release**](https://github.com/VortexHyperBeast/FarCry-1-Splitscreen-Co-op/releases/latest) and download the `FarCry-Splitscreen-Coop-build….zip` under **Assets** (not the one ending in `-pdb`, which is only for crash analysis).
2. Find your Far Cry folder: in Steam, right-click **Far Cry → Manage → Browse local files**. The default is `C:\Program Files (x86)\Steam\steamapps\common\FarCry`.
3. **Back up `Bin32\CryGame.dll`** in that folder.
4. Extract the zip and copy its `Bin32` and `Textures` folders into the Far Cry folder. Let Windows replace the files.
5. Connect your controllers, start Far Cry through Steam and click **SPLITSCREEN CO-OP** in the main menu (or press **F2**).

For a clean split on one monitor, set **Options → Video → DISPLAY MODE** to **BORDERLESS** and click Apply.

**Every controller moves player 1?** Steam Input is turning the controllers into mouse and keyboard, so the mod can't see them. In Steam, right-click **Far Cry → Properties → Controller** and choose **Disable Steam Input**, then restart the game. The co-op screen shows how many controllers it finds under the monitor.

The zip contains only the mod's own files: the co-op `CryGame.dll` (with its `.pdb` for crash reports), the menu background and controller pictures, `INSTALL.txt` and the Mod SDK licence. It contains no Far Cry game data.

### Uninstall

Put your backed-up `Bin32\CryGame.dll` back, or use Steam's **Properties → Installed Files → Verify integrity of game files**. You can also delete `Textures\Coop`.

---

## Controls

### Controller (every player)

These are the default buttons. Every player can change theirs on the co-op screen under **PLAYERS CONTROLS**; START and BACK stay fixed.

| Button | Action | Button | Action |
| --- | --- | --- | --- |
| Left stick | Move (light push walks) | Left stick click | Sprint |
| Right stick | Look | Right stick click | Fire mode |
| RT | Fire | LT (hold) | Aim / zoom |
| LB | Throw grenade | RB (hold) | Use / revive |
| A | Jump | B (tap) | Crouch / stand up |
| X | Reload | B (hold) | Lie down until released |
| Y (tap) | Next weapon | Y (hold) | Drop or swap the weapon in hand |
| D-pad up | Flashlight | D-pad down | Change grenade |
| D-pad left | Binoculars | D-pad right | Heat goggles |
| START (tap) | Use; a free controller joins | START (hold) | Pause menu (player 1) |
| BACK (tap) | Teleport to player 1 (players 2–4); tap twice for player 1: to the nearest teammate | BACK (hold 3 s) | Leave the game (players 2–4) |
| BACK + START | Open the Splitscreen Co-op screen | | |

### Keyboard and mouse (player 1)

The game's normal controls, plus:

| Key | Action |
| --- | --- |
| F2 | Open the Splitscreen Co-op screen |
| T | Teleport next to the nearest teammate |
| F7 | Write a snapshot of every player to `coop_tracker.log` (for bug reports) |

### Console (open with `~`)

| Command | What it does |
| --- | --- |
| `coop_menu 1` | Open the Splitscreen Co-op screen |
| `coop_layout 1` | 2 players side by side instead of top and bottom |
| `coop_markers 0` | Teammate markers off, except DOWN (PLAYER MARKERS on the co-op game page) |
| `coop_friendly_fire 0` | Turn friendly fire off |
| `coop_borderless 0` | Normal window frame in windowed mode |
| `coop_split_effects 1` | Keep motion blur and glare in split-screen (can ghost) |
| `coop_fov_max 105` | Widest view angle for wide split views |
| `coop_enable 0` | Plain single player, no split-screen |

The full list is in `INSTALL.txt` inside the zip.

---

## Known issues

- **Swamp:** one freeze was seen on an older test build and its cause isn't known for certain. If the picture stands still, wait about a minute before closing the game and send `coop_tracker.log`.
- **Tested with simulated controllers only.** No real Xbox, PlayStation or Switch controller was used on this version, so please report anything odd about buttons, joining or leaving.
- **Campaign testing was automatic**, with god mode on and teleports between objectives. Something that only shows in normal play may have been missed.
- **Player 1 can't leave the game**, because the game itself runs on that player. Keyboard and mouse always belong to player 1.
- **Dark levels:** some (the start of Carrier, for example) look very dark with Environment Quality set to Low. Medium or higher shows them normally.
- **Forklifts** in Factory and Swamp can't be driven; they aren't drivable in the original game either.
- **Steam Input** must be off for Far Cry, or every controller drives player 1 (see Install).
- **Performance:** drawing three or four views is much heavier than single player.

## Bug reports

Please include:

- The mod version (v1.78) and the number of players.
- The level and what each player was doing.
- Press **F7** right when something goes wrong, then send **`coop_tracker.log`** and **`log.txt`** from your Far Cry folder.
- Screenshots help a lot.

[**Open an issue on GitHub**](https://github.com/VortexHyperBeast/FarCry-1-Splitscreen-Co-op/issues)

---

## Source code and building

The mod is one replacement game DLL, `CryGame.dll`, built from the official **CryENGINE MOD SDK 1.4** sources in [`ModSDK/`](ModSDK). The engine DLLs of the retail game are not changed.

- Co-op code: [`ModSDK/CryGame/Coop`](ModSDK/CryGame/Coop); hooks in the game code are marked `FC_LOCAL_COOP`.
- Build: [`CMakeLists.txt`](CMakeLists.txt) (Visual Studio, Win32) and the GitHub Actions workflow in [`.github/workflows/coop-build.yml`](.github/workflows/coop-build.yml).
- Notes: [changelog](docs/coop/CHANGELOG.md), [campaign notes](docs/coop/CAMPAIGN.md).

```bash
cmake -S . -B build -G "Visual Studio 17 2022" -A Win32 -DFC_LOCAL_COOP=ON
cmake --build build --config Release --target CryGame
```

Never commit Far Cry game files (levels, scripts, textures, sounds or the retail DLLs) to this repository.

---

## Credits and legal notice

**Mod creator and developer:** VortexHyperBeast — design, direction, testing and feature choices.

With development help from Claude (Anthropic) and ChatGPT (OpenAI): programming, debugging and research.

**Crytek** for Far Cry and the official CryENGINE MOD SDK 1.4.

If you enjoy the mod, you can support further development on [Ko-fi](https://ko-fi.com/vortexhyperbeast). The mod is and will stay free.

### Licence

The mod is built with the **CryENGINE MOD SDK 1.4** and is distributed under its [Limited License Agreement](ModSDK/EULA.txt): free of charge, for non-commercial use, electronic distribution only, and only for use with a licensed full version of Far Cry. The EULA is included in every release zip as `MOD-SDK-EULA.txt`.

This is a free, unofficial fan modification. It is not made, endorsed or supported by Crytek or Ubisoft. *Far Cry* is a trademark of Ubisoft Entertainment; CryENGINE is a trademark of Crytek. The mod does not include any Far Cry game data; you need your own copy of the game.
