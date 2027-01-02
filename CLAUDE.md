# Far Cry 1 co-op: splitscreen (2-4 players) and online

Read this first every session, keep it short (details go in `docs/coop/`, linked below). Replace outdated lines, don't add.
The repo is PUBLIC: no game files, device names, personal paths, real names, tokens in it.

## Rules (Vortex)
- Save tokens: strongest model only for hard problems; search for lines, don't read whole files, logs or HISTORY.md; few small screenshots as proof; one build per test round; short messages.
- Away again since 2027-01-02 02:05 UTC (no return time given): work on alone, no progress messages, one short report at the end (what works and how tested, built but untested, broken, choices, needs, link). Order: crashes and lost progress, broken features, stutter and loading, unfinished wishes, native feel, small own ideas (switchable; write big ones down).
- Find the real cause first. Never repeat a failed attempt unchanged; after 3 tries or 45 min save what was learned and go on. "Fixed" = seen working in the game; otherwise say "compiles" or "self-test only". Never weaken a test to make it pass.
- Do the obvious expected behaviour; think through down / revive, vehicle, checkpoint load, level change, leave / join, for every player, splitscreen and online.
- Test PC: only the one allowed (the other one is off limits until Vortex says so). Never start single-player or touch existing saves. No force-push, no full release, no other branch than your own.
- Steam invites are paused until online works well by IP / VPN (branch 1zuw1v stays unmerged). No runs without god mode (`:real`).

## State (2027-01-02)
- Published release: v1.78 = coop-run286 (splitscreen), `main`. It has the partner-body-after-second-load fault (fixed in v2.04, tell Vortex).
- Online + splitscreen: branch `claude/project-thread-jnxy03`. Newest build proven in the game: v2.04 = coop-run429 (whole campaign online in god mode in one go, all 20 real ends, 423 PASS, 0 FAIL, 5 FORCED in Swamp, no crash). Last tested build: v2.11 = coop-run464 (protocol 11, its list PASS but for the row numbers; whole campaign online on it: 20 levels, 429 PASS, 0 FAIL, 0 FORCED, 19/19 sync checks, no crash; skip 446, 448).
- v2.04 (429) on the test PC: own body after three loads (splitscreen 2P, 4P) PASS, rare cases of its steps 1 and 2 PASS (12/0, 20/0).
- v2.05 (434) on the test PC: loads self-test 62/0, checkpoints written in 10 ms instead of 66, older saves load. R1 FAIL (partner taken off the mounted gun by the load), fixed in v2.06.
- v2.06: that, and the blocker of Swamp (a joined player's place was no number after getting out of a car). Seen working on 438 (Swamp online 0 forced, R1, R4, R5). R2 (driver without a weapon after a load) FAIL, fixed in v2.07. Splitscreen campaign with 4 on 438 PASS: all 20 levels, 428 PASS, 0 FAIL, 0 FORCED, no crash.
- v2.07 (443): co-op screen still stands still 2.2 s on first opening (shader compiler for merc_scout_mp.cgf at each start). v2.09 keeps its results (Shaders/Cache/Coop): 0.25 s, seen on 458; v2.10 loads the skins at the start of the game: no stutter, seen on 461. Everything else of its list PASS. Splitscreen campaign with 2 on 443 PASS: 428 steps, 0 FAIL, 0 FORCED.
- Flicker in player 1's view (splitscreen, Pier), seen by Vortex, also in v1.78: gun, people and things near a player vanish while another looks there from far away (the engine uses the other view's distance). Fixed in v2.09 (`coop_near_draw`), and the ground (`coop_ground_lock`), both seen working on 458. Not checked: long drives while another looks from far away.
- v2.09 (458): three level changes + two loads without a crash, self-test `saves` 16/16 with 2 and 4. Water car 18/0, no visible flicker left in Pier. v2.10 (461): list PASS, Bunker and Pier make at most one shader while playing, once per PC. v2.11 (464): checkpoint page opens without a stutter, loads the picked row; no numbers in its rows. v2.12 (471): skip votes (everybody must agree; a scene's end waits for a slower PC) PASS online by hand, also a slow PC, a leaver, level changes, videos. v2.13 = coop-run476 (protocol 12), its list PASS: checkpoint numbers on the first opening, tests that check nothing fail. v2.14 = coop-run484: choppy enemies in the views of players 2-4 (`coop_smooth_anim`, seen by Vortex; SEEN FIXED in Pier with 4), "Hold A to skip 1/4". List `v2.14-checklist.md`. v2.15 = coop-run487: five levels in splitscreen with 4 (Fort, Pier, Control, Swamp, River) PASS; keyboard votes by a hold; FAIL: one tap ends a story video in splitscreen, fixed in v2.16 = coop-run491: its list PASS (also online and alone), but a tap of ESC in a story video ends it and opens the pause menu, fixed in v2.17 = coop-run493, its whole list PASS. v2.18 = coop-run497: scope picture for players 2-4, zoom steps on the D-pad, held buttons don't skip the credits: list PASS (not covered: second player on a joined PC with a scope, zoom steps of player 4). v2.19 = coop-run499: player 1 on a controller aims while LT is held; its list PASS except three faults fixed in v2.20 (scope under the binoculars, scope of a joined PC's views, walking with a scope differed between players). **Best tested build**: two hours online with three copies, four players: no crash, freeze, lost connection or script error. v2.20 = coop-run504: steps 3-7 and 10-12 of its list PASS, 1 and 2 FAIL for player 1 (scope up while walking / when pressed while running), 8 and 9 (online) still running. **The newest: v2.21 = coop-run514 (protocol 12), UNTESTED**, list `v2.21-checklist.md`: player 1's scope, places of joining players clear of edges and others, place no number at a level start on a joined PC, lost controllers (aim, skip votes), "memory:" lines. On 514 so far: S1, S5, P1 PASS; P2 (Bunker) FAIL = the mod's own correction 1.5 s after joining. **v2.22 = coop-run518, UNTESTED**, list `v2.22-checklist.md`: that, guns of players 2-4 come up to the iron sights, lines that tell what holds the script memory.

## Next steps
1. Results of v2.21 (M1, S3, S4, P3, P4, V1-V3, body steps). Memory per copy in the two hours: 517 MB at the start, 824 at most, 739 at the end. A second load of Pier was 736 instead of 517 MB, standing still is flat: it grows with loads. Measured on 514 (M1, M2): script memory +1 MB with EVERY load (cause unknown, M5 of v2.22 decides between script tables, C++ and our functions), the rest comes with level changes (slower each round). No danger within an evening: over 1000 MB of addresses were still free after 24 loads. Fix what the lists find (watch "script stack:", "freeze:", "error" lines).
2. `online-untested-situations.md` (in coop-tests), in its order. Splitscreen regression with 2 and 4 players on the newest build (v1.78 was the last full one).
3. Native feel (menus, prompts, texts). Frame rate and loading measured (HISTORY "Speed"): fine, nothing big left but first-sight loads in drawing; look again at the splitscreen campaign with 4.
4. Needs Vortex: real controllers, two real PCs over a VPN, Steam invites, publishing (v1.78 has faults that are fixed since; build 488 = v1.78 + flicker and choppy enemies fixed, PASS, but without the script stack, body and save fixes), deleting the hidden drafts coop-run469 and coop-run494.

## Choices made for Vortex (can be changed)
- The Buggy's gun seat goes to the 4th player aboard; with 2 or 3 the driver keeps the gun until somebody presses sprint (L3) in the car.
- Chat key Y (T = heat goggles), only online. Leaving = hold BACK 3 s. Revived players have 60% health.
- A mounted gun is free for the next player only when nobody stands in the gunner's place any more (the original script's check for room, splitscreen and online alike).
- An exploding vehicle hurts teammates even with friendly fire off (as in the original game).
- Aiming on a controller = hold LT, for all four (mouse as in the original). Moving 0.5 s takes a scope down and nobody runs while aiming, as in the original game. Binoculars take the scope down; the mouse's aim key puts them away.
- D-pad up / down = zoom steps of a scope.
- Skipping a scene needs everybody (hold A); online a scene's end waits for the slower PC.
- Respawn after bleeding out = option, off by default.

## Open bugs
- No fault known that isn't fixed in v2.21 (untested there). Never tested: names with odd signs, other resolutions, ALT+TAB online, different mod versions, long drives with the flicker fix.
- All pads drive player 1 when Steam Input is on: Steam > Far Cry > Properties > Controller > disable it.
- Vanilla, not bugs: Factory / Swamp forklifts not drivable, sniper slow walk, exploding vehicle kills riders; enemy health +25% per extra player is by design.

## Where the code is
- `ModSDK/CryGame/Coop/` plus `#ifdef FC_LOCAL_COOP` hooks in `ModSDK/CryGame/*.cpp|h`. Only CryGame.dll is built. Every other top-level folder (also root `CryGame/`) is the old engine source: not built, headers don't match the 1.4 DLLs; search one named folder only when a question needs it (`.ignore` hides them).
- Splitscreen: CoopManager, CoopStory (down, revive, saves, cutscenes), CoopRide (vehicles), CoopMenu, CoopInput, CoopJoin, CoopDisplay, CoopProfiles, CoopRoute (campaign runner), CoopWatchdog (freeze log, script stack). Online: CoopOnline (start, protocol number), CoopNetMsg (messages), CoopNetPlayers, CoopNetWorld, CoopNetDrive, CoopNetSave (lobby, waiting), CoopNetRoster, CoopNetCouch, CoopNetExtra, CoopNetLink (own layer under the engine's network), CoopChat, CoopNetTest (self-tests).
- Scripts: `Coop*.lua`, then `python3 tools/coop_lua_to_inl.py`; routes: `tools/coop_routes_to_inl.py`. On a merge conflict in an `.inl`: run the tool, never merge by hand.
- Docs in `docs/coop/`: [ONLINE.md](docs/coop/ONLINE.md) design and how to sync data, [ONLINE-FEATURES.md](docs/coop/ONLINE-FEATURES.md) what is tested, [TESTING.md](docs/coop/TESTING.md) tester commands, [HISTORY.md](docs/coop/HISTORY.md) causes and proofs per version (grep only), [CAMPAIGN.md](docs/coop/CAMPAIGN.md) levels, CHANGELOG.md, VERSION.

## Gotchas
- Lua 4: no `local function`, 0 is true, `entity:GetPos()` returns a shared table (copy it). `GetGlobalValue(int/float)` is wrong while Lua runs: `CoopGetNumber`. New per-level tables go in `Coop_ResetLevel`. Wrapper factories: `return Coop_Wrapped(f, function ... end)`. Never `new()` a seat table.
- A menu page's OnActivate / OnDeactivate are read once at the start: changing them in the script table does nothing (`MenuPageOpened`). OnCommand / OnChanged of widgets are read each time.
- C++ must leave nothing on the script stack: every BeginSetGetChain / BeginIteration needs its End on every return.
- `Now()` restarts per level; real time = `CoopSeconds()` only. Angles: `CoopAngle180`. Names: `PlayerName(slot)`. `_localplayer` is not the only player; any co-op player = `GetSlotOfEntity(id) >= 0`. Outside classes: `IsCoopSession`.
- Online: one message at most 900 bytes; raise `kProtocol` when messages change; in self-tests follow every SetPos of a player with `CoopNetTellPlace(slot)`. Lines in coop_settings.cfg for a setting need `cvar.` in front. Texts from other PCs: `CleanText` / `FontText` (`$` and `\` are signs of the font).

## Build
- Check: `tools/coop_syntax_check.sh FILE.cpp ...` (known false errors: CUIWidget / CUIButton types, `_finddata32_t`, `GetParam` in ScriptObjectGame.cpp).
- CI only (`.github/workflows/coop-build.yml`, 8-13 min): every push to `claude/**` builds unless the message has `[skip ci]` (use it for docs); `[release]` publishes the pre-release `coop-runN` and removes all but the newest five, never the one in `KEEP` in the workflow (499 now; change it when a newer one has passed its list). Result: `gh api .../contents/runs/<N>/errors.txt?ref=build-results`. No build after 30 min: dispatch the workflow by `gh api`. (It publishes only with `-F inputs[draft_release]=true`; before 2027-01-02 it always did: coop-run505 "v0.1" came out by mistake, it is v2.20 + the body fix, UNTESTED.) Build fine but no release (run 433: GitHub answered 500, see `release.log` beside errors.txt): push again with `[release]`.
- One thread, one branch; merges and builds happen on `claude/project-thread-jnxy03`.
