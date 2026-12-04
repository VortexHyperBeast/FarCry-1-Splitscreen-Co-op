//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: players & inputs screen.
//
// Opens with F2, with BACK + START on any controller, or with coop_menu 1.
// Each controller is a chip: drag it with the mouse onto a player, or move
// it from the controller itself (D-pad / left stick left and right, A to
// join, X to take it out). DONE saves and adds or removes players.
// While the screen is open a single-player game is paused.
//
// Everything is drawn here with the renderer and the game font, so the
// screen also works on top of the main menu without any menu scripts.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "Game.h"
#include "UISystem.h"
#include "UIButton.h"
#include "UIScreen.h"
#include <IInput.h>
#include <IFont.h>
#include <ICryPak.h>
#include <io.h>
#include <algorithm>

// Layout, in the game's 800x600 menu coordinates.
static const float kPanelX = 50, kPanelY = 36, kPanelW = 700, kPanelH = 528;
static const float kColX0 = 66, kColStep = 168, kColW = 156;
static const float kColY = 112, kColH = 256;
static const float kChipW = 132, kChipH = 38;
static const float kPadZoneY = 214;          // where a player's controller chip sits
static const float kTrayY = 392, kTrayChipY = 418;
static const float kOptY = 474, kOptH = 30;
static const float kBtnY = 516, kBtnH = 34;

enum
{
	MENU_BTN_LAYOUT = 0,
	MENU_BTN_ENEMY,
	MENU_BTN_LEVEL_PREV,
	MENU_BTN_LEVEL,
	MENU_BTN_DONE,
	MENU_BTN_START,
	MENU_BTN_CANCEL,
	MENU_BTN_DEFAULTS,
	MENU_BTN_COUNT
};

static const float s_btnRect[MENU_BTN_COUNT][4] =
{
	{  66, kOptY, 210, kOptH },
	{ 284, kOptY, 200, kOptH },
	{ 492, kOptY,  30, kOptH },
	{ 526, kOptY, 208, kOptH },
	{  66, kBtnY, 160, kBtnH },
	{ 234, kBtnY, 170, kBtnH },
	{ 412, kBtnY, 150, kBtnH },
	{ 570, kBtnY, 164, kBtnH },
};

static const float s_playerColor[COOP_MAX_PLAYERS][3] =
{
	{ 1.00f, 0.58f, 0.15f },   // P1 orange
	{ 0.30f, 0.62f, 1.00f },   // P2 blue
	{ 0.42f, 0.88f, 0.35f },   // P3 green
	{ 1.00f, 0.42f, 0.72f },   // P4 pink
};

static bool InRect(float x, float y, float rx, float ry, float rw, float rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static float RealTime(CXGame *pGame)
{
	return pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
}

//////////////////////////////////////////////////////////////////////
// Every frame: pads, the shortcuts and the screen itself.
//////////////////////////////////////////////////////////////////////
void CCoopManager::PreUpdate()
{
	m_nFrame++;
	InstallViewportHook();
	m_input.Update();
	UpdateDisplay();
	UpdateCutscene();

	ISystem *pSystem = m_pGame->GetSystem();
	IConsole *pConsole = pSystem->GetIConsole();
	ICVar *pMenu = pConsole->GetCVar("coop_menu");
	bool bOpen = false;
	if (pMenu && pMenu->GetIVal())
	{
		pMenu->Set(0);
		bOpen = true;
	}

	float fNow = RealTime(m_pGame);
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		const SCoopPadState &pad = m_input.GetPad(k);
		if (pad.connected && pad.pressed)
			m_fPadFlash[k] = fNow;
	}

	if (m_pGame->m_bMenuOverlay && fNow >= m_fNextMenuButtonCheck)
	{
		m_fNextMenuButtonCheck = fNow + 0.5f;
		AddMainMenuButton();
	}

	if (m_bMenuOpen)
	{
		UpdateMenu();
		return;
	}

	IInput *pInput = pSystem->GetIInput();
	if (pInput && !pConsole->IsOpened() && pInput->KeyPressed(XKEY_F2))
		bOpen = true;
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		const SCoopPadState &pad = m_input.GetPad(k);
		if (pad.connected && pad.Held(COOP_PAD_BACK) && pad.Pressed(COOP_PAD_START))
			bOpen = true;
	}
	if (bOpen)
		OpenMenu();
}

void CCoopManager::OpenMenu()
{
	if (m_bMenuOpen || !coop_enable->GetIVal() || m_pGame->IsMultiplayer() || m_pGame->IsLoadingLevelFromFile())
		return;
	m_bMenuOpen = true;
	m_nMenuOpenFrame = m_nFrame;
	ScanLevels();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		m_menuPads[i] = m_players[i].nPad;
	m_nMenuLayout = coop_layout->GetIVal() ? 1 : 0;
	m_nMenuEnemy = CLAMP(coop_enemy_health->GetIVal(), 0, 2);
	m_nDragPad = -1;
	m_fCursorX = 400;
	m_fCursorY = 300;
	for (int k = 0; k < COOP_MAX_PADS; k++)
		m_menuStickLatch[k] = true;   // wait for the stick to come back to the middle
	CryLogAlways("[Coop] players & inputs screen opened");
}

void CCoopManager::CloseMenu(bool bApply)
{
	if (!m_bMenuOpen)
		return;
	m_bMenuOpen = false;
	m_nMenuCloseFrame = m_nFrame;
	m_nDragPad = -1;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		m_players[i].fBackHeld = 0;
	if (!bApply)
		return;

	coop_layout->Set(m_nMenuLayout);
	coop_enemy_health->Set(m_nMenuEnemy);

	// Player 1 is always in; players 2-4 with a connected controller join,
	// players left without a controller leave.
	m_players[0].nPad = m_menuPads[0];
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		int nPad = m_menuPads[i];
		SCoopPlayer &p = m_players[i];
		if (nPad < 0)
		{
			if (p.bActive)
				Leave(i);
			p.nPad = -1;
		}
		else if (p.bActive)
		{
			if (p.nPad != nPad)
				m_input.SetRumble(p.nPad, 0, 0);
			p.nPad = nPad;
		}
		else
		{
			p.nPad = nPad;
			if (m_input.GetPad(nPad).connected)
				Join(i, nPad);
		}
	}
	SavePadAssignment();

	int nPlayers = GetPlayerCount();
	_snprintf(m_szNotice, sizeof(m_szNotice), nPlayers == 1 ? "1 player" : "%d players", nPlayers);
	m_fNoticeTime = Now();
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

	// Already there (the list is rebuilt when the menu scripts reload).
	CUIButton *pCampaign = 0;
	int nBest = 0;
	for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
	{
		CUIWidget *pW = *it;
		if (pW->m_szName == COOP_MENU_BUTTON_NAME)
			return;
		if (pW->GetClassName() != UICLASSNAME_BUTTON)
			continue;
		CUIButton *pB = (CUIButton *)pW;
		// Best match: the text "Campaign" on a widget whose name also says so.
		int nScore = 0;
		if (IsCampaignText(pB->m_szText))
			nScore += 2;
		string szName = pW->m_szName;
		for (size_t i = 0; i < szName.size(); i++)
			szName[i] = (char)tolower(szName[i]);
		if (szName.find("campaign") != string::npos)
			nScore += 1;
		if (nScore > nBest && pB->m_pScreen)
		{
			nBest = nScore;
			pCampaign = pB;
		}
	}

	ILog *pLog = m_pGame->GetSystem()->GetILog();
	if (!pCampaign)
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

	// Buttons in the same column below Campaign move down one place.
	const UIRect &rc = pCampaign->m_pRect;
	float fStep = 0;
	for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
	{
		CUIWidget *pW = *it;
		if (pW == pCampaign || pW->m_pScreen != pCampaign->m_pScreen || pW->m_pParent != pCampaign->m_pParent)
			continue;
		if (fabsf(pW->m_pRect.fLeft - rc.fLeft) > 2.0f || pW->m_pRect.fTop <= rc.fTop)
			continue;
		float fDist = pW->m_pRect.fTop - rc.fTop;
		if (fStep == 0 || fDist < fStep)
			fStep = fDist;
	}
	if (fStep <= 0 || fStep > rc.fHeight * 3.0f)
		fStep = rc.fHeight + 4.0f;
	for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
	{
		CUIWidget *pW = *it;
		if (pW == pCampaign || pW->m_pScreen != pCampaign->m_pScreen || pW->m_pParent != pCampaign->m_pParent)
			continue;
		if (fabsf(pW->m_pRect.fLeft - rc.fLeft) > 2.0f || pW->m_pRect.fTop <= rc.fTop)
			continue;
		pW->m_pRect.fTop += fStep;
	}

	// Same text case as Campaign.
	bool bUpper = true;
	for (size_t i = 0; i < pCampaign->m_szText.size(); i++)
		if (pCampaign->m_szText[i] >= L'a' && pCampaign->m_szText[i] <= L'z')
			bUpper = false;
	UIRect rcNew(rc.fLeft, rc.fTop + fStep, rc.fWidth, rc.fHeight);
	CUIButton *pNew = 0;
	if (!pUI->CreateButton(&pNew, pCampaign->m_pParent, COOP_MENU_BUTTON_NAME, rcNew,
		pCampaign->m_iFlags, pCampaign->m_iStyle, bUpper ? L"SPLITSCREEN CO-OP" : L"Splitscreen Co-op") || !pNew)
		return;
	pNew->m_cColor        = pCampaign->m_cColor;
	pNew->m_cGreyedColor  = pCampaign->m_cGreyedColor;
	pNew->m_iGreyedBlend  = pCampaign->m_iGreyedBlend;
	pNew->m_iZ            = pCampaign->m_iZ;
	pNew->m_pBorder       = pCampaign->m_pBorder;
	pNew->m_pFont         = pCampaign->m_pFont;
	pNew->m_iMouseCursor  = pCampaign->m_iMouseCursor;
	pNew->m_iHAlignment   = pCampaign->m_iHAlignment;
	pNew->m_iVAlignment   = pCampaign->m_iVAlignment;
	pNew->m_pTexture      = pCampaign->m_pTexture;
	pNew->m_szwToolTip    = L"Set up 2-4 player splitscreen: drag controllers onto players";
	if (!pNew->m_pScreen)
		pCampaign->m_pScreen->AddWidget(pNew);

	// The Campaign button's skin gives the same hover look and sounds.
	IScriptObject *pFrom = pCampaign->GetScriptObject();
	IScriptObject *pTo = pNew->GetScriptObject();
	if (pFrom && pTo && pFrom->GetValueType("skin") == svtObject)
	{
		_SmartScriptObject pSkin(m_pGame->GetSystem()->GetIScriptSystem(), true);
		if (pFrom->GetValue("skin", pSkin))
			pTo->SetValue("skin", pSkin);
	}

	pUI->OnZChanged(pNew);
	CryLogAlways("[Coop] main menu: added Splitscreen Co-op below %s (screen %s)", pCampaign->m_szName.c_str(),
		pCampaign->m_pScreen->GetName().c_str());
}

//////////////////////////////////////////////////////////////////////
// Level selector: the single-player levels found in the Levels folder,
// in campaign order where the name is known, then the rest by name.
//////////////////////////////////////////////////////////////////////
static const char *s_campaignOrder[] =
{
	"training", "carrier", "fort", "pier", "research", "treehouse", "rebellion", "steam",
	"archive", "mangrove", "bunker", "control", "cooler", "boat", "swamp", "regulator",
	"catacombs", "dam", "factory", "volcano"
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
// Chips and drop targets.
//////////////////////////////////////////////////////////////////////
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
	if (nPad < 0 || nPad >= COOP_MAX_PADS)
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

void CCoopManager::MenuChipRect(int nPad, float &x, float &y) const
{
	int nSlot = MenuSlotOfPad(nPad);
	if (nSlot >= 0)
	{
		x = kColX0 + nSlot * kColStep + (kColW - kChipW) * 0.5f;
		y = kPadZoneY;
	}
	else
	{
		x = kColX0 + nPad * kColStep + (kColW - kChipW) * 0.5f;
		y = kTrayChipY;
	}
}

// -1 = the tray, -2 = nowhere.
int CCoopManager::MenuDropTarget(float x, float y) const
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (InRect(x, y, kColX0 + i * kColStep, kColY, kColW, kColH))
			return i;
	if (InRect(x, y, kColX0, kTrayY - 6, kColStep * 3 + kColW, kTrayChipY + kChipH + 10 - kTrayY))
		return -1;
	return -2;
}

int CCoopManager::MenuButtonAt(float x, float y) const
{
	for (int b = 0; b < MENU_BTN_COUNT; b++)
		if (InRect(x, y, s_btnRect[b][0], s_btnRect[b][1], s_btnRect[b][2], s_btnRect[b][3]))
			return b;
	return -1;
}

void CCoopManager::MenuPressButton(int nButton)
{
	switch (nButton)
	{
	case MENU_BTN_LAYOUT:   m_nMenuLayout = m_nMenuLayout ? 0 : 1; break;
	case MENU_BTN_ENEMY:    m_nMenuEnemy = (m_nMenuEnemy + 1) % 3; break;
	case MENU_BTN_LEVEL_PREV:
		if (!m_levels.empty())
			m_nMenuLevel = (m_nMenuLevel + (int)m_levels.size() - 1) % (int)m_levels.size();
		break;
	case MENU_BTN_LEVEL:
		if (!m_levels.empty())
			m_nMenuLevel = (m_nMenuLevel + 1) % (int)m_levels.size();
		break;
	case MENU_BTN_START:
		if (!m_levels.empty())
		{
			// Players join first, then the level starts with all of them.
			string szLevel = m_levels[m_nMenuLevel];
			CloseMenu(true);
			if (coop_level)
				coop_level->Set(szLevel.c_str());
			string szCmd = "map " + szLevel;
			CryLogAlways("[Coop] starting level %s", szLevel.c_str());
			m_pGame->GetSystem()->GetIConsole()->ExecuteString(szCmd.c_str(), false, true);
		}
		break;
	case MENU_BTN_DONE:     CloseMenu(true); break;
	case MENU_BTN_CANCEL:   CloseMenu(false); break;
	case MENU_BTN_DEFAULTS:
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			m_menuPads[i] = i;
		m_nMenuLayout = 0;
		m_nMenuEnemy = 0;
		break;
	}
}

//////////////////////////////////////////////////////////////////////
// Input while the screen is open.
//////////////////////////////////////////////////////////////////////
void CCoopManager::UpdateMenu()
{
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

		if (m_nFrame != m_nMenuOpenFrame)
		{
			if (pInput->KeyPressed(XKEY_ESCAPE))
			{
				CloseMenu(false);
				return;
			}
			if (pInput->KeyPressed(XKEY_F2) || pInput->KeyPressed(XKEY_RETURN))
			{
				CloseMenu(true);
				return;
			}
		}

		if (m_nDragPad < 0 && pInput->MousePressed(XKEY_MOUSE1))
		{
			// Pick up a chip (the top one first), or press a button.
			for (int k = COOP_MAX_PADS - 1; k >= 0 && m_nDragPad < 0; k--)
			{
				float x, y;
				MenuChipRect(k, x, y);
				if (InRect(m_fCursorX, m_fCursorY, x, y, kChipW, kChipH))
				{
					m_nDragPad = k;
					m_fDragDX = m_fCursorX - x;
					m_fDragDY = m_fCursorY - y;
				}
			}
			if (m_nDragPad < 0)
			{
				int nButton = MenuButtonAt(m_fCursorX, m_fCursorY);
				if (nButton >= 0)
				{
					MenuPressButton(nButton);
					if (!m_bMenuOpen)
						return;
				}
			}
		}
		else if (m_nDragPad >= 0 && !pInput->MouseDown(XKEY_MOUSE1))
		{
			int nTarget = MenuDropTarget(m_fCursorX, m_fCursorY);
			if (nTarget >= -1)
				MenuPlacePad(m_nDragPad, nTarget);
			m_nDragPad = -1;
		}
	}
	else if (m_nDragPad >= 0)
		m_nDragPad = -1;

	// Controllers: each one moves its own chip.
	if (m_nFrame == m_nMenuOpenFrame)
		return;
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		const SCoopPadState &pad = m_input.GetPad(k);
		if (!pad.connected)
			continue;
		if (pad.Pressed(COOP_PAD_START))
		{
			CloseMenu(true);
			return;
		}
		if (pad.Pressed(COOP_PAD_B))
		{
			CloseMenu(false);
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

		int nCur = MenuSlotOfPad(k);
		if (nDir)
		{
			// Next player along that has no controller; left of player 1 is the tray.
			int s = nCur + nDir;
			while (s >= 0 && s < COOP_MAX_PLAYERS && m_menuPads[s] >= 0)
				s += nDir;
			if (s >= -1 && s < COOP_MAX_PLAYERS && s != nCur)
				MenuPlacePad(k, s);
		}
		else if (pad.Pressed(COOP_PAD_A) && nCur < 0)
		{
			// Join the first player without a controller (2-4 first, then player 1).
			int s = -1;
			for (int i = 1; i < COOP_MAX_PLAYERS && s < 0; i++)
				if (m_menuPads[i] < 0)
					s = i;
			if (s < 0 && m_menuPads[0] < 0)
				s = 0;
			if (s >= 0)
				MenuPlacePad(k, s);
		}
		else if (pad.Pressed(COOP_PAD_X) && nCur >= 0)
			MenuPlacePad(k, -1);
		else if (pad.Pressed(COOP_PAD_Y))
			MenuPressButton(MENU_BTN_LAYOUT);
		else if (pad.Pressed(COOP_PAD_LB))
			MenuPressButton(MENU_BTN_LEVEL_PREV);
		else if (pad.Pressed(COOP_PAD_RB))
			MenuPressButton(MENU_BTN_LEVEL);
		else if (pad.Pressed(COOP_PAD_RT))
		{
			MenuPressButton(MENU_BTN_START);
			return;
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
	float fX = (nAlign == 1) ? x + (w - fW) * 0.5f : x;
	float fY = y + (h - fH) * 0.5f;
	pFont->DrawString(fX, fY, szText);
	pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
}

void CCoopManager::DrawMenu()
{
	if (!m_bMenuOpen)
		return;
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	if (!pRenderer)
		return;
	float fNow = RealTime(m_pGame);

	pRenderer->Set2DMode(1, pRenderer->GetWidth(), pRenderer->GetHeight());
	pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);

	// Dim the game or menu behind, then the panel.
	MenuRect(0, 0, 800, 600, 0, 0, 0, 0.6f);
	MenuRect(kPanelX, kPanelY, kPanelW, kPanelH, 0.06f, 0.08f, 0.07f, 0.94f);
	MenuOutline(kPanelX, kPanelY, kPanelW, kPanelH, 2, 0.9f, 0.75f, 0.35f, 0.9f);
	MenuText(kPanelX, kPanelY + 8, kPanelW, 28, "SPLITSCREEN CO-OP  -  PLAYERS & INPUTS", 20, 1, 0.85f, 0.45f, 1, 1);
	MenuText(kPanelX, kPanelY + 38, kPanelW, 18, "Drag a controller onto a player with the mouse. On a controller: left/right moves it, A joins, X takes it out.", 11, 0.85f, 0.85f, 0.85f, 1, 1);
	MenuText(kPanelX, kPanelY + 54, kPanelW, 18, "START or ENTER = done,  B or ESC = cancel.  Press any button to find your controller.", 11, 0.85f, 0.85f, 0.85f, 1, 1);

	int nDropTarget = (m_nDragPad >= 0) ? MenuDropTarget(m_fCursorX, m_fCursorY) : -2;
	int nPlayers = 1;

	// Player columns.
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const float *c = s_playerColor[i];
		float x = kColX0 + i * kColStep;
		int nPad = m_menuPads[i];
		bool bIn = (i == 0) || nPad >= 0;
		if (i > 0 && nPad >= 0)
			nPlayers++;

		MenuRect(x, kColY, kColW, kColH, c[0] * 0.18f, c[1] * 0.18f, c[2] * 0.18f, bIn ? 0.95f : 0.6f);
		MenuOutline(x, kColY, kColW, kColH, nDropTarget == i ? 3.0f : 1.0f, c[0], c[1], c[2], nDropTarget == i ? 1.0f : 0.6f);
		MenuRect(x, kColY, kColW, 30, c[0] * 0.8f, c[1] * 0.8f, c[2] * 0.8f, bIn ? 1.0f : 0.45f);
		char szTitle[32];
		_snprintf(szTitle, sizeof(szTitle), "PLAYER %d", i + 1);
		MenuText(x, kColY, kColW, 30, szTitle, 16, 0.05f, 0.05f, 0.05f, 1, 1);

		if (i == 0)
		{
			// Keyboard and mouse always belong to player 1.
			float kx = x + (kColW - kChipW) * 0.5f;
			MenuRect(kx, 156, kChipW, kChipH, 0.25f, 0.25f, 0.25f, 1);
			MenuOutline(kx, 156, kChipW, kChipH, 1, 0.6f, 0.6f, 0.6f, 1);
			MenuText(kx, 156, kChipW, kChipH, "KEYBOARD + MOUSE", 11, 0.9f, 0.9f, 0.9f, 1, 1);
		}

		// Empty controller place.
		float zx = x + (kColW - kChipW) * 0.5f;
		if (nPad < 0)
		{
			MenuOutline(zx, kPadZoneY, kChipW, kChipH, 1, c[0], c[1], c[2], 0.5f);
			MenuText(zx, kPadZoneY, kChipW, kChipH, "drop a controller here", 10, c[0], c[1], c[2], 0.8f, 1);
		}

		// What happens to this player.
		const char *szState;
		bool bConnected = nPad >= 0 && m_input.GetPad(nPad).connected;
		if (i == 0)
			szState = nPad >= 0 ? "keyboard, mouse and pad" : "keyboard and mouse";
		else if (nPad < 0)
			szState = m_players[i].bActive ? "leaves when you press DONE" : "not playing";
		else if (m_players[i].bActive)
			szState = bConnected ? "playing" : "playing (controller unplugged)";
		else
			szState = bConnected ? "joins when you press DONE" : "joins with START once plugged in";
		MenuText(x + 4, 266, kColW - 8, 20, szState, 10, 0.9f, 0.9f, 0.9f, 1, 1);
		if (i > 0 && m_players[i].bActive)
			MenuText(x + 4, 286, kColW - 8, 18, "hold BACK in game to leave", 10, 0.7f, 0.7f, 0.7f, 1, 1);
	}

	// Tray.
	MenuText(kColX0, kTrayY - 10, 400, 20, "CONTROLLERS  (drag back here to take one out)", 12, 1, 0.85f, 0.45f, 1, 0);
	MenuOutline(kColX0 - 4, kTrayY + 14, kColStep * 3 + kColW + 8, kTrayChipY + kChipH + 8 - (kTrayY + 14), 1, 0.5f, 0.5f, 0.5f, nDropTarget == -1 ? 1.0f : 0.4f);
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		if (MenuSlotOfPad(k) < 0)
			continue;
		float x = kColX0 + k * kColStep + (kColW - kChipW) * 0.5f;
		MenuOutline(x, kTrayChipY, kChipW, kChipH, 1, 0.4f, 0.4f, 0.4f, 0.4f);
	}

	// Controller chips, the one being dragged last.
	for (int n = 0; n <= COOP_MAX_PADS; n++)
	{
		int k = (n < COOP_MAX_PADS) ? n : m_nDragPad;
		if (k < 0 || (n < COOP_MAX_PADS && k == m_nDragPad))
			continue;
		float x, y;
		MenuChipRect(k, x, y);
		if (k == m_nDragPad)
		{
			x = m_fCursorX - m_fDragDX;
			y = m_fCursorY - m_fDragDY;
		}
		bool bConnected = m_input.GetPad(k).connected;
		int nSlot = MenuSlotOfPad(k);
		float r = 0.35f, g = 0.4f, b = 0.45f;
		if (nSlot >= 0)
		{
			r = s_playerColor[nSlot][0]; g = s_playerColor[nSlot][1]; b = s_playerColor[nSlot][2];
		}
		float fDim = bConnected ? 1.0f : 0.45f;
		MenuRect(x, y, kChipW, kChipH, r * 0.55f * fDim, g * 0.55f * fDim, b * 0.55f * fDim, 1);
		bool bFlash = bConnected && fNow - m_fPadFlash[k] < 0.35f;
		MenuOutline(x, y, kChipW, kChipH, bFlash ? 3.0f : 1.0f, bFlash ? 1.0f : r, bFlash ? 1.0f : g, bFlash ? 1.0f : b, 1);
		char szName[32];
		_snprintf(szName, sizeof(szName), "CONTROLLER %d", k + 1);
		MenuText(x, y + 2, kChipW, 20, szName, 13, 1, 1, 1, bConnected ? 1.0f : 0.6f, 1);
		MenuText(x, y + 20, kChipW, 16, bConnected ? "connected" : "not connected", 10, 0.85f, 0.85f, 0.85f, bConnected ? 1.0f : 0.6f, 1);
	}

	// Options and buttons.
	for (int bn = 0; bn < MENU_BTN_COUNT; bn++)
	{
		const float *rc = s_btnRect[bn];
		bool bHover = m_nDragPad < 0 && InRect(m_fCursorX, m_fCursorY, rc[0], rc[1], rc[2], rc[3]);
		bool bMain = bn == MENU_BTN_DONE;
		MenuRect(rc[0], rc[1], rc[2], rc[3], bMain ? 0.35f : 0.18f, bMain ? 0.28f : 0.2f, bMain ? 0.1f : 0.2f, bHover ? 1.0f : 0.85f);
		MenuOutline(rc[0], rc[1], rc[2], rc[3], bHover ? 2.0f : 1.0f, 0.9f, 0.75f, 0.35f, bHover ? 1.0f : 0.6f);
		char szLabel[64];
		switch (bn)
		{
		case MENU_BTN_LAYOUT:
			_snprintf(szLabel, sizeof(szLabel), "2 PLAYERS: %s  (Y)", m_nMenuLayout ? "SIDE BY SIDE" : "TOP AND BOTTOM");
			break;
		case MENU_BTN_ENEMY:
			_snprintf(szLabel, sizeof(szLabel), "ENEMY HEALTH: %s", m_nMenuEnemy == 0 ? "NORMAL" : (m_nMenuEnemy == 1 ? "150%" : "200%"));
			break;
		case MENU_BTN_DONE:
			_snprintf(szLabel, sizeof(szLabel), "DONE  (%d PLAYER%s)", nPlayers, nPlayers == 1 ? "" : "S");
			break;
		case MENU_BTN_LEVEL_PREV: strcpy(szLabel, "<"); break;
		case MENU_BTN_LEVEL:
			_snprintf(szLabel, sizeof(szLabel), "LEVEL: %s  >", m_levels.empty() ? "(none found)" : m_levels[m_nMenuLevel].c_str());
			break;
		case MENU_BTN_START:    strcpy(szLabel, "START LEVEL (RT)"); break;
		case MENU_BTN_CANCEL:   strcpy(szLabel, "CANCEL"); break;
		default:                strcpy(szLabel, "DEFAULTS"); break;
		}
		MenuText(rc[0], rc[1], rc[2], rc[3], szLabel, 13, 1, 1, 1, 1, 1);
	}

	// Mouse cursor: a small arrow made of bars.
	float cx = m_fCursorX, cy = m_fCursorY;
	for (int i = 0; i < 12; i++)
		MenuRect(cx, cy + i, (float)(i * 0.7f + 1.5f), 1.2f, 1, 1, 1, 1);
	MenuRect(cx, cy, 1.5f, 14, 0, 0, 0, 1);

	pRenderer->Set2DMode(0, 0, 0);
	pRenderer->SetState(GS_DEPTHWRITE);
}

void CCoopManager::MenuOutline(float x, float y, float w, float h, float t, float r, float g, float b, float a)
{
	MenuRect(x, y, w, t, r, g, b, a);
	MenuRect(x, y + h - t, w, t, r, g, b, a);
	MenuRect(x, y, t, h, r, g, b, a);
	MenuRect(x + w - t, y, t, h, r, g, b, a);
}

#endif // FC_LOCAL_COOP
