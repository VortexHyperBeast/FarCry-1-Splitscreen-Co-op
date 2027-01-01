# Online co-op: how it works

Separate mode beside splitscreen; code in `ModSDK/CryGame/Coop/CoopOnline.cpp` plus `CoopNet*` hooks (`#ifdef FC_LOCAL_COOP`) in Game, GameClientServer, GameMisc, ScriptObjectGame, XServer, XServerSlot, XSnapshot, XClient, XPlayer, XSystemBase.

## Design
- **Host** = its normal co-op game (single-player rules), but the server listens. `CXGame::IsMultiplayer()` stays false there, so every splitscreen feature works. A player from another PC is one of `CoopPlayer2-4` (`SCoopPlayer::bRemote`, no controller, no view); the command comes from the network.
- **Client** = the game's own multiplayer client: C++ `IsMultiplayer()` true, the scripts' `Game:IsMultiplayer()` false (campaign weapons, vehicles, HUD). Loads the same level, gets bodies and entity states in the engine's snapshots. AI is off (`ai_systemupdate 0`).
- Client moves its own body; each command packet ends with our block (buttons of the last 3 commands, look, place, speed). The host corrects its body when it is off by more than 0.15 m. When the host moves a player: `COOP TP` command, the client's place is ignored until it acknowledges.
- Level change / checkpoint load: the host sends clients off (`@CoopLevel`), they reconnect by themselves; known by a random key, so they get their player back.
- Same on both sides: `PhysicsVars.bMultiplayer` 0 and the uncompressed bit stream (snapshot formats); `g_MP_fixed_timestep` 0.
- `GetModuleState(EGameMultiplayer)` (asked by the engine) also sets the format of network data (check bytes, packed positions): false on the host, so the client answers false too while it reads or writes network data (`CoopNetFormat`). Build 288 lacked this: the client could read nothing.
- Level entities have no net presence by default; `CoopNetHostFrame` turns it on for all players, enemies and vehicles.

## Adding synced data
Channels (`ENetChannel` in `CoopOnline.h`, code in `CoopNetMsg.cpp`): one number per part, reliable, in order. 900 bytes at most per message: a longer one is refused, because the network would hold back it and everything after it.
- C++: `CoopNetHandle(eNetMine, OnMine)` once at start (`void OnMine(int nFrom, CStream &stm)`), `CoopNetSend(nTo, eNetMine, stm)`. Host: `nTo` = co-op slot 1-3 or -1 for all. Client: always to the host. `nFrom` = sender's slot (0 = host).
- Scripts: `Game:CoopNetSend(to, "Name", text)` calls `Coop_Net_Name(from, text)` on the other PC. Players count from 1 here, `to` 0 = all, up to 16000 characters. `Game:CoopNetMode()`: nil / 1 host / 2 client.
- Late joiners and level changes: `CoopNetOnJoined(fn)` (or the script function `Coop_NetJoined(player)`) is called on the host whenever a player's PC has the level and a new body: send the whole state then, changes afterwards. After a level change or checkpoint load everybody joins anew.
- The engine drops, without a word, what does not fit into one unreliable packet (1124 bytes with the reliable part). Bodies are sent by urgency in small snapshots (`CXSnapshot::CoopSendBodies`); keep own frequent data small.
- Entity ids of level entities are the same on both PCs. State that changes every frame belongs in the entity snapshots, not in messages.
- New global script functions go in their own files; the host decides, the client only shows.

## World, vehicles, story (`CoopNetWorld.cpp`, `CoopNetWorld.lua`)
The game itself sends every level entity's script state (doors, lifts, destroyed things) and who sits in a vehicle's own seats, also to late joiners. Added on `eNetWorld`:
- Things of the level, numbered by their place in the level file (`CoopNetLevelEntity`, from XSystemBase.cpp): place, hidden, removed. Not pickups, people, vehicles; not what a sequence, a door or a running lift moves by itself. Loose things pushed on a client only go back after 3 s.
- Sequences: start, end, time on joining. A client that skips a cutscene asks the host, which ends it for all. On a client a sequence calls no level script (`SendGlobalEvent`).
- Riders (`idRide`): the client holds the body in the seat each frame and sets the camera itself (`RideCamera`: eyes, or around the vehicle after F1). F1 stays on its own PC. Tester `coop_event=view`, on either PC. Use texts: `NetLabel`.
- Scripts, only patched while `g_CoopNetRole` is 1 (host) or 2 (client): classes in `Coop_NW_HostOnly` do nothing on a client; events in `Coop_NW_Events` run on the host and are repeated on the clients (`Coop_NW_Note` keeps them for late joiners); messages and sounds from inside a level event, objectives, water, explosions, videos. After editing the .lua run `python3 tools/coop_lua_to_inl.py`.
- Log lines: "online: P2 gets the level", "the host's level: things", "cutscene", "sits along".

## Players, enemies, pickups (`CoopNetPlayers.cpp`, `CoopNetPlayers.lua`)
- **Guest**: on a client `CCoopManager::m_bGuest` is on while its body is there. Its own player is `m_players[0]`, teammates fill 1-3 (`NetSlot` = host's number <-> local, `NumOf` = the number shown). A guest only draws and asks; everything that decides (spawns, revive, damage hook, level scripts) returns early.
- Team message (`MSG_TEAM`): at once on a change, else 2 a second, 5 while someone is down, 10 while reviving. Carries the host's bleed-out and respawn times.
- Limp bodies are left out of the snapshots (other physics) and come back in once every client reported the body standing (`CoopNetGuestState`, part of each command packet; 3 s at most).
- Damage: `Coop_OnDamage` -> `Coop_NP_Hit` tells what a hit took; the client's own `Client_OnDamage` calls are muted and only the host's shown.
- Animations: hook on `IEntity::StartAnimation`, not while `CPlayer::Update` runs. Voices: AIHandler.cpp and `BasicAI:Say`.
- Pockets: `Coop_NP_Inv` 4 times a second when changed. Pickups: looked at twice a second, full list on joining.
- `kProtocol` 4 (v1.88): both PCs need the same build.

## Saves, loads, level changes (`CoopNetSave.cpp`)
- The .sav is the splitscreen co-op's (all bodies in it). `NAME.coop` beside it = who the players on other PCs were (`CoopNetRosterSave` / `CoopNetRosterLoad`), written in `CXGame::Save`, read in `CXGame::Load`. A co-op save with that file opens the game online again (`coop_online 1`). Saving the same checkpoint in a splitscreen game removes the file.
- After a load or level change the host's game waits for everybody who was in (`CoopNetWaitFor`, 60 s at most, START / ENTER goes on): no damage, no AI, sequences paused, player 1's keys off. It is no real pause: the engine's clock must run, or nobody can join.
- A client whose host quits, crashes or picks another save keeps trying for 10 minutes ("Waiting for the host"), then gives up.
- ONLINE CO-OP page: CONTINUE loads a co-op save and opens it.

## Players are kept (`CoopNetRoster.cpp`)
- Key = `coop_player.id` + a number made from the PC's name (`CoopNetHello`). `s_kept` = everybody who was ever in this game; `bWaits` = their things wait for them, given back once by `CheckPlayers` -> `CoopNetRosterGive` (not when the body from the save is their own, or after a level change, where `LoadCarried` does it).
- Written down by `Leave` and by each save (`KeepPlayer`: looks only, puts nothing away). `CoopNetAway(slot)` = place kept, nobody plays it: no damage, no bleeding out.
- A new game clears the list (`ClearCarried`), a load replaces it (`CoopNetRosterLoad`).

## Settings
`coop_online 1` (host), `coop_online_join IP` / `leave`, `coop_online_start LEVEL` (tester). LAN or direct IP, UDP port 49001 (`sv_port`).

## Steps
1. Two PCs in one level, see each other move and shoot. **Built, untested.**
2. Enemies, damage, pickups, downed and revive. **Built (v1.82), untested.**
3. Vehicles, objectives, HUD messages, cutscenes, checkpoints, level changes. **Built (v1.82), untested.**
4. Up to 4 players, couch + online mix; menu page built (292).
5. Steam invites.

## Menu (CoopOnlineMenu.cpp)
ONLINE CO-OP in the main and pause menu, below SPLITSCREEN CO-OP: host (level, difficulty, this PC's addresses), join (IP by keyboard, mouse or controller; X deletes, START joins, B back), status and failure messages, CANCEL / LEAVE. A lost or refused connection brings the screen up in the main menu with the reason. Tester: `cvar.coop_online_menu=1` opens it; the address is kept in `coop_online_ip`.

## A joined player drives (CoopNetDrive.cpp)
- The driver's PC runs the vehicle's physics and appends its place, turn and speeds to every command (`CoopNetDriveWrite`). The host accepts it only for the vehicle that player drives in its own game, moves the same vehicle along that path 0.1 s behind (`PathAt`, `CoopNetBeforeMove`; corrections fade out, over 4 m = at once).
- That vehicle is left out of the driver's snapshots (`CXServerSlot::CoopDrives`); its health comes as `eWHealth`, a move by the level as `eWPlace`. A ground gun: `eWGun`, the gun is left out as well (`CoopGun`).
- Seat changes are the host's: the key goes with the command, the engine's bind messages bring the result.
- Player 1 (host) rides along too, only while hosting: `StartRide(0, ...)`, look = the client command (`RideLook`), its command is not run meanwhile (`CoopNetP1Rides` in XClient.cpp), camera `CoopNetP1Camera` / `CoopNetRideEye`.
- Silent for 1 s: the vehicle is slowed down (`Brake`). Silent for 3 s: `CCoopManager::NetDriverGone`, they ride along, wheel and gun are free.
- Log: "online: Pn stopped driving: at most N m off here, put right at once N times".

## Several players on a joining PC (CoopNetCouch.cpp, v1.88)
- START on a free controller there asks the host (`eNetCouch`: 1 = join, 2 = leave, number on that PC, skin); the answer is the command `COOP COUCH c N` (N = player number, 0 = out, -1 = full). Asked again every 2 s without an answer (a cutscene plays) and after every reconnect. Key = the PC's key + "#2" ... "#4", so the roster and saves know them.
- Host: one more `SRemote` with `nMain` = the player whose connection it shares. Everything else is per player as before (command, place, driving, roster). What is for everybody goes to a PC once.
- Messages for or from such a player: bit 0x80 on the channel + the host's slot (CoopNetMsg.cpp). In a client's handler `CoopNetForLocal()` = the local slot it is for; `SCoopNetAs` = send as that player.
- Client: `m_players[l]` with `bRemote` false = split view and all drawing by themselves. `UpdateCouch` = pad to command, moved here as the client moves its own player. `SCoopLocalAs` makes them the game's local player for a moment (scripts' `_localplayer`, the client's look, `g_CoopCouch` = the keyboard's action map stays).
- Settings (buttons, look speed, skin) = those of this PC's player 2, 3, 4 (`CfgSlot`), whatever number they have in the game.
- Commands of one packet: team number, limp bodies, the first player, their vehicle, count, then per further player: slot, body there or not, player, vehicle.

## Skins (CoopSkin.cpp)
- Names (`CoopProfiles.cpp`): with the join (the player name, and behind the couch join message), changes on `eNetName`: a joined PC sends one string per player of it, the host sends all four shown names to everybody. Always through `CoopCleanName` / `CoopNameFromNet` (letters, digits, space, - _ . !; 16 long). No name = "Player N". Read names with `PlayerName(slot)` / `TagName(slot)`.
- A joined PC sends its skin as one number on `eNetSkin` (when it changes); the host puts it into `s_remote` and the roster (`CoopNetSetModel`) and swaps the model of that body.
- The host sends how its four players look (4 numbers, 255 = nobody or a custom model) at a change and when somebody joins; each joined PC swaps the models of its copies. Down or in a cutscene: later, each PC by itself.

## Small things (`CoopNetExtra.cpp`, `CoopNetWorld.lua`), list of all features: `ONLINE-FEATURES.md`
- **End of the campaign**: `EndOfFrame` waits 0.7 s (`CoopNetEndWait`) while the others are told (`eXEnd`), then disconnects them with "@CoopEnd". A joined PC takes any end of the connection after that as the end of the campaign (`CoopNetCampaignOver`): no message box, no reconnecting, the credits.
- **Story videos**: "Video" = `name|can be skipped`; a skip on a joined PC ("VidSkip") stops the host's; the host's end or skip ("VidEnd") stops everybody's. A PC that cannot play a video has none and nobody waits for it.
- **Stealth meter**: `NetStealth` sends each joined player's perception value 5 times a second when it changed; `AI:GetPerception` returns it there.
- **Co-op screen on a joined PC** (`s_bMenuGuest` in CoopMenu.cpp): lists the players of that PC by their settings (0-3), not by the host's numbers; `MenuHostOnly` = buttons that only the host has. On the host, players of other PCs are shown but take no controller (`MenuRemote`).

## Self-tests with two PCs (or two copies) (`CoopNetTest.cpp`)
- On the joined PC: `cvar.coop_net_test=1` in its settings file (second copy: `coop_settings_2.cfg`). Its game then takes the host's test orders (buttons of its controller, its view, leave and come back, lost connection, stand still; nothing else) and reports 4 times a second what it shows. Off = none of this.
- **All tests of the host play joined players too** (`TestPad`, `RouteFace`, `TestLookAt`): `coop_selftest=weapons`, `route`, `coop_pad_sim=2 ...` and so on work with P2 on another PC.
- **SYNC lines** (host's tracker, always while such a PC is in): "SYNC P2's PC: DIFFERENT for 3 s: ..." = that PC shows something else than the host (players, people within 45 m, all things of the level in turn, objectives, menu / cutscene), "the same again after ...", and one "SYNC LEVEL ...: PASS|FAIL" line per level or load. Things of the level alone do not make it a FAIL. "sync info" = no error.
- `coop_selftest=online`: 31 cases of features together (down, revive, gun, driving, leaving, lost connection, checkpoint loads, bleeding out, respawn, cutscenes, story videos, the co-op screen on a joined PC, next level). Waits up to 5 minutes for the joined PC by itself. `online:CASE,CASE`, `online:from:CASE`, `online:stop`; an unknown name lists the cases. Ends with "SELFTEST online: DONE - n PASS, n FAIL, n SKIPPED". Best in Training and Fort (they have a cutscene the test can start); it ends in the level after.
- `coop_selftest=online:features`: the splitscreen self-tests (tags, drop, ammo, friendly fire, weapons, bodies, respawn, seats, mix ...) one after the other, the joined player as player 2.
- `coop_selftest=online:vehicles` (`CoopNetTestCars.inl`, scripts in `CoopNetTest.lua`): from this level on every vehicle of every level. The first of a kind per level gets the long test (USE button for both, driving by both, gun, other seat, every seat, out while it moves, flipped or blown up), the others the short one. The host asks the joined PC 4 times a second where it is and who sits where; more than 2.5 s different = FAIL. `:LEVEL`, `:NAME`, `:CLASS`, `:one` (this level only), `:full` (long test for all).
- `coop_selftest=online:campaign` (`:LEVEL`, `:LEVEL:one`): waits for the joined PC, then the route runner plays from there to the end of the campaign, god mode on, the joined player takes its turns.
- The test saves a checkpoint of its own (`..._95`).

## Chat (`CoopChat.cpp`, page in `CoopChatMenu.cpp`)
- Keyboard only: Y (setting `coop_chat_key`; only keys the game does not bind, `CoopChatKeyAllowed`) opens a line, ENTER sends, ESC cancels. `CoopChatTyping()` keeps the game's keys off (XClient action map, UISystem, the T key, ENTER in the waiting screen), 2 frames longer than the line. The game's own MESSAGEMODE keys do nothing online.
- Joined PC: `eXSay` (text) to the host over `eNetExtra`; host: `HostDeliver` names the sender (`PlayerName`), cleans (32-126, 96 characters), limits (4 lines in 5 s per player) and tells everybody `eXChat` (colour, name, text); the sender's own PC shows the echo. A joined PC cleans and limits again.
- Drawing: `DrawChatCanvas` (one code for a view, the whole screen and the page's preview), `DrawChat` in every view after the teammate markers, one player in `Game.cpp` after the HUD. Auto-hide: `CoopChatFrame` (clock runs only while the chat can be seen, not in cutscenes, videos, menus).
- Page: a sub-page of ONLINE CO-OP (`ChatMenuActive`), preview picture `Textures/Coop/chat_preview.dds` (a crop of a test screenshot).
