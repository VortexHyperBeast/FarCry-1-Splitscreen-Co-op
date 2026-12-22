# v0.1 test checklist

Please send `log.txt` from the Far Cry folder after testing; lines start with `[Coop]`.

1. Game starts with the new CryGame.dll; main menu works. Log shows `[Coop] XInput ready`
   and, once in a level, `[Coop] viewport hook installed`.
2. Load a level. Press START on controller 2: screen splits top/bottom, P2 appears next to P1.
   (No second controller? Open the console with ~ and type `coop_join 2`.)
3. Each half shows its own player: own hands and weapon, the other player as a body.
4. HUD in each half shows that player's health and ammo.
5. P2 moves, looks (check the up/down direction; `coop_invert_y 1` flips it), fires, reloads,
   switches weapons, jumps, crouches, throws a grenade.
6. Controller 1 moves P1 as well as keyboard and mouse; START on controller 1 opens the menu.
7. 3 and 4 players (`coop_join 3`, `coop_join 4`): layouts as described.
8. Enemies notice and shoot at P2.
9. P2 "dies": goes down, P1 holds E (or RB) next to them to revive.
10. Hold BACK on controller 2 for 2 s: P2 leaves, screen goes back to full.
11. Cutscene: full screen while it plays, splits again after.
12. Checkpoint / load game: partners come back next to P1.
13. Frame rate with 2 and 4 views.
14. v1.23: hold Y 0.6 s with 2+ weapons drops the weapon (no weapon switch); tap Y still switches.
    With 4 weapons, standing on a new one: hold Y takes it at once, the old one stays down.
15. v1.23: players settings > CONTROLS: remap a button for P2 on pad 2, leave, play: new button works,
    old one does nothing; swap case (give A's action to B); defaults; PlayStation picture; saved after restart.
