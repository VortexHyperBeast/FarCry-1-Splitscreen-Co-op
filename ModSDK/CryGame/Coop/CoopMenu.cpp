//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: players & inputs screen.
//
// Opens with F2, with BACK + START on any controller, or with coop_menu 1.
// Like Area 51's: a monitor in the middle shows the split for 1-4 players
// (2 players: horizontal or vertical). PAD 1-4 chips sit above it; drag one
// onto a player's part of the screen, or move it from the controller itself: A
// joins, A again picks the own icon up, the stick or D-pad carries it to another
// part of the screen, A puts it down (who had that part gets the other one), B
// puts it back, X leaves the game. Each player has their own look
// speed, invert, rumble and skin, saved per player number. DONE saves and adds
// or removes players. NEW GAME starts a co-op game with the chosen difficulty
// and AI auto-balance (as the campaign does), LOAD loads a co-op save.
// Co-op games keep their own saves (savegames_coop); single player is the
// game's own SINGLEPLAYER menu (the old Campaign button) and has no co-op.
// While the screen is open a game is paused.
//
// Everything is drawn here with the renderer and the game font, so the
// screen also works on top of the main menu without any menu scripts.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopOnline.h"
#include "CoopNetCouch.h"
#include "CoopWatchdog.h"
#include "Game.h"
#include "UISystem.h"
#include "UIButton.h"
#include "UIScreen.h"
#include <IInput.h>
#include <IFont.h>
#include <ICryPak.h>
#include <IScriptSystem.h>
#include <ICryAnimation.h>
#include <CryCharAnimationParams.h>
#include <Stream.h>
#include <io.h>
#include <time.h>
#include <algorithm>

// Layout, in the game's 800x600 menu coordinates (the screen covers the whole display).
static const float kPanelX = 0, kPanelY = 0, kPanelW = 800, kPanelH = 600;

// Controller tray above the monitor.
static const float kTrayChipW = 96, kTrayChipH = 28, kTrayStep = 106;
static const float kChipW = 118, kChipH = 36;          // a controller on a player's part of the monitor
static const int kNoCarry = -2;                        // m_carryAt: the controller is not carrying its icon
static const float kTrayX0 = 400 - (3 * 106 + 96) * 0.5f, kTrayChipY = 62;

// The monitor: its screen shows the split, each player's controller and skin.
static const float kMonX = 30, kMonY = 104, kMonW = 740, kMonH = 432;
static const float kScrX = 40, kScrY = 114, kScrW = 720, kScrH = 404;

// Co-op game page: options top left, level top right, saves in the middle.
static const float kOptX = 20, kOptW = 230;
static const float kLvlX = 550, kLvlW = 230;
static const float kSaveX = 270, kSaveW = 260;

// Which page a button is on.
enum { PAGE_PLAYERS = 0, PAGE_SETTINGS = 1, PAGE_GAME = 2, PAGE_CONTROLS = 3 };

enum
{
	MENU_BTN_P1 = 0,          // player count 1-4
	MENU_BTN_P2,
	MENU_BTN_P3,
	MENU_BTN_P4,
	MENU_BTN_HORIZONTAL,      // 2 players: top and bottom
	MENU_BTN_VERTICAL,        // 2 players: side by side
	MENU_BTN_DIFFICULTY,
	MENU_BTN_AUTOBALANCE,
	MENU_BTN_ENEMY,
	MENU_BTN_FRIENDLY,        // friendly fire on/off
	MENU_BTN_LEVEL_PREV,
	MENU_BTN_LEVEL,
	MENU_BTN_START,           // new game
	MENU_BTN_SAVE_PREV,
	MENU_BTN_SAVE,
	MENU_BTN_LOAD,
	MENU_BTN_DONE,
	MENU_BTN_CANCEL,
	MENU_BTN_DEFAULTS,
	MENU_BTN_SETTINGS,        // top right: players settings
	MENU_BTN_BACK,            // players settings: back to the players
	MENU_BTN_PLAYERS,         // top left: "PLAYERS: N", opens the 1-4 list
	MENU_BTN_GAME_BACK,       // co-op game page: back to the players
	MENU_BTN_GAME_CLOSE,      // co-op game page: save the players and close
	MENU_BTN_CLAIM,           // players page: controllers join in the order their A is pressed
	MENU_BTN_CHEATS,          // co-op game page: test cheats on/off
	MENU_BTN_CONTROLS,        // players settings: the controls page
	MENU_BTN_CTL_BACK,        // controls page: back to where it was opened from
	MENU_BTN_CTL_RESET,       // controls page: this player's buttons back to the defaults
	MENU_BTN_CTL_TYPE,        // controls page: controller picture (Xbox / PlayStation / Switch)
	MENU_BTN_RESPAWN,         // co-op game page: what happens to who bleeds out
	MENU_BTN_TEXT,            // co-op game page: size of the co-op texts
	MENU_BTN_AMMO,            // co-op game page: ammo pickups shared or not
	MENU_BTN_HEALTH,          // co-op game page: health packs shared or not
	MENU_BTN_PLAYERS_CONTROLS, // players page: straight to the controls page
	MENU_BTN_MARKERS,         // co-op game page: tags over the teammates' heads
	MENU_BTN_APPLY,           // players page during a game: take it over and play on
	MENU_BTN_PROFILES,        // players page: names and profiles (CoopProfiles.cpp)
	MENU_BTN_PROF_BACK,
	MENU_BTN_COUNT
};

static const float s_btnRect[MENU_BTN_COUNT][5] =
{
	// page, x, y, w, h
	{ PAGE_PLAYERS, 16, 42, 160, 22 },          // 1-4: the list under PLAYERS
	{ PAGE_PLAYERS, 16, 64, 160, 22 },
	{ PAGE_PLAYERS, 16, 86, 160, 22 },
	{ PAGE_PLAYERS, 16, 108, 160, 22 },
	{ PAGE_PLAYERS, 16, 44, 78, 22 },           // split, under PLAYERS (2 players)
	{ PAGE_PLAYERS, 98, 44, 78, 22 },
	{ PAGE_GAME, kOptX, 84, kOptW, 30 },        // difficulty
	{ PAGE_GAME, kOptX, 120, kOptW, 30 },       // AI auto-balance
	{ PAGE_GAME, kOptX, 156, kOptW, 30 },       // enemy health
	{ PAGE_GAME, kOptX, 192, kOptW, 30 },       // friendly fire
	{ PAGE_GAME, kLvlX, 84, 30, 30 },           // level <
	{ PAGE_GAME, kLvlX + 34, 84, kLvlW - 34, 30 },
	{ PAGE_GAME, kLvlX, 268, kLvlW, 36 },       // new game
	{ PAGE_GAME, kSaveX, 290, 30, 30 },         // save <
	{ PAGE_GAME, kSaveX + 34, 290, kSaveW - 34, 30 },
	{ PAGE_GAME, kSaveX, 328, kSaveW, 36 },     // load
	{ PAGE_PLAYERS, 170, 552, 160, 34 },        // continue
	{ PAGE_PLAYERS, 342, 552, 130, 34 },        // cancel
	{ PAGE_PLAYERS, 484, 552, 146, 34 },        // defaults
	{ PAGE_PLAYERS, 620, 16, 164, 26 },         // players settings
	{ PAGE_SETTINGS, 330, 552, 140, 34 },       // back
	{ PAGE_PLAYERS, 16, 16, 160, 26 },          // players: N
	{ PAGE_GAME, 230, 552, 160, 34 },           // back
	{ PAGE_GAME, 410, 552, 160, 34 },           // save players and close
	{ PAGE_PLAYERS, 16, 552, 146, 34 },         // controllers join by pressing A
	{ PAGE_GAME, kOptX, 408, kOptW, 30 },       // test cheats (last: not for a normal game)
	{ PAGE_SETTINGS, 170, 552, 150, 34 },       // controls
	{ PAGE_CONTROLS, 230, 552, 160, 34 },       // back
	{ PAGE_CONTROLS, 410, 552, 160, 34 },       // reset this player
	{ PAGE_CONTROLS, 590, 66, 170, 24 },        // controller picture
	{ PAGE_GAME, kOptX, 228, kOptW, 30 },       // bled-out respawn
	{ PAGE_GAME, kOptX, 372, kOptW, 30 },       // text size
	{ PAGE_GAME, kOptX, 264, kOptW, 30 },       // ammo pickups
	{ PAGE_GAME, kOptX, 300, kOptW, 30 },       // health packs
	{ PAGE_PLAYERS, 620, 46, 164, 26 },         // players controls, below players settings
	{ PAGE_GAME, kOptX, 336, kOptW, 30 },       // player markers
	{ PAGE_PLAYERS, 642, 552, 142, 34 },        // apply & close (during a game)
	{ PAGE_PLAYERS, 620, 76, 164, 24 },         // players profiles, below players controls
	{ CCoopManager::PAGE_PROFILES, 330, 552, 140, 34 },   // back
};

// Players settings: one box per player.
static const float kSetX = 40, kSetY = 70, kSetW = 720, kSetH = 440;

// Per-player settings lines inside each player's part of the monitor.
enum
{
	MENU_SET_LOOK = 0,
	MENU_SET_INVERT,
	MENU_SET_RUMBLE,
	MENU_SET_COUNT,
	MENU_SET_SKIN = MENU_SET_COUNT    // changed on the monitor, not in players settings
};

static const char *s_difficultyName[5] = { "EASY", "MEDIUM", "CHALLENGING", "VETERAN", "REALISTIC" };

static const float s_playerColor[COOP_MAX_PLAYERS][3] =
{
	{ 1.00f, 0.58f, 0.15f },   // P1 orange
	{ 0.30f, 0.62f, 1.00f },   // P2 blue
	{ 0.42f, 0.88f, 0.35f },   // P3 green
	{ 1.00f, 0.42f, 0.72f },   // P4 pink
};

const float *CoopPlayerColor(int nSlot) { return s_playerColor[nSlot & 3]; }

static bool InRect(float x, float y, float rx, float ry, float rw, float rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

// The main menu before any game (see PreUpdate).
static bool s_bMenuSnapshot = false;
static std::vector<CUIWidget *> s_menuShown;
static int s_nCleanMenuUntil = 0;
static int s_nCoopFocusAt = 0;                 // after a co-op campaign: the cursor goes to SPLITSCREEN CO-OP (0: no)
static std::vector<CUIWidget *> s_menuHidden;   // hidden after MAIN MENU, shown again in the next game

static float RealTime(CXGame *pGame)
{
	return pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
}

//////////////////////////////////////////////////////////////////////
// Every frame: pads, the shortcuts and the screen itself.
//////////////////////////////////////////////////////////////////////
void CCoopManager::PreUpdate()
{
	CoopWatchdogFrame();
	{
		IRenderer *pR = m_pGame->GetSystem()->GetIRenderer();
		CoopGammaFrame(pR ? pR->GetHWND() : 0);
	}
	CheckClock();
	CoopNetFrame();
	OnlineMenuFrame();
	UpdateRumble();
	m_nFrame++;
	InstallViewportHook();
	BeginLightFrame();
	m_input.Update();
	UpdateDisplay();
	VoteTick();
	UpdateCutscene();
	VideoSkip();
	KeepPartnersAwake();
	CheckVehicleExits();
	UpdateShells();
	UpdateWarp();
	CheckSpawnPlaces();
	HandleConsoleCommands();
	CheckSettingsFile();
	UpdateProfiles();
	EarlySkins();

	ISystem *pSystem = m_pGame->GetSystem();
	IConsole *pConsole = pSystem->GetIConsole();
	ICVar *pMenu = pConsole->GetCVar("coop_menu");
	bool bOpen = false;
	if (pMenu && pMenu->GetIVal())
	{
		pMenu->Set(0);
		bOpen = true;
	}

	if (m_nEndGameFrame && m_nFrame >= m_nEndGameFrame)
		EndGameToMainMenu();

	float fNow = RealTime(m_pGame);
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		const SCoopPadState &pad = m_input.GetPad(k);
		if (pad.connected && pad.pressed)
		{
			// Which controller is which: Windows numbers controllers itself
			// (XInput slots 1-4), not always in the order they were plugged in or
			// created. The tracker names the slot and the player it belongs to.
			static float s_fPadLogged[COOP_MAX_PADS] = { 0, 0, 0, 0 };
			if (fNow - s_fPadLogged[k] > 1.0f || fNow < s_fPadLogged[k])
			{
				s_fPadLogged[k] = fNow;
				int nOwner = GetSlotOfPad(k, false);
				CoopTrack("controller %d (XInput slot %d) pressed buttons %04x: %s%s", k + 1, k + 1, (unsigned)pad.pressed,
					nOwner >= 0 ? "player " : "no player", nOwner >= 0 ? (nOwner == 0 ? "1" : (nOwner == 1 ? "2" : (nOwner == 2 ? "3" : "4"))) : "");
			}
			m_fPadFlash[k] = fNow;
		}
	}

	MenuSelfTestTick();
	JoinTestTick();
	ProfileTestTick();
	UpdateJoins();
	// A button held while a menu is up stays hidden from the game until it is let go.
	{
		bool bMenuNow = m_pGame->m_bMenuOverlay || m_bMenuOpen;
		for (int k = 0; k < COOP_MAX_PADS; k++)
		{
			if (bMenuNow)
				m_nPadSwallow[k] |= m_input.GetPad(k).buttons;
			else
				m_nPadSwallow[k] &= m_input.GetPad(k).buttons;
		}
	}

	if (!m_pGame->m_bMenuOverlay)
		m_bVideoScreenActive = false;
	if (m_pGame->m_bMenuOverlay && fNow >= m_fNextMenuButtonCheck)
	{
		m_fNextMenuButtonCheck = fNow + 0.5f;
		AddMainMenuButton();
		AddDisplayModeButton();
	}
	// The pause and death screens hide buttons they do not know (the screen
	// scripts show their own list), so SPLITSCREEN CO-OP is shown again every frame.
	if (m_pGame->m_bMenuOverlay)
	{
		ShowCoopMenuButtons();
		UpdateCheckpointClick();
	}
	UpdateRestart();
	// The main menu as it looks before any game: what is shown on it then.
	// After MAIN MENU ends a game, anything shown there that was not (the ended
	// game's checkpoint frame and picture) is hidden, for a few seconds.
	{
		CUISystem *pUI = m_pGame->GetUISystem();
		CUIScreen *pMain = pUI ? pUI->GetScreen(string("MainScreen")) : 0;
		bool bMainUp = pMain && pUI->IsScreenActive(pMain) && m_pGame->m_bMenuOverlay && !IsGameRunning();
		if (bMainUp && !s_bMenuSnapshot && m_nFrame > 60 && pUI->GetWidgetList())
		{
			s_bMenuSnapshot = true;
			CUIWidgetList *pWL = pUI->GetWidgetList();
			for (CUIWidgetItor it = pWL->begin(); it != pWL->end(); ++it)
				if ((*it)->m_pScreen && pUI->IsScreenActive((*it)->m_pScreen) && ((*it)->GetFlags() & UIFLAG_VISIBLE))
					s_menuShown.push_back(*it);
			CoopTrack("main menu: %d things shown before any game", (int)s_menuShown.size());
		}
		if (s_nCoopFocusAt && (IsGameRunning() || m_nFrame > s_nCoopFocusAt + 240))
			s_nCoopFocusAt = 0;
		if (s_nCoopFocusAt && m_nFrame >= s_nCoopFocusAt && bMainUp && !m_bMenuOpen && pUI->GetWidgetList())
		{
			size_t nLen = strlen(COOP_MENU_BUTTON_NAME);
			CUIWidgetList *pWL = pUI->GetWidgetList();
			for (CUIWidgetItor it = pWL->begin(); it != pWL->end(); ++it)
			{
				float cx, cy;
				if (strncmp((*it)->m_szName.c_str(), COOP_MENU_BUTTON_NAME, nLen) != 0 || !PadWidgetCentre(pUI, *it, cx, cy))
					continue;
				pUI->SetFocus(*it);
				pUI->SetMouseXY(cx, cy);
				s_nCoopFocusAt = 0;
				CoopTrack("after the credits: the main menu starts on SPLITSCREEN CO-OP (%.0f,%.0f)", cx, cy);
				break;
			}
		}
		if (IsGameRunning() && !s_menuHidden.empty())
		{
			// (only those the menu still has: a menu reload makes new ones)
			CUIWidgetList *pWL = pUI ? pUI->GetWidgetList() : 0;
			if (pWL)
				for (CUIWidgetItor it = pWL->begin(); it != pWL->end(); ++it)
					if (std::find(s_menuHidden.begin(), s_menuHidden.end(), *it) != s_menuHidden.end())
						(*it)->SetFlags((*it)->GetFlags() | UIFLAG_VISIBLE);
			s_menuHidden.clear();
		}
		if (bMainUp && s_bMenuSnapshot && m_nFrame < s_nCleanMenuUntil && pUI->GetWidgetList())
		{
			CUIWidgetList *pWL = pUI->GetWidgetList();
			size_t nPrefix = strlen(COOP_MENU_BUTTON_NAME);
			for (CUIWidgetItor it = pWL->begin(); it != pWL->end(); ++it)
			{
				CUIWidget *pW = *it;
				if (!pW->m_pScreen || !pUI->IsScreenActive(pW->m_pScreen) || !(pW->GetFlags() & UIFLAG_VISIBLE))
					continue;
				if (strncmp(pW->m_szName.c_str(), COOP_MENU_BUTTON_NAME, nPrefix) == 0 || pW->GetClassName() == UICLASSNAME_BUTTON)
					continue;   // buttons stay (the column is the game's own and ours)
				bool bKnown = false;
				for (size_t k = 0; k < s_menuShown.size() && !bKnown; k++)
					bKnown = s_menuShown[k] == pW;
				if (bKnown)
					continue;
				pW->SetFlags(pW->GetFlags() & ~UIFLAG_VISIBLE);
				s_menuHidden.push_back(pW);
				CoopTrack("after MAIN MENU: hid %s (%s) on %s", pW->m_szName.c_str(), pW->GetClassName().c_str(), pW->m_pScreen->GetName().c_str());
			}
		}
	}

	// MAIN MENU from the pause menu: if the in-game menu is still up once the
	// game has ended, go to the main menu again.
	if (m_nEndGameRecheck && m_nFrame >= m_nEndGameRecheck)
	{
		m_nEndGameRecheck = 0;
		// Any page of the pause menu (the checkpoint page with its picture frame,
		// too) left up once the game has ended: the main menu alone again.
		CUISystem *pUI = m_pGame->GetUISystem();
		bool bLeftOver = false;
		string szLeft;
		CUIScreenList *pScreens = pUI ? pUI->GetScreenList() : 0;
		for (size_t k = 0; pScreens && k < pScreens->size(); k++)
		{
			CUIScreen *pScr = (*pScreens)[k];
			if (!pScr || !pUI->IsScreenActive(pScr))
				continue;
			const string &szN = pScr->GetName();
			if (stricmp(szN.c_str(), "MainScreen") == 0 || stricmp(szN.c_str(), "BackScreen") == 0)
				continue;
			bLeftOver = true;
			if (!szLeft.empty())
				szLeft += ", ";
			szLeft += szN;
		}
		CoopTrack("after MAIN MENU: active screens other than the main menu: %s", szLeft.empty() ? "none" : szLeft.c_str());
		// The checkpoint picture (and its frame) belongs to the game that ended.
		if (!IsGameRunning() && pUI && pUI->GetWidgetList())
		{
			CUIWidgetList *pWL = pUI->GetWidgetList();
			for (CUIWidgetItor it = pWL->begin(); it != pWL->end(); ++it)
			{
				CUIWidget *pW = *it;
				if (!pW->m_pScreen || !pUI->IsScreenActive(pW->m_pScreen) || !(pW->GetFlags() & UIFLAG_VISIBLE))
					continue;
				string szLow = pW->m_szName;
				for (size_t c = 0; c < szLow.size(); c++)
					szLow[c] = (char)tolower(szLow[c]);
				if (szLow.find("thumbnail") == string::npos && szLow.find("checkpoint") == string::npos)
					continue;
				pW->SetFlags(pW->GetFlags() & ~UIFLAG_VISIBLE);
				s_menuHidden.push_back(pW);
				CoopTrack("after MAIN MENU: hid %s on %s", pW->m_szName.c_str(), pW->m_pScreen->GetName().c_str());
			}
		}
		if (bLeftOver && !IsGameRunning())
		{
			CryLogAlways("[Coop] pause menu MAIN MENU: %s still up, going to the main menu again", szLeft.c_str());
			RunScript("setglobal(\"g_LevelStated\", 0); UI:DeactivateAllScreens(); if (GotoPage) then GotoPage(\"MainScreen\"); else UI:ActivateScreen(\"MainScreen\"); end;");
		}
	}

	if (m_bMenuOpen)
	{
		UpdateMenu();
		return;
	}

	IInput *pInput = pSystem->GetIInput();
	if (pInput && !pConsole->IsOpened() && pInput->KeyPressed(XKEY_F2))
		bOpen = true;
	// F7 in a co-op game: snapshot of every player's state into coop_tracker.log
	if (pInput && !pConsole->IsOpened() && pInput->KeyPressed(XKEY_F7) && IsGameRunning())
		TrackerSnapshot("F7 pressed");
	// F6 in a co-op game: test cheats (god mode, infinite ammo, 10x damage) on/off
	if (pInput && !pConsole->IsOpened() && pInput->KeyPressed(XKEY_F6) && coop_test_cheats && IsGameRunning() && !m_bGuest)
	{
		int nOn = coop_test_cheats->GetIVal() ? 0 : 1;
		coop_test_cheats->Set(nOn);
		SaveCoopSettings();
		_snprintf(m_szNotice, sizeof(m_szNotice), "TEST CHEATS %s (god mode, infinite ammo, 10x damage)", nOn ? "ON" : "OFF");
		m_fNoticeTime = Now(); m_nNoticeSlot = -1;
		CoopTrack("F6: test cheats %s", nOn ? "ON" : "OFF");
	}
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		const SCoopPadState &pad = m_input.GetPad(k);
		if (pad.connected && pad.Held(COOP_PAD_BACK) && pad.Pressed(COOP_PAD_START))
			bOpen = true;
	}
	if (bOpen && !IsVideoUp())
		OpenMenu();
}

static int s_nCtlLeaveFrame = -1;   // the frame a pad left the controls page (its press is not used twice)
static int CoopDetectPadType();

// In somebody else's game (a joined PC) the screen shows this PC's own players: 0 = the
// first one here, 1-3 = the others at this PC, by their settings (coop_p2_... for the
// second one here, whatever number the host gave them). Only their controllers, buttons,
// skins and this PC's own options can be changed; the host has the rest.
static bool s_bMenuGuest = false;

static bool MenuHostOnly(int nButton)
{
	switch (nButton)
	{
	case MENU_BTN_DIFFICULTY: case MENU_BTN_AUTOBALANCE: case MENU_BTN_ENEMY: case MENU_BTN_FRIENDLY:
	case MENU_BTN_CHEATS: case MENU_BTN_RESPAWN: case MENU_BTN_AMMO: case MENU_BTN_HEALTH:
	case MENU_BTN_LEVEL_PREV: case MENU_BTN_LEVEL: case MENU_BTN_START:
	case MENU_BTN_SAVE_PREV: case MENU_BTN_SAVE: case MENU_BTN_LOAD:
		return true;
	}
	return false;
}

bool CCoopManager::MenuRemote(int i) const
{
	return !s_bMenuGuest && i > 0 && i < COOP_MAX_PLAYERS && m_players[i].bRemote && m_players[i].bActive;
}

int CCoopManager::MenuRoom() const
{
	int n = COOP_MAX_PLAYERS - m_nMenuCount;
	for (int i = 1; i < COOP_MAX_PLAYERS && s_bMenuGuest; i++)
		if (m_players[i].bActive && !CoopNetCouchOf(i))
			n--;
	return n;
}

int CCoopManager::MenuNumber(int i) const
{
	if (!s_bMenuGuest)
		return i + 1;
	int l = i == 0 ? 0 : CoopNetCouchSlot(i);
	return l < 0 ? 0 : NumOf(l);
}

void CCoopManager::MenuTitle(int i, char *sz, int nSize) const
{
	int n = MenuNumber(i);
	string szName = MenuRemote(i) ? NameOf(i) : ProfileOf(i);
	if (n > 0)
		_snprintf(sz, nSize, "PLAYER %d%s%s%s", n, szName.empty() ? "" : ": ", szName.c_str(), MenuRemote(i) ? " (ONLINE)" : "");
	else if (!szName.empty())
		_snprintf(sz, nSize, "NEW: %s", szName.c_str());
	else
		_snprintf(sz, nSize, "NEW PLAYER");
	sz[nSize - 1] = 0;
}

void CCoopManager::MenuReload(int i)
{
	m_menuLook[i] = coop_look[i] ? coop_look[i]->GetIVal() : 160;
	m_menuInvert[i] = coop_invert[i] ? coop_invert[i]->GetIVal() : 0;
	m_menuRumble[i] = coop_rumble[i] ? coop_rumble[i]->GetIVal() : 1;
	CoopParseBinds(coop_binds[i] ? coop_binds[i]->GetString() : 0, m_menuBinds[i]);
	int nSet = coop_padtype[i] ? coop_padtype[i]->GetIVal() : -1;
	m_menuPadTypeAuto[i] = nSet < 0 || nSet >= COOP_PADTYPE_COUNT;
	m_menuPadType[i] = m_menuPadTypeAuto[i] ? CoopDetectPadType() : nSet;
	// (a player on another PC picks there: shown, not changed here)
	m_menuSkin[i] = FindSkin(MenuRemote(i) ? CoopNetModel(i) : (coop_model[i] ? coop_model[i]->GetString() : ""));
}

void CCoopManager::MenuStore(int i)
{
	if (coop_model[i] && m_menuSkin[i] >= 0 && !MenuRemote(i))
		coop_model[i]->Set(CoopSkinModel(m_menuSkin[i]));
	if (coop_look[i])   coop_look[i]->Set(m_menuLook[i]);
	if (coop_invert[i]) coop_invert[i]->Set(m_menuInvert[i]);
	if (coop_rumble[i]) coop_rumble[i]->Set(m_menuRumble[i]);
	if (coop_binds[i])
	{
		char szBinds[160];
		CoopFormatBinds(m_menuBinds[i], szBinds, sizeof(szBinds));
		coop_binds[i]->Set(szBinds);
	}
	if (coop_padtype[i]) coop_padtype[i]->Set(m_menuPadTypeAuto[i] ? -1 : m_menuPadType[i]);
}

// Names and profiles: from the players page, or from ONLINE CO-OP (this PC's first player).
void CCoopManager::OpenProfilesPage(int nFrom)
{
	if (nFrom == PAGE_ONLINE)
	{
		OnlineSkinCommit();
		s_bMenuGuest = m_bGuest && CoopNetClient();
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			MenuReload(i);
	}
	m_nProfFrom = nFrom;
	m_nMenuPage = PAGE_PROFILES;
	m_nDragPad = -1;
	m_bCountListOpen = false;
	ProfilesBegin();
}

void CCoopManager::OpenMenu()
{
	bool bGuest = m_bGuest && CoopNetClient() && GetPlayer(GetP1Id()) != 0;
	if (m_bMenuOpen || !coop_enable->GetIVal() || (m_pGame->IsMultiplayer() && !bGuest) || m_pGame->IsLoadingLevelFromFile())
		return;
	if (!m_pGame->m_bMenuOverlay && !m_bCoopSession && InGameNow())
	{
		// A single-player game: co-op is started from the main menu.
		CryLogAlways("[Coop] this is a single-player game: start co-op from the main menu (SPLITSCREEN CO-OP)");
		return;
	}
	s_bMenuGuest = bGuest;
	m_bMenuOpen = true;
	m_nMenuOpenFrame = m_nFrame;
	m_nMenuPage = 0;
	m_ctlSlot = 0;
	m_bCountListOpen = false;
	m_bClaimPads = false;
	ScanLevels();
	ScanCoopSaves();
	m_nMenuDifficulty = CLAMP(coop_difficulty->GetIVal(), 0, 4);
	m_nMenuAutoBalance = coop_autobalance->GetIVal() ? 1 : 0;
	m_nMenuCount = 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		m_menuPads[i] = m_players[i].nPad;
		// (players who left keep their number: 1, 3 and 4 can be the ones playing)
		m_menuIn[i] = i == 0 || m_players[i].bActive || m_players[i].bJoinWaits;
		if (bGuest && i > 0)
		{
			m_menuIn[i] = CoopNetCouchSlot(i) > 0;
			m_menuPads[i] = m_menuIn[i] ? CoopNetCouchPad(i) : -1;
		}
		if (m_menuIn[i])
			m_nMenuCount++;
		m_carryAt[i] = kNoCarry;
		MenuReload(i);
		m_ctlRow[i] = 0;
		m_ctlListen[i] = false;
	}
	if (m_nMenuCount < 2 && !CoopGameRunning() && !bGuest)
	{
		// (In a running game with player 1 alone the screen shows that: the others left,
		// and saving an option must not bring them back.)
		// Nobody else in the game (a fresh start, or after MAIN MENU ended
		// the last one): the players and controllers saved last time, at
		// least 2 players since that is what the screen is for.
		int nWant = coop_count ? CLAMP(coop_count->GetIVal(), 2, COOP_MAX_PLAYERS) : 2;
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (i >= nWant || m_menuPads[i] < 0 || m_menuPads[i] >= COOP_MAX_PADS)
				m_menuPads[i] = -1;
		MenuSetCount(nWant);
	}
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (!m_menuIn[i])
			m_menuPads[i] = -1;
	m_nMenuLayout = coop_layout->GetIVal() ? 1 : 0;
	m_nMenuEnemy = CLAMP(coop_enemy_health->GetIVal(), 0, 2);
	m_nMenuFriendly = coop_friendly_fire && coop_friendly_fire->GetIVal() ? 1 : 0;
	m_nMenuRespawn = coop_death_restart && !coop_death_restart->GetIVal() ? 1 : 0;
	m_nMenuHealth = coop_share_health && coop_share_health->GetIVal() ? 1 : 0;
	m_nMenuAmmo = coop_share_ammo && !coop_share_ammo->GetIVal() ? 0 : 1;
	m_nMenuText = coop_text_size && coop_text_size->GetIVal() ? 1 : 0;
	m_nMenuCheats = coop_test_cheats && coop_test_cheats->GetIVal() ? 1 : 0;
	m_nMenuMarkers = coop_markers && !coop_markers->GetIVal() ? 0 : 1;
	m_nDragPad = -1;
	m_fCursorX = 400;
	m_fCursorY = 300;
	for (int k = 0; k < COOP_MAX_PADS; k++)
		m_menuStickLatch[k] = true;   // wait for the stick to come back to the middle
	CryLogAlways("[Coop] players & inputs screen opened");
}

// Which controller picture to start with. XInput does not say who made a pad, so
// this reads Windows' list of game controllers (raw input): Sony (054C) or Nintendo
// (057E) pads give their picture only when EVERY controller found is of that brand
// (a DualSense behind DS4Windows or Steam Input shows as a Sony device next to a
// virtual Xbox one, which has IG_ in its name). Anything unclear gives the Xbox picture.
// The player's own choice always wins (coop_pN_padtype).
static int CoopDetectPadType()
{
	typedef struct { HANDLE hDevice; DWORD dwType; } SRawList;
	typedef UINT (WINAPI *PFN_List)(SRawList *, PUINT, UINT);
	typedef UINT (WINAPI *PFN_Info)(HANDLE, UINT, LPVOID, PUINT);
	HMODULE hUser = GetModuleHandleA("user32.dll");
	PFN_List pfnList = hUser ? (PFN_List)GetProcAddress(hUser, "GetRawInputDeviceList") : 0;
	PFN_Info pfnInfo = hUser ? (PFN_Info)GetProcAddress(hUser, "GetRawInputDeviceInfoA") : 0;
	if (!pfnList || !pfnInfo)
		return COOP_PADTYPE_XBOX;
	UINT n = 0;
	if (pfnList(0, &n, sizeof(SRawList)) != 0 || n == 0 || n > 256)
		return COOP_PADTYPE_XBOX;
	std::vector<SRawList> list(n);
	if (pfnList(&list[0], &n, sizeof(SRawList)) == (UINT)-1)
		return COOP_PADTYPE_XBOX;
	int nSony = 0, nNin = 0, nOther = 0, nIG = 0;
	for (UINT i = 0; i < n; i++)
	{
		if (list[i].dwType != 2)   // RIM_TYPEHID
			continue;
		DWORD info[8];             // RID_DEVICE_INFO: size, type, then vendor, product, version, usage page + usage
		memset(info, 0, sizeof(info));
		info[0] = sizeof(info);
		UINT sz = sizeof(info);
		if (pfnInfo(list[i].hDevice, 0x2000000b, info, &sz) == (UINT)-1)   // RIDI_DEVICEINFO
			continue;
		unsigned int nPage = info[5] & 0xFFFF, nUsage = info[5] >> 16;
		if (nPage != 1 || (nUsage != 4 && nUsage != 5))   // game pad or joystick
			continue;
		char szName[300] = "";
		UINT nName = sizeof(szName);
		bool bIG = pfnInfo(list[i].hDevice, 0x20000007, szName, &nName) != (UINT)-1 && strstr(szName, "IG_") != 0;   // RIDI_DEVICENAME
		if (bIG)
			nIG++;
		else if (info[2] == 0x054C)
			nSony++;
		else if (info[2] == 0x057E)
			nNin++;
		else
			nOther++;
	}
	// Sony: a DualSense/DualShock itself, plus at most as many virtual Xbox pads (DS4Windows, Steam Input).
	if (nSony > 0 && nNin == 0 && nOther == 0 && nIG <= nSony)
		return COOP_PADTYPE_PLAYSTATION;
	if (nNin > 0 && nSony == 0 && nOther == 0 && nIG <= nNin)
		return COOP_PADTYPE_SWITCH;
	return COOP_PADTYPE_XBOX;
}

int CCoopManager::PadTypeOf(int nSlot)
{
	nSlot = CfgSlot(nSlot);
	int nSet = (nSlot >= 0 && nSlot < COOP_MAX_PLAYERS && coop_padtype[nSlot]) ? coop_padtype[nSlot]->GetIVal() : -1;
	if (nSet >= 0)
		return nSet;
	static int s_nDetected = 0;
	static DWORD s_dwAt = 0;
	DWORD dwNow = GetTickCount();
	if (!s_dwAt || dwNow - s_dwAt > 5000)
	{
		s_nDetected = CoopDetectPadType();
		s_dwAt = dwNow ? dwNow : 1;
	}
	return s_nDetected;
}

// Tester tool coop_ctl_open N: the co-op screen on the controls page for player N
// (the player is added to the screen and given the same-numbered pad if they have none).
void CCoopManager::OpenControlsPage(int nSlot)
{
	if (nSlot < 0 || nSlot >= COOP_MAX_PLAYERS)
		return;
	if (!m_bMenuOpen)
		OpenMenu();
	if (!m_bMenuOpen)
	{
		CoopTrack("controls page: the co-op screen could not be opened now");
		return;
	}
	if (!m_menuIn[nSlot])
		MenuSetCount(nSlot + 1);
	if (!m_menuIn[nSlot])
		MenuAddPlayer(nSlot);
	if (m_menuPads[nSlot] < 0)
		MenuPlacePad(nSlot, nSlot);
	m_nCtlFrom = PAGE_SETTINGS;
	m_nMenuPage = PAGE_CONTROLS;
	m_ctlSlot = nSlot;
	m_nDragPad = -1;
	m_bCountListOpen = false;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		m_ctlListen[i] = false;
	CoopTrack("controls page opened for player %d (pad %d)", nSlot + 1, m_menuPads[nSlot] + 1);
}

// The screen on a joined PC goes: what it changed for the players here.
void CCoopManager::MenuCloseGuest(bool bApply)
{
	m_bMenuOpen = false;
	m_nMenuCloseFrame = m_nFrame;
	m_nDragPad = -1;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		m_players[i].fBackHeld = 0;
	if (!bApply)
	{
		SaveCoopSettings();
		return;
	}
	coop_layout->Set(m_nMenuLayout);
	if (coop_text_size) coop_text_size->Set(m_nMenuText);
	if (coop_markers) coop_markers->Set(m_nMenuMarkers);
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (!m_menuIn[i])
			continue;
		MenuStore(i);        // (CoopSkin.cpp tells the host)
	}
	// Out first, then the controllers of who stays, then who comes in.
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (!m_menuIn[i] && CoopNetCouchSlot(i) > 0)
			Leave(CoopNetCouchSlot(i));
	if (m_players[0].nPad != m_menuPads[0])
		m_input.SetRumble(m_players[0].nPad, 0, 0);
	m_players[0].nPad = m_menuPads[0];
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		int l = CoopNetCouchSlot(i);
		if (!m_menuIn[i] || l <= 0)
			continue;
		if (m_players[l].nPad != m_menuPads[i])
			m_input.SetRumble(m_players[l].nPad, 0, 0);
		m_players[l].nPad = m_menuPads[i];
		CoopNetCouchSetPad(l, m_menuPads[i]);
	}
	const char *szSay = "Saved";
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		if (!m_menuIn[i] || CoopNetCouchSlot(i) > 0)
			continue;
		if (m_menuPads[i] < 0)
			szSay = "A new player here needs a controller: press START on it";
		else if (CoopNetCouchAsk(m_menuPads[i]))
			szSay = "The host lets the new player in";
	}
	SaveCoopSettings();
	NetSay(szSay);
	CryLogAlways("[Coop] players & inputs saved on a joined PC: %d player(s) here, first one on pad %d", m_nMenuCount, m_players[0].nPad + 1);
}

void CCoopManager::CloseMenu(bool bApply)
{
	if (m_bMenuOpen && (m_nMenuPage == PAGE_ONLINE || (m_nMenuPage == PAGE_PROFILES && m_nProfFrom == PAGE_ONLINE)))
	{
		OnlineMenuClose();   // (nothing of the players screen to save)
		return;
	}
	MenuApplyBinds();
	if (!m_bMenuOpen)
		return;
	if (s_bMenuGuest)
	{
		MenuCloseGuest(bApply && m_bGuest);
		return;
	}
	m_bMenuOpen = false;
	m_nMenuCloseFrame = m_nFrame;
	m_nDragPad = -1;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		m_players[i].fBackHeld = 0;
	// The level picked on the screen is remembered too, started or not.
	if (coop_level && m_nMenuLevel >= 0 && m_nMenuLevel < (int)m_levels.size())
		coop_level->Set(m_levels[m_nMenuLevel].c_str());
	if (!bApply)
	{
		SaveCoopSettings();
		return;
	}

	coop_layout->Set(m_nMenuLayout);
	coop_enemy_health->Set(m_nMenuEnemy);
	coop_difficulty->Set(m_nMenuDifficulty);
	coop_autobalance->Set(m_nMenuAutoBalance);
	if (coop_friendly_fire) coop_friendly_fire->Set(m_nMenuFriendly);
	if (coop_test_cheats) coop_test_cheats->Set(m_nMenuCheats);
	if (coop_death_restart) coop_death_restart->Set(m_nMenuRespawn ? 0 : 1);
	if (coop_text_size) coop_text_size->Set(m_nMenuText);
	if (coop_markers) coop_markers->Set(m_nMenuMarkers);
	if (coop_share_health) coop_share_health->Set(m_nMenuHealth);
	if (coop_share_ammo) coop_share_ammo->Set(m_nMenuAmmo);
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		MenuStore(i);

	// Player 1 is always in; the players up to the chosen count join (a player
	// without a controller can get one later), the others leave.
	m_players[0].nPad = m_menuPads[0];
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		int nPad = m_menuPads[i];
		SCoopPlayer &p = m_players[i];
		if (p.bRemote && p.bActive)
		{
			p.nPad = -1;           // (their controller is at their own PC)
			continue;
		}
		if (p.bActive && p.nPad != nPad)
			m_input.SetRumble(p.nPad, 0, 0);
		// (with their controller still on them: who leaves while down waits before START works again)
		if (!m_menuIn[i] && p.bActive && !p.bRemote)
			Leave(i);
		p.nPad = nPad;
		p.bJoinWaits = false;
		if (m_menuIn[i] && !p.bActive)
		{
			// Nobody comes in while a cutscene plays: right after it (UpdateJoins).
			if (SceneUp())
			{
				p.bJoinWaits = true;
				CoopTrack("player %d was put in on the co-op screen during a cutscene: comes in after it", i + 1);
			}
			else
				Join(i, nPad);
		}
	}
	SavePadAssignment();
	if (coop_count)
	{
		// (who plays on another PC is not one of the players of this screen next time)
		int nHere = m_nMenuCount;
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (m_menuIn[i] && MenuRemote(i))
				nHere--;
		coop_count->Set(nHere);
	}
	SaveCoopSettings();

	int nPlayers = GetPlayerCount();
	_snprintf(m_szNotice, sizeof(m_szNotice), nPlayers == 1 ? "1 player" : "%d players", nPlayers);
	m_fNoticeTime = Now(); m_nNoticeSlot = -1;
	CryLogAlways("[Coop] players & inputs saved: P1 pad %d, P2 pad %d, P3 pad %d, P4 pad %d, %d players",
		m_players[0].nPad + 1, m_players[1].nPad + 1, m_players[2].nPad + 1, m_players[3].nPad + 1, nPlayers);
}

//////////////////////////////////////////////////////////////////////
// "Splitscreen Co-op" in the main menu, right below "Campaign".
// The menu comes from the game's own scripts, so the button is added from
// here: a copy of the Campaign button's look, with the buttons below it
// moved down one place. Clicking it opens the players & inputs screen.
//////////////////////////////////////////////////////////////////////
static bool IsCampaignText(const wstring &szText)
{
	string s;
	for (size_t i = 0; i < szText.size(); i++)
	{
		wchar_t c = szText[i];
		if (c == L' ' || c == L'@' || c == L'_' || c == L'$')
			continue;
		s += (char)tolower((int)(c & 0x7f));
	}
	return s == "campaign" || s == "singleplayer" || s == "newgame";
}

void CCoopManager::AddMainMenuButton()
{
	CUISystem *pUI = m_pGame->GetUISystem();
	if (!pUI || !coop_enable->GetIVal())
		return;
	CUIWidgetList *pList = pUI->GetWidgetList();
	if (!pList)
		return;

	// The Campaign button of each menu screen (the main menu has one before and
	// one during a game), and the in-game menu's MAIN MENU button.
	// Room for every screen: the in-game page with the checkpoints comes late in
	// the list and was missed when only 8 were kept.
	const int kMaxScreens = 64;
	CUIButton *campaign[kMaxScreens];
	int nScore[kMaxScreens];
	int nCampaigns = 0;
	CUIButton *mainMenu[kMaxScreens];
	int nMainMenus = 0;
	for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
	{
		CUIWidget *pW = *it;
		if (pW->GetClassName() != UICLASSNAME_BUTTON || !pW->m_pScreen)
			continue;
		CUIButton *pB = (CUIButton *)pW;
		if (pW->m_szName == "MainMenu" && nMainMenus < kMaxScreens)
			mainMenu[nMainMenus++] = pB;
		// Best match per screen: the text "Campaign" on a widget whose name also says so.
		int n = 0;
		if (IsCampaignText(pB->m_szText))
			n += 2;
		string szName = pW->m_szName;
		for (size_t i = 0; i < szName.size(); i++)
			szName[i] = (char)tolower(szName[i]);
		if (szName.find("campaign") != string::npos)
			n += 1;
		if (!n)
			continue;
		int k = 0;
		while (k < nCampaigns && campaign[k]->m_pScreen != pW->m_pScreen)
			k++;
		if (k == nCampaigns)
		{
			if (nCampaigns == kMaxScreens)
				continue;
			nCampaigns++;
			nScore[k] = 0;
		}
		if (n > nScore[k])
		{
			nScore[k] = n;
			campaign[k] = pB;
		}
	}

	if (!nCampaigns && !nMainMenus)
	{
		if (!m_bMenuButtonLogged)
		{
			// Once, so the log shows what the menu has if the button cannot be placed.
			m_bMenuButtonLogged = true;
			CryLogAlways("[Coop] main menu: no Campaign button found yet; buttons are:");
			for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
			{
				CUIWidget *pW = *it;
				if (pW->GetClassName() != UICLASSNAME_BUTTON)
					continue;
				CUIButton *pB = (CUIButton *)pW;
				string szText;
				for (size_t i = 0; i < pB->m_szText.size() && i < 40; i++)
					szText += (char)(pB->m_szText[i] & 0x7f);
				CryLogAlways("[Coop]   %s \"%s\" screen=%s", pW->m_szName.c_str(), szText.c_str(),
					pW->m_pScreen ? pW->m_pScreen->GetName().c_str() : "-");
			}
		}
		return;
	}

	for (int k = 0; k < nCampaigns; k++)
	{
		CUIButton *pCampaign = campaign[k];
		// "Campaign" becomes "SINGLEPLAYER": it starts and loads single-player games
		// only, with their own saves. Same text case as before.
		bool bUpper = true;
		for (size_t i = 0; i < pCampaign->m_szText.size(); i++)
			if (pCampaign->m_szText[i] >= L'a' && pCampaign->m_szText[i] <= L'z')
				bUpper = false;
		// During a co-op game the pause menu's one leads to this game's checkpoints
		// (co-op saves), so it says so.
		bool bCoopPause = CoopGameRunning() && pCampaign->m_pScreen->GetName() == "MainScreenInGame";
		wstring szSP = bCoopPause ? (bUpper ? L"CHECKPOINTS" : L"Checkpoints") : (bUpper ? L"SINGLEPLAYER" : L"Singleplayer");
		if (pCampaign->m_szText != szSP)
			pCampaign->SetText(szSP);
		pCampaign->m_szwToolTip = bCoopPause ? L"This co-op game's checkpoints: load one" : L"Single-player campaign: new game and saved games";
		m_szSingleplayerButton = pCampaign->m_szName;

		// "Splitscreen Co-op" right below it.
		InsertMenuButton(pCampaign, true, string(COOP_MENU_BUTTON_NAME) + "_" + pCampaign->m_pScreen->GetName(),
			L"SPLITSCREEN CO-OP", L"Splitscreen Co-op",
			L"2-4 player splitscreen co-op: players, skins, difficulty, new game and co-op saves");
		// "Online Co-op" below that one.
		for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
			if ((*it)->m_szName == string(COOP_MENU_BUTTON_NAME) + "_" + pCampaign->m_pScreen->GetName())
			{
				InsertMenuButton((CUIButton *)*it, true, string(COOP_ONLINE_BUTTON_NAME) + "_" + pCampaign->m_pScreen->GetName(),
					L"ONLINE CO-OP", L"Online Co-op", L"Co-op with another PC: host a game or join one");
				break;
			}
	}

	// In the game's own pause menu: "Splitscreen Co-op" above "Main Menu".
	for (int k = 0; k < nMainMenus; k++)
		InsertMenuButton(mainMenu[k], false, string(COOP_MENU_BUTTON_NAME) + "_" + mainMenu[k]->m_pScreen->GetName(),
			L"SPLITSCREEN CO-OP", L"Splitscreen Co-op",
			L"Players, controllers, skins and settings; players join and leave here");
}

// A copy of a menu button's look, put below the anchor (bBelow) or in its place
// with the anchor moved down; the buttons below in the same column move down one place.
CUIButton *CCoopManager::InsertMenuButton(CUIButton *pAnchor, bool bBelow, const string &szName, const wchar_t *szUpper, const wchar_t *szMixed, const wchar_t *szTip)
{
	CUISystem *pUI = m_pGame->GetUISystem();
	CUIWidgetList *pList = pUI->GetWidgetList();
	for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
		if ((*it)->m_szName == szName)
			return 0;   // already there

	const UIRect rc = pAnchor->m_pRect;
	float fStep = 0;
	for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
	{
		CUIWidget *pW = *it;
		if (pW == pAnchor || pW->m_pScreen != pAnchor->m_pScreen || pW->m_pParent != pAnchor->m_pParent)
			continue;
		if (fabsf(pW->m_pRect.fLeft - rc.fLeft) > 2.0f || !(pW->m_pRect.fTop > rc.fTop))
			continue;
		float fDist = pW->m_pRect.fTop - rc.fTop;
		if (fStep == 0 || fDist < fStep)
			fStep = fDist;
	}
	if (!(fStep > 0) || fStep > rc.fHeight * 3.0f)
		fStep = rc.fHeight + 4.0f;
	CryLogAlways("[Coop] menu: %s at %.1f, step %.1f", pAnchor->m_szName.c_str(), rc.fTop, fStep);
	for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
	{
		CUIWidget *pW = *it;
		if (pW->m_pScreen != pAnchor->m_pScreen || pW->m_pParent != pAnchor->m_pParent)
			continue;
		if (fabsf(pW->m_pRect.fLeft - rc.fLeft) > 2.0f)
			continue;
		if (pW == pAnchor ? !bBelow : pW->m_pRect.fTop > rc.fTop)
			pW->m_pRect.fTop += fStep;
	}

	// Same text case as the anchor.
	bool bUpper = true;
	for (size_t i = 0; i < pAnchor->m_szText.size(); i++)
		if (pAnchor->m_szText[i] >= L'a' && pAnchor->m_szText[i] <= L'z')
			bUpper = false;
	UIRect rcNew(rc.fLeft, bBelow ? rc.fTop + fStep : rc.fTop, rc.fWidth, rc.fHeight);
	CUIButton *pNew = 0;
	if (!pUI->CreateButton(&pNew, pAnchor->m_pParent, szName, rcNew, pAnchor->m_iFlags, pAnchor->m_iStyle, bUpper ? szUpper : szMixed) || !pNew)
		return 0;
	pNew->m_cColor        = pAnchor->m_cColor;
	pNew->m_cGreyedColor  = pAnchor->m_cGreyedColor;
	pNew->m_iGreyedBlend  = pAnchor->m_iGreyedBlend;
	pNew->m_iZ            = pAnchor->m_iZ;
	pNew->m_pBorder       = pAnchor->m_pBorder;
	pNew->m_pFont         = pAnchor->m_pFont;
	pNew->m_iMouseCursor  = pAnchor->m_iMouseCursor;
	pNew->m_iHAlignment   = pAnchor->m_iHAlignment;
	pNew->m_iVAlignment   = pAnchor->m_iVAlignment;
	pNew->m_pTexture      = pAnchor->m_pTexture;
	pNew->m_szwToolTip    = szTip;
	if (!pNew->m_pScreen)
		pAnchor->m_pScreen->AddWidget(pNew);

	// The anchor's skin gives the same hover look and sounds.
	IScriptObject *pFrom = pAnchor->GetScriptObject();
	IScriptObject *pTo = pNew->GetScriptObject();
	if (pFrom && pTo && pFrom->GetValueType("skin") == svtObject)
	{
		_SmartScriptObject pSkin(m_pGame->GetSystem()->GetIScriptSystem(), true);
		if (pFrom->GetValue("skin", pSkin))
			pTo->SetValue("skin", pSkin);
	}

	pUI->OnZChanged(pNew);
	CryLogAlways("[Coop] menu: added %s %s %s (screen %s)", szName.c_str(), bBelow ? "below" : "above",
		pAnchor->m_szName.c_str(), pAnchor->m_pScreen->GetName().c_str());
	return pNew;
}

bool CCoopManager::IsGameRunning()
{
	return IsCoopOn() && !m_pGame->IsLoadingLevelFromFile() && GetPlayer(GetP1Id()) != 0;
}

//////////////////////////////////////////////////////////////////////
// Level selector: the single-player levels found in the Levels folder,
// in campaign order (the order the levels start each other) where the name is known, then the rest by name.
//////////////////////////////////////////////////////////////////////
static const char *s_campaignOrder[] =
{
	"training", "carrier", "fort", "pier", "research", "treehouse", "bunker", "steam",
	"regulator", "control", "rebellion", "archive", "cooler", "boat", "catacombs", "river",
	"swamp", "factory", "dam", "volcano"
};

static int CampaignRank(const string &szName)
{
	string s = szName;
	for (size_t i = 0; i < s.size(); i++)
		s[i] = (char)tolower(s[i]);
	for (int i = 0; i < (int)(sizeof(s_campaignOrder) / sizeof(s_campaignOrder[0])); i++)
		if (s == s_campaignOrder[i])
			return i;
	return 1000;
}

static bool LevelLess(const string &a, const string &b)
{
	int ra = CampaignRank(a), rb = CampaignRank(b);
	if (ra != rb)
		return ra < rb;
	return stricmp(a.c_str(), b.c_str()) < 0;
}

void CCoopManager::ScanLevels()
{
	if (!m_levels.empty())
		return;
	ICryPak *pPak = m_pGame->GetSystem()->GetIPak();
	if (!pPak)
		return;
	struct _finddata_t fd;
	intptr_t h = pPak->FindFirst("Levels/*.*", &fd);
	if (h != -1)
	{
		do
		{
			string szName = fd.name;
			if (!(fd.attrib & _A_SUBDIR) || szName == "." || szName == "..")
				continue;
			if (strnicmp(szName.c_str(), "mp_", 3) == 0 || strnicmp(szName.c_str(), "multiplayer", 11) == 0)
				continue;
			m_levels.push_back(szName);
		} while (pPak->FindNext(h, &fd) >= 0);
		pPak->FindClose(h);
	}
	std::sort(m_levels.begin(), m_levels.end(), LevelLess);
	m_nMenuLevel = 0;
	const char *szLast = coop_level ? coop_level->GetString() : "";
	for (int i = 0; i < (int)m_levels.size(); i++)
		if (stricmp(m_levels[i].c_str(), szLast) == 0)
			m_nMenuLevel = i;
	CryLogAlways("[Coop] %d single-player levels found", (int)m_levels.size());
}
//////////////////////////////////////////////////////////////////////
// The monitor: each player's part of its screen, as in the game.
//////////////////////////////////////////////////////////////////////
bool CCoopManager::MenuRegionRect(int nSlot, float &x, float &y, float &w, float &h) const
{
	int n = m_nMenuCount;
	if (!MenuHas(nSlot))
		return false;
	// (the place on the screen: the players who are in, in order, as in the game)
	int nView = 0;
	for (int i = 0; i < nSlot; i++)
		if (m_menuIn[i])
			nView++;
	nSlot = nView;
	const float g = 2;   // gap between players
	float hw = (kScrW - g) * 0.5f, hh = (kScrH - g) * 0.5f;
	if (n == 1)
	{
		x = kScrX; y = kScrY; w = kScrW; h = kScrH;
	}
	else if (n == 2)
	{
		if (m_nMenuLayout == 1)
		{
			x = kScrX + nSlot * (hw + g); y = kScrY; w = hw; h = kScrH;
		}
		else
		{
			x = kScrX; y = kScrY + nSlot * (hh + g); w = kScrW; h = hh;
		}
	}
	else if (n == 3)
	{
		if (nSlot == 0) { x = kScrX; y = kScrY; w = kScrW; h = hh; }
		else { x = kScrX + (nSlot - 1) * (hw + g); y = kScrY + hh + g; w = hw; h = hh; }
	}
	else
	{
		x = kScrX + (nSlot & 1) * (hw + g);
		y = kScrY + ((nSlot & 2) ? hh + g : 0);
		w = hw; h = hh;
	}
	return true;
}

// Players settings: player N's box (2 x 2), and its lines: look speed, invert, rumble.
static void SettingsCellRect(int nSlot, float &x, float &y, float &w, float &h)
{
	const float g = 8;
	w = (kSetW - g) * 0.5f;
	h = (kSetH - g) * 0.5f;
	x = kSetX + (nSlot & 1) * (w + g);
	y = kSetY + ((nSlot & 2) ? h + g : 0);
}

static void SettingRect(float rx, float ry, float rw, int nSet, float &x, float &y, float &w, float &h)
{
	x = rx + 10; y = ry + 72 + nSet * 28; w = rw - 20; h = 24;
}

int CCoopManager::MenuSlotOfPad(int nPad) const
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (m_menuPads[i] == nPad)
			return i;
	return -1;
}

// Puts a controller on a player. A controller already there swaps places with it.
void CCoopManager::MenuPlacePad(int nPad, int nSlot)
{
	if (nPad < 0 || nPad >= COOP_MAX_PADS || (nSlot >= 0 && (!MenuHas(nSlot) || MenuRemote(nSlot))))
		return;
	int nFrom = MenuSlotOfPad(nPad);
	if (nFrom == nSlot)
		return;
	if (nFrom >= 0)
		m_menuPads[nFrom] = -1;
	if (nSlot >= 0)
	{
		int nOther = m_menuPads[nSlot];
		m_menuPads[nSlot] = nPad;
		if (nOther >= 0 && nFrom >= 0)
			m_menuPads[nFrom] = nOther;
	}
	m_input.SetRumble(nPad, 0.35f, 0.35f);
	m_fPadFlash[nPad] = RealTime(m_pGame);
}

// A player more on the screen; without a controller they get a free one (their own
// number first, then one that answers).
void CCoopManager::MenuAddPlayer(int nSlot)
{
	if (nSlot < 0 || nSlot >= COOP_MAX_PLAYERS || m_menuIn[nSlot] || MenuRoom() <= 0)
		return;
	m_menuIn[nSlot] = true;
	m_nMenuCount++;
	if (MenuRemote(nSlot))
	{
		m_menuPads[nSlot] = -1;
		return;
	}
	if (m_menuPads[nSlot] >= 0)
		return;   // (their saved one)
	int nPad = MenuSlotOfPad(nSlot) < 0 ? nSlot : -1;
	for (int k = 0; k < COOP_MAX_PADS && nPad < 0; k++)
		if (MenuSlotOfPad(k) < 0 && m_input.GetPad(k).connected)
			nPad = k;
	for (int k = 0; k < COOP_MAX_PADS && nPad < 0; k++)
		if (MenuSlotOfPad(k) < 0)
			nPad = k;
	m_menuPads[nSlot] = nPad;
}

// A free controller presses A: a player without one (2-4 first, then player 1), a player
// 2-4 whose own is off, else a new player. -1: no place.
int CCoopManager::MenuJoinSlot(unsigned int nOn) const
{
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (m_menuIn[i] && m_menuPads[i] < 0 && !MenuRemote(i))
			return i;
	if (m_menuPads[0] < 0)
		return 0;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (m_menuIn[i] && !MenuRemote(i) && !(nOn & (1 << m_menuPads[i])))
			return i;
	for (int i = 1; i < COOP_MAX_PLAYERS && MenuRoom() > 0; i++)
		if (!m_menuIn[i])
			return i;
	return -1;
}

// Players 2-4 out: their part of the screen goes to the others.
void CCoopManager::MenuRemovePlayer(int nSlot)
{
	if (nSlot < 1 || !MenuHas(nSlot) || MenuRemote(nSlot))
		return;
	m_menuIn[nSlot] = false;
	m_menuPads[nSlot] = -1;
	m_ctlListen[nSlot] = false;
	m_nMenuCount--;
	for (int k = 0; k < COOP_MAX_PADS; k++)
		if (m_carryAt[k] == nSlot)
			m_carryAt[k] = kNoCarry;
}

// Player count: the lowest numbers that are not in join, the highest ones go.
void CCoopManager::MenuSetCount(int nCount)
{
	nCount = CLAMP(nCount, 1, COOP_MAX_PLAYERS);
	for (int i = 1; i < COOP_MAX_PLAYERS && m_nMenuCount < nCount; i++)
		MenuAddPlayer(i);
	for (int i = COOP_MAX_PLAYERS - 1; i > 0 && m_nMenuCount > nCount; i--)
		MenuRemovePlayer(i);
}

// Where a player's controller goes in their part of the screen. Player 1: keyboard and
// mouse on the left, controller on the right.
static void MenuPadPlace(int nSlot, float rx, float ry, float rw, float &x, float &y, float &w, float &h)
{
	w = min(kChipW, (rw - 16) * 0.5f);
	h = kChipH;
	x = nSlot == 0 ? rx + rw * 0.5f + 2 : rx + (rw - w) * 0.5f;
	y = ry + 18;
}

void CCoopManager::MenuChipRect(int nPad, float &x, float &y, float &w, float &h) const
{
	int nSlot = MenuSlotOfPad(nPad);
	float rx, ry, rw, rh;
	if (nSlot >= 0 && MenuRegionRect(nSlot, rx, ry, rw, rh))
	{
		MenuPadPlace(nSlot, rx, ry, rw, x, y, w, h);
		return;
	}
	x = kTrayX0 + nPad * kTrayStep;
	y = kTrayChipY;
	w = kTrayChipW;
	h = kTrayChipH;
}

// -1 = the tray, -2 = nowhere.
int CCoopManager::MenuDropTarget(float x, float y) const
{
	if (m_nMenuPage != 0)
		return -2;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (!m_menuIn[i] || MenuRemote(i))
			continue;
		float rx, ry, rw, rh;
		if (MenuRegionRect(i, rx, ry, rw, rh) && InRect(x, y, rx, ry, rw, rh))
			return i;
	}
	if (InRect(x, y, kTrayX0 - 12, kTrayChipY - 12, 3 * kTrayStep + kTrayChipW + 24, kTrayChipH + 24))
		return -1;
	return -2;
}

bool CCoopManager::MenuButtonVisible(int nButton) const
{
	if ((int)s_btnRect[nButton][0] != m_nMenuPage || (s_bMenuGuest && MenuHostOnly(nButton)))
		return false;
	if (nButton >= MENU_BTN_P1 && nButton <= MENU_BTN_P4)
		return m_bCountListOpen;
	if (nButton == MENU_BTN_HORIZONTAL || nButton == MENU_BTN_VERTICAL)
		return m_nMenuCount == 2 && !m_bCountListOpen;   // the split choice is only for 2 players
	if (nButton == MENU_BTN_APPLY)
		return CoopGameRunning() || s_bMenuGuest;
	return true;
}

int CCoopManager::MenuButtonAt(float x, float y) const
{
	// The open player list is on top of everything.
	for (int b = MENU_BTN_P1; b <= MENU_BTN_P4 && m_bCountListOpen && m_nMenuPage == PAGE_PLAYERS; b++)
		if (InRect(x, y, s_btnRect[b][1], s_btnRect[b][2], s_btnRect[b][3], s_btnRect[b][4]))
			return b;
	for (int b = 0; b < MENU_BTN_COUNT; b++)
		if (MenuButtonVisible(b) && InRect(x, y, s_btnRect[b][1], s_btnRect[b][2], s_btnRect[b][3], s_btnRect[b][4]))
			return b;
	// A click on a button's drawn edge (its outline and the cursor's tip can be
	// a few pixels off the box): the nearest button within 6 pixels.
	for (int b = 0; b < MENU_BTN_COUNT; b++)
		if (MenuButtonVisible(b) && InRect(x, y, s_btnRect[b][1] - 6, s_btnRect[b][2] - 6, s_btnRect[b][3] + 12, s_btnRect[b][4] + 12))
			return b;
	return -1;
}

// The skin picture in a player's part of the monitor, below the controller.
bool CCoopManager::MenuSkinRect(int nSlot, float &x, float &y, float &w, float &h) const
{
	float rx, ry, rw, rh;
	if (!MenuRegionRect(nSlot, rx, ry, rw, rh))
		return false;
	x = rx + 4; y = ry + 18 + kChipH + 4; w = rw - 8; h = rh - 60;
	return h > 20;
}

// < and > on either side of the skin picture.
bool CCoopManager::MenuSkinAt(float x, float y, int &nSlot, int &nDir) const
{
	if (m_nMenuPage != 0)
		return false;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (!m_menuIn[i])
			continue;
		float sx, sy, sw, sh;
		if (!MenuSkinRect(i, sx, sy, sw, sh) || !InRect(x, y, sx, sy, sw, sh))
			continue;
		nSlot = i;
		if (x < sx + 28)
			nDir = -1;
		else if (x > sx + sw - 28)
			nDir = 1;
		else
			return false;
		return true;
	}
	return false;
}

// Which player's setting is under the mouse. nDir: -1/+1 for the look speed arrows, 1 for the toggles.
bool CCoopManager::MenuSettingAt(float x, float y, int &nSlot, int &nSet, int &nDir) const
{
	if (m_nMenuPage != 1)
		return false;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (!m_menuIn[i])
			continue;
		float rx, ry, rw, rh;
		SettingsCellRect(i, rx, ry, rw, rh);
		for (int s = 0; s < MENU_SET_COUNT; s++)
		{
			float sx, sy, sw, sh;
			SettingRect(rx, ry, rw, s, sx, sy, sw, sh);
			if (!InRect(x, y, sx, sy, sw, sh))
				continue;
			nSlot = i;
			nSet = s;
			nDir = 1;
			if (s == MENU_SET_LOOK)
			{
				if (x < sx + 30)
					nDir = -1;
				else if (x <= sx + sw - 30)
					return false;
			}
			return true;
		}
	}
	return false;
}

void CCoopManager::MenuChangeSetting(int nSlot, int nSet, int nDir)
{
	if (nSlot < 0 || nSlot >= COOP_MAX_PLAYERS)
		return;
	switch (nSet)
	{
	case MENU_SET_LOOK:   m_menuLook[nSlot] = CLAMP(m_menuLook[nSlot] + nDir * 20, 40, 400); break;
	case MENU_SET_INVERT: m_menuInvert[nSlot] = !m_menuInvert[nSlot]; break;
	case MENU_SET_RUMBLE: m_menuRumble[nSlot] = !m_menuRumble[nSlot]; break;
	case MENU_SET_SKIN:
		{
			int n = CoopSkinCount();
			int nCur = m_menuSkin[nSlot] < 0 ? (nDir > 0 ? -1 : 0) : m_menuSkin[nSlot];
			m_menuSkin[nSlot] = (nCur + nDir + n) % n;
		}
		break;
	}
}

void CCoopManager::MenuPressButton(int nButton)
{
	if (s_bMenuGuest && MenuHostOnly(nButton))
		return;                  // (the host's: also by the shoulder buttons)
	switch (nButton)
	{
	case MENU_BTN_P1: case MENU_BTN_P2: case MENU_BTN_P3: case MENU_BTN_P4:
		MenuSetCount(nButton - MENU_BTN_P1 + 1);
		m_bCountListOpen = false;
		break;
	case MENU_BTN_PLAYERS:    m_bCountListOpen = !m_bCountListOpen; break;
	case MENU_BTN_GAME_BACK:  m_nMenuPage = PAGE_PLAYERS; break;
	case MENU_BTN_APPLY:
	case MENU_BTN_GAME_CLOSE: CloseMenu(true); break;
	case MENU_BTN_HORIZONTAL: m_nMenuLayout = 0; break;
	case MENU_BTN_VERTICAL:   m_nMenuLayout = 1; break;
	case MENU_BTN_DIFFICULTY:  m_nMenuDifficulty = (m_nMenuDifficulty + 1) % 5; break;
	case MENU_BTN_AUTOBALANCE: m_nMenuAutoBalance = !m_nMenuAutoBalance; break;
	case MENU_BTN_ENEMY:      m_nMenuEnemy = (m_nMenuEnemy + 1) % 3; break;
	case MENU_BTN_FRIENDLY:   m_nMenuFriendly = !m_nMenuFriendly; break;
	case MENU_BTN_CHEATS:     m_nMenuCheats = !m_nMenuCheats; break;
	case MENU_BTN_RESPAWN:    m_nMenuRespawn = !m_nMenuRespawn; break;
	case MENU_BTN_TEXT:       m_nMenuText = !m_nMenuText; break;
	case MENU_BTN_MARKERS:    m_nMenuMarkers = !m_nMenuMarkers; break;
	case MENU_BTN_HEALTH:     m_nMenuHealth = !m_nMenuHealth; break;
	case MENU_BTN_AMMO:       m_nMenuAmmo = !m_nMenuAmmo; break;
	case MENU_BTN_SAVE_PREV:
		if (!m_saves.empty())
			m_nMenuSave = (m_nMenuSave + (int)m_saves.size() - 1) % (int)m_saves.size();
		break;
	case MENU_BTN_SAVE:
		if (!m_saves.empty())
			m_nMenuSave = (m_nMenuSave + 1) % (int)m_saves.size();
		break;
	case MENU_BTN_LOAD:       MenuStartGame(true); break;
	case MENU_BTN_LEVEL_PREV:
		if (!m_levels.empty())
			m_nMenuLevel = (m_nMenuLevel + (int)m_levels.size() - 1) % (int)m_levels.size();
		break;
	case MENU_BTN_LEVEL:
		if (!m_levels.empty())
			m_nMenuLevel = (m_nMenuLevel + 1) % (int)m_levels.size();
		break;
	case MENU_BTN_START:      MenuStartGame(false); break;
	case MENU_BTN_DONE:
		// CONTINUE to the co-op game page, also during a game (its options,
		// friendly fire; APPLY & CLOSE there sets them, closes the screen
		// and players join and leave).
		m_nMenuPage = PAGE_GAME;
		m_nDragPad = -1;
		m_bCountListOpen = false;
		// (during a game NEW CO-OP GAME would end it: a second A must not)
		m_nGameSel = IsGameRunning() ? MENU_BTN_GAME_CLOSE : MENU_BTN_START;
		break;
	case MENU_BTN_SETTINGS: m_nMenuPage = 1; m_nDragPad = -1; m_bCountListOpen = false; break;
	case MENU_BTN_BACK:     m_nMenuPage = 0; break;
	case MENU_BTN_PROFILES: OpenProfilesPage(PAGE_PLAYERS); break;
	case MENU_BTN_PROF_BACK: ProfileBack(); break;
	case MENU_BTN_CONTROLS:
	case MENU_BTN_PLAYERS_CONTROLS:
		m_nCtlFrom = nButton == MENU_BTN_PLAYERS_CONTROLS ? PAGE_PLAYERS : PAGE_SETTINGS;   // leaving goes back there
		m_nDragPad = -1;
		m_bCountListOpen = false;
		m_nMenuPage = PAGE_CONTROLS;
		m_ctlSlot = 0;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			m_ctlListen[i] = false;
		break;
	case MENU_BTN_CTL_BACK:
		MenuApplyBinds();
		m_nMenuPage = m_nCtlFrom;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			m_ctlListen[i] = false;
		break;
	case MENU_BTN_CTL_RESET:
		{
			int s = CLAMP(m_ctlSlot, 0, COOP_MAX_PLAYERS - 1);
			CoopDefaultBinds(m_menuBinds[s]);
			m_ctlListen[s] = false;
		}
		break;
	case MENU_BTN_CTL_TYPE:
		{
			int s = CLAMP(m_ctlSlot, 0, COOP_MAX_PLAYERS - 1);
			m_menuPadType[s] = (m_menuPadType[s] + 1) % COOP_PADTYPE_COUNT;
			m_menuPadTypeAuto[s] = false;
		}
		break;
	case MENU_BTN_CANCEL:   CloseMenu(false); break;
	case MENU_BTN_CLAIM:
		// Every controller leaves its player; then each controller whose A is
		// pressed takes the next player, 1 first. The controllers' numbers
		// (XInput slots) can be in any order (Steam Input renumbers them), this
		// goes by who presses first. Pressing the button again stops it.
		m_bClaimPads = !m_bClaimPads;
		if (m_bClaimPads)
			for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			{
				m_menuPads[i] = -1;
				m_carryAt[i] = kNoCarry;
			}
		CoopTrack("co-op screen: controllers join by A %s", m_bClaimPads ? "started" : "stopped");
		break;
	case MENU_BTN_DEFAULTS:
		m_nMenuCount = 1;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			m_menuIn[i] = i == 0;
			m_carryAt[i] = kNoCarry;
			m_menuPads[i] = -1;
			m_menuLook[i] = 160;
			m_menuInvert[i] = 0;
			m_menuRumble[i] = 1;
			CoopDefaultBinds(m_menuBinds[i]);
			m_menuPadType[i] = CoopDetectPadType();
			m_menuPadTypeAuto[i] = true;
			m_ctlListen[i] = false;
			m_menuSkin[i] = FindSkin(CoopDefaultSkin(i));
		}
		m_menuPads[0] = 0;
		m_nMenuDifficulty = 1;
		m_nMenuAutoBalance = 0;
		if (s_bMenuGuest)
		{
			for (int i = 1; i < COOP_MAX_PLAYERS; i++)
				if (CoopNetCouchSlot(i) > 0)
					MenuAddPlayer(i);
		}
		else if (CoopGameRunning() && GetPlayerCount() > 1)
		{
			// (the players of the game stay in it, whatever their numbers)
			for (int i = 1; i < COOP_MAX_PLAYERS; i++)
				if (m_players[i].bActive)
					MenuAddPlayer(i);
		}
		else
			MenuSetCount(2);
		m_nMenuLayout = 0;
		m_nMenuEnemy = 0;
		m_nMenuFriendly = 1;
		m_nMenuCheats = 0;
		m_nMenuRespawn = 0;
		m_nMenuText = 0;
		m_nMenuMarkers = 1;
		m_nMenuAmmo = 1;
		m_nMenuHealth = 0;
		break;
	}
}

// The mouse takes the controller icon under the cursor, and lets go of it.
bool CCoopManager::MenuGrab()
{
	if (m_nMenuPage != PAGE_PLAYERS || m_bCountListOpen)
		return false;
	for (int k = COOP_MAX_PADS - 1; k >= 0 && m_nDragPad < 0; k--)
	{
		float x, y, w, h;
		MenuChipRect(k, x, y, w, h);
		if (!InRect(m_fCursorX, m_fCursorY, x, y, w, h))
			continue;
		m_nDragPad = k;
		m_carryAt[k] = kNoCarry;
		m_fDragDX = m_fCursorX - x;
		m_fDragDY = m_fCursorY - y;
	}
	return m_nDragPad >= 0;
}

void CCoopManager::MenuDrop()
{
	if (m_nDragPad < 0)
		return;
	int nTarget = MenuDropTarget(m_fCursorX, m_fCursorY);
	if (nTarget >= -1)
	{
		CoopTrack("co-op screen: controller %d dragged from %d to %d (0 = tray, else the player)", m_nDragPad + 1, MenuSlotOfPad(m_nDragPad) + 1, nTarget + 1);
		MenuPlacePad(m_nDragPad, nTarget);
	}
	m_nDragPad = -1;
}

// A controller that carries its own icon: stick or D-pad to the next part of the
// screen in that direction (up from the top row: the tray), A puts it down, B back.
// true = this controller does nothing else on this frame.
bool CCoopManager::MenuCarry(int nPad)
{
	const SCoopPadState &pad = m_input.GetPad(nPad);
	if (m_nMenuPage != PAGE_PLAYERS || !pad.connected || (m_carryAt[nPad] >= 0 && !MenuHas(m_carryAt[nPad])))
	{
		m_carryAt[nPad] = kNoCarry;
		return false;
	}
	int nDx = pad.Pressed(COOP_PAD_RIGHT) ? 1 : (pad.Pressed(COOP_PAD_LEFT) ? -1 : 0);
	int nDy = pad.Pressed(COOP_PAD_DOWN) ? 1 : (pad.Pressed(COOP_PAD_UP) ? -1 : 0);
	if (fabsf(pad.lx) < 0.3f && fabsf(pad.ly) < 0.3f)
		m_carryLatch[nPad] = false;
	else if (!nDx && !nDy && !m_carryLatch[nPad] && max(fabsf(pad.lx), fabsf(pad.ly)) > 0.6f)
	{
		m_carryLatch[nPad] = true;
		if (fabsf(pad.lx) > fabsf(pad.ly))
			nDx = pad.lx > 0 ? 1 : -1;
		else
			nDy = pad.ly > 0 ? -1 : 1;
	}
	if (nDx || nDy)
		m_carryAt[nPad] = MenuCarryNext(m_carryAt[nPad], nDx, nDx ? 0 : nDy);
	if (pad.Pressed(COOP_PAD_A))
	{
		CoopTrack("co-op screen: controller %d puts its icon from %d on %d (0 = tray, else the player)", nPad + 1, MenuSlotOfPad(nPad) + 1, m_carryAt[nPad] + 1);
		MenuPlacePad(nPad, m_carryAt[nPad]);
		m_carryAt[nPad] = kNoCarry;
	}
	else if (pad.Pressed(COOP_PAD_B))
		m_carryAt[nPad] = kNoCarry;
	if (m_carryAt[nPad] == kNoCarry)
		m_menuStickLatch[nPad] = true;   // (the stick that carried it does not change the skin)
	return true;
}

// From a part of the screen (-1 = the tray) to the next one in a direction.
int CCoopManager::MenuCarryNext(int nFrom, int nDx, int nDy) const
{
	if (nFrom < 0)
		return nDy > 0 ? 0 : nFrom;
	float ax, ay, aw, ah;
	if (!MenuRegionRect(nFrom, ax, ay, aw, ah))
		return -1;
	int nBest = nFrom;
	float fBest = 1e9f;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		float x, y, w, h;
		if (i == nFrom || !MenuRegionRect(i, x, y, w, h))
			continue;
		float dx = x + w * 0.5f - ax - aw * 0.5f, dy = y + h * 0.5f - ay - ah * 0.5f;
		float fAlong = dx * nDx + dy * nDy, fSide = nDx ? fabsf(dy) : fabsf(dx);
		// (3 players: right from the wide top one goes to the lower right)
		if (fAlong > 20.0f && fAlong + 2.0f * fSide < fBest)
		{
			fBest = fAlong + 2.0f * fSide;
			nBest = i;
		}
	}
	return nBest == nFrom && nDy < 0 ? -1 : nBest;
}

// The small X in the title of players 2-4: they leave.
bool CCoopManager::MenuLeaveRect(int nSlot, float &x, float &y, float &w, float &h) const
{
	float rx, ry, rw, rh;
	if (nSlot < 1 || MenuRemote(nSlot) || !MenuRegionRect(nSlot, rx, ry, rw, rh))
		return false;
	x = rx + rw - 58; y = ry; w = 58; h = 15;
	return true;
}

int CCoopManager::MenuLeaveAt(float mx, float my) const
{
	float x, y, w, h;
	for (int i = 1; i < COOP_MAX_PLAYERS && m_nMenuPage == PAGE_PLAYERS; i++)
		if (MenuLeaveRect(i, x, y, w, h) && InRect(mx, my, x, y, w, h))
			return i;
	return -1;
}

//////////////////////////////////////////////////////////////////////
// Input while the screen is open.
//////////////////////////////////////////////////////////////////////
void CCoopManager::UpdateMenu()
{
	// A joined PC: the connection ended, a story video came up or my body is gone.
	if (m_nMenuPage != PAGE_ONLINE && s_bMenuGuest != (m_bGuest && CoopNetClient()))
	{
		CoopTrack("co-op screen: closed, this PC %s", s_bMenuGuest ? "is not in the other game any more" : "joined a game");
		s_bMenuGuest = false;
		m_bMenuOpen = false;
		m_nMenuCloseFrame = m_nFrame;
		m_nDragPad = -1;
		return;
	}
	if (m_nMenuPage != PAGE_ONLINE && s_bMenuGuest && (IsVideoUp() || GetPlayer(GetP1Id()) == 0))
	{
		CloseMenu(false);
		return;
	}
	if (m_nMenuPage == PAGE_ONLINE)
	{
		OnlineMenuUpdate();
		return;
	}
	ISystem *pSystem = m_pGame->GetSystem();
	IInput *pInput = pSystem->GetIInput();
	bool bConsole = pSystem->GetIConsole()->IsOpened();

	// Mouse and keyboard.
	if (pInput && !bConsole)
	{
		if (m_pGame->m_bMenuOverlay)
		{
			// The menu's own cursor position.
			m_fCursorX = pInput->MouseGetVScreenX();
			m_fCursorY = pInput->MouseGetVScreenY();
		}
		else
		{
			m_fCursorX += pInput->MouseGetDeltaX();
			m_fCursorY += pInput->MouseGetDeltaY();
		}
		m_fCursorX = CLAMP(m_fCursorX, 0.0f, 799.0f);
		m_fCursorY = CLAMP(m_fCursorY, 0.0f, 599.0f);

		if (m_nMenuPage != PAGE_PROFILES && m_nFrame != m_nMenuOpenFrame)
		{
			if (pInput->KeyPressed(XKEY_ESCAPE))
			{
				if (m_nMenuPage == PAGE_CONTROLS)
				{
					bool bAny = false;
					for (int i = 0; i < COOP_MAX_PLAYERS; i++)
						if (m_ctlListen[i])
							bAny = true, m_ctlListen[i] = false;
					if (!bAny)
						MenuPressButton(MENU_BTN_CTL_BACK);
				}
				else if (m_nMenuPage != 0)
					m_nMenuPage = 0;
				else
				{
					CloseMenu(false);
					return;
				}
			}
			if (pInput->KeyPressed(XKEY_F2) || pInput->KeyPressed(XKEY_RETURN))
			{
				if (m_nMenuPage != PAGE_GAME)
					MenuPressButton(MENU_BTN_DONE);   // continue to the co-op game page
				else
				{
					CloseMenu(true);
					return;
				}
			}
		}

		if (m_nMenuPage == PAGE_PROFILES)
			ProfileMouse(pInput->MousePressed(XKEY_MOUSE1));
		else if (m_nDragPad < 0 && pInput->MousePressed(XKEY_MOUSE1))
		{
			// Pick up a controller chip, change a player's setting, or press a button.
			MenuGrab();
			int nSlot, nSet, nDir;
			int nListButton = m_bCountListOpen ? MenuButtonAt(m_fCursorX, m_fCursorY) : -1;
			if (m_bCountListOpen && (nListButton < MENU_BTN_P1 || nListButton > MENU_BTN_P4) && nListButton != MENU_BTN_PLAYERS)
			{
				m_bCountListOpen = false;   // a click outside the open list closes it
				m_nDragPad = -1;
			}
			else if (m_nDragPad < 0 && m_nMenuPage == PAGE_CONTROLS && MenuControlsClick())
				;
			else if (m_nDragPad < 0 && MenuSettingAt(m_fCursorX, m_fCursorY, nSlot, nSet, nDir))
				MenuChangeSetting(nSlot, nSet, nDir);
			else if (m_nDragPad < 0 && (nSlot = MenuLeaveAt(m_fCursorX, m_fCursorY)) > 0)
				MenuRemovePlayer(nSlot);
			else if (m_nDragPad < 0 && MenuSkinAt(m_fCursorX, m_fCursorY, nSlot, nDir))
				MenuChangeSetting(nSlot, MENU_SET_SKIN, nDir);
			else if (m_nDragPad < 0)
			{
				int nButton = MenuButtonAt(m_fCursorX, m_fCursorY);
				CoopTrack("co-op screen: mouse click at %.0f,%.0f on page %d: button %d", m_fCursorX, m_fCursorY, m_nMenuPage, nButton);
				if (nButton >= 0)
				{
					MenuPressButton(nButton);
					if (!m_bMenuOpen)
						return;
				}
			}
		}
		else if (m_nDragPad >= 0 && !pInput->MouseDown(XKEY_MOUSE1))
			MenuDrop();
	}
	else if (m_nDragPad >= 0)
		m_nDragPad = -1;

	// Controllers: each one moves its own chip and changes its own player's settings.
	if (m_nFrame == m_nMenuOpenFrame)
		return;
	if (m_nMenuPage == PAGE_PROFILES)
	{
		ProfilesUpdate();
		return;
	}
	static bool s_bStickY[COOP_MAX_PADS] = { false, false, false, false };
	if (m_nMenuPage == PAGE_CONTROLS)
		MenuControlsUpdate();
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		const SCoopPadState &pad = m_input.GetPad(k);
		if (!pad.connected || m_nMenuPage == PAGE_CONTROLS)
			continue;
		if (m_carryAt[k] != kNoCarry && MenuCarry(k))
			continue;
		if (pad.Pressed(COOP_PAD_START) && s_nCtlLeaveFrame != m_nFrame)
		{
			if (m_nMenuPage != PAGE_GAME)
			{
				MenuPressButton(MENU_BTN_DONE);   // continue
				continue;
			}
			CloseMenu(true);
			return;
		}
		if (pad.Pressed(COOP_PAD_B) && s_nCtlLeaveFrame != m_nFrame)
		{
			if (m_nMenuPage != 0)
			{
				m_nMenuPage = 0;
				continue;
			}
			CloseMenu(false);
			return;
		}
		if (pad.Pressed(COOP_PAD_RT) && m_nMenuPage == PAGE_GAME && !s_bMenuGuest)
		{
			// (during a game it would end that one at once, for a trigger touched
			// by accident: it only goes to the button then, A starts)
			if (IsGameRunning() && m_nGameSel != MENU_BTN_START)
			{
				m_nGameSel = MENU_BTN_START;
				continue;
			}
			MenuPressButton(MENU_BTN_START);
			return;
		}

		int nDir = 0;
		if (pad.Pressed(COOP_PAD_RIGHT)) nDir = 1;
		if (pad.Pressed(COOP_PAD_LEFT))  nDir = -1;
		if (fabsf(pad.lx) < 0.3f)
			m_menuStickLatch[k] = false;
		else if (!m_menuStickLatch[k] && fabsf(pad.lx) > 0.6f)
		{
			nDir = pad.lx > 0 ? 1 : -1;
			m_menuStickLatch[k] = true;
		}

		// Level picker: on its own, so no other input on the same frame (a
		// stick a little off centre) takes the press.
		if (m_nMenuPage == PAGE_GAME && pad.Pressed(COOP_PAD_LB))
		{
			MenuPressButton(MENU_BTN_LEVEL_PREV);
			CoopTrack("co-op screen: controller %d LB -> level %d", k + 1, m_nMenuLevel);
		}
		if (m_nMenuPage == PAGE_GAME && pad.Pressed(COOP_PAD_RB))
		{
			MenuPressButton(MENU_BTN_LEVEL);
			CoopTrack("co-op screen: controller %d RB -> level %d", k + 1, m_nMenuLevel);
		}

		// Co-op game page: the D-pad or left stick goes from button to button, A
		// presses it. (Before, its options and LOAD needed the mouse, and UP / DOWN
		// changed the look speed unseen.)
		if (m_nMenuPage == PAGE_GAME)
		{
			int nDy = pad.Pressed(COOP_PAD_DOWN) ? 1 : (pad.Pressed(COOP_PAD_UP) ? -1 : 0);
			if (fabsf(pad.lx) < 0.3f && fabsf(pad.ly) < 0.3f)
				s_bStickY[k] = false;
			else if (!nDir && !s_bStickY[k] && fabsf(pad.ly) > 0.6f && fabsf(pad.ly) > fabsf(pad.lx))
			{
				nDy = pad.ly > 0 ? -1 : 1;
				s_bStickY[k] = true;
			}
			if (nDir || nDy)
			{
				int n = MenuGameNext(m_nGameSel, nDir, nDir ? 0 : nDy);
				if (n >= 0)
					m_nGameSel = n;
			}
			else if (pad.Pressed(COOP_PAD_A) && m_nGameSel >= 0 && MenuButtonVisible(m_nGameSel))
			{
				CoopTrack("co-op screen: controller %d A on button %d", k + 1, m_nGameSel);
				MenuPressButton(m_nGameSel);
				if (!m_bMenuOpen || m_nMenuPage != PAGE_GAME)
					return;
			}
			continue;
		}
		// Players page -> players settings -> controls with RB, back with LB;
		// LB on the players page: straight to the controls.
		if (pad.Pressed(COOP_PAD_RB))
		{
			MenuPressButton(m_nMenuPage == PAGE_PLAYERS ? MENU_BTN_SETTINGS : MENU_BTN_CONTROLS);
			return;
		}
		if (pad.Pressed(COOP_PAD_RT) && m_nMenuPage == PAGE_PLAYERS)
		{
			MenuPressButton(MENU_BTN_PROFILES);
			return;
		}
		if (pad.Pressed(COOP_PAD_LB))
		{
			MenuPressButton(m_nMenuPage == PAGE_PLAYERS ? MENU_BTN_PLAYERS_CONTROLS : MENU_BTN_BACK);
			return;
		}

		int nCur = MenuSlotOfPad(k);
		if (nDir && nCur >= 0)
		{
			// Placed: left/right changes this player's skin.
			if (m_nMenuPage == 0)
				MenuChangeSetting(nCur, MENU_SET_SKIN, nDir);
		}
		else if (nDir && m_nMenuPage == 0)
		{
			// In the tray: right goes to the first player without a controller.
			int s = nCur + nDir;
			while (s >= 0 && s < COOP_MAX_PLAYERS && (!m_menuIn[s] || m_menuPads[s] >= 0))
				s += nDir;
			if (s >= -1 && s < COOP_MAX_PLAYERS && s != nCur)
				MenuPlacePad(k, s);
		}
		else if (pad.Pressed(COOP_PAD_A) && nCur < 0 && m_bClaimPads)
		{
			// Joining by A: the next player in order, 1 first.
			int s = -1;
			for (int i = 0; i < COOP_MAX_PLAYERS && s < 0; i++)
				if (m_menuIn[i] && m_menuPads[i] < 0 && !MenuRemote(i))
					s = i;
			if (s >= 0)
			{
				MenuPlacePad(k, s);
				CoopTrack("co-op screen: controller %d (XInput slot %d) joined as player %d by A", k + 1, k + 1, s + 1);
			}
			bool bAll = true;
			for (int i = 0; i < COOP_MAX_PLAYERS; i++)
				if (m_menuIn[i] && m_menuPads[i] < 0 && !MenuRemote(i))
					bAll = false;
			if (bAll)
				m_bClaimPads = false;
		}
		else if (pad.Pressed(COOP_PAD_A) && nCur < 0)
		{
			unsigned int nOn = 0;
			for (int i = 0; i < COOP_MAX_PADS; i++)
				if (m_input.GetPad(i).connected)
					nOn |= 1 << i;
			int s = MenuJoinSlot(nOn);
			if (s >= 0 && !m_menuIn[s])
			{
				MenuAddPlayer(s);
				m_menuPads[s] = -1;
			}
			if (s >= 0)
				MenuPlacePad(k, s);
		}
		else if (pad.Pressed(COOP_PAD_A) && nCur >= 0 && !m_bClaimPads && m_nMenuPage == PAGE_PLAYERS)
		{
			// Picks the own icon up: carried from here on (MenuCarry).
			m_carryAt[k] = nCur;
			m_carryLatch[k] = true;
			CoopTrack("co-op screen: controller %d picks up its icon (player %d)", k + 1, nCur + 1);
		}
		else if (pad.Pressed(COOP_PAD_X) && nCur >= 0 && m_nMenuPage == PAGE_PLAYERS)
		{
			// Out: players 2-4 with their part of the screen, player 1 gives the controller back.
			if (nCur > 0)
				MenuRemovePlayer(nCur);
			else
				MenuPlacePad(k, -1);
			CoopTrack("co-op screen: controller %d X: player %d %s", k + 1, nCur + 1, nCur > 0 ? "leaves" : "without a controller");
		}
		else if (pad.Pressed(COOP_PAD_Y) && m_nMenuCount == 2)
			m_nMenuLayout = m_nMenuLayout ? 0 : 1;
		else if (pad.Pressed(COOP_PAD_BACK) && m_nMenuPage == PAGE_PLAYERS)
			MenuSetCount(m_nMenuCount % COOP_MAX_PLAYERS + 1);

		else if (nCur >= 0 && m_nMenuPage == PAGE_SETTINGS)
		{
			// Own settings (only where they are shown).
			if (pad.Pressed(COOP_PAD_UP))     MenuChangeSetting(nCur, MENU_SET_LOOK, 1);
			if (pad.Pressed(COOP_PAD_DOWN))   MenuChangeSetting(nCur, MENU_SET_LOOK, -1);
			if (pad.Pressed(COOP_PAD_RTHUMB)) MenuChangeSetting(nCur, MENU_SET_INVERT, 1);
			if (pad.Pressed(COOP_PAD_LTHUMB)) MenuChangeSetting(nCur, MENU_SET_RUMBLE, 1);
		}
	}

	// Short rumble after a move.
	float fNow = RealTime(m_pGame);
	for (int k = 0; k < COOP_MAX_PADS; k++)
		if (fNow - m_fPadFlash[k] > 0.15f && fNow - m_fPadFlash[k] < 0.5f)
			m_input.SetRumble(k, 0, 0);
}

//////////////////////////////////////////////////////////////////////
// Drawing.
//////////////////////////////////////////////////////////////////////
void CCoopManager::MenuRect(float x, float y, float w, float h, float r, float g, float b, float a)
{
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
	pRenderer->Draw2dImage(x, y, w, h, -1, 0, 0, 0, 0, 0, r, g, b, a, 0);
}

// The width MenuText gives a text, in 800x600 units of the whole screen.
float CCoopManager::MenuTextWidth(const char *szText, float fSize)
{
	ISystem *pSystem = m_pGame->GetSystem();
	ICryFont *pCryFont = pSystem->GetICryFont();
	IFFont *pFont = pCryFont ? pCryFont->GetFont("Default") : 0;
	int nWidth = pSystem->GetIRenderer()->GetWidth();
	if (!pFont || nWidth < 1)
		return 0;
	pFont->Reset();
	pFont->UseRealPixels(false);
	pFont->SetEffect("Default");
	pFont->SetSize(vector2f(fSize, fSize));
	return pFont->GetTextSize(szText).x * 800.0f / (float)nWidth;
}

// nAlign: 0 = left, 1 = centre. The text is centred up and down in the box.
void CCoopManager::MenuText(float x, float y, float w, float h, const char *szText, float fSize, float r, float g, float b, float a, int nAlign)
{
	ISystem *pSystem = m_pGame->GetSystem();
	IRenderer *pRenderer = pSystem->GetIRenderer();
	ICryFont *pCryFont = pSystem->GetICryFont();
	if (!pCryFont)
		return;
	IFFont *pFont = pCryFont->GetFont("Default");
	if (!pFont)
		return;
	pFont->Reset();
	pFont->UseRealPixels(false);
	pFont->SetEffect("Default");
	pFont->SetSize(vector2f(fSize, fSize));
	pFont->SetColor(color4f(r, g, b, a));
	vector2f vSize = pFont->GetTextSize(szText);
	float fW = vSize.x * 800.0f / (float)pRenderer->GetWidth();
	float fH = vSize.y * 600.0f / (float)pRenderer->GetHeight();
	float fX = (nAlign == 1) ? x + (w - fW) * 0.5f : (nAlign == 2 ? x + w - fW : x);
	float fY = y + (h - fH) * 0.5f;
	pFont->DrawString(fX, fY, szText);
	pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
}

#ifndef COOP_VERSION_STR
#define COOP_VERSION_STR "dev"
#endif

// Top right of every game menu (main menu, pause menu, options...): the mod's
// panel, as in the Area 51 mod. In 800x600 units, so it scales with the screen.
void CCoopManager::DrawMenuLabel()
{
	if (!m_pGame->m_bMenuOverlay || m_bMenuOpen)
		return;
	// Only on the main menu itself (before or during a game), not its sub-pages.
	{
		CUISystem *pUI = m_pGame->GetUISystem();
		CUIScreen *pMainScr = pUI ? pUI->GetScreen(string("MainScreen")) : 0;
		CUIScreen *pInScr = pUI ? pUI->GetScreen(string("MainScreenInGame")) : 0;
		if (!pUI || !((pMainScr && pUI->IsScreenActive(pMainScr)) || (pInScr && pUI->IsScreenActive(pInScr))))
			return;
	}
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	if (!pRenderer)
		return;
	static const char *s_lines[] =
	{
		0,   // title with the version
		"",
		"Thank you all for playing this passion",
		"project, this mod will ALWAYS be free.",
		"Made with love and passion,",
		"",
		"by VortexHyperBeast.",
		"",
		"Consider supporting me on my Kofi page",
		"or endorsing this mod on NexusMods!",
	};
	const int nLines = sizeof(s_lines) / sizeof(s_lines[0]);
	const float fLine = 14.0f, w = 206, x = 800 - 8 - w, y = 22;   // fits the longest line
	const float h = 12 + nLines * fLine;
	pRenderer->Set2DMode(1, pRenderer->GetWidth(), pRenderer->GetHeight());
	pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
	MenuRect(x, y, w, h, 0.02f, 0.10f, 0.07f, 0.70f);
	MenuOutline(x, y, w, h, 1, 0.35f, 0.75f, 0.55f, 0.6f);
	for (int i = 0; i < nLines; i++)
	{
		const char *szLine = s_lines[i];
		if (i == 0)
			MenuText(x + 10, y + 6, w - 20, fLine + 2, "SPLITSCREEN CO-OP  v" COOP_VERSION_STR, 14, 0.85f, 1.0f, 0.9f, 1, 0);
		else if (szLine[0])
			MenuText(x + 10, y + 6 + i * fLine, w - 20, fLine, szLine, 12, 0.85f, 1.0f, 0.9f, 1, 0);
	}
	pRenderer->Set2DMode(0, 0, 0);
}

void CCoopManager::DrawMenu()
{
	if (!m_bMenuOpen)
		return;
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	if (!pRenderer)
		return;
	if (m_nMenuPage == PAGE_ONLINE)
	{
		OnlineMenuDraw();
		return;
	}
	float fNow = RealTime(m_pGame);
	const float gold[3] = { 0.9f, 0.75f, 0.35f };
	bool bSettings = m_nMenuPage == PAGE_SETTINGS;
	bool bGame = m_nMenuPage == PAGE_GAME;
	bool bControls = m_nMenuPage == PAGE_CONTROLS;
	bool bProfiles = m_nMenuPage == PAGE_PROFILES;

	pRenderer->Set2DMode(1, pRenderer->GetWidth(), pRenderer->GetHeight());
	pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);

	// The whole display, nothing of the game or menu behind it.
	MenuRect(0, 0, 800, 600, 0.06f, 0.08f, 0.07f, 1);
	{
		// The mod's menu picture behind the screen, darkened so the screen reads well.
		float uv[4];
		int nBg = GetMenuBackground(uv);
		if (nBg)
		{
			pRenderer->Draw2dImage(0, 0, 800, 600, nBg, uv[0], uv[1], uv[2], uv[3], 0, 1, 1, 1, 1, 0);
			MenuRect(0, 0, 800, 600, 0.03f, 0.04f, 0.035f, 0.72f);
		}
	}
	MenuOutline(kPanelX + 2, kPanelY + 2, kPanelW - 4, kPanelH - 4, 2, gold[0], gold[1], gold[2], 0.9f);
	MenuText(200, 14, 400, 30, bProfiles ? "PLAYER PROFILES" : bControls ? "PLAYER CONTROLS" : (bSettings ? "PLAYERS SETTINGS" : (bGame ? "CO-OP GAME" : "SPLITSCREEN CO-OP")), 22, 1, 0.85f, 0.45f, 1, 1);

	if (bGame && s_bMenuGuest)
	{
		MenuText(kOptX, 312, kOptW, 18, "OPTIONS OF THIS PC", 12, 1, 0.85f, 0.45f, 1, 1);
		MenuText(100, 200, 600, 22, "You play in somebody else's game.", 16, 1, 1, 1, 1, 1);
		MenuText(100, 226, 600, 22, "Level, checkpoints, difficulty, friendly fire and the other options are the host's.", 13, 0.85f, 0.9f, 0.87f, 1, 1);
	}
	else if (bGame)
	{
		MenuText(kOptX, 62, kOptW, 18, "OPTIONS", 12, 1, 0.85f, 0.45f, 1, 1);
		MenuText(kLvlX, 62, kLvlW, 18, "NEW GAME: LEVEL", 12, 1, 0.85f, 0.45f, 1, 1);
		MenuText(kSaveX, 62, kSaveW, 18, "CO-OP SAVES", 12, 1, 0.85f, 0.45f, 1, 1);

		// The chosen level's loading picture.
		string szLevel = m_levels.empty() ? string() : m_levels[m_nMenuLevel];
		int nLevelTex = szLevel.empty() ? 0 : MenuTexture("Levels/" + szLevel + "/loadscreen_" + szLevel + ".dds");
		DrawPicture(kLvlX, 120, kLvlW, 142, nLevelTex, szLevel.c_str());

		// The save's checkpoint picture (as the game's own load screen shows it),
		// or its level's loading picture.
		int nSaveTex = 0;
		const char *szSaveName = "no co-op saves yet";
		if (!m_saves.empty())
		{
			const SCoopSave &sv = m_saves[m_nMenuSave];
			szSaveName = sv.szLevel.c_str();
			nSaveTex = MenuTexture("textures/checkpoints/" + sv.szFile + ".dds");
			if (!nSaveTex && !sv.szLevel.empty())
				nSaveTex = MenuTexture("Levels/" + sv.szLevel + "/loadscreen_" + sv.szLevel + ".dds");
		}
		DrawPicture(kSaveX, 84, kSaveW, 198, nSaveTex, szSaveName);
	}
	else if (bControls)
		DrawControlsPage();
	else if (bProfiles)
		ProfilesDraw();
	else if (bSettings)
	{
		// One box per player: their controls, look speed, invert, rumble.
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			if (!m_menuIn[i])
				continue;
			float rx, ry, rw, rh;
			SettingsCellRect(i, rx, ry, rw, rh);
			const float *c = s_playerColor[max(MenuNumber(i), 1) - 1];
			MenuRect(rx, ry, rw, rh, c[0] * 0.2f, c[1] * 0.2f, c[2] * 0.2f, 1);
			MenuOutline(rx, ry, rw, rh, 1.5f, c[0], c[1], c[2], 0.9f);
			MenuRect(rx, ry, rw, 22, c[0] * 0.85f, c[1] * 0.85f, c[2] * 0.85f, 1);
			char szTitle[56];
			MenuTitle(i, szTitle, sizeof(szTitle));
			MenuText(rx, ry, rw, 22, szTitle, 14, 0.05f, 0.05f, 0.05f, 1, 1);

			// Controls (changed on the main screen).
			float cy = ry + 32, ch = 28;
			char szPad[32];
			if (m_menuPads[i] >= 0)
				_snprintf(szPad, sizeof(szPad), m_input.GetPad(m_menuPads[i]).connected ? "PAD %d" : "PAD %d (off)", m_menuPads[i] + 1);
			else
				strcpy(szPad, "NO PAD");
			if (i == 0)
			{
				float kw = (rw - 30) * 0.5f;
				MenuRect(rx + 10, cy, kw, ch, 0.25f, 0.25f, 0.25f, 1);
				MenuOutline(rx + 10, cy, kw, ch, 1, 0.6f, 0.6f, 0.6f, 1);
				MenuText(rx + 10, cy, kw, ch, "KB + MOUSE", 12, 0.9f, 0.9f, 0.9f, 1, 1);
				MenuRect(rx + 20 + kw, cy, kw, ch, c[0] * 0.5f, c[1] * 0.5f, c[2] * 0.5f, 1);
				MenuOutline(rx + 20 + kw, cy, kw, ch, 1, c[0], c[1], c[2], 1);
				MenuText(rx + 20 + kw, cy, kw, ch, szPad, 12, 1, 1, 1, 1, 1);
			}
			else
			{
				float kw = (rw - 30) * 0.5f;
				float kx = rx + (rw - kw) * 0.5f;
				MenuRect(kx, cy, kw, ch, c[0] * 0.3f, c[1] * 0.3f, c[2] * 0.3f, 1);
				MenuOutline(kx, cy, kw, ch, 1, c[0], c[1], c[2], 1);
				MenuText(kx, cy, kw, ch, szPad, 12, 1, 1, 1, m_menuPads[i] >= 0 ? 1.0f : 0.6f, 1);
			}

			for (int st = 0; st < MENU_SET_COUNT; st++)
			{
				float sx, sy, sw, sh;
				SettingRect(rx, ry, rw, st, sx, sy, sw, sh);
				bool bHover = InRect(m_fCursorX, m_fCursorY, sx, sy, sw, sh);
				MenuRect(sx, sy, sw, sh, 0, 0, 0, bHover ? 0.55f : 0.35f);
				char szLine[48];
				if (st == MENU_SET_LOOK)
				{
					_snprintf(szLine, sizeof(szLine), "LOOK SPEED %d", m_menuLook[i]);
					MenuText(sx + 4, sy, 24, sh, "<", 13, 1, 1, 1, 1, 1);
					MenuText(sx + sw - 28, sy, 24, sh, ">", 13, 1, 1, 1, 1, 1);
				}
				else if (st == MENU_SET_INVERT)
					_snprintf(szLine, sizeof(szLine), "INVERT LOOK: %s", m_menuInvert[i] ? "ON" : "OFF");
				else
					_snprintf(szLine, sizeof(szLine), "RUMBLE: %s", m_menuRumble[i] ? "ON" : "OFF");
				MenuText(sx, sy, sw, sh, szLine, 12, 0.92f, 0.92f, 0.92f, 1, 1);
			}
		}
	}
	else
	{
		int nDropTarget = (m_nDragPad >= 0) ? MenuDropTarget(m_fCursorX, m_fCursorY) : -2;

		// Controller tray, above the monitor.
		MenuOutline(kTrayX0 - 8, kTrayChipY - 6, 3 * kTrayStep + kTrayChipW + 16, kTrayChipH + 12, 1,
			0.5f, 0.5f, 0.5f, nDropTarget == -1 ? 1.0f : 0.4f);
		for (int k = 0; k < COOP_MAX_PADS; k++)
			if (MenuSlotOfPad(k) >= 0)
				MenuOutline(kTrayX0 + k * kTrayStep, kTrayChipY, kTrayChipW, kTrayChipH, 1, 0.4f, 0.4f, 0.4f, 0.4f);

		// Monitor with its stand.
		MenuRect(kMonX, kMonY, kMonW, kMonH, 0.13f, 0.13f, 0.14f, 1);
		MenuOutline(kMonX, kMonY, kMonW, kMonH, 2, 0.35f, 0.35f, 0.38f, 1);
		MenuRect(kScrX, kScrY, kScrW, kScrH, 0.02f, 0.03f, 0.03f, 1);
		MenuRect(kMonX + kMonW * 0.5f - 6, kMonY + kMonH - 9, 12, 3, 0.3f, 0.8f, 0.3f, 1);   // power light
		MenuRect(380, kMonY + kMonH, 40, 8, 0.18f, 0.18f, 0.19f, 1);
		MenuRect(340, kMonY + kMonH + 8, 120, 5, 0.22f, 0.22f, 0.23f, 1);

		// Each player's part of the screen: controller slot and skin.
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			if (!m_menuIn[i])
				continue;
			float rx, ry, rw, rh;
			if (!MenuRegionRect(i, rx, ry, rw, rh))
				continue;
			const float *c = s_playerColor[max(MenuNumber(i), 1) - 1];
			MenuRect(rx, ry, rw, rh, c[0] * 0.22f, c[1] * 0.22f, c[2] * 0.22f, 1);
			bool bTarget = nDropTarget == i;
			for (int k = 0; k < COOP_MAX_PADS; k++)
				if (m_carryAt[k] == i)
					bTarget = true;
			MenuOutline(rx, ry, rw, rh, bTarget ? 2.5f : 1.0f, c[0], c[1], c[2], bTarget ? 1.0f : 0.7f);
			MenuRect(rx, ry, rw, 15, c[0] * 0.85f, c[1] * 0.85f, c[2] * 0.85f, 1);
			char szTitle[56];
			MenuTitle(i, szTitle, sizeof(szTitle));
			MenuText(rx, ry, rw, 15, szTitle, 12, 0.05f, 0.05f, 0.05f, 1, 1);
			float lx, ly, lw, lh;
			if (MenuLeaveRect(i, lx, ly, lw, lh))
			{
				bool bHover = m_nDragPad < 0 && InRect(m_fCursorX, m_fCursorY, lx, ly, lw, lh);
				MenuRect(lx, ly, lw, lh, 0, 0, 0, bHover ? 0.75f : 0.35f);
				MenuText(lx, ly, lw, lh, "LEAVE  X", 9, 1, 1, 1, 1, 1);
			}

			float x, cy, w, h;
			MenuPadPlace(i, rx, ry, rw, x, cy, w, h);
			if (i == 0)
			{
				// Keyboard and mouse always belong to player 1.
				float kx = rx + rw * 0.5f - 2 - w;
				MenuRect(kx, cy, w, h, 0.25f, 0.25f, 0.25f, 1);
				MenuOutline(kx, cy, w, h, 1, 0.6f, 0.6f, 0.6f, 1);
				MenuText(kx, cy, w, h, "KB + MOUSE", 10, 0.9f, 0.9f, 0.9f, 1, 1);
			}
			// (also shown while its controller is being moved away)
			if (m_menuPads[i] < 0 || m_menuPads[i] == m_nDragPad || m_carryAt[m_menuPads[i]] != kNoCarry)
			{
				MenuOutline(x, cy, w, h, 1, c[0], c[1], c[2], 0.5f);
				MenuText(x, cy, w, h, MenuRemote(i) ? "ANOTHER PC" : "drop a PAD here", 9, c[0], c[1], c[2], 0.9f, 1);
			}

			// Skin: picture with < > and the name.
			float sx, sy, sw, sh;
			if (MenuSkinRect(i, sx, sy, sw, sh))
			{
				MenuRect(sx, sy, sw, sh, 0, 0, 0, 0.35f);
				bool bL = m_nDragPad < 0 && InRect(m_fCursorX, m_fCursorY, sx, sy, 28, sh);
				bool bR = m_nDragPad < 0 && InRect(m_fCursorX, m_fCursorY, sx + sw - 28, sy, 28, sh);
				MenuText(sx, sy, 28, sh, "<", bL ? 18.0f : 15.0f, 1, 1, 1, 1, 1);
				MenuText(sx + sw - 28, sy, 28, sh, ">", bR ? 18.0f : 15.0f, 1, 1, 1, 1, 1);
				MenuRect(sx + 28, sy + sh - 13, sw - 56, 13, 0, 0, 0, 0.6f);
				MenuText(sx + 28, sy + sh - 13, sw - 56, 13, CoopSkinName(m_menuSkin[i]), 9, c[0], c[1], c[2], 1, 1);
			}
		}

		// The skin pictures: the characters themselves, turning slowly.
		{
			static float s_fLast = 0;
			float fDt = (s_fLast > 0 && fNow > s_fLast) ? min(fNow - s_fLast, 0.1f) : 0.0f;
			s_fLast = fNow;
			m_fSkinAngle = fmodf(m_fSkinAngle + fDt * 40.0f, 360.0f);
		}
		bool bDrewModel = false;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			if (!m_menuIn[i])
				continue;
			float sx, sy, sw, sh;
			if (MenuSkinRect(i, sx, sy, sw, sh) && sw > 70)
			{
				// Upright picture so the whole character fits.
				float ph = sh - 15, pw = min(sw - 56, ph * 0.8f);
				DrawSkinPreview(i, sx + (sw - pw) * 0.5f, sy + 1, pw, ph);
				bDrewModel = true;
			}
		}
		if (bDrewModel)
		{
			// Back to flat drawing after the 3D pictures.
			pRenderer->Set2DMode(0, 0, 0);
			pRenderer->Set2DMode(1, pRenderer->GetWidth(), pRenderer->GetHeight());
			pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
		}

		// Controller chips: the ones in their place, over them the ones carried by
		// their controller, and the one dragged with the mouse last.
		for (int n = 0; n <= COOP_MAX_PADS * 2; n++)
		{
			int k = (n < COOP_MAX_PADS * 2) ? n % COOP_MAX_PADS : m_nDragPad;
			if (k < 0 || (n < COOP_MAX_PADS * 2 && (k == m_nDragPad || (m_carryAt[k] != kNoCarry) != (n >= COOP_MAX_PADS))))
				continue;
			float x, y, w, h;
			MenuChipRect(k, x, y, w, h);
			bool bCarried = k == m_nDragPad;
			if (k == m_nDragPad)
			{
				x = m_fCursorX - m_fDragDX;
				y = m_fCursorY - m_fDragDY;
			}
			else if (m_carryAt[k] != kNoCarry)
			{
				// Carried by its controller: over the place it would go to, lifted a little.
				bCarried = true;
				float rx, ry, rw, rh;
				if (m_carryAt[k] >= 0 && MenuRegionRect(m_carryAt[k], rx, ry, rw, rh))
					MenuPadPlace(m_carryAt[k], rx, ry, rw, x, y, w, h);
				else
				{
					x = kTrayX0 + k * kTrayStep; y = kTrayChipY; w = kTrayChipW; h = kTrayChipH;
				}
				x += 5.0f + 5.0f * k;
				y += 8.0f + 3.0f * sinf(fNow * 6.0f);
				// On its own dark strip, clear of the outline: the character is behind it.
				char szKeys[64];
				int nType = PadTypeOf(MenuSlotOfPad(k));
				_snprintf(szKeys, sizeof(szKeys), "%s: PUT IT HERE     %s: BACK", CoopButtonName(COOP_PAD_A, nType), CoopButtonName(COOP_PAD_B, nType));
				szKeys[sizeof(szKeys) - 1] = 0;
				float kw = MenuTextWidth(szKeys, 9) + 14.0f, kx = x + (w - kw) * 0.5f, ky = y + h + 5.0f;
				MenuRect(kx, ky, kw, 14, 0, 0, 0, 0.9f);
				MenuText(kx, ky, kw, 14, szKeys, 9, 1, 1, 1, 1, 1);
			}
			bool bConnected = m_input.GetPad(k).connected;
			int nSlot = MenuSlotOfPad(k);
			float r = 0.35f, g = 0.4f, b = 0.45f;
			if (nSlot >= 0)
			{
				const float *pc = s_playerColor[max(MenuNumber(nSlot), 1) - 1];
				r = pc[0]; g = pc[1]; b = pc[2];
			}
			float fDim = bConnected ? 1.0f : 0.45f;
			MenuRect(x, y, w, h, r * 0.55f * fDim, g * 0.55f * fDim, b * 0.55f * fDim, 1);
			bool bFlash = bConnected && fNow - m_fPadFlash[k] < 0.35f;
			if (bCarried)
				bFlash = true;
			MenuOutline(x, y, w, h, bFlash ? 2.5f : 1.0f, bFlash ? 1.0f : r, bFlash ? 1.0f : g, bFlash ? 1.0f : b, 1);
			// The controller itself in the player's colour, and its number.
			int nIcon = MenuTexture("Textures/Coop/pad_icon.dds");
			float iw = nIcon ? (h - 4) * 1.6f : 0.0f, ih = h - 4;
			if (nIcon)
			{
				float ir = nSlot >= 0 ? 0.35f + 0.65f * r : 0.85f, ig = nSlot >= 0 ? 0.35f + 0.65f * g : 0.85f, ib = nSlot >= 0 ? 0.35f + 0.65f * b : 0.85f;
				pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
				pRenderer->Draw2dImage(x + 3, y + 2 + ih * 0.1f, iw, ih * 0.8f, nIcon, 0, 1, 1, 0, 0, ir, ig, ib, bConnected ? 1.0f : 0.4f, 0);
			}
			char szName[32];
			_snprintf(szName, sizeof(szName), "PAD %d", k + 1);
			float tx = x + iw + 3, tw = w - iw - 5;
			MenuText(tx, y, tw, bConnected ? h : h * 0.62f, szName, h > 30 ? 13 : 11, 1, 1, 1, bConnected ? 1.0f : 0.6f, 1);
			if (!bConnected)
				MenuText(tx, y + h * 0.5f, tw, h * 0.45f, "(off)", 9, 1, 1, 1, 0.6f, 1);
		}

		// Every controller moving player 1 means the game gets them as mouse and
		// keyboard: Steam Input is on for Far Cry and hides the controllers from
		// the mod. Said under the monitor, in red when fewer controllers answer
		// than players are chosen.
		{
			int nPadsOn = 0;
			for (int k = 0; k < COOP_MAX_PADS; k++)
				if (m_input.GetPad(k).connected)
					nPadsOn++;
			bool bSteam = CCoopInput::SteamOverlayLoaded();
			int nHere = m_nMenuCount;
			for (int i = 1; i < COOP_MAX_PLAYERS; i++)
				if (m_menuIn[i] && MenuRemote(i))
					nHere--;
			bool bShort = nPadsOn < nHere;
			static int s_nLoggedPads = -1;
			if (s_nLoggedPads != nPadsOn)
			{
				s_nLoggedPads = nPadsOn;
				CoopTrack("players screen: %d controller(s) answer through XInput, %d player(s) chosen, Steam overlay %s",
					nPadsOn, m_nMenuCount, bSteam ? "loaded" : "not loaded");
			}
			if (bShort || bSteam)
			{
				char szHint[200];
				if (bShort)
					_snprintf(szHint, sizeof(szHint), "%d controller%s found. All pads moving player 1? Steam > Far Cry > Properties > Controller > Disable Steam Input",
						nPadsOn, nPadsOn == 1 ? "" : "s");
				else
					_snprintf(szHint, sizeof(szHint), "All pads moving player 1? Steam > Far Cry > Properties > Controller > Disable Steam Input");
				szHint[sizeof(szHint) - 1] = 0;
				MenuText(kMonX, kMonY + kMonH + 1, kMonW, 14, szHint, 10, 1, bShort ? 0.35f : 0.85f, bShort ? 0.3f : 0.6f, bShort ? 1.0f : 0.75f, 1);
			}
		}
	}

	bool bAnyPad = false;
	for (int k = 0; k < COOP_MAX_PADS; k++)
		if (m_input.GetPad(k).connected)
			bAnyPad = true;
	if (bAnyPad && !bControls && !bProfiles)
		MenuText(20, 586, 760, 11, bGame && s_bMenuGuest ? "D-PAD: CHOOSE     A: CHANGE / PRESS     START: SAVE & CLOSE     B: BACK" : bGame ? "D-PAD: CHOOSE     A: CHANGE / PRESS     LB/RB: LEVEL     RT: NEW GAME     START: SAVE & CLOSE     B: BACK" :
			(bSettings ? "D-PAD UP/DOWN: LOOK SPEED     R3: INVERT LOOK     L3: RUMBLE     RB: CONTROLS     LB / B: BACK     START: CO-OP GAME" :
			"A: JOIN / MOVE YOUR PAD    X: LEAVE    LEFT/RIGHT: SKIN    BACK: PLAYERS    RB: SETTINGS    LB: CONTROLS    RT: PROFILES    START: CONTINUE    B: CANCEL"),
			9, 0.85f, 0.85f, 0.85f, 1, 1);

	// Buttons.
	for (int nOrder = 0; nOrder < MENU_BTN_COUNT; nOrder++)
	{
		// The open 1-4 list last, on top.
		int bn = (nOrder + MENU_BTN_P4 + 1) % MENU_BTN_COUNT;
		if (!MenuButtonVisible(bn))
			continue;
		const float *rc = s_btnRect[bn] + 1;
		if (bn >= MENU_BTN_P1 && bn <= MENU_BTN_P4)
			MenuRect(rc[0], rc[1], rc[2], rc[3], 0.05f, 0.05f, 0.05f, 1);
		bool bHover = m_nDragPad < 0 && InRect(m_fCursorX, m_fCursorY, rc[0], rc[1], rc[2], rc[3]);
		if (bGame && bAnyPad && bn == m_nGameSel)
			bHover = true;
		bool bSelected = (bn >= MENU_BTN_P1 && bn <= MENU_BTN_P4 && bn - MENU_BTN_P1 + 1 == m_nMenuCount) ||
			(bn == MENU_BTN_CLAIM && m_bClaimPads) || (bn == MENU_BTN_HORIZONTAL && m_nMenuLayout == 0) || (bn == MENU_BTN_VERTICAL && m_nMenuLayout == 1);
		bool bMain = bn == MENU_BTN_DONE || bn == MENU_BTN_START || bn == MENU_BTN_BACK || bn == MENU_BTN_PROF_BACK || bn == MENU_BTN_CTL_BACK || bn == MENU_BTN_GAME_CLOSE || bn == MENU_BTN_APPLY || (bn == MENU_BTN_LOAD && !m_saves.empty());
		float fBg = bSelected ? 0.42f : (bMain ? 0.3f : 0.18f);
		MenuRect(rc[0], rc[1], rc[2], rc[3], fBg, bSelected ? 0.32f : fBg * 0.9f, bSelected ? 0.08f : fBg * 0.6f, bHover ? 1.0f : 0.88f);
		MenuOutline(rc[0], rc[1], rc[2], rc[3], (bHover || bSelected) ? 2.0f : 1.0f, gold[0], gold[1], gold[2], (bHover || bSelected) ? 1.0f : 0.55f);
		char szLabel[64];
		switch (bn)
		{
		case MENU_BTN_P1:         strcpy(szLabel, "1 PLAYER"); break;
		case MENU_BTN_P2:         strcpy(szLabel, "2 PLAYERS"); break;
		case MENU_BTN_P3:         strcpy(szLabel, "3 PLAYERS"); break;
		case MENU_BTN_P4:         strcpy(szLabel, "4 PLAYERS"); break;
		case MENU_BTN_HORIZONTAL: strcpy(szLabel, "HORIZONTAL"); break;
		case MENU_BTN_VERTICAL:   strcpy(szLabel, "VERTICAL"); break;
		case MENU_BTN_DIFFICULTY:
			_snprintf(szLabel, sizeof(szLabel), "%s", s_difficultyName[CLAMP(m_nMenuDifficulty, 0, 4)]);
			break;
		case MENU_BTN_AUTOBALANCE:
			_snprintf(szLabel, sizeof(szLabel), "AI AUTO-BALANCE: %s", m_nMenuAutoBalance ? "ON" : "OFF");
			break;
		case MENU_BTN_ENEMY:
		{
			// the base is for 2 players, +25% for each extra player (b147: the
			// menu said 200%, the level logged x2.50 with 4 players)
			int nBase = m_nMenuEnemy == 0 ? 100 : (m_nMenuEnemy == 1 ? 150 : 200);
			if (m_nMenuCount > 2)
				_snprintf(szLabel, sizeof(szLabel), "ENEMY HEALTH %d%% (%d%% FOR %d)", nBase, nBase + 25 * (m_nMenuCount - 2), m_nMenuCount);
			else
				_snprintf(szLabel, sizeof(szLabel), "ENEMY HEALTH %d%%", nBase);
		}
			break;
		case MENU_BTN_FRIENDLY:
			_snprintf(szLabel, sizeof(szLabel), "FRIENDLY FIRE: %s", m_nMenuFriendly ? "ON" : "OFF");
			break;
		case MENU_BTN_CHEATS:
			_snprintf(szLabel, sizeof(szLabel), "TEST CHEATS: %s", m_nMenuCheats ? "ON" : "OFF");
			break;
		case MENU_BTN_RESPAWN:
		{
			// (off: everyone goes back to the checkpoint)
			int nSec = coop_respawn_time ? (int)coop_respawn_time->GetFVal() : 60;
			if (nSec % 60 == 0)
				_snprintf(szLabel, sizeof(szLabel), "BLED-OUT RESPAWN (%d MIN): %s", nSec / 60, m_nMenuRespawn ? "ON" : "OFF");
			else
				_snprintf(szLabel, sizeof(szLabel), "BLED-OUT RESPAWN (%d S): %s", nSec, m_nMenuRespawn ? "ON" : "OFF");
		}
			break;
		case MENU_BTN_MARKERS:
			_snprintf(szLabel, sizeof(szLabel), "PLAYER MARKERS: %s", m_nMenuMarkers ? "ON" : "OFF");
			break;
		case MENU_BTN_TEXT:
			_snprintf(szLabel, sizeof(szLabel), "CO-OP TEXT: %s", m_nMenuText ? "LARGE" : "NORMAL");
			break;
		case MENU_BTN_HEALTH:
			_snprintf(szLabel, sizeof(szLabel), "HEALTH PACKS: %s", m_nMenuHealth ? "WHOLE TEAM" : "OWN");
			break;
		case MENU_BTN_AMMO:
			_snprintf(szLabel, sizeof(szLabel), "AMMO PICKUPS: %s", m_nMenuAmmo ? "WHOLE TEAM" : "OWN");
			break;
		case MENU_BTN_LEVEL_PREV: strcpy(szLabel, "<"); break;
		case MENU_BTN_LEVEL:
			_snprintf(szLabel, sizeof(szLabel), "%s  >", m_levels.empty() ? "(none)" : m_levels[m_nMenuLevel].c_str());
			break;
		case MENU_BTN_START:      strcpy(szLabel, "NEW CO-OP GAME"); break;
		case MENU_BTN_SAVE_PREV:  strcpy(szLabel, "<"); break;
		case MENU_BTN_SAVE:
			_snprintf(szLabel, sizeof(szLabel), "%s  >", m_saves.empty() ? "(no co-op saves)" : m_saves[m_nMenuSave].szLabel.c_str());
			break;
		case MENU_BTN_LOAD:       strcpy(szLabel, "LOAD CO-OP SAVE"); break;
		case MENU_BTN_DONE:       strcpy(szLabel, "CONTINUE"); break;
		case MENU_BTN_PLAYERS:
			_snprintf(szLabel, sizeof(szLabel), "PLAYERS: %d   %s", m_nMenuCount, m_bCountListOpen ? "^" : "v");
			break;
		case MENU_BTN_GAME_BACK:  strcpy(szLabel, "BACK"); break;
		case MENU_BTN_GAME_CLOSE: strcpy(szLabel, IsGameRunning() ? "APPLY & CLOSE" : "SAVE & CLOSE"); break;
		case MENU_BTN_APPLY:      strcpy(szLabel, "APPLY & CLOSE"); break;
		case MENU_BTN_CANCEL:     strcpy(szLabel, "CANCEL"); break;
		case MENU_BTN_CLAIM:
		{
			int nNext = -1;
			for (int i = 0; i < COOP_MAX_PLAYERS && nNext < 0 && m_bClaimPads; i++)
				if (m_menuIn[i] && m_menuPads[i] < 0 && !MenuRemote(i))
					nNext = i;
			if (nNext >= 0)
				_snprintf(szLabel, sizeof(szLabel), MenuNumber(nNext) ? "PRESS A: PLAYER %d" : "PRESS A: NEW PLAYER", MenuNumber(nNext));
			else
				strcpy(szLabel, "JOIN BY PRESSING A");
			break;
		}
		case MENU_BTN_SETTINGS:   strcpy(szLabel, "PLAYERS SETTINGS"); break;
		case MENU_BTN_CONTROLS:   strcpy(szLabel, "CONTROLS"); break;
		case MENU_BTN_PLAYERS_CONTROLS: strcpy(szLabel, "PLAYERS CONTROLS"); break;
		case MENU_BTN_CTL_BACK:   strcpy(szLabel, "BACK"); break;
		case MENU_BTN_CTL_RESET:
			_snprintf(szLabel, sizeof(szLabel), "RESET PLAYER %d", max(MenuNumber(CLAMP(m_ctlSlot, 0, COOP_MAX_PLAYERS - 1)), 1));
			break;
		case MENU_BTN_CTL_TYPE:
			_snprintf(szLabel, sizeof(szLabel), "PAD: %s", CoopPadTypeName(m_menuPadType[CLAMP(m_ctlSlot, 0, COOP_MAX_PLAYERS - 1)]));
			break;
		case MENU_BTN_PROF_BACK:
		case MENU_BTN_BACK:       strcpy(szLabel, "BACK"); break;
		case MENU_BTN_PROFILES:   strcpy(szLabel, "NAMES / PROFILES"); break;
		default:                  strcpy(szLabel, "DEFAULTS"); break;
		}
		szLabel[sizeof(szLabel) - 1] = 0;
		bool bDim = (bn == MENU_BTN_LOAD || bn == MENU_BTN_SAVE || bn == MENU_BTN_SAVE_PREV) && m_saves.empty();
		bool bSmall = bn == MENU_BTN_SETTINGS || bn == MENU_BTN_PROFILES || bn == MENU_BTN_PLAYERS_CONTROLS || bn == MENU_BTN_CTL_TYPE || bn == MENU_BTN_CLAIM || bn == MENU_BTN_PLAYERS || bn == MENU_BTN_HORIZONTAL || bn == MENU_BTN_VERTICAL ||
			(bn >= MENU_BTN_P1 && bn <= MENU_BTN_P4);
		if (bn == MENU_BTN_DIFFICULTY)
			MenuText(rc[0] + 10, rc[1], 90, rc[3], "DIFFICULTY", 11, 0.85f, 0.85f, 0.85f, 1, 0);
		MenuText(bn == MENU_BTN_DIFFICULTY ? rc[0] + 90 : rc[0], rc[1], bn == MENU_BTN_DIFFICULTY ? rc[2] - 90 : rc[2], rc[3],
			szLabel, bSmall ? 10.0f : 12.0f, 1, 1, 1, bDim ? 0.55f : 1.0f, 1);
	}

	// Mouse cursor: a small arrow made of bars.
	float cx = m_fCursorX, cy2 = m_fCursorY;
	for (int i = 0; i < 12; i++)
		MenuRect(cx, cy2 + i, (float)(i * 0.7f + 1.5f), 1.2f, 1, 1, 1, 1);
	MenuRect(cx, cy2, 1.5f, 14, 0, 0, 0, 1);

	pRenderer->Set2DMode(0, 0, 0);
	pRenderer->SetState(GS_DEPTHWRITE);
}

// Where the time of a model load goes (443: 2.2 s for the picture of SCOUT, 40 ms for REAR GUARD;
// the cause is not known): time, processor time of this thread and what was read from the disk.
struct SModelLoad
{
	LARGE_INTEGER nT0;
	FILETIME      tK0, tU0;
	IO_COUNTERS   io0;
	int           nRuns, nKept;
	static double Ms(const FILETIME &a, const FILETIME &b)
	{
		ULARGE_INTEGER x, y;
		x.LowPart = a.dwLowDateTime; x.HighPart = a.dwHighDateTime;
		y.LowPart = b.dwLowDateTime; y.HighPart = b.dwHighDateTime;
		return (double)(__int64)(y.QuadPart - x.QuadPart) / 10000.0;
	}
	void Start()
	{
		FILETIME t1, t2;
		memset(this, 0, sizeof(*this));
		nRuns = g_nCoopShaderRuns;
		nKept = g_nCoopShaderKept;
		GetProcessIoCounters(GetCurrentProcess(), &io0);
		GetThreadTimes(GetCurrentThread(), &t1, &t2, &tK0, &tU0);
		CoopWatchdogClose(true);
		QueryPerformanceCounter(&nT0);
	}
	void End(const char *szModel, bool bOk)
	{
		LARGE_INTEGER nT1, nTF;
		FILETIME t1, t2, tK1 = tK0, tU1 = tU0;
		IO_COUNTERS io1 = io0;
		QueryPerformanceCounter(&nT1);
		CoopWatchdogClose(false);
		GetThreadTimes(GetCurrentThread(), &t1, &t2, &tK1, &tU1);
		GetProcessIoCounters(GetCurrentProcess(), &io1);
		if (!QueryPerformanceFrequency(&nTF) || !nTF.QuadPart)
			return;
		CoopTrack("model load %s: %s%d ms, processor %.0f ms in the game + %.0f ms in Windows, %d reads, %d KB; shader compiler ran %d times, %d results kept from before", szModel, bOk ? "" : "FAILED, ",
			(int)((nT1.QuadPart - nT0.QuadPart) * 1000 / nTF.QuadPart), Ms(tU0, tU1), Ms(tK0, tK1),
			(int)(io1.ReadOperationCount - io0.ReadOperationCount), (int)((io1.ReadTransferCount - io0.ReadTransferCount) / 1024),
			g_nCoopShaderRuns - nRuns, g_nCoopShaderKept - nKept);
	}
};

// Tester (coop_model_times 1, next opening of the co-op screen): every skin, and the same man as the
// campaign has him (X.cgf beside X_mp.cgf), each loaded once and thrown away again.
static void ModelTimes(ICryCharManager *pAnim)
{
	for (int n = 0; n < CoopSkinCount(); n++)
	{
		string sz[2];
		sz[0] = CoopSkinModel(n);
		int nLen = (int)sz[0].size();
		if (nLen > 7 && stricmp(sz[0].c_str() + nLen - 7, "_mp.cgf") == 0)
			sz[1] = sz[0].substr(0, nLen - 7) + (strstr(sz[0].c_str(), "mertz") ? "_ingame.cgf" : ".cgf");
		for (int k = 0; k < 2; k++)
		{
			if (sz[k].empty())
				continue;
			SModelLoad t;
			t.Start();
			ICryCharInstance *p = pAnim->MakeCharacter(sz[k].c_str());
			t.End(sz[k].c_str(), p != 0);
			if (p)
				pAnim->RemoveCharacter(p);
		}
	}
}

// One hidden copy of each skin somebody wears: the model stays loaded over level changes.
void CCoopManager::KeepSkin(const char *szModel)
{
	int n = FindSkin(szModel);
	ICryCharManager *pAnim = m_pGame->GetSystem()->GetIAnimationSystem();
	static bool s_bTried[16];
	if (n < 0 || n >= 16 || m_pSkinKeep[n] || s_bTried[n] || !pAnim)
		return;
	s_bTried[n] = true;
	DWORD nStart = GetTickCount();
	m_pSkinKeep[n] = pAnim->MakeCharacter(CoopSkinModel(n));
	if (m_pSkinKeep[n])
		CoopTrack("skin %s stays loaded (%d ms)", CoopSkinName(n), (int)(GetTickCount() - nStart));
}

void CCoopManager::LoadSkinModel(int nSkin)
{
	ICryCharManager *pAnim = m_pGame->GetSystem()->GetIAnimationSystem();
	if (nSkin < 0 || nSkin >= CoopSkinCount() || nSkin >= 16 || !pAnim || m_pSkinModel[nSkin] || m_bSkinModelTried[nSkin])
		return;
	m_bSkinModelTried[nSkin] = true;
	SModelLoad load;
	load.Start();
	m_pSkinModel[nSkin] = pAnim->MakeCharacter(CoopSkinModel(nSkin));
	load.End(CoopSkinModel(nSkin), m_pSkinModel[nSkin] != 0);
	if (!m_pSkinModel[nSkin])
	{
		CryLogAlways("[Coop] skin preview: could not load %s", CoopSkinModel(nSkin));
		return;
	}
	CryCharAnimationParams ccap;
	ccap.fBlendInTime = ccap.fBlendOutTime = 0.f;
	ccap.nLayerID = 0;
	if (!m_pSkinModel[nSkin]->StartAnimation("swalkfwd", ccap))
		CoopTrack("skin picture %s: does not know the walk", CoopSkinName(nSkin));
	m_pSkinModel[nSkin]->Update();
}

// Right after the start of the game, where nobody notices: the characters of the co-op
// screen. Some bring shaders that have to be made the very first time (SCOUT: 2.4 s, once
// per PC, see CoopGamma.cpp), and 0.2 to 0.3 s at every start after that (458).
void CCoopManager::EarlySkins()
{
	static bool s_bDone = false;
	if (s_bDone || m_nFrame < 2)
		return;
	s_bDone = true;
	ICVar *pEarly = m_pGame->GetSystem()->GetIConsole()->GetCVar("coop_early_skins");
	if (!pEarly || !pEarly->GetIVal())
		return;
	DWORD nStart = GetTickCount();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		LoadSkinModel(FindSkin(coop_model[i] ? coop_model[i]->GetString() : ""));
	CoopTrack("skins of the co-op screen loaded at the start of the game: %d ms", (int)(GetTickCount() - nStart));
}

// A skin's character, drawn into the given part of the screen (800x600 units)
// the way the game's own menu shows the multiplayer model.
void CCoopManager::DrawSkinPreview(int nSlot, float x, float y, float w, float h)
{
	int nSkin = m_menuSkin[nSlot];
	if (nSkin < 0 || nSkin >= CoopSkinCount() || nSkin >= 16 || w < 8 || h < 8)
		return;
	ISystem *pSystem = m_pGame->GetSystem();
	IRenderer *pRenderer = pSystem->GetIRenderer();
	ICryCharManager *pAnim = pSystem->GetIAnimationSystem();
	if (!pRenderer || !pAnim)
		return;
	// One character at a time, and the screen is on the display before the first: all of them in
	// the very first picture was a standstill of 2.4 s after the press of the button (434).
	LARGE_INTEGER nT0, nT1, nT2, nTF;
	bool bLoaded = false;
	if (!m_pSkinModel[nSkin] && !m_bSkinModelTried[nSkin])
	{
		static int s_nSkinFrame = 0;            // the last frame that waited for one or loaded one
		static int s_nSkinWait = 0;
		if (m_nFrame - s_nSkinFrame > 1 || m_nFrame < s_nSkinFrame)
			s_nSkinWait = 0;                      // (just opened)
		if (m_nFrame != s_nSkinFrame)
			s_nSkinWait++;
		s_nSkinFrame = m_nFrame;
		if (s_nSkinWait < 4)
		{
			// (flat drawing again: a character may have been drawn just before)
			pRenderer->Set2DMode(0, 0, 0);
			pRenderer->Set2DMode(1, pRenderer->GetWidth(), pRenderer->GetHeight());
			MenuText(x, y, w, h, "loading...", 9, 0.7f, 0.7f, 0.7f, 1, 1);
			return;
		}
		s_nSkinWait = 0;
		bLoaded = true;
		ICVar *pTimes = pSystem->GetIConsole()->GetCVar("coop_model_times");
		if (pTimes && pTimes->GetIVal())
		{
			pTimes->Set(0);
			ModelTimes(pAnim);
		}
		QueryPerformanceCounter(&nT0);
		LoadSkinModel(nSkin);
		QueryPerformanceCounter(&nT1);
	}
	ICryCharInstance *pModel = m_pSkinModel[nSkin];
	if (!pModel)
		return;

	bool bOverride = s_bViewportOverride;
	s_bViewportOverride = false;

	pRenderer->ClearDepthBuffer();
	pRenderer->SetState(GS_NODEPTHTEST);
	int iX = (int)(pRenderer->ScaleCoordX(x) + 0.5f);
	int iY = (int)(pRenderer->ScaleCoordY(y) + 0.5f);
	int iW = (int)(pRenderer->ScaleCoordX(w) + 0.5f);
	int iH = (int)(pRenderer->ScaleCoordY(h) + 0.5f);
	int iVX, iVY, iVW, iVH;
	pRenderer->GetViewport(&iVX, &iVY, &iVW, &iVH);
	pRenderer->SetViewport(iX, iY, iW, iH);

	CCamera cam;
	cam.Init(iW, iH, 35.0f * gf_PI / 180.0f);
	cam.SetPos(Vec3d(0.0f, 3.5f, 0.0f));
	cam.SetAngle(Vec3d(0.0f, 0.0f, 0.0f));
	cam.Update();
	pRenderer->SetCamera(cam);

	SRendParams rp;
	rp.vPos = Vec3d(0.0f, 0.0f, -0.9f);
	rp.vAngles = Vec3d(0.0f, 0.0f, m_fSkinAngle + nSlot * 25.0f);
	rp.nDLightMask = 0;
	rp.vAmbientColor = Vec3d(0.3f, 0.3f, 0.3f);

	CDLight light;
	memset(&light, 0, sizeof(CDLight));
	light.m_Color = CFColor(1.0f, 1.0f, 1.0f) * 0.8f;
	light.m_SpecColor = CFColor(0.0f, 0.0f, 0.0f);
	light.m_Flags = DLF_POINT;
	light.m_fRadius = 500.0f;
	light.m_fStartRadius = 0.0f;
	light.m_fEndRadius = 500.0f;
	light.m_Origin = Vec3d(10.0f, 50.0f, 0.0f);
	rp.nDLightMask |= 1 << light.m_Id;

	pRenderer->EF_StartEf();
	pRenderer->EF_ClearLightsList();
	pRenderer->EF_ADDDlight(&light);
	pRenderer->EF_UpdateDLight(&light);
	pModel->Update();
	pModel->Draw(rp, Vec3(zero));
	pRenderer->EF_EndEf3D(SHDF_SORT);

	pRenderer->SetViewport(iVX, iVY, iVW, iVH);
	s_bViewportOverride = bOverride;
	if (bLoaded)
	{
		QueryPerformanceCounter(&nT2);
		if (QueryPerformanceFrequency(&nTF) && nTF.QuadPart)
			CoopTrack("skin picture %s: %d ms to load, %d ms to draw the first time, %d animations", CoopSkinName(nSkin),
				(int)((nT1.QuadPart - nT0.QuadPart) * 1000 / nTF.QuadPart), (int)((nT2.QuadPart - nT1.QuadPart) * 1000 / nTF.QuadPart),
				pModel->GetModel() && pModel->GetModel()->GetAnimationSet() ? pModel->GetModel()->GetAnimationSet()->Count() : -1);
	}
}

void CCoopManager::ReleaseSkinModels()
{
	ICryCharManager *pAnim = m_pGame->GetSystem()->GetIAnimationSystem();
	for (int n = 0; n < 16; n++)
	{
		if (m_pSkinModel[n] && pAnim)
			pAnim->RemoveCharacter(m_pSkinModel[n]);
		if (m_pSkinKeep[n] && pAnim)
			pAnim->RemoveCharacter(m_pSkinKeep[n]);
		m_pSkinModel[n] = m_pSkinKeep[n] = 0;
		m_bSkinModelTried[n] = false;
	}
}

//////////////////////////////////////////////////////////////////////
// Controls page: each player's pad buttons.
//////////////////////////////////////////////////////////////////////
#include "CoopPadLayout.inl"   // generated by tools/coop_pad_art.py: where the buttons are on each picture

// The picture on the screen (800x600 units): 700 layout units wide.
static const float kPadX = 336, kPadY = 106, kPadW = 360;
static const float kPadScale = kPadW / 700.0f;

struct SPadPic { const SPadBtn *btn; int n; const float *dpad; const float *h; const char *tex; };
static const SPadPic *PadPic(int nType)
{
	static const SPadPic s_pics[COOP_PADTYPE_COUNT] =
	{
		{ s_padXbox,   sizeof(s_padXbox) / sizeof(s_padXbox[0]),     s_padXboxDpad,   &s_padXboxH,   "Textures/Coop/pad_xbox.dds" },
		{ s_padPS,     sizeof(s_padPS) / sizeof(s_padPS[0]),         s_padPSDpad,     &s_padPSH,     "Textures/Coop/pad_ps.dds" },
		{ s_padSwitch, sizeof(s_padSwitch) / sizeof(s_padSwitch[0]), s_padSwitchDpad, &s_padSwitchH, "Textures/Coop/pad_switch.dds" },
	};
	return &s_pics[(nType >= 0 && nType < COOP_PADTYPE_COUNT) ? nType : 0];
}

static const SPadBtn *PadBtn(int nType, unsigned int nBit)
{
	const SPadPic *p = PadPic(nType);
	for (int i = 0; i < p->n; i++)
		if (p->btn[i].bit == nBit)
			return &p->btn[i];
	return 0;
}

static const char *s_actionShort[COOP_ACT_COUNT] =
{
	"FIRE", "AIM", "GRENADE", "JUMP", "CROUCH", "RELOAD", "USE", "WEAPON", "LIGHT", "NEXT GREN.", "BINOCS", "GOGGLES", "SPRINT", "FIRE MODE"
};

static void ControlsRowRect(int nRow, float &x, float &y, float &w, float &h)
{
	x = 40; y = 112 + nRow * 25; w = 212; h = 23;
}

static void ControlsTabRect(int nSlot, float &x, float &y, float &w, float &h)
{
	x = 40 + nSlot * 112; y = 66; w = 104; h = 24;
}

// A button's place on the picture, in screen units (the click and highlight area).
static bool PadButtonRect(int nType, unsigned int nBit, float &x, float &y, float &w, float &h)
{
	const SPadBtn *p = PadBtn(nType, nBit);
	if (!p)
		return false;
	x = kPadX + (p->cx - p->w * 0.5f) * kPadScale;
	y = kPadY + (p->cy - p->h * 0.5f) * kPadScale;
	w = p->w * kPadScale;
	h = p->h * kPadScale;
	return true;
}

// A line from (x0,y0) to (x1,y1) made of small squares (the menu only draws boxes).
static void MenuLineFn(CCoopManager *pMgr, void (CCoopManager::*pfnRect)(float, float, float, float, float, float, float, float), float x0, float y0, float x1, float y1, const float *c, float a)
{
	float dx = x1 - x0, dy = y1 - y0;
	int n = (int)(sqrtf(dx * dx + dy * dy) * 1.2f) + 1;
	for (int i = 0; i <= n; i++)
		(pMgr->*pfnRect)(x0 + dx * i / n - 0.6f, y0 + dy * i / n - 0.6f, 1.3f, 1.3f, c[0], c[1], c[2], a);
}

bool CCoopManager::OnControlsPage() const { return m_bMenuOpen && m_nMenuPage == PAGE_CONTROLS; }


void CCoopManager::MenuApplyBinds()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		char szBinds[160];
		CoopFormatBinds(m_menuBinds[i], szBinds, sizeof(szBinds));
		if (coop_binds[i] && strcmp(coop_binds[i]->GetString(), szBinds) != 0)
		{
			coop_binds[i]->Set(szBinds);
			CoopTrack("controls: player %d buttons applied (%s)", i + 1, szBinds);
		}
		int nType = m_menuPadTypeAuto[i] ? -1 : m_menuPadType[i];
		if (coop_padtype[i] && coop_padtype[i]->GetIVal() != nType)
			coop_padtype[i]->Set(nType);
	}
}

void CCoopManager::MenuBindButton(int nSlot, int nAction, unsigned int nButton)
{
	if (nSlot < 0 || nSlot >= COOP_MAX_PLAYERS || nAction < 0 || nAction >= COOP_ACT_COUNT)
		return;
	if ((nButton & CoopMappableButtons()) == 0)
		return;
	unsigned int *pB = m_menuBinds[nSlot];
	for (int a = 0; a < COOP_ACT_COUNT; a++)
		if (a != nAction && pB[a] == nButton)
		{
			pB[a] = pB[nAction];   // the action that had it gets the old button
			CoopTrack("controls: player %d %s = %s (swapped)", nSlot + 1, CoopActionName(a), CoopButtonName(pB[a], m_menuPadType[nSlot]));
		}
	pB[nAction] = nButton;
	CoopTrack("controls: player %d %s = %s", nSlot + 1, CoopActionName(nAction), CoopButtonName(nButton, m_menuPadType[nSlot]));
}

// Controllers on the controls page: each pad changes its own player's buttons.
void CCoopManager::MenuControlsUpdate()
{
	const unsigned int nOk = CoopMappableButtons();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		int k = m_menuIn[i] ? m_menuPads[i] : -1;
		// (A pad that goes quiet keeps its wait for a button: a simulated press
		// disconnects the pad again 0.2 s after it ends, which cancelled it.)
		if (k < 0 || k >= COOP_MAX_PADS)
		{
			m_ctlListen[i] = false;
			continue;
		}
		if (!m_input.GetPad(k).connected)
			continue;
		const SCoopPadState &pad = m_input.GetPad(k);
		if (m_ctlListen[i])
		{
			// The next button pressed is the new one (START and BACK cancel).
			if (pad.Pressed(COOP_PAD_START) || pad.Pressed(COOP_PAD_BACK))
				m_ctlListen[i] = false;
			else if (pad.pressed & nOk)
			{
				unsigned int n = pad.pressed & nOk;
				unsigned int b = n & (~n + 1);
				MenuBindButton(i, m_ctlRow[i], b);
				m_ctlListen[i] = false;
			}
			m_ctlSlot = i;
			continue;
		}
		if (pad.Pressed(COOP_PAD_UP))
			m_ctlRow[i] = (m_ctlRow[i] + COOP_ACT_COUNT - 1) % COOP_ACT_COUNT, m_ctlSlot = i;
		if (pad.Pressed(COOP_PAD_DOWN))
			m_ctlRow[i] = (m_ctlRow[i] + 1) % COOP_ACT_COUNT, m_ctlSlot = i;
		if (pad.Pressed(COOP_PAD_A))
		{
			m_ctlListen[i] = true;
			m_ctlSlot = i;
			CoopTrack("controls: player %d waits for a button for %s", i + 1, CoopActionName(m_ctlRow[i]));
		}
		if (pad.Pressed(COOP_PAD_X))
			MenuBindButton(i, m_ctlRow[i], CoopDefaultBind(m_ctlRow[i])), m_ctlSlot = i;
		if (pad.Pressed(COOP_PAD_Y))
			CoopDefaultBinds(m_menuBinds[i]), m_ctlSlot = i;
		if (pad.Pressed(COOP_PAD_LB))
			m_menuPadType[i] = (m_menuPadType[i] + COOP_PADTYPE_COUNT - 1) % COOP_PADTYPE_COUNT, m_menuPadTypeAuto[i] = false, m_ctlSlot = i;
		if (pad.Pressed(COOP_PAD_RB))
			m_menuPadType[i] = (m_menuPadType[i] + 1) % COOP_PADTYPE_COUNT, m_menuPadTypeAuto[i] = false, m_ctlSlot = i;
		if (pad.Pressed(COOP_PAD_B) || pad.Pressed(COOP_PAD_START))
		{
			// B or START: done, back to the page it was opened from (the buttons are already applied)
			s_nCtlLeaveFrame = m_nFrame;
			MenuApplyBinds();
			MenuPressButton(MENU_BTN_CTL_BACK);
			return;
		}
	}
	MenuApplyBinds();
}

// Mouse on the controls page: player tabs, action rows, the picture's buttons.
bool CCoopManager::MenuControlsClick()
{
	if (m_nMenuPage != PAGE_CONTROLS)
		return false;
	float mx = m_fCursorX, my = m_fCursorY;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (!m_menuIn[i])
			continue;
		float x, y, w, h;
		ControlsTabRect(i, x, y, w, h);
		if (InRect(mx, my, x, y, w, h))
		{
			m_ctlSlot = i;
			return true;
		}
	}
	int s = CLAMP(m_ctlSlot, 0, COOP_MAX_PLAYERS - 1);
	bool bPad = m_menuPads[s] >= 0 && m_menuPads[s] < COOP_MAX_PADS;
	for (int r = 0; r < COOP_ACT_COUNT; r++)
	{
		float x, y, w, h;
		ControlsRowRect(r, x, y, w, h);
		if (InRect(mx, my, x, y, w, h))
		{
			m_ctlRow[s] = r;
			m_ctlListen[s] = bPad;   // then press the new button on the pad
			return true;
		}
	}
	for (int a = 0; a < COOP_ACT_COUNT; a++)
	{
		unsigned int nBit = CoopDefaultBind(a);   // each button once
		float x, y, w, h;
		if (!PadButtonRect(m_menuPadType[s], nBit, x, y, w, h) || !InRect(mx, my, x, y, w, h))
			continue;
		if (m_ctlListen[s] || !bPad)
		{
			MenuBindButton(s, m_ctlRow[s], nBit);   // no pad: the picture sets the chosen action
			m_ctlListen[s] = false;
		}
		else
		{
			for (int r = 0; r < COOP_ACT_COUNT; r++)
				if (m_menuBinds[s][r] == nBit)
					m_ctlRow[s] = r;
			m_ctlListen[s] = true;
		}
		return true;
	}
	m_ctlListen[s] = false;   // a click elsewhere stops waiting for a button
	return false;
}

void CCoopManager::DrawControlsPage()
{
	const float gold[3] = { 1.0f, 0.85f, 0.45f };
	int nSlot = MenuHas(m_ctlSlot) ? m_ctlSlot : 0;
	int nType = m_menuPadType[nSlot];
	const float *c = s_playerColor[max(MenuNumber(nSlot), 1) - 1];
	const unsigned int *pB = m_menuBinds[nSlot];
	int nSel = m_ctlRow[nSlot];
	bool bListen = m_ctlListen[nSlot];
	bool bPad = m_menuPads[nSlot] >= 0;
	bool bBlink = (((int)(RealTime(m_pGame) * 3.0f)) & 1) == 0;

	// Player tabs.
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (!m_menuIn[i])
			continue;
		float x, y, w, h;
		ControlsTabRect(i, x, y, w, h);
		const float *pc = s_playerColor[max(MenuNumber(i), 1) - 1];
		bool bOn = i == nSlot;
		MenuRect(x, y, w, h, pc[0] * (bOn ? 0.85f : 0.25f), pc[1] * (bOn ? 0.85f : 0.25f), pc[2] * (bOn ? 0.85f : 0.25f), 1);
		MenuOutline(x, y, w, h, bOn ? 2.0f : 1.0f, pc[0], pc[1], pc[2], bOn ? 1.0f : 0.6f);
		char szTab[56];
		string szName = MenuRemote(i) ? NameOf(i) : ProfileOf(i);
		if (szName.empty())
			MenuTitle(i, szTab, sizeof(szTab));
		else
			strcpy(szTab, szName.c_str());
		MenuText(x, y, w, h, szTab, strlen(szTab) > 11 ? 9.0f : 12.0f, bOn ? 0.05f : 1.0f, bOn ? 0.05f : 1.0f, bOn ? 0.05f : 1.0f, 1, 1);
	}

	// Action rows: what the button does, and which button.
	for (int r = 0; r < COOP_ACT_COUNT; r++)
	{
		float x, y, w, h;
		ControlsRowRect(r, x, y, w, h);
		bool bRowSel = r == nSel;
		bool bHover = InRect(m_fCursorX, m_fCursorY, x, y, w, h);
		MenuRect(x, y, w, h, bRowSel ? 0.35f : 0.0f, bRowSel ? 0.28f : 0.0f, bRowSel ? 0.08f : 0.0f, bRowSel ? 0.9f : (bHover ? 0.5f : 0.35f));
		MenuOutline(x, y, w, h, bRowSel ? 2.0f : 1.0f, gold[0], gold[1], gold[2], bRowSel ? 1.0f : 0.3f);
		MenuText(x + 8, y, w - 100, h, CoopActionName(r), 11, 0.92f, 0.92f, 0.92f, 1, 0);
		if (bRowSel && bListen)
			MenuText(x, y, w - 8, h, "PRESS A BUTTON", 10, 1, bBlink ? 0.85f : 0.4f, 0.3f, 1, 2);
		else
			MenuText(x, y, w - 8, h, CoopButtonName(pB[r], nType), 11, gold[0], gold[1], gold[2], 1, 2);
	}

	// The controller picture, with a line from each button to its action.
	const SPadPic *pic = PadPic(nType);
	const float fPicH = *pic->h * kPadScale;
	{
		int nTex = MenuTexture(pic->tex);
		IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
		if (nTex)
		{
			pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
			pRenderer->Draw2dImage(kPadX, kPadY, kPadW, fPicH, nTex, 0, 1, 1, 0, 0, 1, 1, 1, 1, 0);
		}
		else
		{
			MenuRect(kPadX, kPadY, kPadW, fPicH, 0.12f, 0.13f, 0.12f, 1);
			MenuOutline(kPadX, kPadY, kPadW, fPicH, 1, 0.5f, 0.5f, 0.5f, 0.8f);
			MenuText(kPadX, kPadY + fPicH - 16, kPadW, 14, "(controller picture missing: copy the zip's Textures folder into the game folder)", 8, 0.8f, 0.6f, 0.4f, 1, 1);
		}
	}
	const float kLeftEdge = kPadX - 4, kRightEdge = kPadX + kPadW + 4;
	// Callouts.
	for (int i = 0; i < pic->n; i++)
	{
		const SPadBtn &pb = pic->btn[i];
		if (!pb.line)
			continue;
		int nAct = -1;
		for (int a = 0; a < COOP_ACT_COUNT; a++)
			if (pB[a] == pb.bit)
				nAct = a;
		bool bOn = nAct == nSel;
		float lc[3] = { bOn ? gold[0] : 0.72f, bOn ? gold[1] : 0.75f, bOn ? gold[2] : 0.72f };
		float al = bOn ? 1.0f : 0.55f;
		float fEdge = pb.side ? kRightEdge : kLeftEdge;
		float ly = kPadY + pb.ly * kPadScale;
		float ex = kPadX + pb.ex * kPadScale;
		float ax = kPadX + pb.ax * kPadScale, ay = kPadY + pb.ay * kPadScale;
		MenuLineFn(this, &CCoopManager::MenuRect, fEdge, ly, ex, ly, lc, al);
		if (fabsf(ex - ax) > 1 || fabsf(ly - ay) > 1)
			MenuLineFn(this, &CCoopManager::MenuRect, ex, ly, ax, ay, lc, al);
		MenuRect(ax - 1.5f, ay - 1.5f, 3, 3, lc[0], lc[1], lc[2], al);
		const char *szName = nAct >= 0 ? s_actionShort[nAct] : "";
		if (pb.side)
			MenuText(kRightEdge + 3, ly - 8, 100, 14, szName, 10, lc[0], lc[1], lc[2], 1, 0);
		else
			MenuText(kLeftEdge - 3 - 72, ly - 8, 72, 14, szName, 10, lc[0], lc[1], lc[2], 1, 2);
	}
	// D-pad: one line to the pad, the four actions listed beside it.
	{
		static const unsigned int s_dp[4] = { COOP_PAD_UP, COOP_PAD_LEFT, COOP_PAD_RIGHT, COOP_PAD_DOWN };
		static const char *s_gl[4] = { "^ ", "< ", "> ", "v " };
		int nDpSide = (int)pic->dpad[0];
		float ly = kPadY + pic->dpad[1] * kPadScale;
		float ax = kPadX + pic->dpad[2] * kPadScale;
		float fEdge = nDpSide ? kRightEdge : kLeftEdge;
		bool bAny = false;
		for (int k = 0; k < 4; k++)
			for (int a = 0; a < COOP_ACT_COUNT; a++)
				if (pB[a] == s_dp[k] && a == nSel)
					bAny = true;
		float lc[3] = { bAny ? gold[0] : 0.72f, bAny ? gold[1] : 0.75f, bAny ? gold[2] : 0.72f };
		MenuLineFn(this, &CCoopManager::MenuRect, fEdge, ly, ax, ly, lc, bAny ? 1.0f : 0.55f);
		MenuRect(ax - 1.5f, ly - 1.5f, 3, 3, lc[0], lc[1], lc[2], 1);
		for (int k = 0; k < 4; k++)
		{
			int nAct = -1;
			for (int a = 0; a < COOP_ACT_COUNT; a++)
				if (pB[a] == s_dp[k])
					nAct = a;
			bool bOn = nAct == nSel;
			char szL[32];
			_snprintf(szL, sizeof(szL), "%s%s", s_gl[k], nAct >= 0 ? s_actionShort[nAct] : "");
			szL[sizeof(szL) - 1] = 0;
			float ty = ly - 10 + k * 15;
			if (nDpSide)
				MenuText(kRightEdge + 3, ty - 7, 100, 14, szL, 10, bOn ? gold[0] : 0.85f, bOn ? gold[1] : 0.88f, bOn ? gold[2] : 0.85f, 1, 0);
			else
				MenuText(kLeftEdge - 3 - 72, ty - 7, 72, 14, szL, 10, bOn ? gold[0] : 0.85f, bOn ? gold[1] : 0.88f, bOn ? gold[2] : 0.85f, 1, 2);
		}
	}

	// Highlight: the picked action's button, and the one under the mouse.
	{
		int nGlow = MenuTexture("Textures/Coop/pad_glow.dds");
		IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
		for (int a = 0; a < COOP_ACT_COUNT; a++)
		{
			unsigned int nBit = CoopDefaultBind(a);
			const SPadBtn *pb = PadBtn(nType, nBit);
			float x, y, w, h;
			if (!pb || !PadButtonRect(nType, nBit, x, y, w, h))
				continue;
			bool bOn = pB[nSel] == nBit;
			bool bHover = InRect(m_fCursorX, m_fCursorY, x, y, w, h);
			if (!bOn && !bHover)
				continue;
			float fA = bOn ? (bListen ? (bBlink ? 1.0f : 0.45f) : 1.0f) : 0.5f;
			float r = bOn ? gold[0] : 1.0f, g = bOn ? gold[1] : 1.0f, b = bOn ? gold[2] : 1.0f;
			if (pb->circ && nGlow)
			{
				float fS = w * 1.45f;
				pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
				pRenderer->Draw2dImage(x + w * 0.5f - fS * 0.5f, y + h * 0.5f - fS * 0.5f, fS, fS, nGlow, 0, 1, 1, 0, 0, r, g, b, fA, 0);
			}
			else
			{
				MenuRect(x, y, w, h, r, g, b, 0.18f * fA);
				MenuOutline(x, y, w, h, 1.6f, r, g, b, fA);
			}
		}
	}

	// Which controller, and the keys that work here.
	char szInfo[96];
	if (bPad)
		_snprintf(szInfo, sizeof(szInfo), "PLAYER %d: CONTROLLER %d%s", nSlot + 1, m_menuPads[nSlot] + 1, m_input.GetPad(m_menuPads[nSlot]).connected ? "" : " (NOT FOUND)");
	else
		_snprintf(szInfo, sizeof(szInfo), "PLAYER %d HAS NO CONTROLLER: CLICK A BUTTON ON THE PICTURE", nSlot + 1);
	szInfo[sizeof(szInfo) - 1] = 0;
	MenuText(40, 96, 500, 14, szInfo, 10, c[0], c[1], c[2], 1, 0);
	MenuText(40, 478, 720, 14, "D-PAD UP/DOWN: PICK AN ACTION     A (OR CLICK): CHANGE ITS BUTTON, THEN PRESS THE NEW ONE", 10, 0.85f, 0.85f, 0.85f, 1, 0);
	MenuText(40, 494, 720, 14, "X: ACTION'S DEFAULT     Y: ALL DEFAULTS     LB/RB: PAD PICTURE     B: BACK     START AND BACK STAY AS THEY ARE", 10, 0.85f, 0.85f, 0.85f, 1, 0);
	MenuText(40, 510, 720, 14, "A BUTTON THAT IS ALREADY USED SWAPS PLACES WITH THE ACTION THAT HAD IT.   WEAPON: TAP FOR NEXT, HOLD TO DROP", 10, 0.85f, 0.85f, 0.85f, 1, 0);
}

void CCoopManager::MenuOutline(float x, float y, float w, float h, float t, float r, float g, float b, float a)
{
	MenuRect(x, y, w, t, r, g, b, a);
	MenuRect(x, y + h - t, w, t, r, g, b, a);
	MenuRect(x, y, t, h, r, g, b, a);
	MenuRect(x + w - t, y, t, h, r, g, b, a);
}

//////////////////////////////////////////////////////////////////////
// Co-op session: single player and co-op are kept apart.
//
// The SINGLEPLAYER button (the game's Campaign) and this screen's NEW GAME /
// LOAD say which kind the next started or loaded game is. The game is then
// started the same way the campaign starts it, and saves of a co-op game go
// to profiles/player/<profile>/savegames_coop instead of savegames.
//////////////////////////////////////////////////////////////////////
// A co-op game is being played (it may be paused).
bool CCoopManager::CoopGameRunning() const
{
	return m_bCoopSession && GetPlayer(GetP1Id()) != 0 && !m_pGame->IsMultiplayer();
}

bool CCoopManager::UseCoopSaves() const
{
	if (m_nPendingSession >= 0)
		return m_nPendingSession == 1;
	return m_bCoopSession;
}

void CCoopManager::OnStartOrLoad(bool bStartLevel)
{
	CoopTrack("%s (%s)", bStartLevel ? "START LEVEL" : "LOAD GAME / CHECKPOINT",
		m_nPendingSession == 1 ? (m_bCoopSession ? "co-op, from a co-op game: co-op stays on" : "a new co-op game") : m_nPendingSession == 0 ? "a new single-player game" :
		m_bCoopSession ? "level change or reload: co-op stays on" : "level change or reload: single player");
	m_bLocalSwapped = false;
	// Per-level state (OnLevelUnloaded was never called: the level count stayed
	// 0 and old levels' use triggers were kept). Player bodies and ids are left
	// to the spawn code, which already handles level changes and loads.
	m_nLevelCounter++;
	m_useTriggers.clear();
	m_keyTriggers.clear();
	// (team items: everybody gets player 1's started or loaded key cards and explosives)
	RunScript("g_CoopInvReset = 1; g_CoopFlash1 = 0; g_CoopFlash2 = 0; g_CoopFlash3 = 0; g_CoopFlash4 = 0;");
	CoopWatchdogLoading();
	bool bLeave = m_nPendingSession == 0;   // to single player: partners go (their bodies are still known here)
	for (int i = 1; i < COOP_MAX_PLAYERS && bLeave; i++)
		if (m_players[i].bActive)
			Leave(i);
	CoopNetLevelChange();
	ForgetBodies();
	if (m_nPendingSession < 0)
		return;   // a level change or a checkpoint reload: the same kind of game
	bool bCoop = m_nPendingSession == 1;
	if (bStartLevel)
	{
		RunScript("g_CoopStat = {};");   // a new game counts from zero
		m_bStatsWait = false;
	}
	m_nPendingSession = -1;
	m_bCoopSession = bCoop;
	ClearCarried();   // a new game: nothing from the game before
	CryLogAlways("[Coop] %s %s game", bStartLevel ? "starting a" : "loading a", bCoop ? "co-op" : "single-player");
}

void CCoopManager::OnMenuWidgetCommand(const string &szName)
{
	CoopTrack("menu button pressed: %s (co-op game running %d, saves %s)", szName.c_str(), CoopGameRunning() ? 1 : 0, UseCoopSaves() ? "co-op" : "single player");
	// SINGLEPLAYER: the next game is single player. In a co-op game's pause menu
	// the same button lists this game's checkpoints, which stay co-op.
	if (!m_szSingleplayerButton.empty() && szName == m_szSingleplayerButton && !CoopGameRunning())
		m_nPendingSession = 0;
	// Pause menu MAIN MENU: end the mission and go to the start-up main menu
	// (nothing running behind it), a frame later so the game's own handler
	// for the button has finished.
	if (szName == "MainMenu" && GetPlayer(GetP1Id()) != 0 && !m_pGame->IsLoadingLevelFromFile())
		m_nEndGameFrame = m_nFrame + 1;
}

void CCoopManager::EndGameToMainMenu()
{
	m_nEndGameFrame = 0;
	m_fRestartAt = 0;
	CryLogAlways("[Coop] pause menu MAIN MENU: ending the game");
	if (m_bMenuOpen)
		CloseMenu(false);
	CoopNetHostEnds(true);
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive)
			Leave(i);
	CoopNetHostEnds(false);
	m_bCoopSession = false;
	m_nPendingSession = -1;
	RunScript(
		"if (UI.TerminateGame) then UI:TerminateGame(); end;"
		"setglobal(\"g_LevelStated\", 0);"
		"UI:DeactivateAllScreens();"
		"if (GotoPage) then GotoPage(\"MainScreen\"); "
		"else UI:ActivateScreen(\"MainScreen\"); end;");
	m_nEndGameRecheck = m_nFrame + 10;
	s_nCleanMenuUntil = m_nFrame + 240;
}

// The main menu after the credits: no leftovers of the game that ended.
void CCoopManager::CleanMainMenu(bool bWasCoop)
{
	// (after the recheck below, which can bring the main menu up once more)
	s_nCoopFocusAt = bWasCoop ? m_nFrame + 15 : 0;
	m_nEndGameRecheck = m_nFrame + 10;
	s_nCleanMenuUntil = m_nFrame + 240;
}

// A page of the menu was opened (CUIScreen::OnActivate). The engine keeps a page's own open
// function from the start, so a changed one in the script table never ran (464).
void CCoopManager::MenuPageOpened(const char *szName)
{
	if (stricmp(szName, "InGameSingle") != 0)
		return;
	if (!CoopGameRunning())
	{
		CoopTrack("pause checkpoints: page opened, no co-op game runs: the rows stay the game's");
		return;
	}
	// (the functions are only made while a menu is open: on the first opening they were not
	// there yet, 471)
	UpdateCheckpointClick(true);
	RunScript("if (Coop_CheckpointRows) then Coop_CheckpointRows(); else Game:CoopTrack(\"pause checkpoints: page opened, but the rows' function is MISSING\"); end;");
}

// The pause menu's checkpoint list loads a checkpoint on a double-click only
// (its OnCommand). The list's OnChanged is wrapped to flag a change, and a change
// that comes with a mouse click inside the list is logged as a selection.
void CCoopManager::UpdateCheckpointClick(bool bOnlyMake)
{
	static int s_nClickFrame = -100, s_nChangedFrame = -100, s_nNextWrap = 0;
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	IInput *pInput = m_pGame->GetSystem()->GetIInput();
	CUISystem *pUI = m_pGame->GetUISystem();
	if (pSS && !CoopGameRunning())
		pSS->SetGlobalValue("g_CoopGameRunning", 0);
	if (!pSS || !pUI || !CoopGameRunning())
		return;
	if (bOnlyMake || m_nFrame >= s_nNextWrap || m_nFrame < s_nNextWrap - 60)
	{
		s_nNextWrap = m_nFrame + 30;
		RunScript(
			"local tPages = { UI.PageCampaignLoad, UI.PageInGameSingle };"
			"for i, pg in tPages do"
			" if (pg and pg.GUI and pg.GUI.CheckpointList and not pg.GUI.CheckpointList.CoopOneClick) then"
			"  local l = pg.GUI.CheckpointList;"
			"  l.CoopOneClick = 1; l.CoopOldChanged = l.OnChanged;"
			"  l.OnChanged = function(s) if (s.CoopOldChanged) then s.CoopOldChanged(s); end; g_CoopCkList = s; g_CoopCkChanged = 1; end;"
			" end;"
			"end;"
			// In a co-op game the game's load asks "end the current game?" in a
			// message box that did not show (build 118: nothing loaded, the menu
			// stopped taking clicks). Load buttons and double-clicks load the
			// selected co-op checkpoint directly (CCoopManager, g_CoopLoadReq).
			"function Coop_LoadSelected()"
			" local tPages = { UI.PageInGameSingle, UI.PageCampaignLoad };"
			" for i, pg in tPages do"
			"  if (pg and pg.GUI and pg.GUI.CheckpointList and pg.CheckpointName) then"
			"   local sel = pg.GUI.CheckpointList:GetSelection(0);"
			"   if (sel and pg.CheckpointName[sel] and (g_CoopCkList == nil or g_CoopCkList == pg.GUI.CheckpointList)) then"
			"    g_CoopLoadName = pg.CheckpointName[sel]; g_CoopLoadReq = 1;"
			"    if (Game.CoopTrack) then Game:CoopTrack(\"checkpoint list: loading \"..tostring(g_CoopLoadName)); end;"
			"    return 1;"
			"   end;"
			"  end;"
			" end;"
			" if (Game.CoopTrack) then Game:CoopTrack(\"checkpoint list: nothing selected to load\"); end;"
			" return 0;"
			"end;"
			"local tLoad = { UI.PageCampaignLoad, UI.PageInGameSingle };"
			"for i, pg in tLoad do"
			" if (pg and pg.GUI) then"
			"  local b = pg.GUI.loadgame; if (b == nil) then b = pg.GUI.LoadGame; end;"
			"  if (b and b.OnCommand and not b.CoopDirect) then"
			"   b.CoopDirect = 1; b.CoopOld = b.OnCommand;"
			"   b.OnCommand = function(s) if (g_CoopGameRunning == 1) then Coop_LoadSelected(); else s.CoopOld(s); end; end;"
			"   if (pg.GUI.CheckpointList) then pg.GUI.CheckpointList.OnCommand = b.OnCommand; end;"
			"  end;"
			" end;"
			"end;"
			// The pause menu's checkpoint page was opened (CheckpointPageOpened): what it
			// lists goes to the log, and in a co-op game its rows are written again.
			"function Coop_CheckpointRows()"
			"  local pg = UI.PageInGameSingle; if (not pg or not pg.GUI or not pg.GUI.CheckpointList) then return; end;"
			"  if (Game.CoopTrack) then"
			"   local lv = getglobal(\"g_LevelName\"); local pr = getglobal(\"g_playerprofile\"); if (not pr or pr == \"\") then pr = \"default\"; end;"
			"   local sl = Game:GetSaveGameList(pr); local n = 0; local m = 0; local names = \"\";"
			"   if (sl) then for i, sv in sl do n = n + 1; if (strlower(tostring(sv.Level)) == strlower(tostring(lv))) then m = m + 1; end; if (n <= 4) then names = names..\" \"..tostring(sv.Level); end; end; end;"
			// Co-op: the rows again, with the checkpoint's number in front (1 = the level's
			// start): date and time alone did not tell them apart.
			"   if (sl and g_CoopGameRunning == 1 and m > 0) then"
			"    local l = pg.GUI.CheckpointList; local k = 0; local nLast = nil;"
			"    l:Clear(); UI.PageInGameSingle.CheckpointName = {};"
			"    for i, sv in sl do if (strlower(tostring(sv.Level)) == strlower(tostring(lv))) then"
			"     k = k + 1;"
			"     local fn = strsub(sv.Filename, 1, strlen(sv.Filename) - 4);"
			"     local p1, p2, num = strfind(fn, \"_(%d+)$\");"
			"     local d1 = sv.Month; local d2 = sv.Day;"
			"     if (getglobal(\"g_language\") and strlower(getglobal(\"g_language\")) == \"french\") then d1 = sv.Day; d2 = sv.Month; end;"
			"     local t = format(\"%.2d/%.2d/%.2d [%.2d:%.2d:%.2d]\", d1, d2, sv.Year, sv.Hour, sv.Minute, sv.Second);"
			"     if (num) then t = num..\":  \"..t; end;"
			"     if (k == m) then t = t..\" @CheckpointLast\"; end;"
			"     nLast = l:InsertItem(0, t); UI.PageInGameSingle.CheckpointName[nLast] = fn;"
			"    end; end;"
			"    if (nLast) then UI:SetFocus(l); l:SelectIndex(nLast); end;"
			"    UI.PageInGameSingle:SetPicture();"
			"   end;"
			"   Game:CoopTrack(\"pause checkpoints: level '\"..tostring(lv)..\"', profile \"..tostring(pr)..\", \"..n..\" saves, \"..m..\" of this level (levels:\"..names..\")\");"
			"  end;"
			"end;");
	}
	pSS->SetGlobalValue("g_CoopGameRunning", 1);
	if (bOnlyMake)
		return;
	CUIWidgetList *pWidgets = pUI->GetWidgetList();
	if (pInput && pWidgets && pInput->MousePressed(XKEY_MOUSE1))
	{
		vector2f vMouse = pUI->GetMouseXY();
		for (CUIWidgetItor it = pWidgets->begin(); it != pWidgets->end(); ++it)
		{
			CUIWidget *pW = *it;
			if (pW->m_szName != "CheckpointList" || !pW->m_pScreen || !pUI->IsScreenActive(pW->m_pScreen) || !(pW->GetFlags() & UIFLAG_VISIBLE))
				continue;
			float x = 0, y = 0;
			pUI->GetAbsoluteXY(&x, &y, 0, 0, pW);
			if (vMouse.x >= x && vMouse.y >= y && vMouse.x < x + pW->m_pRect.fWidth && vMouse.y < y + pW->m_pRect.fHeight)
				s_nClickFrame = m_nFrame;
		}
	}
	int nChanged = 0;
	if (CoopGetNumber(pSS, "g_CoopCkChanged", nChanged) && nChanged)
	{
		pSS->SetGlobalValue("g_CoopCkChanged", 0);
		s_nChangedFrame = m_nFrame;
	}
	if (s_nChangedFrame >= 0 && s_nClickFrame >= 0 && abs(s_nChangedFrame - s_nClickFrame) <= 3 && m_nFrame - s_nChangedFrame <= 3)
	{
		s_nChangedFrame = s_nClickFrame = -100;
		// one click only selects (build 119 tester); LOAD or a double-click loads
		CoopTrack("checkpoint list: a checkpoint selected (LOAD or a double-click loads it)");
	}
	pSS->SetGlobalValue("g_CoopGameRunning", 1);
	int nReq = 0;
	if (CoopGetNumber(pSS, "g_CoopLoadReq", nReq) && nReq)
	{
		pSS->SetGlobalValue("g_CoopLoadReq", 0);
		LoadCheckpoint(0);
	}
}

// The pause menu's LOAD: the save in g_CoopLoadName, or the given one. The same
// way as a load from the co-op screen: stays a co-op game.
void CCoopManager::LoadCheckpoint(const char *szSave)
{
	m_nPendingSession = 1;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		m_players[i].bDowned = false; m_players[i].bBledOut = false;
		m_players[i].fDownedTime = 0;
		m_players[i].fReviveProgress = 0;
	}
	if (szSave)
		m_pGame->GetSystem()->GetIScriptSystem()->SetGlobalValue("g_CoopLoadName", szSave);
	RunScript(
		"UI:TerminateGame();"
		"setglobal(\"g_LevelStated\", 0);"
		"setglobal(\"g_GameType\", \"Default\");"
		"Game:SendMessage(\"LoadGame \"..tostring(g_CoopLoadName));");
}

// Tester: coop_event=load (the newest co-op save), load:2 (the second newest),
// load:NAME (a save's or level's name, or a part of it; the newest that fits).
void CCoopManager::TestLoadSave(const char *szWhich)
{
	ScanCoopSaves();
	int nPick = -1;
	bool bNumber = szWhich[0] != 0;
	for (const char *p = szWhich; *p; p++)
		if (!isdigit((unsigned char)*p))
			bNumber = false;
	if (!szWhich[0])
		nPick = 0;
	else if (bNumber)
		nPick = atoi(szWhich) - 1;
	for (int i = 0; i < (int)m_saves.size() && szWhich[0] && !bNumber && nPick < 0; i++)
	{
		string a = m_saves[i].szFile + "|" + m_saves[i].szLevel, b = szWhich;
		for (size_t c = 0; c < a.size(); c++) a[c] = (char)tolower((unsigned char)a[c]);
		for (size_t c = 0; c < b.size(); c++) b[c] = (char)tolower((unsigned char)b[c]);
		if (strstr(a.c_str(), b.c_str()))
			nPick = i;
	}
	for (int i = 0; i < (int)m_saves.size() && i < 6; i++)
		CoopTrack("co-op save %d: %s (%s)", i + 1, m_saves[i].szFile.c_str(), m_saves[i].szLabel.c_str());
	if (nPick < 0 || nPick >= (int)m_saves.size())
	{
		CoopTrack("event 'load:%s': no such co-op save (%d there)", szWhich, (int)m_saves.size());
		return;
	}
	string szSave = m_saves[nPick].szFile;
	CoopTrack("event 'load:%s': loading %s as the pause menu does%s", szWhich, szSave.c_str(), m_fRestartAt > 0 ? " (a restart was due)" : "");
	if (IsGameRunning())
		LoadCheckpoint(szSave.c_str());
	else
	{
		// from the main menu: LOAD CO-OP SAVE on the co-op screen
		OpenMenu();
		for (int i = 0; i < (int)m_saves.size(); i++)
			if (m_saves[i].szFile == szSave)
				m_nMenuSave = i;
		MenuPressButton(MENU_BTN_LOAD);
	}
}

int *CCoopManager::MenuOptionValue(int nButton)
{
	switch (nButton)
	{
	case MENU_BTN_DIFFICULTY:  return &m_nMenuDifficulty;
	case MENU_BTN_AUTOBALANCE: return &m_nMenuAutoBalance;
	case MENU_BTN_ENEMY:       return &m_nMenuEnemy;
	case MENU_BTN_FRIENDLY:    return &m_nMenuFriendly;
	case MENU_BTN_CHEATS:      return &m_nMenuCheats;
	case MENU_BTN_RESPAWN:     return &m_nMenuRespawn;
	case MENU_BTN_TEXT:        return &m_nMenuText;
	case MENU_BTN_MARKERS:     return &m_nMenuMarkers;
	case MENU_BTN_HEALTH:      return &m_nMenuHealth;
	case MENU_BTN_AMMO:        return &m_nMenuAmmo;
	case MENU_BTN_LEVEL:       return &m_nMenuLevel;
	case MENU_BTN_SAVE:        return &m_nMenuSave;
	}
	return 0;
}

static const struct { const char *szName; int nButton; } s_optNames[] =
{
	{ "difficulty", MENU_BTN_DIFFICULTY }, { "autobalance", MENU_BTN_AUTOBALANCE }, { "enemy", MENU_BTN_ENEMY },
	{ "friendly", MENU_BTN_FRIENDLY }, { "cheats", MENU_BTN_CHEATS }, { "respawn", MENU_BTN_RESPAWN }, { "text", MENU_BTN_TEXT }, { "markers", MENU_BTN_MARKERS }, { "ammo", MENU_BTN_AMMO }, { "health", MENU_BTN_HEALTH },
	{ "level", MENU_BTN_LEVEL }, { "save", MENU_BTN_SAVE }, { 0, 0 }
};

// Tester: an option of the co-op game page as if it was chosen there: the screen
// opened, CONTINUE, the button pressed (until it shows VALUE), SAVE / APPLY & CLOSE.
void CCoopManager::TestMenuOption(const char *szWhat)
{
	char sz[64];
	_snprintf(sz, sizeof(sz), "%s", szWhat);
	sz[sizeof(sz) - 1] = 0;
	char *pEq = strchr(sz, '=');
	int nWant = -1;
	if (pEq)
	{
		*pEq = 0;
		nWant = atoi(pEq + 1);
	}
	int nButton = -1;
	for (int i = 0; s_optNames[i].szName; i++)
		if (stricmp(s_optNames[i].szName, sz) == 0)
			nButton = s_optNames[i].nButton;
	if (nButton < 0)
	{
		CoopTrack("event 'option:%s': unknown (difficulty, autobalance, enemy, friendly, cheats, respawn, text, ammo, level, save; =VALUE from 0)", szWhat);
		return;
	}
	if (!m_bMenuOpen)
		OpenMenu();
	if (!m_bMenuOpen)
	{
		CoopTrack("event 'option:%s': the co-op screen could not be opened now", szWhat);
		return;
	}
	MenuPressButton(MENU_BTN_DONE);
	int *pVal = MenuOptionValue(nButton);
	int nOld = *pVal;
	for (int i = 0; i < 64; i++)
	{
		if (nWant >= 0 && *pVal == nWant)
			break;
		MenuPressButton(nButton);
		if (nWant < 0)
			break;
	}
	int nNew = *pVal;
	MenuPressButton(MENU_BTN_GAME_CLOSE);
	CoopTrack("event 'option:%s': %d -> %d%s, saved and closed", szWhat, nOld, nNew, nWant >= 0 && nNew != nWant ? " (NOT the value asked for)" : "");
}

int CCoopManager::RespawnDefault()
{
	if (!m_bMenuOpen)
		OpenMenu();
	if (!m_bMenuOpen)
		return -1;
	m_nMenuRespawn = 1;
	MenuPressButton(MENU_BTN_DEFAULTS);
	int n = m_nMenuRespawn;
	// (closing keeps the players' buttons even with CANCEL: everything from the settings again first)
	m_bMenuOpen = false;
	OpenMenu();
	MenuPressButton(MENU_BTN_CANCEL);
	return n;
}

// The nearest button of the co-op game page in a direction. From nothing: the first.
int CCoopManager::MenuGameNext(int nFrom, int nDx, int nDy) const
{
	if (nFrom < 0 || (int)s_btnRect[nFrom][0] != PAGE_GAME)
		return s_bMenuGuest ? MENU_BTN_GAME_CLOSE : MENU_BTN_DIFFICULTY;
	const float *a = s_btnRect[nFrom] + 1;
	int nBest = -1;
	float fBest = 1e9f;
	for (int b = 0; b < MENU_BTN_COUNT; b++)
	{
		if (b == nFrom || (int)s_btnRect[b][0] != PAGE_GAME || (s_bMenuGuest && MenuHostOnly(b)))
			continue;
		const float *c = s_btnRect[b] + 1;
		float fAlong = nDx > 0 ? c[0] - (a[0] + a[2]) : (nDx < 0 ? a[0] - (c[0] + c[2]) : (nDy > 0 ? c[1] - (a[1] + a[3]) : a[1] - (c[1] + c[3])));
		if (fAlong < -1.0f)
			continue;
		// how far off to the side: nothing while they overlap
		float fLo = nDx ? max(a[1], c[1]) : max(a[0], c[0]), fHi = nDx ? min(a[1] + a[3], c[1] + c[3]) : min(a[0] + a[2], c[0] + c[2]);
		float fSide = fLo > fHi ? fLo - fHi : 0.0f;
		float fMid = nDx ? fabsf((c[1] + c[3] * 0.5f) - (a[1] + a[3] * 0.5f)) : fabsf((c[0] + c[2] * 0.5f) - (a[0] + a[2] * 0.5f));
		float f = fAlong + 2.0f * fSide + 0.1f * fMid;
		if (f < fBest)
		{
			fBest = f;
			nBest = b;
		}
	}
	return nBest;
}

void CCoopManager::ShowCoopMenuButtons()
{
	if (!coop_enable->GetIVal())
		return;
	CUISystem *pUI = m_pGame->GetUISystem();
	CUIWidgetList *pList = pUI ? pUI->GetWidgetList() : 0;
	if (!pList)
		return;
	size_t nPrefix = strlen(COOP_MENU_BUTTON_NAME);
	for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
	{
		CUIWidget *pW = *it;
		if ((strncmp(pW->m_szName.c_str(), COOP_MENU_BUTTON_NAME, nPrefix) != 0 &&
			strncmp(pW->m_szName.c_str(), COOP_ONLINE_BUTTON_NAME, strlen(COOP_ONLINE_BUTTON_NAME)) != 0) || !pW->m_pScreen)
			continue;
		if ((pW->GetFlags() & (UIFLAG_VISIBLE | UIFLAG_ENABLED)) != (UIFLAG_VISIBLE | UIFLAG_ENABLED))
			pW->SetFlags(pW->GetFlags() | UIFLAG_VISIBLE | UIFLAG_ENABLED);
	}

	// Pause menu: no OPTIONS button (its page only held MAIN MENU and SPLITSCREEN
	// CO-OP, both in the pause menu itself). The main menu keeps its OPTIONS.
	{
		CUIScreen *pIn = pUI->GetScreen(string("MainScreenInGame"));
		// The pause menu's other pages (the checkpoint page) have an OPTIONS in
		// their side column too, with MAIN MENU: hidden there as well while a
		// game is running.
		if (GetPlayer(GetP1Id()))
		{
			for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
			{
				CUIWidget *pW = *it;
				if (!pW->m_pScreen || pW->m_pScreen == pIn || pW->m_szName != "Options" || !pUI->IsScreenActive(pW->m_pScreen))
					continue;
				if (!(pW->GetFlags() & (UIFLAG_VISIBLE | UIFLAG_ENABLED)))
					continue;
				bool bSideMenu = false;
				for (CUIWidgetItor jt = pList->begin(); jt != pList->end() && !bSideMenu; ++jt)
					bSideMenu = (*jt)->m_pScreen == pW->m_pScreen && (*jt)->m_szName == "MainMenu";
				if (!bSideMenu)
					continue;
				pW->SetFlags(pW->GetFlags() & ~(UIFLAG_VISIBLE | UIFLAG_ENABLED));
				static int s_nSubHidden = 0;
				if (s_nSubHidden++ < 4)
					CryLogAlways("[Coop] pause menu page %s: Options hidden", pW->m_pScreen->GetName().c_str());
			}
		}
		if (pIn && pUI->IsScreenActive(pIn))
		{
			static int s_nPauseDumpFrame = 0;
			for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
			{
				CUIWidget *pW = *it;
				if (pW->m_pScreen != pIn || pW->GetClassName() != UICLASSNAME_BUTTON)
					continue;
				string szText;
				const wstring &wt = ((CUIButton *)pW)->m_szText;
				for (size_t i = 0; i < wt.size(); i++)
					szText += (char)tolower((int)(wt[i] & 0x7f));
				if (pW->m_szName != "Options" && szText != "options")
					continue;
				if (pW->GetFlags() & (UIFLAG_VISIBLE | UIFLAG_ENABLED))
				{
					pW->SetFlags(pW->GetFlags() & ~(UIFLAG_VISIBLE | UIFLAG_ENABLED));
					static int s_nHidden = 0;
					if (s_nHidden++ < 2)
						CryLogAlways("[Coop] pause menu: %s hidden (co-op settings are in the pause menu)", pW->m_szName.c_str());
				}
			}
			// Once, a moment after the pause menu first opens: its buttons, for the log.
			if (!s_nPauseDumpFrame)
				s_nPauseDumpFrame = m_nFrame + 30;
			else if (s_nPauseDumpFrame > 0 && m_nFrame >= s_nPauseDumpFrame)
			{
				s_nPauseDumpFrame = -1;
				CryLogAlways("[Coop] pause menu buttons:");
				for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
				{
					CUIWidget *pW = *it;
					if (pW->m_pScreen != pIn || pW->GetClassName() != UICLASSNAME_BUTTON)
						continue;
					CryLogAlways("[Coop]   %s %s at %.0f,%.0f tab %d", pW->m_szName.c_str(),
						(pW->GetFlags() & UIFLAG_VISIBLE) ? "shown" : "HIDDEN", pW->m_pRect.fLeft, pW->m_pRect.fTop, pW->m_iTabStop);
				}
			}
		}
	}

	// The side menus' buttons were found with tops that are not a number (the log
	// printed -1), so the column vanished or piled up. On every active screen with a
	// co-op button: if any button of its column is misplaced, stack the column again
	// in the game's order (tab stops), SINGLEPLAYER first with SPLITSCREEN CO-OP under
	// it, or SPLITSCREEN CO-OP right above MAIN MENU on the other pages.
	static float s_fSideTop = -1.0f;
	for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
	{
		CUIWidget *pCoop = *it;
		if (strncmp(pCoop->m_szName.c_str(), COOP_MENU_BUTTON_NAME, nPrefix) != 0 || !pCoop->m_pScreen ||
			!pUI->IsScreenActive(pCoop->m_pScreen))
			continue;
		CUIWidget *pTop = 0, *pMain = 0, *pOnline = 0;
		std::vector<CUIWidget *> col;
		for (CUIWidgetItor jt = pList->begin(); jt != pList->end(); ++jt)
		{
			CUIWidget *pW = *jt;
			if (pW == pCoop || pW->m_pScreen != pCoop->m_pScreen || pW->GetClassName() != UICLASSNAME_BUTTON ||
				!(pW->GetFlags() & UIFLAG_VISIBLE))
				continue;
			if (strncmp(pW->m_szName.c_str(), COOP_ONLINE_BUTTON_NAME, strlen(COOP_ONLINE_BUTTON_NAME)) == 0)
			{
				pOnline = pW;   // (always right below SPLITSCREEN CO-OP)
				continue;
			}
			// SINGLEPLAYER (the renamed Campaign button), by name or by its text.
			bool bSP = !m_szSingleplayerButton.empty() && pW->m_szName == m_szSingleplayerButton;
			if (!bSP)
			{
				string szText;
				const wstring &wt = ((CUIButton *)pW)->m_szText;
				for (size_t i = 0; i < wt.size(); i++)
					szText += (char)tolower((int)(wt[i] & 0x7f));
				bSP = szText == "singleplayer";
			}
			if (bSP && !pTop && fabsf(pW->m_pRect.fLeft - pCoop->m_pRect.fLeft) <= 40.0f)
			{
				pTop = pW;
				continue;
			}
			if (pW->m_pParent != pCoop->m_pParent || !(fabsf(pW->m_pRect.fLeft - pCoop->m_pRect.fLeft) <= 2.0f))
				continue;
			if (pW->m_szName == "MainMenu")
				pMain = pW;
			col.push_back(pW);
		}
		// Game order, then the co-op button in its place.
		for (size_t a = 0; a < col.size(); a++)
			for (size_t b = a + 1; b < col.size(); b++)
				if (col[b]->m_iTabStop < col[a]->m_iTabStop)
				{
					CUIWidget *t = col[a];
					col[a] = col[b];
					col[b] = t;
				}
		std::vector<CUIWidget *> order;
		if (pTop)
		{
			order.push_back(pTop);
			order.push_back(pCoop);
		}
		for (size_t a = 0; a < col.size(); a++)
		{
			if (!pTop && col[a] == pMain)
				order.push_back(pCoop);
			order.push_back(col[a]);
		}
		if (!pTop && !pMain)
			order.push_back(pCoop);
		if (pOnline)
			order.insert(std::find(order.begin(), order.end(), pCoop) + 1, pOnline);

		// Misplaced: a top that is not a number, or two buttons on top of each other,
		// or out of order.
		bool bBroken = false;
		for (size_t a = 0; a < order.size(); a++)
		{
			float y = order[a]->m_pRect.fTop;
			if (!(y == y) || y < -1000.0f || y > 1000.0f)
				bBroken = true;
			else if (a > 0 && !(y > order[a - 1]->m_pRect.fTop + order[a - 1]->m_pRect.fHeight * 0.5f))
				bBroken = true;
		}
		if (!bBroken)
		{
			if (pTop && pTop->m_pScreen->GetName() == "MainScreen")
				s_fSideTop = pTop->m_pRect.fTop;
			continue;
		}
		float fStep = pCoop->m_pRect.fHeight;
		if (!(fStep > 4.0f) || fStep > 80.0f)
			fStep = 32.0f;
		// Start: kept from a button that still has a good place, else the main menu's.
		float y0 = s_fSideTop > 0 ? s_fSideTop : 120.0f;
		for (size_t a = 0; a < order.size(); a++)
		{
			float y = order[a]->m_pRect.fTop;
			if (y == y && y > 60.0f && y < 560.0f)
			{
				y0 = y - fStep * (float)a;
				break;
			}
		}
		if (y0 < 100.0f)
			y0 = 100.0f;
		for (size_t a = 0; a < order.size(); a++)
			order[a]->m_pRect.fTop = y0 + fStep * (float)a;
		static int s_nRestacked = 0;
		if (s_nRestacked++ < 16)
		{
			string szOrder;
			for (size_t a = 0; a < order.size(); a++)
				szOrder += (a ? ", " : "") + order[a]->m_szName;
			CryLogAlways("[Coop] menu: side buttons of %s stacked again from %.0f: %s",
				pCoop->m_pScreen->GetName().c_str(), y0, szOrder.c_str());
		}
	}

	// Once, a few seconds into the main menu: every button of the active screens
	// (name, shown or hidden, place), so the log shows a menu that looks wrong.
	static int s_nDumpFrame = 0;
	if (!s_nDumpFrame)
		s_nDumpFrame = m_nFrame + 300;
	else if (s_nDumpFrame > 0 && m_nFrame >= s_nDumpFrame)
	{
		s_nDumpFrame = -1;
		CryLogAlways("[Coop] menu buttons now:");
		for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
		{
			CUIWidget *pW = *it;
			if (!pW->m_pScreen || !pUI->IsScreenActive(pW->m_pScreen) || pW->GetClassName() != UICLASSNAME_BUTTON)
				continue;
			CryLogAlways("[Coop]   %s (%s) %s at %.0f,%.0f %.0fx%.0f%s tab %d", pW->m_szName.c_str(), pW->m_pScreen->GetName().c_str(),
				(pW->GetFlags() & UIFLAG_VISIBLE) ? "shown" : "HIDDEN", pW->m_pRect.fLeft, pW->m_pRect.fTop, pW->m_pRect.fWidth, pW->m_pRect.fHeight,
				(pW->m_pRect.fTop == pW->m_pRect.fTop) ? "" : " (NOT A NUMBER)", pW->m_iTabStop);
		}
	}
}

// The pause menu's middle (checkpoint picture, list, load button) moves down and
// a little right so it is clear of the mod's panel at the top right.
void CCoopManager::LayoutPauseMenu()
{
	const float kDown = 64.0f, kRight = 10.0f;
	CUISystem *pUI = m_pGame->GetUISystem();
	CUIWidgetList *pList = pUI ? pUI->GetWidgetList() : 0;
	CUIScreen *pIn = pUI ? pUI->GetScreen(string("MainScreenInGame")) : 0;
	if (!pList)
		return;
	bool bPause = pIn && pUI->IsScreenActive(pIn);
	for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
	{
		CUIWidget *pW = *it;
		if (pW->m_szName == "BackStatic")
		{
			// The dark panel is shared by every menu page: moved only here.
			if (m_fBackStaticTop < 0)
				m_fBackStaticTop = pW->m_pRect.fTop;
			pW->m_pRect.fTop = m_fBackStaticTop + (bPause ? kDown : 0.0f);
			continue;
		}
		if (!pIn || pW->m_pScreen != pIn || pW->m_pParent || pW->m_pRect.fLeft < 190.0f)
			continue;
		bool bMoved = false;
		for (size_t i = 0; i < m_movedPauseWidgets.size(); i++)
			if (m_movedPauseWidgets[i] == (void *)pW)
				bMoved = true;
		if (bMoved)
			continue;
		m_movedPauseWidgets.push_back((void *)pW);
		float fRight = pW->m_pRect.fLeft + pW->m_pRect.fWidth;
		pW->m_pRect.fTop += kDown;
		if (pW->m_pRect.fTop + pW->m_pRect.fHeight > 596.0f)
			pW->m_pRect.fTop = 596.0f - pW->m_pRect.fHeight;
		pW->m_pRect.fLeft += (fRight + kRight <= 798.0f) ? kRight : 0.0f;
	}
}

const char *CCoopManager::GetSessionPlayerModel(int nSlot) const
{
	if (IsCoopOn() && CoopNetModel(nSlot))
		return CoopNetModel(nSlot);
	if (!IsCoopOn() || nSlot < 0 || nSlot >= COOP_MAX_PLAYERS || !coop_model[nSlot])
		return 0;
	const char *szModel = coop_model[nSlot]->GetString();
	return (szModel && szModel[0]) ? szModel : 0;
}

int CCoopManager::FindSkin(const char *szModel) const
{
	for (int n = 0; n < CoopSkinCount(); n++)
		if (szModel && stricmp(CoopSkinModel(n), szModel) == 0)
			return n;
	return -1;   // a model set from the console
}

void CCoopManager::RunScript(const char *szCode)
{
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	if (pSS)
	{
		CoopWatchdogScript(szCode);
		pSS->ExecuteBuffer(szCode, strlen(szCode));
	}
}

// checkpoint_LEVEL_MISSION_NUMBER(.sav)
bool CCoopManager::LevelOfSave(const char *szFile, string &szLevel, string &szMission)
{
	ScanLevels();
	for (size_t i = 0; i < m_levels.size(); i++)
	{
		string szStart = "checkpoint_" + m_levels[i] + "_";
		if (strnicmp(szFile, szStart.c_str(), szStart.size()) != 0)
			continue;
		const char *szRest = szFile + szStart.size(), *szEnd = strrchr(szRest, '_');
		if (!szEnd || szEnd == szRest || !isdigit((unsigned char)szEnd[1]))
			return false;
		szLevel = m_levels[i];
		szMission = string(szRest, szEnd - szRest);
		return true;
	}
	return false;
}

// Co-op saves, newest first.
void CCoopManager::ScanCoopSaves()
{
	m_saves.clear();
	m_nMenuSave = 0;
	const char *szProfile = m_pGame->g_playerprofile ? m_pGame->g_playerprofile->GetString() : "";
	if (!szProfile || !szProfile[0])
		szProfile = "default";
	string szDir = string("profiles/player/") + szProfile + "/savegames_coop/";
	string szPattern = szDir + "*.sav";

	ISystem *pSystem = m_pGame->GetSystem();
	__finddata64_t fd;
	intptr_t h = _findfirst64(szPattern.c_str(), &fd);
	if (h == -1)
		return;
	do
	{
		if (fd.attrib & _A_SUBDIR)
			continue;
		SCoopSave save;
		save.szFile = fd.name;
		if (save.szFile.size() > 4)
			save.szFile.resize(save.szFile.size() - 4);   // without .sav
		save.nTime = fd.time_write;

		// The level is in the save's header, and nearly always in its name too
		// (checkpoint_LEVEL_MISSION_NUMBER): unpacking every save of a whole campaign
		// here froze the game for 2 s each time this screen was opened (build 416).
		string szLevel = save.szFile, szMission;
		bool bNamed = LevelOfSave(save.szFile.c_str(), szLevel, szMission);
		string szPath = szDir + fd.name;
		unsigned int nBits = bNamed ? 0 : pSystem->GetCompressedFileSize((char *)szPath.c_str());
		if (nBits)
		{
			CDefaultStreamAllocator sa;
			CStream stm(300, &sa);
			stm.Resize(nBits);
			unsigned int nRead = pSystem->ReadCompressedFile((char *)szPath.c_str(), stm.GetPtr(), stm.GetAllocatedSize());
			if (nRead)
			{
				stm.SetSize(nRead);
				string szMagic, szFileLevel;
				int nVersion = 0;
				stm.Read(szMagic);
				stm.Read(nVersion);
				if (szMagic == SAVEMAGIC && stm.Read(szFileLevel) && !szFileLevel.empty())
					szLevel = szFileLevel;
			}
		}
		char szLabel[96];
		__time64_t t = (__time64_t)fd.time_write;
		struct tm *pTm = _localtime64(&t);
		if (pTm)
			_snprintf(szLabel, sizeof(szLabel), "%s %02d/%02d %02d:%02d", szLevel.c_str(), pTm->tm_mon + 1, pTm->tm_mday, pTm->tm_hour, pTm->tm_min);
		else
			_snprintf(szLabel, sizeof(szLabel), "%s", szLevel.c_str());
		szLabel[sizeof(szLabel) - 1] = 0;
		save.szLabel = szLabel;
		save.szLevel = (szLevel != save.szFile) ? szLevel : string();
		m_saves.push_back(save);
	} while (_findnext64(h, &fd) != -1);
	_findclose(h);

	// Newest first.
	for (size_t i = 1; i < m_saves.size(); i++)
		for (size_t j = i; j > 0 && m_saves[j].nTime > m_saves[j - 1].nTime; j--)
			std::swap(m_saves[j], m_saves[j - 1]);
	CryLogAlways("[Coop] %d co-op saves in %s", (int)m_saves.size(), szDir.c_str());
}

// NEW GAME and LOAD: players join, then the game is started or loaded the way
// the campaign screen does it (difficulty, AI auto-balance, the training intro).
void CCoopManager::MenuStartGame(bool bLoad)
{
	string szLevel, szSave;
	if (bLoad)
	{
		if (m_saves.empty())
			return;
		szSave = m_saves[m_nMenuSave].szFile;
	}
	else
	{
		if (m_levels.empty())
			return;
		szLevel = m_levels[m_nMenuLevel];
	}
	bool bMenu = m_pGame->m_bMenuOverlay;
	int nDifficulty = CLAMP(m_nMenuDifficulty, 0, 4);
	int nBalance = m_nMenuAutoBalance ? 1 : 0;
	CloseMenu(true);
	// (another game starts: the cutscene that plays now is not in it)
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bJoinWaits)
			Join(i, m_players[i].nPad);
	m_nPendingSession = 1;

	char szCode[2048];
	if (bLoad)
	{
		CryLogAlways("[Coop] loading co-op save %s", szSave.c_str());
		_snprintf(szCode, sizeof(szCode),
			"UI:TerminateGame();"
			"setglobal(\"g_LevelStated\", 0);"
			"setglobal(\"g_GameType\", \"Default\");"
			"Game:SendMessage(\"LoadGame %s\");",
			szSave.c_str());
	}
	else
	{
		if (coop_level)
			coop_level->Set(szLevel.c_str());
		SaveCoopSettings();
		CryLogAlways("[Coop] new co-op game: level %s, difficulty %d, AI auto-balance %d", szLevel.c_str(), nDifficulty, nBalance);
		_snprintf(szCode, sizeof(szCode),
			"UI:TerminateGame();"
			"setglobal(\"g_LevelStated\", 0);"
			"setglobal(\"g_GameType\", \"Default\");"
			"setglobal(\"ai_autobalance\", %d);"
			"if (UI.PageCampaign and UI.PageCampaign.SetAIDifficulty) then UI.PageCampaign:SetAIDifficulty(%d); else setglobal(\"game_DifficultyLevel\", %d); end;"
			"local szCoopLevel = \"%s\";"
			"local szCoopStart = szCoopLevel;"
			"if (DEFIANT) then for i, t in DEFIANT do if (strlower(t[1]) == strlower(szCoopLevel)) then szCoopStart = t[1]..\" \"..t[2]; end; end; end;"
			"if (%d == 1 and strlower(szCoopLevel) == \"training\") then UI:PlayCutScene(\"training_begin.bik\", \"StartLevel \"..szCoopStart);"
			"else Game:SendMessage(\"StartLevel \"..szCoopStart); end;",
			nBalance, nDifficulty, nDifficulty, szLevel.c_str(), bMenu ? 1 : 0);
	}
	szCode[sizeof(szCode) - 1] = 0;
	RunScript(szCode);
}

//////////////////////////////////////////////////////////////////////
// Pictures on the co-op game page: the level loading picture and the
// checkpoint pictures the game's own load screen shows.
//////////////////////////////////////////////////////////////////////
int CCoopManager::GetMenuBackground(float uv[4])
{
	ICVar *pVar = m_pGame->GetSystem()->GetIConsole()->GetCVar("coop_menu_background");
	if (pVar && !pVar->GetIVal())
		return 0;
	int nTex = MenuTexture("Textures/Coop/menu_background.dds");
	static bool s_bLogged = false;
	if (!s_bLogged)
	{
		s_bLogged = true;
		CryLogAlways("[Coop] menu background Textures/Coop/menu_background.dds: %s", nTex ? "loaded" : "NOT FOUND (copy the zip's Textures folder into the game folder)");
	}
	if (!nTex)
		return 0;
	// The picture is 16:9 (1672x941); crop the sides or the top and bottom so it
	// covers any screen shape, recomputed every frame (resolution changes).
	const float fImgAspect = 1672.0f / 941.0f;
	int w = 0, h = 0;
	GetScreenSize(m_pGame->GetSystem()->GetIRenderer(), w, h);
	float fAspect = (w > 0 && h > 0) ? (float)w / (float)h : fImgAspect;
	float mx = 0, my = 0;
	if (fAspect > fImgAspect)
		my = 0.5f * (1.0f - fImgAspect / fAspect);
	else
		mx = 0.5f * (1.0f - fAspect / fImgAspect);
	uv[0] = mx; uv[1] = 1.0f - my; uv[2] = 1.0f - mx; uv[3] = my;
	return nTex;
}

int CCoopManager::MenuTexture(const string &szName)
{
	for (size_t i = 0; i < m_textures.size(); i++)
		if (stricmp(m_textures[i].szName.c_str(), szName.c_str()) == 0)
			return m_textures[i].nId;
	SCoopTex tex;
	tex.szName = szName;
	tex.nId = 0;
	LARGE_INTEGER nT0, nT1, nT2, nTF;            // (the first opening took 2.3 s on 425: which part?)
	QueryPerformanceCounter(&nT0);
	ICryPak *pPak = m_pGame->GetSystem()->GetIPak();
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	bool bExists = false;
	if (pPak)
	{
		FILE *f = pPak->FOpen(szName.c_str(), "rb");
		if (f)
		{
			bExists = true;
			pPak->FClose(f);
		}
	}
	QueryPerformanceCounter(&nT1);
	if (bExists && pRenderer)
	{
		ITexPic *pPic = pRenderer->EF_LoadTexture(szName.c_str(), FT_NORESIZE, 0, eTT_Base);
		if (pPic && pPic->IsTextureLoaded())
			tex.nId = pPic->GetTextureID();
	}
	m_textures.push_back(tex);
	QueryPerformanceCounter(&nT2);
	if (QueryPerformanceFrequency(&nTF) && nTF.QuadPart && (nT2.QuadPart - nT0.QuadPart) * 1000 / nTF.QuadPart >= 20)
		CoopTrack("picture %s: %d ms to look for it, %d ms to load it", szName.c_str(), (int)((nT1.QuadPart - nT0.QuadPart) * 1000 / nTF.QuadPart), (int)((nT2.QuadPart - nT1.QuadPart) * 1000 / nTF.QuadPart));
	return tex.nId;
}

void CCoopManager::DrawPicture(float x, float y, float w, float h, int nTex, const char *szMissing)
{
	MenuRect(x, y, w, h, 0, 0, 0, 1);
	if (nTex)
	{
		IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
		pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
		pRenderer->Draw2dImage(x + 2, y + 2, w - 4, h - 4, nTex, 0, 1, 1, 0, 0, 1, 1, 1, 1, 0);
	}
	else if (szMissing && szMissing[0])
		MenuText(x, y, w, h, szMissing, 13, 0.7f, 0.7f, 0.7f, 1, 1);
	MenuOutline(x, y, w, h, 1, 0.9f, 0.75f, 0.35f, 0.7f);
}


//////////////////////////////////////////////////////////////////////
// The game's own menus (main menu, pause, options, load/save, dialogs) with
// a controller: a cursor moved by the left stick, D-pad jumps to the next
// button in that direction, A = left click (held = drag), B = ESC,
// right stick = mouse wheel, START of player 1's pad in a running game =
// close the pause menu. Any connected pad steers an open menu.
// Called by CUISystem::Update before it reads the mouse.
//////////////////////////////////////////////////////////////////////

// What the last presses did; read by the menu self-test (coop_selftest=menu).
static struct SPadMenuInfo
{
	char  szDpad[64];     // widget the last D-pad press landed on
	int   nDpadSeq;       // counts D-pad presses that landed somewhere
	int   nDpadPad;       // pad (0-3) of the last D-pad press
	bool  bDpadClickable; // that widget is clickable (button, checkbox ...)
	char  szHover[64];    // clickable widget under the cursor now
	int   nBSeq;          // counts B presses
	int   nBPad;
	int   nStickSeq;      // counts stick pushes (a push = stick moves from rest)
	float fCursorX, fCursorY;
	bool  bBlockA;        // self-test: A is not passed to the menu
} s_pm;

static bool PadClassIs(CUIWidget *w, const char *sz)
{
	return w->GetClassName() == sz;
}

// A widget a controller can use: buttons, check boxes, combo and list boxes,
// and statics the menu script gave a click handler (links such as "Main Menu").
bool CCoopManager::PadWidgetClickable(CUISystem *pUI, CUIWidget *w)
{
	if (PadClassIs(w, "UIButton") || PadClassIs(w, "UICheckBox") || PadClassIs(w, "UIComboBox") || PadClassIs(w, "UIListView"))
		return (w->GetFlags() & UIFLAG_ENABLED) != 0;
	if (PadClassIs(w, "UIStatic"))
	{
		IScriptObject *pSO = pUI->GetWidgetScriptObject(w);
		return pSO && pSO->GetValueType("OnMouseClick") == svtFunction;
	}
	return false;
}

bool CCoopManager::PadWidgetCentre(CUISystem *pUI, CUIWidget *w, float &cx, float &cy)
{
	if (!w || !w->m_pScreen || !pUI->IsScreenActive(w->m_pScreen))
		return false;
	if (!(w->GetFlags() & UIFLAG_VISIBLE) || !PadWidgetClickable(pUI, w))
		return false;
	UIRect r;
	if (!w->GetRect(&r) || r.fWidth < 4 || r.fHeight < 4)
		return false;
	float ax, ay;
	pUI->GetAbsoluteXY(&ax, &ay, r.fLeft, r.fTop, w->m_pParent);
	cx = ax + r.fWidth * 0.5f;
	cy = ay + r.fHeight * 0.5f;
	if (cx < 0 || cy < 0 || cx > 799 || cy > 599)
		return false;
	// Not covered by something else (the widget itself or a part of it is on top).
	CUIWidget *pHit = pUI->FindWidgetAt(cx, cy);
	for (CUIWidget *q = pHit; q; q = q->m_pParent)
		if (q == w)
			return true;
	return false;
}

// The button B presses: the first of No, Cancel, Back, Close, Return (the pause
// menu: back into the game), Main Menu (the link on the options pages) that is
// on show. Logs what is on show when none matches.
CUIWidget *CCoopManager::PadBackTarget(CUISystem *pUI, float &cx, float &cy)
{
	static const char *s_names[] = { "no", "cancel", "back", "close", "return", "mainmenu" };
	CUIWidgetList *pWL = pUI->GetWidgetList();
	if (!pWL)
		return 0;
	char szAll[300] = "";
	for (int n = 0; n < 6; n++)
		for (CUIWidgetItor it = pWL->begin(); it != pWL->end(); ++it)
		{
			CUIWidget *w = *it;
			float fx, fy;
			if (!PadWidgetCentre(pUI, w, fx, fy))
				continue;
			string &nm = w->GetName();
			char sz[48];
			int i;
			for (i = 0; nm.c_str()[i] && i < 47; i++) sz[i] = (char)tolower((unsigned char)nm.c_str()[i]);
			sz[i] = 0;
			if (n == 0 && strlen(szAll) < 250)
			{
				strcat(szAll, nm.c_str());
				strcat(szAll, " ");
			}
			if (strcmp(sz, s_names[n]) == 0)
			{
				cx = fx; cy = fy;
				return w;
			}
		}
	CoopTrack("pad menu: B: no back button among: %s", szAll);
	return 0;
}

void CCoopManager::PadMenuTick(CUISystem *pUI, bool &bDown, bool &bUp, int &nWheel, bool &bEsc)
{
	bDown = bUp = bEsc = false;
	nWheel = 0;
	static bool  s_bA = false;
	static float s_fLast = 0, s_fStickLog = 0;
	static bool  s_bStick = false;
	if (!pUI || !m_pGame->m_bMenuOverlay || m_bMenuOpen || !m_input.IsAvailable() || IsVideoUp())
	{
		if (s_bA)
			bUp = true;
		s_bA = false;
		s_bStick = false;
		return;
	}
	IConsole *pCon = m_pGame->GetSystem()->GetIConsole();
	if (pCon && pCon->IsOpened())
		return;

	float fNow = RealTime(m_pGame);
	float dt = fNow - s_fLast;
	if (dt < 0 || dt > 0.25f)
		dt = 0.016f;
	s_fLast = fNow;

	unsigned int nPressed = 0, nHeld = 0;
	int nDpadPad = -1, nBPad = -1;
	float sx = 0, sy = 0, wy = 0;
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		const SCoopPadState &pad = m_input.GetPad(k);
		if (!pad.connected)
			continue;
		nPressed |= pad.pressed;
		nHeld |= pad.buttons;
		if (pad.pressed & (COOP_PAD_UP | COOP_PAD_DOWN | COOP_PAD_LEFT | COOP_PAD_RIGHT))
			nDpadPad = k;
		if (pad.pressed & COOP_PAD_B)
			nBPad = k;
		if (fabsf(pad.lx) + fabsf(pad.ly) > fabsf(sx) + fabsf(sy)) { sx = pad.lx; sy = pad.ly; }
		if (fabsf(pad.ry) > fabsf(wy)) wy = pad.ry;
	}

	vector2f m = pUI->GetMouseXY();
	float x = m.x, y = m.y;
	bool bMoved = false;

	// Left stick: cursor, faster the further it is pushed.
	float fMag = sqrtf(sx * sx + sy * sy);
	if (fMag > 0.01f)
	{
		float fSpeed = 80.0f + 520.0f * fMag * fMag;
		x += sx * fSpeed * dt;
		y -= sy * fSpeed * dt;
		bMoved = true;
		if (!s_bStick || fNow - s_fStickLog > 0.5f)
		{
			CoopTrack("pad menu: stick %.2f,%.2f cursor %.0f,%.0f -> %.0f,%.0f", sx, sy, m.x, m.y, CLAMP(x, 0.0f, 799.0f), CLAMP(y, 0.0f, 599.0f));
			s_fStickLog = fNow;
		}
		if (!s_bStick)
			s_pm.nStickSeq++;
		s_bStick = true;
	}
	else
		s_bStick = false;

	// D-pad: jump to the nearest button in that direction.
	int nDx = 0, nDy = 0;
	if (nPressed & COOP_PAD_RIGHT) nDx = 1;
	if (nPressed & COOP_PAD_LEFT)  nDx = -1;
	if (nPressed & COOP_PAD_DOWN)  nDy = 1;
	if (nPressed & COOP_PAD_UP)    nDy = -1;
	if (nDx || nDy)
	{
		CUIWidgetList *pWL = pUI->GetWidgetList();
		float ax = x, ay = y;
		CUIWidget *pAnchor = 0;
		{
			CUIWidget *pHit = pUI->FindWidgetAt(x, y);
			for (CUIWidget *q = pHit; q && !pAnchor; q = q->m_pParent)
			{
				float cx, cy;
				if (PadWidgetCentre(pUI, q, cx, cy))
				{
					pAnchor = q;
					ax = cx;
					ay = cy;
				}
			}
		}
		CUIWidget *pBest = 0;
		float fBest = 1e9f, bx = x, by = y;
		if (pWL)
			for (CUIWidgetItor it = pWL->begin(); it != pWL->end(); ++it)
			{
				CUIWidget *w = *it;
				float cx, cy;
				if (w == pAnchor || !PadWidgetCentre(pUI, w, cx, cy))
					continue;
				float sc;
				if (pAnchor)
				{
					float along = nDx ? (cx - ax) * nDx : (cy - ay) * nDy;
					float across = nDx ? fabsf(cy - ay) : fabsf(cx - ax);
					if (along < 4.0f)
						continue;
					sc = along + 2.0f * across;
				}
				else
				{
					// Nothing selected yet: the first button from the top left (DOWN, RIGHT)
					// or from the bottom right (UP, LEFT).
					sc = (nDx + nDy > 0) ? (cy + cx * 0.05f) : ((599.0f - cy) + (799.0f - cx) * 0.05f);
				}
				if (sc < fBest) { fBest = sc; pBest = w; bx = cx; by = cy; }
			}
		if (pBest)
		{
			x = bx; y = by; bMoved = true;
			strncpy(s_pm.szDpad, pBest->GetName().c_str(), sizeof(s_pm.szDpad) - 1);
			s_pm.szDpad[sizeof(s_pm.szDpad) - 1] = 0;
			s_pm.bDpadClickable = true;
			s_pm.nDpadPad = nDpadPad;
			s_pm.nDpadSeq++;
		}
		CoopTrack("pad menu: pad %d D-pad %d,%d -> %s (%.0f,%.0f)", nDpadPad + 1, nDx, nDy, pBest ? pBest->GetName().c_str() : "no button", x, y);
	}

	if (bMoved)
	{
		x = CLAMP(x, 0.0f, 799.0f);
		y = CLAMP(y, 0.0f, 599.0f);
		pUI->SetMouseXY(x, y);
	}
	s_pm.fCursorX = x;
	s_pm.fCursorY = y;
	s_pm.szHover[0] = 0;
	for (CUIWidget *q = pUI->FindWidgetAt(x, y); q; q = q->m_pParent)
		if (PadWidgetClickable(pUI, q))
		{
			strncpy(s_pm.szHover, q->GetName().c_str(), sizeof(s_pm.szHover) - 1);
			s_pm.szHover[sizeof(s_pm.szHover) - 1] = 0;
			break;
		}

	// A = left mouse button (held while A is held), released = click.
	bool bA = (nHeld & COOP_PAD_A) != 0 && !s_pm.bBlockA;
	if (bA && !(nPressed & COOP_PAD_A) && !s_bA)
		bA = false;   // A was already down when the menu came up: not a click
	bDown = bA;
	if (s_bA && !bA)
		bUp = true;
	if (bA && !s_bA)
		CoopTrack("pad menu: A on %s", s_pm.szHover[0] ? s_pm.szHover : "nothing");
	s_bA = bA;
	// B's click on a back/No button: down on one frame, up on the next.
	static int s_nVirt = 0;
	if (s_nVirt == 1)
	{
		bDown = true;
		s_nVirt = 2;
	}
	else if (s_nVirt == 2)
	{
		bDown = false;
		bUp = true;
		s_nVirt = 0;
	}

	if (nPressed & COOP_PAD_B)
	{
		s_pm.nBSeq++;
		s_pm.nBPad = nBPad;
		// The menus have no ESC handler to rely on (a synthetic ESC did nothing in the
		// options page or the quit dialog): B clicks the screen's own back button.
		float fbx = 0, fby = 0;
		CUIWidget *pBack = PadBackTarget(pUI, fbx, fby);
		if (pBack)
		{
			pUI->SetMouseXY(fbx, fby);
			s_pm.fCursorX = fbx; s_pm.fCursorY = fby;
			s_nVirt = 1;
			strncpy(s_pm.szDpad, pBack->GetName().c_str(), sizeof(s_pm.szDpad) - 1);
			CoopTrack("pad menu: pad %d B -> click '%s'", nBPad + 1, pBack->GetName().c_str());
		}
		else
		{
		bEsc = true;
		// A text field with the focus would take ESC itself: hand the focus to a button first.
		CUIWidget *pFoc = pUI->GetFocus();
		if (pFoc && PadClassIs(pFoc, "UIEditBox"))
		{
			CUIWidgetList *pWL = pUI->GetWidgetList();
			if (pWL)
				for (CUIWidgetItor it = pWL->begin(); it != pWL->end(); ++it)
				{
					CUIWidget *w = *it;
					if (w->m_pScreen == pFoc->m_pScreen && PadClassIs(w, "UIButton") && (w->GetFlags() & UIFLAG_CANHAVEFOCUS) && (w->GetFlags() & UIFLAG_VISIBLE))
					{
						pUI->SetFocus(w);
						break;
					}
				}
		}
		CoopTrack("pad menu: pad %d B -> ESC, no back button (focus was %s, now %s)", nBPad + 1, pFoc ? pFoc->GetName().c_str() : "none", pUI->GetFocus() ? pUI->GetFocus()->GetName().c_str() : "none");
		}
	}
	// START of player 1's controller closes the pause menu of a running game
	// (the other players do not open or close it).
	if (IsGameRunning() && m_players[0].nPad >= 0 && m_input.GetPad(m_players[0].nPad).Pressed(COOP_PAD_START))
	{
		CoopTrack("pad menu: START closes the pause menu");
		m_pGame->SendMessage("Switch");
	}
	if (fabsf(wy) > 0.5f)
	{
		// One wheel step per 0.12 s while pushed.
		static float s_fWheel = 0;
		if (fNow - s_fWheel > 0.12f || fNow < s_fWheel)
		{
			s_fWheel = fNow;
			nWheel = wy > 0 ? 1 : -1;
		}
	}
}

//////////////////////////////////////////////////////////////////////
// Self-test coop_selftest=menu (in coop_settings.cfg, with cvar.coop_fakepad=1
// or real pads): runs in whatever menu is up (main menu, or the pause menu of
// a running game), never starts a game and never presses A on a setting: A is
// pressed only on a button called *option* (opens the screen, B goes back)
// and *quit*/*exit* (opens the yes/no dialog, B closes it).
// Steps, one per 0.6 s: stick, D-pad with pad 1 (first press lands on a
// button), D-pad with pad 2, walk to Options, A, B with pad 2, walk to Quit,
// A, B, then (running game only) the A-held leak check.
//////////////////////////////////////////////////////////////////////
static struct SMenuTest
{
	bool  bOn;
	int   nStep;
	float fNext;
	int   nPass, nFail, nSkip;
	int   nSeqD, nSeqB, nSeqS;
	float fX, fY;
	int   nWalk, nTarget, nRetry;
	char  szSig[96];
	int   nPadA, nPadStart, nRound;     // pad holding A / pad pressing START (leak check), round 0 or 1
	bool  bFoundOpt, bFoundQuit;
	bool  bPages;                        // coop_selftest=pages
	int   nItem, nOld, nPress, nPadType;
} s_mt;

static void MenuTestResult(int nKind, const char *szFmt, ...)
{
	char sz[200];
	va_list va;
	va_start(va, szFmt);
	_vsnprintf(sz, sizeof(sz), szFmt, va);
	va_end(va);
	sz[sizeof(sz) - 1] = 0;
	static const char *k[3] = { "PASS", "FAIL", "SKIPPED" };
	if (nKind == 0) s_mt.nPass++; else if (nKind == 1) s_mt.nFail++; else s_mt.nSkip++;
	CoopTrack("SELFTEST %s: %s - %s", s_mt.bPages ? "pages" : "menu", k[nKind], sz);
}

// A short description of what the menu shows: focus screen name and how many
// clickable widgets are on show.
void CCoopManager::MenuSignature(CUISystem *pUI, char *szOut, int nSize)
{
	CUIScreen *pFS = pUI->GetFocusScreen();
	int n = 0;
	CUIWidgetList *pWL = pUI->GetWidgetList();
	if (pWL)
		for (CUIWidgetItor it = pWL->begin(); it != pWL->end(); ++it)
			if ((*it)->m_pScreen && pUI->IsScreenActive((*it)->m_pScreen) && ((*it)->GetFlags() & UIFLAG_VISIBLE) && ((*it)->GetFlags() & UIFLAG_ENABLED) &&
				((*it)->GetClassName() == "UIButton"))
				n++;
	_snprintf(szOut, nSize, "%s/%d", pFS ? pFS->GetName().c_str() : "?", n);
	szOut[nSize - 1] = 0;
}

void CCoopManager::MenuSelfTestStart(bool bPages)
{
	memset(&s_mt, 0, sizeof(s_mt));
	s_mt.bOn = true;
	s_mt.bPages = bPages;
	s_mt.fNext = 0;
	if (bPages)
	{
		CoopTrack("SELFTEST pages: started (game running: %d)", IsGameRunning() ? 1 : 0);
		return;
	}
	CoopTrack("SELFTEST menu: started (menu up: %d, game running: %d)", m_pGame->m_bMenuOverlay ? 1 : 0, IsGameRunning() ? 1 : 0);
}

static bool MenuNameHas(const char *sz, const char *szPart)
{
	char a[64], b[32];
	int i;
	for (i = 0; sz[i] && i < 63; i++) a[i] = (char)tolower((unsigned char)sz[i]);
	a[i] = 0;
	for (i = 0; szPart[i] && i < 31; i++) b[i] = (char)tolower((unsigned char)szPart[i]);
	b[i] = 0;
	return strstr(a, b) != 0;
}

void CCoopManager::MenuSelfTestTick()
{
	if (!s_mt.bOn)
		return;
	float fNow = RealTime(m_pGame);
	if (fNow < s_mt.fNext && fNow > s_mt.fNext - 30.0f)
		return;
	if (s_mt.bPages)
	{
		PagesTestTick();
		return;
	}
	CUISystem *pUI = m_pGame->GetUISystem();
	bool bRun = IsGameRunning();
	if (s_mt.nStep < 10 && (!pUI || !m_pGame->m_bMenuOverlay || m_bMenuOpen))
	{
		MenuTestResult(2, "no game menu is up (open the main menu or the pause menu first)");
		s_mt.nStep = 11;
	}
	// Pads: the first two connected (real or simulated) ones.
	int nP1 = -1, nP2 = -1;
	for (int k = 0; k < COOP_MAX_PADS; k++)
		if (m_input.GetPad(k).connected)
		{
			if (nP1 < 0) nP1 = k; else if (nP2 < 0) nP2 = k;
		}
	if (nP1 < 0)
		nP1 = 0;   // Simulate counts the pad as connected
	if (nP2 < 0)
		nP2 = (nP1 == 1) ? 0 : 1;
	char szNow[96];
	switch (s_mt.nStep)
	{
	case 0:   // stick right
		s_pm.bBlockA = true;
		s_mt.nSeqS = s_pm.nStickSeq;
		s_mt.fX = s_pm.fCursorX; s_mt.fY = s_pm.fCursorY;
		{ float st[4] = { 0.8f, 0, 0, 0 }; m_input.Simulate(nP1, 0, 0.5f, st); }
		s_mt.nStep = 1; s_mt.fNext = fNow + 0.9f;
		break;
	case 1:
		if (s_pm.nStickSeq > s_mt.nSeqS && s_pm.fCursorX > s_mt.fX + 20.0f)
			MenuTestResult(0, "stick moved the cursor %.0f px right", s_pm.fCursorX - s_mt.fX);
		else
			MenuTestResult(1, "stick did not move the cursor (x %.0f -> %.0f, pushes %d)", s_mt.fX, s_pm.fCursorX, s_pm.nStickSeq - s_mt.nSeqS);
		s_mt.nSeqD = s_pm.nDpadSeq;
		m_input.Simulate(nP1, COOP_PAD_DOWN, 0.1f, 0);
		s_mt.nStep = 2; s_mt.fNext = fNow + 0.6f;
		break;
	case 2:
		if (s_pm.nDpadSeq > s_mt.nSeqD && s_pm.bDpadClickable && s_pm.nDpadPad == nP1)
			MenuTestResult(0, "pad %d D-pad DOWN landed on button '%s'", nP1 + 1, s_pm.szDpad);
		else
			MenuTestResult(1, "pad %d D-pad DOWN did not land on a button", nP1 + 1);
		s_mt.nSeqD = s_pm.nDpadSeq;
		s_mt.nRetry = 0;
		m_input.Simulate(nP2, COOP_PAD_UP, 0.1f, 0);   // pad 1 may sit on the last button: pad 2 tries UP, then DOWN
		s_mt.nStep = 3; s_mt.fNext = fNow + 0.6f;
		break;
	case 3:
		if (!(s_pm.nDpadSeq > s_mt.nSeqD && s_pm.nDpadPad == nP2) && s_mt.nRetry == 0)
		{
			s_mt.nRetry = 1;
			m_input.Simulate(nP2, COOP_PAD_DOWN, 0.1f, 0);
			s_mt.fNext = fNow + 0.6f;
			break;
		}
		if (s_pm.nDpadSeq > s_mt.nSeqD && s_pm.nDpadPad == nP2)
			MenuTestResult(0, "pad %d steers the open menu (D-pad -> '%s')", nP2 + 1, s_pm.szDpad);
		else
			MenuTestResult(1, "pad %d D-pad did not move the menu", nP2 + 1);
		s_mt.nWalk = 0; s_mt.nTarget = 0;
		s_mt.nStep = 4; s_mt.fNext = fNow;
		break;
	case 4:   // walk to a button called *option* (target 0) or *quit*/*exit* (target 1)
	{
		bool bOpt = (s_mt.nTarget == 0);
		bool bHit = s_pm.szDpad[0] && (bOpt ? MenuNameHas(s_pm.szDpad, "option") : (MenuNameHas(s_pm.szDpad, "quit") || MenuNameHas(s_pm.szDpad, "exit")));
		if (bHit && s_pm.szHover[0] && strcmp(s_pm.szHover, s_pm.szDpad) == 0)
		{
			MenuSignature(pUI, s_mt.szSig, sizeof(s_mt.szSig));
			s_pm.bBlockA = false;
			m_input.Simulate(nP1, COOP_PAD_A, 0.15f, 0);
			s_mt.nStep = 5; s_mt.fNext = fNow + 1.3f;
			break;
		}
		if (s_mt.nWalk >= 24)
		{
			if (bOpt && bRun)
				CoopTrack("SELFTEST menu: note - the pause menu has no Options button (hidden by the mod), skipped");
			else
				MenuTestResult(2, "no button called %s reached with the D-pad (last '%s')", bOpt ? "option" : "quit/exit", s_pm.szDpad);
			s_mt.nStep = bOpt ? 3 : 10;
			if (bOpt) { s_mt.nWalk = 0; s_mt.nTarget = 1; s_mt.nStep = 4; }
			s_mt.fNext = fNow;
			break;
		}
		m_input.Simulate(nP1, s_mt.nWalk < 12 ? COOP_PAD_DOWN : COOP_PAD_UP, 0.1f, 0);
		s_mt.nWalk++;
		s_mt.fNext = fNow + 0.4f;
		break;
	}
	case 5:   // after A: the screen changed; then B with the other pad
		MenuSignature(pUI, szNow, sizeof(szNow));
		if (strcmp(szNow, s_mt.szSig) != 0)
			MenuTestResult(0, "A on '%s' opened %s ('%s' -> '%s')", s_pm.szDpad, s_mt.nTarget ? "the quit dialog" : "the options", s_mt.szSig, szNow);
		else
			MenuTestResult(1, "A on '%s' changed nothing ('%s')", s_pm.szDpad, szNow);
		s_pm.bBlockA = true;
		m_input.Simulate(nP2, COOP_PAD_B, 0.1f, 0);
		s_mt.nStep = 6; s_mt.fNext = fNow + 1.3f;
		break;
	case 6:   // after B: back where it was
		MenuSignature(pUI, szNow, sizeof(szNow));
		if (strcmp(szNow, s_mt.szSig) == 0)
		{
			MenuTestResult(0, "B (pad %d) went back from %s ('%s')", nP2 + 1, s_mt.nTarget ? "the quit dialog" : "the options", szNow);
			if (s_mt.nTarget == 0)
			{
				s_mt.nWalk = 0; s_mt.nTarget = 1; s_mt.nStep = 4;
			}
			else
				s_mt.nStep = 10;
		}
		else
		{
			MenuTestResult(1, "B did not go back from %s (now '%s', was '%s')", s_mt.nTarget ? "the quit dialog" : "the options", szNow, s_mt.szSig);
			m_input.Simulate(nP2, COOP_PAD_B, 0.1f, 0);   // once more, to leave the screen for the rest
			s_mt.nStep = 10;
			s_mt.fNext = fNow + 1.0f;
			break;
		}
		s_mt.fNext = fNow;
		break;
	case 10:   // leak check, only with a running game and its pause menu up
		if (!bRun || !m_pGame->m_bMenuOverlay)
		{
			MenuTestResult(2, "held-A leak check needs the pause menu of a running game");
			s_mt.nStep = 11; s_mt.fNext = fNow;
			break;
		}
		s_mt.nPadStart = (m_players[0].nPad >= 0) ? m_players[0].nPad : nP1;
		s_mt.nPadA = s_mt.nRound == 0 ? s_mt.nPadStart : ((s_mt.nPadStart == nP2) ? nP1 : nP2);   // round 1: another pad holds A
		s_pm.bBlockA = true;
		m_input.Simulate(s_mt.nPadA, COOP_PAD_A, 1.6f, 0);
		s_mt.nStep = 12; s_mt.fNext = fNow + 0.3f;
		break;
	case 12:   // START closes the menu while A is still held
		// A must stay down without a gap: the START press is 0.2 s long, A alone follows at 0.1 s
		m_input.Simulate(s_mt.nPadStart, s_mt.nPadA == s_mt.nPadStart ? (COOP_PAD_A | COOP_PAD_START) : COOP_PAD_START, 0.2f, 0);
		s_mt.nStep = 13; s_mt.fNext = fNow + 0.1f;
		break;
	case 13:
		if (s_mt.nPadA == s_mt.nPadStart)
			m_input.Simulate(s_mt.nPadA, COOP_PAD_A, 1.1f, 0);
		s_mt.nStep = 14; s_mt.fNext = fNow + 0.6f;
		break;
	case 14:   // menu closed, A still down: the game must not see it
		if (!m_pGame->m_bMenuOverlay && (m_nPadSwallow[s_mt.nPadA] & COOP_PAD_A) && m_input.GetPad(s_mt.nPadA).Held(COOP_PAD_A))
			MenuTestResult(0, "menu closed with A held (pad %d, START on pad %d): A stays hidden from the game", s_mt.nPadA + 1, s_mt.nPadStart + 1);
		else
			MenuTestResult(1, "after closing with A held: menu up %d, hidden %d, A held %d", m_pGame->m_bMenuOverlay ? 1 : 0,
				(m_nPadSwallow[s_mt.nPadA] & COOP_PAD_A) ? 1 : 0, m_input.GetPad(s_mt.nPadA).Held(COOP_PAD_A) ? 1 : 0);
		s_mt.nStep = 15; s_mt.fNext = fNow + 1.4f;
		break;
	case 15:   // A let go: visible again
		if (!(m_nPadSwallow[s_mt.nPadA] & COOP_PAD_A))
			MenuTestResult(0, "A works for the game again once it is let go");
		else
			MenuTestResult(1, "A is still hidden from the game after it was let go");
		if (s_mt.nRound == 0)
		{
			s_mt.nRound = 1;
			m_pGame->SendMessage("Switch");   // open the pause menu again for the second pad
			s_mt.nStep = 10; s_mt.fNext = fNow + 1.5f;
		}
		else
		{
			s_mt.nStep = 11; s_mt.fNext = fNow;
		}
		break;
	case 11:
	default:
		s_pm.bBlockA = false;
		CoopTrack("SELFTEST menu: DONE - %d PASS, %d FAIL, %d SKIPPED", s_mt.nPass, s_mt.nFail, s_mt.nSkip);
		s_mt.bOn = false;
		break;
	}
}

//////////////////////////////////////////////////////////////////////
// Self-test coop_selftest=pages: every item of the co-op screen with player 1's
// controller (simulated presses through the normal input), in the main menu or
// in a game. Each option is walked to with the D-pad, pressed with A until it has
// its old value again; NEW GAME, LOAD and the close buttons are only walked to.
// Ends with B, so nothing is saved.
//////////////////////////////////////////////////////////////////////
static const struct { int nButton; const char *szName; bool bPress; } s_pageItems[] =
{
	{ MENU_BTN_DIFFICULTY, "DIFFICULTY", true }, { MENU_BTN_AUTOBALANCE, "AI AUTO-BALANCE", true }, { MENU_BTN_ENEMY, "ENEMY HEALTH", true },
	{ MENU_BTN_FRIENDLY, "FRIENDLY FIRE", true }, { MENU_BTN_CHEATS, "TEST CHEATS", true }, { MENU_BTN_RESPAWN, "BLED-OUT RESPAWN", true },
	{ MENU_BTN_MARKERS, "PLAYER MARKERS", true }, { MENU_BTN_TEXT, "CO-OP TEXT", true }, { MENU_BTN_AMMO, "AMMO PICKUPS", true }, { MENU_BTN_HEALTH, "HEALTH PACKS", true }, { MENU_BTN_LEVEL, "LEVEL >", true }, { MENU_BTN_LEVEL_PREV, "LEVEL <", false },
	{ MENU_BTN_SAVE, "SAVE >", true }, { MENU_BTN_SAVE_PREV, "SAVE <", false }, { MENU_BTN_LOAD, "LOAD CO-OP SAVE", false },
	{ MENU_BTN_START, "NEW CO-OP GAME", false }, { MENU_BTN_GAME_BACK, "BACK", false }, { MENU_BTN_GAME_CLOSE, "CLOSE", false }
};

void CCoopManager::PagesTestTick()
{
	float fNow = RealTime(m_pGame);
	const int nItems = sizeof(s_pageItems) / sizeof(s_pageItems[0]);
	if (s_mt.nStep > 0 && s_mt.nStep < 50 && !m_bMenuOpen)
	{
		MenuTestResult(1, "the co-op screen closed by itself (step %d)", s_mt.nStep);
		s_mt.nStep = 50;
	}
	int nPad = CLAMP(m_menuPads[0], 0, COOP_MAX_PADS - 1);
	s_mt.fNext = fNow + 0.4f;
	switch (s_mt.nStep)
	{
	case 0:
		if (!m_bMenuOpen)
			OpenMenu();
		if (!m_bMenuOpen)
		{
			MenuTestResult(2, "the co-op screen could not be opened now");
			s_mt.nStep = 50;
			break;
		}
		if (m_menuPads[0] < 0)
			MenuPlacePad(0, 0);
		nPad = CLAMP(m_menuPads[0], 0, COOP_MAX_PADS - 1);
		s_mt.nPadType = coop_padtype[0] ? coop_padtype[0]->GetIVal() : -1;
		s_mt.nOld = m_menuSkin[0];
		m_input.Simulate(nPad, COOP_PAD_RIGHT, 0.1f, 0);
		s_mt.nStep = 1;
		break;
	case 1:
		MenuTestResult(m_menuSkin[0] != s_mt.nOld ? 0 : 1, "players page, D-pad RIGHT: skin %d -> %d", s_mt.nOld, m_menuSkin[0]);
		m_input.Simulate(nPad, COOP_PAD_LEFT, 0.1f, 0);
		s_mt.nStep = 2;
		break;
	case 2:
		s_mt.nOld = m_nMenuCount;
		m_input.Simulate(nPad, COOP_PAD_BACK, 0.1f, 0);
		s_mt.nStep = 3;
		break;
	case 3:
		MenuTestResult(m_nMenuCount == s_mt.nOld % COOP_MAX_PLAYERS + 1 ? 0 : 1, "players page, BACK: %d -> %d players", s_mt.nOld, m_nMenuCount);
		MenuSetCount(s_mt.nOld);
		m_input.Simulate(nPad, COOP_PAD_RB, 0.1f, 0);
		s_mt.nStep = 4;
		break;
	case 4:
		MenuTestResult(m_nMenuPage == PAGE_SETTINGS ? 0 : 1, "RB: players settings (page %d)", m_nMenuPage);
		s_mt.nOld = m_menuLook[0];
		m_input.Simulate(nPad, m_menuLook[0] >= 400 ? COOP_PAD_DOWN : COOP_PAD_UP, 0.1f, 0);
		s_mt.nStep = 5;
		break;
	case 5:
		MenuTestResult(m_menuLook[0] != s_mt.nOld ? 0 : 1, "look speed %d -> %d", s_mt.nOld, m_menuLook[0]);
		s_mt.nOld = m_menuInvert[0];
		m_input.Simulate(nPad, COOP_PAD_RTHUMB, 0.1f, 0);
		s_mt.nStep = 6;
		break;
	case 6:
		MenuTestResult(m_menuInvert[0] != s_mt.nOld ? 0 : 1, "R3: invert look %d -> %d", s_mt.nOld, m_menuInvert[0]);
		s_mt.nOld = m_menuRumble[0];
		m_input.Simulate(nPad, COOP_PAD_LTHUMB, 0.1f, 0);
		s_mt.nStep = 7;
		break;
	case 7:
		MenuTestResult(m_menuRumble[0] != s_mt.nOld ? 0 : 1, "L3: rumble %d -> %d", s_mt.nOld, m_menuRumble[0]);
		m_input.Simulate(nPad, COOP_PAD_RB, 0.1f, 0);
		s_mt.nStep = 8;
		break;
	case 8:
		MenuTestResult(m_nMenuPage == PAGE_CONTROLS ? 0 : 1, "RB: controls (page %d)", m_nMenuPage);
		s_mt.nPress = 0;
		s_mt.nItem = 0;
		s_mt.nOld = m_ctlRow[0];
		m_input.Simulate(nPad, COOP_PAD_DOWN, 0.1f, 0);
		s_mt.nStep = 9;
		break;
	case 9:   // every action row once around
		if (m_ctlRow[0] == (s_mt.nOld + 1) % COOP_ACT_COUNT)
			s_mt.nItem++;
		s_mt.nOld = m_ctlRow[0];
		if (++s_mt.nPress < COOP_ACT_COUNT)
		{
			m_input.Simulate(nPad, COOP_PAD_DOWN, 0.1f, 0);
			break;
		}
		MenuTestResult(s_mt.nItem == COOP_ACT_COUNT ? 0 : 1, "controls page: %d of %d actions reached with the D-pad", s_mt.nItem, (int)COOP_ACT_COUNT);
		s_mt.nOld = m_menuPadType[0];
		m_input.Simulate(nPad, COOP_PAD_RB, 0.1f, 0);
		s_mt.nStep = 10;
		break;
	case 10:
		MenuTestResult(m_menuPadType[0] != s_mt.nOld ? 0 : 1, "controls page, RB: pad picture %d -> %d", s_mt.nOld, m_menuPadType[0]);
		m_input.Simulate(nPad, COOP_PAD_LB, 0.1f, 0);
		s_mt.nStep = 11;
		break;
	case 11:
		m_input.Simulate(nPad, COOP_PAD_B, 0.1f, 0);
		s_mt.nStep = 12;
		break;
	case 12:
		MenuTestResult(m_nMenuPage == PAGE_SETTINGS ? 0 : 1, "B: back from the controls (page %d)", m_nMenuPage);
		m_input.Simulate(nPad, COOP_PAD_LB, 0.1f, 0);
		s_mt.nStep = 13;
		break;
	case 13:
		MenuTestResult(m_nMenuPage == PAGE_PLAYERS ? 0 : 1, "LB: back to the players (page %d)", m_nMenuPage);
		m_input.Simulate(nPad, COOP_PAD_LB, 0.1f, 0);
		s_mt.nStep = 45;
		break;
	case 45:
		MenuTestResult(m_nMenuPage == PAGE_CONTROLS ? 0 : 1, "LB: players controls from the players page (page %d)", m_nMenuPage);
		m_input.Simulate(nPad, COOP_PAD_B, 0.1f, 0);
		s_mt.nStep = 46;
		break;
	case 46:
		MenuTestResult(m_nMenuPage == PAGE_PLAYERS ? 0 : 1, "B: back to the players page (page %d)", m_nMenuPage);
		m_input.Simulate(nPad, COOP_PAD_START, 0.1f, 0);
		s_mt.nStep = 14;
		break;
	case 14:
		MenuTestResult(m_nMenuPage == PAGE_GAME ? 0 : 1, "START: co-op game page (page %d)", m_nMenuPage);
		if (m_nMenuPage != PAGE_GAME)
		{
			s_mt.nStep = 40;
			break;
		}
		s_mt.nItem = 0;
		s_mt.nWalk = 0;
		s_mt.nPress = 0;
		s_mt.nStep = 15;
		s_mt.fNext = fNow;
		break;
	case 15:   // walk to the item: the shortest way over the buttons
	{
		int nTo = s_pageItems[s_mt.nItem].nButton;
		if (m_nGameSel == nTo)
		{
			int *pVal = s_pageItems[s_mt.nItem].bPress ? MenuOptionValue(nTo) : 0;
			bool bEmpty = (nTo == MENU_BTN_SAVE && m_saves.size() < 2) || (nTo == MENU_BTN_LEVEL && m_levels.size() < 2);
			if (!pVal || bEmpty)
			{
				MenuTestResult(0, "%s reached in %d presses%s", s_pageItems[s_mt.nItem].szName, s_mt.nWalk, bEmpty ? ", nothing to choose from" : "");
				s_mt.nStep = 17;
				s_mt.fNext = fNow;
				break;
			}
			s_mt.nOld = *pVal;
			s_mt.nPress = 1;
			m_input.Simulate(nPad, COOP_PAD_A, 0.1f, 0);
			s_mt.nStep = 16;
			break;
		}
		static const int s_dx[4] = { 1, -1, 0, 0 }, s_dy[4] = { 0, 0, 1, -1 };
		static const unsigned int s_btn[4] = { COOP_PAD_RIGHT, COOP_PAD_LEFT, COOP_PAD_DOWN, COOP_PAD_UP };
		int nFirst[MENU_BTN_COUNT];
		std::vector<int> queue;
		for (int i = 0; i < MENU_BTN_COUNT; i++)
			nFirst[i] = -1;
		int nFrom = m_nGameSel >= 0 ? m_nGameSel : (int)MENU_BTN_DIFFICULTY;
		queue.push_back(nFrom);
		for (size_t q = 0; q < queue.size() && nFirst[nTo] < 0; q++)
			for (int d = 0; d < 4; d++)
			{
				int n = MenuGameNext(queue[q], s_dx[d], s_dy[d]);
				if (n < 0 || n == nFrom || nFirst[n] >= 0)
					continue;
				nFirst[n] = queue[q] == nFrom ? d : nFirst[queue[q]];
				queue.push_back(n);
			}
		if (nFirst[nTo] < 0 || s_mt.nWalk > 20)
		{
			MenuTestResult(1, "%s cannot be reached with the D-pad (%s)", s_pageItems[s_mt.nItem].szName, nFirst[nTo] < 0 ? "no way there" : "the presses do not move");
			s_mt.nStep = 17;
			s_mt.fNext = fNow;
			break;
		}
		m_input.Simulate(nPad, s_btn[nFirst[nTo]], 0.1f, 0);
		s_mt.nWalk++;
		break;
	}
	case 16:   // pressed: another value each time, back to the old one in the end
	{
		int nTo = s_pageItems[s_mt.nItem].nButton;
		int nVal = *MenuOptionValue(nTo);
		if (s_mt.nPress == 1 && nVal == s_mt.nOld)
			MenuTestResult(1, "%s: A changes nothing (stays %d)", s_pageItems[s_mt.nItem].szName, nVal);
		else if (nVal != s_mt.nOld && s_mt.nPress < 40 && nTo != MENU_BTN_LEVEL && nTo != MENU_BTN_SAVE)
		{
			s_mt.nPress++;
			m_input.Simulate(nPad, COOP_PAD_A, 0.1f, 0);
			break;
		}
		else
			MenuTestResult(0, "%s reached in %d presses, A: %d other value(s)", s_pageItems[s_mt.nItem].szName, s_mt.nWalk, nVal != s_mt.nOld ? s_mt.nPress : s_mt.nPress - 1);
		*MenuOptionValue(nTo) = s_mt.nOld;   // (the picked level is kept even when the screen is cancelled)
		s_mt.nStep = 17;
		s_mt.fNext = fNow;
		break;
	}
	case 17:
		s_mt.nWalk = 0;
		s_mt.fNext = fNow;
		s_mt.nStep = ++s_mt.nItem < nItems ? 15 : 40;
		break;
	case 40:   // out again without saving
		m_input.Simulate(nPad, COOP_PAD_B, 0.1f, 0);
		s_mt.nStep = 41;
		break;
	case 41:
		if (m_nMenuPage != PAGE_PLAYERS)
			MenuTestResult(1, "B does not go back to the players (page %d)", m_nMenuPage);
		CloseMenu(false);
		s_mt.nStep = 50;
		break;
	default:
		if (m_bMenuOpen)
			CloseMenu(false);
		// (the controls page applies the picture at once)
		if (s_mt.nItem && coop_padtype[0] && coop_padtype[0]->GetIVal() != s_mt.nPadType)
		{
			coop_padtype[0]->Set(s_mt.nPadType);
			SaveCoopSettings();
		}
		CoopTrack("SELFTEST pages: DONE - %d PASS, %d FAIL, %d SKIPPED", s_mt.nPass, s_mt.nFail, s_mt.nSkip);
		s_mt.bOn = false;
		break;
	}
}

#endif // FC_LOCAL_COOP
