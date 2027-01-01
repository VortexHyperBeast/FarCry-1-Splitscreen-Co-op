# Splitscreen features, online (joined PC = "JP")

PASS (N) = seen working on the test PC with two copies, build N. AUTO (N) = passed in the automatic cases of build N. CODE = there, never tried online. OWN = by design different.
`online:rare` (UNTESTED, `CoopNetTestRare.inl`): games that stand still, joining during the host's loads, host in the main menu meanwhile, both at one pickup or enemy, 15 / 20 / 1000 frames a second, cheats set on the joined PC, ten loads and ten level changes with memory, an own splitscreen game before coming back, three PCs.

Case names: `coop_selftest=online:NAME` (`CoopNetTest.cpp`); "f:" = part of `online:features` (the splitscreen self-tests with the joined player as player 2). "vehicles" = `online:vehicles` (`CoopNetTestCars.inl`). "U.." / "C.." = steps by hand (`online-untested-situations.md`, `v1.94-vehicles-features-checklist.md`).

## Alone

| Feature | Online | Test |
|---|---|---|
| Move, crouch, aim, shoot, reload | PASS (313), AUTO (340) | move, shoot |
| Drop / swap a weapon, hint, pick it up again | swap PASS (313), rest CODE | f:drop, f:hint, f:pickup |
| Every weapon hits | CODE | f:weapons |
| Binocular tags | PASS (313) | f:tag |
| Kills, damage | PASS (313) | shoot |
| Friendly fire off and on (host's option) | CODE | f:ff |
| The Buggy's gun seat | AUTO, UNTESTED | gunseat, leavegunseat, loadgunseat, vehicle sweep |
| Grenades, flashlight, goggles, ladders | AUTO, UNTESTED | nade, light, ladder, leaveladder |
| Fire mode, swimming | swimming (revive in water) PASS (374), fire mode CODE | C2, C4 |
| Down, revive both ways | PASS (321), AUTO (340) | downj, downh, f:bodies |
| Bled out = checkpoint; BLED-OUT RESPAWN option | AUTO (340) | bleed, respawn, f:st-respawn |
| Mounted guns | PASS (319) | gun, f:st-gun |
| Vehicles: cars, boats | driving, seats, gun, flipped car PASS for a few (325) | vehicles (every one) |
| Gliders | CODE, two faults fixed for the next build | vehicles |
| Pickups | PASS (321) | by hand |
| Ammo for the team, health packs option | CODE | f:ammo, f:heal |
| Checkpoint loads together, own weapons kept | PASS (321), AUTO (340) | loaddown, loaddrive, loaddownh |
| Level ends, next level together | PASS (313) one level, AUTO (340) | nextdown, `online:campaign` |
| Players saved with the checkpoint, same place when they come back | PASS (313), AUTO (340) | loadaway, leavedown |
| Lost connection, bad connection | PASS (340) | lostdown, still, stillhost |
| Lobby, waiting screen | mostly PASS (340) | by hand |
| Cutscenes, skip by anybody | AUTO (340) but scenedrive FAIL | scenedown, scenedrive, scenejoin, leavescene (UNTESTED) |
| Story videos, skip by anybody | AUTO (340) | video, videohost |
| End of the campaign: credits on every PC | CODE | end of `online:campaign` |
| Host pauses | OWN: the game goes on while somebody is in; AUTO (340) | menu |
| Co-op screen on a JP | AUTO (340) open and close; its pages CODE | screen, C5 |
| Second to fourth player on a JP | PASS (321) | by hand |
| Skins in a running game | PASS (311) | `skins` |
| Names and profiles | CODE | `profiles-checklist.md` |
| Difficulty, enemy health, auto-balance, cheats | OWN: the host's count for all | U26 |
| Stealth meter, shaking camera, pickup messages | CODE | `v1.91-online-gaps-checklist.md` |
| Teammate markers, radar, objectives, use texts | PASS (313) | sync |
| Results at a level's end | CODE | nextdown, look at it |
| Buttons, card slots, lifts, charges used by the joined player | PASS for a few (325) | `online:campaign` |

## Together (row happens while column)

"-" = cannot happen or nothing to test. AUTO = passed on 340. new = automatic case, not run yet. hand = written step.

| | down | reviving | driving | riding along | at a gun | cutscene | loading | away |
|---|---|---|---|---|---|---|---|---|
| leaves | leavedown AUTO | leaverevive new | leavedrive AUTO | leaveride new | leavegun AUTO, comes back frozen (fixed in 345, untested) | leavescene AUTO | joinquit AUTO, U16 hand | - |
| connection lost | lostdown AUTO | - | PASS (319) | - | - | - | - | - |
| checkpoint load | loaddown, loaddownh AUTO | - | loaddrive AUTO | loadride new | - | - | loadtwice new | loadaway AUTO |
| next level | nextdown AUTO | - | nextdrive (only when asked for) | - | - | - | - | - |
| cutscene | scenedown AUTO | - | scenedrive FAIL (340) | - | - | - | - | scenejoin AUTO |
| goes down | alldown new | - | f:mix | f:seats | gun AUTO | f:mix | - | - |
| host's PC stands still | - | - | - | - | - | - | - | stillhost15, stillboth AUTO |
| joined PC stands still | - | - | stilldrive AUTO | stillride AUTO | - | - | - | still, still15, still80 AUTO |
| vehicle destroyed | - | - | vehicles new | vehicles new | - | - | - | - |
| gets out while it moves | - | - | - | vehicles new | - | - | - | - |
