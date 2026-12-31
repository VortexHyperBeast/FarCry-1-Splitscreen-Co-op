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
- Entity ids of level entities are the same on both PCs. State that changes every frame belongs in the entity snapshots, not in messages.
- New global script functions go in their own files; the host decides, the client only shows.

## Settings
`coop_online 1` (host), `coop_online_join IP` / `leave`, `coop_online_start LEVEL` (tester). LAN or direct IP, UDP port 49001 (`sv_port`).

## Steps
1. Two PCs in one level, see each other move and shoot. **Built, untested.**
2. Enemies, damage, pickups, downed and revive.
3. Vehicles, objectives, HUD messages, cutscenes, checkpoints, level changes.
4. Up to 4 players, couch + online mix, menu page.

## Menu (CoopOnlineMenu.cpp)
ONLINE CO-OP in the main and pause menu, below SPLITSCREEN CO-OP: host (level, difficulty, this PC's addresses), join (IP by keyboard, mouse or controller; X deletes, START joins, B back), status and failure messages, CANCEL / LEAVE. A lost or refused connection brings the screen up in the main menu with the reason. Tester: `cvar.coop_online_menu=1` opens it; the address is kept in `coop_online_ip`.
