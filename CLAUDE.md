# Far Cry 1 splitscreen co-op (2-4P local)

## Where the code is
- All co-op code: `ModSDK/CryGame/Coop/` (CoopManager, CoopLevel, CoopRide, CoopMenu, CoopInput, CoopDisplay, CoopTracker) plus `#ifdef FC_LOCAL_COOP` hooks in `ModSDK/CryGame/*.cpp|h`. Only CryGame.dll is built; never edit engine code unless proven necessary.
- Lua game-script patches: `ModSDK/CryGame/Coop/CoopLevel.lua`. After editing it run `python3 tools/coop_lua_to_inl.py` (regenerates `CoopLevelLua.inl`, which is what gets compiled). Lua 4: no `local function`; `entity:GetPos()` returns a shared table, copy it.
- Docs: `docs/coop/CHANGELOG.md` (add an entry per version), `CAMPAIGN.md` (per-level notes), `TEST-CHECKLIST.md`, `VERSION` (bump per release).

## Do not search the leaked engine tree
Every other top-level folder (`CryGame/`, `CrySystem/`, `RenderDll/`, `Editor/`, `Ubisoft.com/`, `STLPORT/`, ...) is the full CryEngine 1 source, about 90% of the repo's text, and is NOT built. Root `CryGame/` is not the built one. `.ignore` hides these from rg/Grep/Glob. Don't search or read them unless a question about engine behaviour truly needs it, and then search one named folder (e.g. `rg pattern RenderDll/`). Its headers don't match the retail 1.4 DLLs: never include them.

## Build and release
- CI only (`.github/workflows/coop-build.yml`, Windows, CMake Win32, MSVC). No local build here. Every push to `claude/**` builds unless the message has `[skip ci]`; `[release]` in the message publishes pre-release `coop-runN`.
- Results: branch `build-results`, `runs/<N>/status.txt` and `errors.txt` (read with `gh api`, no need to open Actions logs).
- If a push builds nothing for ~30 min: `gh api -X POST repos/{owner}/{repo}/actions/workflows/coop-build.yml/dispatches -f ref=<branch> -f inputs[version]=X`.
- `main` = public README + code. Full releases are published by Vortex by hand.

## Testing (on Vortex's PC, game folder `C:\Program Files (x86)\Steam\steamapps\common\FarCry`)
- Logs to ask for: `coop_tracker.log` + `log.txt` (F7 = state snapshot into the tracker). Settings: `coop_settings.cfg`.
- Cheats: F6 or TEST CHEATS button (god + ammo + 10x damage).
- Tester cvars: `coop_warp` ("x y z" | name | class:C[:n]), `coop_warp_player "N target"`, `coop_event` ("Name Event", `down:N`, `levelend[:Level]`), `coop_find TEXT`, `coop_why`, `coop_markers 0`.
- Never start single-player on Vortex's PC (protects saves). A fix counts only with an outside screenshot.

## Conventions
- Think through full state transitions (down/revive, enter/exit vehicle, checkpoint load, level change) before shipping; do the obvious expected behaviour without being told.
- Per-player state lives in `SCoopPlayer` / per-slot fields; never assume `_localplayer` is the only player.
- Engine gotchas: `IScriptSystem::GetGlobalValue(int/float)` is broken while Lua runs, use `CoopGetNumber`; `Now()` restarts per level; `IsCoopOn` is private, use `IsCoopSession`.
