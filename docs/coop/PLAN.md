# Far Cry 1 splitscreen co-op: plan

Modeled on the Area 51 (2005) 4P splitscreen co-op mod. All co-op code lives in
CryGame (the game DLL), under `FC_LOCAL_COOP`; QA-only code under `FC_LOCAL_COOP_QA`.
No engine DLLs are changed.

## Phases
1. **Build setup**: CMake build of CryGame.dll with VS2022 (32-bit), workflow
   `.github/workflows/coop-build.yml` (started by hand; draft Windows releases;
   build logs on the `build-results` branch).
2. **Splitscreen proof**: two views of P1 (top/bottom) from the frame loop in
   `CryGame/Game.cpp`, HUD in each view. Tests whether the 3D engine copes with
   several cameras per frame.
3. **Real players 2-4**: extra player bodies on the local server, XInput pads
   (pad N = player N), per-player camera and HUD, single-player script patches.
4. **Area 51 feature set**: players/inputs screen, drop-in/out with START,
   downed/revive, enemy scaling and co-op difficulty.

## Known risks
- The source is version 1.33 (build 1395). Retail Steam/GOG is 1.4, and the
  engine interfaces may differ, so CryGame.dll built here may need the matching
  engine DLLs.
- The 3D engine may cache per-frame state for a single camera.
- Single-player scripts and AI assume one player.
