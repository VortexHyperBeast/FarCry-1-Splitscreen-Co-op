# Far Cry 1 splitscreen co-op (2-4P local)

Read this first every session; update it (state, TODOs, bugs) when things change. Doc-only commits use `[skip ci]`.

## Token rules (Vortex)
- Sonnet for routine work (builds, tests, docs, small fixes); Opus only for hard problems (engine reverse-engineering, tricky crashes).
- Few, small screenshots, only as proof. From logs read only error lines (`grep -i error`, `[Coop]` lines you need).
- Short threads; fresh thread for new work; don't reread big files or history already summarized here.
- Batch fixes into one build per test round. Keep status messages short.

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
- Work branch: `claude/project-thread-f4n0mx` (newest code, v1.27; v1.24 = `claude/controller-menus`). `main` = public README + released code (v1.21). Full releases are published by Vortex by hand (release REST calls are refused for sessions; write notes to `/mnt/project-files/release/`).

## Testing (on Vortex's PC, game folder `C:\Program Files (x86)\Steam\steamapps\common\FarCry`)
- Logs to ask for: `coop_tracker.log` + `log.txt` (F7 = state snapshot into the tracker). Settings: `coop_settings.cfg`.
- Cheats: F6 or TEST CHEATS button (god + ammo + 10x damage).
- Freeze enemies for tests (e.g. tagging): `cvar.ai_systemupdate=0` and `cvar.ai_ignoreplayer=1` in coop_settings.cfg.
- Tester cvars: `coop_warp` ("x y z" | name | class:C[:n]), `coop_warp_player "N target"`, `coop_event` ("Name Event", `down:N`, `levelend[:Level]` / `levelend:real` (level's own ending), `Name Event@2` = as player 2; a cfg line runs once, add ` #2` to repeat; `NAME kill@N` = killed by player N, `NAME watch` = logged every 3 s), `coop_find TEXT`, `coop_why`, `coop_markers 0`.
- Tester without a real pad (v1.23): lines in coop_settings.cfg, `cvar.NAME=VALUE`; each line runs ONCE (to repeat the same line add a changing tag, e.g. ` #2`); several lines saved together all run, in order. One queue, steps split by `;`, each starts 0.25 s after the previous one ended:
  - `cvar.coop_pad_sim=N BUTTON[+BUTTON][+LS=x,y][+RS=x,y] SECONDS` holds buttons (A B X Y LB RB LT RT L3 R3 UP DOWN LEFT RIGHT START BACK) and/or pushes sticks on player N's pad, through the normal input path. A pad used this way counts as connected for the rest of the run. `1 Y 0.8` = hold Y (drop), `1 Y 0.1` = tap, `1 RS=0.8,0 0.5` = turn right.
  - `cvar.coop_ctl_open=N` (or step `open N`): the co-op screen on the CONTROLS page for player N (adds the player and pad N if needed). Remap: `open 2; 2 DOWN 0.1; 2 A 0.1; 2 X 0.1`.
  - `cvar.coop_look=N [NAME | class:C | enemy]` (or step `look N ...`): turns only player N's view to the nearest enemy (default) or the named entity; then use binoculars/aim/fire normally to test tagging.
  - step `fetch N [NAME|enemy]`: moves the nearest living enemy (not a mutant, unless named) 12 m in front of player N on the ground, facing them, and turns N's view to it. Tagging test: `cvar.ai_systemupdate=0` (keeps it there), then `cvar.coop_pad_sim=fetch 1; 1 LEFT 0.1` and read the "binoculars" lines in coop_tracker.log (tag, or the reason why not, once a second).
  - `cvar.coop_tag_debug=1`: cross on the nearest enemy while binoculars are up (cyan = inside view, red = off the edge) + "tagdebug" log line with camera yaw/fov/zoom.
  - Self-tests (v1.23): `cvar.coop_selftest=tag` (1-4 players in a loaded level: per player an enemy is held level, above and below them, binoculars raised with that player's own button, exactly that enemy must get this player's tag; then kills a tagged enemy and checks it left the radar tag list), `=drop` (weapon-button tap swaps weapon, hold drops it, pickup appears), `=binds` (player 2 remaps, player 1 unchanged; config check only), `=sight` (finds vegetation and a solid thing around player 1, runs the tag sight test to a point behind each, logs the material; enemy is not moved). Results: "SELFTEST ... PASS|FAIL|SKIPPED" lines in coop_tracker.log, then "DONE - n PASS, n FAIL, n SKIPPED". Steps `givebinoc N`/`nobinoc N`. Step `giveheat N` = heat goggles with full energy.
  - `cvar.coop_fakepad=1`: all four idle pads are plugged in (or only those listed in the file / used by a step); the controllers come from a stand-in for XInput (inside the mod; the real DLL is not read): all Simulate steps and the optional file `coop_fakepads.txt` in the game folder (one line per pad: `N hexButtons lx ly rx ry lt rt`, e.g. `2 1000` = pad 2 holds A) arrive as raw XInput states, so dead zones, triggers, edges and connect run as with real pads. Off by default, never needed by players.
  - Steps `give N WEAPON`, `fill N` (fills the weapon slots), `place N` (moves a weapon pickup the player lacks to lie 4 m in front of them; `=hint` then looks at it, walks the player onto it with the left stick, checks the hint, holds the weapon button). Self-tests `=hint` (full slots + new pickup: the shown text must read "Hold <button>"; then a weapon button hold must swap in the new weapon while the player stands still, the old one stays down) and `=pickup` (drop, stays down, step away, walk onto it, weapon is back), `=remap` (player 2 fire on X: X fires, RT does not, player 1's RT still fires; clip drop is measured), `=controls` (per player: open the page, A then X on that pad, buttons applied at once, START leaves, screen closed, coop_settings.cfg holds them; restores). A player carries 4 weapons at most (`fill` fills to 4). The drop hint arrives as localisation tokens ("@PressDropWeapon @RL @AndPickUp @M4"). One player in a running co-op game: `cvar.coop_leave=4`, `=3`, `=2` (one line each) leave only player 1. One player: "game binoculars (one player) up/down" and "TAGGED NAME" lines in coop_tracker.log.
  - `wait S` step. Results in coop_tracker.log: "pad sim:", "look:", "controls:", "drop weapon", "drop:" (pickups near after a drop), "binoculars tagged".
- Camera pitch: positive looks DOWN (`CoopPitchTo`). Up to b173 the tester aimed with the wrong sign, so steep aims failed the tag self-test; players were never affected. `CoopViewCam` (the copy of the rendered camera) equals the system's camera, it is only a safe source.
- Pickups (game's BasePickup): updated only while something moves in them (eUT_Physics), a dropped weapon is Active again after 1 s with no owner check. Swap = `Coop_DropBegin` / `Coop_SwapTick` / `Coop_IsJustDropped` in CoopLevel.lua: takes the weapon at the feet (1.3 m) after a drop, keeps the dropped one down until its owner stepped 1.7 m away, and shows the hint while they stand there. "P1 swap:" lines in the tracker.
- Never start single-player on Vortex's PC (protects saves). A fix counts only with an outside screenshot.

## Conventions
- Think through full state transitions (down/revive, enter/exit vehicle, checkpoint load, level change) before shipping; do the obvious expected behaviour without being told.
- Per-player state lives in `SCoopPlayer` / per-slot fields; never assume `_localplayer` is the only player.
- Engine gotchas: `IScriptSystem::GetGlobalValue(int/float)` is broken while Lua runs, use `CoopGetNumber`; `Now()` restarts per level; `IsCoopOn` is private, use `IsCoopSession`.

## Current state (2026-12-22)
- v1.21 = coop-run152: released, Ally-tested on all 18 levels, no crashes b140-b152.
- v1.22 = coop-run155 (work branch): binocular tags on every player's radar (`CCoopManager::ScanBinocTags`, `PruneBinocTags`, drawn in GameRadar.cpp), players screen shows controller count + Steam Input hint. Ally-tested with 4 players: tag per view, shared radar, red on alert, removed on death (even with no binoculars up), binoculars close when downed. Still untested: the controller count line with real pads.

- v1.23 = release candidate coop-run177 (branch claude/project-thread-cuena7; notes in /mnt/project-files/release/v1.23-release-notes.md): hold Y = drop / swap weapon; per-player controls page (CoopMenu.cpp PAGE_CONTROLS, bindings in CoopInput.cpp, cvars `coop_pN_binds`/`coop_pN_padtype`, `coop_drop_hold`); pad hints name the player's own button (PadHintText, `BeforeSoloHud` with one player). Ally-tested with simulated pads on b175/b176 (Fort): tag 13/13 with 4 players (level, up, down, kill) and 3/3 with one, hint + swap 8/8 with 4 players, drop 8/8, remap 3/3, controls 12/12, binds 2/2, teammate markers and heat goggles ok on screenshots. b177: one-player swap 2/2, the rest again ok; its pickup self-test failed for P3/P4 only because it walked onto the used-up PickupAW5 (test fixed in the source after b177, not built).
- v1.23 NOT tested: real pads, Switch picture, drop in a boat, coop_join N pad fix, binoculars lowered on level load.

- v1.24 = coop-run178 (branch claude/controller-menus, from v1.23): game menus with a pad. `CCoopManager::PadMenuTick` (CoopMenu.cpp, called from CUISystem::Update hook): left stick = mouse cursor, D-pad snaps to nearest button, A = left click (held), B = synthetic ESC, right stick = wheel, START in a running game = "Switch". `m_nPadSwallow` hides buttons pressed in a menu from BuildPadCmd until released. Log lines "pad menu:". Self-test `cvar.coop_selftest=menu` (with `cvar.coop_fakepad=1`): stick, D-pad pad 1 and 2, A on *option*/*quit* buttons only, B back, held-A leak check in a running game's pause menu; PASS/FAIL lines "SELFTEST menu". b182 Ally: menus, B (clicks No/Cancel/Back/Return/MainMenu, ESC does nothing in these menus), red radar OK. Branch = v1.23 (cuena7 head) + menus; merged 2026-12-22.
- One-player tagging (after build 183): the game's own tracker (MoTrackLayer.lua + `Game:GetEntitiesScreenSpace`) tags a moving enemy at once but a still one only after 1 s of unbroken sight of its head bone. With one player `BeforeSoloHud` now also runs `ScanBinocTags` while the game's binoculars are up and sets `bShowOnRadar`. The tag self-test takes old tags off first and works with one player incl. the kill check.

- v1.25 (branch claude/project-thread-f4n0mx, from build 184; campaign pass): CoopStory.cpp (own weapons per player across levels `SaveAllPlayers`/`LoadCarried`, `OnCutscene`, `CutsceneSkip`, outside-map pull back) and CoopLevel.lua (`Coop_AsP1`: level events run as player 1; `Coop_OutsideMap`; `Coop_EndTriggers`). Ally on b186: PASS own weapons across a level (on foot), level ended by player 3 (forced), Pier end when already inside, cutscene skip by pads 2/3; no crash. b188 = same + level order, `levelend:real`, coop_event cfg line runs once. Not tested: ammo carry, outside-map pull back, boats, real (unforced) ends. Real end steps of Factory/Swamp/Volcano: `docs/coop/CAMPAIGN.md`.

- v1.26 (same branch): partners' 7 weapons -> 4 (`CopyLoadout` clears first, cap in `SaveAllPlayers`), generic end triggers (`Coop_EndsLevel`), tracker lines "hit:", "KILL:", "watch Valerie:". UNTESTED in game. Also on b186: Steam end PASS (P2 walked in), Boat and River ends PASS (forced). Carrier Area_Finish and Catacombs AreaTrigger16 did nothing when forced because the level had not enabled them (Zodiac0 driver / charge explosion first): not bugs.

- v1.29 (published for testing, build 196 expected, UNTESTED): `Coop_MissionEvent` wraps the level script's events (team follows short moves of player 1 via `g_CoopLevelMove` + `FollowP1Teleport`, shared heal and shake), `HintLeftBehind`, tester `coop_event=Mission NAME`. Carrier's "tight place" log lines are normal: the start is a sewer pipe, all four views were clean on b110.
- v1.28 = coop-run194 (published; Ally PASS: revive from the seat by riders and driver, RB gets out when nobody is down; menu start UNTESTED): main menu starts on SPLITSCREEN CO-OP after the credits (`CleanMainMenu`); revive from any vehicle seat within 7 m (`InReviveReach`), b191 bug: rider got out ~3.0 m from the body and the revive stopped at once.
- v1.27 = coop-run191 (b189 crashed at the Volcano ending; cause + fix here). Ally PASS with 4 players: dam/pier/volcano videos, skip, missing video, Volcano end -> credits -> menu -> new co-op game, own weapons into Research. Not confirmed: video sound (nobody listened); C2 (revive from the boat) and C4 (outside the map) PASS, C1 only at the first checkpoint: story videos through the game's binkw32.dll found at run time (`CoopBink.cpp`; the SDK defines NOT_USE_BINK_SDK, all videos were skipped before), `Coop_PlayCutSceneEx`, campaign end deferred to `CCoopManager::EndOfFrame`, `VideoSkip` (hold A). KRIEGER is never invulnerable in the level data (vanilla; real hits do 1/20 damage). Also: `BringToTeam` after a load, `OverWater`/`InReviveReach`/`BoardAfterRevive` (revive in water), `Coop_OutsideTick`. One bleed-out restarting the team is on purpose (README, `coop_death_restart`). b186: P1 revived P2 on Pier PASS.

## TODO (needs Vortex playing by hand)
- Real level ends: Carrier, Pier, Boat (Gunship0), Swamp (Valerie at 599 1041), Steam (chain: ProximityTrigger31 Enter -> sequence spawn_papers enables ProximityTrigger33 -> plans cutscene enables ProximityTrigger20 at 1616 792 55), River (after Val cutscene).
- Factory Valerie escort on foot; a full human playthrough.
- Test v1.22: controller count line with real pads (binocular tags are tested).
- Test v1.23 with real controllers: hold-Y swap, controls page remap (see TEST-CHECKLIST 14-15).
- Ideas waiting on Vortex's yes: 2 monitors (borderless window, left/right split); online co-op ("not yet").

## Known bugs
- All pads drive P1 when Steam Input is on (v1.21 report). Likely fix: Steam > Far Cry > Properties > Controller > Disable Steam Input. Unconfirmed: need `coop_tracker.log` line "players screen: N controller(s)".
- Planted charge countdown stalls in-game; the co-op fallback (Coop_ChargeWatch) steps it. Root cause unknown.
- Mutant_Big attacks P4 near the Catacombs charge (level placement).
- Cosmetic: Archive P2 red banner on view edge; Volcano start row faces pillars.
- Vanilla, not bugs: Factory/Swamp forklifts not drivable, sniper slow walk, exploding vehicle kills riders, enemy health +25% per extra player by design.
