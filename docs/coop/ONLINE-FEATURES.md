# Splitscreen features, online (joined PC = "JP")

PASS = seen working on ROG-ALLY-2 with two copies (build). CODE = there, not tried in the game yet. OWN = by design different.
Case names are those of `coop_selftest=online` (`CoopNetTest.cpp`).

| Feature | Online | Test |
|---|---|---|
| Move, aim, shoot, reload, weapon swap, binocular tags | PASS (313) | move, shoot |
| Damage, kills, friendly fire (host's option) | PASS (313), friendly fire off CODE | shoot, `ff` |
| Going down, revive both ways | PASS (321) | downj, downh |
| Bled out = checkpoint for all; BLED-OUT RESPAWN option | CODE | bleed, respawn |
| Mounted guns, going down at one | PASS (319), going down CODE | gun, leavegun |
| Vehicles: driving, seats, Humvee gun | PASS (325), flipped car exit CODE | leavedrive, loaddrive |
| Pickups, ammo for the team, health packs option | PASS (321), options CODE | `ammo`, `heal` |
| Checkpoint loads together, own weapons kept | PASS (321) | loaddown, loaddrive, loaddownh, loadaway |
| Level ends, next level together | PASS (313) one level | nextdown, `online:campaign` |
| Players saved with the checkpoint, same place when they come back | PASS (313) | loadaway, leavedown |
| Lost connection | PASS (319) at the wheel | lostdown |
| Cutscenes, skip by anybody | CODE | scenedown, scenedrive, scenejoin |
| Story videos, skip by anybody, one PC without the file | CODE (new) | video, videohost |
| End of the campaign: credits on every PC | CODE (new) | end of `online:campaign` |
| Host pauses | OWN: the game goes on while somebody is in | menu |
| Co-op screen on a JP: controllers, buttons, skins, look, own options | CODE (new); the host's options are not shown there | screen |
| Second to fourth player on a JP | PASS (321) | by hand |
| Difficulty, enemy health, auto-balance, cheats | OWN: the host's count for all | - |
| Stealth meter and the music that goes by it | CODE (new) | look at it |
| Shaking camera of level events, pickup messages | CODE (new) | Research lift, by hand |
| Teammate markers, radar, objectives, use texts | PASS (313) | sync |
| Results at a level's end | CODE | nextdown |
