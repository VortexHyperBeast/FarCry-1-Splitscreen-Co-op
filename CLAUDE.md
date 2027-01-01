# Far Cry 1 co-op: splitscreen (2-4 players) and online

Read this first every session, keep it short (details go in `docs/coop/`, linked below). Replace outdated lines, don't add.
The repo is PUBLIC: no game files, device names, personal paths, real names, tokens in it.

## Rules (Vortex)
- Save tokens: strongest model only for hard problems; search for lines, don't read whole files, logs or HISTORY.md; few small screenshots as proof; one build per test round; short messages.
- Away until about 2027-01-02 01:30 UTC: work on alone, no progress messages, one short report at the end (what works and how tested, built but untested, broken, choices, needs, link). Order: crashes and lost progress, broken features, stutter and loading, unfinished wishes, native feel, small own ideas (switchable; write big ones down).
- Find the real cause first. Never repeat a failed attempt unchanged; after 3 tries or 45 min save what was learned and go on. "Fixed" = seen working in the game; otherwise say "compiles" or "self-test only". Never weaken a test to make it pass.
- Do the obvious expected behaviour; think through down / revive, vehicle, checkpoint load, level change, leave / join, for every player, splitscreen and online.
- Test PC: only the one allowed (the other one is off limits until Vortex says so). Never start single-player or touch existing saves. No force-push, no full release, no other branch than your own.
- Steam invites are paused until online works well by IP / VPN (branch 1zuw1v stays unmerged). No runs without god mode (`:real`).

## State (2027-01-01)
- Published release: v1.78 = coop-run286 (splitscreen), `main`.
- Online + splitscreen: branch `claude/project-thread-jnxy03`. Newest build proven in the game: v1.98 = coop-run381 (whole campaign online in god mode, one crash after 64 min, see v2.01). Newest build: v2.01 = coop-run405 (pre-release); v2.00 = coop-run399 is in test.
- v2.00 on the test PC so far: chat works (ESC also opened the pause menu: fixed in v2.01), Buggy gun seat passes in splitscreen with 4, failed online (fixed in v2.01), gunner sat too high (lowered in v2.01, look not chosen yet).
- v2.01 (protocol 11, UNTESTED): script stack crash, chat ESC, gun seat online, saved seat after a load. List: `/mnt/project-files/coop-tests/v2.01-online-checklist.md`.
- v2.02 in work (source only): a partner saved in a vehicle keeps their own weapons and health after a load; third code review (waiting screen, helicopters, log file stutter); "stutter:" lines name the slow part of a frame.

## Next steps
1. Fix what the v2.00 / v2.01 lists find, then a whole campaign online in one go on the newest build (watch "script stack:", "freeze:", "error" lines).
2. `online-untested-situations.md` (in coop-tests), in its order. Splitscreen regression with 2 and 4 players on the newest build (v1.78 was the last full one).
3. Frame rate and loading online and in splitscreen; then native feel (menus, prompts, texts).
4. Needs Vortex: real controllers, two real PCs over a VPN, Steam invites, publishing.

## Choices made for Vortex (can be changed)
- The Buggy's gun seat goes to the 4th player aboard; with 2 or 3 the driver keeps the gun until somebody presses sprint (L3) in the car.
- Chat key Y (T = heat goggles), only online. Leaving = hold BACK 3 s. Revived players have 60% health.
- An exploding vehicle hurts teammates even with friendly fire off (as in the original game).

## Open bugs
- All pads drive player 1 when Steam Input is on: Steam > Far Cry > Properties > Controller > disable it.
- Vanilla, not bugs: Factory / Swamp forklifts not drivable, sniper slow walk, exploding vehicle kills riders; enemy health +25% per extra player is by design.

## Where the code is
- `ModSDK/CryGame/Coop/` plus `#ifdef FC_LOCAL_COOP` hooks in `ModSDK/CryGame/*.cpp|h`. Only CryGame.dll is built. Every other top-level folder (also root `CryGame/`) is the old engine source: not built, headers don't match the 1.4 DLLs; search one named folder only when a question needs it (`.ignore` hides them).
- Splitscreen: CoopManager, CoopStory (down, revive, saves, cutscenes), CoopRide (vehicles), CoopMenu, CoopInput, CoopJoin, CoopDisplay, CoopProfiles, CoopRoute (campaign runner), CoopWatchdog (freeze log, script stack). Online: CoopOnline (start, protocol number), CoopNetMsg (messages), CoopNetPlayers, CoopNetWorld, CoopNetDrive, CoopNetSave (lobby, waiting), CoopNetRoster, CoopNetCouch, CoopNetExtra, CoopNetLink (own layer under the engine's network), CoopChat, CoopNetTest (self-tests).
- Scripts: `Coop*.lua`, then `python3 tools/coop_lua_to_inl.py`; routes: `tools/coop_routes_to_inl.py`. On a merge conflict in an `.inl`: run the tool, never merge by hand.
- Docs in `docs/coop/`: [ONLINE.md](docs/coop/ONLINE.md) design and how to sync data, [ONLINE-FEATURES.md](docs/coop/ONLINE-FEATURES.md) what is tested, [TESTING.md](docs/coop/TESTING.md) tester commands, [HISTORY.md](docs/coop/HISTORY.md) causes and proofs per version (grep only), [CAMPAIGN.md](docs/coop/CAMPAIGN.md) levels, CHANGELOG.md, VERSION.

## Gotchas
- Lua 4: no `local function`, 0 is true, `entity:GetPos()` returns a shared table (copy it). `GetGlobalValue(int/float)` is wrong while Lua runs: `CoopGetNumber`. New per-level tables go in `Coop_ResetLevel`. Wrapper factories: `return Coop_Wrapped(f, function ... end)`. Never `new()` a seat table.
- C++ must leave nothing on the script stack: every BeginSetGetChain / BeginIteration needs its End on every return.
- `Now()` restarts per level; real time = `CoopSeconds()` only. Angles: `CoopAngle180`. Names: `PlayerName(slot)`. `_localplayer` is not the only player; any co-op player = `GetSlotOfEntity(id) >= 0`. Outside classes: `IsCoopSession`.
- Online: one message at most 900 bytes; raise `kProtocol` when messages change; in self-tests follow every SetPos of a player with `CoopNetTellPlace(slot)`. Texts from other PCs: `CleanText` / `FontText` (`$` and `\` are signs of the font).

## Build
- Check: `tools/coop_syntax_check.sh FILE.cpp ...` (known false errors: CUIWidget / CUIButton types, `_finddata32_t`, `GetParam` in ScriptObjectGame.cpp).
- CI only (`.github/workflows/coop-build.yml`, 8-13 min): every push to `claude/**` builds unless the message has `[skip ci]` (use it for docs); `[release]` publishes the pre-release `coop-runN`. Result: `gh api .../contents/runs/<N>/errors.txt?ref=build-results`. No build after 30 min: dispatch the workflow by `gh api`.
- One thread, one branch; merges and builds happen on `claude/project-thread-jnxy03`.
