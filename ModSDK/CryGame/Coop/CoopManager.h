//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: local players 2-4, splitscreen views,
// drop-in/out, downed/revive and enemy scaling.
//
// P1 is the normal single-player client. Players 2-4 are extra player
// entities on the local server, driven straight from their pads.
//////////////////////////////////////////////////////////////////////
#ifndef COOP_MANAGER_H
#define COOP_MANAGER_H

#ifdef FC_LOCAL_COOP

#include "CoopInput.h"
#include <vector>
#include "XEntityProcessingCmd.h"

#define COOP_MAX_PLAYERS 4

// Health after a revive, and the least a checkpoint saves a player with: 153 = four
// rifle hits (0.35 = 89 was gone after three).
static const float kReviveHealthPart = 0.6f;

struct IScriptSystem;
// The engine's IScriptSystem::GetGlobalValue(int/float) reads the wrong stack
// slot when Lua is running (class loads, script callbacks): numbers are read
// through a table instead.
bool CoopGetNumber(IScriptSystem *pSS, const char *szName, float &fVal);
bool CoopGetNumber(IScriptSystem *pSS, const char *szName, int &nVal);
#define COOP_ONLINE_BUTTON_NAME "CoopOnlineButton"        // ONLINE CO-OP, the same way
#define COOP_MENU_BUTTON_NAME "CoopSplitscreenButton"      // one per menu screen: the screen name follows
#define COOP_DISPLAY_BUTTON_NAME "CoopDisplayModeButton"

float CoopAngle180(float f);   // degrees into -180..180
const float *CoopPlayerColor(int nSlot);   // r, g, b of a player's number, markers and menu parts

class CXGame;
class CPlayer;
struct IEntity;
struct ICVar;
struct ICryCharInstance;

struct SCoopRect
{
	int x, y, w, h;
};

struct SRouteStep;
struct SChatCanvas;
struct SChatShow;
struct WeaponInfo;
struct WeaponParams;

struct SCoopPlayer
{
	bool        bActive;         // slot is in the game
	EntityId    id;              // player entity (P1: the client's player)
	int         nPad;            // XInput pad, -1 = none
	float       fJoinTime;
	// Downed/revive.
	bool        bDowned;
	float       fDownedTime;     // when they went down
	float       fReviveProgress; // 0..1
	// Pad state kept between frames.
	bool        bSprint;
	bool        bAiming;
	bool        bBinoc;          // players 2-4: binoculars up (D-pad left)
	bool        bHeat;           // players 2-4: heat goggles on (D-pad right)
	int         nZoomEvent;      // zoom to send in this player's turn (1 on, 0 off, -1 none)
	float       fZoom;           // players 2-4: current aim zoom of their view (1 = none)
	string      szSwapHint;      // "drop X, take Y" while they stand at a new weapon with full slots
	float       fSwapHintUntil;
	string      szSwapLabel;     // players 2-4: HUD use text set during their turn
	float       fSwapLabelUntil;
	string      szNearLabel;     // "open the door" text for a door they touch (2-4), a button somebody else stands at (all)
	float       fBackHeld;       // seconds BACK has been held (leave game)
	bool        bJoinWaits;      // put in on the co-op screen during a cutscene: comes in after it
	bool        bRemote;         // plays on another PC (CoopOnline.cpp)
	bool        bLeftPlace;      // not playing now, but they did: their controller gets this place back
	Vec3        vDownPos;        // where they went down (revive there or at the body)
	int         nReviver;        // slot holding USE on this downed player now (-1 = nobody)
	int         nHelperNear;     // slot standing close enough to revive (-1 = nobody)
	int         nLastWeapon;     // weapon held before going down (-1 = none)
	int         nFootWeapon;     // last weapon held on foot (a vehicle's gun never counts)
	float       fStandUntil;     // after a revive: keep trying to stand up until this time (0 = done)
	bool        bBledOut;        // down too long: out until the checkpoint restart, no revive
	bool        bWaitsBack;      // bled out with BLED-OUT RESPAWN on: comes back after the wait (also when it is switched off meanwhile)
	bool        bRagdoll;        // down as a limp body (the living physics comes back on revive)
	bool        bSlideStopped;   // the limp body lies and was sliding away: held still
	bool        bFalls;          // hit high up (off a glider): the body still falls, its place comes when it lies
	bool        bFarOff;         // it lies now: is a teammate near enough to come? (SettleFallen)
	float       fBodyAt;         // when the body went limp
	int         nBodyFixes;      // times made limp again or pushed over
	float       fWeaponRefreshAt; // players 2-4: put the weapon away and take it out again at this time (0 = no)
	float       fWeaponCheckAt;  // after a revive: is the weapon back in their hands? (0 = no)
	float       fProtectUntil;   // just revived: takes no damage until then (0 = no)
	int         nWeaponTries;    // times it was taken out again
	bool        bBackCombo;      // BACK held together with another button (not a teleport tap)
	float       fNextTeleport;   // BACK tap teleports to player 1 again from this time
	Vec3        vSpawnPos;       // where they were put at a spawn
	float       fSpawnCheck;     // then: still there and in player 1's view or inside something: moved (0 = done)
	// Riding along in a vehicle (players 2-4 in a seat the vehicle has no room for).
	EntityId    idRide;          // vehicle entity, 0 = not riding
	int         nRideSeat;       // place in the vehicle (0 = first free place)
	int         nRideWeapon;     // weapon held before getting in (-1 = none)
	float       fRideCheckAt;    // after a use press: get in if the game did not seat them (0 = no)
	float       fAutoRideUntil;  // after a spawn or load: get into player 1's vehicle until then
	EntityId    idInVehicle;     // the game's vehicle they were in last frame (0 = none)
	EntityId    idExitVehicle;   // just got out of it: checked they are not standing on it
	float       fExitCheckAt;
	float       fRideSince;      // when they got in (use within a moment does not get out)
	float       fRideYaw;        // the vehicle's heading last frame (the look turns with it)
	string      szRideAnim;      // the sitting animation that played
	int         nRideAnimTries;  // times the sitting animation was started again
	// Crouch button (pad B / Circle): a tap crouches, holding it lies down.
	float       fWeaponHeld;     // weapon button: seconds held, -1 = not held (tap = next weapon, hold = drop)
	bool        bWeaponDropped;  // this hold already dropped the weapon
	float       fDropLogAt;      // after a drop: list the pickups lying near them at this time (0 = no)
	int         nDropPickups;    // result of that listing (-1 = not yet), for the self-test
	int         nDropWeaponAfter;
	float       fBHeld;          // seconds held, -1 = not held
	float       fSteer, fSteerAt; // how far the stick steers (0 to 1, BuildPadCmd) and when it did (CoopSeconds)
	float       fLadderJump;     // jump was last held on a ladder (CoopSeconds), 0 = long ago
	Vec3        vLadderOff;      // (where they were then)
	float       fLadderOff;      // jump pressed on a ladder: seconds left of being pushed off it
	bool        bBProne;         // this hold made them lie down
	// Tracker: last logged values (coop_tracker.log).
	int         nTrkHealth, nTrkArmor, nTrkStance, nTrkLight, nTrkVehicle, nTrkAlive;
	CXEntityProcessingCmd cmd;
};

class CUISystem;
class CUIWidget;
class CCoopManager
{
public:
	CCoopManager(CXGame *pGame);
	~CCoopManager();

	void Init();
	void ShutDown();

	// Every frame, also in menus and while paused: pads, F2 and the players screen.
	void PreUpdate();

	// Game loop hooks.
	void UpdateBeforeClient();     // pads, drop-in/out, P1 pad input
	void UpdateAfterClient();      // players 2-4 movement and actions

	// Rendering. Render() replaces ISystem::Render() and the HUD update for the frame.
	void AnimateSeen(IEntity *pE);   // splitscreen: move this body now if any view sees it (called before the engine does)
	void AnimateSeenThings();        // the same for animated things that are no people, after the engine's update
	bool IsSplitActive();
	bool CanRenderSplit();
	void TrackerSnapshot(const char *szWhy);   // F7: every player's state into coop_tracker.log   // the game window has the focus and is not minimized
	void Render(bool bRenderFrame, bool bUpdateHud);

	// Who counts as "my player".
	bool IsLocalPlayer(EntityId id) const;
	bool IsPartnerEntity(EntityId id) const { return IsCoopOn() && IsLocalPlayer(id); }   // players 2-4 in a co-op game
	// Level scripts: co-op patches for the game's entity scripts (triggers,
	// damage areas, vehicles, AI) - see CoopLevel.cpp.
	void OnEntityScriptLoaded(const char *szClass);   // an entity class's script was just loaded
	void UpdateLevelScripts();                        // once a second in a game
	void UpdateGliders();                             // a glider for every player where the level has one
	bool SaveAllPlayers(struct tPlayerPersistentData *pP1Data);   // end of a level: player 1's things as player 1's, partners' own kept (false: not a co-op game)
	IEntity *GetP1Entity() const;                     // co-op: the real player 1, also in a partner's turn (0: not a co-op game)
	int  PrepareSave();                               // a checkpoint is being saved: nobody saved as down (returns how many changed)
	void FinishSave(int nOldHealth);
	bool IsRenderingViews() const { return m_bRenderingViews; }
	int  GetPlayerCount() const;
	int  GetSlotOfEntity(EntityId id) const;
	void NetLadderSays(CPlayer *pPlayer, int nWeapon);   // joined PC: somebody else is on a ladder only when the host has them on it
	float SteerAmount(int nEntity);     // the driver's stick: 0 to 1 of full steering, 1 = a key or switched off
	void LadderMove(CPlayer *pPlayer, bool bJump, bool bForward);   // each move: jumping off a ladder (host and joined PC)
	bool ReviveTargetNear(int nSlot);   // a downed teammate in revive range: USE revives only
	const SCoopPlayer &GetSlot(int n) const { return m_players[n]; }

	// Damage and difficulty.
	float GetEnemyHealthScale() const;
	bool  OnLocalPlayerDamaged(CPlayer *pPlayer, int &nNewHealth); // false = keep normal death

	// Screen effects that break splitscreen are turned off while it is on;
	// this puts the player's own values back (before the config is saved).
	void RestoreScreenEffects();

	// Players & inputs screen (F2, BACK+START on a pad, or coop_menu 1).
	// While it is open a single-player game is paused.
	bool IsMenuOpen() const { return m_bMenuOpen; }
	void OpenMenu();
	void OpenControlsPage(int nSlot);
	void TestLookAt(int nPlayer, const char *szTarget);
	static bool CoopCarries(CPlayer *pP, int nWeapon);   // has this weapon in a slot
	bool IsHandWeapon(int nWeapon) const;               // not a gun fixed to a vehicle, a stand or a mutant
	int CountHandWeapons(CPlayer *pP) const;
	void DropVehicleGuns();
	void BeforeSoloHud();   // one full view: the use text with the pad's own button
	void OnWeaponDropping(EntityId id, const char *szWeapon);
	void TestFetchEnemy(int nPlayer, const char *szTarget, int nPose = -1);   // tester step "fetch"   // tester tool coop_look   // tester tool coop_ctl_open
	void CloseMenu(bool bApply);
	void DrawMenu();

	// Co-op session: the game was started or loaded from the splitscreen co-op
	// screen. Single player (started from the SINGLEPLAYER menu) has no partners,
	// no drop-in and its own saves; co-op saves go to savegames_coop.
	bool IsCoopSession() const { return m_bCoopSession; }
	string KeyNameOf(int nAction);                                  // player 1's keyboard key (or mouse button) for a game action, as set in the options
	bool KeyHeldFor(int nAction);                                   // is one of those keys down
	void PromptWords(wstring &sz);                                  // a translated HUD text: "USE_KEY" becomes the button or key of whose view it is
	int  GetViewFrameIds();        // render frame counts all split views of a frame used (0 = one view)
	int  OwnWeapon(int nSlot, CPlayer *pPlayer);  // their own weapon for when they are on foot again (-1: none)
	void SayNotSaved();                          // the checkpoint could not be written
	string SavedWeapons();                       // for a save: the own weapon of whoever has a seat, a gun or a ladder
	void SavedWeapons(const char *sz);           // ... read back, 0: an older save without them
	bool UseCoopSaves() const;                   // save/load path and the save list
	bool LevelOfSave(const char *szFile, string &szLevel, string &szMission);   // from the name of a checkpoint (false: it says nothing)
	bool CoopGameRunning() const;                // a co-op game is being played (maybe paused)
	void OnStartOrLoad(bool bStartLevel);        // StartLevel / LoadGame message is being run
	void FlushLights();                                              // one full view is drawn instead of the split ones
	void MenuPageOpened(const char *szName);     // a page of the game's menu was opened (its own script has run)
	void OnMenuWidgetCommand(const string &szName); // a main menu button was clicked
	// Players 2-4's weapon updates run with that player as the local one (first-person
	// fire animations, muzzle flash, their own first-person weapon). Returns the id to restore.
	EntityId BeginPartnerScope(EntityId id);
	EntityId GetActivePlayerId() const;
	// Menu background picture (the mod's own art): texture id, 0 if missing, and the
	// texture coordinates {s0, t0, s1, t1} that fill the screen without stretching.
	int  GetMenuBackground(float uv[4]);
	bool IsInMenuOverlay() const;
	void UpdateCheckpointClick(bool bOnlyMake = false);  // pause menu: one click on a checkpoint loads it
	void ShowCoopMenuButtons();   // the pause/death screens hide buttons they don't know
	void LayoutPauseMenu();       // pause menu's middle panels moved clear of the mod's panel
	// The ONLINE CO-OP screen (CoopOnlineMenu.cpp), a page of the co-op screen.
	enum { PAGE_ONLINE = 4, PAGE_PROFILES = 5 };
	void OnlineMenuOpen();
	void OnlineMenuClose();
	void OnlineMenuFrame();
	void OnlineMenuUpdate();
	void OnlineMenuPress(int nItem);
	// Online chat: CoopChat.cpp (drawing), CoopChatMenu.cpp (its settings page, inside the ONLINE screen)
	void ChatWrap(const string &szText, float fMaxW, float fSize, float fTx, std::vector<string> &rows, float fFirstOffset);
	void DrawChatCanvas(const SChatCanvas &c, const SChatShow *pLines, int nLines, const char *szTyping);
	void DrawChat(int nSlot, bool bWhole);
	bool ChatSceneUp() const { return IsCutscene() || IsVideoUp(); }
	bool SetSizeOverride(bool bOn);   // returns the old value (CoopManager.cpp)
	bool ChatMenuActive() const;
	void ChatMenuOpen();
	void ChatMenuClose();
	void ChatMenuUpdate();
	void ChatMenuDraw();
	void OnlineMenuDraw();
	void OnlineBanner();
	void DrawMenuLabel();   // "Splitscreen Co-op by VortexHyperBeast" + version, top right of the menus   // the client's player right now (a partner during their turn)
	void EndPartnerScope(EntityId idPrev);
	void EndGameToMainMenu();
	void RequestFinalEnd() { m_bFinalEnd = true; }   // the last video is over (CoopStory.cpp)
	void CleanMainMenu(bool bWasCoop);
	void EndOfFrame();                           // ... and the game ends here, outside of any script or cutscene
	void CycleDisplayMode();                     // Options > Video: FULLSCREEN / WINDOWED / BORDERLESS
	const char *GetSessionPlayerModel(int nSlot) const; // skin for the player, 0 = game default

	// Console commands.
	void Join(int nSlot, int nPad = -1);   // nPad -1 = the slot's saved controller
	void Leave(int nSlot);
	int  JoinRemote(int nWant);     // a player from another PC: their slot (nWant if free), -1 = full
	void NetHostMe(int nSlot);       // a joined player's own health, weapons and ammo, to their PC
	void NetReadMe(CStream &stm);
	void NetApplyMe(int nSlot);
	void NetNotice(const char *szWhat, int nSlot, const char *szName);   // "NAME left" on every screen
	bool HasBody(int nSlot) const;  // in the level and not dead
	int  GetLevelCounter() const { return m_nLevelCounter; }
	bool KeepPlayer(int nSlot, struct tPlayerPersistentData &d, int &nHealth, bool &bDown);   // what they carry, nothing about them changes
	void GiveKept(int nSlot, struct tPlayerPersistentData &d, int nHealth);   // ... back (health 0 = full, -1 = as after a revive)
	void KeepSeated(int nSlot, class CPlayer *pOld);    // a checkpoint's body held in a vehicle, before a new one takes its place
	bool GiveSeated(int nSlot, class CPlayer *pNew);    // ... and its weapons and health to the new one
	void TidyKept(int nSlot, class CPlayer *pPlayer, struct tPlayerPersistentData &d);
	void StartOnlineLevel(const char *szLevel);
	void HandleConsoleCommands();   // coop_join / coop_leave / coop_status
	void SaveCoopSettings();   // coop_settings.cfg: the co-op screen's choices
	void LoadCoopSettings();
	void UpgradeCoopSettings();
	void CheckSettingsFile();  // coop_settings.cfg edited while playing: read again
	void DumpStatus();

	CCoopInput &GetInput() { return m_input; }

	// Binocular tags (as the game's binoculars mark enemies on the radar): an
	// enemy any player looks at through binoculars stays on every player's radar
	// while it lives. GameRadar draws the ones the game's own list leaves out.
	const std::vector<EntityId> &GetBinocTags() const { return m_binocTags; }
	void PruneBinocTags();               // dead or removed enemies leave the tag list
	void NoteGameRadarEntity(EntityId id);   // solo: the game's own binocular tags (log only)
	bool IsBinocTagAlert(EntityId id);   // the tagged enemy is after a player (red icon)

	// Viewport hook state (used by the renderer hook).
	static bool      s_bViewportOverride;
	static SCoopRect s_viewport;
	static void GetScreenSize(IRenderer *pRenderer, int &w, int &h);   // the real screen size (not the view's)
	// A player in somebody else's game (CoopNetPlayers.cpp): this PC's player is m_players[0]
	// whatever their number; the host's game decides, here is only their own share.
	bool IsGuest() const { return m_bGuest; }
	void GuestBegin();
	void GuestEnd();
	void NetHostPlayers();
	void NetHostExtras();         // flashbang, last level's results
	void NetTeamDirty();
	bool NetBodyMaySend(IEntity *pEnt, CPlayer *pPlayer);
	BYTE NetLimpMask() const;
	bool NetUseHeld(int nSlot = 0);
	friend struct SCoopLocalAs;
	int  NetSlot(int nHost) const;     // guest: the host's slot number <-> the one here
	int  CfgSlot(int nSlot) const;     // whose settings on this PC (CoopNetCouch.cpp)
	Vec3 &NetLook(int nSlot) { return m_players[nSlot].cmd.GetDeltaAngles(); }
	CXEntityProcessingCmd &NetCmd(int nSlot) { return m_players[nSlot].cmd; }
	void NetSay(const char *sz);
	void NetTestReport();
	void NetStealth();                 // CoopNetExtra.cpp
	void NetTestDo(int nWhat, const void *pData, int nSize);
	bool NetTestCompares();
	void NetTestCompare(int nPC);
	void NetTestThings(int nPC, const void *pData, int nThings);
	void NetTestTick();
	int  CarRiders(IEntity *pV);        // who rides along on it (one bit each)
	void NetShowLabel(int nSlot, const char *sz);
	bool NetSceneUp();                 // host: nobody comes in now, a cutscene plays
	void NetPlayersMessage(int nFrom, class CStream &stm);
	int  NumOf(int nSlot) const;       // the number (1-4) everybody knows a player by
	string NameOf(int nSlot) const;    // their name, "" = none (CoopProfiles.cpp)
	string PlayerName(int nSlot, bool bMid = false) const;   // ... or "Player 2" (bMid: "player 2")
	string TagName(int nSlot) const;   // ... or "P2"
	void NameTable(string *pOut) const;
	void UpdateNames();                // online: the names go around
	void UpdateProfiles();             // every frame: settings of a player with a profile go into it
	void ProfileTestStart(bool bResults = false);           // coop_selftest=profiles
	void DrawNetWait();                // "Waiting for P2 ..." (CoopNetSave.cpp)
	EntityId NetGunOf(int nSlot, bool bAny);   // online: the mounted gun a player uses, 0 = none (CoopNetDrive.cpp)
	void NetDriverGone(int nSlot);
	void NetDriverBack(int nSlot);
	void NetRegroup(int nSlot);               // host: back after a lost connection, the team may be far away
	bool NetP1Lives();
	void NetCheckOut();                       // host: whoever just got out of a vehicle stands in a free place
	bool NetBadSpot(int nSlot, IEntity *pMe, IEntity *pVeh, const char *&szWhy);
	EntityId NetWheelOf(int nSlot);            // the vehicle a joined player drives, 0 = none or a glider
	const char *NetLabel(int nSlot);   // the use text for a player on another PC (CoopNetWorld.cpp)

private:
	const char *ScriptLabel(int nSlot);                             // use text the scripts set for a player 2-4, 0 = none now
	void FindHudLabelOwner();          // who the HUD's use text ("Press USE ...") belongs to
	int  UseNearby(CPlayer *pPlayer, bool bUse, string *pLabel);   // players 2-4: use / find usable things they touch
	float GetAimZoom(CPlayer *pPlayer); // players 2-4: zoom of their weapon when aiming
	void  DropViewLayers(CPlayer *pPlayer);     // own player down: game's scope and binoculars off
	bool  CanAim(CPlayer *pPlayer, bool bScopeOnly);
	void  CheckGunShown();                                     // every player on this PC sees the gun they hold
	void  ScopeMoves(int nSlot, CPlayer *pPlayer);              // walking takes the scope down, as in the original
	void  AimState(int nSlot, CPlayer *pPlayer, bool bScope);   // aiming / no running while it lasts
	void         GunToSights(int nSlot, CPlayer *pPlayer, bool bScope);     // iron sights: the gun up (players 2-4)
	bool  HasScope(CPlayer *pPlayer);   // the weapon in hand aims through a scope picture (not iron sights)
	void  PadAimP1(CPlayer *pP1);      // player 1 on a controller: aim while the trigger is held
	int   ScopeStep(int nSlot, CPlayer *pPlayer);  // the zoom step of their scope, from 1
	void  ScopeButtons(int nSlot, CPlayer *pPlayer, SCoopPadState &pad, unsigned int nKeep);   // D-pad up / down zooms in a scope
	bool  IsScoped(int nSlot, CPlayer *pPlayer);   // players 2-4: looking through it now
	void ReregisterForView(IEntity *pEnt, const CCamera &cam);
	void NearThings(int nSlot, const CCamera &cam);   // before a view: things near it can't be taken for far away
	void NearThingsBack();                            // after it
	string   m_szHudLabel;
	bool     m_bHudLabel;
	bool     m_bHudLabelShown;   // a view's HUD showed (and cleared) the use text this frame
	EntityId m_idHudLabelOwner;

	bool IsCoopOn() const;          // co-op allowed and this game is a co-op game
	bool InGameNow();               // a level is running, not in a menu or cutscene
	bool CanSpawnNow();
	IEntity *SpawnPlayerEntity(int nSlot, IEntity *pNear, bool *pBroughtBack = 0);
	void DrawFlash(int nSlot);
	void FollowP1Teleport(CPlayer *pP1);
	bool SameRoom(IEntity *pA, IEntity *pB);
	void HintLeftBehind(CPlayer *pP1, float fFrameTime);   // "tap BACK: to player 1"
	void ToggleGadget(int nSlot, CPlayer *pPlayer, int nItem);
	void UpdateGadgets(int nSlot, CPlayer *pPlayer, float fFrameTime);
	void PollGameBinoculars(bool bNow);   // one player: the game's own binoculars up or down
	void DrawGadgets(int nSlot, EntityId idSelf);
	void ScanBinocTags(int nSlot, EntityId idSelf);   // in the player's view, binoculars up
	bool IsTaggableEnemy(IEntity *pE);
	const char *TagRejectReason(IEntity *pE);   // 0 = taggable, "" = not an enemy, else why not
	std::vector<EntityId> m_binocTags;
	std::vector<EntityId> m_gameRadarSeen;
	bool  m_bGameBinoc;      // one player: the game's own binoculars are up
	float m_fGameBinocAt;
	float m_fTagScanAt[COOP_MAX_PLAYERS];
	void DrawMates(int nSlot, EntityId idSelf);   // teammate markers (name, distance, downed) in a view
	void CopyLoadout(CPlayer *pFrom, CPlayer *pTo);
	void RemovePlayerEntity(int nSlot);
	void CheckPlayers();
	void BuildPadCmd(int nSlot, CPlayer *pPlayer, const SCoopPadState &pad, CXEntityProcessingCmd &cmd, float fFrameTime);
	void UpdateDowned(int nSlot, CPlayer *pPlayer, float fFrameTime);
	void UpdateRevive(float fFrameTime);
	int  PickReviveTarget(int nBy);              // the downed teammate they look at, else the nearest (-1 none)
	bool FloorUnder(const Vec3 &vFrom, float fDepth, IEntity *pSkip, float &fZ, bool bSolid = false);   // bSolid: no vehicles and loose things
	bool BesideMate(int nSlot, int nBy, Vec3 &vOut);
	bool SettleFallen(int nSlot, CPlayer *pPlayer, const Vec3 &vMin, const Vec3 &vMax, float fSpeed);
	Vec3 TestSpotBeside(int nSlot, IEntity *pEnt);   // self-tests: level ground next to a downed player
	void MakeLimp(IEntity *pEnt, bool bAnew);
	void MakeLiving(IEntity *pEnt, const Vec3 &vPos);
	void RumbleWhenHurt();
	void UpdateNetClient();
	void NetHostBodies();
	void NetWriteTeam(CStream &stm);
	void NetReadTeam(CStream &stm);
	void UpdateCouch(float fFrameTime);   // guest: this PC's second, third and fourth player (CoopNetCouch.cpp)
	float BleedTime() const;           // (the host's settings count)
	float RespawnTime() const;
	bool  m_bGuest, m_bGuestTeam;
	float m_fNetBleed, m_fNetRespawn;
	void UpdateLimpBody(int nSlot, CPlayer *pPlayer);
	void CheckRevivedWeapons();                  // nobody stays empty-handed after a revive
	float HeadOverGround(CPlayer *pPlayer);
	Vec3 ReviveSpot(int nSlot, IEntity *pEnt, int nBy);
	Vec3 ReviveSpotRaw(int nSlot, IEntity *pEnt, int nBy);
	bool BodyRests(int nSlot) const;
	Vec3 DownedPlace(int nSlot, IEntity *pEnt);
	void BodyTestDown(int nSlot);                // self-test "bodies"
	int  RespawnTestStep(int nStep, int nSlot, char *szText, int nText);
	int  GunSeatTestStep(int nStep, int nSlot, char *szText, int nText);   // self-test "gunseat" (kind 2 of "seats")
	int  GunSeatGunner(IEntity *pV);   // slot of the player at the vehicle's gun seat, -1 = nobody
	int  SeatsTestStep(int nStep, int nKind, int nSlot, char *szText, int nText);   // self-test "seats"
	void SeatsEverybodyOut();
	void TestLineUp();                       // tester coop_event=lineup
	void ReportAfterLoad();                  // log: who is armed after a start or load
	int  RespawnDefault();                       // what DEFAULTS on the co-op screen makes of BLED-OUT RESPAWN (0 = off), -1: no screen now
	int  BodyTestStep(int nStep, int nKind, int nSlot, char *szText, int nText);   // -1 nothing to say, 0 PASS, 1 FAIL, 2 SKIPPED
	int  m_nReviveTarget[4];                     // per player: whom they would revive now (-1 nobody)
	void CountStat(int nSlot, const char *szWhat);
	void TakeStats();
	void DrawStats(int nViews, const int *slots);
	void LeaveMountedGun(int nSlot, CPlayer *pPlayer, const char *szWhy);   // and off a ladder
	void LeaveLadder(int nSlot, CPlayer *pPlayer, const char *szWhy);
	void PushOffLadder(int nSlot, CPlayer *pPlayer);
	void ShiftDownedClocks(float fBy);       // time that passed in the pause does not count for who is down
	void CheckDownedMoved(bool bCutsceneEnd);    // a level event moved a downed player
	bool IsHighUp(CPlayer *pPlayer);         // on a ladder or in the air: nobody can be put next to them
	int  MixTestStep(int nStep, int nSlot, char *szText, int nText);   // self-test "mix" (CoopMix.cpp)
	void AddMixTest();
	void GoDown(int nSlot, CPlayer *pPlayer, bool bBodyDone = false);
	void ReviveSlot(int nSlot, CPlayer *pPlayer, const char *szHow);
	void UpdateDamageHook();
	void DrawReviveBars(int nViews, const int *slots);
	void LogModules();
	bool TeleportToP1(int nSlot);
	bool TeleportP1ToTeammate();     // T key: player 1 next to the closest teammate
	int  FindFreeSpot(IEntity *pTarget, IEntity *pMe, float fPreferDeg, float fPreferDist, Vec3 &vOut);
	int  FindFreeSpotPass(IEntity *pTarget, IEntity *pMe, float fPreferDeg, float fPreferDist, bool bLoose, Vec3 &vOut);
	bool InBadZone(const Vec3 &v);
	float BadZoneDepth(const Vec3 &v);
	bool EyeBlocked(const Vec3 &vFeet, float fYaw, IEntity *pSkipA, IEntity *pSkipB, float *pDist, float *pDeg, float fScale = 1.0f);
	IEntity *LivingAt(const Vec3 &vFeet, IEntity *pSkipA, IEntity *pSkipB, float fRadius);
	bool SpotSafe(const Vec3 &vFeet, IEntity *pSkipA, IEntity *pSkipB);   // not steep, no drop beside it
	bool PlaceTaken(const Vec3 &vFeet, IEntity *pMe, float fRadius);
	IEntity *BodyBlockedAt(const Vec3 &vFeet, IEntity *pSkipA, IEntity *pSkipB);
	int  PlaceNextTo(CPlayer *pMe, IEntity *pTarget, Vec3 &vOut);
	bool SwimSpot(IEntity *pTarget, IEntity *pMe, Vec3 &vOut);
	int  UseTriggers(int nSlot, CPlayer *pPlayer, bool bUse, string *pLabel);   // use-button triggers (buttons, elevators)
	// Riding along in vehicles (players 2-4).
	IEntity *FindRideVehicle(CPlayer *pPlayer, float fRange, bool bNeedCoopUser);
	bool StartRide(int nSlot, CPlayer *pPlayer, IEntity *pVehicle, const char *szWhy, bool bAlong = false);   // bAlong: none of the game's own seats
	Vec3 &RideLook(int nSlot);
	Vec3 m_vP1Ride;                  // where player 1 was put while riding along (online)
	int  TakeGameSeat(int nSlot, CPlayer *pPlayer, IEntity *pVehicle, const char *szWhy, bool bGun = false);
	bool RideToGunSeat(int nSlot, CPlayer *pPlayer);   // seat change button of a rider along: to the Buggy's gun seat   // the vehicle's own free seat (1 gunner, 2 passenger, 0 none)
	bool StartRideAnim(int nSlot, CPlayer *pPlayer, IEntity *pVehicle);   // sitting pose: the vehicle's own, else a crouch
	void EndRide(int nSlot, CPlayer *pPlayer, const char *szWhy, bool bPlaceOutside = true);
	void UpdateRide(int nSlot, CPlayer *pPlayer);
	Vec3 RideSeatPos(IEntity *pVehicle, int nSeat);   // world position of a rider's seat
	Vec3 RideFacing(IEntity *pVehicle);              // riders' angles (as the driver's)
	void TrackPlayers();             // coop_tracker.log: state changes of each player
	void UpdatePlayerFixes(int nSlot, CPlayer *pPlayer);   // flashlight beam, after-load repairs
	void HudStateIn(int nSlot);      // the HUD's smoothed bars are kept per player
	void HudStateOut(int nSlot);
	std::vector<EntityId> m_aiTargetShooter;   // tracker: last target of each shooting enemy
	std::vector<EntityId> m_aiTargetLast;
public:
	void NoteSeatKey(EntityId id, bool bDown);         // host: a rider's seat change button, from any PC or the keyboard
	bool IsRiding(EntityId id) const;          // player 2-4 riding along in a vehicle
	void ShotNearChain(IEntity *pShooter, const Vec3 &vFrom, const Vec3 &vDir, float fDist);   // Coop_ShotNearChain in CoopLevel.lua
	void BlastNearChain(IEntity *pShooter, const Vec3 &vPos, float fRadius);
	// Rockets and launched grenades of co-op players, for the tracker.
	void NoteLaunch(IEntity *pShooter, IEntity *pShell, const Vec3 &vDir);
	void NoteNoLaunch(CPlayer *pPlayer, const WeaponInfo &wi, const WeaponParams &wp);
	void NoteBlast(IEntity *pShooter, IEntity *pShell, const Vec3 &vPos);
	void UpdateShells();
	void TrackAIShot(IEntity *pShooter, IEntity *pHit, float fDist, int nHits);   // tracker: an enemy's shot
	void TrackHit(IEntity *pShooter, IEntity *pTarget, float fDamage);          // tracker: a bullet reached a player
	void OnGrenadeThrown(IEntity *pThrower);                                   // a co-op player threw a grenade
public:
	bool IsPlayerDowned(EntityId id) const;   // downed players cannot move, shoot or use
	void CorrectAIFire(IEntity *pShooter, Vec3 &vFireDir);   // enemies aim at players 2-4 as at player 1
private:
	void GetViewRect(int nView, int nViews, SCoopRect &rc);
	void SetActiveLocalPlayer(EntityId id);
	void CheckP1Lost();
	void RenderView(int nSlot, const SCoopRect &rc, bool bFirst, bool bUpdateHud);
	void DrawCoopHud(int nSlot, const SCoopRect &rc);
	void DrawNotice(const char *szText, float fY);
	CPlayer *GetPlayer(EntityId id) const;
	IEntity *GetEntity(EntityId id) const;
	EntityId GetP1Id() const;
	void InstallViewportHook();
	void InstallLightHook();
	void BeginLightFrame();
	void FeedLights(int nSlot, const CCamera &cam, bool bFirst);     // this view's lights into the engine's list
	bool LightRoomSeen(IEntityRender *pEnt, bool bNeighbours);       // its room was seen in any view of the last picture
	void ReplayLights();
	float Now() const;
	int  GetSlotOfPad(int nPad, bool bActiveOnly) const;
	void LoadPadAssignment();
	void SavePadAssignment();

	// Players & inputs screen.
	void UpdateMenu();
	unsigned int m_nPadSwallow[COOP_MAX_PADS];   // buttons held since a menu was up: the game does not see them until released
public:
	// The game's own menus with a controller (called by CUISystem::Update).
	void PadMenuTick(CUISystem *pUI, bool &bDown, bool &bUp, int &nWheel, bool &bEsc);
private:
	bool PadWidgetCentre(CUISystem *pUI, CUIWidget *w, float &cx, float &cy);
	bool PadWidgetClickable(CUISystem *pUI, CUIWidget *w);
	CUIWidget *PadBackTarget(CUISystem *pUI, float &cx, float &cy);
	void MenuSelfTestStart(bool bPages);   // coop_selftest=menu / pages
	void MenuSelfTestTick();
	void PagesTestTick();       // coop_selftest=pages
	int  MenuGameNext(int nFrom, int nDx, int nDy) const;   // co-op game page: the button a D-pad press goes to
	int *MenuOptionValue(int nButton);                      // the value behind an option button (0: not an option)
	void TestMenuOption(const char *szWhat);                // tester: coop_event=option:NAME[=VALUE]
	void TestLoadSave(const char *szWhich);                 // tester: coop_event=load[:N|:NAME]
	void LoadCheckpoint(const char *szSave);                // the pause menu's LOAD
	void MenuSignature(CUISystem *pUI, char *szOut, int nSize);
	void ScanLevels();
	void UpdateDisplay();          // borderless window, screen effects off in splitscreen
	void UpdateCutscene();
	void OnCutscene(bool bStart);  // the team at the start and end of a cutscene (CoopStory.cpp)
	void UpdateStory();            // players outside the map: back to the team
	bool BringToTeam(int nSlot, CPlayer *pPlayer, IEntity *pNear, const char *szWhy);   // far from the team after a load
	void CheckTeamAfterLoad(int nSlot);
	void BoardAfterRevive(int nSlot, EntityId idBoat);
	bool BackToTeam(int nSlot, CPlayer *pPlayer, const char *szHow, bool bNow);
public:
	bool ReviveForSave();                             // false: no checkpoint now
private:
	void UpdateHold();             // after a long jump: kept in place until the ground is solid
	bool FindFloorNear(const Vec3 &vPos, int nSlot, Vec3 &vOut);
	void UpdateTeamPlaces();       // the delayed part of the two above
	void UpdateFloors();           // solid ground around every player, rescue from below the level
	bool OverWater(const Vec3 &vPos, IEntity *pMe, float &fSurface);
	bool InReviveReach(int nBy, IEntity *pDowned, const SCoopPlayer &d, bool bBusy);   // bBusy: nBy is reviving them already
	void CheckAfterCutscene();     // 2 s after a scene: anybody still down is logged
	void VoteTick();               // every frame: the scene's vote (CoopVote.cpp)
	void VotePads(int nKind, bool bNew);   // hold A = a vote to skip
	void VoteCast(int nUnit);      // a PC / player votes to skip the scene
	unsigned VoteUnits() const;    // host: the PCs and local players that watch now (one bit each)
	unsigned     VoteAway() const;     // players of this PC whose controller went away (the others decide)
	void SkipNow();                // the vote is won (or nobody else watches): end the scene
public:
	void SkipKey();                // the game's skip key (space bar, F7)
	bool VideoEatsSwitch();        // ESC during a story video (or just after it): no menu, no end of the video
	int  VoteVideo();              // a video skip from the game's page: 1 = it is a vote now
	void DrawVote();               // "SKIP: 2 of 3" on the screen
	bool VoteNeeded() const;       // more than one PC or player watches
private:
	int  VoteUnit(int nSlot) const;
	void VideoSkip();              // the same in a story video and the credits
	bool IsVideoUp(bool *pCredits = 0) const;   // a story video or the credits fill the screen
	void ClearCarried();
	bool LoadCarried(int nSlot, CPlayer *pNew);    // a partner's own weapons from the level before
	void UpdateWarp();
	IEntity *FindWarpTarget(const char *szWarp, Vec3 &vTo, bool &bFound);
	bool WarpOne(int nSlot, const char *szWarp, int nDoor);
	int m_nSpawnGen;                 // +1 each time players 2-4 are spawned or brought back (a new game, a load)
	IEntity *m_pWarpVehicle;         // the vehicle the last WarpOne went to (0 = none)               // coop_warp / coop_find (tester tools)
	bool VehicleWrecked(IEntity *pVehicle);
	bool VehicleSunk(IEntity *pVehicle);
	bool IsNextToDowned(int nSlot) const;   // a downed teammate's helper or reviver
	void WatchPoses();               // log: how often the people seen really change their pose
	void KeepSeenThings(int nFirstId);   // after the last view: what any view saw counts as seen (lamps, characters)
	void KeepGroundSharp(const Vec3 *pCams, int nCams, float fSight);   // ground near one camera and far from another keeps its sharp texture
	void WatchDropouts(int nSlot, int nIdBefore, bool bFirst);   // log: people and lights missing in a view for a few pictures
	void KeepPartnersAwake();        // wake entities near players 2-4 (the engine wakes only what is drawn)
	void CheckVehicleExits();        // got out onto the vehicle itself (a beached boat): put beside it
	void CheckSpawnPlaces();         // players 2-4 hidden while a cutscene plays
	bool IsCutscene() const;
	void AddMainMenuButton();
	class CUIButton *InsertMenuButton(class CUIButton *pAnchor, bool bBelow, const string &szName, const wchar_t *szUpper, const wchar_t *szMixed, const wchar_t *szTip);
	bool IsGameRunning();          // a co-op game is loaded (the screen applies players instead of going on)
	void AddDisplayModeButton();   // Options > Video: display mode instead of the Fullscreen box   // "Splitscreen Co-op" below "Campaign" in the main menu
	int  MenuSlotOfPad(int nPad) const;
	void MenuPlacePad(int nPad, int nSlot);   // nSlot -1 = back to the tray
	void MenuChipRect(int nPad, float &x, float &y, float &w, float &h) const;
	bool MenuRegionRect(int nSlot, float &x, float &y, float &w, float &h) const;
	bool MenuSettingAt(float x, float y, int &nSlot, int &nSet, int &nDir) const;
	bool MenuSkinRect(int nSlot, float &x, float &y, float &w, float &h) const;
	bool MenuSkinAt(float x, float y, int &nSlot, int &nDir) const;
	bool MenuButtonVisible(int nButton) const;
	void DrawSkinPreview(int nSlot, float x, float y, float w, float h);
	void ReleaseSkinModels();
	int  MenuTexture(const string &szName);   // texture id, 0 = not found
	void DrawPicture(float x, float y, float w, float h, int nTex, const char *szMissing);
	void MenuChangeSetting(int nSlot, int nSet, int nDir);
	bool OnControlsPage() const;
	void MenuApplyBinds();   // a change on the controls page is applied (and saved with the settings) at once
	void MenuBindButton(int nSlot, int nAction, unsigned int nButton);   // swaps with the action that had it
	void MenuControlsUpdate();           // controls page: controllers
	bool MenuControlsClick();            // controls page: mouse, true = used the click
	void DrawControlsPage();
	void MenuSetCount(int nCount);
	void MenuAddPlayer(int nSlot);
	bool MenuRemote(int i) const;                // host: plays on another PC, shown only
	int  MenuRoom() const;                       // places left in the game
	int  MenuNumber(int i) const;                // the number in the game; 0 = has none yet
	void MenuTitle(int i, char *sz, int nSize) const;
	void MenuCloseGuest(bool bApply);
	int  MenuJoinSlot(unsigned int nOn) const;   // whom a free controller plays after A (nOn: bit per controller that answers)
	void MenuRemovePlayer(int nSlot);
	bool MenuHas(int nSlot) const { return nSlot >= 0 && nSlot < COOP_MAX_PLAYERS && m_menuIn[nSlot]; }
	bool MenuGrab();                          // the mouse takes the controller icon under the cursor
	void MenuDrop();                          // and lets go of it
	bool MenuCarry(int nPad);                 // a controller carries its own icon
	int  MenuCarryNext(int nFrom, int nDx, int nDy) const;
	bool MenuLeaveRect(int nSlot, float &x, float &y, float &w, float &h) const;
	int  MenuLeaveAt(float x, float y) const;
	int  MenuDropTarget(float x, float y) const;
	int  MenuButtonAt(float x, float y) const;
	void MenuPressButton(int nButton);
	void MenuStartGame(bool bLoad);
	void ScanCoopSaves();
public:
	void RunScript(const char *szCode);
private:
	int  FindSkin(const char *szModel) const;
	// A skin picked during the game shows at once (CoopSkin.cpp).
	void        UpdateSkins();
	const char *SkinWanted(int nSlot);
	const char *SkinBlocked(int nSlot, CPlayer *pPlayer);   // why the body cannot change now, 0 = it can
	void        ApplySkin(int nSlot, CPlayer *pPlayer, const char *szModel);
	string      SkinProblem(int nSlot, const char *szModel);
	void        TestSkin(const char *szArgs);               // coop_event=skin:N[:K]
	void        SkinTestStart();                            // coop_selftest=skins
	void        SkinTestTick();
	void        SkinTestPick(int nSlot, int nAdd);
	void        SkinTestLook(int nSlot, const char *szWhen, bool bWeapon);
	void        OnlineSkinCommit();
	// Profiles: a name and personal settings that are kept (CoopProfiles.cpp).
	void MenuReload(int i);                       // the screen's copy of a player's settings: from the settings
	void MenuStore(int i);                        // ... and into them
	void OpenProfilesPage(int nFrom);
	void ProfilesBegin();
	void ProfilesUpdate();
	void ProfilesDraw();
	bool ProfileHere(int nSlot) const;            // has a box on the page
	bool ProfileInUse(int nSlot) const;
	int  ProfileSlotOfPad(int nPad) const;
	void ProfileUse(int nSlot, const char *szName);
	void ProfilePress(int nSlot, int nWhat);
	void ProfileTyped(int nSlot);
	void ProfileKey(int nSlot, char c);
	void ProfileMove(int nSlot, int dx, int dy);
	void ProfileMouse(bool bClick);
	void ProfileBack();
	void ProfileApply(int nSlot, const struct SCoopProfile &p);
	struct SCoopProfile ProfileNow(int nSlot) const;
	string ProfileOf(int nSlot) const;            // by settings of this PC (0-3), "" = none
	void ProfileTestTick();
	bool ResultsTestTick();
	int  m_nProfFrom;                             // the page PROFILES was opened from
	void MenuOutline(float x, float y, float w, float h, float t, float r, float g, float b, float a);
	void MenuRect(float x, float y, float w, float h, float r, float g, float b, float a);
	void MenuText(float x, float y, float w, float h, const char *szText, float fSize, float r, float g, float b, float a, int nAlign);

	CXGame      *m_pGame;
	CCoopInput   m_input;
	SCoopPlayer  m_players[COOP_MAX_PLAYERS];
	bool         m_bRenderingViews;
	bool         m_bHookInstalled;
	float        m_fLastSpawnCheck;
	char         m_szNotice[128];
	float        m_fNoticeTime;
	int          m_nNoticeSlot;                    // notice shown only in this player's view (-1 = all views)
	float        m_fNextHookCheck;                 // when to check the damage hook again
	string       m_szDownable;                     // the downable list last given to the scripts
	bool         m_bModulesLogged;
	std::vector<EntityId> m_useTriggers;           // the level's proximity triggers
	std::vector<EntityId> m_keyTriggers;           // card slots
	float        m_fNextTriggerScan;
	bool AtUseTrigger(int nSlot, CPlayer *pPlayer);   // standing at a lever, button or card slot that waits for USE
	float        m_fRestartAt;                     // death: restart from the last checkpoint at this time (0 = no)
	void         RestartAfterDeath(int nSlot);
	void         UpdateRestart();
	void         RespawnBledOut(int nSlot, CPlayer *pPlayer);   // coop_death_restart 0
	float        CoopTextScale() const;
	void CoopLabel(const SCoopRect &rc, float fX, float fY, float fSize, const float *pColor, bool bCentre, const char *szFormat, ...);
	float MenuTextWidth(const char *szText, float fSize);
	void         ResetTimers();                    // the level clock started again
	void         CheckClock();
	void         ForgetBodies();                   // before a level or save loads
	void         UpdateRumble();
	float        m_fLastClock;                     // the level clock last frame
	float        m_fRumbleEnd[COOP_MAX_PLAYERS];   // real time, 0 = still
	int          m_nRumblePad[COOP_MAX_PLAYERS];
	float        m_fPadLost[COOP_MAX_PLAYERS];     // real time their controller went away, 0 = it is there (or never was)
	bool         m_bPadSeen[COOP_MAX_PLAYERS];
	int          m_nMenuRespawn;                   // co-op game page: bled out = 0 checkpoint, 1 back next to a teammate
	int          m_nMenuMarkers;                   // co-op game page: tags over the teammates' heads
	int          m_nMenuText;                      // co-op game page: large co-op texts
	int          m_nMenuHealth;                    // co-op game page: health packs for the whole team
	int          m_nMenuAmmo;                      // co-op game page: ammo pickups for the whole team
	bool         m_bStatsWait;                     // the level's results are in Lua (g_CoopStatLineN)
	float        m_fStatsShown;                    // seconds they were really on the screen
	float        m_fStatsUntil;                    // shown until then (real time)
	char         m_szStats[COOP_MAX_PLAYERS][96];
	int          m_nFrame;
	int          m_nLevelCounter;                  // +1 at each level unload (load, checkpoint, level change)
	int          m_nSavedWeapon[COOP_MAX_PLAYERS];  // from the save that loads (-1 none), once for each new body
	int          m_nSaveHealth[COOP_MAX_PLAYERS];  // health to put back after a checkpoint save (-1 none)
	bool         m_bSaveArmed[COOP_MAX_PLAYERS];   // weapon taken out for a checkpoint save
	Vec3         m_vP1LastPos;                     // player 1 last frame (a scripted teleport moves the team along)
	bool         m_bSpotNoFront;                   // FindFreeSpot: skip places in front of the teammate
	bool         m_bIgnoreBadZones;                // last resort: known bad places allowed
	bool         m_bSpotAvoid;                     // FindFreeSpot: keep 1.6 m from m_vSpotAvoid
	Vec3         m_vSpotAvoid;
	bool         m_bSpotSafe;                      // FindFreeSpot: only places clear of edges (its first pass)
	bool         m_bSpotOnlyPreferred;             // FindFreeSpot: only the asked place
	float        m_fWakeLogAt;                     // next periodic wake log
	float        m_fWakeAt;                        // next KeepPartnersAwake sweep
	int          m_nWakeLogGen;                    // m_nSpawnGen of the last wake log
	float        m_fNoFollowUntil;                 // no FollowP1Teleport before this (tester warps)
	bool         m_bHeld[COOP_MAX_PLAYERS];        // see UpdateHold
	int          m_nP1PosLevel;                    // m_nLevelCounter when m_vP1LastPos was taken (-1 none)

	// Players & inputs screen.
	bool         m_bMenuOpen;
	int          m_nMenuOpenFrame;
	std::vector<string> m_levels;                  // level selector
	int          m_nMenuLevel;
	bool         m_bEffectsOff;
	bool         m_bBorderlessOn;                  // the window was made borderless
	int          m_nDisplayMode;                   // Options > Video choice: 0 fullscreen, 1 windowed, 2 borderless
	bool         m_bVideoScreenActive;
	bool         m_bBodiesForced;               // player bodies kept drawn for splitscreen
	int          m_savedEffects[8];
	bool         m_bHiddenForCutscene;
	float        m_fNextWindowCheck;
	float        m_fNextMenuButtonCheck;
	bool         m_bMenuButtonLogged;
	int          m_nMenuCloseFrame;               // START that closed it is not a join or pause
	int          m_menuPads[COOP_MAX_PLAYERS];     // controller per player being edited, -1 = none
	int          m_nMenuCount;                     // players chosen on the screen (1-4)
	bool         m_menuIn[COOP_MAX_PLAYERS];       // which ones (after somebody left a game not always 1..N)
	int          m_carryAt[COOP_MAX_PADS];         // the player whose place a controller carries its icon over (-1 tray, -2 not carrying)
	bool         m_carryLatch[COOP_MAX_PADS];      // the stick has to come back to the middle first
	// Joining and leaving in the game (CoopJoin.cpp).
	float        m_fJoinAsked[COOP_MAX_PADS];      // START pressed on a free controller, not in the game yet (real time, 0 = no)
	float        m_fJoinFrom[COOP_MAX_PADS];       // not before this time: they left while down (real time, 0 = at once)
	float        m_fJoinHint[COOP_MAX_PADS];       // "press START to join" is shown until then
	bool         m_bJoinSeen[COOP_MAX_PADS];       // the controller was there on the last frame
	int          m_nJoinHintLevel;                 // m_nLevelCounter the free controllers were told in
	float        m_fKbUse, m_fP1PadUse;            // seconds of player 1's keyboard / controller use, fading
	float        m_fJoinTick;
	void         UpdateJoins();
	bool         SceneUp();                        // a cutscene plays, or has ended less than a second ago
	int          SceneTestStep();   // coop_selftest=scene
	int          VoteTestStep();    // coop_selftest=vote (CoopJoin.cpp)
	void         SceneTestCamera(bool bOn);
	const char  *JoinBlocked();                    // why nobody can come in now (0 = they can)
	bool         JoinByPad(int nPad);
	int          PadFreeFor(int nPad);             // what START on this controller does: the slot, -1 nothing (it plays), -2 the game is full
	void         UpdateLeaveHold(int nSlot, float fFrameTime, bool bInGame);
	bool         SelfTestWait(const char *szMode);  // true = the test starts later (a cutscene plays)
	void         JoinTestTick();                   // coop_selftest=dropin / slots
	void         JoinTestStart(const char *szTest);
	void         JoinTestResult(int nKind, const char *szFormat, ...);
	int          JoinTestStep();
	int          PlaceTestStep();    // coop_selftest=place
	int          SharedTestStep();   // coop_selftest=shared
	int          SharedAsk(EntityId id, const char *szOp, const char *szResult);
	bool         SharedFindPlace();
	void         JoinTestPicture(const char *szWhat);
public:
	void         DrawJoinTexts();                  // over the picture, with one view or several
private:
	int          m_menuLook[COOP_MAX_PLAYERS];
	int          m_menuInvert[COOP_MAX_PLAYERS];
	int          m_menuRumble[COOP_MAX_PLAYERS];
	unsigned int m_menuBinds[COOP_MAX_PLAYERS][COOP_ACT_COUNT];   // controls page: button per action
	int          m_menuPadType[COOP_MAX_PLAYERS];
	bool         m_menuPadTypeAuto[COOP_MAX_PLAYERS];   // picture picked by the pad brand, not by the player
	int          m_ctlSlot;                        // controls page: the player shown (mouse tabs)
	int          m_ctlRow[COOP_MAX_PLAYERS];       // controls page: selected action per player
	bool         m_ctlListen[COOP_MAX_PLAYERS];    // controls page: waiting for the new button
	unsigned int PadBind(int nSlot, int nAction) const;
	void TestGive(int nPlayer, const char *szWeapon);
	void TestFill(int nPlayer);
	void TestPlace(int nPlayer);
	string m_szShownRaw[COOP_MAX_PLAYERS], m_szShown[COOP_MAX_PLAYERS];   // the use text of each view: as the game set it / as shown
	void StartSelfTest(const char *szMode);   // coop_selftest=tag|drop|binds (see CLAUDE.md)
	void SelfTestCheck(int nCheck, int nPlayer);
	void TeamTestAdd(const char *szPart);          // coop_selftest=ammo|hud|gun|pads|join|team
	void TeamTestCheck(int nCheck, int nPlayer);
	// Test driver (CoopRoute.cpp): players walk, use, pick up, shoot and drive by themselves.
	void RouteStart(const char *szArg);
	void RouteOne(const char *szLine);
	void RouteStop(const char *szWhy);
	void RouteTick();
	bool RouteReal(float fDt);        // real conditions: fight, revive, look for ammo. true = the step waits
	void RouteRealShoot(int n, CPlayer *pMe, IEntity *pFoe);
	bool RouteRealWarp(int n, const Vec3 &vAt, IEntity *pBeside);
	void RouteRealWalk(int n, const Vec3 &vAt, float fR);
	void RouteRealSum(const char *szEnd);
	void RouteSaved();                // a checkpoint is being saved
	void RouteStay(const SRouteStep &st);
	void RouteStepTick();
	void RoutePhase(int n);
	void RouteResult(int nRes, const string &szNote);
	void RouteLevelDone(const char *szEnd);
	void RouteForce(const SRouteStep &st, const string &szWhy);
	void RouteFire(const string &szEv);
	IEntity *RouteTarget(const SRouteStep &st, Vec3 &vAt);
	void RouteWalkBegin(int nSlot, const Vec3 &vGoal, float fR);
	int  RouteWalkTick(int nSlot);
	void RouteSolid(const Vec3 &v);
	bool RouteSpot(IEntity *pMe, const Vec3 &vAt, float fMin, Vec3 &vOut);
	bool RouteWarpNear(int nSlot, const Vec3 &vAt, const char *szWhy);
	bool RouteStandAt(IEntity *pMe, const Vec3 &vAt, Vec3 &vOut);
	bool RouteWarpToShoot(int nSlot, IEntity *pT, const Vec3 &vChest);
	void RouteBeside(int i, int n);
	void RouteBesideEnt(int i, IEntity *pN);
	void RouteGun(CPlayer *pMe, int nNot = -1);
	void RouteCheats();
	void RouteShootDown(int n, CPlayer *pMe, const SRouteStep &st, IEntity *pT, bool bLate);
	void RouteShootChain(int n, CPlayer *pMe, const SRouteStep &st, const Vec3 &vTop, bool bLate);
	void RouteDrive(int n, CPlayer *pMe, const SRouteStep &st, IEntity *pV, bool bLate);
	void RouteFace(int nSlot, const Vec3 &vAt, bool bLevel);
	// Tests with two PCs (CoopNetTest.cpp).
	void TestPad(int nSlot, int nPad, unsigned int nButtons, float fSec, const float *pSticks, bool bActions);
	void NetAct(int nSlot, int nAction, float fSec);
	void NetPut(int nSlot, const Vec3 &v);
	bool NetGround(int nSlot, int nKind);
	bool NetFreeWay(int nSlot, float fDist, float &fYaw);
	bool NetTestReady(string &szWhy);
	int  NetTestWheel(int nSlot);
	int  NetTestCase(int c, int ph);
	int  NetTestAway(bool bGoing, const char *szWhat);
	int  NetTestNade(int ph);
	int  NetTestLight(int ph);
	int  FindLadderFeet(IEntity *pEnt);         // self-tests: free ground in front of ladders, the nearest first
	bool LadderFoot(int i, Vec3 &v, float &fYaw, string &szName);
	int  NetTestLadder(int c, int ph);
	int  NetTestGunSeat(int c, int ph);
	int  NetTestRare(int c, int ph);      // CoopNetTestRare.inl
	int  NetTestThree(int ph);
	void NetTestFresh();
	static bool RareCarries(CPlayer *pi, int nWeapon);
	int  RareUp(float fIn, float fLimit, const char *szWhat, bool bAnyNumber);
	int  RareSound(const char *szWhat, float fTook);
public:
	void NetTestOwn();
	void LoadTestStart();                 // coop_selftest=loads (CoopLoadTest.inl)
	void LoadTest();
	void SaveTestStart();                 // coop_selftest=saves (CoopSaveTest.inl)
	void SaveTest();
	void SaveTestInto(CPlayer **pq, IEntity *pCar);
	void BodyWatchFrame();                // CoopWaterTest.inl
	void BreakBody(int nSlot);
	int  NetTestWater(int nCase, int nPhase);
private:
	void NetLook(int nSlot, float fPitch, float fYaw);
	int  NetTestWalk(int nStep, const char *szWhat);
	int  NetTestLong(int c, int ph, float fIn);
	void NetTestSave();
	const char *NetTestScene();
	void NetTestStart(const char *szArg);
	void NetTestEnd();
	// the vehicles (CoopNetTestCars.inl)
	bool CarSits(CPlayer *pi, int nSlot, EntityId idVeh);
	void CarPlace(int nSlot, int nDoor);
	int  CarBoard(int nSlot, float fIn);
	int  CarStep(struct SCar &c, int ph, float fIn);
	bool CarsReady(string &szWhy);
	void CarsList();
	void CarsTick();
	void RoutePad(int nSlot, unsigned int nButtons, float fSec, const float *pSticks);
	void RouteEye(int nSlot, Vec3 &vEye) const;   // the camera that rendered this player's view
	void TrackSpeed();
	int  LuaTestResult(const char *szTest, int nPlayer, const char *szCall, bool bSayPass = true);
	int PadTypeOf(int nSlot);   // 0 Xbox, 1 PlayStation, 2 Switch (own choice, else detected)
	void PadHintText(int nSlot, const char *szIn, string &szOut);   // "Press USE" hints in this player's own button names   // this player's button for an action
	int          m_nMenuLayout;
	int          m_nMenuPage;                      // 0 = players and skins, 1 = players settings, 2 = co-op game, 3 = controls
	int          m_nCtlFrom;                       // page the controls page was opened from (0 or 1)
	bool         m_bCountListOpen;                 // the PLAYERS 1-4 list is open
	ICryCharInstance *m_pSkinModel[16];     // skin previews, loaded when first shown
	bool         m_bSkinModelTried[16];
	ICryCharInstance *m_pSkinKeep[16];      // skins worn once: kept, so that the next level does not load them again
	void KeepSkin(const char *szModel);
	void LoadSkinModel(int nSkin);      // the character for the skin pictures
	void EarlySkins();                  // the same for the four chosen skins, when the game starts
	float        m_fSkinAngle;
	struct SCoopTex { string szName; int nId; };
	std::vector<SCoopTex> m_textures;            // pictures on the co-op game page
	int          m_nMenuEnemy;
	int          m_nMenuDifficulty;                // 0 easy .. 4 realistic, as the campaign
	bool         m_bClaimPads;                     // co-op screen: controllers join by pressing A, in order
	int          m_nMenuCheats;                    // coop_test_cheats on the co-op game page
	int          m_nMenuFriendly;                  // coop_friendly_fire on the co-op game page
	int          m_nMenuAutoBalance;               // ai_autobalance
	int          m_menuSkin[COOP_MAX_PLAYERS];     // index in the skin list
	struct SCoopSave { string szFile; string szLabel; string szLevel; __int64 nTime; };
	std::vector<SCoopSave> m_saves;                // co-op saves, newest first
	int          m_nMenuSave;
	bool         m_bLocalSwapped;    // another player is the client's player for a moment
	EntityId     m_idRealP1;         // player 1 while swapped
	bool         m_bCoopSession;
	int          m_nPendingSession;                // -1 none, 0 single player, 1 co-op: set by the menus, used at the next start/load
	int          m_nEndGameRecheck;                // frame to check the main menu really came back
	std::vector<void *> m_movedPauseWidgets;      // pause menu widgets already moved
	float        m_fBackStaticTop;                 // the dark panel's own top (-1 = unknown)
	int          m_nEndGameFrame;                  // pause menu MAIN MENU: end the game on this frame (0 = no)
	bool         m_bFinalEnd;                      // the campaign is over: end the game after this frame
	string       m_szSingleplayerButton;           // the renamed Campaign button
	float        m_fCursorX, m_fCursorY;           // 800x600 screen
	int          m_nDragPad;                       // controller chip held by the mouse, -1 = none
	float        m_fDragDX, m_fDragDY;
	bool         m_menuStickLatch[COOP_MAX_PADS];
	int          m_nGameSel;                       // co-op game page: the button the controllers are on
	float        m_fPadFlash[COOP_MAX_PADS];       // last time a button was pressed on the pad

	ICVar *coop_enable;            // 0 = splitscreen off (single player as before)
	ICVar *coop_dropin;            // START on a free pad joins
	ICVar *coop_p1_pad;            // pad 1 also drives player 1
	ICVar *coop_look_speed;        // right stick, degrees per second
	ICVar *coop_invert_y;
	ICVar *coop_fov_fix;           // 1 = native picture in split views
	ICVar *coop_markers;           // teammate markers over heads: 1 on, 0 off
	ICVar *coop_heat_style;        // heat goggles in split views: 1 = game shaders, 0 = outlines
	ICVar *coop_fov_max;           // widest horizontal angle for wide views, degrees
	ICVar *coop_hud;               // 1 = game HUD in every view, 0 = simple HUD for players 2-4
	ICVar *coop_revive;            // downed/revive on
	ICVar *coop_down_ragdoll;      // downed players fall like a body (ragdoll)
	ICVar *coop_revive_time;       // seconds to revive
	ICVar *coop_revive_protect;    // seconds without damage after a revive
	ICVar *coop_bleedout_time;     // seconds until a downed player dies
	ICVar *coop_enemy_health;      // co-op difficulty: 0 = 100%, 1 = 150%, 2 = 200% (2 players; +25% per extra)
	ICVar *coop_death_restart;     // 1: a player's death restarts everyone from the last checkpoint
	ICVar *coop_respawn_time;      // seconds before a dead player 2-4 respawns next to a teammate
	ICVar *coop_share_health;      // health packs heal the whole team
	ICVar *coop_share_ammo;        // ammo pickups go to the whole team
	ICVar *coop_stats;             // the last level's kills / revives / downs at the next start
	ICVar *coop_text_size;         // co-op texts in the views: 0 normal, 1 large
	ICVar *coop_layout;            // 0 = auto, 1 = 2 players side by side
	ICVar *coop_level;             // last level started from the co-op screen
	ICVar *coop_borderless;        // windowed mode becomes a borderless window covering the monitor
	ICVar *coop_warp;              // test: "x y z", an entity name or "class:Name[:n]": everyone goes there
	string m_szWarpRetry;          // coop_warp waiting for player 1 (in a vehicle, a cutscene)
	float  m_fWarpRetryAt;
	ICVar *coop_warp_player;       // test: "N target": only player N, to a vehicle's driver's door
	ICVar *coop_event;             // test: fire a level entity's event
	ICVar *coop_why;               // test: vehicle entry reasons to the tracker
	ICVar *coop_find;              // test: entities whose name or class has this text, written to the tracker
	ICVar *coop_god;               // test: co-op players take no damage
	ICVar *coop_split_unfocused;   // 1 = keep the split views while the game window is not in front
	ICVar *coop_test_cheats;       // test: god mode + infinite ammo + 10x damage (menu, F6)
	ICVar *coop_test_ammo;         // test: co-op players never run out of ammo
	ICVar *coop_test_damage;       // test: damage multiplier for co-op players' hits on others
	ICVar *coop_light_feed;        // 1 = each view gets its own lights (FeedLights)
	ICVar *coop_flicker_log;       // 1 = log what drops out of a view for a moment (WatchDropouts)
	ICVar *coop_near_draw;         // what is near a player stays in their view: 1 = own gun (ReregisterForView), 2 = the rest (NearThings)
	ICVar *coop_body_room;         // 1 = bodies are filed in the room they stand in, not the viewer's
	ICVar *coop_pad_steer;         // 1 = a light push of the stick steers a little
	ICVar *coop_ground_lock;       // 1 = KeepGroundSharp
	ICVar *coop_smooth_anim;       // 1 = who any view sees moves in every picture (AnimateSeen)
	ICVar *coop_keep_seen;         // 1 = what any view saw counts as seen (KeepSeenThings)
	ICVar *coop_light_scissor;     // 1 = split views: r_Scissor off (indoor light passes were clipped to view 1's rectangle)
	ICVar *coop_light_vis;         // 1 = split views: lights are not dropped by the engine's 'seen last frame' test
	ICVar *coop_split_effects;     // 1 = keep motion blur, glare and image enhance in splitscreen
	ICVar *coop_pad[COOP_MAX_PLAYERS];
	// Per-player settings, saved by player number: coop_p1_look .. coop_p4_rumble.
	ICVar *coop_look[COOP_MAX_PLAYERS];
	ICVar *coop_invert[COOP_MAX_PLAYERS];
	ICVar *coop_rumble[COOP_MAX_PLAYERS];
	ICVar *coop_model[COOP_MAX_PLAYERS];  // coop_p1_model..: character model (skin) per player
	ICVar *coop_binds[COOP_MAX_PLAYERS];  // coop_p1_binds..: button per action (hex numbers, see CoopParseBinds)
	ICVar *coop_profile[COOP_MAX_PLAYERS]; // coop_p1_profile..: name of the profile this player uses, empty = none
	ICVar *coop_padtype[COOP_MAX_PLAYERS]; // coop_p1_padtype..: controller picture (0 Xbox, 1 PlayStation, 2 Switch)
	ICVar *coop_drop_hold;                // seconds holding the weapon button to drop the weapon
	ICVar *coop_difficulty;               // co-op games' difficulty, 0 easy .. 4 realistic
	ICVar *coop_autobalance;              // co-op games' AI auto-balance
	ICVar *coop_tracker;                  // 1 = coop_tracker.log (development)
	ICVar *coop_seat_edge;                // boat riders: distance in from the boat's side
	ICVar *coop_seat_height;                  // boat riders: height above the driver's seat
	ICVar *coop_seat_back;                // boat riders: seats 2-3 behind the driver
	ICVar *coop_seat[3];                  // boat riders: "x y z" for one seat (vehicle space), empty = automatic
	ICVar *coop_count;                    // players chosen on the co-op screen last time
	ICVar *coop_view_first;               // test: the split view drawn first
	ICVar *coop_view_lights;              // 1 = lights re-added before each later split view
	ICVar *coop_friendly_fire;            // 1 = co-op players' bullets and grenades hurt teammates
	ICVar *coop_hit_fix;                  // 1 = enemy hits that the game's rules drop still hurt players 2-4
	ICVar *coop_prone_hold;               // seconds holding the crouch button (pad) to lie down
};

extern CCoopManager *g_pCoop;
bool CoopOwnSwitch(bool bOwn);     // the next "Switch" message comes from GotoMenu / GotoGame (CoopVote.cpp)

// Guest: this local player is the game's local player meanwhile (CoopNetCouch.cpp).
struct SCoopLocalAs
{
	int      m_nSlot;
	EntityId m_idPrev;
	Vec3     m_vLook;
	SCoopLocalAs(int nLocal);
	~SCoopLocalAs();
};

// Player skins: the game's player character models.
int         CoopSkinCount();
const char *CoopSkinName(int n);
const char *CoopSkinModel(int n);
const char *CoopDefaultSkin(int nSlot);

// Start-up trace written with plain Windows calls to coop_boot.log in the game folder,
// so a crash before the engine log is ready still shows how far loading got.
void CoopBootLog(const char *szText);

// Development tracker: coop_tracker.log (see CoopTracker.cpp), on while coop_tracker is 1.
void CoopTrack(const char *szFormat, ...);
extern bool g_bCoopTracker;
void CoopRouteSeen(const char *szText);   // every tracker line (CoopRoute.cpp)

#endif // FC_LOCAL_COOP
#endif // COOP_MANAGER_H
