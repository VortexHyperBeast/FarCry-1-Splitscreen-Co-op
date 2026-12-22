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
- Carrier: Zodiac0 driver in -> Message_TheEnd -> Area_Finish switched on -> enter it.
- Pier: last guard of the group dead -> endmission_trigger switched on -> enter, 5 s.
- Steam: ProximityTrigger31 -> sequence spawn_papers switches on ProximityTrigger33
  (1617.7 753.4 51.1) -> plans cutscene -> ProximityTrigger20 (1616.2 792.0 54.9).
- Boat: Gunship0 dead, 25 s later the end cutscene -> AreaTrigger19.
- Swamp: Valerie in ProximityTrigger15 and a player in ProximityTrigger11.
- River: jack_stands_on_crowe / val_search_crowe cutscene -> river.bik -> Swamp.
- Factory: AreaTrigger3 -> factory1.bik -> Dam (weapons are taken away on purpose).
- Order: Training, Carrier, Fort, Pier, Research, Treehouse, Bunker, Steam, Regulator,
  Control, Rebellion, Archive, Cooler, Boat, Catacombs, River, Swamp, Factory, Dam, Volcano.
