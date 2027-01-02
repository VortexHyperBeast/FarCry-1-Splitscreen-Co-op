//////////////////////////////////////////////////////////////////////
// Far Cry co-op: the ONLINE CO-OP screen.
//
// Its own page of the co-op screen (so the game, the game's menu and the
// controllers' menu cursor are held off as for SPLITSCREEN CO-OP):
//   left  - host: level, difficulty, HOST GAME, this PC's addresses
//   right - join: the host's IP address (keyboard, mouse or controller), JOIN
//   below - what is going on: connecting, why it failed, who is in
// The network itself is CoopOnline.cpp; this screen only drives it
// (coop_online_join) and shows CoopNetGetStatus().
//
// Tester: coop_online_menu 1 opens the screen.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopOnline.h"
#include "Game.h"
#include <IRenderer.h>
#include <IInput.h>
#include <windows.h>

void CoopTrack(const char *szFormat, ...);

enum { NET_IDLE = 0, NET_HOSTING, NET_CONNECTING, NET_JOINED, NET_WAITING };

enum
{
	ON_LEVEL_PREV = 0, ON_LEVEL, ON_DIFFICULTY, ON_HOST,
	ON_KEY_1,                     // 12 keys: 1-9, ".", 0, delete
	ON_KEY_DEL = ON_KEY_1 + 11,
	ON_JOIN,                      // JOIN, or CANCEL / LEAVE while there is a connection
	ON_BACK,
	ON_CONTINUE,                  // a co-op save, open to others
	ON_SAVE_NEXT,
	ON_SKIN_PREV,                 // this PC's player, also during a game
	ON_SKIN,
	ON_NAME,                      // this PC's player: name and profile
	ON_CHAT,                      // the chat settings page (CoopChatMenu.cpp)
	ON_BORDERLESS,                // only in fullscreen: a borderless window instead
	ON_COUNT
};

static const float s_rc[ON_COUNT][4] =
{
	{  40,  90,  30, 30 }, {  74,  90, 306, 30 }, {  40, 284, 340, 30 }, {  40, 322, 340, 40 },
	{ 420, 128, 110, 34 }, { 535, 128, 110, 34 }, { 650, 128, 110, 34 },
	{ 420, 168, 110, 34 }, { 535, 168, 110, 34 }, { 650, 168, 110, 34 },
	{ 420, 208, 110, 34 }, { 535, 208, 110, 34 }, { 650, 208, 110, 34 },
	{ 420, 248, 110, 34 }, { 535, 248, 110, 34 }, { 650, 248, 110, 34 },
	{ 420, 322, 340, 40 }, { 325, 540, 150, 36 },
	{  40, 368, 304, 30 }, { 350, 368,  30, 30 },
	{  40, 540,  30, 36 }, {  74, 540, 236, 36 }, { 490, 540, 270, 36 },
	{ 420, 286, 340, 32 },
	{  40, 510, 720, 24 },
};
static const char *s_keys[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", ".", "0", "DEL" };
static const char *s_difficulty[5] = { "EASY", "MEDIUM", "CHALLENGING", "VETERAN", "REALISTIC" };

static struct SOnlineMenu
{
	string szIP;
	string szSaved;              // coop_online_ip as last seen
	string szMessage;            // of this screen itself ("type the address first")
	string szSeenReason;         // the failure already shown
	string szAddresses;
	int    nSel;
	int    nDifficulty;
	bool   bStick;
	// the banner over the game
	int    nLastState, nLastPlayers;
	float  fBannerUntil;
	string szBanner;
	SOnlineMenu() : nSel(ON_HOST), nDifficulty(1), bStick(false), nLastState(0), nLastPlayers(0), fBannerUntil(0) {}
} s_on;

// In fullscreen ALT+TAB takes the screen away and the engine stands still until it is back,
// online for everybody. The page then has a button for a borderless window.
static bool IsFullscreen()
{
	ICVar *pFull = GetISystem()->GetIConsole()->GetCVar("r_Fullscreen");
	return pFull && pFull->GetIVal() != 0;
}

static bool ItemThere(int i)
{
	return i != ON_BORDERLESS || IsFullscreen();
}

static float UiNow(CXGame *pGame)
{
	return pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
}

// This PC's IPv4 addresses, for the player who hosts to tell the others.
// (winsock is asked at run time: nothing new to link.)
static string LocalAddresses()
{
	struct SHost { char *h_name; char **h_aliases; short h_addrtype; short h_length; char **h_addr_list; };
	typedef int (__stdcall *PFN_GetHostName)(char *, int);
	typedef SHost *(__stdcall *PFN_GetHostByName)(const char *);
	HMODULE h = LoadLibraryA("ws2_32.dll");
	if (!h)
		return "";
	PFN_GetHostName pName = (PFN_GetHostName)GetProcAddress(h, "gethostname");
	PFN_GetHostByName pByName = (PFN_GetHostByName)GetProcAddress(h, "gethostbyname");
	char szName[256] = "";
	string sz;
	SHost *pHost = (pName && pByName && pName(szName, sizeof(szName)) == 0) ? pByName(szName) : 0;
	int n = 0;
	for (int i = 0; pHost && pHost->h_length == 4 && pHost->h_addr_list[i] && n < 3; i++)
	{
		const unsigned char *a = (const unsigned char *)pHost->h_addr_list[i];
		if (a[0] == 127 || (a[0] == 169 && a[1] == 254))
			continue;
		char szOne[32];
		_snprintf(szOne, sizeof(szOne), "%s%d.%d.%d.%d", n ? "     " : "", a[0], a[1], a[2], a[3]);
		sz += szOne;
		n++;
	}
	return sz;
}

string CoopNetAddresses() { return LocalAddresses(); }

static bool ValidIP(const string &sz)
{
	int a, b, c, d;
	char cEnd;
	return sscanf(sz.c_str(), "%d.%d.%d.%d%c", &a, &b, &c, &d, &cEnd) == 4 &&
		a >= 0 && a < 256 && b >= 0 && b < 256 && c >= 0 && c < 256 && d >= 0 && d < 256;
}

// What a player reads for the network's reason.
static const char *ReasonText(const char *szReason)
{
	if (!szReason[0] || strcmp(szReason, "left") == 0)
		return "";
	if (strstr(szReason, "CoopFull"))
		return "That game is full: four players are in.";
	if (strstr(szReason, "CoopVersion") || strstr(szReason, "VersionError"))
		return "The two PCs have different versions of the mod.";
	if (strstr(szReason, "CoopLeft"))
		return "You were taken out of the game.";
	if (strstr(szReason, "Kicked"))
		return "The host removed you from the game.";
	if (strstr(szReason, "ServerShutdown") || strstr(szReason, "CoopOver"))
		return "The host ended the game.";
	if (strstr(szReason, "no answer"))
		return "No answer. Check the address and that the host's game is running.";
	return "The connection to the host was lost.";
}

static const char *s_szNoBody = "Connected. The host's game takes you in as soon as it can (cutscene, everybody down).";

static void StatusLine(const SCoopNetStatus &st, const string &szIP, char *sz, int nSize)
{
	sz[0] = 0;
	if (st.nState == NET_HOSTING && CoopNetOddPort() && !st.nPlayers)
		_snprintf(sz, nSize, "Hosting, but another game on this PC uses the usual port: others may not find this one.");
	else if (st.nState == NET_HOSTING)
		_snprintf(sz, nSize, st.nPlayers == 1 ? "Hosting. 1 player from another PC is in." : "Hosting. %d players from other PCs are in.", st.nPlayers);
	else if (st.bNoBody)
		_snprintf(sz, nSize, "%s", s_szNoBody);
	else if (st.nState == NET_CONNECTING)
		_snprintf(sz, nSize, "Connecting to %s ...  (try %d)", szIP.c_str(), st.nTries > 0 ? st.nTries : 1);
	else if (st.nState == NET_JOINED)
		_snprintf(sz, nSize, "Connected to %s.", szIP.c_str());
	else if (st.nState == NET_WAITING)
		_snprintf(sz, nSize, "Waiting for the host. You are back in the game by yourself when it goes on.");
	else
		_snprintf(sz, nSize, "%s", ReasonText(st.szReason));
	sz[nSize - 1] = 0;
}

void CCoopManager::OnlineMenuOpen()
{
	if (m_bMenuOpen || !coop_enable->GetIVal() || m_pGame->IsLoadingLevelFromFile())
		return;
	m_bMenuOpen = true;
	m_nMenuOpenFrame = m_nFrame;
	m_nMenuPage = PAGE_ONLINE;
	m_nDragPad = -1;
	m_bCountListOpen = false;
	ScanLevels();
	ScanCoopSaves();
	m_menuSkin[0] = FindSkin(coop_model[0] ? coop_model[0]->GetString() : "");
	s_on.szMessage = "";
	s_on.nDifficulty = CLAMP(coop_difficulty->GetIVal(), 0, 4);
	s_on.szAddresses = LocalAddresses();
	s_on.nSel = s_on.szIP.empty() ? ON_HOST : ON_JOIN;
	s_on.bStick = true;
	CoopTrack("online screen opened");
}

// The skin shown on the page becomes this player's: in a running game it shows at once.
void CCoopManager::OnlineSkinCommit()
{
	if (!coop_model[0] || m_menuSkin[0] < 0 || stricmp(coop_model[0]->GetString(), CoopSkinModel(m_menuSkin[0])) == 0)
		return;
	coop_model[0]->Set(CoopSkinModel(m_menuSkin[0]));
	SaveCoopSettings();
	CoopTrack("online screen: skin %s", CoopSkinName(m_menuSkin[0]));
}

void CCoopManager::OnlineMenuClose()
{
	ChatMenuClose();
	OnlineSkinCommit();
	m_bMenuOpen = false;
	m_nMenuPage = 0;
	m_nMenuCloseFrame = m_nFrame;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		m_players[i].fBackHeld = 0;
}

void CCoopManager::OnlineMenuPress(int nItem)
{
	SCoopNetStatus st;
	CoopNetGetStatus(st);
	bool bGame = m_pGame->m_pServer || m_pGame->m_pClient;
	IConsole *pConsole = m_pGame->GetSystem()->GetIConsole();
	s_on.szMessage = "";
	if (nItem >= ON_KEY_1 && nItem <= ON_KEY_DEL)
	{
		if (st.nState != NET_IDLE || bGame)
			return;
		if (nItem == ON_KEY_DEL)
		{
			if (!s_on.szIP.empty())
				s_on.szIP = s_on.szIP.substr(0, s_on.szIP.size() - 1);
		}
		else if (s_on.szIP.size() < 15)
			s_on.szIP += s_keys[nItem - ON_KEY_1];
		return;
	}
	switch (nItem)
	{
	case ON_LEVEL_PREV:
	case ON_LEVEL:
		if (!m_levels.empty() && !bGame)
			m_nMenuLevel = (m_nMenuLevel + (nItem == ON_LEVEL ? 1 : (int)m_levels.size() - 1)) % (int)m_levels.size();
		break;
	case ON_DIFFICULTY:
		if (!bGame)
			s_on.nDifficulty = (s_on.nDifficulty + 1) % 5;
		break;
	case ON_HOST:
		if (bGame || st.nState != NET_IDLE || m_levels.empty())
		{
			s_on.szMessage = st.nState == NET_HOSTING ? "You are hosting already." : "Go to the main menu first.";
			break;
		}
		{
			string szLevel = m_levels[m_nMenuLevel];
			OnlineMenuClose();
			if (coop_level)
				coop_level->Set(szLevel.c_str());
			coop_difficulty->Set(s_on.nDifficulty);
			SaveCoopSettings();
			ICVar *pOnline = pConsole->GetCVar("coop_online");
			if (pOnline)
				pOnline->Set(1);
			char szCode[256];
			_snprintf(szCode, sizeof(szCode),
				"UI:TerminateGame();"
				"if (UI.PageCampaign and UI.PageCampaign.SetAIDifficulty) then UI.PageCampaign:SetAIDifficulty(%d); else setglobal(\"game_DifficultyLevel\", %d); end;",
				s_on.nDifficulty, s_on.nDifficulty);
			szCode[sizeof(szCode) - 1] = 0;
			RunScript(szCode);
			CoopTrack("online screen: hosting %s, difficulty %d", szLevel.c_str(), s_on.nDifficulty);
			StartOnlineLevel(szLevel.c_str());
		}
		break;
	case ON_JOIN:
		{
			ICVar *pJoin = pConsole->GetCVar("coop_online_join");
			if (!pJoin)
				break;
			if (st.nState == NET_CONNECTING || st.nState == NET_JOINED || st.nState == NET_WAITING)
			{
				CoopTrack("online screen: leave");
				pJoin->Set("leave");
				break;
			}
			if (bGame)
				s_on.szMessage = "Go to the main menu first.";
			else if (!ValidIP(s_on.szIP))
				s_on.szMessage = "Type the host's IP address first, like 192.168.1.20";
			else
			{
				ICVar *pIP = pConsole->GetCVar("coop_online_ip");
				if (pIP)
					pIP->Set(s_on.szIP.c_str());
				SaveCoopSettings();
				s_on.szSeenReason = "";
				OnlineSkinCommit();      // (told to the host while joining)
				CoopTrack("online screen: join %s", s_on.szIP.c_str());
				pJoin->Set(s_on.szIP.c_str());
			}
		}
		break;
	case ON_SKIN_PREV:
	case ON_SKIN:
		m_menuSkin[0] = m_menuSkin[0] < 0 ? 0 : (m_menuSkin[0] + (nItem == ON_SKIN ? 1 : CoopSkinCount() - 1)) % CoopSkinCount();
		break;
	case ON_NAME:
		OpenProfilesPage(PAGE_ONLINE);
		break;
	case ON_SAVE_NEXT:
		if (!m_saves.empty())
			m_nMenuSave = (m_nMenuSave + 1) % (int)m_saves.size();
		break;
	case ON_CONTINUE:
		if (bGame || st.nState != NET_IDLE || m_saves.empty())
		{
			s_on.szMessage = m_saves.empty() ? "There is no co-op save yet." : st.nState == NET_HOSTING ? "You are hosting already." : "Go to the main menu first.";
			break;
		}
		{
			string szSave = m_saves[m_nMenuSave].szFile;
			OnlineMenuClose();
			ICVar *pOnline = pConsole->GetCVar("coop_online");
			if (pOnline)
				pOnline->Set(1);
			CoopTrack("online screen: going on with the save %s", szSave.c_str());
			LoadCheckpoint(szSave.c_str());
		}
		break;
	case ON_CHAT:
		ChatMenuOpen();
		break;
	case ON_BORDERLESS:
		// (the picture's size stays: a change would load the whole menu again)
		if (IsFullscreen())
		{
			coop_borderless->Set(1);
			pConsole->GetCVar("r_Fullscreen")->Set(0);
			CoopTrack("online screen: borderless window instead of fullscreen");
			s_on.szMessage = "Borderless window. OPTIONS, VIDEO, DISPLAY MODE changes it back.";
			s_on.nSel = ON_BACK;
		}
		break;
	case ON_BACK:
		OnlineMenuClose();
		break;
	}
}

// The button a D-pad press goes to: the nearest one that way.
static int NextItem(int nFrom, int nDx, int nDy)
{
	float ax = s_rc[nFrom][0] + s_rc[nFrom][2] * 0.5f, ay = s_rc[nFrom][1] + s_rc[nFrom][3] * 0.5f;
	int nBest = nFrom;
	float fBest = 1e9f;
	for (int i = 0; i < ON_COUNT; i++)
	{
		if (!ItemThere(i))
			continue;
		float dx = s_rc[i][0] + s_rc[i][2] * 0.5f - ax, dy = s_rc[i][1] + s_rc[i][3] * 0.5f - ay;
		float fAlong = dx * nDx + dy * nDy;
		float fAside = fabsf(dx * nDy) + fabsf(dy * nDx);
		if (i == nFrom || fAlong < 5.0f)
			continue;
		float f = fAlong + fAside * 2.0f;
		if (f < fBest)
		{
			fBest = f;
			nBest = i;
		}
	}
	return nBest;
}

void CCoopManager::OnlineMenuUpdate()
{
	ISystem *pSystem = m_pGame->GetSystem();
	IInput *pInput = pSystem->GetIInput();

	if (m_nFrame == m_nMenuOpenFrame)
		return;
	if (ChatMenuActive())
	{
		ChatMenuUpdate();
		return;
	}
	// (ENTER and START only join: the same button on the page is LEAVE while connected)
	SCoopNetStatus st;
	CoopNetGetStatus(st);
	bool bMayJoin = st.nState == NET_IDLE;

	if (pInput && !pSystem->GetIConsole()->IsOpened())
	{
		float fOldX = m_fCursorX, fOldY = m_fCursorY;
		if (m_pGame->m_bMenuOverlay)
		{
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
		int nAt = -1;
		for (int i = 0; i < ON_COUNT; i++)
			if (ItemThere(i) && m_fCursorX >= s_rc[i][0] && m_fCursorX < s_rc[i][0] + s_rc[i][2] && m_fCursorY >= s_rc[i][1] && m_fCursorY < s_rc[i][1] + s_rc[i][3])
				nAt = i;
		if (nAt >= 0 && (fabsf(m_fCursorX - fOldX) + fabsf(m_fCursorY - fOldY) > 0.5f))
			s_on.nSel = nAt;

		if (pInput->KeyPressed(XKEY_ESCAPE))
		{
			OnlineMenuClose();
			return;
		}
		if (pInput->MousePressed(XKEY_MOUSE1) && nAt >= 0)
		{
			s_on.nSel = nAt;
			OnlineMenuPress(nAt);
			if (!m_bMenuOpen || m_nMenuPage != PAGE_ONLINE)
				return;
		}
		// The address from the keyboard.
		for (int i = 0; i <= 9; i++)
		{
			// (XKEY_0..XKEY_9 and XKEY_NUMPAD0..9 follow each other)
			if (pInput->KeyPressed(XKEY_0 + i) || pInput->KeyPressed(XKEY_NUMPAD0 + i))
				OnlineMenuPress(i == 0 ? ON_KEY_1 + 10 : ON_KEY_1 + i - 1);
		}
		if (pInput->KeyPressed(XKEY_PERIOD) || pInput->KeyPressed(XKEY_DECIMAL))
			OnlineMenuPress(ON_KEY_1 + 9);
		if (pInput->KeyPressed(XKEY_BACKSPACE))
			OnlineMenuPress(ON_KEY_DEL);
		if (pInput->KeyPressed(XKEY_RETURN))
		{
			if (bMayJoin)
				OnlineMenuPress(ON_JOIN);
			if (!m_bMenuOpen)
				return;
		}
	}

	// Controllers: any of them.
	bool bStick = false;
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		const SCoopPadState &pad = m_input.GetPad(k);
		if (!pad.connected)
			continue;
		int dx = 0, dy = 0;
		if (pad.Pressed(COOP_PAD_RIGHT)) dx = 1;
		else if (pad.Pressed(COOP_PAD_LEFT)) dx = -1;
		else if (pad.Pressed(COOP_PAD_DOWN)) dy = 1;
		else if (pad.Pressed(COOP_PAD_UP)) dy = -1;
		if (fabsf(pad.lx) > 0.6f || fabsf(pad.ly) > 0.6f)
		{
			if (!s_on.bStick)
			{
				if (fabsf(pad.lx) > fabsf(pad.ly)) dx = pad.lx > 0 ? 1 : -1;
				else dy = pad.ly > 0 ? -1 : 1;
				s_on.bStick = true;
			}
			bStick = true;
		}
		else if (fabsf(pad.lx) > 0.3f || fabsf(pad.ly) > 0.3f)
			bStick = true;
		if (dx || dy)
			s_on.nSel = NextItem(s_on.nSel, dx, dy);
		if (pad.Pressed(COOP_PAD_B))
		{
			OnlineMenuClose();
			return;
		}
		if (pad.Pressed(COOP_PAD_X))
			OnlineMenuPress(ON_KEY_DEL);
		if (pad.Pressed(COOP_PAD_A) || pad.Pressed(COOP_PAD_START))
		{
			if (pad.Pressed(COOP_PAD_A) || bMayJoin)
				OnlineMenuPress(pad.Pressed(COOP_PAD_A) ? s_on.nSel : ON_JOIN);
			if (!m_bMenuOpen || m_nMenuPage != PAGE_ONLINE)
				return;
		}
	}
	s_on.bStick = bStick;
}

void CCoopManager::OnlineMenuDraw()
{
	if (ChatMenuActive())
	{
		ChatMenuDraw();
		return;
	}
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	const float gold[3] = { 0.9f, 0.75f, 0.35f };
	SCoopNetStatus st;
	CoopNetGetStatus(st);
	bool bGame = m_pGame->m_pServer || m_pGame->m_pClient;
	bool bLinked = st.nState == NET_CONNECTING || st.nState == NET_JOINED || st.nState == NET_WAITING;

	pRenderer->Set2DMode(1, pRenderer->GetWidth(), pRenderer->GetHeight());
	pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
	MenuRect(0, 0, 800, 600, 0.06f, 0.08f, 0.07f, 1);
	{
		float uv[4];
		int nBg = GetMenuBackground(uv);
		if (nBg)
		{
			pRenderer->Draw2dImage(0, 0, 800, 600, nBg, uv[0], uv[1], uv[2], uv[3], 0, 1, 1, 1, 1, 0);
			MenuRect(0, 0, 800, 600, 0.03f, 0.04f, 0.035f, 0.72f);
		}
	}
	MenuText(200, 14, 400, 30, "ONLINE CO-OP", 22, 1, 0.85f, 0.45f, 1, 1);
	MenuText(40, 62, 340, 18, "HOST A GAME", 12, 1, 0.85f, 0.45f, 1, 1);
	MenuText(420, 62, 340, 18, "JOIN A GAME: THE HOST'S IP ADDRESS", 12, 1, 0.85f, 0.45f, 1, 1);

	string szLevel = m_levels.empty() ? string() : m_levels[m_nMenuLevel];
	int nTex = szLevel.empty() ? 0 : MenuTexture("Levels/" + szLevel + "/loadscreen_" + szLevel + ".dds");
	if (s_on.nSel == ON_SKIN || s_on.nSel == ON_SKIN_PREV)
	{
		// The character, turning, while the skin is being picked.
		static float s_fLast = 0;
		float fNow = UiNow(m_pGame);
		m_fSkinAngle = fmodf(m_fSkinAngle + ((s_fLast > 0 && fNow > s_fLast) ? min(fNow - s_fLast, 0.1f) : 0.0f) * 40.0f, 360.0f);
		s_fLast = fNow;
		MenuRect(40, 126, 340, 150, 0, 0, 0, 0.6f);
		MenuOutline(40, 126, 340, 150, 1, gold[0], gold[1], gold[2], 0.55f);
		DrawSkinPreview(0, 150, 128, 120, 146);
		// Back to flat drawing after the 3D picture.
		pRenderer->Set2DMode(0, 0, 0);
		pRenderer->Set2DMode(1, pRenderer->GetWidth(), pRenderer->GetHeight());
		pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
	}
	else
		DrawPicture(40, 126, 340, 150, nTex, szLevel.c_str());

	MenuRect(420, 90, 340, 30, 0.02f, 0.03f, 0.02f, 0.9f);
	MenuOutline(420, 90, 340, 30, 1, gold[0], gold[1], gold[2], 0.55f);
	string szField = s_on.szIP;
	if (!bLinked && !bGame && ((int)(UiNow(m_pGame) * 2.0f) & 1))
		szField += "_";
	MenuText(430, 90, 320, 30, szField.c_str(), 17, 1, 1, 1, 1, 0);

	for (int i = 0; i < ON_COUNT; i++)
	{
		if (!ItemThere(i))
			continue;
		const float *rc = s_rc[i];
		bool bSel = i == s_on.nSel;
		bool bMain = i == ON_HOST || i == ON_JOIN;
		bool bOff = (i <= ON_HOST && (bGame || st.nState != NET_IDLE)) || ((i == ON_CONTINUE || i == ON_SAVE_NEXT) && (bGame || st.nState != NET_IDLE || m_saves.empty())) || (i >= ON_KEY_1 && i <= ON_KEY_DEL && (bGame || bLinked));
		float fBg = bMain ? 0.3f : 0.18f;
		MenuRect(rc[0], rc[1], rc[2], rc[3], fBg, fBg * 0.9f, fBg * 0.6f, bSel ? 1.0f : 0.88f);
		MenuOutline(rc[0], rc[1], rc[2], rc[3], bSel ? 3.0f : 1.0f, gold[0], gold[1], gold[2], bSel ? 1.0f : 0.55f);
		char szLabel[96];
		if (i >= ON_KEY_1 && i <= ON_KEY_DEL)
			strcpy(szLabel, s_keys[i - ON_KEY_1]);
		else if (i == ON_LEVEL_PREV || i == ON_SKIN_PREV)
			strcpy(szLabel, "<");
		else if (i == ON_LEVEL)
			_snprintf(szLabel, sizeof(szLabel), "LEVEL: %s  >", szLevel.c_str());
		else if (i == ON_DIFFICULTY)
			_snprintf(szLabel, sizeof(szLabel), "DIFFICULTY: %s", s_difficulty[s_on.nDifficulty]);
		else if (i == ON_HOST)
			strcpy(szLabel, "HOST GAME");
		else if (i == ON_CONTINUE)
			_snprintf(szLabel, sizeof(szLabel), "CONTINUE: %s", m_saves.empty() ? "no save yet" : m_saves[m_nMenuSave].szLabel.c_str());
		else if (i == ON_SKIN)
			_snprintf(szLabel, sizeof(szLabel), "YOUR SKIN: %s  >", CoopSkinName(m_menuSkin[0]));
		else if (i == ON_NAME)
			_snprintf(szLabel, sizeof(szLabel), "YOUR NAME: %s  >", ProfileOf(0).empty() ? "none yet" : ProfileOf(0).c_str());
		else if (i == ON_CHAT)
			strcpy(szLabel, "CHAT SETTINGS  >");
		else if (i == ON_SAVE_NEXT)
			strcpy(szLabel, ">");
		else if (i == ON_JOIN)
			strcpy(szLabel, st.nState == NET_CONNECTING ? "CANCEL" : (bLinked ? "LEAVE THE GAME" : "JOIN"));
		else if (i == ON_BORDERLESS)
			strcpy(szLabel, "FULLSCREEN: ALT+TAB STOPS THE GAME FOR EVERYBODY. PRESS FOR A BORDERLESS WINDOW");
		else
			strcpy(szLabel, "BACK");
		szLabel[sizeof(szLabel) - 1] = 0;
		float fText = bOff ? 0.45f : 1.0f;
		MenuText(rc[0], rc[1], rc[2], rc[3], szLabel, bMain ? 16.0f : (i == ON_BORDERLESS ? 11.0f : 13.0f), fText, fText, fText, 1, 1);
	}

	MenuText(40, 406, 340, 14, "Your address (tell it to who joins):", 11, 0.8f, 0.85f, 0.8f, 1, 1);
	MenuText(40, 422, 340, 20, s_on.szAddresses.empty() ? "no network found" : s_on.szAddresses.c_str(), 15, 1, 1, 1, 1, 1);
	MenuText(420, 374, 340, 16, "Both PCs need the same version of the mod.", 11, 0.8f, 0.85f, 0.8f, 1, 1);
	MenuText(420, 390, 340, 16, "Same network or a direct IP, UDP port 49001.", 11, 0.8f, 0.85f, 0.8f, 1, 1);

	char szStatus[160];
	StatusLine(st, st.szHost[0] ? string(st.szHost) : s_on.szIP, szStatus, sizeof(szStatus));
	const char *szShow = s_on.szMessage.empty() ? szStatus : s_on.szMessage.c_str();
	if (szShow[0])
	{
		bool bBad = !s_on.szMessage.empty() || st.nState == NET_IDLE;
		MenuRect(40, 450, 720, 56, 0.02f, 0.03f, 0.02f, 0.9f);
		MenuOutline(40, 450, 720, 56, 2, bBad ? 0.9f : 0.35f, bBad ? 0.45f : 0.75f, bBad ? 0.25f : 0.55f, 0.9f);
		MenuText(50, 450, 700, 56, szShow, 15, 1, 1, 1, 1, 1);
	}
	MenuText(20, 586, 760, 11, "D-PAD: CHOOSE     A: PRESS     X: DELETE     START: JOIN     B: BACK     (KEYBOARD: TYPE THE ADDRESS, ENTER: JOIN)", 9, 0.85f, 0.85f, 0.85f, 1, 1);

	// Mouse cursor.
	MenuRect(m_fCursorX, m_fCursorY, 3, 14, 1, 1, 1, 1);
	MenuRect(m_fCursorX, m_fCursorY, 10, 3, 1, 1, 1, 1);
	pRenderer->Set2DMode(0, 0, 0);
}

// Every frame: the tester's way in, and a failed or lost connection brings the
// screen with the reason up in the main menu.
void CCoopManager::OnlineMenuFrame()
{
	IConsole *pConsole = m_pGame->GetSystem()->GetIConsole();
	// The saved address, also when it is changed while the game runs.
	ICVar *pIP = pConsole->GetCVar("coop_online_ip");
	if (pIP && s_on.szSaved != pIP->GetString())
		s_on.szIP = s_on.szSaved = pIP->GetString();
	ICVar *pOpen = pConsole->GetCVar("coop_online_menu");
	if (pOpen && pOpen->GetIVal())
	{
		pOpen->Set(0);
		OnlineMenuOpen();
	}

	SCoopNetStatus st;
	CoopNetGetStatus(st);
	float fNow = UiNow(m_pGame);
	if (st.nState != s_on.nLastState)
	{
		// The game we joined is there: out of the way.
		if (st.nState == NET_JOINED && m_bMenuOpen && m_nMenuPage == PAGE_ONLINE)
			OnlineMenuClose();
		if (st.nState == NET_JOINED)
			s_on.szBanner = "Connected to the host", s_on.fBannerUntil = fNow + 4.0f;
		CoopTrack("online screen: state %d -> %d %s", s_on.nLastState, st.nState, st.szReason);
	}
	// (who joins, leaves or is lost is told by name, NetNotice. The count is no sign of it:
	// over a level or checkpoint load nobody counts for a while.)
	// (waiting for the host in the main menu: HostBox in CoopOnline.cpp says so)
	s_on.nLastState = st.nState;
	s_on.nLastPlayers = st.nState == NET_HOSTING ? st.nPlayers : 0;

	if (st.nState != NET_IDLE || !st.szReason[0])
		s_on.szSeenReason = "";
	else if (s_on.szSeenReason != st.szReason && m_pGame->m_bMenuOverlay && !m_pGame->m_pServer && !m_pGame->m_pClient)
	{
		s_on.szSeenReason = st.szReason;
		if (ReasonText(st.szReason)[0])
			OnlineMenuOpen();
	}
}

// Over the game: waiting for the host, who came and who went.
void CCoopManager::OnlineBanner()
{
	SCoopNetStatus st;
	CoopNetGetStatus(st);
	if (m_bMenuOpen || (m_pGame->m_bMenuOverlay && !st.bNoBody))   // (the ONLINE page says it itself)
		return;
	if (m_bGuest)
		DrawNetWait();
	const char *sz = 0;
	if (st.bNoBody)
		sz = s_szNoBody;
	else if (st.nState == NET_WAITING)
		sz = "Waiting for the host ...";
	else if (st.nState == NET_JOINED && st.fSilent > 4.0f)
		sz = "The host's game is not answering ...";
	else if (UiNow(m_pGame) < s_on.fBannerUntil)
		sz = s_on.szBanner.c_str();
	if (!sz)
		return;
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	pRenderer->Set2DMode(1, pRenderer->GetWidth(), pRenderer->GetHeight());
	pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
	float w = st.bNoBody ? 620.0f : 320.0f, x = 400.0f - w * 0.5f;
	MenuRect(x, 40, w, 30, 0.02f, 0.10f, 0.07f, 0.75f);
	MenuText(x, 40, w, 30, sz, 14, 1, 1, 1, 1, 1);
	pRenderer->Set2DMode(0, 0, 0);
}

#endif // FC_LOCAL_COOP
