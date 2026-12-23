# Far Cry co-op: the campaign, level by level

What each level asks of the player, what in it was built for one player, and what the
co-op mod does about it. Kept up to date with every build (newest notes first in each
level). Sources: the game's own scripts (entity, vehicle and AI scripts) and public
walkthroughs. Nothing here has been played in co-op yet unless a test result says so.

## Systems that apply to every level (v0.56)

| Game system | Single-player assumption | Co-op behaviour |
|---|---|---|
| Proximity / area / key / impulse triggers | "only my player" = player 1; one "Who"; leaves when anyone leaves | any co-op player fires them; "leave" only when the last player is out |
| Use-button triggers (switches, valves, terminals) | label and use for player 1 | any player (since v0.43), label in the user's view (v0.56) |
| Damage areas (fire, gas, steam, radiation) | hurt player 1 whoever is inside | each player inside is hurt |
| Fog / sky colour / view distance / music / ambient / EAX areas | one listener and one sky | follow player 1 only (they affect every view at once) |
| Key cards, mission objects (`objects`), explosives | owned by whoever picked them up | team inventory: picks and uses go to everyone |
| Checkpoints (GameEvent, checkpoint pickups) | save player 1's state | any player's trigger saves; player 1 saved as revived if down |
| Vehicles | driver/gunner/passenger tables; player 1's controls switched | partners take free real seats first, ride when full; P1 controls never switched by partners |
| Locked vehicles (bLockUser) | player 1 cannot drive | partners cannot either |
| Gliders | one per take-off point | one per player |
| Enemy retaliation (OnKnownDamage) | only against player 1 | against whoever shoots |
| Vehicle engine noise for AI | only when player 1 drives | any player |
| Vehicle prompts, vehicle music | player 1 only | each player sees their own prompt; music follows player 1 (v0.57) |
| Doors with "player only" | player 1 only | any player (v0.58) |
| Pickup / zip line prompts | player 1 only | each player (v0.58) |
| Val's vehicle bumping a player | no damage to player 1 | no damage to any player (v0.58) |
| AI car "stranger in a seat" drop | anyone but player 1 / Val | players 2-4 count as the player (v0.58) |
| Mission failed (escort dies) | level kills player 1 | checkpoint reload for everyone (v0.55) |
| Downed / revive | none | down instead of death, revive, all down = checkpoint (v0.39+) |

Flying fox (Regulator): the game sends it back to its start after every ride, so the
players take turns. Mounted guns (v0.57): the level's "player in/out" events fire for
players 2-4 too.

Checkpoints (v0.59): players 2-4 keep their own weapons, ammo, armour and health across a
checkpoint load; anybody down when it was saved comes back up.

Flashbangs (v0.60): each player who sees one is blinded in their own view.

Scripted moves (v0.61): when a level moves player 1 more than 25 m at once, players 2-4
on foot come along.

Known gaps: the sound listener is player 1 (the engine has one listener).

Binoculars / heat goggles (v0.62): D-pad left / right for every player; players 2-4
get their own per-view versions (zoom with mask; blue tint with warm bodies shown).

## Training
Sewers, a short climb, sneaking past guards, a buggy and a 4WD later; Doyle on radio.
- Triggers along the route (roof collapse, radio calls, objectives) now fire for any
  player; the first player through sets them off for everyone.
- Buggy: driver + 1 real passenger; players 3-4 ride on the back.
- 4WD (jeep): driver, gunner and 5 passengers: everyone in real seats.

## Carrier
Swim in, a small boat on chains, attack helicopter, minigun, alarm you can switch off.
- Open issue from build 69: player 4 started stuck in water. v0.55 changed the spawn
  search (looser second pass, never left in a pit); Carrier start confirmed fine on
  builds 99, 110 and 113.
- Alarm switch is a use trigger: any player can switch it off.

## Fort
Beach start in an inflatable, buggies and a patrol boat, Doyle hacks the door while
you defend, keycard, explosives on the generator.
- Inflatable: no passenger seats, so players 2-4 ride (seats tuned in v0.50-v0.55).
- Patrol boat: player 2 gets the real gunner seat (mounted gun), 3-4 ride.
- Keycard and explosives are team items: anyone can open the door / plant.

## Pier
Hilltop start with a glider, buggy, 4WD, patrol boat; clear the pier for Doyle.
- Glider: every player gets one next to the level's glider.

## Research
Beach start, helicopters drop troops, power switch restores the lift, lift ends the level.
- Power switch: any player. Lift: everyone should be on it (BACK teleports to player 1).

## Treehouse
4WD, big truck in the garage, scientist's keycard, helipad switch, Tridgens, gunship.
- Truck: 9 real passenger seats. Keycard shared by the team.

## Rebellion / Steam / Archive / Mangrove / Bunker / Control
Indoor and mixed levels: valves, lifts, keycards, Fat Boys, steam (damage areas), vents.
- Steam and gas now hurt only the player standing in them.
- Valves and switches: use triggers for any player.
- Control: open issue (build 71): a teammate started in front of player 1 in the pipe;
  v0.55 moved the spawn line and re-checks; P4 moved down the pipe, confirmed build 92.
- Rebellion: 4WDs and a glider (one glider per player).

## Cooler
Find Val; valve floods the auditorium; Fat Boy fights in water.
- Val's fight start is a trigger: any player entering starts it.

## Boat
Inflatable, buggy, patrol boat, glider, jeep; three explosives on three towers.
- Explosives are team items (pick up 3, anyone can plant).
- Gliders duplicated; patrol boat gunner seat for player 2.

## Swamp
Val drives a Humvee (locked), you ride; she must survive; mission fails if she dies.
- Players 2-4 now take the Humvee's real passenger seats (before: they hung on the
  sides as riders). Nobody but Val can drive it.
- Val dies: everyone reloads the checkpoint (v0.55).
- To check: Val in player 2's camera after the cutscene (build 68) was fixed in v0.54.

## Regulator
Canyon, flying fox, keycards, steam valves in order, red switch, cargo choppers.
- Darker rooms for players 2-4: lamp light passes were scissored to the top-left view's rectangle (portal scissor from screen 0,0); v0.65 turns r_Scissor off in split (coop_light_scissor).
- Flying fox: one rider at a time; it returns to the start for the next player.

## Catacombs / Dam
Buggy; plant explosives on rubble and hold 15 s; helicopter wreck turret, keycard gate.
- Explosives and keycard shared. Buggy: 2 real seats, 2 riders.

## Factory
- Escort test path (b112): `coop_event=Valerie Follow` (her own event) makes her follow;
  the reactor gate and chamber proximity triggers react to Valerie only (by design).
Elevator, gate terminal, escort Val's forklift past a gate, protect her 3 minutes.
- Open issue (build 69): players started inside Val's forklift; v0.55 moves anyone
  inside a vehicle after the cutscene; Factory start confirmed fine on builds 110-111.
- Escort: Valerie's hits and death are logged (v0.84/v0.85). A full escort walk-through
  on foot (gates, pathing, grenades) still needs a human playthrough.
- Forklift: driver only, riders on the back.

## Volcano
Final level, mutants, Krieger.
- Mutants (Chimps) leap at players 2-4 like at player 1 (v0.59: they leapt only at
  player 1 and treated the others as fellow AI).
- Enemy patrol cars chase players 2-4 in vehicles too (v0.59).
- Start: the pillar rows around player 1 have no collision; players 2-4 get fixed
  start places on the open floor ahead (v0.85, confirmed build 113).
- Valerie dying at Krieger fails the mission (normal level logic); hits on her there
  were enemy explosions (build 113). Mutants and Krieger hit all four (build 110).

## How the levels end (from the mission scripts and cutscene data, v1.25)
- Carrier: Zodiac0 hangs on two chains above the sea and a boat out of water can't be
  used. Shoot ChainSwing13 and 14 (any player; AI shots don't count), it drops into the
  sea, swim to it. Driver in -> Message_TheEnd -> Area_Finish switched on -> cross it.
  Message_TheEnd has to be enabled first: Message_CutScene2 (upper platform with Alex).
- Catacombs: 2nd explosive PickupExplo4 (room y > 975), plant at PlaceableExplo1 with USE,
  10 s, then AreaTrigger16 is enabled: the passage behind the rubble.
- Pier: last guard of the group dead -> endmission_trigger switched on -> enter, 5 s.
- Steam: ProximityTrigger31 -> sequence spawn_papers switches on ProximityTrigger33
  (1617.7 753.4 51.1) -> plans cutscene -> ProximityTrigger20 (1616.2 792.0 54.9).
- Boat: Gunship0 dead, 25 s later the end cutscene -> AreaTrigger19. Any player's hits count; take the rocket launcher (465.9 692.0, before the charge: the blast removes it), then the front of the ship 463 618.
- Swamp: Valerie in ProximityTrigger15 and a player in ProximityTrigger11.
- River: jack_stands_on_crowe / val_search_crowe cutscene -> river.bik -> Swamp.
- Factory: AreaTrigger3 -> factory1.bik -> Dam (weapons are taken away on purpose).
- Order: Training, Carrier, Fort, Pier, Research, Treehouse, Bunker, Steam, Regulator,
  Control, Rebellion, Archive, Cooler, Boat, Catacombs, River, Swamp, Factory, Dam, Volcano.

## Real ends, step by step


Rules
- "Val" triggers react only to Valerie. "Player" triggers accept any of the 4 players. "USE" needs the use button.
- Walk the last metres into a trigger. A teleport into a ProximityTrigger does not fire it.
- Don't force Val triggers for a real test. If Val stands still, use `coop_event "Valerie Follow"` and note that you did.
- Val dying = mission failed. Keep the cheats on.

### Swamp
1. Start cutscene ends, Val follows. Drive her car Val4WD (1818.8 530.3 32.7): get in, it starts its own route 1 s later.
2. Route ends near 918 1060: cutscene "OutpostCoords", then Val follows on foot.
3. Player enters AreaTrigger16 (792 1043 36): Val goes to the computer, cutscene "HackingComputer".
4. Val walks to the fence gate. Player passes PT_LeadCount1 (809.9 1048.5 36.3) and PT_LeadCount2 (806.1 1047.1 32.3). Val reaches ValTrigger_OpenFenceGate (781.4 1051.8 30.8) and opens it.
5. Player enters PT_LeadCount4 (753.5 1045.5 33.5). Val goes to the control centre (773 1046.5 34).
6. Only then: player enters AreaTrigger_SataliteControlPlayerActivate (770 1046 34.5): cutscene "ControlCenter".
7. Player reaches ProximityTrigger_Headqaurter1 (750.3 1007.5 32.4) or ProximityTrigger_Headqaurter2 (770.6 985 33.3). Doors 42/43 are also unlocked by _Headqaurter3 (768.4 985) and _Headqaurter4 (750.3 1005).
8. Pick up PickupGeneric1 (753.1 947.4 39.8). The key card is at 734.7 991.4 33.4.
9. Player goes back to ProximityTrigger_ValLeading2 (772.5 1046.1 34): Val leads on. Then player enters AreaTrigger_LeadCount6 (750.1 1023.3 34.3).
10. Val reaches ProximityTrigger_OpenArmouryGate (715.1 1058.7 34). After about 6 s door 35 opens and she follows.
11. Go with Val through the armoury: in at door 46 (594.5 1119), 583 1103.5, then ProximityTrigger16 (585 1094): only Val opens door 38 there. On past 585.5 1072 to the end. END: Val in ProximityTrigger15 (599.1 1041.8 37.1) AND a player in ProximityTrigger11 (599.8 1040.3 37.1), in either order. Loads Factory.

### Factory
1. Player enters ProximityTrigger31 (602.6 1018.3 35.2): start cutscene.
2. Val walks to ProximityTrigger13 (613.6 997.6) and holds there. Lead the way to the elevator.
3. Player USE Elevator1_CallElevatorUpTrigger (603.6 876.5 33.3): lift comes up.
4. Val must be in the lift: ProximityTrigger16 (600.1 871 35.1). 1 s later player USE Elevator1_MoveElevatorDown (597.3 871.4 33.5).
5. Below, Val holds. Player USE ProximityTrigger11 (595.1 826.9 13.3): opens door 47.
6. Val reaches ProximityTrigger17 (591.9 790.5) and ProximityTrigger_ValOpenReactorGate (596.8 788.4 13.3): door 48 opens after 4 s.
7. Val holds at the gate (nothing sends her on; ProximityTrigger_ValOpenChamber1 is a leftover, not part of the way).
8. Player enters cutscene_Trigger1 (620 782 14.9): video. Val is moved for it.
9. Player enters ProximityTrigger_LeadTo_3THREE (628.4 785.3 13.5): Val goes to ProximityTrigger_MakeHerArm (641.8 793.5) and arms the bomb.
10. Four waves. Each moves on when killed, or by itself after 30 s. 5 s after wave 4 Val leaves.
11. Val opens the lab at ProximityTrigger_OpenLaboratory (628.8 760 13.3), door 50, 4 s. If you are shut in at the bomb: ProximityTrigger19 (637.8 779 13.3), USE, opens door 49.
12. Player enters ProximityTrigger33 (594.1 745 14.7): Val gets in the second lift, ProximityTrigger24 (593.4 748.2).
13. Player USE Elevator1_MoveElevatorDown02 (596.8 747.5 13.5): lift goes up after 3 s.
14. At the top, leave AreaTrigger1 (595.6 742.9 34.4). END: player enters AreaTrigger3 (595.6 715.6 34.4). Val is not required there. Loads Dam.

### Volcano (last level: no MissionFinished, it ends in a video and the credits)
1. Player enters AreaTrigger26 (698.6 1420.6 51.6): wakes the guards and Valerie. Kill the guards.
2. Door 30 opens, video volcano01, Krieger's room. Kill Guard_OICW_2, _4, _5 and Guard_Pancor_2 (their deaths send Krieger MakeVulnerable, but the level never makes him invulnerable, so he can be killed before them; in the original game too).
3. Kill KRIEGER (598.7 1420.1 52.8). After 3 s video volcano02; player 1 is put at 576.5 1435.1 53.4 (check that players 2-4 come along).
4. Lift AutomaticElevator4 (575.5 1434.3) up. USE ProximityTrigger106 (540.8 1425.3 78.9), then USE ProximityTrigger107 (536.6 1424.2 78.7).
5. Lift AutomaticElevator5 (467 1440.5 66), then past 416.8 1422.1 78.1 to ProximityTrigger112 (400.9 1432.4 86.4) and ProximityTrigger103 (395.9 1432.4 86.4). 103 brings in Doyle.
6. Kill Doyle. His killable body is the entity Merc_Specialists.MercMedic0.
7. END: 1 s later sequence doyle_dies (15 s), then ProximityTrigger111 fires Event_CutScene_FINAL: video volcano_final, then the credits page.
Check: the video fills the whole screen, the credits show, back to the main menu works, no crash, and a new co-op game starts afterwards.
