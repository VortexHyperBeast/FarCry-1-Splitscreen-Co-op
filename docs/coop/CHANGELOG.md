# Far Cry splitscreen co-op: changelog

## v2.34 (on the branch, no release yet)
- Busy port (P1 on 544): a second host on the same PC wrote "can be joined (port 49001)" before the port was taken; the game really goes on to 49002 (by the code). The line now comes after that with the real port, and the lobby and the ONLINE page say that another game uses the usual port and others may not find this one. A joiner tries 49002 by themselves every third time, as before. Compiles not yet checked.
- Splitscreen self-tests `ladder` and `mix` (ladder steps) put players at x = 0.3, outside the level: the script took the ladder's box for a place in the world. Only the test does that, no game code. So the splitscreen ladder PASSes of 540 and 544 prove climbing and letting go by the code, not at a real ladder. Now each player is put on free ground in front of a real ladder, walks to it and is taken by touching it. Syntax check only.
- Player 1 off a ladder, the last part (FAIL on 544): the host now kept them off it, but the joined PC lets its own copy of the ladder take the others' bodies by its own rules, so there they hung on it with empty hands until they walked away. Now a joined PC follows the host: a gun in their hands = off the ladder, empty hands in a ladder's box = on it (the host now sends empty hands for somebody on a ladder; it sent the gun from before). Found by reading the code with the log lines, syntax check only. Log: "off the ladder, as on the host".
- Steering by stick: cars, boats and gliders turn as far as the stick is pushed, starting right behind the dead zone (24% of the way, which drift stays under); full from about 73% of the way. Before, nothing happened up to a third of the way and everything after it. Keys as before. `coop_pad_steer 0` = as before. Compiles not yet checked.

## v2.33 (coop-run544), UNTESTED
- Sync check (test tool): one FAIL in Pier in the hour online on 540 was the check's fault. Player 2 fell 125 m off the cliff; the third PC's picture of them was 2.4 m behind, and the check knew the body's own speed only, which stays near 0 for a joined player. It now also takes the way the body really went.
- Ladder self-test: after the jump each player walks back to the same ladder and must be on it again.
- Read through everything that is new since v2.19 (499), two holes found by reading, neither seen in the game: a player revived on a joined PC could miss the repair against a body without a place (v2.21) when the new body got the old one's address in memory; a car whose enemy driver is out while a player rides along kept its AI switched on. Both fixed, compile only.
- Player 1 off a ladder: on 540 they came off after 0.26 s and were taken again about 0.8 s later, just after the refusing ended. The joined player stands right where they land (1.1 m from the ladder), so they most likely slide off them back to the ladder (inferred from the positions, not logged). Player 2 has nobody below and comes off. Now the ladder takes a player who jumped off only when they walk forward again (1 s at the earliest), or after 5 s. The test is unchanged. Compiles.

## v2.32 (coop-run540): best tested build
- Long runs, no crash, freeze or error line: five levels in splitscreen with 4 (132 PASS, 0 FAIL), 62 minutes online with three copies (12 level changes, 4 loads, at most 710 MB a copy), 7 minutes by boat in Fort. Swim and light stick tests in splitscreen PASS, ladder PASS but not at a real ladder (see v2.34); online ladder FAIL for player 1 (see v2.33).
- Gestures after a checkpoint load, compared on 538 (Pier): played directly they worked 4 of 4 with the release of the packs (v2.23) on, and no request found a pack missing. Asked for through the AI they reached the enemy 2 of 8 times with it on, 5 of 8 with it off (calm enemies 0 of 4 and 1 of 4): the AI drops requests either way. Few tries, so the difference in the AI's share is not explained; the packs are there. Closed.
- Jump off a ladder, player 1 on the host (FAIL on 535, 536, 538). By 538's log they did come off: they fell 1.6 m, landed against the teammate standing below, and the ladder took them again at once. Now no ladder takes a player for 0.8 s after they jumped off one; the one they still stand in takes them when they walk on. Host and joined PC alike, keyboard too. Log: "off it after ... s", "jumped off a ladder ... does not take them".
- Left stick: walking and driving begin at a third of the way (before: 0.43 of it, because the dead zone counted twice; 536: a stick at 0.4 did not move a car). Gas stays on / off as with the keys.
- Self-tests `coop_selftest=ladder` and `=swim` (1 to 4 players in splitscreen).
- 536: jump held brakes a car (60 m instead of 87 m) PASS.

## v2.31 (coop-run538), UNTESTED
- Jump on a ladder (536: player 2 came off, player 1 on the host did not): after half a second of the game's own push the co-op code lets go for them and puts them up to 0.4 m back (`PushOffLadder`; the log says how far the game had moved them). (The guess about very small steps was wrong, see v2.32.)

## v2.30 (coop-run537), UNTESTED: test tools only, the game as in v2.29
- Gesture after a load (535: played before it, not in four tries after it; the request never reached our code by the log): a line when a request arrives, `coop_event=gesturedirect` (past the engine's AI), `coop_event=keeppacks:1` (packs never let go of, as in the original).

## v2.29 (coop-run536), UNTESTED
- Controllers, all players: a press of jump on a ladder lets go of it (535, Carrier: STILL on the ladder; the game pushes back only while the key is held, the pad gave one picture's worth). For the same reason jump held now swims up and brakes a vehicle, as the key does.
- A lightly pushed stick no longer brakes a car (it means "walk" on foot, and the walk key is the brake in a vehicle).
- Players 2-4 read "Press USE to use the machinegun" at a mounted gun like player 1 (the game told only player 1; seen missing on 534).
- The version number is back in the menu and the release name (empty in 534 and 535); a build stops when it is missing.

## v2.28 (coop-run535): gun seat 3 x 19/0, French prompt PASS
- Players stay in a car they have taken when the level orders its enemy crew out (531, Training: an enemy ran into `make_buggy_ai_exit_buggy1` and both players stood beside the buggy; 14 such orders in Training, Boat, Swamp, all meant for enemies; the original game does it too). `Coop_KeepCar`.
- French: "Appuyez sur la touche UTILISER pour ..." names the player's own button or key too.

## v2.27 (coop-run534), UNTESTED
- A partner who leaves a gun seat, a mounted gun or a ladder sees their gun at once (531: half a second late, "error: gun on the screen"): the weapon is now always taken in hand as that player.
- Self-tests are skipped when a player has no controller and their button presses would go to somebody else's: that was the FAIL "the driver holds FIRE with nobody at the gun" on 531 (left over `coop_pad_p1 = 0` from K2; the log shows player 2's controller), no fault of the game.
- Use texts: "Press F to drive" instead of "Press F KEY to drive" (531, K1). Everybody at the same car, boat or mounted gun reads their own text: the game has one place for it and the last one in turn took it away from player 1, also when both texts were the same (older builds too, by the code). Now one per player (`ScriptLabel`, `Coop_CallAsSlot`).
- From fullscreen to borderless while the game runs (online page, OPTIONS > VIDEO), the picture stays the full screen size: the renderer cut it to the desktop less 16 x 32 (1264x688 on 1280x720, seen on 528; its own limit in ChangeResolution) and saved that.
- Tester: `coop_event=gesture` left out everybody (people of the game are of the type "Player" too). The packs are there: 57 of 57 people with a voice on 524, after every load.

## v2.26 (coop-run531), UNTESTED
- A joined player's gun is there in the first picture of their body: the watch of v2.25 (PASS on 528, 0.1 to 0.5 s late) acts at the moment the body gets its health, before that picture is drawn; also with the same body number after a load (that was the "error:" line of 528, no fault of its own).
- HUD texts name the player's own button or key instead of the action: "Press USE_KEY to drive the 4WD vehicle" and the like came out of the translation, after the mod had put the buttons in. Now replaced in the translated text, per view (USE_KEY, USE, DROPWEAPON), remapped ones included; a keyboard player sees the key set in the options.
- Found with it: reviving with the keyboard only worked with F, also when USE was set to another key (`KeyHeldFor`); its text names the real key too. A letter typed in the chat no longer counts as the key held.

## v2.25 (coop-run528), UNTESTED
- A joined player saw no gun after joining (521, 524: Pier; ammo and shots right, the next weapon showed). By reading: the body gets its gun from the host before its health, and the game's script shows a gun only to somebody alive. `CheckGunShown` watches every player at this PC (splitscreen too): hidden or missing without a reason (scope, binoculars, vehicle, mounted gun, ladder, water, scene, down) = taken out again, after 0.1 s with a new body, else 0.5 s. Log: "gun on the screen: P2 yes", "... did not see weapon N (hidden / no model ...)"; with "error:" when it was not a new body.
- ONLINE CO-OP page in fullscreen: a button turns the game into a borderless window at once (before: a line that sent the player to the video options). In fullscreen ALT+TAB stops the host and with it everybody's game. Nothing changes unless it is pressed; the picture's size stays.
- Tester: `coop_event=gesture`. 524: voices PASS after a reload and a checkpoint load (25 said, 25 playing, 0 failed), gestures 0 before and after. By reading that is the original game: of the pack's 14 entries the scripts ask for only six, team leaders' orders, losing sight of somebody (plays one time in ten) and calling for reinforcements (always). What is seen in a fight comes from the behaviour scripts, not the pack.

## v2.24 (coop-run524): voices after loads, names, versions, resolutions, a 60 s ALT+TAB of the host in borderless PASS
- "voices:" lines: how many people got their voice and gesture packs, lines said / playing / failed and gestures (at every start, load and `coop_event=memory`), the first four of each after a load by name. Proof that v2.23's release of the packs takes nobody's voice.
- "freeze:" lines say when the game only waits for its lost display. (518: host "frozen" while a second copy joined = both copies in exclusive fullscreen on one PC, `r_Fullscreen = 1` at 2560 wide; the second took the screen, the engine's `WaitForDevice` loops until it gets it back. Same as ALT+TAB in fullscreen, in every build; the online page warns about it. Two copies on one PC need windowed or borderless.)

## v2.23 (coop-run521): memory, shader files (single starts), online scope steps S3, S4 PASS
- Memory: +1 MB of scripts with every load (514 M2, 518 M5: about 210 script objects more per load held by C++, the tables reached from scripts constant). Very likely cause, found by reading: the original never releases the voice and animation pack of each person (`CAIHandler`: two per person, plus one empty table and some behaviours), so each load kept a whole old set of packs (600 KB of scripts for the voices alone). Released now; also the rules table of `CXServerRules`. In the original game and v1.78 too. 521: PASS, 0.2 MB per load instead of 1.1, script objects held 5135 / 5183 / 5295.
- Kept shaders spoiled: two copies of the game in one folder share the compiler's two files, and "nothing came out" was kept for good (55 of 300 kept files on the test PC, 0 of 158 after a fresh start with one copy). Each copy now uses its own files and "nothing" counts only after a second run; all kept results are made again once (one slower first level). NOT the cause of the black pipes in Bunker (514): those were brown in all four starts of 518 and 514, old or empty cache; what else differed is open. 521: single starts PASS (second start compiles nothing, 158 kept), nothing spoiled kept by two copies together. Limit: two copies compiling at the same moment in one folder still draw wrong for that run (the renderer itself shares the two file names); only tests do that: fill the cache by a single start first. A leftover `$$out.cg` is deleted before every run and every kept result, so it can't be taken for a new one (by reading).

## v2.22 (coop-run518): iron sights for players 2-4 and places of joining players PASS
- Iron sights for players 2-4 (514, M4: the view zoomed, the gun stayed at the hip). They never had it: the original moves the gun only for its one player. Now it comes up in half a second to the same place, goes down the same way, at once for a reload, which also ends the zoom as for player 1 (`GunToSights`; also the second player of a joined PC).
- Joining while the level runs: the check of the new place (not in player 1's view, not in a wall) is made at once instead of 1.5 s later. In Bunker that showed as a jump of 0.7 to 2.9 m (514, P2 of its list: 6 FAIL were this, nobody slid or was pushed). Its step to the side also never ends at an edge.
- Memory: two tables of ours kept every level's script functions for good (`g_CoopDepth`, `g_CoopMissionWrapped`, online also `g_NWMis`): now this level's and the last one's. By reading this is small beside the growth measured on 514 (script memory 11 to 23 MB, all 467 to 569 MB in Pier over three rounds), so not taken for the cause. Measured on 514: about 1 MB of script memory more with EVERY load, the same level and checkpoints included (24 loads: 9.5 to 36.5 MB); the collector does run, so something holds on to it; nothing of ours found by reading. The rest of the growth comes with changes between levels (heap in use +17 and +43 MB between the first and the third Pier). New lines tell script tables, objects held by the C++ side and function handles apart. `coop_event=memory` now also clears up the script memory first and lists which global tables hold how many entries.

## v2.21 (coop-run514), UNTESTED
- FIX (two-hour run on 499, "body broken" once on each joined copy while a level loaded, put right by the repair each time): the player's place became no number at the start of a level. Same engine gap as in Swamp: the start of its smoothing
  is never set in a new body, and a step without a state read before it took what the memory held (y was 7.6e31). Cause by reading and by the values in the log. Every new body on a joined PC now gets it set first (`CoopNetPrimeBody`).
- Second look at everything new since v2.12 (skip votes, held buttons, scopes, hold-to-aim, smooth animations), by reading: FIX a controller that goes away (battery, cable) with the trigger held left the aim or scope up for good, for players 1-4
  (not the others of a joined PC); the skip text names SPACE too when player 1 plays with the keyboard beside others with controllers.
  A player 2-4 whose controller has been gone for 3 s no longer holds up a skip: the others decide, and who is back counts again (`VoteAway`; not for the second player of a joined PC).
- FIX player 1's scope stayed up while walking (504, step 1). Not from v2.20: the original script keeps "when does the scope come down" once per kind of weapon, and a teammate standing still with the same rifle cleared it every frame (found by reading; on 499 the test very likely had other weapons in the teammates' hands). An online host with a teammate has the same fault. Each player has their own time now (`CWeaponClass::Update`).
- FIX player 1 on a controller (504, step 2): LT pressed while running brought the scope up at once; now when they stand, as for players 2-4 (`PadAimP1`, also a joined PC's first player). The mouse works as in the original.
- FIX placing players (504, Pier: player 2 fell off the cliff while player 4 joined). Cause very likely, not proven: player 2's fixed start place was 1 m from the edge, and they slid off it under fire (they moved before the join, away from the shooter; player 4 came in 1.85 m away). Now: that place is nearer to player 1; fixed places lie on the ground found there and are left out when somebody stands on them; every search for a place first wants no drop over 2.5 m within 0.8 m and no steep slope, then works as before; with no room beside one teammate the next one is tried before anybody is pushed; the move of player 1 at the start of Volcano can't happen by a later join. Used by joining (splitscreen, online), coming back, respawn, level start, leaving vehicles. Self-test `place`.
- MEASURE (499, two hours online: Pier again 736 MB instead of 517, flat while standing in a level, so it grows with loads, not with time): "memory:" lines five seconds into every level and load (own memory, largest hole in the addresses,
  script heap); `coop_event=memory` = heaps in use / free inside, and the engine's own list. Cause not known: nothing of ours that is kept per level and big was found by reading.

## v2.20 (coop-run504), UNTESTED
- Host log "longest wait 5.00 s" (17 of 117 lines on 497): no stall. The value was a stand-in for "never told to this PC yet", so each new body wrote it, and real waits were cut at 5 s. Now only a moving body that was not told counts;
  one standing still as told last has its own number in brackets. The turn of bodies far away keeps growing after 5 s (it stopped there), so none waits for ever when the line is full.

- Players 2-4 aim by the original game's rules, as player 1 always did (BasicWeapon.lua, WeaponScope.lua): half a second of moving on foot takes a scope down (sniper rifle, launcher, AG36, OICW), none comes up while running, and nobody runs
  while aiming, iron sights included. With LT still held the scope is back when they stand, for all four. Before, players 2-4 kept the scope while walking and could run while aiming (`ScopeMoves`, `AimState`). D-pad up stays off the flashlight while LT is held.

- FIX (499): the binoculars of player 1 (and of a joined PC's own player) left the rifle scope drawn under them. Opening them takes the scope or the iron sights down; with LT still held the aim is back once they are closed. With the mouse,
  the aim key puts the binoculars away and aims, as in the original game.
- FIX (499): two to four players on a joined PC: the scope picture of the first one was drawn over the others' views, and the others' own scope had no picture (the per-view rule for scope and binoculars was only switched on in the host's and the
  splitscreen game). The crosshair under the binoculars follows the same rule.
- FIX (by reading the code): the second, third ... player of a joined PC saw no hit direction and no shake when they were hit. Goggles, flashbang, binocular picture already go by each view; the underwater view has no test of the player.

## v2.19 (coop-run499, 2027-01-01, protocol 12), UNTESTED
- Player 1's aim on a controller works as for players 2-4: on while LT is held, off when it is let go (`PadAimP1`). Before, in every version, the sniper rifle and the launcher were a switch for player 1 (the original game's `ZoomDeadSwitch`:
  the release does nothing), and an aim pressed while reloading was lost. It comes back after a reload while LT is still held. Mouse and keyboard as in the original game.
- Test tool: step `hold N BUTTONS SECONDS` keeps buttons down while other steps run (497: LT was let go by the next step, so D-pad up was the flashlight and not the zoom).

## v2.18 (coop-run497, 2027-01-01, protocol 12), sniper scope for every player, list PASS (4 players aiming: about 100 fps at 3x, 67 without aiming)
- FIX: players 2-4 (splitscreen, and further players on a joining PC) got only a magnified picture when aiming a scoped weapon: no scope ring, crosshair or distance. It was never built for them: the game's scope is one screen layer belonging to the local player. Now their view draws the game's own scope picture (sniper rifle, rocket launcher, AG36, OICW) at the first zoom step with the game's magnification, without their gun and plain crosshair; gone on reload, swimming, going down, vehicle, mounted gun, cutscene (`IsScoped`, `Coop_DrawScope`).
- FIX: player 1 (and a joined PC's own player) kept the scope picture up when hit down; their HUD crosshair no longer shows through their binoculars.
- FIX: "scope / binoculars up?" asked by the game's scripts during a partner's turn meant player 1's: a partner's reload, move or swim could close player 1's scope, and player 1 scoping took the partners' crosshair away.

- NEW: on a controller a scope zooms further with D-pad up / down (sniper rifle 3, 6, 12, 18x), for every player; the game only had the mouse wheel for it. Only while looking through a scope, otherwise the D-pad does
  what it is bound to. Each look through it starts at the first step (`ScopeButtons`).

- FIX: an A still held from the last video's vote skipped the credits (493). Cause not proven (the code already asked for "let go first"; most likely a missed read of the controller counted as that). "Let go" now means up for 0.3 s,
  and the credits start it anew. The same for the next scene or video after a skipped one: a half-done hold no longer runs on into it (a second scene right after the first, host and joined PC); a held key counts as held even when the
  game cleared its key state; one player alone: the key that skipped the last scene can't skip the next one in its first 0.5 s.

## v2.17 (coop-run493, 2027-01-01, protocol 12), list PASS (real ESC key, splitscreen and online)
- FIX: a tap of ESC ended a story video for everybody and opened the pause menu (491). The engine's console sends "Switch" (menu <> game) by itself for every ESC: the menu overlay went off with the
  video in it, the video page then asked for its own "Switch", which opened the menu. Before v2.16 the page's stop hid it. Now "Switch" does nothing while a story video or the credits are up, for 0.5 s after
  and while ESC is still held from it, unless it comes from `GotoMenu` / `GotoGame` (`CoopOwnSwitch`, `VideoEatsSwitch`; log "vote: ESC in a video: no menu"). Self-tests `vote` and `videohost` send the same message; `vote` also checks that no menu is open at the end.

## v2.16 (coop-run491, 2027-01-01, protocol 12), list PASS except ESC in a story video (fixed in v2.17)
- FIX, splitscreen: one tap of SPACE or ESC ended a story video for everybody (487). The replacement of the page's `UI:StopCutScene`, which makes a skip a vote, stood in CoopNetWorld.lua, and
  that script is only loaded for an online game. It is in CoopLevel.lua now (`Coop_PatchStop`, log "videos: a skip is a vote now"); tried in a Lua 4 shell, not in the game.
  From cutscene-votes3: the bound skip key does nothing in a video, the patch is looked at again when a video begins, self-test `vote` goes on into a video (tap: plays on, everybody: over).

## v2.15 (coop-run487, 2027-01-01, protocol 12), one tap ends a video in splitscreen (fixed in v2.16)
- The keyboard votes to skip by a hold too: SPACE 0.8 s (in a video also ESC), a tap does nothing; text "Hold SPACE to skip 1/4". Alone a tap skips as before. F7 no longer votes, its snapshot
  for coop_tracker.log is read apart from that and works in a scene. Self-test `vote` casts player 1's vote directly (the key needs a hand).

## v2.14 (coop-run484, 2027-01-01, protocol 12), choppy enemies SEEN FIXED (Pier, 4 players: 2 of 2 choppy with the switch off, 0 with it on)
- FIX, splitscreen: single enemies moved at about 4 poses a second in the views of players 2-4, right beside others that moved normally (seen by Vortex on 476, player 3's view; also in v1.78).
  The engine moves a body's bones in every picture only if PLAYER 1's camera sees it; else when the render frame count fits the body's own number, and with 4 views (the count goes up by 4) that never
  happens for 3 of 4 bodies: then every 0.25 s. v0.98 and `coop_keep_seen` only got such bodies updated at all. Now everybody seen in any view is moved in every picture (`AnimateSeen`,
  switch `coop_smooth_anim`, 0 = as before). Log line "poses:" every 10 s. Compiles, UNTESTED.
- Skip vote text in Vortex's words: "Hold A to skip 1/4" (each player's own button; keyboard only: "Press SPACE to skip"), after one's own vote "Skip 1/4 - waiting for the others".
- Tests only: new online case `scenedownend`, log line "after the cutscene: P2 is down (...)", the vote cases put nobody down (cutscene-votes3). P2 "still down after scenenovote" on 476 was
  the test looking too early: "P2 BACK UP (after the cutscene)" stands in the same second.

## v2.13 (coop-run476, 2027-01-01, protocol 12), SEEN WORKING (its list, River's end with one and with all votes)
- Pause menu, checkpoint numbers (471: still none): the function that writes the rows, and the mark that a co-op game runs, were only made while a menu is already open, so they were
  missing on the first opening of a game's pause page. Now made right before. If it still fails, one of three "pause checkpoints:" lines says where. The script itself ran right in a Lua 4 shell.
- Online self-tests: a case that nothing runs, that ends without checking anything, or a misspelled name is a FAIL now. `scenenovote` and `scenelate` had "passed" on 471 only by
  the comparison afterwards (nothing started them; merged from cutscene-votes2, as the corrected splitscreen test `vote`). Every version of the case list since v1.90 was compared with
  what it runs: no other case was ever missing.

## v2.12 (coop-run471, 2027-01-01), UNTESTED, protocol 12
- Pause menu, checkpoints: the numbers in the rows, which v2.11 never showed: the engine keeps a page's open function from the start, so the changed one in the
  script table never ran (nor the log line "pause checkpoints:", since it was written). Now called from `CUIScreen::OnActivate` (`MenuPageOpened`).
  The empty picture beside some rows is the original's: it has pictures only for the levels' own checkpoints, not for numbers that tests make up.
- Skipping a cutscene or a story video is a VOTE (`CoopVote.cpp`): skipped for everybody only when EVERY watching player agreed (hold A 0.8 s on their own pad; SPACE / F7 = player 1;
  ESC / click on the video page also only votes). Players on a joined PC vote one by one (list of host slots, `eWVote`). One who doesn't vote lets it play to the end. Leavers and lost
  connections stop counting, joiners during the scene don't start to, votes start anew per scene, alone it skips at once. Credits are not voted on (game over, each PC has its own).
  Text "Hold A to skip 2/3".
- Leaving together: the host's cutscene waits 0.35 s before its end until every joined PC reports it is near the end or out (`eWCutAt` 4x/s, `CutBarrier` in CoopNetWorld.cpp); no word
  from a PC = 5 s, a reporting PC that lags = 12 s, then it goes on ("waited ... it goes on" line). Story videos: the host's end (or vote) stops the joined PCs' videos at once
  (`VidEnd`, messages in order), no extra wait. Level loads after a scene already wait on the lobby/"waiting" screen for PCs that have not the level.
- Checked while merging (protocol 12): the held cutscene is let go when the last joined PC leaves, another level or a load comes, or hosting ends (the movie system stood still for good);
  time on the waiting screen does not count as waiting at the end; a vote wins when the others leave after it; a second scene right after a skipped one gets its own vote (votes carry the
  scene's number); the text shows for 8 s and again as soon as somebody voted.
- Protocol: new messages `eWVote`, `eWVoteInfo`, `eWCutAt` (CoopNetDrive.h): raise `kProtocol` when merging.
- Tests: splitscreen `coop_selftest=vote`; online cases `scenedown`, `scenedrive`, `video` (everybody votes now), `scenenovote`, `scenelate` (joined PC `Sleep`s at the end, the host must wait), `videohost`
  (only the host votes: plays on). The route runner holds A for every player (also on the joined PC). Compiles only, UNTESTED in the game. List `coop-tests/v2.12-skip-vote-checklist.md`.

## v2.11 (coop-run464, 2027-01-01), SEEN WORKING except the numbers
- Pause menu, checkpoints: no standstill on the first opening (458: 465 ms): level and time come from the file's name and date instead of unpacking every save
  (`LevelOfSave`, CoopMenu.cpp; `GetSaveGameList`). Each row starts with the checkpoint's number (1 = start of the level). The save format is unchanged.

## v2.10 (coop-run461, 2027-01-01), SEEN WORKING (co-op screen without a stutter; 2.4 s at the first start ever, 0.4 s later)
- The characters of the co-op screen are loaded right after the start of the game (`EarlySkins`, CoopMenu.cpp), so the screen opens without the last 0.2 to 0.3 s
  (458), and the one long wait for new shaders on a PC (2.4 s for SCOUT, once) falls there too. `coop_early_skins 0` = when the screen is opened.
  Shaders of enemies: on 458 43 of them were made while Pier loaded, 6 s of its loading time, gone at the next load. The log stopped at 60 lines; now 400 and
  a sum at each level start ("shader compiler: ran N times ...").
- "slow:" lines no longer say 4294967295 ms (a start time 1 ms ahead of the clock).

## v2.09 (coop-run458, 2027-01-01)
- FIX (splitscreen), SEEN WORKING on 458 (wrong pictures in 20 s: 80 before, 0 now): the ground around player 1 changed its texture for single pictures (seen on 451, Pier, recording of the tester, same with both switches of
  v2.08). Cause, by the engine's code and proven by that: each 64 m square of ground has ONE texture, sharp for a near camera, coarse for a far one. The far view throws the sharp one
  away, the near view must load it again, and only two may be loaded in 32 frame counts. Squares near one player and far from another now stay sharp
  (`KeepGroundSharp`, CoopDisplay.cpp, at most 48 MB a level). `cvar.coop_ground_lock=0` before the level starts = as before. Log: "ground: ...".
  Flickering people are not explained by this.
- FIX (splitscreen, fault also in v1.78), SEEN WORKING on 458 (gun, enemies, vehicles, walls; not checked: scope, long drives): a player's gun and arms, and the people, vehicles and things near them, vanished
  or flickered in their own view while another player looked towards that place from far away (451 and v1.78, Pier). The engine draws the people of a ground
  square before it works out the square's distance, so it used the distance of the last view that had it in sight, and left out what was "too far". The own
  player is now filed in the engine's list without a distance; the rest may be seen from ten times as far during that one view (small things next to one
  player can still drop out when the other is very far). `cvar.coop_near_draw`: 3 = both, 1 = gun only, 2 = the rest only, 0 = as before. Log: "near:", "gun:".
- Log: a "flicker:" line for a person says in how many of the pictures nothing solid stood between the camera and them (0 = hidden behind something).
- FIX (splitscreen), by the engine's code, NOT seen in the game: a teammate in first person was filed for drawing in the room of whoever looked, not where they
  stand, so seen from indoors they could be missing or lit like that room (`RegisterByBody`, `cvar.coop_body_room=0` = as before).
- v2.08's "each view gets its own lights" is now OFF (`coop_light_feed` 0): no effect was seen in the game with it, and it changes the lighting. "Seen in any
  view stays lit and animated" (`coop_keep_seen`) stays on: it did nothing on Pier and indoors is not tested.
- FIX (also stutters in new places and loading), SEEN WORKING on 458 (2394 ms before, 238 to 270 now): standstill of 2.2 s for SCOUT. 451's log: 47 ms of work in the game, the rest waiting in
  the renderer, by the engine's source for the shader compilers in Bin32 (cgc.exe, fxc.exe), at every start of the game. The cache folders exist and
  get no new file, so the result (or that nothing came out) is lost; why is not known. The renderer's call now goes through the mod (`CoopGamma.cpp`):
  each result is kept in `Shaders/Cache/Coop` under source and command, and the program is not started again for the same. Only the first start ever
  is slow. Log: `shader compiler: "..." ran N ms, exit code, bytes, kept`; `model load ...: ran N times, N results kept from before`.
  `cvar.coop_shader_keep=0` = as before. Deleting the folder starts anew.
- TEST TOOL (splitscreen): log lines `flicker:` name everybody who is missing in a view for 1 to 40 pictures and then drawn again, with place,
  distance, how far camera and person moved, rooms and update level, and say when lights at a view's camera go out for a moment (`WatchDropouts`,
  CoopDisplay.cpp). Small movement = real flicker; large = walked behind something. `cvar.coop_flicker_log=0` = off. The line "lights near
  each view's camera" also gives each camera's place and direction. Reason: on 451 the reported flicker did not show on Pier with
  both fixes off, so neither cause in v2.08 is proven.

## v2.08 = coop-run451 (protocol 11), UNTESTED
- FIX (splitscreen), the same report: textures and people outdoors (443, Pier, player 1's view). Likely cause, by code and log, NOT yet seen in the
  game: the engine's list holds 128 lights and refuses all after that, the sun too, which it adds last. Since the exact light test is off in splitscreen
  (`coop_light_vis`) every lamp of the level went into it; the log of Pier says 128 in every line, which was also the most the mod counted.
  Whether player 1's picture got its sunlight hung on what the last view had left over. Now each view gets its own lights only, just before
  it is drawn (`FeedLights`, CoopManager.cpp). Log: `lamps: up to N added for a picture`. Tester: `cvar.coop_light_feed=0` = as before.
- FIX (splitscreen), reported on 443: rooms, textures and the people in them flickered in player 1's view. Likely cause, by reading the engine's
  code, NOT yet seen in the game: it counts every picture it draws (each view, and each mirror picture for water, glass and metal, which come only
  now and then) and switches off lamps whose room was not drawn in the last 2 counts, and stops animating people not drawn in the last 8.
  Player 1's view is drawn first, so what player 2 looked at decided whether player 1's lamps were still lit in the next picture. Now everything any view saw
  counts as seen (`KeepSeenThings`, CoopDisplay.cpp). Log: `seen in another view: ... lamps the engine would have switched off`.
  Tester: `cvar.coop_keep_seen=0` = as before, to compare (indoors, player 1 in a lit room, player 2 elsewhere looking at water, glass or metal).
- TEST (`watercar`, 443: rounds 7, 8, 15, 16 FAIL, 45 m off): the test's fault. It measured from the car, which the original game lets roll on
  for 3 s without a driver before it brakes; the players stood where they got out, the same on both PCs. Now from the car until they are out,
  then from where they got out; the line also says how far from the car they got out and how far it went on.
- OPEN: standstill of 2.2 s when the co-op screen opens the first time = the model of SCOUT alone (443: also with REAR GUARD first and with late
  loading of animations). Not a missing prepared file: REAR GUARD has none either and takes 40 ms. Cause unknown. Log for it: `model load NAME: N ms,
  processor ..., N reads, N KB` and `slow: main thread after N ms` (the code the game is in). Tester: `cvar.coop_model_times=1` = at the next
  first opening every skin is loaded once, and the campaign's model of the same man beside it.
- A skin somebody wears stays loaded over level changes (`skin NAME stays loaded`): before, a level could load it again each time.
- "Checkpoint NOT saved" stays for 10 s instead of 4 (438 R4: gone before the picture was taken). By the code it is shown in every view and on the joined PCs.
- TEST (splitscreen, `CoopSaveTest.inl`): `cvar.coop_selftest=saves` = R3 by itself. Saves in the same frame as everybody gets into or out of a car, with the seats on "climbing out", with player 2 down and limp; loads each and checks bodies, seats, weapon in hand, and that the level's people and vehicles are all there.

## v2.07 = coop-run443 (protocol 11), UNTESTED
- FIX, 438 R2 (splitscreen 4P, Training Buggy; any seat, all players, online too): a driver saved with somebody at the gun got out with empty
  hands after the load. The game remembers the weapon for afterwards in the body (`m_PrevWeaponID`), which is not in a save; only a driver with
  the vehicle's gun got something back (their FIRST weapon, by luck the right one with one weapon). A co-op save now holds each player's own
  weapon (one more entry, `coop_saved_weapons`, beside the saved settings; older builds go past it), and whoever sits in a seat or is on a
  ladder with nothing remembered gets it, in older saves their first weapon. Log: `without a weapon for afterwards`.
- TESTS (online, `CoopWaterTest.inl`): `watercar` = joined player and player 1 get out of a car in shallow, chest-high and deep water and out of a
  moving one, 16 rounds, each at the wheel in turn; `brokenbody` = breaks the joined player's body on their own PC, on the host's, and player 1's.
  Both PCs look at every body on every frame (real place, distance from the car, jumps). `breakbody:1` now also works on a joined PC.
- Standstill of 2.4 s when the co-op screen opens the first time (416, 425, 434): very likely the characters in the skin pictures, all loaded
  in the very first picture of the screen (no other part of it loads anything big; the pictures log stayed empty on 434). Now the screen
  is there first ("loading..." in the skin boxes), then one character at a time. Log: `skin picture NAME: N ms to load, N ms to draw`.
- The frame of 1.6 s "[just loaded]" on 434 is the last part of the load itself (the players do not exist yet): no fault.

## v2.06 = coop-run438 (protocol 11), UNTESTED
- FIX (online, blocker), 429 Swamp (5 FORCED steps, "1047 m away"): P2 got out of Valerie's car in the water, and on the joined PC their speed
  was no number from then on. The physics keeps such a value for ever, so no place they were put at held; the game's swimming check turned it
  into 0, so it looked like a real place (y = 0), the host followed it, and the level killed the team outside the map (god mode hid that).
  Also in 405 (Buggy gun seat, "P2 was at 0 0"), 416 and 429 Steam (player 1's body on the joined PC). Every frame now, before that check, for
  every player (splitscreen too): speed and smoothed stick to zero, back to the last good place (out of a car: on the car), new physics if
  that does not hold (`CPlayer::CoopSoundBody`). The host does not follow a joined PC more than 100 m away, but tells it the place again.
  Log line "error: ... body broken (at ..., speed ...)" names the values.
- CAUSE of that, found by reading and by the numbers in the log (fix compiles, UNTESTED in the game): not the speed but the engine's smoothing of
  a place that comes over the network. Its start (`m_posLocal`) is never set when a body is made. A joined PC takes no state for somebody in a seat
  but still ran the step that starts the smoothing. If that memory happened to be no number, its limit of 2 m did not catch it, and it
  showed when they got out: the place ran away by exactly its own value (x and z both by 15.59 times, one slice per frame), y for good.
  Now a seated body is left out of that step on a joined PC (`CXClient::OnServerMsgUpdateEntity`), also enemies and other players ("-nan m
  off their seat", 429 Fort). If a place is broken and the speed is not, new physics come at once. The host's own PC was never affected.
  NOT known: what makes the speed no number; log line "error: ... body broken (at ..., speed ...)" names the values.
- FIX, 434 R1 (Carrier, splitscreen 2P): a partner saved at a mounted gun more than 12 m from player 1 was put back at it by the load, then
  taken off and put next to player 1 by the "team together after a load" rule. Whoever holds a gun they stand at stays there
  (`at the mounted gun ... as saved: stays there`); everybody else far off still comes to the team, as before.
- Campaign on 429, the 9 SKIPPED steps hide nothing a player needs: 3 waits after the level had already ended, 3 optional walks to places with
  no free ground, 3 optional drives in which the test's driver gets stuck or falls into a gorge (the same in splitscreen runs before).
- Tester: `cvar.coop_event=breakbody:N` breaks player N's speed like that.

## v2.05 = coop-run434 (protocol 11), UNTESTED
- TEST (new, splitscreen): `coop_selftest=loads` (`CoopLoadTest.inl`): one new save loaded three times in the level, with 2 and then 4 players;
  after each load everybody has their own body, walks and looks with their own controller, and no other body or view follows.
- Shorter standstill at a checkpoint (425: 36 to 60 ms to collect, 62 to 91 ms to pack and write): co-op saves are stored, not packed
  (same file format, about 430 KB each). Written beside the old save, read back and compared, then put in its place; if anything is wrong,
  the engine writes it as before. Off: `coop_fast_save 0`. Single-player saves are untouched. Log: `save: ... ms`, `save: the quick way`.
- FIX (splitscreen and online; also in v1.78), fourth review, found by reading, UNTESTED in the game:
  - A checkpoint saved while player 2-4 stands at a mounted gun: after the load PLAYER 1 was made its gunner, or lost their own gun by halves
    (the gun stayed taken). Cause: the second part of every player in a save (gun, rope) carries the number 0 too, all of it went to player 1.
    Now each part goes to its own body, in the order of the bodies; older saves load right as well.
  - Somebody left out of a save (alive, but lying limp) still had that second part written: the load read everything after it from the wrong place.
  - A checkpoint in the moment somebody climbs in or out of a vehicle whose body gets a new number (in practice the level's own crews; players climb in and out at once) or is gone: script error in the
    load, rest of the save read from the wrong place. That seat is left alone now (`load: who was getting in or out of`).
  - Players 2-4 saved while riding along, or revived by that very checkpoint, came back with empty hands or another weapon.
  - Full disk: the engine empties the old save before it writes, so the checkpoint was lost. The engine's way (also with `coop_fast_save 0`) now
    goes beside the old save too, is read back, then takes its place; if nothing can be written the old save stays, the game says
    "Checkpoint NOT saved", and a restart loads the last checkpoint that is really there (`save: NOT WRITTEN`).
  - The engine's reader closes its file twice, a risk for files other threads open just then: it checks only the first save of a session now.
- LOG for the 2.3 s standstill when the co-op screen opens the first time (still there on 425, cause NOT known; unpacking the saves was
  not all of it): `picture NAME: N ms to look for it, N ms to load it`, and the stutter line names the part of the drawing.

## v2.04 = coop-run429 (protocol 11); own body after a second load: PASS in splitscreen with 2 and 4 players, the rest UNTESTED
- FIX (splitscreen and online, blocker; also in the published v1.78): after the second checkpoint load without a level change in between,
  player 1 could get a PARTNER's body: both then played one body, and player 1's own stood there. Cause: players 2-4 are saved with the
  number 0 ("this PC's own player") like player 1, and the loader took the last one read; the order turns round with the numbers each
  load hands out. That was `joinload` on 416 (the partner had left, so the body went) and `tenloads` on 425 (it said PASS). The loader now
  goes by the name, so older saves load right too. Proof of the fault: log lines `P1 alive (entity N 'CoopPlayer2')`, 425 and 267.
- SAFETY NET: also notices player 1 in a partner's body and sets the server's side right too. The online self-tests FAIL when it had to act.
- FIX (online), 416 (`joinquit`): whoever had been in an online game, then played their own splitscreen game and then joined again saw nobody in a seat any more: on that PC two script wrappers around the game's "take a seat" called each other without end (180 times in the log, then the game's script gave up). Each goes on once now (`Coop_NW_PatchSeats`); the same for the choice of a free seat.
- TEST fault, 416 (`joinquit`, "has none in hand"): Fort starts in a boat, and who rides along has the weapon put away. The test asks for that weapon now.
- TEST faults, 416 (8 skipped checks, `ownj` / `ownh` "player 2 0 rounds", `joinlevel` "none in hand"): all from starts without ground
  (Carrier inside the ship, Fort in a boat at sea). The walking check and the own splitscreen game get everybody out of the boat
  first, then look for ground near, for a dry meadow within 160 m, then where the level's own people stand (`NetGround`); after the
  boat the test also asks for the weapon in hand on both PCs.

## v2.03 = coop-run425 (protocol 11), UNTESTED
- SAFETY NET (online, blocker), 416 `joinload`: after a checkpoint load during which somebody joined, the HOST's own client knew no
  player any more (their body stood in the level); nobody could join, and nothing of the co-op game went on. What took it away is
  not known yet. The host now gets their body back after 0.5 s (`CheckP1Lost`), old word about a body that is gone is ignored
  (`OnServerMsgSetPlayer`), an entity number used again after a load is no longer taken for player 1, and "error: player 1 lost
  their body" / "told to be entity" / "own body ... taken out" in the log name the cause.
- FIX (online): after its own standstill the host said "P2 is not answering".
- TEST fault, 416 `stillhost15`: the joined PC did say it; the test looked 10 ms after the standstill.
- Tests, 416 (`leaverevived` FAIL, 1.3 m): the test walked P2 straight into player 1, 1.3 m in front of them (both logs: P1 pushed from y 807.2 to 806.3);
  its rays go through players. Not a slow player. It looks for a way without teammates now.
- Tests: when a case breaks the game (416: `joinload`, then seven "not begun"), the run goes to the main menu, hosts the level again, the joined PC
  joins again by itself, and the cases that are left run. The case that broke it gets its FAIL ("afterwards" used to say PASS); the DONE line says how often.
- Stutter, from the "stutter:" lines of 416 in Fort (4 players splitscreen, and online):
  - FIX: opening the co-op screen froze the game (2.1 s on 416): every co-op save was unpacked to find its level. The name of the
    file says it. The game's own load lists (`GetSaveGameList`) remember what a file said while it stays the same.
  - FIX: another program that was just starting could hold the game up (8.3 s on 416, "window: made active"); it gets 0.15 s now.
  - The long frames "drawing player N's view" (115 to 531 ms) each come right after the test put a player at a place nobody
    had seen yet: the game loads pictures and models when they are first drawn. None came while the players stayed or walked. As in the original.
  - Each checkpoint is one frame of about 110 ms. New log line "save: N ms to collect, ..." tells which part takes it.
- Lost host (416): with the host's address still in `coop_online_join` (a settings file read again at a level start) the PC forgot
  that it had been in: no seconds in the window, "Is the address right" instead. The same address now only keeps waiting.
- 416 PASS: ESC in chat, chat self-test, back in by itself after a lost host, CANCEL, the end after 5 minutes, other vehicles 11/0,
  splitscreen gun seat 17/0. FAIL: gunner 1.20 m apart between the PCs online.
- FIX (online), 416 (gun seat, both levels): the gunner of a Buggy stood 1.2 m too high on every joined PC, on top of the gun: only the host's scripts lowered them (`Coop_GunPlace`). The joined PC does it too now. Real, not the test: both PCs' logs give the two heights (22.6 and 21.4).
- FIX (online), 416 and 381 (Fort): both gunships stood at the edge of the map on a joined PC for up to 82 s, with their crews, while the host's PC had them over the fort: shots and soldiers came out of nowhere. The sequence "patrolboat" only gives them an event, but everything a running sequence lists was left out of the sync (`SequenceEntities`), and out of the self-test's comparison too, so only the crews were reported. Only what a sequence really moves is left out now (`NodeMoves`). The cause given for v1.99 (crews asleep) was wrong.
- FIX (online), 416 (`stilldrive`): a joined driver whose game stood still for more than 3 s (ALT+TAB, a long load) stayed a passenger afterwards, with nobody at the wheel. They get the wheel (or the gun) back one second after their PC answers, if nobody took it (`NetDriverBack`). The test called a rider "on foot" and accepted no wheel; it asks for the wheel now.
- FIX (online), by reading: who changed from riding along to a real seat could lose the sitting pose on a joined PC, when the word of the seat came before the one that the ride was over (`EndSeat`).
- 416: coming back into a vehicle and the saved wheel after a load pass now in Training and Pier (self-test).

## v2.02 = coop-run416 (protocol 11), UNTESTED
- FIX (splitscreen too), by reading: a partner who sat in a vehicle when a checkpoint was saved came back with a copy of player 1's weapons and full health after the load. They have their own weapons, ammo, armor and health now (`KeepSeated` / `GiveSeated`; log "was saved in a vehicle: their own n weapon(s)").
- Third code review (lobby, waiting, profiles, chat, seats, lifts, helicopters), all found by reading, UNTESTED:
  - FIX (online): when either game stood still for more than 5 s in the lobby or on the waiting screen (ALT+TAB, a long load), the joined player's screen went away and their game ran on alone, scenes included. It stays now as long as the host is only silent, and ends when the host talks again without a word about a wait (`HeldFrame`, `CoopNetHostQuiet`), or after 45 s as any lost connection.
  - FIX (online): helicopters on a joined PC jumped ahead for a moment every couple of seconds: the time since the host's last word was moved on by another part of the code (`fToldAt`).
  - FIX: CHAT SETTINGS, "press a key" opened with a controller could not be left without a keyboard; B cancels now.
  - The co-op settings are written into a second file first, as the profiles are: a crash or a full disk in that moment no longer empties coop_settings.cfg.
  - Stutter (splitscreen too): the log file was opened and closed for every line, several times a frame in a fight, and virus scanners look at a file at each close. It now stays open for 2 s at a time; every line is still in the file at once, also after a crash. How much this helps is not measured.
- FIX (online), found on 405 (host's game killed): the joined player saw only "Connecting to Server" for minutes. The window now says that the connection was lost, that they are back in by themselves when the host runs again, how many seconds it still waits (5 minutes), and that CANCEL leads back to the menu; after that the ONLINE CO-OP page comes up with the reason. The wait never ended before, because every failed try started it again (`HostBox`, `fWaitUntil`). No "Disconnected" message box in between while it tries again. It was not the chat: any lost host did this.
- Buggy gun seat: the gunner stands at the gun as in the Humvee, feet in the truck bed (chosen from the 12 pictures of 405).
- FIX (chat), 405: ESC with the line open still opened the pause menu. Stopped at the one place every way into the menu passes (`ProcessPMessages`, "Switch"), besides the script calls.
- FIX (online), 405: a player who came back into a vehicle was tied to it without a seat (1.3 m off on one PC); they are untied and seated anew. The wheel of a checkpoint is kept while the game waits for its driver.
- Log: "stutter:" = a frame of 80 ms or more and the part of the frame that took the time (at most one line in 5 s), to find the causes of short hitches (60 to 200 ms, seen in the logs of 351 and 360).
- Tests (branch n3sze8, never run yet): `coop_selftest=online:rare`, 23 cases nobody had tried (a PC stands still, joining while the host loads, the host in the main menu meanwhile, both at one pickup, slow PCs, ten loads in a row with memory, own splitscreen game afterwards, three PCs), and `coop_selftest=own` in the main menu. The test messages changed: both copies need the same build.

## v2.01 = coop-run405 (protocol 11), UNTESTED
- FIX (chat), found on 399: ESC with the chat line open also opened the pause menu (the game binds ESC to `Game:ToggleMenu` / `ShowMenu` in its scripts, outside the action map); ESC now only closes the line. The menu the game opens by itself (connection lost, loading error) still comes up while somebody writes. Self-test: the 0.15 s check no longer depends on where the test starts; a joined PC waits for the host's echo of its own line; new checks: all four corners with up to 8 rows stay in the view and clear of the radar / bars, every view draws the lines (2+ players).
- FIX (splitscreen too), crash after a long session (381: the joined game in Dam, after 64 minutes and 20 levels; "stack overflow", three seconds later an access violation in CryScriptSystem.dll): the engine's script stack has 1024 places, and the original game leaves one of them taken for every frame in which somebody holds the trigger under water (`CWeaponClass::Fire` returned in the middle). When they are used up every deeper script stops, then the engine writes past the end. Shown with the engine's own Lua outside the game: the error comes at 1018 places left behind. That shooting under water is what filled it in that run is the only such place found in our code, not proven by the log. Two smaller ones closed (radar, menu). As a net, whatever is left on the stack is taken off again after ten frames, with a line "script stack:" in the tracker that names the part of the frame (`CoopStackFrame`, CoopWatchdog.cpp).
- Self-check five seconds into each level: "scripts: script stack empty, cleaned 0 times ...; N functions wrapped, at most M around one". No function of ours was found wrapped twice.
- Tester: `coop_event=stackleak:900` fills the stack on purpose (both PCs).
- FIX (online), found on 399 (`leavegunseat`, Training and Pier): a player who came back while the team sat in a vehicle had a seat on the host but stood inside the car, 1.3 m off, on their own PC (seated in the moment their body was made, before that PC knew the body). The host now tells the players' seats again, and a joined PC that has one of them on foot for 1.5 s puts them in (log "on foot here: put in", `ClientMates` in CoopNetWorld.cpp).
- FIX (splitscreen too), found on 399 (`loadgunseat`): a partner who was at the wheel in a checkpoint came back as a passenger and nobody drove. They get the seat they were saved in, whichever it was (`Coop_NoteSeat` / `Coop_TakeSavedSeat`).
- Tests, 399: "the gunner has none" (7 of the 9 FAILs in each level) was the test: it looked weapons up by their place in the level's list instead of their id. The log of both PCs shows the minigun (34) with the gunner and nothing with the driver, and the shots passed. All online self-tests used that lookup. `loadgunseat` now wants the host at the gun and P2 at the wheel after the load.
- Buggy gun seat: the gunner sat on top of the gun frame (399); 0.6 m lower now. `coop_selftest=gunseat` ends with pictures of six candidates (two poses, three heights) to choose the final look.
- Both copies need this build (protocol 11).
- Notes: CLAUDE.md is short again, its history is in HISTORY.md, the tester commands in TESTING.md.

## v2.00 = coop-run399 (protocol 10), UNTESTED
- Tests, 381 (Regulator, steps 21 and 35 FORCED; 21 also in splitscreen on 283): both were the test, no player gets stuck there. At the card slot it pushed P2 into the corner beside the locked door, 1.5 m away, and pressed there five times; at the explosion console it put P2 on top of the console. It now looks for a free place on the floor in front of the button (`RouteStandAt`).
- NEW: the Buggy's minigun gets its own seat, the gun seat. The 4th player aboard is put there; with fewer players the driver keeps the gun until somebody changes seats with the sprint button (left stick click; now works in splitscreen too, one change per press, as online). While somebody sits at the gun only they fire it, and the driver has no gun and no crosshair (the game hands the weapon to the gunner and back). Cars with a gunner seat of their own and enemy crews unchanged. Log: "gets its gun seat", "seat: Pn takes ... seat gunner". Riders along (no seat of the game's) reach the gun seat with the same button (`RideToGunSeat`). Self-test `coop_selftest=gunseat` (Buggy level, 2-4 players: seating, driver fire with and without a gunner, seat change button, crosshair/weapon of the driver, down at the gun, pictures `coop_pic_gunseat-*.jpg`). UNTESTED: pose/position at the gun (passenger pose at helper "gun"), leaving, going down, checkpoint load.
- The gun seat works online too, whichever PC has the driver or the gunner: a joined PC makes the seat when the host puts somebody there, also for a late joiner. FIX (splitscreen too), by reading: the seat could not be made while somebody sat in the first passenger seat (endless copying, just the case of the 4th player), and a checkpoint saved with somebody at the gun stopped with a script error. USE never offers the gun seat to somebody who could sit elsewhere. A joined player (or the host) who rides along changes to the gun with the button too. Tests: `coop_selftest=online:gunseat,leavegunseat,loadgunseat`, and the vehicle sweep uses the seat on every Buggy.
- NEW (online): text chat. Y opens a line (the game's own chat key; T is heat goggles and "to the teammate"), ENTER sends, ESC cancels. The lines show in every view, see-through, at the bottom left above the radar (or another corner), with the sender's profile name in the player's colour. While a line is written the game's keys are off (no walking, no pause menu). Controllers have no chat button but see the lines. Works for the host and for joined PCs; the host names the sender, cleans the text (plain characters, 96 at most) and limits 4 lines in 5 s per player.
- NEW: CHAT SETTINGS page (ONLINE CO-OP screen): chat key (only keys the game does not use), placement (4 corners), opacity 20-100 %, auto-hide (6 s after the last line, fades, a new line brings it back; also stays while writing). A game picture with a sample chat shows every change at once. Saved in coop_settings.cfg (`coop_chat_key`, `coop_chat_pos`, `coop_chat_opacity`, `coop_chat_autohide`). Mouse, keyboard and controller.
- Tests: `cvar.coop_chat_say=TEXT` (player 1 says it), `cvar.coop_selftest=chat` (host or joined PC).
- Chat, from the review at the merge: text from another PC can no longer change colours or start a second line that looks like somebody else's (`$1`, `\n` are signs of the game's font), a flood no longer fills the log, and a joined PC no longer drops lines when four players write at once.
- Both copies need this build (protocol 10).

## v1.99 = coop-run389 (protocol 9), UNTESTED
- FIX (online), found on 381 (Fort): the crews of the two gunships stayed where they had climbed in on the joined PC, 240 m away, and the helicopters fired with nobody aboard. The engine leaves people asleep whom that PC has never drawn. Whoever sits in a vehicle is awake now, and is put to their seat if they still do not move along (log "did not move along with").
- FIX (online), by reading: a lift that was up when somebody joined, or in a loaded checkpoint, fell to its lower stop at once on the joined PC when it was sent down. It sets off from where it is now.
- Online: helicopters are shown where they are, not 2 to 3 m behind, so a joined player's shots at one count where they see it.
- Boat's boatpull (online), 381: after a joined player had driven it, its raft still hung on it on the host; under the host's hand it moved 1 m, tipped over and blew up. The chain now lets go on the host too when a joined player drives it (host alone: tied as in the original game).
- Tests, 381: "P2 is STILL in the wreck" was the test: the boat had blown up before, and the test put P2 into the wreck, past the check every real way in has. It says "blew up by itself" now. The blast is tested at the wheel, at the gun and in a passenger's seat in turn. As a safety net nobody stays seated in a wreck for more than 1 s, on any PC (`LeaveWrecks`; log "still sits in the wreck", which should never show).
- FIX (online): a boat that lies a little high in the water could be used or not by chance (boatpull "a_boat_out_of_the_water" in one run, fine in another). Online, up to 0.25 m now counts as in the water on every PC.
- FIX (splitscreen too): the DOWN marker and the other teammate markers stay clear of the HUD in every view: radar, health, armor, ammo, weapon strip, and the view's own name and message top left. Checked offline with 800,000 random places in all splits and text sizes (`tools/coop_marks_test.cpp`).
- FIX (splitscreen too): the results of the last level could be over before anybody saw them: their 12 s also ran during the opening scene, "waiting for others" and menus. Online, players of other PCs could be "Player 2" in them; names are taken at the end of the level now.
- FIX: - and _ could not be typed for a name on a German keyboard, M not on a French one.
- Tests: `coop_selftest=results` (level with 2+ players: ends it, checks names and time of the results in the next one); `coop_selftest=profiles` also types a name with the keyboard.
- FIX (online), found on 381 (Research, last step; Fort): on a joined PC a lift never stopped at the top. The game takes a lift's speed away on the server only, so there it rose on through its stop (up to 3.9 m), was put back every few seconds and carried the joined player along, who could not get off. It stops exactly at its stop now, in every level with a lift (`Coop_NW_PatchLift`).
- FIX (splitscreen too), found on 381 (Training, step 6): binoculars or a flashlight that a player has already were left lying without their level event ("go to the camp" in Training). With everybody having them (own things kept from another level, a loaded checkpoint) nobody could set it off. They are taken now all the same.
- Tests, five new online cases (`coop_selftest=online:nade,light,ladder,leaveladder,leavescene`): a real hand grenade of either player kills an enemy on both PCs; flashlight and heat goggles handed out, switched on and off by either player; either player climbs a ladder, jumps off, the joined player goes down on one; leaving on a ladder and in the middle of a cutscene, then coming back. The report of the joined PC (tests only) changed: both copies need the same build.

## v1.98 = coop-run381 (protocol 9), UNTESTED
- FIX (online), found on 374: when the host went to the main menu, joined players read "You were taken out of the game.". They read "The host ended the game." now.
- Tests: the run through the campaign (`coop_selftest=online:campaign`) stands still while the waiting screen is up, says how many players are on another PC in each level, and gives a FAIL when one did not come along.
- FIX (online), found on 374 (Training crowe2 / Gunship3, Boat Gunship4 and patrol boats): people in a helicopter, and some crews of boats, were shown 1600 m off on a joined PC. A helicopter has no seats there (its tables are made on the host only), a boat's crew got the seat but not the place on it, and the repair of v1.97 took the world position for the place on the vehicle. The host now sends the place too (`eWBinds`, `SitRight`, `Coop_NW_Sit`). The message changed: needs a new protocol number.
- Online, Boat's boatpull for a joined driver: being out of the water was NOT the cause (374). Now, by reading only: its chain ties it to a loose raft, which a joined PC keeps where the host has it. The chain lets go on the driver's PC (`Coop_NW_FreeChains`), chains that hang a boat from the scenery (Carrier) are left alone. A boat that still does not move for 1 s while its driver pushes is lifted 0.3 m once, the log names everything beside it ("does not move at").
- Tests: `coop_event=mainmenu` (host) ends the game the way the pause menu's MAIN MENU does, without a controller. The log has the player's own multiplayer settings (password only by its length, players, server type, port) before and while hosting, and 3 s after the end "SELFTEST online settings: PASS|FAIL".

## v1.97 = coop-run374 (protocol 8), UNTESTED
- FIX (splitscreen too), found on 366 (Pier, drivetopier): when a level gave a car to its crew (GoChase, GoPath, ...) while a player drove it, the player was thrown out at full speed. The player keeps the wheel now. The game's own scripts have this check, commented out. Log: "the level wants ... for its crew", and "seat:" lines name the reason "the level or the vehicle's crew puts everybody out".
- FIX (online), found on 366 (Pier, Humvee14): a joined player whom the host moved by less than 3 m (beside a vehicle, out of the scenery) was put back by their own PC in the next moment. Their PC is now told of every move too long for a frame's walking or falling.
- FIX (splitscreen too), found on 366 (Regulator Forklift0, Archive Forklift1): USE at an empty forklift made players 2-4 ride along on it with nobody at the wheel. They get the wheel now. Only the forklifts that nobody can drive in the original game (Factory, Swamp) are still ridden without a driver.
- Online, a try (Boat, boatpull: a joined driver did not move it a centimetre, the host drove it 14 m): a boat that lies a little too high on the joined PC no longer counts as out of the water while somebody drives it. The cause is a guess; the joined PC now logs each second whether the boat's engine is in the water ("net test: I drive ...").
- Tests: Valerie's car in Swamp is SKIPPED, the level locks its seats: nobody takes its wheel, changes the seat or gets out in the original game either.
- Getting out of a vehicle (online): leaves and other things a player walks through no longer count as a wall. The vehicle sweep no longer fails a player who only leans on a rock (Pier, Buggy2: jumped out beside a cliff and slid down it); solid on two sides or inside the body still fails.
- FIX (online): enemies that only a joined player saw never woke up on the host. The engine lets everybody sleep till they are drawn once, and the host draws nothing for the others: such an enemy turned and walked on the spot on the host while the joined PC saw them walk (inhouse1, 7.2 m apart). Each joined PC now says whom it draws, the host wakes them.
- FIX (online): an enemy who already sat in a vehicle when somebody joined or a checkpoint was loaded could stand at their start place on the joined PC while the vehicle left without them (crowe2 of Gunship3), once with a place that was no real one. The host now says who sits where when somebody joins, at every change and every 4 s, and the joined PC puts it right ("sits in ... on the host's PC" in the log).
- Tests: the comparison of the two PCs also looks at people farther than 45 m, 12 with each report, in turn. FAIL lines name both places. The summary says how many looks there were.
- FIX (online), found on 360 (`leaveride`): a teammate who stood beside a car was shown up to 1.3 m off on a joined PC for as long as they stood there, because that PC's own physics pushed the body away from the car. Once they stand still on the host and are more than 0.5 m off, their body is put where they really are and stays there until they move ("stands N m from where they are on the host" in the joined PC's log). No change to the messages.
- Tests, other fails of 360, none a fault of the game: friendly fire (the 50 damage was a Zodiac blown up by the test's own grenade; exploding vehicles hurt everybody in splitscreen too, not counted now), pickup (P2 stood 0.7 m from the dropped weapon and took it), respawn (the gun had been given empty).
- Tests: the splitscreen self-tests with a joined player begin on dry level ground, up to 160 m away, away from vehicles and pickups, with the two players 6 m apart ("these cases on dry level ground at ..."). At the beach of Training neither an enemy nor a pickup could be placed, so weapons and use hints judged nothing.

## v1.96 = coop-run366 (vehicles online, protocol 7), UNTESTED
- FIX (online and splitscreen), found on 351 (vehicle sweep): a player who took the gun of a boat while player 1 was at the wheel sat at an empty gun. The driver's gun had taken the vehicle's 500 rounds into its clip, and they were lost when the gunner got in (a Humvee has 700, so 200 were left there). The rounds go back to the vehicle now. The same goes for rounds in the gun of an enemy crew. (In splitscreen found by reading.)
- FIX: the mod's own clock (`CoopSeconds`) gave times that could lie a hair before a time just kept, from about 17 minutes after the start on. In the vehicle sweep the host then took the joined PC for gone (51 FAIL lines and the stop in Swamp on 351; it had never left). By reading, in a game it could cut the lobby's countdown short, drop the host's "start without them?" question, and let the vehicle of a joined driver lose its path for a frame. Revive, bleed-out and respawn times and the connection timeouts use other clocks or do not mind.
- Tests (vehicle sweep): wrecks are SKIPPED, and nothing is blown up within 40 m of a vehicle still to be tested. `coop_selftest=online:vehicles:failed` runs only the vehicles whose last line in coop_vehicles_results.txt is FAIL. When the joined player hardly gets a vehicle to move, the host tries it from the same place: FAIL only if it moves for the host, else SKIPPED. Driven into the sea or put out by the level = SKIPPED. "Behind something solid" counts only while the vehicle still stands where they got out. The joined PC writes once a second what its vehicle does ("net test: I drive ...": pedal, brake, gear, wheels on the ground).
- FIX (splitscreen too): a buggy blown to pieces stays in the level, invisible. USE beside that place put a player into it, and they could not get out (Pier, Buggy0 and Buggy1). Wrecks can no longer be entered.
- FIX (online): cars hardly moved and boats raced when a joined player drove (Pier, Fort, Treehouse). The host measured the joined PC's clock with its timer but used it with its physics clock, and those two drift apart after a load. It now uses the physics clock for both; the joined PC also ignores steps of its clock that cannot be.
- FIX (online): a glider flown by a joined player ended its flight when the host's copy touched something (Pier, after 3 m). Now only the pilot's PC says when it lands.
- FIX (online): a player the host took out of a glider stayed in it on the joined PCs. "is out of ... as on the host's PC" in the log.
- FIX (online): a player who got out beside a bump in the ground counted as standing behind a wall and was moved for nothing (Training). It takes a wall as high as the vehicle now, the log says what is in the way, and a new place is only taken when it passes the same check, if there is one.

## v1.95 = coop-run360 (protocol 7), UNTESTED
- FIX (online): where the lost enemies came from. The engine works out a body's speed as way / time, and on a joined PC that time could be 0. The result, no number, stayed in the angle of the legs and went from there into the physics and the place. Such a speed is now replaced ("speed is no number" in the log), and an angle that is none is straightened. The repair from v1.94 stays as a second net.
- FIX (online): an enemy the host's game puts to rest in the middle of a walk (nobody near) walked on for metres on the joined PCs, because the game sends no place for a resting body. The host now says where they stand.
- FIX (online), found on 351 (`leaveride`): a vehicle that was tilted when everybody had to wait for a joiner stood still, but its own clock ran on: after 3 s it threw everybody out, after 5 s it would have blown up. Its clocks (on its side, under water, fall damage, left behind) now stand still during a wait.
- Tests: the walking check after `leavedrive` / `leavegun` looks for level ground up to 27 m away before it gives up.
- FIX (online): joining over a VPN with its own kind of address (Radmin 26.x, Hamachi 25.x, Tailscale 100.x) or over the internet: by the engine's source, its server throws out everybody whose address is not one of a home network ("@LanIPOnly"). The host's engine is now given a home address for them; found by reading, never seen in a test because all tests ran on one PC.
- FIX (online): leftover multiplayer settings (sv_password, sv_maxplayers, sv_ServerType) keep nobody out any more: before, they came back when coop_settings.cfg was read again after the level start. The player's own values are put back when the game ends, the number of players too.
- A connection that never gets into the game is closed after 3 minutes (was 4); the log says when one begins to load, and when it is in or gone.
- FIX (online), by reading: an enemy who leaves a vehicle's gun took the rounds in its clip along, so the next gunner sat at an empty gun. They stay with the vehicle now.
- Tests (splitscreen self-tests with a joined player, run 351: tag, drop, hint, weapons, bodies, pickup, ammo, st-respawn): the joined PC tells the host its use text and whether its binoculars are up, a tag is counted for the player who made it, every case begins on land where the first one began, no pickup is laid over water, no empty gun before a fall, the tagged enemy dies by a real hit, and a player of another PC is not taken out of the game by the respawn test.
- Tests (vehicle sweep): getting out at speed is no FAIL any more when a hill lies between the player and the car that has driven on (351: Buggy3); a gun that does not fire is told with its rounds and state; each game's window comes to the front for its own picture.
- Tester: coop_net_outside 1 (host): every joiner counts as coming from a VPN; 2: and the engine is told so (it should refuse them).

## v1.94 = coop-run351 (protocol 6), UNTESTED
- FIX (online): a joined player who left with LEAVE THE GAME while at a mounted gun, and came back, was held at that gun by their own PC: no stick, no teleport moved them. Leaving on purpose now clears the gun, seat, scene and story video of the old game, as a lost connection did, and the host tells every newcomer whether they stand at a gun.
- FIX (online): after a checkpoint load an enemy could be lost on a joined PC (its position was no number any more, and nothing the host sent could bring it back). It now gets new physics at its last good place within 0.25 s and follows the host again; "has no real place here" in the log says who and with what values.
- FIX (online): in Fort and Boat the level puts player 1 into the boat by an event, which waits while somebody joins. The joined player's time to get in with them ran out during that wait, so they stood on the bow in the driver's view. The time now counts from the end of the wait; they sit beside the driver.
- FIX (online): cutscenes stay in step: the host says once a second how far one is, and a PC more than 0.3 s off is put right ("cutscene ... was N s behind the host's" in the log). Before, only the start was matched, to 0.7 s, and a PC that stuttered stayed behind.
- Tests: `scenedrive` compares the distance with the one before the scene (the only free car in Training stands 400 m away), and a position that is no number is named as such.
- Tests: `leavegun` and `leavedrive` end with the returned player walking: FAIL if the stick does not move them on both PCs.
- FIX (online), found by reading: a joined player's glider that touched something put them down on their own PC only, the host still had them in the air. Their PC now reports the touch, the host ends the flight for everybody.
- FIX (online), found by reading: a joined player's glider could start from the ground instead of 4 m up (where the host's script lifts it), and crash at once. Their PC is told the place at the start.
- FIX (online), found by reading: a vehicle with a joined driver that the level moved by 4 to 10 m went straight back to where it was. The driver's place counts again only when their PC has heard of the move.
- Tests: `coop_selftest=online:vehicles[:LEVEL|:NAME|:CLASS][:one][:full]`: every vehicle of every level with both PCs compared; results also in `coop_vehicles_results.txt`, pictures from outside `coop_pic_H_*.jpg` / `coop_pic_J_*.jpg`.
- Tests: new cases `stillhost`, `alldown`, `loadtwice`, `loadride`, `leaveride`, `leaverevive`; `online:features` runs the splitscreen self-tests with the joined player.

## v1.93 = coop-run344 (player names and profiles, protocol 6), UNTESTED
- NEW: players have names and their own profiles. NAMES / PROFILES on the players page (RT on a controller), or YOUR NAME on the ONLINE CO-OP page: every player of this PC has a box and picks, makes, renames or deletes a profile with their own controller (keyboard on the screen), the mouse or the real keyboard. Up to 24 profiles, names of up to 16 characters.
- A profile keeps name, skin, buttons, controller picture, look speed, inverted look and rumble. It belongs to the person, not to the place: whoever plays as player 3 today finds their settings there. Changes made anywhere go into the profile by themselves (`coop_profiles.cfg` in the game folder).
- The name shows instead of "Player 2" / "P2": view label, teammate and DOWN markers, revive texts, notices, level results, lobby, waiting screen, co-op screen; online on every PC. Two of the same name get their number behind it.
- Without a profile everything is as before. The game's own player profiles and the saves are not touched.
- Tester: `coop_selftest=profiles` (main menu or a level), `cvar.coop_p2_profile=Bob`.

## v1.92 (in v1.93, no build of its own, protocol 6), UNTESTED
- FIX (online): whoever was still coming in when the host loaded a checkpoint or a new level landed on the online page with "The host ended the game" and stayed there. That is why joining a dead host failed: the host goes back to the checkpoint at that moment. They now keep trying for 90 s and come in by themselves; only then the text appears. Same protocol as v1.91.
- FIX (online): a level's opening scene ran on the joined PCs while everybody was still in the lobby, so they came out of it straight into the game. Scenes stand still on every PC during a wait, and all of them go on from the same place when it ends.
- FIX (online): the level itself stands still on the host during a wait: its timers, and the events of its triggers (texts, sounds, objectives, story videos, scenes). They happen when the game goes on, for everybody. "N level event(s) held during the wait happen now" in the log.
- FIX (online): A held in the lobby no longer skips the scene behind it; closing the pause menu during a wait no longer starts that scene.
- FIX (online): START held for 0.6 s opens the pause menu on a slow window too (the time was counted in frame times, which are cut short there), and also in a lobby with an opening scene behind it.

## v1.91 (coop-run340, protocol 6), UNTESTED
- NEW (online): the end of the campaign shows the credits on every PC. Before, joined players got "you were taken out of the game".
- NEW (online): a story video skipped on any PC ends on all of them; a PC that cannot play it holds nobody up.
- NEW (online): the co-op screen (F2, BACK + START) opens on a joined PC during a game: controllers, buttons, skins, look speed, another player at this PC. The host's options stay the host's.
- NEW (online): stealth meter and the music that goes by it work for joined players; the camera shakes for them in level events; pickup messages of a second player on a joined PC show there.
- FIX: on the host's co-op screen a controller could be put on a player who plays on another PC, and online players counted as players of the next splitscreen game.
- NEW (online): the game waits while anybody joins or comes back: everybody sees "WAITING FOR OTHERS TO JOIN" with who is ready and who still loads. It goes on by itself when they are in, after 60 s, when they drop out, or when the host presses START / ENTER.
- NEW (online): a lobby. A game the host starts or continues begins in it, on every PC: four places with number, name and state (HOST, READY, NOT READY, LOADING, open place), and the host's address on the host's screen. Everybody but the host presses START / ENTER for ready; the host's START / ENTER counts down from 3 and all start together. If somebody still loads or is not ready the host is told who, and a second press starts without them (who loads comes in later). `coop_online_lobby 0`: no lobby, the game starts at once.
- NEW (online): during the wait the joined PCs stand still too, and vehicles with a driver stop where they are, then go on at the same speed.
- FIX (online): whoever joins while the team drives gets a seat, also when player 1 only rides along. Whoever comes back after a lost connection, and the team has driven on, is put into the vehicle or next to the team.
- FIX (online): the wait after a load no longer runs its full 60 s when the level opens with a cutscene; the bleed-out clock stands during a wait.
- FIX (online, over a bad connection): joining could stay on "Connecting to Server" for ever when one of the first packets was lost: the engine repeats a question but never an answer. The joining PC now waits up to 1.5 s until lost packets are sent again, and only then starts to connect. A start that still hangs is given up after 25 s and tried again. "link: ... start" lines in the log show the first 24 packets.
- Both PCs need this build (protocol 6).

## v1.90, test build (online co-op: VPN, bug hunt), UNTESTED
- FIX (online): while a level or checkpoint loaded the host read "A player from another PC left" although nobody had left.
- NEW (online, for a VPN between two homes): a lost packet is sent again at once. The engine's own way made everything stand still for 0.6 s plus the ping each time a packet with a reliable message was lost. In a model of the engine's network code (60 s, 60 ms each way, 2% lost): 33 standstills over 250 ms before, none now. Off with `coop_net_link 0`.
- NEW (tester): a bad connection on one PC: `coop_net_lag` (ms each way), `coop_net_jitter` (ms), `coop_net_loss` (percent). "link:" lines every 5 s in the log.
- FIX (online): whoever is put out of a vehicle (on its roof, wrecked) in a rock, below the ground or inside another player is moved to a free place beside it, and their own PC is told.
- Log: a vehicle that puts everybody out says why (on its roof for N s, under water, destroyed, engine health).
- FIX: a host who had died alone stayed on the checkpoint menu after somebody joined: the game's rules had made them a new body behind the menu, so nothing sent everybody back to the checkpoint. That body is no longer made, and 2.5 s after the join everybody goes back to the last checkpoint.
- FIX (online, found by reading the code): a joining PC with two players that came back before the host had noticed the lost connection could crash the host.
- FIX: who joined during a long cutscene was thrown out after 40 s and had to load again.
- FIX: a vehicle or gun that a further player on a joining PC left by leaving the game stood still on that PC from then on.
- FIX: texts after a lost connection, the vehicle's keys after "waiting for ...", and START / ENTER on the online page no longer leave a running game.
- FIX (online): a game that stood still for over 20 s (ALT+TAB in exclusive fullscreen, PC asleep, a long hitch) threw everybody out when it went on, although nobody was gone. Its own pause no longer counts, and the other PCs wait 45 s instead of 20 s.
- NEW: "The host's game is not answering ..." on a joined PC, "Player 2 is not answering" for the others; meanwhile nothing hurts that player and nobody bleeds out for it.
- FIX: a password or a small player limit left over from the game's own multiplayer (sv_password, sv_maxplayers) kept others out.
- FIX: with the usual port busy the host moved to the next one for good and nobody found it. The usual port is tried again at every level, and a joiner also tries the next one.
- FIX: a host whose game ended while the joiner still loaded left them on "Connected" for ever; a joiner whose game was closed while loading kept the host from ever pausing.
- After a level load or a pause, everything that waited at Windows is handed on in order, instead of partly thrown away (VPN layer).
- The ONLINE CO-OP page says that ALT+TAB in fullscreen stops the game for everybody, and to use BORDERLESS.
- Tester: `coop_event=freeze:N` and `displaylost:N` also work on a joined PC.

## v1.89, test build (online co-op: smooth driving), UNTESTED
- FIX: with the host riding along, the boat a joined player drives jumped on the host's screen (up to 8 m, 12 to 19 times in one ride). The host steered its own copy with the same keys and pulled it back. It now moves the vehicle along the driver's own path, a tenth of a second behind, and a late message or a slow frame fades out instead of a jump.
- FIX: passengers and their camera are placed after the vehicle moved in the same frame.
- FIX: a seated player who is hit keeps sitting (online).
- FIX: the second player on a joining PC saw their body from behind; now through their own eyes, with their weapon in hand.
- FIX: a joiner waited for as long as the host, alone in the game, had the menu open or lay dead with the checkpoint menu up: the host's game stood still and heard nobody. Now it goes on as soon as somebody comes in; a dead host goes back to the last checkpoint with them.
- NEW: a joiner who is connected but not in the game after 8 s is told why they wait.
- Log: START with four players in the game ("four players are in the game already", also on the screen for 4 s).
- FIX: on a joining PC the P1-P4 tag on each view (and its colour) is the number everybody knows that player by.
- Log: "Pn stopped driving: at most N m off here, put right at once N times; longest wait for its place N ms, longest frame here N ms".
- Both PCs need this build (protocol 5).

## v1.88, test build (online co-op: more players on the joining PC), UNTESTED
- NEW: on a PC that joined an online game, START on a free controller brings in another player there: the screen splits, they have their own weapons, health, buttons, skin, binoculars, vehicles and revives. Four players in all, on any mix of PCs. BACK held 3 s leaves, BACK tapped teleports to player 1.
- They stay in over level changes, checkpoint loads and a lost connection, and are kept in the saves like other joined players.
- Both PCs need this build (protocol 4).

## v1.87, test build (skins change at once), tested on 311
- NEW: a skin picked during the game shows right away, for everybody, in splitscreen and online. Before, it waited for the next level or load. Only the model of the body is swapped: weapon, ammo, health, seat and stance stay.
- Somebody who is down keeps the old look until they are up again; in a cutscene the change comes right after it. In a vehicle, at a mounted gun, scoped in, or several players at once: at once.
- NEW: YOUR SKIN on the ONLINE CO-OP page (bottom left, the picture shows the character): a joined player can pick theirs before joining and during the game; it counts when the page is closed. The host keeps it with the player, also in saves.
- A checkpoint from before the change brings back the players, not their old skins.
- FIX: saving the SPLITSCREEN CO-OP screen while a player from another PC is in cannot change this PC's own saved skin for that place.
- Code: `Coop/CoopSkin.cpp` (`UpdateSkins`, `CPlayer::CoopChangeModel`), network channel `eNetSkin`. Tester: `cvar.coop_selftest=skins`, `cvar.coop_event=skin:N[:K]` (on a joined PC `skin:1`), log lines "skin of Pn", "skin check Pn".
- Somebody at a mounted gun takes the gunner's pose with the new look at once (it was blended in from the model's basic pose). The tester's check compares the hands before and after there and in seats.

## Also in v1.87 (online co-op), UNTESTED
- NEW: the host (player 1) rides along when a joined player drives a boat or car without a free seat: USE next to it, USE again gets out, F1 for the outside view. Before, only players 2-4 could ("no free seat (riding on it needs a teammate driving it)"). Only online: splitscreen is unchanged.
- FIX: when the game of a joined player who drives is closed or silent, the vehicle slows down after 1 s and stops, and after 3 s the wheel is free, also when nobody else is in it. Before, a boat ran on past the map's edge and nobody could take it.
- FIX: at the edge of the map a joined player's own vehicle and body were held at x 0 (a multiplayer rule) while the host's went on. A joined PC no longer does that.
- FIX: changing seats with a controller online is one press of the sprint button (click the left stick), also without pushing the stick.
- FIX: after a checkpoint load the host sent all of the level's things (doors, pickups, boxes) like bodies, about 250 more, so enemies updated much less often for joined players, and those things' places were no longer synced their own way. The loader marks everything as present on the network; that is taken back.
- Things that stand still, vehicles too, now wait for the ones that move.
- FIX: a joined player who got out of a boat stood on or in it instead of swimming beside it, on the host's screen: their PC took the new place while its own seat still held the body, and the host's copy was pulled back there.
- FIX: a joined player who rides along could not look around (first person or F1): the seat turned the look straight ahead again in every frame. The outside view now goes all the way round.
- Log, 2 s after somebody was put somewhere: "their body / my body 2 s later at ..., swims | stands | in the air".

## v1.86, test build (online co-op: enemies move for joined players, joined players drive), UNTESTED
- FIX: in levels with many people (Fort: 70) enemies stood still on a joined PC, without a weapon in hand. All bodies went out in one network packet, the engine drops what does not fit (1124 bytes), and it was always the same ones. Now up to 60 small packets a second, players in each one, then near, moving and shooting bodies first; the others come up as they wait. "net host: N snapshots in 2 s ..." line in the tracker log.
- FIX: a body on a joined PC can hold a weapon that was not loaded there when the body was made.
- NEW: a joined player drives cars, boats and gliders. Their own PC steers (no waiting for the host), the host's vehicle follows it softly, and everybody else sees the host's. Damage, seats and who gets in stay the host's; when the level itself moves the vehicle, the driver's PC is told.
- NEW: mounted guns on the ground for joined players (their PC did not know they stood at one).
- NEW: a driver or gunner whose PC is silent for 3 s rides along instead when somebody else is in the vehicle, so another player can take the seat; a ground gun is free again.
- FIX: when another player took the wheel, a joined player's keys switched to the vehicle's.
- Both PCs need this build (protocol 3).

## v1.85 (coop-run304), test build (online co-op: enemies, F1 in vehicles), UNTESTED
- FIX: the host crashed while loading a checkpoint when the joined PC was already back before the load was done (the game took it for an error that somebody else is connected). The save's player 1 now always goes to the host's own connection, and a joined player gets the world only when the save is completely loaded.
- FIX: a joined PC took every enemy and friend for a player ("net client: ... 0 enemies/friends"), in every level. Their special animations and voices from the host were dropped, they moved and swam by a player's rules, and each one set this player's run and walk speed. Now they are known by their class; only the host takes dead bodies away.
- FIX: a joined player who rides along looked from a standing player's eyes, over the front of the boat (Fort's start: only water). The camera is now at the sitting body's eyes and moves with the vehicle.
- NEW: F1 (outside view) works for a joined player who rides along: around the vehicle, turned with the mouse or stick. Back to first person on getting out.
- FIX: F1 on a joined PC also switched that player's body on the host's PC.
- FIX: a flashbang blinds each joined player on their own PC, for as long as they saw it (the host decides).
- NEW: joined players see the results of the last level (kills, revives, downs) at the start of the next one.
- Tester: `cvar.coop_event=view` (add ` #2` to repeat) = F1 on that PC, then "view:" lines with everybody's seat.

## v1.84 (coop-run298), test build (online co-op: weapon in hand, crash), UNTESTED
- FIX: the joined player had no weapon and no ammo on their screen, and full health all the time: the engine leaves out what it gets for a body that this PC moves itself. Health, armor, weapons, ammo, grenades, fire mode and reloading now come in a message of their own (`MSG_ME`), 20 times a second when something changes.
- FIX: the host crashed when the other player left and their menu looked for games on the network. The host does not answer such questions any more (joining is by address).
- "online: the host answered, loading" / "level loaded" lines on the joining PC: where the time goes.

## v1.83 (coop-run297), test build (online co-op: players and saves are kept), UNTESTED
- NEW, online only: whoever drops out, leaves or restarts the game comes back as the same player: same number, look, weapons, ammo in clip and pocket, health, armor, items. Also in a later level (then with full health), and from a save on another day. Leaving while down is no free revive (20 s wait, 60% health).
- NEW: a player whose connection drops is not hurt and does not bleed out while their place is kept (45 s; over a level load too). Who leaves by hand is gone at once instead of standing there for 45 s. Messages with the player's name: joined, is back, lost the connection, left.
- Each copy of the game has a fixed player key in `coop_player.id`.
- Saves for the whole group: a checkpoint of an online game also keeps who the players on other PCs were. Loading it, also on another day, opens the game to them again.
- After a load or a level change the host's game waits until everybody is back ("Waiting for P2 ..."; START or ENTER goes on, 60 s at most).
- The joined PC comes back by itself when the host quits, restarts or loads another save (it tries for 10 minutes; LEAVE THE GAME stops it).
- ONLINE CO-OP page: CONTINUE goes on from a co-op save.

## v1.82 (coop-run295), test build (online co-op, step 2 and the merged parts), UNTESTED
- NEW, online only: the joined PCs know the team. Who is down, bleeding out, being revived or waiting to come back, with the same bars, markers, countdowns and player numbers as in splitscreen; a downed player's body goes limp on every PC and stands up again; reviving (hold USE) works from any PC; health of teammates on their markers; flashlights; the co-op messages.
- NEW: hits as the host's game decided them: pain, blood on the screen and its direction, killed enemies fall the right way.
- NEW: enemies' special animations and voices (talk, shouts, radio), pickups (taken, hidden, moved, left out by the difficulty), each player's own ammo, clips, key cards, explosives, binoculars, flashlight and heat goggles.
- NEW: binoculars (4x / 8x) and heat goggles on a joined PC, tags on everybody's radar with the red alert; T or BACK twice goes to player 1.
- Contains the online menu (build 292) and the world and story part below.

## Online world and story (branch claude/project-thread-mr76v4, on top of v1.81), UNTESTED
- NEW, online only: the joined PCs show the host's level. Crates and other loose things (place, hidden, removed), doors, lifts, blown up things, water levels, the effects of level events (animations, lights, sounds, music, particles), objectives and the radar goal, level messages and sounds, cutscenes and story videos (a skip by anybody ends a cutscene for everybody), riding along in vehicles, "Press USE" texts. Somebody who joins later, after a checkpoint or in the next level gets it all as it stands.
- Triggers and level scripts run on the host only.

## v1.81, test build (online co-op: joining), UNTESTED
- FIX: the joining PC loaded the level and then stayed in the main menu. Host and client wrote network data in two formats (the engine leaves check bytes out when the game is "multiplayer", which only the client was), so the client could read nothing the host sent. Now both use the same (`CoopNetFormat`).
- FIX: the client's menu closes by itself once its body is there.
- FIX: the host notices when a PC is gone without saying so (20 s without a word), their place is then kept for 45 s; the client notices a lost host the same way and tries again.
- FIX: the host ran at 16 frames a second while its window was not in front: the engine sleeps then. Not any more in an online game (the window's title says "Far Cry online co-op" meanwhile).
- NEW inside: message channels between the PCs for the next steps, connection state for the menu. "net client" lines say how many messages came in and whether the menu is open.

## v1.80 (coop-run288), test build (online co-op, step 1), UNTESTED
- NEW, separate from splitscreen: a co-op game with `coop_online 1` can be joined from another PC (`coop_online_join IP`). The joining player is one of players 2-4. This step: both see each other move and shoot. Off by default; splitscreen is unchanged.
- Test helpers: `coop_online_start LEVEL`, two copies of the game on one PC (`-DEVMODE`, `coop_window "x y"`, the second copy uses `coop_settings_2.cfg` and `coop_tracker_2.log`), "net host" / "net client" lines.

## v1.78 (coop-run286), release candidate
- Ally on 286: scene in Fort (2 players) 19, slots 18, 0 FAIL, no crash. By START and the co-op screen during a real cutscene (Training) and START during a story video (dam.bik): the player waits and comes in after it. Player 1 alone + saving the co-op screen: nobody comes back. The full campaign was not run again on 286 (last: 280 with 4 players, 283 with 3, 284 with 2).
- FIX: when everybody but player 1 had left a running game, the co-op screen showed the number of players chosen last time. Saving any option there brought them all back. Now it shows player 1 alone. (Main menu: still the players from last time.) Found by `scene` in Fort with 2 players on 285: 2 more players came in than before.

## v1.77 (coop-run285), test build
- Ally: scene Treehouse (3 players) 19, Training (4) 19, Fort (2) 18 and 1 FAIL (see v1.78); dropin Fort 26, slots 18, join 4; START during Factory's real opening: 0 FAIL, no crash.
- Nobody comes in while a cutscene or story video plays. START was refused then already (remembered, "joins after this scene"). Two gaps closed:
  - A player put in on the co-op screen (F2) during a cutscene counted as playing at once. Now they wait, with the same text, and come in after it. The console's `coop_join` says "not during a cutscene".
  - Joining opens again only 1 second after a cutscene. Two cutscenes in a row can have a short gap, where a waiting player could have come in.
- A controller taking over a player who lost theirs still works during a cutscene: nobody is added by that.
- Self-test `coop_selftest=scene` (2+ players, any level, about 1.5 minutes): START during, 0.1 s before, in the frame it ends, right after a skip, between two cutscenes, the co-op screen, all controllers at once, normal joining before and after.

## v1.76 (coop-run284)
- Ally on 284: shared in Fort (3 players) 12, Treehouse and Regulator (2 players) 10 each, Factory route (4 players) 29: 0 FAIL. Full campaign with 2 players (runner, god mode): 20 of 20 real ends, 428 PASS, 0 FAIL, 1 FORCED (Regulator step 35, the runner found no way to walk there).
- FIX: two players at one card slot: only the one who came first could use it (the game's trigger knows one user). Now everybody standing there can, with the card the team has.
- FIX: the same for buttons a level switches on later (Treehouse lift and gate, Research and Factory lifts, Carrier, Volcano...): the second player was refused for good, because the mod looked at how the button starts, not at what it is now. A button switched on while somebody already stands there answers them too.
- The second player sees the button's text as well, player 1 included (before: players 2-4, at buttons only).
- Player 1 at a button another player came to first: one press counts once, not again while held, and never while reviving.
- Self-test `coop_selftest=shared` (loaded level, 2+ players, 3 for all cases, open ground): a card slot and a button of the level are lent for it, without their effects, and put back afterwards.

## v1.75 (coop-run283)
- Ally on 283: dropin in Fort with 3 players 29, Training with 4 players 29 and with 2 players 26, slots 18, join 4, mix in Fort with 3 players 19: 0 FAIL.
- Ally on 282: mix Pier 27, Fort (3 players) 19, Rebellion 27, slots 18, dropin Training 25, bodies 23, seats Fort 11, routes Research 17 and Boat 24: 0 FAIL. dropin in Fort with 3 players: 22 PASS, 3 FAIL, all three from one cause (next line).
- FIX: START on a controller that has not played yet joined as player 4 while place 3 was free, because the game kept place 3 for the controller saved there. Now it always gets the lowest free place. Who played before and left gets their own place back while it is free (weapons, buttons, colour). The test then went on with nobody in place 3, which made its next lines fail.
- "PAD 3: press START to join" names no player number for a newcomer: two waiting controllers were promised one each, but the first to press gets it.
- A START that came too late (the last place was taken in the same moment) is answered with "four players are in the game already".
- Self-test `dropin`: the place is checked (lowest free); more controllers than places press START in a scene: one is too late, is forgotten, does not come in by itself when a player leaves, and gets the free place (in the middle) when it presses START again.

## v1.74 (coop-run282)
- Full campaign on 280 (runner, 4 players, god mode): Training to the credits in 55 minutes, 20 of 20 real ends, 428 PASS, 1 FAIL, 0 FORCED, no freeze. The FAIL (Boat step 20) was the test: player 2 had walked over the launcher on the way and had it already. SKIPPED from now on.
- Ally on 280: mix in Pier (both glider cases), pictures 10, respawn 21, seats 7, bodies Training 23 and Pier 38: 0 FAIL but one: "P4 revived by player 1 after that". Player 1 stood on a rock too steep to stand on, beside the body, and both slid down it.
- Reviving on a slope: a body that slides is held still as soon as somebody revives it (before: only once it had slid 1 m; not on lifts and decks), and a revive that has started survives a slide of up to 3 m down (before 2 m).
Found by reading the code again:
- FIX: a player taken out on the co-op screen while down could come back at once with START, a free revive. Now they wait as after holding BACK.
- FIX: START pressed on a fifth controller in a full game stayed remembered if another one had been faster: it joined by itself when somebody left, maybe minutes later.
- Players page: A on a free controller takes the place of a player whose own controller is off, before it adds a player (as START in the game does).
- JOIN BY PRESSING A puts back an icon a controller is carrying. "3 players" after closing the screen is shown in every view.
- Tests: where there is no level ground beside the body, player 1 stands where the body went down or where a player stood at the start; `mix`: leaves by the co-op screen while down; `slots`: A with an off controller.

## v1.73 (coop-run280)
Seen on the pictures of 277:
- FIX: START and BACK had no name in the texts ("Keep holding ? to leave the game", "press ? to join", "Left behind? Tap ?"). Now START / BACK, OPTIONS / SHARE (PlayStation), PLUS (+) / MINUS (-) (Switch), by the player's own controller type.
- FIX: players page: a controller icon carried to a place another one holds was drawn behind that one. Its line "PUT IT HERE / BACK" has a dark strip of its own and names the buttons of that controller.

From the self-tests on 277 (pads Training 3, dropin Fort 25, mix Swamp 22: 0 FAIL; mix Pier 19 PASS, 5 FAIL):
- FIX: going down on a flying glider. The first "floor" below the player was the glider itself, so the place for the revive stayed 64 m up in the air, the body fell away from it, and the revive put them back up there. Now the place is where the body comes to lie (ground or water), the marker follows the body while it falls, and the bleed-out time starts when it lies.
- NEW: a body that fell where no teammate can get to (over 60 m away or 10 m higher or lower) is laid next to the nearest teammate who stands. While all of them fly or swim it waits for the first who lands.
- A revive place without any floor: the ground below, else beside a teammate, never in the air. Player 1 standing up away from the body no longer pulls the team along.
- "Player 1 did not revive P4" in Pier was the test: it put player 1 on the edge of the cliff, and they slid down. The tests look for level ground now.

## v1.72 (coop-run277)
- Ally on 274 (god mode, stand-in controllers): slots 17, dropin in Training 25 (4 players) and 22 (2 players), join 4, controls 12, pages 32, mix in Fort: 0 FAIL. Three FAILs elsewhere, all from how the test was started:
  - dropin in Fort, "their seat is NOT free": player 1 still sat in Zodiac0, where the level starts, and nobody can take a second seat. The test gets everybody out first now.
  - pads in Training and mix in Swamp ("down on a ladder: NOT down"): started while the level's opening scene played, in which nobody goes down or joins. Every self-test waits now until the players can play ("SELFTEST ...: waits").
- Rest of 274: respawn 21, team 25, hint 8, seats in Training 7: 0 FAIL when started after the opening scene.
- Self-test `mix`: hit while flying a glider (a partner, then player 1; Pier, Rebellion), a cutscene while player 1 in a boat revives a swimmer (levels with a boat and deep water).
- Self-test `pictures`: the co-op screen with 4, 3 and 2 players, a controller carrying its icon, the bar while BACK is held, the join lines; each for 4 s and as coop_pic_*.jpg in the game folder.
- Tester: `coop_pad_sim` says when a line waits behind other steps ("test steps: ... waits n s"); `coop_pad_sim=stop` empties the queue.
- A controller that takes over for one that is gone does so at once, in a cutscene too (274: only after the scene).
- FIX: a rider whom a script puts into a game's own seat (driver, gunner) kept the ride as well: the vehicle's gun was put away on every frame.

## v1.71 (coop-run274)
- Joining: START on a controller nobody plays with joins, also when it is pressed in a cutscene, in the pause menu, while a level loads or in the first seconds of a level (before: ignored there). It is remembered and the player joins as soon as it is possible; a line at the top says so. A controller that is plugged in or used shows "PAD 3: press START to join as player 3". With four players: "four players are in the game already".
- Player 1 plays with keyboard and mouse and somebody presses START on controller 1: they join as a new player (before, controller 1 always belonged to player 1 and could not join).
- Leaving (players 2-4): hold BACK 3 s (was 2) with nothing else; a bar shows it, any other button calls it off, and it does not count in menus and cutscenes. A tap still teleports to player 1.
- Leaving in a vehicle or at a mounted gun frees the seat / the gun. Leaving while down: back in after the rest of the respawn wait or 20 s, so it is no free revive. A checkpoint from before a player left no longer brings their empty body back.
- Joining next to a glider pilot: the new player goes to a teammate on the ground.
- Players page: controller icons in the player's colour. Mouse: drag them onto a part of the monitor. Controller: A picks the own icon up, stick or D-pad moves it, A puts it down (swaps), B puts it back, X leaves. LEAVE X per player, APPLY & CLOSE during a game.
- Fixed: after a player in the middle left, the co-op screen brought them back when it closed.
- Co-op messages are shown with one view too.
- Self-tests `dropin` and `slots`.

## v1.70 (coop-run272)
Asked for by Vortex: the features tested against each other. Found by reading the code for every pair that can meet, NOT yet seen in the game:
- FIX: going down on a ladder. The game notices the end of the climb only when the body leaves the ladder, and then puts the weapon into the downed player's hands; until then no weight and no shooting. The same after BACK, a respawn or a level event took someone off a ladder (`LeaveLadder`).
- FIX: a menu or the co-op screen open while a teammate is down: the bleed-out clock ran on, though nobody can revive in a paused game, and they bled out the moment it was closed. Paused time no longer counts, for the respawn wait and the protection after a revive as well (`ShiftDownedClocks`).
- FIX: a cutscene or level event moves player 1 while player 1 is down: they stood up where they had gone down, back in the part of the level the event had just left, and the team stayed there too. Now they are up at the new place and the team follows (`CheckDownedMoved`).
- FIX: a downed player's body could take a weapon or an item it lies on (a swap just begun as well).
- FIX: binoculars stayed up when their user took a mounted gun or began to swim; the game itself allows neither.
- FIX: BACK to a player 1 on a ladder or high in the air put the player into the air beside them. Refused now with a message; T and BACK twice pick a teammate on the ground.
- Respawn after bleeding out: a teammate at a mounted gun counts as a place to come back to (before, with only gunners up, the wait went on).
- Whoever leaves the game at the wheel or at a mounted gun gives the seat free first.
- New self-test `coop_selftest=mix` (about 4 minutes, 2 to 4 players, `coop_fakepad=1`): all of the above plus options changed while somebody is down, a checkpoint and a cutscene in the middle of a revive, the helper going down in the middle of it.

## v1.69 (coop-run269)
- A checkpoint saves nobody with less than 60% health. Swamp and Factory on 267 (real conditions, real ends, 0 FAIL): 4 restarts at one checkpoint each, saved in the middle of a fight with players at 69, 89 and 115 health, so every restart began nearly dead.
- God mode (TEST CHEATS): Valerie can't die from the bomb she arms in Factory either. An explosion next to the bomb kills her by a level event, god mode ignored the "mission failed", and without her the level could not go on (the two FORCED steps in Factory on 267). Without cheats nothing changes: she dies, everybody goes back to the checkpoint.
- Health after a revive 60% (153), before 35% (89). In real-conditions runs on 267 (Fort, Pier, Boat: 92 revives) a rifle hit costs 40 to 43, so 89 was gone after three hits, mostly within seconds of the 2.5 s protection: half of those who went down again did so within 9 s. Also for the respawn after bleeding out and for a checkpoint that gets a downed player up.
- Test driver: aims at the head when the chest is covered. In Fort nobody ever shot at BACKUP_ONE, who sat behind the mounted machine gun 36 m away and caused 17 of the 24 downs: an ordinary enemy of the level.

## v1.68 (coop-run267)
- First real-conditions run (Fort on 266): real end, 71 PASS, but 16 downs and 4 restarts. All 16 from the team's own charge (PlaceableExplo1, reach 20 m, 10 s): the test's route left everybody beside it, player 2 at 18 m. Not the mod. Enemies hit nobody in the whole run: four players with a perfect aim killed each within a second (the same enemies hit the players some hundred times on 246 and 251).
- Test driver: in a fight the players need a second until the first shot and aim as a person with a controller; Fort's route goes into the tunnel once the charge ticks; 3 s before a charge goes off whoever is still in its reach is brought to a teammate outside it; summary line with the hits by enemies and what caused each down.

## v1.67 (coop-run266)
- Test driver: real conditions, `coop_selftest=route:LEVEL:real` (also `route:LEVEL:one:real` = only that level, `route:real`): no god mode, normal ammo, enemy health 100%. The players shoot at enemies within 40 m they can hit, reload, change guns, fetch ammo or another gun (within 40 m) and health; the nearest teammate walks to who is down and holds USE; who bled out with the respawn option on is replaced in the steps until they are back; after a checkpoint restart the route goes on from the step at that checkpoint. Help it needs is counted: ammo from the test when none is near for 15 s, rescuers over 25 m away are moved closer, god mode after 4 restarts at one checkpoint until the next.
- At the end of a level two lines "ROUTE LEVEL: REAL CONDITIONS ..." (tracker and coop_route_results.txt): downs per player, revives, bled out, respawns, restarts, out of ammo, play time, longest stuck, longest step, help from the test.
- Self-test `seats`: the FAILs on 262 were the test. The settings file, read again during the run, put the 25 s / 60 s back, so nobody had bled out yet when the test gave up; and players still sat in the vehicle of the level's start or of the last case. Its settings are kept up now, and everybody gets out before each case.
- `seats` rerun on 262: Training 7 PASS 0 FAIL 2 SKIPPED; Fort 7 PASS 2 FAIL 2 SKIPPED with 4 and with 2 players. Both FAILs: `coop_warp` waits while player 1 sits in a vehicle, so everybody still sat in Zodiac0: the respawned player was put back into it (riders have their hands free), and a seated player can't drive another vehicle.
- Tester `coop_warp`: gets player 1 out of a vehicle after 3 tries instead of waiting for ever.

## v1.66 (coop-run262)
- Ally on 260: respawn self-test Training 21 PASS with 4 and with 2 players, Pier 19 PASS 1 FAIL 1 SKIPPED; checkpoints with player 1 or 2 down saved and loaded, weapons kept. The FAIL and the SKIPPED in Pier: player 1 came back next to player 2, who swam in the sea under the cliff, and the game lets nobody fire while swimming. No other block of shooting was found.
- Whoever comes back is put next to a teammate on dry ground if there is one, and next to a swimmer only when nobody else is up (before: player 1 or the first partner, swimming or not).
- Next to a swimmer: 1.4 m beside them at the surface (`SwimSpot`), before 0.7 m, half inside them, as there is no ground to be found there.
- New self-test `coop_selftest=seats` (about 3 minutes, respawn after 6 s): bled out at a mounted gun, with the whole team in a car and in a boat, and player 1 while player 2 drives; back aboard or beside it, armed, fires.
- Log: "after the load: P2 up, weapon 12 in hand, 4 carried ..." for everybody 6 s after every start, restart and level change.
- Tester `coop_event=lineup`: two pairs face each other 9 m apart, every view shows two teammates and their markers (markers are hidden within 5 m on purpose).
- Self-test `respawn` says when the player swims and judges that by the swum distance.

## v1.65 (coop-run260)
- Asked for by Vortex: option PLAYER MARKERS: ON / OFF on the co-op game page (`coop_markers`, on by default, saved, by controller too; tester `option:markers=0`). Off hides the teammates' tags and the BACK IN countdown; DOWN stays, or nobody would find who needs help. TEXT and TEST CHEATS moved one place down.
- FIX: a checkpoint reached while player 1 was down could not be loaded again (the game does not save limp bodies, a save without player 1 stops it with "player id NOT FOUND"); players 2-4 lost their own weapons the same way. With the 60 s respawn this was likely. Now a checkpoint gets everyone who is down or out up again (`ReviveForSave`); with nobody up nothing is saved.
- Respawn after bleeding out (`BackToTeam`): not next to a teammate who is falling, on a ladder or on a glider (waits, a minute at most); a teammate in a vehicle: beside it and then in (before: placed inside it); after a cutscene next to the team, not where the body lay; switching the option off during the wait no longer sends everyone to the checkpoint, it counts from the next time.
- Self-test `respawn` (about 5 minutes): after the respawn they fire, hurt an enemy, walk, change weapon, go down again and are revived; checkpoint, cutscene, option off and leaving during the wait; everyone but player 1 out at once.
- Self-test `weapons`: the two FAILs in Pier on 257 were the test (another enemy stood in the line of fire and was killed; player 2 had been pushed off the cliff): SKIPPED now.
- All co-op texts in the views (DOWN / OUT, "Hold X to revive", "You bled out - back with the team in 45 s", messages, controller warnings, level results, P1-P4) had a fixed size in pixels, so at 2560x1440 they were tiny, and the centred ones began at the middle. They now grow with the screen, are really centred and shrink only when they would not fit the view.
- Teammate markers: larger; DOWN and BACK IN on a dark plate, fully solid; markers that lie close together no longer print over each other (P2's countdown on 257 lay over P1's and P4's names).

## v1.64 (coop-run257)
- Asked for by Vortex: the option BLED OUT is now called BLED-OUT RESPAWN (1 MIN): ON / OFF, off by default, on the co-op game page right below FRIENDLY FIRE (TEST CHEATS moved to the end of the list). On: who bleeds out comes back next to a teammate after 60 seconds (it was 8; `coop_respawn_time`, an old 8 in the settings file becomes 60 once). Off: everyone goes back to the checkpoint, as before.
- While they wait, teammates see "P2 BACK IN 43 s" instead of a normal marker, their body stays held on slopes, and switching the option off meanwhile brings the checkpoint instead of leaving them out.
- Self-test `respawn` (about 2.5 minutes): the default, the checkpoint with the option off, the 60 seconds for a partner and for player 1.
- New option HEALTH PACKS on the co-op game page (`coop_share_health`, off by default): one pack heals every teammate who is up. Self-test `heal` (part of `team`), tester `option:health=1`.
- Archive start: players 2 and 3 stand 0.3 m further ahead (a thin strip of the red banners was left on 251). Volcano start: players 2 and 4 a little nearer to the middle and turned to the door.
- Route test with fewer than 4 players: `warp` steps of a missing player go to whoever does their other steps (21 FAILs of the 2-player run on 251); a player a cutscene or the rescue took away starts the step again; picking up a weapon they already carry counts as done.
- Route test: Swamp step 30 is optional (only a spoken line of Valerie's; she passes it by when the mod puts her next to player 1), Boat step 1 ends 30 m from the beach.
- Tests only: `weapons` puts a player back where the test began before each weapon (Pier on 251: enemy bullets had pushed player 2 off the cliff into the sea, where nobody can shoot; a swimmer is SKIPPED now); `hint` no longer lays the pickup behind something low, and puts it at the player's feet when they are stopped before it.

## v1.63 (coop-run251)
Found by reading the mod's own code, not seen in a game yet:
- Someone who joins (or comes back with a new body) while the team carries explosives no longer empties the whole team's pockets: their empty hands counted as "used up". That could block a level whose charges were picked up already.
- A player who is down when a cutscene starts no longer counts as bled out because of its length (which sent everyone to the checkpoint); they are up again after it.
- A partner who is dead for real, not down, lay there until everyone was down. Now the team goes back to the checkpoint, as after bleeding out.
- The level moves the team (Swamp, Factory, cutscene ends): a downed partner is brought along and gets up; a partner in a vehicle is brought along when player 1 was taken far away (over 60 m).
- Nothing of a player's old body (limp, revive progress, weapon checks) stays for the new one after leaving, joining or respawning.
- Player 1's teleport also works when all teammates sit in a vehicle: beside it.
- Archive start: players 2 and 3 are turned a little to the middle, so the red banner at the edge of their view is out of it. Volcano start: all four stand in the gap between the two pillars, the outer two turned to the door.
Improvements:
- 2.5 seconds without damage after a revive (`coop_revive_protect`, 0 = off).
- The marker of a downed teammate says how many seconds are left.
- Player 1 on a controller: BACK tapped twice = to the nearest teammate (as the T key).
- Tester: `coop_event=explosives:N`. Self-test hits go through the protection.
Test tools (runs 247 to 249):
- Route runner and simulated controllers: their clock ran up to 1.5 times too fast on a PC that had been on for three days (seen in the campaign run on 246: a lift not waited for in Research, a time limit too short in Boat). The mod itself never used that clock.
- Self-test `hint`: the player has a weapon in hand, and the pickup is laid on level ground they can walk to (on 246 it lay on a roof for player 4, and player 1 stood there with empty hands).
- Route runner: "in it, but no level change" is only said for a player who is there; else how far away they stopped.
- Self-test `weapons`: an enemy killed by someone else between being fetched and the shot is SKIPPED. On 244 in Pier an enemy grenade did that; the test healed the dead body, which then passed for a living enemy nothing can hurt (28 FAILs).

## v1.62 (coop-run246)
- After a revive the mod checks that the player holds their weapon again. Taking it out was tried once only and could fail without a word (on a ladder, or the weapon gone); now it is tried again, else another carried weapon is taken. Log line "Pn after the revive: weapon N in hand". (The "weapon -1" in the BACK UP line of players 2-4 is normal: they take it out a frame later.)
- A limp body that comes to rest half upright against something (head over 0.9 m) gets a push.
- Self-test `bodies`: after every revive the weapon from before must be in hand and must fire. The result says how much lower the body lies.
- Tester: several `coop_event` lines in one save of the settings file all run, one per frame (only the last did); `coop_look=1 P4` or `CoopPlayer4` turns to a teammate, also a downed one.

## v1.61 (coop-run244)
- Downed bodies on a slope: a body that lies and slides is braked first and held only once it hardly moves. On 243 it was held the moment it lay, so one still tumbling down the Pier cliff hung there with its head 1.7 m over the ground. A held body that no longer lies falls on.
- Revive on a steep slope or without a floor (hit while running over the edge of a cliff): the player gets up at the nearest place with a floor to stand on, not on the slope, where they slid down.
- Self-test `bodies`: judges a body once it rests (12 s at most) and says how far the joints have turned since the hit, its speed, awake or asleep, and the height over the ground however far down. "STIFF" = stands in the pose of the hit; "still moves" = SKIPPED.

## v1.60 (coop-run243)
- Downed bodies, second round: a body is never moved any more. Build 242 still put it back when it slid 1.5 m down (on every slope), and that lifted it up again. Now it falls freely; once it lies and slides away from the spot it is held where it lies, in the pose it has. If it fell far (a cliff), the marker, the prompt and the revive use the place where the player went down; the player gets up at whichever of the two places is nearer to the helper.
- Swimmers hit in deep water counted as "hit in the air" and their place went to the sea bed, 11 m below. It stays at the surface; whoever falls into the sea has their place at the surface too.
- The downed marker and the reach for the revive go by the body's middle, not by the entity, which sinks 1 m into the ground with the hips.
- Self-test `bodies`: judges the head's height over the ground under it (a body lying down a steep slope is 1.5 m high and was called standing), every fall starts from the same place, deep water is SKIPPED. The "NO floor under them" after revives on 242 were players swimming in the sea, not a fault.

## v1.59 (coop-run242)
- A downed player's body no longer stays standing in the pose of their last step. The mod's own rescue for bodies that slide away did it: hit while running, on a slope or in a jump, the body counted as "slid away", and putting it back turned all joints back to the walking pose and held it there. Now it is put back in the pose it has, falls on and is held still only once it lies. An ordinary fall no longer counts as sliding, somebody hit in the air falls to the floor below, and on a lift the body stays with the lift.
- Safety check for the same: a downed body that is not limp, or that stands without moving, is made limp or pushed over (log lines "body is not limp", "body still stands").
- The player gets up where they went down, or on the floor under the body when it lies further away.
- Two downed players close together: the prompt shows the one you look at, else the nearest, and USE revives only that one (before, player 3 came first and both could be revived at once). Two helpers at one body both see the prompt.
- Self-test `bodies`: every player goes down standing, running, crouched, in a jump and with the body shoved away, then all but the first at once.
- Self-test `weapons`: on 239 the 31 (Training) and 11 (Pier) FAILs had one enemy each that the level itself makes invulnerable (REINF_ONE3, Merc_Cover.MercCover_M4_72; player 1's rocket didn't hurt it either). Such enemies are taken last and made vulnerable for the test.
- New button PLAYERS CONTROLS at the top right of the co-op screen, below PLAYERS SETTINGS: opens the page where each player changes their buttons. With a controller: LB. Leaving the page (BACK, ESC, B, START) goes back to the screen it was opened from. The way through PLAYERS SETTINGS > CONTROLS stays. Self-test `pages` covers it.

## v1.58 (coop-run239)
- Fullscreen: the game no longer loses the display twice at every start. To get the mouse and keyboard at start, the mod told the game's window "you are inactive, you are active again"; in fullscreen Direct3D listens too, gives up the display and minimizes the game. In a window nothing changes, in fullscreen the game is only brought to the front. The same when the display was lost: "active" first, the full round only on the second try. (This start-up loss is the mod's own. The one on Pier came long after it and its cause is still open.)
- Swimming in shallow water: a player with a floor within 1.47 m under the water stands up after half a second (at once after a teleport) and can shoot; before, only from 0.45 m of water on, and only once: with a teammate or a mutant in the way in that moment the player went on swimming (player 4 in Cooler on build 237).
- Self-test `weapons`: a living enemy for every weapon (on 237 the first one died, was given health again and counted as alive), damage measured from 255 health, the sniper rifle is fired through its scope.
- Route Control: player 3 presses the lift button before the team is brought there. On build 233 the press did not reach the trigger (1 m wide), probably with a teammate standing on it. The runner now logs who stands in the way.

## v1.57 (coop-run237)
- Freeze seen on build 233 (Pier, 14 seconds in, no new picture for 10 minutes): in fullscreen Windows had taken the display away, and the renderer waited for it in an endless loop that only read the messages of the game's own window. Now the loop reads all of the game's messages, and while the game is in front it makes its window active again, then minimizes it and brings it back, until the picture returns. Alt-tab to another program is left alone. Log lines "display: ..."; tester `coop_event=displaylost:N`.
- In that loop the screen's gamma was sent to Windows without a pause. It now goes through a helper thread, the same setting once a second at most, and a call that hangs does not stop the game. Tester: `coop_event=gammahang:N`.

## v1.56 (coop-run236)
- First guard for the same freeze: only the gamma part.
- Cooler, after the flood: a player put from deep water into the flooded rooms (BACK/T to a teammate, a level move, a respawn) no longer keeps swimming on the floor, unable to fire. The game lets a swimmer stand up only below 0.45 m of water, and that whole floor is about 0.9 m under it; for 3 seconds after a jump the 1.5 m of a standing player count. This is why players 2 and 3 fired for 75 seconds at two mutants on build 230 without one shot leaving the gun.
- Self-test `weapons` judges its shots: on build 233 its checks went to the wrong handler and it ended with 0 results. Any self-test that judges nothing now ends with a FAIL. The clip is filled before each shot, which 233 did not do either.
- Route runner: the "does not hurt" lines also give the wanted and the real view direction, the camera shake, the stance and the angle limits.

## v1.55 (coop-run233)
- The gun of a vehicle no longer ends up in anybody's hands. With nobody armed (Training) and one player at the wheel of the buggy, the others were given that player's "weapon", the buggy's gun, and carried it on foot from level to level to the end of the campaign; a player whose level ended in a vehicle could take it along too. Only weapons a person can hold are copied and taken along now, and one still carried on foot (from an older save) is taken away.
- Self-test `coop_selftest=weapons`: every player fires every weapon at an enemy held in front of them, and the enemy must be hurt.
- Route runner: a player without any gun gets one before a kill step, and the result says so.

## v1.54 (coop-run232, test tools only)
- Route runner: when an enemy is not hurt for 5 seconds, the tracker says what the gun points at and what is on the straight line to the enemy, and the player goes to a place from which a shot arrives. On build 230 players 2 and 3 fired 75 seconds each at two mutants in Cooler without one hit, while the mutants clawed at player 2; on 216 the same two died from the same players' shots. Cause open until this has run once.
- Routes: Boat (one player walks over all three explosives), Dam (step 9), Treehouse (step 11).
- Self-test `ff`: everybody is whole again before every hit. On build 229 the friendly fire ON hits of player 1's round added up on the others and put them down, so their rounds were skipped; nothing got through with friendly fire off. New: a real hand grenade of every player.
- Tracker: "P1 threw a grenade (rock)" names what was thrown; Training starts with rocks, which don't explode.

## v1.53 (test build, coop-run230)
- Swamp, armoury: Valerie comes to the forklift however far behind she is. The level calls her once, and she only hears it within 100 m. On build 227 she was 112 m behind, was never called, and fought on for minutes at the wrong side of the building while the team stood before a door only she opens. The call now counts until she has heard it: she comes as soon as she is within 100 m, after 45 seconds from anywhere. The help of v1.51 (put next to a player when she finds no way) starts from there; on 227 it never could, because it waits for her to be on her way to the vehicle.

## v1.52 (test build, coop-run229)
- Binoculars and the flashlight picked up by players 2-4 leave the ground again and set off their level event. Since v1.38 the item was handed over in the middle of the game's own pickup step, which then took the player for somebody who had it already: the item stayed lying and its event never fired (Training: the new objective "go to the camp" never came and the trigger after it stayed off; Fort and Steam: the event at the flashlight).
- Route runner: shoots Carrier's two chains instead of firing their event, aims at the middle of the body (small mutants), walks to the floor below a marker that hangs high, calls a level that ends during its last waits a real end. Routes of Carrier, Fort (ends at the satellite dish, 3.8 s after the trigger, as in the original), Pier, Treehouse and Steam corrected.

## v1.51 (test build, coop-run227)
- Swamp can no longer get stuck at the armoury when the team is faster than Valerie: called to the forklift while she was still fighting far behind, she ran to a side of the building with no way in and stood there for good (build 223). Standing still for 12 seconds on the way to a vehicle, she is put next to the player closest to it and gets in; a trigger meant for her alone counts when she is put inside it.
- Valerie, following, no longer stays in cover because a teammate fights somewhere far from her, and carries on when player 1 is far ahead.
- Tester: `cvar.NAME=VALUE` wins over the plain line of the same setting in coop_settings.cfg.

## v1.50 (test build)
- Friendly fire off now also covers player 1's rockets, launched and hand grenades. v1.49 gave these blasts an owner for players 2-4 only: player 1's rocket still took 74 health from player 2. Player 1's blasts count for kills and hits too.
- Self-test `coop_selftest=ff` (also part of `team`): every player's blasts and bullets against every other, with friendly fire off and on; an enemy's blast must hurt either way.
- Route runner: the route runner keeps god mode and endless ammo on for the whole run and leaves the damage as in a real game. Up to now every reading of coop_settings.cfg switched its cheats off again, so all runs so far were played with normal damage and normal ammo: on River (build 222) player 2 emptied the MP5 on Crowe, who takes a quarter of the damage, and stood in front of the next three guards with an empty gun. An empty gun is now swapped for the next one, and a forced kill names weapon, clip and spare ammo.
- `route:boat #2` repeats Boat (the tag was read as part of the level's name).

## v1.49 (test build, coop-run223)
- Rockets and launched grenades belong to the player who fired them. The 1.4 game scripts name only the shooter's number, which our DLL did not read, so these blasts belonged to nobody: kills by them did not count, teammates were hurt with friendly fire off, and they did half the damage to enemies that a player's hit does. Hand grenades no longer need a guess whose they were.
- A rocket counts on a helicopter also when its shooter changed to the machete while it flew.
- Boat on build 220: the rockets were not lost, about six hit the helicopter (damage 20 of the 30 at which it backs off), nothing in the log said so.
- Tracker: clip and spare ammo after a weapon is taken or swapped. Route runner: takes a gun for the helicopter too (on build 221 it swung a machete at it for four minutes, so the bullets without a launcher were never tested); `NAME kill@N` works on a helicopter with a machete in hand.

## v1.48 (test build, coop-run222)
- Tracker: everything a co-op player launches is followed ("shot:" lines): left from where, where it is a moment later, where it went off, or why nothing left the launcher (clip, reload, fire state). On build 220 player 2 pulled the trigger of the rocket launcher for four minutes on Boat and no rocket came near anything; the cause is not known yet.
- Route runner: takes a gun with bullets in hand before it shoots people. On build 220 River's guards stood unharmed because players 3 and 4 carried their machete and player 2 the launcher over from Boat.

## v1.47 (test build, coop-run221)
- Boat can always be finished: when nobody has a rocket launcher with rockets, bullets do ten times their damage to the last helicopter. The only launcher on the ship is gone after the blast.
- Route runner: a weapon counts as picked up only when the player carries it (with full slots only its ammo was taken); Boat's landing place and the front of the ship corrected.

## v1.46 (test build, coop-run220)
- Valerie leading the way no longer stops for good when a teammate stands in a narrow place on it (build 218, Swamp: 160 seconds, the level could not go on). After 8 seconds she is sent on again, after 16 she is put next to the player closest to the point she walks to.
- Players 2-4 are not put into a level before player 1 has a place in it, and one left at the map's corner (0 0) is put next to the team (Boat start on build 219).

## v1.45 (test build, coop-run219)
- Test tools only: enemy helicopters can be shot down by the route runner (`kill P2 Gunship0 with=RL`), `NAME kill@N` works on them, the test damage counts against them, and the tracker says who hit one and how much is left. On build 216 Boat's helicopter was never dead: the tester refused it ("not a character"), so the level rightly did not end.
- Route runner: a weapon is swapped for one lying there when the slots are full; Boat takes the rocket launcher, goes to the front of the ship and shoots.

## v1.44 (test build, coop-run218)
- Valerie following player 1 who has no way to them and stands still far behind is asked to follow again after 10 seconds and put behind player 1 after 25, if nobody fights.
- Route runner: the floor of a high trigger is found; Swamp's end goes through the armoury with Valerie.

## v1.43 (test build)
- The lever fix of v1.42 now also covers buttons the level turns on later (Factory: the lift
  button beside the forklift).
- A player without weapons who is given a teammate's keeps the armor they picked up.
- Route runner, Factory: a player guards Valerie while she arms the bomb (nobody did on build
  212, an explosion killed her there and the rest of the level could only be forced).

## v1.42 (test build, coop-run215)
- Enemies, mutants and Valerie wake up when a player first sees them, as in the game. They
  woke up when a partner was within 80 m, fought each other behind closed doors, and Cooler
  ended by itself because Valerie shot the last two mutants before anybody got there.
- USE at a lever, button or card slot works it, also with a vehicle standing near it (on
  Regulator a partner got onto the forklift 4 m away instead).
- Valerie leading (Swamp stairs, Factory chamber): a teammate walking through the first of
  two triggers after another player had passed the second sent her back to the point before
  for good, and the mission could not go on.
- Swamp: a player at the computer before Valerie arrived with the car used up the trigger
  that makes her come in; she does now once she is there.
- Route runner: `wait P1 Valerie ...` (a player stays with her and keeps the fighting enemies
  away, as she follows player 1 and waits for somebody near when she leads), corrected Swamp
  and Factory steps, goes closer when shots miss.
- Route runner: stands inside a trigger's own box, shoots who blocks the way, says how each
  level ended (real end / by itself before the last step / forced), corrected steps.

## v1.41 (test tools only, nothing changes for players)
- Route runner (`coop_selftest=route`): the players walk, press USE, pick things up, shoot and drive by themselves, step by step through a level, partners doing most steps, then on to the next level. PASS / FAIL / FORCED / SKIPPED per step in coop_tracker.log and coop_route_results.txt. Steps of all 20 levels are built in; a `coop_route_LEVEL.txt` in the game folder replaces them.
- Single steps: `coop_event=walk:N TARGET`, `coop_event=do:N use|pick|kill|drive TARGET`.
- Tracker: every 10 s frames per second (average, slowest frame) and each walking player's real speed; which trigger answered a USE press ("nothing usable" was misleading: levers are triggers and look at the button by themselves); which door or lift a lever or scene moved; key card slots unlocked.

## v1.40 (test build)
- A player who leaves and joins again in the same level gets a teammate's weapons, not
  their own from the start of the level with full ammo again.
- Co-op game page during a game: RT goes to NEW CO-OP GAME instead of starting it at once
  (a trigger touched by accident ended the running game). A starts it.
- Menu buttons hidden after MAIN MENU are only shown again if the menu still has them.
- Self-tests for the tester: `coop_selftest=ammo`, `hud`, `gun`, `pads`, `join`, and
  `team` for all five (CLAUDE.md).

## v1.39 (test build)
- Ammo and grenades a player picks up go to every teammate too, up to what they can
  carry. Off: co-op game page, AMMO PICKUPS: OWN (`coop_share_ammo 0`). Not from a
  weapon a player dropped; health and armor stay with who takes them.
- Kills, revives and downs of each player in the last level are shown for 12 seconds
  at the start of the next one (`coop_stats 0` turns it off).
- A player whose controller is gone (empty battery) can go on with another one: START on
  a controller nobody plays with takes the player over. Before, a new player joined.
- Going down at a mounted gun: the gun lets the player go. It held on to a downed gunner
  and put the body back behind the gun every frame. BACK, T and the level's own moves
  work from a mounted gun too.
- A little less work per frame: the per-view HUD values are kept by one script function
  (before, 8 script texts were compiled every frame with 4 players).

## v1.38 (test build)
- Binoculars, flashlight and heat goggles go to the whole team when anybody picks them
  up. A partner who picked them up used the item up and got nothing (only player 1's
  client was told), and player 1's pickup never reached the others in that level.
- After a long jump (a level's own move, BACK, T, a tester warp) a player stays in place
  until the ground there is solid, 2 seconds at most. If there is no ground at all they
  go to the nearest floor within 12 m. The team follows player 1 after that, not before.
- A player who fell out of the level is put back after 1.2 s (0.8 s before), never
  while the game still waits for the ground.
- Tracker: "team gear:", "kept in place for", "no ground at all: moved to the nearest floor".

## v1.37 (test build)
- The whole co-op screen works with a controller. Co-op game page: D-pad or left stick
  goes from button to button, A presses it (the options and LOAD CO-OP SAVE needed the
  mouse before). RB opens the players settings and from there the controls, LB goes back.
  A line at the bottom of each page says what the buttons do.
- UP / DOWN on the co-op game page no longer changes the look speed unseen, and X or A
  there no longer removes or adds a player.
- Tester: `coop_event=load`, `load:2`, `load:NAME` (as the pause menu's LOAD),
  `coop_event=option:NAME[=VALUE]` (an option of the co-op game page as if chosen there),
  `coop_selftest=pages` (every item of the co-op pages with a simulated controller).

## v1.36 (test build)
- Valerie (Swamp, Factory) no longer stays in cover for good after a fight. The game
  sends her on only when an enemy dies within 30 m of her or one she knows of does; an
  enemy killed farther away, lost from sight or only heard left her there. Now she
  carries on when nobody has fought for 15 seconds and a player is near (40 seconds
  while she still aims at a living enemy). An enemy aiming at her or a player keeps her
  in the fight as before.
- Tracker: "Valerie stays in ...: target, reason" every 10 s, "Valerie: nobody fights
  any more, she carries on".

## v1.35 (test build)
- New option on the co-op game page, BLED OUT: CHECKPOINT (as before) or BACK WITH TEAM:
  a player who bleeds out comes back next to a teammate after 8 seconds
  (`coop_respawn_time`). When everybody is down it is the checkpoint either way.
- New option CO-OP TEXT: NORMAL or LARGE, for the messages, revive texts and teammate markers.
- Teammate markers show a small health bar when the teammate is hurt, and over a downed
  one the time left to reach them (green while being revived). They now have the
  colours of the players screen.
- The revive text names the player's own button (their controller, their controls page).
- "Controller N is not connected" in the view of a player whose controller went away.
- Loading a save or a level forgets everything of the level before: a restart that was
  due at that moment no longer keeps players 2-4 from spawning, nobody stays "riding"
  in a boat that is gone, tags, timers and binoculars start clean.
- Rumble ends in time also when the game pauses, loads or a cutscene starts.
- No checkpoint to go back to (saves deleted, disk full): the level starts again.
- The settings file keeps the revive, bleed-out and respawn times; values that are
  missing, no number or far off are replaced by ones that work.
- A broken angle from the physics can no longer keep the mod in an endless loop.
- Tracker: when the game stands still for 10 seconds, "freeze:" lines say what it was
  doing, which windows are open and where the main thread is; errors get an "error" line.

## v1.34 (test build)
- Carrier: a player's shot within 0.6 m of a chain that holds the boat cuts it, also with
  a railing or the edge of the deck just in front of it. Explosions near a chain cut it too.
- Carrier: a team already in the boat when the level reaches "find the boat" can drive
  straight to the end, without getting in a second time.
- Tracker: every shot within 2.5 m of a chain with its distance and what is in the way.
- Tracker: "pickup event: NAME ... reaches ..." when explosives or a mission item fire
  their level event, with everything it sets off.

## v1.33 (test build)
- Getting into a boat that lies against a hull or a pier no longer throws the player
  out again at once (Carrier, the boat for the ending). The game puts anybody in a boat
  out whose body touches something; now only after the boat was clear of it once, and
  for a touch of more than a second.
- The chains that hold Carrier's boat are easier to hit: a player's shot that passes
  within 0.3 m of a chain cuts it.
- With the split views on, the mod no longer loads the ground around every player itself
  (the engine does it per view).
- Tracker: every way out of a seat with the reason, chains cut and by whom, light
  settings in the F7 snapshot.

## v1.32 (test build)
- Player 2, 3 or 4 picking up explosives or a mission item (Swamp, Catacombs, Treehouse,
  Boat, Training) now does what it does for player 1: the level goes on, the item is
  gone and the text is shown. Before, the game's script stopped half way with an error
  (a function missing in the co-op stand-in): the level event never came.
- The same error was why the countdown of a charge a teammate planted stood still.
  The game counts it down by itself now; the co-op fallback stays as a safety net.
- Tracker: "pickup: the game's own pickup step fails: ..." if a pickup script ever errors.

## v1.31 (test build)
- Valerie dying always takes the whole team back to the checkpoint, also when player 1
  is down. With the test cheats on she takes no damage from enemies.
- Valerie leading the way (Swamp, Factory) also goes on when player 2, 3 or 4 comes close.
- After the level moves player 1, teammates who are near but on another floor or in
  another room are brought along too (Factory: two players above the ceiling).
- Tester (cheats on): "near trigger NAME: ... switched off / not in its area, which is
  x a..b, y c..d" once per player and trigger.

## v1.30 (test build)
- A player who gets out of the level (through a wall, a bad place) and falls below
  the terrain with nothing under them is put next to the closest teammate after
  about a second, without fall damage; with nobody up, where they last stood.
  Tracker: "Pn fell out of the level at ...".
- The engine makes floors and walls solid only near a camera that is drawn. They are
  now kept solid around every player, also while only one view is shown.
- Tester: `coop_event=NAME hit@N` = one shot of player N at a thing (chains).

## v1.29 (test build)
- Where the level script moves player 1 only a few metres (Swamp: the talks with Val
  at the outpost, the computer and the control center; Factory: the vaccine), the team
  is brought along, right after the cutscene and out of a vehicle too. Before, only
  jumps of more than 25 m did that. Tracker: "level event NAME: player 1 moved n m".
- Swamp heals player 1 at one point: teammates who are up are healed too. Research:
  the lift's start shakes every player's view.
- A partner left behind (another floor or over 100 m from player 1 for 30 s) is told
  in their own view that BACK brings them to player 1, at most every 5 minutes.
- Tester: `coop_event=Mission NAME` runs the level script's Event_NAME.

## v1.28 (test build)
- Reviving from a vehicle: a player who went down in a boat or car is put beside
  it, and USE took the others out of it, just about out of reach, so the revive
  ended at once (Fort Zodiac on the beach, b191). From any seat USE now revives
  within 7 m, without getting out, and a revive that has started allows 2 m more.
  Tracker: "P2 stopped reviving P1 at n%: button let go / out of reach".
- After a co-op campaign's credits the main menu starts on SPLITSCREEN CO-OP
  (it started on Singleplayer, where A would have led the team).

## v1.27 (test build)
- Story videos play again (Factory, Dam, Pier, Bunker, Regulator, River, Volcano):
  the MOD SDK is built without a video player, so the mod skipped all of them. The
  mod now uses the game's own player (Bin32\binkw32.dll). Hold A 0.8 s on any
  controller to skip a video or the credits (ESC / space bar as before). The logos
  at the game's start stay out.
- Crash at the end of Volcano: without its video the game was closed in the middle
  of the last cutscene. The end now waits for the end of the frame, stops running
  cutscenes, takes the partners out and starts the credits, then the main menu.
- The pause menu no longer opens by itself where a video cannot be played.
- Tester: `levelend:real` on Volcano = last video + credits, `levelend:video:NAME.bik`
  plays one video, "story video:" and "videos:" lines in the tracker.
- After a checkpoint load a partner far from the team (more than 12 m) is put next
  to it; a limp body stood up where that player had last gone down before the load.
- Down in deep water: the body stays at the surface and can be revived from a boat
  or by a swimmer within 9 m; revived from a boat, players 2-4 get into it. The
  "get out" text is hidden while USE revives.
- Leaving the map: a player who walked out while a teammate was still outside
  was missed; checked once a second now.

## v1.26 (test build)
- Partners who got a copy of a teammate's weapons kept the level's start weapons
  as well (7 in b186). Past 4 the game takes no pickup and no swap. The copy now
  replaces them, and at most 4 weapons go along to the next level.
- Every trigger that ends its level directly also works for a player already
  standing in it when the level turns it on (Catacombs after the explosion).
- Tracker log: "hit: P2 hit NAME: ..., health a -> b", "KILL: NAME killed by P2",
  "watch Valerie: place, health, behaviour, lead point, closest player".
- Tester: `coop_event "NAME kill@N"` kills a character as player N through their
  own damage handler (not while the level keeps them invulnerable); `"NAME watch"`
  logs any character like Valerie. An Enter on a trigger that is switched off is
  no longer logged as fired. A failed `look` puts the view back to where it aimed
  (it left player 1 looking at the floor).

## v1.25 (test build)
- Next level: every player keeps their own weapons, ammo and armor (players 2-4
  got a copy of player 1's). A level ended by player 2-4 saved that player's
  weapons as player 1's; fixed. Downed players are stood up first, and a weapon
  put away while riding or down is the one in hand again. Factory -> Dam still
  takes the weapons away, as in single player.
- What a level does when players 2-4 set something off (messages, moves for a
  cutscene, mission finished) now runs for player 1, as in single player; the
  partner was moved instead of player 1.
- Cutscenes: a cutscene set off by a partner hides and shows player 1 again
  (it hid the partner and could leave them without physics); nobody takes
  damage meanwhile; downed players are back up afterwards; if it moved player 1
  the team is brought along (before only for 25 m and more); hold A on any
  player's controller for 0.8 s to skip it (space bar in the game).
- Leaving the map (Archive, Boat, Catacombs): a player on foot who wanders out
  comes back to the closest teammate instead of sending everybody to the
  checkpoint. With no teammate inside, or in a vehicle, as in single player.
- The levels blow up leftover boats and spare the one player 1 drives: any boat
  with a player in it is spared now.
- Triggers: a player who left while a trigger was switched off counted as inside
  for good. Pier, Steam and Carrier ends: a player already standing in the end
  trigger when it is switched on ends the level (they had to walk out and in).
- Catacombs charge: the reason the game's own countdown step fails is written
  to coop_tracker.log.
- Level list in the real campaign order (Bunker, Steam, Regulator, Control,
  Rebellion after Treehouse; Catacombs and River before Swamp; Factory before
  Dam); "mangrove", which does not exist, is gone. Tester `levelend` follows the
  same order, `levelend:real` runs the level's own ending.
- Tester: a `cvar.coop_event=` line runs once and not again in every new level;
  add ` #2`, ` #3` to run the same one again.
- Tester: `coop_event "Name Event@2"` fires an event as player 2; `levelend`
  saves the weapons as a real level end does.

## v1.24 (test build)
- The game's own menus work with a controller, also before a co-op game
  starts (main menu, pause, options, load/save, dialogs): left stick moves a
  cursor (faster the further you push), D-pad jumps to the next button in that
  direction, A = click (hold = drag), B = ESC / back, right stick = scroll
  wheel, START in a running game closes the pause menu. Any connected pad.
- Tagged enemies are red on the radar from the start (also the game's own tags with one player), and bigger (16 instead of 10 px, edge arrow 8 instead of 5), so they stand out from the player and teammate dots in a small view.
- Menu pad fixes: the D-pad only lands on real clickable things (buttons, check boxes, combo/list boxes, links with a click handler), the first press from nothing picks the first button from the top (DOWN/RIGHT) or the last (UP/LEFT); B works on pages whose name field had the focus; only player 1's START closes the pause menu, every pad can steer an open menu. Stick pushes are logged ("pad menu: stick ...").
- B no longer sends ESC (the options page and the quit dialog ignore it): it clicks the screen's own back button (No, Cancel, Back, Close, Return = back into the game, Main Menu link); ESC only when none is on show. The log lists the buttons then.
- Self-test `cvar.coop_selftest=menu` (main menu or pause menu up, never starts a game, never presses A on a setting; log "SELFTEST menu").
- One player in a co-op game: binoculars tag at once, as with 2-4 players. The
  game's own tracker needs a second of unbroken sight of the head of an enemy
  that stands still (one moving gets tagged at once), so some were missed; the
  co-op scan now runs along with it.
- Tag self-test with one player: a tag made in the first moment after raising the
  binoculars was taken for an old one and reported as a miss. Fixed.
- Buttons pressed in a menu are hidden from the game until let go, so closing
  a menu with A does not jump.

## v1.23 (test build)
- Hold the weapon button (Y / Triangle) for 0.6 s to drop the weapon in hand
  (`coop_drop_hold` changes the time). A short tap still takes the next weapon,
  now on release, so a hold does not also switch. Only with more than one
  weapon, not while downed or in a vehicle.
- Per-player controls page: players settings > CONTROLS. Each player has
  their own tab with a controller picture and a list of 14 actions (fire, aim,
  grenade, jump, crouch, reload, use, weapon, flashlight, next grenade,
  binoculars, heat goggles, sprint, fire mode). Pick an action (D-pad up/down
  and A, or click), press the new button on the pad, done. A button already in
  use swaps with the action that had it. X = default for that action,
  Y = all defaults. START and BACK stay fixed.
- The picture follows the pad: Xbox, PlayStation (Cross/Circle/Square/Triangle,
  L1/R1/L2/R2/L3/R3) or Switch names. XInput cannot tell the brand, so the
  start picture follows the connected pads (Sony / Nintendo, else Xbox) and the
  player's own choice (LB/RB or the PAD button) wins. Textures in Textures/Coop
  (`pad_xbox.dds`, `pad_ps.dds`, `pad_switch.dds`, `pad_glow.dds`).
- Saved per player in coop_settings.cfg: `coop_pN_binds`, `coop_pN_padtype`.
- Weapon swap: with 4 weapons, stand on a new one and hold the weapon button:
  the new weapon is taken right away, without stepping off and on, and the
  dropped one stays down until you have stepped away from it. Same for the
  keyboard's drop key.
- Controller players see their own button in pickup and use hints
  ("Hold Y: swap Falcon for M4", "Press X ...") instead of the keyboard key.
  Every player sees the swap hint for as long as they stand at the weapon.
- Binoculars: any visible part of an enemy counts (chest, head, legs), not only the chest.
- Binoculars tagging fixes: foliage no longer blocks the sight test (walls,
  crates and terrain still do), "Player N: enemy tagged" / "already tagged" on
  screen, binoculars and goggles are lowered on every level load or checkpoint.
- Drop-in with the console (`coop_join N`) takes controller N when none is saved.

Developer tools (not on by default): `coop_pad_sim`, `coop_ctl_open`, `coop_look`,
`coop_tag_debug`, `coop_selftest` (tag, drop, binds, sight); see CLAUDE.md.

## v1.22 (test build)
- Binoculars tag enemies again in a co-op game. The game's binoculars mark the
  enemies you look at on the radar; the co-op binoculars (one per view) skipped
  that. Now an enemy near the middle of any player's binoculars, in sight and
  within 400 m, is tagged for the whole team: it shows on every player's radar
  until it dies (red; before v1.24 green until it was after a player). Tracker: "binoculars
  tagged ...".
- A tagged enemy that dies now leaves every radar at once, even if nobody is
  using binoculars.
- Every controller moving player 1: the game was getting the controllers as
  mouse and keyboard from Steam Input, which hides them from the mod (no code
  change since the last working build). The players screen now says under the
  monitor how many controllers answer and how to turn Steam Input off for Far
  Cry, in red when there are fewer controllers than players. The tracker logs
  the count ("players screen: N controller(s) answer ...").

## v1.21 (test build)
- Charge countdown text shortened to "Charge: N s" (the long text ran under the
  PDA icon, "1 seconds") and the first step comes about 1 s after planting.

## v1.20 (test build)
- Planted charges: the countdown shows as a HUD message ("Explosive: N seconds
  left"); the game's own text call showed nothing (b150).
- River start: P4 beside player 1 (the place behind had a wall 1.05 m from the
  camera and the spawn check moved them there anyway).

## v1.19 (test build)
- River start: players 2-4 stand behind player 1 inside the tunnel (P4 started
  inside the tunnel's left wall); the wall strip is a known bad spot.
- Planted charges: when the co-op code runs a stalled countdown it also shows
  the "N seconds left" text (player 1's view) and plays the tick.

## v1.18 (test build)
- Co-op game page: ENEMY HEALTH shows the value in effect for 3-4 players too
  (the setting is for 2 players, +25% per extra player: "200% (250% FOR 4)").

## v1.17 (test build)
- Planted charges: a charge whose countdown does not move for 1.5 s (b147
  Catacombs: planted by player 2, never exploded) is counted down by the co-op
  code (the game's own countdown step, or the same steps if that fails) and
  explodes. Tracker: "countdown stalled: ...".

## v1.16 (test build)
- Planted charges (Catacombs): the tracker says who placed a charge, its
  countdown and when it explodes. A partner's countdown text ("N seconds
  left") shows in player 1's view instead of nowhere (partners have no
  server slot for the message).

## v1.15 (test build)
- Level starts where everyone is unarmed (Dam, captured): the first gun any
  player picks up is copied to the others (one M3 at the start, the next guns
  125 m away).
- Volcano start: player 1 joins the others on the open floor by the door
  instead of standing 7 m back among the pillars.

## v1.14 (test build)
- Level start: a partner whose only fault is standing in player 1's view never
  jumps 7 m ahead any more (b144 Rebellion and Control). Right in front of player
  1's crosshair they take a short step sideways (0.8-1.1 m) if it is clear,
  otherwise they stay where they spawned.
- Archive start: P4 now stands behind player 1 on the left (645.4 1033.25); the
  wall strip at x 646 is a known bad spot.

## v1.13 (test build)
- Archive start: P4 stands behind player 1 at x 646 (the left side has a wall,
  the right a pillar with no collision, now a known bad spot).
- Level start: a partner right in front of player 1 (Control's pipe) still goes
  well ahead; only one beside player 1 stays there.

## v1.12 (test build)
- Level start: a player whose only fault is standing in player 1's view stays
  beside player 1 when the only other free place is well ahead (Rebellion: P4
  went 7 m ahead of the others).
- Archive start: fixed places for players 2-4 (a pillar covered half of P4's
  view).

## v1.11 (test build)
- Tracker: a weapon pickup that a player 2-4 touches but does not take says why
  (already has that weapon and the ammo is full, slots full, in a vehicle, or
  the game refused the interaction).

## v1.10 (test build)
- A player who starts a level with no weapons while a teammate has some gets
  the teammate's weapons a few seconds in (a partner picked up Training's first
  gun, so player 1 started Carrier unarmed).

## v1.09 (test build)
- Truck: the co-op seat picker (USE next to a vehicle a teammate drives) also
  skips seats whose sitting pose is in use (P3 and P4 both got the right-hand
  bench pose and sat in one spot); with none left they ride along on the back.

## v1.08 (test build)
- Glider copies are also held upright: on Rebellion's slope a held copy tipped
  over (28-37 degrees) and the game refused it as a "flipped" vehicle.
- Vehicle seats: when every free seat's sitting pose is already used by a
  player, a co-op player rides along on the vehicle instead of taking a game
  seat inside another player's body.
- Tracker: each game seat taken (helper, pose) and where each player's view in a
  vehicle comes from.

## v1.07 (test build)
- Truck (Bigtrack) passengers: a seat with no eye point of its own is seen from
  above its seat (a passenger saw from the driver's place), and players get free
  seats whose sitting pose is not taken yet (two riders on the right bench sat in
  one spot: those seats share one pose).
- Glider copies held in place no longer go to sleep: a sleeping glider gets no
  contact, so player 1's USE on Rebellion's last copy did nothing.

## v1.06 (test build)
- Several players in one vehicle's game seats (Humvee, truck passengers): each
  sees from their own seat. The vehicle has one camera, placed at the eye of
  whoever got in last, so every passenger's view was the same.
- Patrol boat: the right-side rider sits 0.4 m further in (legs hung over the
  side on Pier's Boat4).
- Rebellion / Pier gliders: our copies stay where they were put until someone
  flies them (an unused copy slid off the cliff, so the last player had none).
- Teammate markers: the text sits on its marker in every view (it was drawn at
  twice the place), no marker for teammates within 5 m or in the same vehicle,
  and a downed teammate straight behind shows at the bottom of the view.

## v1.05 (test build)
- Boat riders on the left side sat over the water (Vortex, build 135; the Ally's
  top-down shots: the sitting pose draws the body about 0.5 m left of the seat
  point). Left-side seats move 0.55 m in; at -0.25 the rider sits on the tube.
- Teammate markers in each view (as Halo's co-op nav points): P2 / P3 ... over
  each teammate in their colour with the distance from 10 m, faded up close; a
  downed teammate shows a pulsing red "P2 DOWN 23m" that stays on the view's edge
  when they are out of sight. Setting coop_markers (1 on, 0 off).

## v1.04 (test build)
- Revive after going down in a vehicle: the weapon last held on foot comes back
  (the vehicle's seat had none selected, or its mounted gun: weapon -1 until a
  weapon switch).

## v1.03 (test build)
- Downed on a slope: a limp body that slides away (Pier cliff: 67 m down, out of
  reach) is put back where the player went down and held still; a revive far
  from that place stands them up there.
- Down in a vehicle seat (player 1 at the wheel too): out of the vehicle, beside
  it, then down as anywhere else.
- Next to a downed teammate USE revives only: no vehicle seat, door or pickup on
  the same press.
- The settings file is read again once per level or load (twice before).

## v1.02 (test build)
- Tester warp to a vehicle the level made unusable (Factory Forklift_Inside, Swamp
  Forklift01: bUsable 0, nobody drives them in single player either): players
  are put beside it, never inside its frame, and the tracker says why.
- Level start: the "level start" / "new level" lines once per level or load
  (players 2-4 spawning after an intro logged them again; only logging).
- Tester event coop_event=down:N downs player N through the game's own damage
  path (revive test without enemies; god mode set aside for that hit).

## v1.01 (test build)
- Forklift: the back rider sits at the driver's seat height also when nobody
  drives (on Factory and Swamp they sat low, the camera inside the forklift).
- Tester warp: the waiting line says why (player 1 down, in a vehicle, or in the
  level's intro cutscene, as on Factory's start).

## v1.00 (test build)
- Rebellion gliders: a free glider copy counts as taken only while its pilot is
  really on it (P4 found "nothing usable" next to a free copy), and USE reaches a
  glider from 4.5 m.
- Forklift riders: two sit on the forks in front, low, the third on the
  counterweight at the back (they sat in the driver's head: player 1's camera
  was inside a rider on Archive).
- Spawn check: a player still in a wall with no place beside or behind player 1
  (Dam start) now takes any free place, in front of player 1 too, or one beside
  another teammate.
- Pier start: fixed places for players 2-4 (player 3 stood at the cliff edge and
  fell after a load).
- Tester warp to a vehicle with no free door: players are put clear of the
  vehicle's body (they were put into Rebellion's Buggy7 and shoved it into the
  water).

## v0.99
- Swimming at the surface in a split view: the view's camera is kept 30 cm clear
  of the water surface (a camera right on it drew a black band across the gun and
  a broken water line, build 129 Pier).
- Tracker: the level-start line shows the test cheats as in effect (it showed the
  separate switches, "god 0, ammo 0" while F6 cheats were on).

## v0.98
- Far-apart players: animated things (the players, enemies, animals) near players
  2-4 and the four players themselves are updated every frame. The engine only
  animates a character drawn in its last few render frames; each split view (and
  water reflections) uses up render frames, so anyone seen in one other view only
  counted as unseen whenever player 1 looked elsewhere: invisible bodies, "3 fps"
  animation, wrong shadows. Things move back to the game's own setting once no
  player 2-4 is within 100 m.
- Boat riders: seats in the order players get on: the first rider beside the
  driver, the next ones in front of the driver and in front of the first rider
  (they sat behind the driver, over the water at the stern).

## v0.97
- Aim mode and scopes per player: player 1's aim moved every player's gun of the
  same type to the aim position (the aim position sat on the shared weapon), and
  player 1's sniper scope / binoculars overlay showed in every view. Both are now
  player 1's only.
- First-person arms and gun shown or hidden per view by each player's own setting
  (another player's scope or glider hid them in other views too); a player who
  gets out of a vehicle or glider with the gun still hidden gets it back after a
  second (logged).
- F7 in a co-op game: SNAPSHOT of every player's state (position, health, stance,
  weapon, ammo, first person and weapon drawn, aim/zoom/binoculars, vehicle,
  ride, mounted gun, pad, player 1's screen layers) into coop_tracker.log, with a
  notice on screen. Press it when you see a bug, then send coop_tracker.log.

## v0.96
- Test cheats without editing files: "TEST CHEATS: ON/OFF" on the co-op game page,
  and F6 during a co-op game, turn on god mode, infinite ammo and 10x damage for
  all co-op players together (coop_test_cheats; a notice shows it at each level
  start and when F6 is pressed; the tracker's level-start line lists them).
- Settings file edited while the co-op screen was open: its test lines (coop_god,
  coop_test_*) are kept; closing the screen wrote the old values over them, which
  is likely why the build 125 test switches did nothing.

## v0.95
- Gliders and vehicles: bodies are drawn per view like on foot. A glider pilot no
  longer sees their own face in first person, and their body no longer vanishes
  from third person and the other views after a switch to first person (players
  in vehicles were left to the game's one shared body setting).
- Alt-tab: while the game window is not in front (or minimized), one full view is
  drawn instead of the split views (build 122 crashed in the renderer on an
  alt-tab: the renderer resets its device at a frame start, and every split view
  starts a frame). coop_split_unfocused=1 keeps the split views.

## v0.94
- Stamina per player: players 2-4 now use up stamina when they sprint (each
  frame's use was undone by the game's network catch-up step, meant for remote
  players), and every view's stamina bar shows its own player (all views showed
  player 1's, so player 1 sprinting seemed to drain everyone).
- Enemies turn their body to whoever they shoot at: with split screen each view
  starts its own render frame, so the game's "seen in the last 3 frames" check
  missed enemies seen in one view only and froze their body turn (shooting with
  their back turned or sideways). The window now covers all views.
- Co-op notices ("Player 2 is back up") are cleared on a level change or load.
- Test only (coop_settings.cfg): coop_test_ammo=1 keeps every co-op player's clip
  full with spare ammo; coop_test_damage=10 makes co-op players' hits on enemies
  ten times as strong; coop_god=1 (already there) stops damage to co-op players.
- Not changed: walking slower with the sniper rifle is the original game (the
  rifle's script sets half speed; M4 0.9, P90 0.88).

## v0.93
- Tracker: a checkpoint load from the pause menu of a co-op game says "co-op stays
  on" (it said "a new co-op game").

## v0.92
- Level change or load: the co-op per-level reset now runs (it was never called:
  the level count stayed 0, old levels' use-trigger lists were kept, downed flags
  and team items were not reset). Players 2-4 can no longer be pulled along by a
  "player 1 jumped" check comparing positions from two different levels.
- Tracker: the level-start line and the glider pass use real time for their
  "same start" check (the game clock restarts per level, so a quick load or level
  change was taken for the same start and skipped the line, e.g. Fort).
- Tracker: START LEVEL / LOAD GAME say "a new co-op game" or "level change or
  reload: co-op stays on" instead of a session number.
- Glider copies: wing tips, nose and tail may be 1.6 m off the take-off height
  (was 1 m; Rebellion got only two copies beside two gliders).

## v0.91
- Pickups by players 2-4: health packs work (health.lua asked for the picker's
  network slot, which partners do not have; the script error stopped the pick).
  The tracker logs "PN picked up NAME" for every pickup (the game calls the shared
  BasePickup.AttemptPick, which is now the one wrapped).
- Pause checkpoint list: one click only selects; LOAD or a double-click loads.
- Tracker: one "level start" line and one glider pass per start (players 2-4
  spawning right after a start no longer counts as a new game).
- Tester: coop_event "levelend" (or "levelend:Name") ends the level the way a
  finished level does (StartLevelFade to the next campaign level); the tracker logs
  every level message the game sends ("game message: ...").

## v0.90
- Pause menu checkpoint list in co-op: LOAD (and double-click / one-click) now loads
  the checkpoint directly for everyone. Before, the single-player confirm box was
  opened unseen and the menu stopped answering, even "Return to game".
- Tracker: "level start: N players, friendly fire ON/OFF, enemy health xN" at each
  level, load or new game; "PN picked up NAME" for pickups; damage from drowning and
  falls is named so.

## v0.89
- Glider copies with no ground beside the glider (Pier's cliff top) are no longer put
  over the drop: they come one at a time on the glider's own take-off spot, each once
  the one there has taken off.
- Tracker: "P3 reviving P2" when a revive starts; USE while reviving or on a mounted
  gun no longer logs "nearby nothing usable".

## v0.88
- Gliders: a flying glider no longer drops its pilot when it touches another
  player or glider (co-op gliders take off side by side; P4's take-off dropped P2).
- Glider copies need ground under the whole glider (centre, wing tips, nose, tail),
  3 m from the others; more places behind the glider are tried.
- Mounted guns: players 2-4 are put on the gun's spot for its own contact (it takes
  only someone standing there), back where they were if it does not take them.
- Warps and teleports with no free place spread players 0.7 m around player 1 by
  slot instead of stacking them on one spot.
- USE in a vehicle logs why nobody gets out when the level locks the seats.
- A removed "cvar." line in the settings file puts the variable back to its value
  from before (ai_ignoreplayer, coop_god).

## v0.87
- Gliders: players 2-4 get on with USE (the glider's own take-off entry is run for
  them; gliders were left out of the far-from-P1 entry before).
- Partner glider copies: the ground is measured under the level's glider (its
  origin is above the ground) and each copy needs ground at that height, sides
  first, then behind; no more stacking on the original.
- Mounted guns: USE within 2.2 m runs the gun's own contact for players 2-4; the
  tracker logs who mans a gun.
- coop_event "Name ?" also shows state, bActive and enabled flags (lifts, triggers).
- Settings file values and names are trimmed ("Buggy1 " found nothing).

## v0.86
- Level start triggers stay player 1's for the first 3 s after players 2-4 spawn
  (Boat: the "add_to_boat" trigger put player 2, who spawned on player 1, in the
  start boat's driver seat).
- Warps get a player out of a game seat first (as USE would) instead of refusing.
- A vehicle warp without a door for a player puts them beside the vehicle, not
  beside player 1; riding on a teammate's vehicle works from 6.5 m (was 5).
- Vehicle entry refusal says "too far to ride on it" instead of "no free seat" when
  distance is the reason.
- Partner gliders go only where there is ground at the glider's height (Pier: two
  fell off the cliff); a new game of the same level adds them again (Rebellion's
  second game had none, so a warp to one found nothing).
- Spawns at a start in a vehicle log "at the teammate's vehicle" instead of "no free
  place found".

## v0.85
- Volcano start: players 2-4 get fixed places on the open floor 7 m ahead of player 1
  (the search could not leave the pillar stretch in v0.84 and stacked them on P1).
  Level start places live in a small table (s_starts) in SpawnPlayerEntity.
- Escort hits: every hit on Val and other escorts is logged (enemy hits at most twice
  a second), with shooter (player / enemy / nobody), explosion, damage type and weapon.

## v0.84
- Volcano start: the whole pillar stretch around player 1 is a bad place; players
  2-4 go to the open floor ahead (as player 4's fallback did in build 111).
- Friendly NPCs (Val and other escorts): hits by co-op players and their death are
  logged ("friendly Valerie DIED: killed by ...").
- Triggers log who entered them ("trigger X entered by P2", once per 5 s each).
- coop_event: "Name ?" lists an entity's events, AI character, behaviour, health and
  position; "Name signal:SIGNAL" sends an AI signal; "Name move:x y z" moves it.

## v0.83
- Volcano start: only the middle strip of the start corridor counts as a free place
  (the pillar rows have no collision); spawn lines also give player 1's position.
- Tester tool coop_event "EntityName EventName": runs a level entity's event as
  player 1 (fires a trigger to skip ahead); an unknown event lists the entity's events.
- coop_god 1 also ignores a level's mission-fail kill (logged "mission fail IGNORED");
  every level kill logs the entities within 25 m to find its trigger.
- Timers that outlived a level (the clock starts again per level or load) no longer
  hold back the wake sweep, its log and the warp follow block.
- Settings file lines that name a coop_ setting without the cvar. prefix are logged
  as not used.

## v0.82
- Door warps to a boat in water put the player at the surface, not on the sea bed.
- The "kept awake near players 2-4" tracker line repeats once a minute (the set has
  always been refreshed twice a second as players move).
- Volcano start: the pillar rows beside the start corridor (no collision) are bad
  places for players 2-4; they line up in the corridor instead.

## v0.81
- Vehicles and everything else near players 2-4 keep running far from player 1. The
  engine starts each entity asleep and wakes it the first time it is drawn; a
  vehicle only a partner had been near could stay asleep, so it took no input and
  never let its driver out until player 1 came near. Now the vehicle a partner is in
  is woken every frame and everything within 80 m of players 2-4 twice a second
  (tracker "kept awake near players 2-4").
- A tester warp of player 1 (coop_warp_player 1 ...) no longer pulls the others
  along as a "scripted move".
- USE inside a vehicle no longer logs a "still marked in a vehicle" refusal before
  getting out.

## v0.80
- Players 2-4 can get into vehicles anywhere: when USE next to a vehicle did nothing
  (far from player 1 the game's own entry never saw the press), the game's entry is
  run for them directly (tracker "got into ... (the game's entry run for them)").
- A new game of the same level is recognised by players 2-4 being spawned again (the
  player 1 entity can keep its id); the settings file is read again and a coop_warp
  line in it runs again.
- Door warps put players on the ground below the door.

## v0.79
- coop_warp to a vehicle: player 1 goes to the driver's door (the spot where the game
  starts its getting-in animation), players 2-4 to the gunner's and passengers'
  doors, the rest beside player 1. Everyone can get in with USE from there.
- coop_warp_player "N target": only player N goes there (a vehicle: its driver's
  door), e.g. "2 class:Buggy:3" to have player 2 drive.
- A new game of the same level (a new player 1 body) also counts as new: the
  settings file is read again and its coop_warp line runs again; logged.

## v0.78
- coop_warp to a vehicle puts player 1 about 1.7 m from its centre (within the
  game's reach to get in; it was 2.5-3.9 m). coop_why also gives the distance to the
  driver's door.
- Beached boat push towards the water now works: water is where the ground lies
  under the water's surface (the old test looked at the boat's own height, always
  dry on the beach).
- coop_warp waits (every 2 s, up to a minute) while player 1 is in a vehicle or a
  cutscene, e.g. at a level start; the re-read of the settings file for a new level
  waits for the cutscene to end and is logged.
- Getting out of a boat on the water with no dry place beside it: logged as "on the
  water: stays".

## v0.77
- Vehicle entry: when a player 2-4's USE does nothing next to a vehicle, the tracker
  says which of the game's own checks refused them (flipped, still marked in another
  vehicle, just got out, boat out of water, another vehicle closer, no free seat,
  made unusable by the level). Tester cvar coop_why (any text) writes the same for
  every player, player 1 included.
- Beached boat push by players 2-4: towards the nearest water (looked for 3 and 6 m
  around the boat), stronger (a metre or two per tap), works up to 2 m from the hull.
- coop_warp takes riders off their vehicle first; the settings file is read again a
  few seconds after each level start or load, so a coop_warp / coop_find line left in
  it runs again in a new game.
- Getting out of a boat into the water is no longer treated as standing on it.
- The Fast mutant behaviour log is set up every few seconds (their behaviours load
  late, after the entity classes).

## v0.76
- Beached boat push by players 2-4: measured from the player who taps (the game hands
  back the same position table on every GetPos, so the distance was wrong), only
  when touching the boat, pushed away from the player (towards the water when they
  stand on the land side), about a metre per tap.
- Factory forklift: players 2-4 can get on it with nobody in its driver's seat (it
  drives its path with Val out of the seat).
- Riders get off a car or forklift that goes into deep water.
- coop_god: hits not taken are written to the tracker with shooter and damage type.
- coop_warp / coop_find lines run again in a new level, after a load, or when the
  line was removed and added back.
- The Fast mutant behaviour log is set up whenever an entity class loads (it never
  started in build 103).

## v0.75
- Vehicles: riders jump off a vehicle that is blown up (they stayed on the burning
  wreck). With coop_god 1, a vehicle a co-op player sits or rides in takes no damage.
- Beached boats: a USE tap by a player 2-4 now pushes the boat itself (three of
  player 1's pushes per tap); the tracker says why when nothing is pushed.
- Riders' seats: a driver sitting in the middle (patrol boat) no longer makes the
  riders' seats swap sides.
- Riding: "has nobody driving it" is logged when USE finds a driverless vehicle.
- coop_find / coop_warp in coop_settings.cfg run once per change of the line (they ran
  again whenever the file was read).
- Tracker: what the Volcano mutants' behaviours (Fast) receive, first 6 of each, to
  find out why they never attack.

## v0.74
- Factory: players 2-4 can ride on Val's forklift: USE next to it while she drives
  (any vehicle a friendly character drives counts). USE again gets off.
- Getting out of a vehicle onto the vehicle itself (a beached boat with riders on
  its edges: player 1 stood in the boat) now puts the player beside it.
- Co-op screen level picker: LB/RB are read on their own (a stick slightly off
  centre on the same frame took the press), and each press is logged.
- Tester tools (console or "cvar.NAME=VALUE" in coop_settings.cfg, both clear
  themselves): coop_find TEXT lists entities whose name or class contains TEXT, with
  positions, in coop_tracker.log ("*" = all, first 80); coop_warp puts player 1 at
  "x y z", next to an entity by name, or next to "class:ClassName[:n]" (the n-th of
  that class), and players 2-4 beside player 1.

## v0.73
- Beached boats: players 2-4 can push one into the water with USE next to it (a few
  presses; player 1 holds USE as in single player). Once it floats, anyone can get in.
- A player riding in a boat no longer gets the "push the boat into water" or drive
  text from the boat (USE gets them out, as before).
- Spawn wall test reaches 1.1 m straight ahead (square pillars in the middle of the
  view at the Volcano start).
- Tracker: the riders' seat line is written at most every 10 s per seat (it was
  written several times a second while driving).
- Test cvar coop_god 1 (also as cvar.coop_god=1 in coop_settings.cfg): co-op players
  take no damage, so testers can reach later parts of a level; a level's own
  mission-failed kill still works.

## v0.72
- Last-resort spawn places (Bunker 4P): all candidate places are compared and the
  least bad is taken (for Bunker: the one closest to the pipe side), instead of the
  first one found.

## v0.71
- Bunker start: the known bad area now covers the whole high-x side of the start
  room (x 1171.8 and up, from the Ally's map), so players go to the pipe side and
  behind player 1. If no place is left, a known bad place (a wall strip in the view)
  is used as a last resort rather than leaving a player in player 1's view in the
  doorway (tracker: place 1000+).

## v0.70
- Spawns, Bunker start: the corner beside the camera there has no collision, so no
  ray can find it. The spot is now listed as a known bad place: nobody is placed there,
  and a player who starts there is moved. The wall rays are back to the build 95
  reach, because the longer rays in build 96 rejected good places (Bunker) and caught
  round pipes (Control).
- A move to the spot where the player already stands is now logged as "stays".

## v0.69
- Spawns (Bunker, Cooler): the wall test looks every 10 degrees across the view, 1 m
  ahead up to 60 degrees to each side and 0.45 m beyond (it used 15-degree steps and
  0.75 m, and slipped past a corner just left of the camera). Places a player is
  moved to use the same test (0.6 m / 0.27 m in tight places).
- Tracker: the spawn check line is written after the wall test (it said "fine" before
  a wall move), and a move logs the wall distance at the new place.

## v0.68
- Spawns (Bunker start): the eye-height wall test found nothing in build 94. It now
  makes sure the room's walls are loaded into physics around the spot first, and
  casts each ray both out from the eye and back in towards it (an eye already inside
  a wall gets no hit going out). The same test now also checks every place a player
  is moved to, tight places included (closer limits there).
- Tracker: the spawn check line also says whether a test ray hit the floor.

## v0.67
- Spawns (Bunker start): the camera-in-a-wall test now casts rays at eye height
  across the whole view (to 0.75 m ahead, 0.35 m to the sides), so a wall at an angle
  is found too; free places with such a wall are skipped when the spawn picks a place.
  The tracker logs each spawn check with the nearest wall distance.

## v0.66
- Spawns: a player 2-4 whose camera starts in a wall or pipe (Bunker start) is moved
  to a free place beside or behind player 1; free places now also need room around
  the head, not only at chest and knee height.

## v0.65 (fixes from the build 90 test)
- Regulator and other indoor rooms dark for players 2-4: indoor lamps are drawn as
  extra light passes clipped by the renderer's scissor to the room's on-screen
  rectangle, and that rectangle is worked out from the top-left corner of the
  screen, not of the view. So the light only landed in the top-left view (player 1).
  Splitscreen now turns the scissor off (r_Scissor) and restores it after;
  coop_light_scissor 0 keeps it, for comparison.
- Swamp start: a player with Val (or anyone) right in front is now moved to a free
  place at least 1.6 m from that person; before, "beside player 1" was where they
  already stood.
- Heat goggles outlines (coop_heat_style 0): box width follows the view's shape (they
  were up to four times too wide in the wide 2-player views).

## v0.64 (fixes from the build 89 test)
- Heat goggles in splitscreen use the game's own heat look on people (the heat
  shaders), applied only while that player's view is drawn, so the other views stay
  normal. The old drawn outlines are kept as coop_heat_style 0 and now line up in the
  2-player layout (they were too wide and shifted: the camera's width was the full
  screen's).
- Spawns: a player moved after the start goes beside player 1 first (never in front
  of player 1's camera, never straight behind if the side is free); when only the
  front is open (Control pipe), they go a few metres ahead along the path instead of
  staying inside player 1's view.
- Going down with binoculars or heat goggles on logs the "off" line in the tracker.
- Regulator and other indoor rooms: the engine dropped any lamp whose room was not
  seen in player 1's view, so players 2-4 lost it (e_dynamic_light_exact_vis_test).
  Splitscreen now turns that test off and restores it after (coop_light_vis 0 keeps
  the engine's test, for comparison).

## v0.63 (fixes from the build 86 test)
- Level script patches: the log said "FAILED to load" although they were loaded. The
  game engine reads number values from Lua from the wrong place while a script is
  running (IScriptSystem::GetGlobalValue for numbers); every number the mod reads from
  Lua now goes through a table, which reads correctly. This also makes seat choice,
  trigger results, label owners and flash timings reliable when read during scripts.
- Binoculars and heat goggles in splitscreen are per view for every player, player 1
  included (the game's own are whole-screen and showed in all four views); in single
  player the game's own are used as before. Keys and pad both work.
- Binoculars show the game's own picture in that player's view: mask, compass, zoom
  (04X, 08X with LT held) and range.
- Heat goggles: people are a soft orange glow with a bright outline, so they stay
  visible inside it; people close by (a metre away) get one too.
- Spawns: a player who has an NPC standing right in front of them after the start
  (Val in Swamp) is moved; moves after a spawn never put a player in front of player 1
  (Control pipe: they stay put if beside or behind is not free); tight places allow
  lower head room.
- Inflatable boat: player 4's seat is level with the others (it was low enough for the
  game to make them swim).
- Tracker: lines for binoculars/goggles going off when a player goes down or gets into
  a vehicle, and for refused requests with the reason.

## v0.62
- Controller, every player: D-pad left = binoculars, D-pad right = heat goggles. Lean is
  gone from the pad (Vortex's call: not needed).
- Player 1's pad uses the game's own binoculars and heat goggles.
- Players 2-4 get their own in their view (the game's are one full-screen layer for
  player 1): binoculars zoom 4x (8x with LT held) behind a binocular mask with the gun
  down (no shooting or throwing); heat goggles tint the view blue and show people within
  80 m as warm glowing shapes, using energy as the game's goggles do and switching off
  when it runs out. Both need the item picked up; they switch off when the player goes
  down, and binoculars in a vehicle.

## v0.61
- When a level script moves player 1 far in one step (after a cutscene, a lift ride, a
  "next area" jump), players 2-4 who are up and on foot are moved next to them; a notice
  says "The team followed player 1". Player 1's own T teleport does not pull the others.

## v0.60
- Flashbangs in splitscreen: each player who sees the flash gets a white-out in their own
  view, fading as in single player. Before, the game's full-screen effect was for player
  1 only and covered every view.

## v0.59
- Checkpoints: players 2-4 keep their own weapons, ammo, armour and health when a
  checkpoint loads (they got player 1's weapons and ammo on top of their own).
- A checkpoint saved while player 2-4 is down loads them standing, as just revived
  (player 1 already was).
- Mutants leap at players 2-4 as they do at player 1, and enemy patrol cars chase
  players 2-4 when they drive.

## v0.58
- Doors marked "player only" open for players 2-4 (they stayed shut for them).
- Pickups: the "drop your weapon to pick this up" text shows for players 2-4 when their
  four weapon slots are full.
- Zip lines: players 2-4 get the "Press USE" text; touching one no longer sends nearby
  enemies a "use the wire" signal.
- Val's vehicle no longer hurts players 2-4 when it bumps them (player 1 was already
  safe from it).
- An enemy-type car no longer throws everybody out when player 2-4 takes its gunner or
  driver seat (the game took them for an enemy; this hit Val's jeep).
- Gliders: players 2-4 get the same look limits and "switch view" text as player 1.

## v0.57
- Mounted guns: players 2-4 get on and off mounted machine guns, mortars and vehicle
  guns the way player 1 does (the level's "player on the gun" events fire for them too).
- Hit feedback per player: the screen shake and the red hit-direction marks go to the
  player who was hit, not to player 1's view.
- The full-screen hit blur is off in splitscreen (it blurred every view at once).
- Vehicles: players 2-4 see the "Press USE to drive / ride" and "vehicle damaged" texts
  in their own view; a partner getting in or out no longer switches the music to the
  vehicle theme (music follows player 1).
- Checked: flying foxes (zip lines) already return to the start after each ride, so
  players take turns; no change needed.

## v0.56 (campaign pass)
- Level triggers work for every player: a trigger meant for "the player" (checkpoints,
  objectives, cutscenes, alarms, level ends, use-button switches) now fires for players
  2-4 too, and a trigger only counts as left when the last player inside walks out (it
  fired its "leave" as soon as any one player stepped out).
- Fog, sky colour, view distance, music and ambient sound areas follow player 1 only:
  they change the whole picture and the sound for everybody, and flickered when players
  stood in different areas.
- Damage areas (fire, gas, radiation) hurt the player standing in them; they hurt
  player 1 whoever walked in.
- Team items: key cards, mission items and explosives are shared. What one player picks
  up, everybody has; a key card used on a door or an explosive planted is gone for all.
  A loaded checkpoint or a joining player gets player 1's items.
- Vehicles for 4 players: players 2-4 take the vehicle's own free seats first (gunner,
  then passengers: the jeep and the truck seat everybody, the patrol boat gives a gunner
  seat, the buggy a passenger seat); they ride along only when the vehicle is full.
  Riders on cars, the truck and the forklift sit across the back, not on the sides.
  Players 2-4 getting in or out no longer switch player 1's keyboard to the vehicle keys
  (and leave them stuck there); a locked vehicle (one the level wants Val or an enemy to
  drive) refuses them as it refuses player 1; enemies hear a vehicle they drive.
- Gliders: where the level has a glider, every player gets one beside it.
- Enemies fight back against whoever shoots them (they only turned on player 1).
- The "Press USE ..." text a level script shows for player 2-4 goes to their view.
- A checkpoint saved while player 1 is down saves them as just revived (it loaded them
  with 1 health).
- Radar: each view keeps its own compass and icon smoothing (the compass swung between
  the players' headings).

## v0.55
- Co-op screen during a game: CONTINUE opens the co-op game page (friendly fire and the
  other options); APPLY & CLOSE there applies them.
- A level killing a player (mission failed, e.g. Swamp when Val dies) now goes back to
  the last checkpoint for everyone, as in single player, instead of a revivable down.
- Spawns: players 2-4 stand in a line beside player 1 (2 right, 3 left, 4 further right),
  behind only when the sides are blocked, in front last. A moment after a spawn (or a
  cutscene's end) a player still in player 1's view or inside an NPC, vehicle or crate
  is moved. A second, looser search is used in tight places (pipes, decks); when even
  that fails the player is put on the teammate (the bodies push apart) instead of being
  left in a pit or refused a teleport.
- Boat: the back seats are further back (coop_seat_back 0.85) and player 4 sits behind
  the gap between player 1 and player 2.
- Controllers: a controller that misses one read is read again at once (presses were
  lost for a second); misses are written to the tracker.
- Tests: coop_settings.cfg lines "cvar.NAME=VALUE" set any console variable;
  coop_view_first picks the view drawn first; the tracker logs the lights near each
  view's camera every 10 seconds and what the pause checkpoint list compares.

## v0.54
- Friendly fire is an option: FRIENDLY FIRE ON/OFF on the co-op game page (after
  CONTINUE), on by default. Settings saved by older versions get the new default once.
- Players no longer start straight in front of player 1: the free-place search had
  front and back swapped (a yaw of 0 looks along -y). They start behind and beside,
  in front only when nothing else is free; the same for teleports.
- A player is never placed inside an NPC, and one left inside an NPC by a cutscene
  (Swamp: Val in player 2's view) steps aside next to player 1.
- Boat: riders sit 15 cm lower by default (coop_seat_height -0.15); player 4 sits a
  step in from player 2's line and a little lower, so player 2's head is not in their
  view. The tracker logs every seat place change with the values used.
- Pause menu CHECKPOINTS: one click on a checkpoint loads it (the game's list needed
  a double-click).
- Co-op screen: JOIN BY PRESSING A clears the controllers, then each controller takes
  the next player (1 first) when its A is pressed, whatever number Windows or Steam
  Input gives it.
- Indoors, players 2-4 saw much darker rooms: the first view's render threw away the
  lights its camera did not see. The frame's lights are added again before each
  later view (coop_view_lights 0 turns this off).

## v0.53
- Boat riders keep their places when the driver gets out (they hung a metre above the
  boat: the boat's "driver" point is not where the driver sits); the driver's seat is
  remembered per boat. Riders now sit at the driver's own seat height (coop_seat_height,
  0 by default; it replaces coop_seat_up).
- Seat tuning without the console: edit coop_settings.cfg next to FarCry.exe while the
  game runs (coop_seat_edge, coop_seat_height, coop_seat_back, coop_seat1..3=x y z); it
  is read again within a second of being saved.
- No gun in the hands while driving or riding (the machete showed in the driver's view).
- coop_settings.cfg is read again just after start (the game's own settings, read after
  ours, brought back older values: the first level) and written whenever the co-op
  screen closes; the level picked is remembered even when no game is started.
- Co-op screen: a click on a button's edge counts (BACK on the co-op game page missed
  by one pixel).
- After MAIN MENU, anything the ended game left on the main menu (the empty checkpoint
  frame) is hidden; it is shown again in the next game.
- Tracker: which XInput library reads the controllers, and whether the Steam overlay is
  loaded (Steam Input can give controllers its own order).

## v0.52
- Grenades count as their thrower's: the game's grenade blew up with no owner ("damage
  from ?"), so friendly fire could not stop it. A co-op player's throw is noted, and an
  explosion with no owner up to 8 seconds later near them is theirs: teammates take no
  damage (coop_friendly_fire 1 turns it back on); the thrower still does.
- Players 2-4 start looking the way they face (player 1's way), not always north (which
  had them looking at walls).
- coop_join / coop_leave / coop_status work while the console is open (the console
  pauses the game, and they waited for it to close).

## v0.51
- Boat riders sit up on the side tubes, all level with or behind the driver so the
  driver's view ahead is clear: seat 1 (player 2) beside the driver on the other side,
  seat 2 (player 3) behind the driver on their side, seat 3 (player 4) behind player 2.
  Tunable in the console while riding: coop_seat_edge (in from the side, 0.15),
  coop_seat_up (above the driver's seat, 0.15), coop_seat_back (behind the driver, 0.6),
  or coop_seat1..3 "x y z" for one seat exactly (the boat's own space).
- Players spawned at the same moment no longer get the same free place.
- The co-op screen's choices (player count, controllers, skins, level, difficulty) are
  saved in coop_settings.cfg next to the game as soon as they are made, so a game that
  was closed without quitting still has them (it showed 2 players and the first level).
- No more second "USE to get out" notice at the top left while riding.
- After MAIN MENU, the checkpoint picture of the ended game is hidden.
- Tracker: each controller's first press per second (its XInput slot and player), co-op
  screen mouse clicks, every menu button pressed, and the screens left after MAIN MENU.

## v0.50
- Boat riders sit on the boat's edge (its side tubes), facing the front, like people
  riding in an inflatable: each player always has the same seat, whatever order they get
  in. Seat 1 (player 2) is beside the driver on the other side, seat 2 (player 3) on the
  right edge further forward, seat 3 (player 4) on the left edge further forward. The
  edges come from the boat's size. The tracker logs the seat number.
- The seated body no longer turns when the rider looks around: it stays in the seat pose
  (the game turned the legs and spine after the look, as for a player on foot). Only the
  head/camera turns, up to 110 degrees either side of the front and 70 up or down, until
  they get out.

## v0.49
- Players 2-4 appear at a free place near player 1: in sight of them, on ground at about
  their height, not under water, with head room and room around the body (tried first at
  their own side, then all round, further out). Before, they could start in water
  (Carrier), inside a beam, or in a wall (Treehouse). Teleports (BACK, T) use the same check.
- Boat start (Fort): the seats no longer use player 1's place from before the game put
  them in the boat (hundreds of metres away), so riders no longer drop into the water first.
- Riders keep their hands empty: a gun taken out while riding (after a load, or the
  spawn's weapon set-up) is put away again and given back on getting out.

## v0.48
- Boat seats: player 2 sits level with player 1 (shoulder to shoulder, not in front of
  them); players 3 and 4 sit well forward on the left and right side and a little lower,
  so the middle of the driver's view stays clear. The places stay inside the boat's size
  (the tracker logs the boat's size and each place).
- Friendly fire is off: co-op players' bullets and grenades no longer hurt teammates
  (coop_friendly_fire 1 turns it on). A vehicle blowing up still hurts everyone in it.
- Every hit a player did not take is logged with its reason (friendly fire, blast blocked,
  no body part). The tracker names the body part hit: arm and leg hits take half, as in
  single player (that was the 20 vs 40).
- The co-op screen comes back with the number of players chosen last time (it showed 2
  after MAIN MENU from the pause menu).
- Pause menu during a co-op game: the campaign button reads CHECKPOINTS and lists this
  game's co-op checkpoints (it showed the single-player saves, so Load did nothing). The
  co-op button is on every pause page, and OPTIONS is hidden there.
- View labels (P1-P4, DOWN, notices) are not drawn over menus. After MAIN MENU, any pause
  page left behind (checkpoint picture frame) is closed.
- The weapon strip no longer opens when a gun is taken out again (after a ride or load).
- The flashlight (D-pad up) works while riding.
- coop_join N says in the console what happened (joined, already playing, single-player
  game).
- Borderless window: a window that starts minimized becomes borderless when it is brought
  back (it gave up before).

## v0.47
- Weapon strip per player: when players 2-4 change weapon, the strip of weapons now opens
  in their own view with their new gun lit. Before, the game kept one strip for everyone,
  opened only for player 1 and lit player 1's gun. Each view now opens its own strip when
  its own player's weapon changes (the tracker logs each change).

## v0.46
- Boat riders face the front: they were turned to a fixed world direction (the driver's
  angle inside the boat taken as a world angle), so most looked out over the back. Checked
  against the tracker log of the last test (boat heading 149: seats came out where the
  log says, the front of the boat is where the driver looks).
- Riders sit: the pose is the boat's own seat animation (read from the boat's seat table,
  the one player 1 uses), else other seat poses, else crouching; it is started again if
  something stops it. The tracker says which pose played.
- Seats moved apart: player 2 beside player 1 a little forward (not in their body),
  players 3 and 4 side by side further forward. The look starts to the front and turns
  with the boat.

## v0.45
- Riding in the boat: riders sit in the boat at the driver's height instead of floating
  above it. Player 2 sits beside player 1, players 3 and 4 side by side in front of them,
  one on each side. Riders face the front and see from their own head (their own body no
  longer fills their view). Riders are no longer attached to the boat the way the game
  attaches its users: the boat's scripts took each attached player for its driver.
- Revived players' faces: the limp body froze every face morph, held the eyes closed for
  good and blocked new animations. A revive now undoes all three.
- T (keyboard): player 1 teleports next to the closest teammate who is up and on foot,
  for when they are stuck (same rules as BACK for players 2-4: not while down, in a
  vehicle or within 3 seconds of the last one).
- Main zip includes Bin32/CryGame.pdb (crash symbols) next to the DLL.
- Bleed-out: when any player bleeds out, everyone goes back to the last checkpoint
  (before, they stayed out until nobody was left standing).
- Tracker: ride seats and the vehicle's place, and T teleports.

## v0.44
- Vehicles: players 2-4 ride along. When a level or checkpoint starts with player 1 in a
  vehicle (the boat mission), the others start sitting in it too instead of in the water.
  USE next to a vehicle another player is in gets in, USE again gets out (at the side
  with room). BACK tap with player 1 in a vehicle gets in with them. Riders sit, look
  around freely and get their weapon back when they get out. The boat only has room for
  its own driver and gunner in the game, so riders are held in it the way its seats
  hold a player.
- Enemy hits on players 2-4: the damage hook now also wraps the game's damage rules. If
  an enemy bullet reaches player 2-4 and the rules take no health or armor, the hit is
  applied as a normal body hit (coop_hit_fix 1). Every hit, and what each enemy shot
  met, is written to the tracker log to find the cause.
- Controller crouch (B / Circle): a tap crouches or stands up, holding it lies down
  until it is let go (coop_prone_hold, 0.35 s).
- Revived players get their living face back: the limp body's closed-eye expression is
  replaced by the normal one.
- Flashlight of players 2-4 after a checkpoint or load: a body brought back by a load had
  no light beam, so the HUD said on and nothing lit. The beam is made again, and the HUD
  icon follows the light.
- Health and armor bars: the HUD eases its bars towards the player's values and kept one
  set of eased values for all views, pulled to each player in turn: bars partly grey and
  never matching. Each player has their own now.
- Development tracker: coop_tracker.log in the Far Cry folder (new each run) lists, per
  player: health and armor changes, damage and who did it, going down, revives, bleed-outs,
  use presses, vehicles, flashlight, stance, spawns, loads and restarts, and what enemy
  shots met. coop_tracker 0 turns it off.

## v0.43
- Other players' bodies get the lights of the place they stand in: each view now puts
  the other players in the world by where they are. Before, a first-person player was
  placed by their own camera, so in another view they could sit in the wrong indoor
  area and draw black or unlit, mostly from a distance or across rooms.
- Use buttons, elevator calls and other use triggers: such a trigger only listened to the
  first player who walked into it, so another player in it, or one who came in after the
  first left, could not press it. Every player can press them now (and player 1 too
  when a partner came in first), and players 2-4 see the trigger's prompt.
- Enemies shooting at players 2-4 aim at their body: the AI aims at the player's AI
  object, whose place could differ from the body for players 2-4. The enemy's own aim
  error is kept, so they hit them as often as player 1. Log: "[Coop] enemy ... shoots at P2".
- Only player 1's controller opens the pause menu (holding START). START tap is still use
  for everyone.
- Downed: the camera stays on the limp body's head and the look turns the view freely
  (mouse or stick), for player 1 too. The body is no longer turned by the look.
- Bleed-out for every player (coop_bleedout_time, 25 s), shown as a red ring that empties
  in the downed player's view. It pauses while someone revives them. A player who bleeds
  out is out (no revive) until the checkpoint restart, which comes when nobody is left
  standing. The revive bar is red.

## v0.42
- Crash fix (in CrySystem, called from the AI update): each enemy's AI state was copied
  whole every time its movement changed. That state comes from the game's AI system,
  whose text member is laid out differently than in this build, so the copy sometimes
  read garbage and crashed. Only the movement values are copied now. This was in the
  game's own SDK code and could happen in any level, not just in co-op.

## v0.41
- Crash fix (the two crashes after a checkpoint load, in CryScriptSystem): the "use /
  open door" check for players 2-4 took every physical thing around the player for a game
  entity. Static brushes and plants carry other data, and reading a script value from
  that crashed. Only real entities are checked now.

## v0.40
- Pause menu: the OPTIONS button is gone (its page only held MAIN MENU and SPLITSCREEN
  CO-OP); SPLITSCREEN CO-OP is in the pause menu itself, the column closes up. Closing the
  co-op screen returns to the pause menu. The main menu keeps OPTIONS. The log lists the
  pause menu's buttons once ("[Coop] pause menu buttons:").
- Revive: the player always stands up (a crouch toggled before going down is cleared, and
  the standing size and eye height are set on the new body). With no headroom they stay
  low and stand as soon as there is room. Players 2-4 could stay crouched, or later could
  not crouch at all: the game's stance flag and the body size disagreed after the revive.
  Both now always match, so crouching works normally afterwards.
- While down, the camera follows the limp body's head; looking around still works.

## v0.39
- Players 2-4 at the first load (and after every spawn or checkpoint load, and after a
  revive): their first-person weapon is put away and taken out again as them a moment
  after they appear, the same as switching weapons by hand, so it is no longer shown
  pushed forward in player 1's pose. Log: "[Coop] P2 weapon N taken out again ...".
- Going down: the body falls limp like a dead body (ragdoll) and the weapon drops from the
  hands. On revive the player stands up where the body lies, with normal movement,
  collision and stance sizes, and takes their weapon out again. coop_down_ragdoll 0 =
  lie prone instead (as v0.38). Not in a vehicle.
- Back to the last checkpoint only when everyone is down or dead. A downed player no
  longer bleeds out: they stay down until a teammate revives them. The last player
  standing who falls ends it ("Everyone is down - back to the last checkpoint").
- Co-op messages (joined, down, back up, checkpoint...) are shown at the top left of each
  player's own view instead of across the middle of the screen; teleport messages only
  in that player's view.

## v0.38
- Revive: a player now goes down before the game's death code runs (no dead state, the
  weapon is not put away, no death fade), so after a revive they walk, shoot, use and
  switch weapons as before. If the dead state did run anyway, the revive undoes it
  (alive state, body, weapon, screen fade). Log: "[Coop] P2 down ..." and
  "[Coop] P2 back up (...)".
- A downed player only looks around: no moving, shooting, using or weapon changes, and no
  more damage (bleeding out is the danger). Keyboard player 1 included.
- Revive progress bar in the views of the downed player and of the one reviving, with
  "Hold RB to revive player N" when close enough.
- Controller BACK (Share / View) tap: players 2-4 teleport next to player 1 (behind or
  beside, on the ground, never through a wall). Not while down, in a vehicle or when
  player 1 is down; 3 s between teleports. Holding BACK 2 s still leaves the game.
- The log lists the game's modules and their addresses once, so crash addresses in
  error.log can be traced.

## v0.37
- Main menu: SPLITSCREEN CO-OP is second again, right under SINGLEPLAYER (it had ended up
  last, under QUIT). SINGLEPLAYER is now also found by its text. The log names the order
  whenever a menu column is stacked again.

## v0.36
- Every menu page's left column (Main Menu, Options, Multiplayer...) is checked the same
  way as the main menu: buttons whose place is not a number, or that sit on top of each
  other, are stacked again in the game's order. On the pages, SPLITSCREEN CO-OP sits right
  above MAIN MENU. Fixes the Singleplayer page having no buttons, so no way back.
- The top-right SPLITSCREEN CO-OP panel only shows on the main menu (and the pause menu),
  not on its sub-pages.

## v0.35
- Main menu items: their height on screen was not a number (the log printed it as -1), so
  the v0.34 check (above SINGLEPLAYER?) never matched. Such buttons are now stacked again
  under SINGLEPLAYER. Adding the SPLITSCREEN CO-OP button also ignores buttons without a
  valid place, which is how one bad value spread to the whole column.

## v0.34
- Main menu items are back: the log showed every button under SINGLEPLAYER moved to the
  top of the screen (y -1), all on top of each other. The column is stacked again under
  SINGLEPLAYER in the game's order, with SPLITSCREEN CO-OP second ("[Coop] menu: side
  buttons ... stacked again" in the log when it happens).

## v0.33
- Main menu items missing (only SINGLEPLAYER showed) since v0.30: the text outline is now
  drawn more simply (4 dark copies, render state restored after it) and the co-op button no
  longer copies the look of a neighbouring button every frame. coop_menu_outline 0 turns
  the outline off. The log lists the menu's buttons once ("[Coop] menu buttons now:").
- The top-right panel is narrower (fits its text) and sits in the corner.
- At launch the game also takes the mouse and keyboard itself when it makes its window
  active (what alt-tab did).

## v0.32
- No more respawning: when a player dies (bleeds out without a revive, or is killed
  outright), everyone goes back to the last co-op checkpoint a few seconds later. Being
  downed and revived works as before. coop_death_restart 0 brings back the old respawn.
- This also takes away the respawn path that crashed after player 2 was respawned twice in a
  row (log: "spawned player 2" twice, then a crash).

## v0.31
- Revive: hold USE next to the downed player's body or the spot where they went down
  (3 m). Hold RB on a controller, or hold the use key (F) on the keyboard: the keyboard
  key only counted for one frame before, so player 1 could not revive.
- The "Press USE ..." text no longer stays on screen after a door opens: the HUD clears the
  text once shown, and the mod was putting it back after drawing the views.
- Includes everything from v0.30.

## v0.30
- Mouse and keys work at launch without alt-tab: the game window is made the active window
  a few times at start, borrowing the focus from whatever window had it.
- Keys held while alt-tabbing or opening the menu are forgotten when the game is back, and a
  toggled crouch also ends with jump, sprint or the crouch key, so player 1 is never stuck
  crouched.
- Menu text has a dark outline on the mod's background (main menu, pause, every page).
- Credits and other pages keep their own pictures; only the game's menu frame is hidden.
- Pause menu: the checkpoint picture, list and Load button sit lower and a bit right, clear
  of the mod's panel. SPLITSCREEN CO-OP is shown again (made visible just before drawing).
- MAIN MENU from the pause menu clears the in-game menu (no leftover checkpoint boxes).
- Players 2-4's first-person weapon is their own copy from the first load (it was player
  1's until a weapon change, drawn pushed forward).
- Controllers: tap START (Options / Menu button) to use things, like RB. Hold START for the
  pause menu. START on a controller nobody plays with still joins.

## v0.29
- The game's menu frame is gone when the mod's background is on: the vine and rock borders,
  the FAR CRY logo and the Crytek / Ubisoft logos (the pictures of the game's "BackScreen").
  Menu items, the version line and the mod's panel stay.

## v0.28
- Menu background: the mod's picture is drawn in place of the game's menu art (the game's
  full-screen menu pictures are left out). The log says if the picture file is missing
  ("[Coop] menu background ...") and lists the menu pictures it replaced.
- Bigger text in the top-right panel.
- Players 2-4 aim in their own view only: holding LT zooms that player's view (more for
  scoped weapons), slows their look and steadies their aim. It no longer zooms player 1 and
  works with every weapon. (The game's scope overlay is only for player 1.)
- "Press USE ..." text: text with no known owner shows only for player 1 (the game writes it
  for its local player); players 2-4 see the door text when they touch a door that opens by
  use, and any text set by their own actions.
- Players 2-4 use (RB): if the game's use finds nothing, the mod tries the things around the
  player itself. Every press is logged ("[Coop] P2 use: ...") to track down what still fails.

## v0.27
- The menus' top right shows the mod's panel, as in the Area 51 mod: "SPLITSCREEN CO-OP v0.27",
  the thank-you note, "by VortexHyperBeast" and the Ko-fi / NexusMods line. It scales with the
  screen resolution.
- Includes everything from v0.26.

## v0.26
- HUD text ("Press USE to ...") is placed in each player's own view: the font placed text with
  the whole screen's width, so in a half-width view it landed twice as far right.
- Pads: RB uses things once per press, like the keyboard key (holding it pressed buttons on and
  off every frame; holding RB still revives). LT aims for players 2-4: the zoom is now sent while
  that player is the local one, with the same values as the zoom key.
- New menu background picture (Textures\Coop\menu_background.dds in the zip) on the main menu,
  pause menu and the co-op screen; it fills any screen shape without stretching.
- "Splitscreen Co-op by VortexHyperBeast" and the version at the top right of the game's menus.

## v0.25
- "Press USE to ..." and other HUD text are centred in each player's own view. The text was
  placed with the whole screen's width, so it sat off to the side or across the split.
- The use text shows in the view of the player standing at the button, not in player 1's.
- Players 2-4's weapon no longer disappears when they look in some directions. The 3D engine
  filed a first-person player under the room (vis area) of player 1's camera, so when player
  1's room was out of player 2's sight, player 2's own weapon was skipped. Each player is now
  filed with their own camera before their view is drawn.

## v0.24
- Weapon sway and bob are per player: with the same weapon, player 1 walking no longer moves
  player 2's arms and gun (the sway offset was kept once per weapon type).
- Each player's weapon script update gets its own frame time (it was shared per weapon type,
  so the second player holding a weapon got almost no time between updates: idle and other
  timed weapon animations stalled).
- SPLITSCREEN CO-OP stays on the pause menu: the pause and death screens hide buttons they do
  not know, so it is shown again every frame while a menu is up.

## v0.23
- Players 2-4's first-person muzzle flash no longer stays on screen. The game turns a flash off
  with a timer, which ran while player 1's first-person gun was the current one, so the flash
  on player 2's gun was never taken off. It is now taken off the gun it was put on.
- Muzzle flashes are seen by the other players: every co-op player's shot also puts the
  weapon's third-person flash on their character, which the other views show (the shooter's
  own body is hidden in their first-person view).

## v0.22
- Players 2-4's weapon changes (also the weapon they spawn with) are made as that player, so
  their own first-person weapon is the one set up and shown, and it animates every frame.

## v0.21
- Players 2-4 get their first-person fire animation and muzzle flash on their own gun. Their
  weapons fire during the game's weapon update, where player 1 was still the "local" player,
  so the shot played on player 1's first-person gun. That update now runs as the player who
  owns the weapon.
- Radar is back (v0.20 moved it off the view). The turning map inside it is now drawn through
  a viewport with the screen's own shape, so it stays round in split views.

## v0.20
- Pause menu MAIN MENU ends the mission and goes to the start-up main menu, with no game
  running behind it, so a new co-op (or single-player) game can be set up from scratch.
  Unsaved progress since the last checkpoint is lost, as with quitting.

## v0.19
- Every player has their own first-person weapon. The game made one animated first-person
  model per weapon type, so two players holding the pistol shared one: player 1 firing or
  switching played on player 2's gun, player 2's own fire animation was lost, and player 1
  putting the pistol away hid player 2's pistol.
- Radar: the map inside the round radar no longer turns into a tall oval. It turned in the
  stretched 800x600 HUD space; it is now drawn in a space with square units.
- Player 1 can be downed and revived like players 2-4 (coop_revive 1, also for old configs
  with 2). If player 1 bleeds out while a teammate is up, player 1 comes back next to them;
  the death screen only comes when everyone is down.
- The death screen keeps SPLITSCREEN CO-OP in a co-op game.

## v0.18
- Fixed v0.16's partner update taking over player 1: after a partner's turn the game went back
  to "the current player" instead of player 1, so player 2 stayed in charge. Both views showed
  player 2, the pad moved both screens, the keyboard and mouse did nothing and animations looked
  frozen.
- Borderless: the game window is made active once after it loses its frame, so mouse and
  keyboard work at start without an alt-tab.

## v0.17
- Split views look native: no more stretched or fisheye picture in the 2-player (horizontal or
  vertical) and 3-player layouts. The engine always built its camera for the whole screen and
  then squeezed that picture into the view; now each view gets a camera of its own shape.
  Wide views keep the normal height and show more to the sides (up to coop_fov_max degrees,
  default 105); tall views keep the normal width and show more above and below. 4 players
  look the same as before. coop_fov_fix 0 brings back the old picture.

## v0.16
- First-person weapons: each player now sees their own arms and weapon. When two players held
  the same weapon (the pistol at the start), the game kept one first-person position per weapon,
  so player 2 saw player 1's arms floating at player 1's head ("4 arms") and none of their own.
- Players 2-4 get their first-person reload, grenade and fire animations (the weapon scripts
  only play them for the local player).
- Players 2-4 can use things: elevator buttons, switches and other use/proximity triggers
  (the game only checked those areas for player 1).
- The radar stays round in splitscreen (it was sized for the whole screen).
- The game's pause menu has SPLITSCREEN CO-OP above MAIN MENU (and the main menu has it on
  both its screens). In a co-op game the setup screen's button is APPLY: players join, leave,
  change pads, skins and settings there.
- Co-op screen: the PAD strip is narrower. CO-OP GAME page: options top left, level (with its
  picture) and NEW CO-OP GAME top right, co-op saves in the middle with the save's picture.

## v0.15
- The co-op screen covers the whole display (the game or menu no longer shows behind it) and
  the help lines are gone. The monitor is much bigger, so the skins are easy to see; the
  skin pictures are upright so the whole character fits.
- PLAYERS is one small button at the top left that opens the 1-4 list. HORIZONTAL / VERTICAL
  appear under it only with 2 players.
- DONE is now CONTINUE: it opens the CO-OP GAME page with difficulty, AI auto-balance, enemy
  health, level, NEW CO-OP GAME and the co-op saves. BACK returns to the players, SAVE & CLOSE
  saves the players and closes.

## v0.14
- Co-op screen reworked: it opens on the player count, the monitor and the PAD chips. The
  2-player split choice (HORIZONTAL / VERTICAL) only shows with 2 players.
- PLAYERS SETTINGS (top right) opens a separate page with each player's controls, look speed,
  invert look and rumble. BACK (or B / ESC) returns.
- Skins are picked on the monitor: each player's part shows their character, turning, with
  < > on either side. Click the arrows, or press left/right on that player's controller.

## v0.13
- Borderless no longer flashes: the renderer put its window frame back after every device
  reset and the mod took it off again twice a second. The game window's own messages are now
  adjusted instead (no frame, whole monitor), so the window changes only once.

## v0.12
- Options > Video: the Fullscreen box is now a DISPLAY MODE button: FULLSCREEN, WINDOWED or
  BORDERLESS. BORDERLESS also picks your desktop resolution; press Apply to switch.
  WINDOWED gives the normal framed window back.

## v0.11
- Single player and co-op are separate. The main menu's Campaign button is now SINGLEPLAYER:
  games started or loaded there are plain single player (no partners, no drop-in, no split).
  Co-op games are started only from the SPLITSCREEN CO-OP screen.
- Co-op games have their own saves, in `profiles/player/<profile>/savegames_coop`. The
  single-player load screen only shows single-player saves.
- The co-op screen has what the campaign's new game screen has: DIFFICULTY (Easy, Medium,
  Challenging, Veteran, Realistic, with the campaign's own AI settings) and AI AUTO-BALANCE.
  NEW CO-OP GAME starts the chosen level the way the campaign does (with the training intro).
  CO-OP SAVES < save > and LOAD CO-OP SAVE load a co-op game.
- Player skins: each player picks a character (Jack, Scout, Rear Guard, Sniper, Cover, Worker,
  Crowe, Jack MP) in their part of the monitor, or LT on their controller. Saved per player
  (`coop_p1_model` ... p4). A changed skin shows from the next level start or load (or when
  a partner joins).
- F2 does nothing in a single-player game (start co-op from the main menu).

## v0.10
- The co-op screen is laid out like Area 51's: a monitor in the middle shows the split live for
  1-4 players (buttons on the left), with HORIZONTAL / VERTICAL for 2 players. PAD 1-4 chips sit
  above the monitor; drag one onto a player's part of the screen. Options and the level selector
  are on the right.
- Each player has their own look speed, invert look and rumble, changed in their part of the
  monitor and saved by player number (`coop_p1_look`, `coop_p1_invert`, `coop_p1_rumble`, ... p4).
- DONE adds players up to the chosen count (a player without a controller can get one later)
  and removes the others.
- Pad on the screen: BACK changes the player count, up/down look speed, R3 invert, L3 rumble.

## v0.9
- Player 1 no longer stands in a T-pose in the other views: the engine only animates characters
  that are drawn, so all player bodies stay drawn during splitscreen (each view still hides its
  own player's body). Player 1's first-person setting comes back when splitscreen ends.
- Level selector on the players & inputs screen: LEVEL < name > picks any single-player level
  found in the Levels folder (campaign order where known), START LEVEL saves the players and
  loads it. Pad: LB/RB choose, RT starts. The last level is remembered (`coop_level`).

## v0.8
- Player 1 is visible in the other players' views (the game hides P1's body for first person).
- Players 2-4 no longer see their own head in front of the camera when jumping or crouching:
  each view hides its own player's body and shows everyone else's.
- Right stick up now looks up (was inverted). `coop_invert_y 1` gives the inverted look.

## v0.7
- Borderless window: with windowed mode (r_Fullscreen 0) the window loses its frame and
  covers the monitor (`coop_borderless 0` turns it off).
- No more ghost images in the views: motion blur, glare, heat haze and image enhance work on
  the whole screen, so they are switched off while splitscreen is on and come back after
  (`coop_split_effects 1` keeps them). Your own settings are what gets saved.
- Players 2-4 are hidden during cutscenes.

## v0.6
- Fixed the crash while a level loads (access violation reading 0x65726966, "fire"):
  the Far Cry 1.4 engine DLLs use STLport strings (3 pointers), while CryGame built with
  VS2022 uses a different std::string. AI goal names ("firecmd", ...) were passed to the
  AI system as std::string, so the engine read text as a pointer. Strings that cross into
  the engine are now converted (CryCommon/EngineStl.h): AI goals, LoadConfiguration,
  AI aux signals and the server list.
- [Coop] log lines are always written to log.txt (they were hidden by log_Verbosity 0).

## v0.5
- Main menu: a "Splitscreen Co-op" button right below Campaign opens the players & inputs
  screen. It copies the Campaign button's look and moves the buttons below it down one place.
  If the game's menu has no Campaign button, log.txt lists the buttons it found ([Coop] lines).

## v0.4
- Players & inputs screen: open with F2, BACK + START on any controller, or `coop_menu 1`.
  A column per player and a chip per controller: drag a chip onto a player with the mouse,
  or from the controller itself (left/right moves it, A joins, X takes it out).
  Buttons for the 2-player layout and enemy health. DONE adds or removes players.
  A single-player game is paused while the screen is open; it also works over the main menu.
- Any controller can be any player. The choice is saved in `coop_pad_p1`..`coop_pad_p4`
  (0 = none; player 1 with 0 is keyboard and mouse only).
- START on a controller nobody plays with joins the player it is saved for, or the first free one.

## v0.1 (first test build)
- VS2022 32-bit build of CryGame.dll (CMake) and a co-op build workflow with draft releases.
- 2-4 player splitscreen: 2 top/bottom (or side by side with `coop_layout 1`), 3 with P1 on top, 4 quarters.
- Each view is drawn as its own player: own camera, first-person hands, game HUD and radar.
  The 3D engine forces a full-screen viewport, so CryGame hooks the renderer's SetViewport
  while a view is drawn; no engine DLL is changed.
- Xbox controllers through XInput, controller N = player N; controller 1 also drives P1.
- Drop-in with START, drop-out by holding BACK (players 2-4). Partners spawn next to a
  living teammate with a copy of their weapons; a dead partner returns after 8 s.
- Downed/revive for players 2-4 (hold USE for 4 s, 35% health, 25 s bleed-out);
  `coop_revive 1` includes P1.
- Co-op difficulty: `coop_enemy_health` 0/1/2 = 100/150/200% enemy health for 2 players,
  +25% per extra player. Rumble on damage.
