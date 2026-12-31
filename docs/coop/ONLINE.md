# Online co-op: how it works

Separate mode beside splitscreen; code in `ModSDK/CryGame/Coop/CoopOnline.cpp` plus `CoopNet*` hooks (`#ifdef FC_LOCAL_COOP`) in Game, GameClientServer, GameMisc, ScriptObjectGame, XServer, XServerSlot, XSnapshot, XClient, XPlayer, XSystemBase.

## Design
- **Host** = its normal co-op game (single-player rules), but the server listens. `CXGame::IsMultiplayer()` stays false there, so every splitscreen feature works. A player from another PC is one of `CoopPlayer2-4` (`SCoopPlayer::bRemote`, no controller, no view); the command comes from the network.
- **Client** = the game's own multiplayer client: C++ `IsMultiplayer()` true, the scripts' `Game:IsMultiplayer()` false (campaign weapons, vehicles, HUD). Loads the same level, gets bodies and entity states in the engine's snapshots. AI is off (`ai_systemupdate 0`).
- Client moves its own body; each command packet ends with our block (buttons of the last 3 commands, look, place, speed). The host corrects its body when it is off by more than 0.15 m. When the host moves a player: `COOP TP` command, the client's place is ignored until it acknowledges.
- Level change / checkpoint load: the host sends clients off (`@CoopLevel`), they reconnect by themselves; known by a random key, so they get their player back.
- Same on both sides: `PhysicsVars.bMultiplayer` 0 and the uncompressed bit stream (snapshot formats); `g_MP_fixed_timestep` 0.
- Level entities have no net presence by default; `CoopNetHostFrame` turns it on for all players, enemies and vehicles.

## Settings
`coop_online 1` (host), `coop_online_join IP` / `leave`, `coop_online_start LEVEL` (tester). LAN or direct IP, UDP port 49001 (`sv_port`).

## Steps
1. Two PCs in one level, see each other move and shoot. **Built, untested.**
2. Enemies, damage, pickups, downed and revive.
3. Vehicles, objectives, HUD messages, cutscenes, checkpoints, level changes.
4. Up to 4 players, couch + online mix, menu page.
