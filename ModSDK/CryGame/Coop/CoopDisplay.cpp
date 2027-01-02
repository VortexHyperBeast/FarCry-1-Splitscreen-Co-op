//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: window and screen settings, cutscenes.
//
// - Borderless window: with r_Fullscreen 0 and coop_borderless 1 the game
//   window loses its frame and covers the monitor it is on.
// - Motion blur, glare, heat haze and image enhance work on the whole
//   screen, so with several views they leave ghost images of the other
//   views. They are off while splitscreen is on, and the player's own
//   values come back when it ends or before the config is saved.
// - Players 2-4 are hidden while a cutscene plays.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopWatchdog.h"
#include "CoopNetWorld.h"
#include "CoopOnline.h"
#include <map>
#include <set>
#include "Game.h"
#include "XClient.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include "XPuppetProxy.h"
#include "UISystem.h"
#include "UIButton.h"
#include "UIScreen.h"
#include <IScriptSystem.h>
#include <IMovieSystem.h>

extern std::vector<string> g_coopEvents;     // CoopManager.cpp

//////////////////////////////////////////////////////////////////////
// Borderless window. The renderer puts its window frame and size back after
// every device reset, and changing the window resets the device again, so
// setting the style from outside every half second made the screen flash.
// Instead the game window's messages go through this function first: while
// borderless is on, any style or position the renderer asks for becomes "no
// frame, the whole monitor", so the window is changed only once.
//////////////////////////////////////////////////////////////////////
static const LONG kFrameStyles = WS_CAPTION | WS_THICKFRAME | WS_BORDER | WS_DLGFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
static const LONG kFrameExStyles = WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME | WS_EX_STATICEDGE;
static HWND    s_hBorderlessWnd = 0;
static WNDPROC s_pfnOrigWndProc = 0;
static bool    s_bForceBorderless = false;
static RECT    s_rcMonitor;
static int     s_nBorderlessApplied = 0;
static int     s_nActivateLeft = 3;        // times to make the window active at start (and after borderless)    // activate the window once after it was made borderless   // times the frame was taken off since borderless was turned on

// The game window becomes the active one, the way alt-tab makes it: at start the
// game did not always see itself activated (the window was changed while it was
// starting), and ignored the mouse and keyboard until an alt-tab.
// nMessages: 0 = only bring it to the front, 1 = and say it is active, 2 = say inactive
// first, then active. In exclusive fullscreen Direct3D listens to these messages too:
// "inactive" makes it give up the display and minimize the game, so 2 is only for a
// window (up to build 237 every fullscreen start lost the display by it, twice).
static void CoopActivateWindow(HWND hWnd, IInput *pInput, int nMessages)
{
	if (!IsWindowVisible(hWnd) || IsIconic(hWnd))
		return;
	HWND hFg = GetForegroundWindow();
	if (hFg != hWnd)
	{
		// Windows only lets the foreground thread give the focus away: borrow its input.
		DWORD nFg = hFg ? GetWindowThreadProcessId(hFg, 0) : 0, nMe = GetCurrentThreadId();
		// (never a window that does not answer: the game would wait with it. Windows calls it
		// hung only after 5 s: 416 stood still for 8 s while another program was starting.)
		DWORD_PTR nAnswer = 0;
		bool bAttached = nFg && nFg != nMe && !IsHungAppWindow(hFg) &&
			SendMessageTimeoutA(hFg, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 150, &nAnswer) && AttachThreadInput(nMe, nFg, TRUE);
		SetForegroundWindow(hWnd);
		BringWindowToTop(hWnd);
		if (bAttached)
			AttachThreadInput(nMe, nFg, FALSE);
	}
	if (GetForegroundWindow() != hWnd)
	{
		CryLogAlways("[Coop] window: could not make the game the active window");
		return;
	}
	if (nMessages == 2)
	{
		SendMessage(hWnd, WM_ACTIVATEAPP, FALSE, 0);
		SendMessage(hWnd, WM_ACTIVATE, MAKEWPARAM(WA_INACTIVE, 0), 0);
	}
	if (nMessages)
	{
		SendMessage(hWnd, WM_ACTIVATEAPP, TRUE, 0);
		SendMessage(hWnd, WM_ACTIVATE, MAKEWPARAM(WA_ACTIVE, 0), 0);
	}
	SetFocus(hWnd);
	// What the game does when it gets the focus back: take the mouse and keyboard.
	if (pInput)
	{
		pInput->ClearKeyState();
		pInput->SetMouseExclusive(true);
		pInput->SetKeyboardExclusive(true);
	}
	CryLogAlways("[Coop] window activated");
}

// For the waiting loop of a lost display (CoopGamma.cpp).
void CoopActivateGame(HWND hWnd, bool bBothMessages)
{
	CoopActivateWindow(hWnd, 0, bBothMessages ? 2 : 1);
}

static LRESULT CALLBACK CoopWndProc(HWND hWnd, UINT nMsg, WPARAM wParam, LPARAM lParam)
{
	if (s_bForceBorderless && hWnd == s_hBorderlessWnd)
	{
		if (nMsg == WM_STYLECHANGING && lParam)
		{
			STYLESTRUCT *pSS = (STYLESTRUCT *)lParam;
			if (wParam == (WPARAM)GWL_STYLE)
				pSS->styleNew = (pSS->styleNew & ~kFrameStyles) | WS_POPUP;
			else if (wParam == (WPARAM)GWL_EXSTYLE)
				pSS->styleNew &= ~kFrameExStyles;
		}
		else if (nMsg == WM_WINDOWPOSCHANGING && lParam && !IsIconic(hWnd))
		{
			WINDOWPOS *pWP = (WINDOWPOS *)lParam;
			if (!(pWP->flags & SWP_NOMOVE) || !(pWP->flags & SWP_NOSIZE))
			{
				pWP->x = s_rcMonitor.left;
				pWP->y = s_rcMonitor.top;
				pWP->cx = s_rcMonitor.right - s_rcMonitor.left;
				pWP->cy = s_rcMonitor.bottom - s_rcMonitor.top;
				pWP->flags &= ~(SWP_NOMOVE | SWP_NOSIZE);
			}
		}
	}
	return CallWindowProc(s_pfnOrigWndProc, hWnd, nMsg, wParam, lParam);
}

static void HookWindow(HWND hWnd)
{
	if (s_hBorderlessWnd == hWnd && s_pfnOrigWndProc)
		return;
	WNDPROC pfnCur = (WNDPROC)GetWindowLongPtr(hWnd, GWLP_WNDPROC);
	if (pfnCur == CoopWndProc)
		return;
	s_pfnOrigWndProc = pfnCur;
	s_hBorderlessWnd = hWnd;
	SetWindowLongPtr(hWnd, GWLP_WNDPROC, (LONG_PTR)CoopWndProc);
}

//////////////////////////////////////////////////////////////////////
// From fullscreen to a borderless window without a start of the game, the renderer makes the
// picture at most the desktop less 16 x 32 (room for a window's frame, ChangeResolution in
// DriverD3D9.cpp) and keeps that as the resolution: 1264x688 on a 1280x720 screen, blurred by the
// scaling. A borderless window needs no room. So for the one call that changes it (the start of
// the frame after the setting changed) the desktop size in the renderer is that much bigger. The
// two numbers stand in the renderer's object shortly before its pointers to the settings r_Width,
// r_Height, r_Fullscreen and r_ColorBits, which are found by their values.
//////////////////////////////////////////////////////////////////////
static int *FindDesktopSize(IRenderer *pRenderer, IConsole *pConsole)
{
	static int *s_pFound = 0;
	static bool s_bLooked = false;
	if (s_bLooked)
		return s_pFound;
	s_bLooked = true;
	ICVar *want[4] = { pConsole->GetCVar("r_Width"), pConsole->GetCVar("r_Height"), pConsole->GetCVar("r_Fullscreen"), pConsole->GetCVar("r_ColorBits") };
	MEMORY_BASIC_INFORMATION mbi;
	if (!want[0] || !want[1] || !want[2] || !want[3] || !VirtualQuery(pRenderer, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT
		|| !(mbi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE)) || (mbi.Protect & PAGE_GUARD))
		return 0;
	ICVar **p = (ICVar **)pRenderer, **pEnd = (ICVar **)((char *)mbi.BaseAddress + mbi.RegionSize) - 4;
	if (pEnd - p > (4 << 20) / (int)sizeof(*p))
		pEnd = p + (4 << 20) / sizeof(*p);
	for (; p < pEnd; p++)
	{
		if (p[0] != want[0] || p[1] != want[1] || p[2] != want[2] || p[3] != want[3])
			continue;
		int *pAt = (int *)p;
		for (int k = 3; k <= 24 && pAt - k > (int *)pRenderer; k++)
			if (pAt[-k] >= 640 && pAt[-k] <= 16384 && pAt[1 - k] >= 400 && pAt[1 - k] <= pAt[-k] * 2)
			{
				s_pFound = pAt - k;
				break;
			}
		break;
	}
	CoopTrack(s_pFound ? "window: the renderer takes the desktop for %dx%d" : "window: the renderer's desktop size was not found, a borderless window can be drawn a little too small",
		s_pFound ? s_pFound[0] : 0, s_pFound ? s_pFound[1] : 0);
	return s_pFound;
}

// Around the start of each frame (Game.cpp).
void CoopFrameStarts(ISystem *pSystem, bool bBefore)
{
	static bool s_bWasFull = false;
	static int *s_pDesk = 0;
	static int s_nDeskW = 0, s_nDeskH = 0, s_nWantW = 0, s_nWantH = 0;
	IConsole *pConsole = pSystem->GetIConsole();
	IRenderer *pRenderer = pSystem->GetIRenderer();
	static ICVar *s_pW = pConsole->GetCVar("r_Width"), *s_pH = pConsole->GetCVar("r_Height"), *s_pFull = pConsole->GetCVar("r_Fullscreen"), *s_pBorderless = pConsole->GetCVar("coop_borderless");
	if (!pRenderer || !s_pW || !s_pH || !s_pFull)
		return;
	if (!bBefore)
	{
		if (s_pDesk)
		{
			s_pDesk[0] = s_nDeskW;
			s_pDesk[1] = s_nDeskH;
			s_pDesk = 0;
			CoopTrack("window: borderless picture %dx%d, asked for %dx%d", pRenderer->GetWidth(), pRenderer->GetHeight(), s_nWantW, s_nWantH);
		}
		s_bWasFull = s_pFull->GetIVal() != 0;
		return;
	}
	if (s_pFull->GetIVal() || !s_pBorderless || !s_pBorderless->GetIVal())
		return;
	s_nWantW = s_pW->GetIVal();
	s_nWantH = s_pH->GetIVal();
	if (!s_bWasFull && s_nWantW == pRenderer->GetWidth() && s_nWantH == pRenderer->GetHeight())
		return;
	ICVar *pPlace = pConsole->GetCVar("coop_window");
	int x, y;
	if (pPlace && sscanf(pPlace->GetString(), "%d %d", &x, &y) == 2)
		return;                  // (a window with a frame)
	s_pDesk = FindDesktopSize(pRenderer, pConsole);
	if (!s_pDesk)
		return;
	s_nDeskW = s_pDesk[0];
	s_nDeskH = s_pDesk[1];
	s_pDesk[0] = max(s_nDeskW, s_nWantW + 16);
	s_pDesk[1] = max(s_nDeskH, s_nWantH + 32);
}

// hud_screendamagefx: the hit blur and tint cover the whole screen (every view).
#define COOP_EFFECT_VARS 5
static const char *s_effectVars[COOP_EFFECT_VARS] = { "r_MotionBlur", "r_Glare", "r_HeatHaze", "r_EnhanceImage", "hud_screendamagefx" };

bool CCoopManager::IsCutscene() const
{
	CXClient *pClient = m_pGame->m_pClient;
	return pClient && pClient->m_CameraParams && pClient->m_CameraParams->nCameraId;
}

void CCoopManager::RestoreScreenEffects()
{
	if (!m_bEffectsOff)
		return;
	IConsole *pConsole = m_pGame->GetSystem()->GetIConsole();
	for (int i = 0; i < COOP_EFFECT_VARS; i++)
	{
		ICVar *pVar = pConsole->GetCVar(s_effectVars[i]);
		if (pVar)
			pVar->Set(m_savedEffects[i]);
	}
	m_bEffectsOff = false;
	CryLogAlways("[Coop] screen effects restored");
}

void CCoopManager::UpdateDisplay()
{
	ISystem *pSystem = m_pGame->GetSystem();
	IConsole *pConsole = pSystem->GetIConsole();

	// Screen effects follow splitscreen.
	bool bWantOff = IsSplitActive() && !coop_split_effects->GetIVal();
	if (bWantOff && !m_bEffectsOff)
	{
		for (int i = 0; i < COOP_EFFECT_VARS; i++)
		{
			ICVar *pVar = pConsole->GetCVar(s_effectVars[i]);
			m_savedEffects[i] = pVar ? pVar->GetIVal() : 0;
			if (pVar && pVar->GetIVal())
				pVar->Set(0);
		}
		m_bEffectsOff = true;
		CryLogAlways("[Coop] splitscreen: motion blur, glare, heat haze, image enhance and the hit blur off (coop_split_effects 1 keeps them)");
	}
	else if (!bWantOff && m_bEffectsOff)
		RestoreScreenEffects();

	// Lights: the engine drops a dynamic light whose owner or room was not drawn
	// in the last view (e_dynamic_light_exact_vis_test), so a lamp player 1 can't
	// see was missing from the other views (Regulator). Off while split.
	{
		static int s_nLightVisSaved = -1;
		ICVar *pLV = pConsole->GetCVar("e_dynamic_light_exact_vis_test");
		bool bWantLV = IsSplitActive() && coop_light_vis && coop_light_vis->GetIVal();
		if (pLV && bWantLV && s_nLightVisSaved < 0)
		{
			s_nLightVisSaved = pLV->GetIVal();
			pLV->ForceSet("0");
			CryLogAlways("[Coop] splitscreen: exact light visibility test off (was %d, coop_light_vis 0 keeps it)", s_nLightVisSaved);
		}
		else if (pLV && !bWantLV && s_nLightVisSaved >= 0)
		{
			char sBuf[16];
			sprintf(sBuf, "%d", s_nLightVisSaved);
			pLV->ForceSet(sBuf);
			s_nLightVisSaved = -1;
			CryLogAlways("[Coop] exact light visibility test restored");
		}
	}

	// Scissor: indoor lamps are drawn as extra light passes clipped to the
	// portal's rectangle, worked out from 0,0 of the screen, not of the view,
	// so they only lit the top-left view (Regulator). Off while split; the
	// scissor test is switched off first (the renderer ignores calls while
	// r_Scissor is 0, so it would stay on).
	{
		static int s_nScissorSaved = -1;
		ICVar *pSc = pConsole->GetCVar("r_Scissor");
		bool bWantSc = IsSplitActive() && coop_light_scissor && coop_light_scissor->GetIVal();
		if (pSc && bWantSc && s_nScissorSaved < 0)
		{
			s_nScissorSaved = pSc->GetIVal();
			if (pSystem->GetIRenderer())
				pSystem->GetIRenderer()->SetScissor();
			pSc->ForceSet("0");
			CryLogAlways("[Coop] splitscreen: renderer scissor off (was %d, coop_light_scissor 0 keeps it)", s_nScissorSaved);
		}
		else if (pSc && !bWantSc && s_nScissorSaved >= 0)
		{
			char sBuf[16];
			sprintf(sBuf, "%d", s_nScissorSaved);
			pSc->ForceSet(sBuf);
			s_nScissorSaved = -1;
			CryLogAlways("[Coop] renderer scissor restored");
		}
	}

	// Player 1's body: hidden again for first person once splitscreen ends.
	if (m_bBodiesForced && !IsSplitActive())
	{
		m_bBodiesForced = false;
		CPlayer *pP1 = GetPlayer(GetP1Id());
		if (pP1 && !pP1->m_pVehicle && pP1->m_bFirstPerson)
			pP1->GetEntity()->DrawCharacter(0, ETY_DRAW_NONE);
	}

	// Keys held when the game lost the focus or opened the menu never come back
	// up (crouch stayed down): forget them when the game is back.
	{
		static bool s_bWasFg = true, s_bWasMenu = false;
		IRenderer *pR = pSystem->GetIRenderer();
		HWND hW = pR ? (HWND)pR->GetHWND() : 0;
		bool bFg = hW && GetForegroundWindow() == hW;
		bool bMenu = m_pGame->m_bMenuOverlay;
		if ((bFg && !s_bWasFg) || (!bMenu && s_bWasMenu))
		{
			IInput *pIn = pSystem->GetIInput();
			if (pIn)
				pIn->ClearKeyState();
		}
		s_bWasFg = bFg;
		s_bWasMenu = bMenu;
	}

	// Borderless window, checked twice a second.
	float fNow = pSystem->GetITimer()->GetAsyncCurTime();
	if (fNow < m_fNextWindowCheck)
		return;
	m_fNextWindowCheck = fNow + 0.5f;
	ICVar *pFullscreen = pConsole->GetCVar("r_Fullscreen");
	IRenderer *pRenderer = pSystem->GetIRenderer();
	if (!pFullscreen || !pRenderer)
		return;
	if (s_nActivateLeft > 0)
	{
		HWND hWnd = (HWND)pRenderer->GetHWND();
		if (hWnd && IsWindow(hWnd))
		{
			s_nActivateLeft--;
			CoopActivateWindow(hWnd, pSystem->GetIInput(), pFullscreen->GetIVal() ? 0 : 2);
			CoopTrack("window: made active (%s)", pFullscreen->GetIVal() ? "fullscreen, no messages" : "in a window");
		}
	}
	// Two copies of the game on one PC: each in its own window at a given place
	// (coop_window "x y"), without the borderless full-screen window.
	{
		ICVar *pWin = pConsole->GetCVar("coop_window");
		int x = 0, y = 0;
		if (pWin && !pFullscreen->GetIVal() && sscanf(pWin->GetString(), "%d %d", &x, &y) == 2)
		{
			static int s_nSet = 0;
			HWND hWnd = (HWND)pRenderer->GetHWND();
			if (hWnd && IsWindow(hWnd) && s_nSet < 3)
			{
				s_nSet++;
				SetWindowPos(hWnd, HWND_NOTOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
			}
			s_bForceBorderless = false;
			return;
		}
	}
	if (!coop_borderless->GetIVal() || pFullscreen->GetIVal())
	{
		// Windowed again: frame back, window the size of the picture, centred.
		s_bForceBorderless = false;
		s_nBorderlessApplied = 0;
		if (m_bBorderlessOn && !pFullscreen->GetIVal())
		{
			HWND hWnd = (HWND)pRenderer->GetHWND();
			if (hWnd && IsWindow(hWnd))
			{
				LONG lStyle = GetWindowLong(hWnd, GWL_STYLE);
				lStyle = (lStyle & ~WS_POPUP) | WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
				SetWindowLong(hWnd, GWL_STYLE, lStyle);
				RECT rc = { 0, 0, pRenderer->GetWidth(), pRenderer->GetHeight() };
				AdjustWindowRect(&rc, lStyle, FALSE);
				int w = rc.right - rc.left, h = rc.bottom - rc.top;
				MONITORINFO mi;
				mi.cbSize = sizeof(mi);
				int x = 0, y = 0;
				if (GetMonitorInfo(MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST), &mi))
				{
					x = mi.rcWork.left + max(0, (int)(mi.rcWork.right - mi.rcWork.left - w) / 2);
					y = mi.rcWork.top + max(0, (int)(mi.rcWork.bottom - mi.rcWork.top - h) / 2);
				}
				SetWindowPos(hWnd, HWND_NOTOPMOST, x, y, w, h, SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
				CryLogAlways("[Coop] normal window %dx%d", pRenderer->GetWidth(), pRenderer->GetHeight());
			}
		}
		m_bBorderlessOn = false;
		return;
	}
	HWND hWnd = (HWND)pRenderer->GetHWND();
	if (!hWnd || !IsWindow(hWnd))
		return;
	// Minimized (or not shown yet): nothing to place; tries are not used up,
	// so the window becomes borderless when it is brought back.
	if (IsIconic(hWnd) || !IsWindowVisible(hWnd))
		return;

	MONITORINFO mi;
	mi.cbSize = sizeof(mi);
	if (!GetMonitorInfo(MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST), &mi))
		return;
	const RECT &rm = mi.rcMonitor;
	LONG lStyle = GetWindowLong(hWnd, GWL_STYLE);
	RECT rw;
	GetWindowRect(hWnd, &rw);
	bool bFramed = (lStyle & (WS_CAPTION | WS_THICKFRAME | WS_BORDER | WS_DLGFRAME)) != 0;
	bool bPlaced = rw.left == rm.left && rw.top == rm.top && rw.right == rm.right && rw.bottom == rm.bottom;
	m_bBorderlessOn = true;
	s_rcMonitor = rm;
	HookWindow(hWnd);
	s_bForceBorderless = true;
	if (!bFramed && bPlaced)
	{
		s_nBorderlessApplied = 0;   // in place: later changes get their tries again
		// The window was changed while it was starting up, so the game never saw
		// itself become the active window and ignored the mouse and keyboard until
		// an alt-tab. Make it the active window once, the way alt-tab does.
		return;
	}
	s_nActivateLeft = 3;   // activate again once it is in place

	// Something still puts the frame back: say so in the log, at most a few times.
	if (++s_nBorderlessApplied > 8)
	{
		if (s_nBorderlessApplied == 9)
			CryLogAlways("[Coop] borderless: the window keeps getting its frame back (style %08x, %d,%d %dx%d); giving up",
				(unsigned)lStyle, (int)rw.left, (int)rw.top, (int)(rw.right - rw.left), (int)(rw.bottom - rw.top));
		return;
	}

	LONG lNew = (lStyle & ~kFrameStyles) | WS_POPUP;
	SetWindowLong(hWnd, GWL_STYLE, lNew);
	LONG lEx = GetWindowLong(hWnd, GWL_EXSTYLE);
	SetWindowLong(hWnd, GWL_EXSTYLE, lEx & ~kFrameExStyles);
	SetWindowPos(hWnd, HWND_TOP, rm.left, rm.top, rm.right - rm.left, rm.bottom - rm.top,
		SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
	CryLogAlways("[Coop] borderless window %dx%d (render size %dx%d)", (int)(rm.right - rm.left), (int)(rm.bottom - rm.top),
		pRenderer->GetWidth(), pRenderer->GetHeight());
}

// A moment after a spawn (or a cutscene's end), a player 2-4 who has not
// moved yet and stands in player 1's view close in front, or inside an NPC or
// a vehicle, is put next to player 1 again (player 1's facing at the spawn can
// still change while the level starts).
// Tester tools: coop_find lists entities (name, class, position) in the
// tracker; coop_warp puts player 1 next to a place or entity and the others
// beside player 1. Both clear themselves.
static bool CoopHasText(const char *sz, const char *szFind)
{
	if (!sz)
		return false;
	char a[128], b[128];
	int i;
	for (i = 0; sz[i] && i < 127; i++) a[i] = (char)tolower((unsigned char)sz[i]);
	a[i] = 0;
	for (i = 0; szFind[i] && i < 127; i++) b[i] = (char)tolower((unsigned char)szFind[i]);
	b[i] = 0;
	return strstr(a, b) != 0;
}

void CCoopManager::UpdateWarp()
{
	if (m_bGuest)
	{
		// Online, on a joined PC: only "view", "skin:1", "freeze:N", "stackleak:N" and "displaylost:N" are this PC's own business.
		if (coop_event && coop_event->GetString() && stricmp(coop_event->GetString(), "view") == 0)
		{
			coop_event->Set("");
			CoopNetTestView();
		}
		else if (!g_coopEvents.empty())
		{
			if (strnicmp(g_coopEvents.front().c_str(), "view", 4) == 0)
				CoopNetTestView();
			else if (strnicmp(g_coopEvents.front().c_str(), "skin:", 5) == 0)
				TestSkin(g_coopEvents.front().c_str() + 5);
			else if (strnicmp(g_coopEvents.front().c_str(), "freeze:", 7) == 0)
			{
				int n = CLAMP(atoi(g_coopEvents.front().c_str() + 7), 1, 90);
				CoopTrack("event 'freeze': the game stands still for %d s", n);
				Sleep(n * 1000);
			}
			else if (strnicmp(g_coopEvents.front().c_str(), "stackleak:", 10) == 0)
				CoopStackTestLeak(atoi(g_coopEvents.front().c_str() + 10));
			else if (strnicmp(g_coopEvents.front().c_str(), "displaylost:", 12) == 0)
				CoopDisplayTestLost(atoi(g_coopEvents.front().c_str() + 12));
			else if (stricmp(g_coopEvents.front().c_str(), "breakbody:1") == 0)
				BreakBody(0);                    // (their own)
			else
				CoopTrack("event '%s': only the host can do that", g_coopEvents.front().c_str());
			g_coopEvents.erase(g_coopEvents.begin());
		}
		return;
	}
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	if (!pES || !IsCoopOn())
		return;
	if (coop_find && coop_find->GetString() && coop_find->GetString()[0])
	{
		char szFind[128];
		strncpy(szFind, coop_find->GetString(), sizeof(szFind) - 1);
		szFind[sizeof(szFind) - 1] = 0;
		coop_find->Set("");
		int nFound = 0;
		IEntityItPtr pIt = pES->GetEntityIterator();
		IEntity *pE;
		while ((pE = pIt->Next()) != 0 && nFound < 80)
		{
			if (pE->IsGarbage())
				continue;
			if (strcmp(szFind, "*") != 0 && !CoopHasText(pE->GetName(), szFind) && !CoopHasText(pE->GetEntityClassName(), szFind))
				continue;
			Vec3 v = pE->GetPos();
			CoopTrack("find '%s': %s (class %s) at %.1f %.1f %.1f", szFind, pE->GetName(), pE->GetEntityClassName(), v.x, v.y, v.z);
			nFound++;
		}
		CoopTrack("find '%s': %d found%s", szFind, nFound, nFound >= 80 ? " (first 80)" : "");
	}
	if (coop_event && !(coop_event->GetString() && coop_event->GetString()[0]) && !g_coopEvents.empty())
	{
		coop_event->Set(g_coopEvents.front().c_str());
		g_coopEvents.erase(g_coopEvents.begin());
	}
	if (coop_event && coop_event->GetString() && coop_event->GetString()[0])
	{
		char szEv[128];
		strncpy(szEv, coop_event->GetString(), sizeof(szEv) - 1);
		szEv[sizeof(szEv) - 1] = 0;
		coop_event->Set("");
		// (" #2" at the end only makes the same line count as a new one)
		char *pTag = strstr(szEv, " #");
		if (pTag)
			*pTag = 0;
		// Tester: walk:N TARGET, do:N use|pick|kill|drive TARGET (CoopRoute.cpp)
		if (strnicmp(szEv, "walk:", 5) == 0 || strnicmp(szEv, "do:", 3) == 0)
		{
			bool bWalk = szEv[0] == 'w' || szEv[0] == 'W';
			int nP = atoi(szEv + (bWalk ? 5 : 3));
			char *pRest = strchr(szEv, ' ');
			char szKind[16] = "walk", szStep[200];
			if (pRest && !bWalk)
			{
				while (*pRest == ' ') pRest++;
				int k = 0;
				for (; *pRest && *pRest != ' ' && k < 15; k++) szKind[k] = *pRest++;
				szKind[k] = 0;
			}
			_snprintf(szStep, sizeof(szStep), "%s P%d%s%s", szKind, nP, pRest && *pRest ? " " : "", pRest ? pRest : "");
			szStep[sizeof(szStep) - 1] = 0;
			RouteOne(szStep);
			szEv[0] = 0;
		}
		char *pSp = strchr(szEv, ' ');
		if (!szEv[0])
			;   // (done above)
		else if (!pSp && strnicmp(szEv, "levelend", 8) == 0 && !strchr(szEv, '"'))
		{
			char szCode[160];
			_snprintf(szCode, sizeof(szCode), "if (Coop_LevelEnd) then Coop_LevelEnd(\"%s\"); end", szEv[8] == ':' ? szEv + 9 : "next");
			szCode[sizeof(szCode) - 1] = 0;
			RunScript(szCode);
		}
		else if (!pSp && stricmp(szEv, "view") == 0)
			CoopNetTestView();   // F1: first / third person
		else if (!pSp && strnicmp(szEv, "lineup", 6) == 0)
			TestLineUp();
		else if (!pSp && strnicmp(szEv, "explosives:", 11) == 0)
		{
			// Tester: player 1 carries N explosives (shared with the team within a second).
			char szCode[256];
			_snprintf(szCode, sizeof(szCode), "local p = System:GetEntity(%d); if (p) then p.explosives = {}; for i = 1, %d do p.explosives[i] = 1; end end",
				(int)GetP1Id(), CLAMP(atoi(szEv + 11), 0, 4));
			szCode[sizeof(szCode) - 1] = 0;
			RunScript(szCode);
			CoopTrack("event '%s': set for player 1", szEv);
		}
		else if (!pSp && strnicmp(szEv, "down:", 5) == 0)
		{
			// Tester: player N goes down (revive test without enemies), through the
			// game's own damage path, god mode set aside for this one hit.
			int n = atoi(szEv + 5) - 1;
			EntityId id = (n == 0) ? GetP1Id() : ((n > 0 && n < COOP_MAX_PLAYERS && m_players[n].bActive) ? m_players[n].id : 0);
			if (n < 0 || n >= COOP_MAX_PLAYERS || !id)
				CoopTrack("event '%s': no player %d", szEv, n + 1);
			else
			{
				char szCode[512];
				_snprintf(szCode, sizeof(szCode), "local p = System:GetEntity(%d); if (p and p.cnt and GameRules and GameRules.ApplyDamage) then"
					" local g = g_CoopGod; g_CoopGod = 0; g_CoopTestHit = 1; GameRules:ApplyDamage(p, p.cnt.health + p.cnt.armor + 10, \"normal\"); g_CoopTestHit = 0; g_CoopGod = g; end", (int)id);
				szCode[sizeof(szCode) - 1] = 0;
				RunScript(szCode);
				CoopTrack("event '%s': player %d downed for a test", szEv, n + 1);
			}
		}
		else if (!pSp && strnicmp(szEv, "skin:", 5) == 0)
			TestSkin(szEv + 5);
		else if (!pSp && strnicmp(szEv, "option:", 7) == 0)
			TestMenuOption(szEv + 7);
		else if (!pSp && (stricmp(szEv, "load") == 0 || strnicmp(szEv, "load:", 5) == 0))
			TestLoadSave(szEv[4] ? szEv + 5 : "");
		else if (!pSp && stricmp(szEv, "mainmenu") == 0)
		{
			// Tester: what the pause menu's MAIN MENU does, with the menu up as it is then.
			CoopTrack("event '%s': pause menu, then MAIN MENU", szEv);
			if (!m_pGame->m_bMenuOverlay)
				RunScript("Game:SendMessage(\"Switch\");");
			m_nEndGameFrame = m_nFrame + 60;
		}
		else if (!pSp && strnicmp(szEv, "breakbody:", 10) == 0)
		{
			// Tester: player N's speed is no number (run 429, Swamp; CPlayer::CoopSoundBody).
			int n = atoi(szEv + 10) - 1;
			CPlayer *pBreak = n >= 0 && n < COOP_MAX_PLAYERS && (n == 0 || m_players[n].bActive) ? GetPlayer(n == 0 ? GetP1Id() : m_players[n].id) : 0;
			if (pBreak)
				pBreak->CoopBreakBody();
			CoopTrack("event '%s': %s", szEv, pBreak ? "that player's speed is no number now" : "no such player");
		}
		else if (!pSp && strnicmp(szEv, "displaylost:", 12) == 0)
			CoopDisplayTestLost(atoi(szEv + 12));
		else if (!pSp && stricmp(szEv, "memory") == 0)
			CoopMemorySay(m_pGame->GetSystem()->GetIScriptSystem(), true);
		else if (!pSp && stricmp(szEv, "gesture") == 0)
			RunScript("if (Coop_TestGesture) then Coop_TestGesture(); end");
		else if (!pSp && stricmp(szEv, "gesturedirect") == 0)
		{
			// Tester: the same enemy as "gesture", past the engine's AI (which may drop a request).
			RunScript("g_CoopGestureId = 0; if (Coop_TestGesture) then Coop_TestGesture(1); end");
			int nId = 0;
			CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopGestureId", nId);
			IEntity *pE = nId > 0 ? m_pGame->GetSystem()->GetIEntitySystem()->GetEntity((EntityId)nId) : 0;
			IUnknownProxy *pProxy = pE && pE->GetAI() ? pE->GetAI()->GetProxy() : 0;
			CXPuppetProxy *pPuppet = 0;
			if (pProxy && pProxy->QueryProxy(AIPROXY_PUPPET, (void **)&pPuppet) && pPuppet)
				pPuppet->SendAuxSignal(100, "CALL_REINFORCEMENTS");
			else
				CoopTrack("gesture: cannot be asked directly");
		}
		else if (!pSp && strnicmp(szEv, "keeppacks:", 10) == 0)
		{
			g_bCoopKeepPacks = atoi(szEv + 10) != 0;
			CoopTrack("event '%s': voice and gesture packs are %s", szEv, g_bCoopKeepPacks ? "kept for good (as in the original game)" : "let go of with their people");
		}
		else if (!pSp && strnicmp(szEv, "stackleak:", 10) == 0)
			CoopStackTestLeak(atoi(szEv + 10));
		else if (!pSp && strnicmp(szEv, "gammahang:", 10) == 0)
			CoopGammaTestHang(atoi(szEv + 10));
		else if (!pSp && strnicmp(szEv, "freeze:", 7) == 0)
		{
			// Tester: the game stands still for N seconds (the freeze notes, CoopWatchdog.cpp).
			int n = atoi(szEv + 7);
			n = n < 1 ? 1 : (n > 90 ? 90 : n);
			CoopTrack("event '%s': the game stands still for %d s", szEv, n);
			Sleep(n * 1000);
		}
		else if (!pSp)
			CoopTrack("event '%s': give \"EntityName EventName\", levelend[:Level] or down:N", szEv);
		else
		{
			*pSp = 0;
			char szCode[256];
			_snprintf(szCode, sizeof(szCode), "if (Coop_FireEvent) then Coop_FireEvent(\"%s\", \"%s\"); end", szEv, pSp + 1);
			szCode[sizeof(szCode) - 1] = 0;
			if (!strchr(szEv, '"') && !strchr(pSp + 1, '"'))
				RunScript(szCode);
		}
	}
	if (coop_why && coop_why->GetString() && coop_why->GetString()[0])
	{
		coop_why->Set("");
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive)
			{
				char sz[96];
				_snprintf(sz, sizeof(sz), "if (Coop_VehicleEntryWhy) then Coop_VehicleEntryWhy(%d, \"why P%d\"); end", (int)(i == 0 ? GetP1Id() : m_players[i].id), i + 1);
				RunScript(sz);
			}
	}
	// The mutants' behaviours load late (with their characters): their
	// signal log is set up again every few seconds (once per behaviour).
	{
		static float s_fNextAILog = 0;
		if (Now() >= s_fNextAILog)
		{
			s_fNextAILog = Now() + 5.0f;
			RunScript("if (Coop_PatchAILog and AIBehaviour) then Coop_PatchAILog(); end");
		}
	}
	// A new level or load: the settings file is read again a moment later, so
	// its coop_warp / coop_find lines run there too.
	{
		static int s_nSeenLevel = -1;
		static int s_nSeenGen = -1;
		static float s_fRereadAt = 0;
		// (a new game of the same level: a new player 1 body)
		if (m_nLevelCounter != s_nSeenLevel || m_nSpawnGen != s_nSeenGen)
		{
			if (s_nSeenLevel >= 0 && m_nLevelCounter != s_nSeenLevel)
				CoopTrack("new level, load or game seen (level count %d, spawns %d): the settings file is read again in 6 s", m_nLevelCounter, m_nSpawnGen);
			// (read again once per level or load: players 2-4 spawning after the
			// intro changed the spawn count and read it a second time, b133)
			if (m_nLevelCounter != s_nSeenLevel)
				s_fRereadAt = Now() + 6.0f;
			s_nSeenLevel = m_nLevelCounter;
			s_nSeenGen = m_nSpawnGen;
			static int s_nStartLevel = -1;
			static float s_fStartAt = 0;
			// (the spawn count changes again as players 2-4 spawn: one line a start;
			// real time, the game clock restarts at each level or load)
			float fReal = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
			// Once per level or load (every start or load counts a level): players
			// 2-4 can spawn after the intro, 15 s later (b132 logged it twice).
			bool bNewStart = m_nLevelCounter != s_nStartLevel || fReal < s_fStartAt;
			if (bNewStart)
				CoopTrack("shader compiler: ran %d times since the game was started, %d results kept from before, %d of them \"nothing came out\"", g_nCoopShaderRuns, g_nCoopShaderKept, g_nCoopShaderNone);
			if (bNewStart)
			CoopTrack("level start: %d players, friendly fire %s, enemy health x%.2f, test cheats %s (god %s, ammo %s, damage x%s, as in effect)", GetPlayerCount(),
				(coop_friendly_fire && coop_friendly_fire->GetIVal()) ? "ON" : "OFF", GetEnemyHealthScale(),
				(coop_test_cheats && coop_test_cheats->GetIVal()) ? "ON" : "OFF",
				(coop_test_cheats && coop_test_cheats->GetIVal()) || (coop_god && coop_god->GetIVal()) ? "1" : "0",
				(coop_test_cheats && coop_test_cheats->GetIVal()) || (coop_test_ammo && coop_test_ammo->GetIVal()) ? "1" : "0",
				(coop_test_cheats && coop_test_cheats->GetIVal() && (!coop_test_damage || coop_test_damage->GetFVal() < 10.0f)) ? "10" : (coop_test_damage ? coop_test_damage->GetString() : "1"));
			if (bNewStart && coop_test_cheats && coop_test_cheats->GetIVal())
			{
				_snprintf(m_szNotice, sizeof(m_szNotice), "TEST CHEATS ON (god mode, infinite ammo, 10x damage) - F6 or the co-op game page turns them off");
				m_fNoticeTime = Now(); m_nNoticeSlot = -1;
			}
			s_nStartLevel = m_nLevelCounter;
			s_fStartAt = fReal;
		}
		if (s_fRereadAt > 0 && Now() >= s_fRereadAt && IsGameRunning() && !IsCutscene())
		{
			s_fRereadAt = 0;
			CoopTrack("settings file read again for the new level or load (its coop_warp / coop_find lines run again)");
			LoadCoopSettings();
		}
	}
	if (m_fWarpRetryAt > 0 && Now() >= m_fWarpRetryAt)
	{
		m_fWarpRetryAt = 0;
		coop_warp->Set(m_szWarpRetry.c_str());
	}
	if (coop_warp_player && coop_warp_player->GetString() && coop_warp_player->GetString()[0])
	{
		char szW[128];
		strncpy(szW, coop_warp_player->GetString(), sizeof(szW) - 1);
		szW[sizeof(szW) - 1] = 0;
		coop_warp_player->Set("");
		int nWho = atoi(szW);
		const char *szTarget = strchr(szW, ' ');
		if (nWho < 1 || nWho > COOP_MAX_PLAYERS || !szTarget || !m_players[nWho - 1].bActive)
			CoopTrack("warp_player '%s': give \"N target\" with N an active player 1-4", szW);
		else
			WarpOne(nWho - 1, szTarget + 1, 1);
	}
	if (!coop_warp || !coop_warp->GetString() || !coop_warp->GetString()[0])
		return;
	char szWarp[128];
	strncpy(szWarp, coop_warp->GetString(), sizeof(szWarp) - 1);
	szWarp[sizeof(szWarp) - 1] = 0;
	coop_warp->Set("");
	CPlayer *pP1 = GetPlayer(GetP1Id());
	static string s_szWaiting;
	static int s_nTries = 0;
	// (in a vehicle: 3 tries, then WarpOne gets them out; Fort starts in a boat, the warp never came on b262)
	bool bSeated = pP1 && pP1->m_pVehicle && !(s_szWaiting == szWarp && s_nTries >= 3);
	if (!pP1 || !pP1->IsAlive() || bSeated || IsCutscene())
	{
		// tried again every 2 s for a minute (a level that starts in a boat
		// or a cutscene)
		if (s_szWaiting != szWarp)
		{
			s_szWaiting = szWarp;
			s_nTries = 0;
		}
		if (++s_nTries <= 30)
		{
			m_szWarpRetry = szWarp;
			m_fWarpRetryAt = Now() + 2.0f;
		}
		CoopTrack("warp '%s' waiting (try %d): player 1 is %s", szWarp, s_nTries,
			!pP1 ? "not there yet" : !pP1->IsAlive() ? "down" : pP1->m_pVehicle ? "in a vehicle" : "in a cutscene (the level's intro: the warp runs once it ends)");
		return;
	}
	s_szWaiting = "";
	// Player 1 first (a vehicle: the driver's door), then the others: a
	// vehicle's other doors (gunner, passengers), else beside player 1.
	if (!WarpOne(0, szWarp, 1))
		return;
	m_nP1PosLevel = -1;   // no "follow player 1's teleport" for this
	m_fNoFollowUntil = Now() + 2.0f;
	int nDoor = 2;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive)
		{
			if (m_pWarpVehicle && WarpOne(i, szWarp, nDoor))
			{
				nDoor++;
				continue;
			}
			CPlayer *pi = GetPlayer(m_players[i].id);
			if (pi && m_players[i].idRide)
				EndRide(i, pi, "warp");
			m_players[i].fNextTeleport = 0;
			TeleportToP1(i);
		}
}

// Finds a warp target: "x y z", an entity name, or "class:Name[:n]".
IEntity *CCoopManager::FindWarpTarget(const char *szWarp, Vec3 &vTo, bool &bFound)
{
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	bFound = false;
	float x, y, z;
	if (sscanf(szWarp, "%f %f %f", &x, &y, &z) == 3)
	{
		vTo = Vec3(x, y, z);
		bFound = true;
		return 0;
	}
	IEntity *pTarget = 0;
	if (strncmp(szWarp, "class:", 6) == 0)
	{
		char szClass[96];
		strncpy(szClass, szWarp + 6, sizeof(szClass) - 1);
		szClass[sizeof(szClass) - 1] = 0;
		int nWant = 1;
		char *pColon = strchr(szClass, ':');
		if (pColon)
		{
			*pColon = 0;
			nWant = atoi(pColon + 1);
			if (nWant < 1) nWant = 1;
		}
		int nSeen = 0;
		IEntityItPtr pIt = pES->GetEntityIterator();
		IEntity *pE;
		while ((pE = pIt->Next()) != 0)
			if (!pE->IsGarbage() && pE->GetEntityClassName() && stricmp(pE->GetEntityClassName(), szClass) == 0 && ++nSeen == nWant)
			{
				pTarget = pE;
				break;
			}
	}
	else if (strncmp(szWarp, "id:", 3) == 0)
		pTarget = pES->GetEntity((EntityId)atoi(szWarp + 3));
	else
		pTarget = pES->GetEntity(szWarp);
	if (pTarget)
	{
		vTo = pTarget->GetPos();
		bFound = true;
	}
	return pTarget;
}

// One player to a warp target. A vehicle: at the "in" spot of door nDoor
// (1 = driver), where the game lets them get in with USE.
bool CCoopManager::WarpOne(int nSlot, const char *szWarp, int nDoor)
{
	m_pWarpVehicle = 0;
	CPlayer *pPl = GetPlayer(nSlot == 0 ? GetP1Id() : m_players[nSlot].id);
	if (pPl && pPl->IsAlive() && !m_players[nSlot].bDowned && pPl->m_pVehicle && pPl->GetEntity())
	{
		// in a game seat: out first (as USE would)
		char szLeave[96];
		_snprintf(szLeave, sizeof(szLeave), "if (Coop_LeaveVehicle) then Coop_LeaveVehicle(%d); end", (int)pPl->GetEntity()->GetId());
		RunScript(szLeave);
		CoopTrack("warp '%s': P%d out of the vehicle seat first: %s", szWarp, nSlot + 1, pPl->m_pVehicle ? "still seated" : "out");
	}
	if (!pPl || !pPl->IsAlive() || m_players[nSlot].bDowned || pPl->m_pVehicle)
	{
		CoopTrack("warp '%s': P%d is down or in a vehicle", szWarp, nSlot + 1);
		return false;
	}
	if (m_players[nSlot].idRide)
		EndRide(nSlot, pPl, "warp");
	if (nSlot == 0)
	{
		m_nP1PosLevel = -1;   // a tester warp of player 1: the others don't follow
		m_fNoFollowUntil = Now() + 2.0f;
	}
	Vec3 vTo;
	bool bFound = false;
	IEntity *pTarget = FindWarpTarget(szWarp, vTo, bFound);
	if (!bFound)
	{
		CoopTrack("warp '%s': nothing found (coop_find lists names and classes)", szWarp);
		return false;
	}
	IEntity *pMe = pPl->GetEntity();
	const char *szHow = "at the place";
	if (pTarget)
	{
		char szCode[160];
		_snprintf(szCode, sizeof(szCode), "g_CoopDoorOk = 0; g_CoopIsVehicle = 0; g_CoopUnusable = 0; if (Coop_DoorSpot) then g_CoopDoorOk = Coop_DoorSpot(%d, %d); end", (int)pTarget->GetId(), nDoor);
		RunScript(szCode);
		int nOk = 0, nIsVehicle = 0;
		float dx = 0, dy = 0, dz = 0;
		IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
		bool bVehicle = CoopGetNumber(pSS, "g_CoopIsVehicle", nIsVehicle) && nIsVehicle;
		if (bVehicle && CoopGetNumber(pSS, "g_CoopDoorOk", nOk) && nOk && CoopGetNumber(pSS, "g_CoopDoorX", dx) && CoopGetNumber(pSS, "g_CoopDoorY", dy) && CoopGetNumber(pSS, "g_CoopDoorZ", dz))
		{
			m_pWarpVehicle = pTarget;
			// on the ground below the door (the helper is at seat height)
			Vec3 vDoor(dx, dy, dz);
			IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
			ray_hit hit;
			if (pW && pW->RayWorldIntersection(vectorf(vDoor + Vec3(0, 0, 0.5f)), vectorf(Vec3(0, 0, -4.0f)),
				ent_terrain | ent_static, rwi_stop_at_pierceable, &hit, 1, pTarget->GetPhysics(), pMe->GetPhysics()) > 0)
				vDoor.z = hit.pt.z;
			// a boat's door over water: at the surface, not on the sea bed
			I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
			float fWater = p3D ? p3D->GetWaterLevel(&vDoor) : -1e6f;
			if (vDoor.z < fWater - 0.3f)
				vDoor.z = fWater - 0.3f;
			pMe->SetPos(vDoor + Vec3(0, 0, 0.1f));
			szHow = "at a door";
		}
		else
		{
			Vec3 vFree;
			// Never into a vehicle's body when no place is free (b130: players
			// put 1 m from Rebellion's Buggy7 shoved it down into the water):
			// clear of its box, a side for each player.
			Vec3 vPut = vTo;
			if (bVehicle)
			{
				Vec3 vLo, vHi;
				pTarget->GetBBox(vLo, vHi);
				float fR = 0.5f * sqrtf((vHi.x - vLo.x) * (vHi.x - vLo.x) + (vHi.y - vLo.y) * (vHi.y - vLo.y)) + 0.8f;
				float a = DEG2RAD(pTarget->GetAngles().z) + gf_PI * 0.5f * (float)nSlot;
				vPut = Vec3(0.5f * (vLo.x + vHi.x) + cry_cosf(a) * fR, 0.5f * (vLo.y + vHi.y) + cry_sinf(a) * fR, vTo.z + 0.5f);
			}
			pMe->SetPos(vPut + Vec3(0, 0, 0.3f));
			if (FindFreeSpot(pTarget, pMe, 90.0f, bVehicle ? 2.6f : 1.7f, vFree) >= 0 || FindFreeSpot(pTarget, pMe, -90.0f, bVehicle ? 2.6f : 1.7f, vFree) >= 0)
				pMe->SetPos(vFree);
			int nUnusable = 0;
			szHow = (bVehicle && CoopGetNumber(pSS, "g_CoopUnusable", nUnusable) && nUnusable) ? "beside it (the level made it unusable: bUsable 0, not drivable in single player either)" : "beside it";
			if (bVehicle)
				m_pWarpVehicle = pTarget;
		}
	}
	else
		pMe->SetPos(vTo + Vec3(0, 0, 0.3f));
	CoopTrack("warp '%s': P%d %s (door %d) at %.1f %.1f %.1f", szWarp, nSlot + 1, szHow, nDoor, pMe->GetPos().x, pMe->GetPos().y, pMe->GetPos().z);
	return true;
}

// Things this mod updates every frame whatever the engine thinks of their
// visibility: entity -> its own update level and when it was last wanted.
struct SForcedUpdate { int nLevel; DWORD dwWanted; };
static std::map<EntityId, SForcedUpdate> s_forced;
static int s_nForcedLevel = -1;
static int s_nViewIds = 0;        // render frame ids from the first view's to the last one used this frame

static void ForceUpdate(IEntity *pE)
{
	std::map<EntityId, SForcedUpdate>::iterator it = s_forced.find(pE->GetId());
	if (it != s_forced.end())
	{
		it->second.dwWanted = GetTickCount();
		return;
	}
	EEntityUpdateVisLevel e = pE->GetUpdateVisLevel();
	if (e == eUT_Never || e == eUT_PhysicsPostStep || e == eUT_Unconditional)
		return;
	SForcedUpdate f;
	f.nLevel = (int)e;
	f.dwWanted = GetTickCount();
	s_forced[pE->GetId()] = f;
	pE->SetUpdateVisLevel(eUT_Unconditional);
}

// Back to the game's own setting: not wanted for two seconds.
static void ReleaseForced(IEntitySystem *pES, int nLevelCounter)
{
	if (s_nForcedLevel != nLevelCounter)
	{
		s_nForcedLevel = nLevelCounter;
		s_forced.clear();
	}
	DWORD dwNow = GetTickCount();
	std::map<EntityId, SForcedUpdate>::iterator it = s_forced.begin();
	while (it != s_forced.end())
	{
		if (dwNow - it->second.dwWanted < 2000)
		{
			++it;
			continue;
		}
		IEntity *pE = pES->GetEntity(it->first);
		if (pE && pE->GetUpdateVisLevel() == eUT_Unconditional)
			pE->SetUpdateVisLevel((EEntityUpdateVisLevel)it->second.nLevel);
		s_forced.erase(it++);
	}
}

// The last frame count at which this room, or one next to it, was seen.
static int RoomSeenAt(IVisArea *pArea, bool bNeighbours)
{
	int nSeen = pArea->GetVisFrameId();
	if (bNeighbours)
	{
		IVisArea *areas[64];
		int nAreas = pArea->GetVisAreaConnections(areas, 64);
		for (int i = 0; i < nAreas && i < 64; i++)
			if (areas[i] && areas[i]->GetVisFrameId() > nSeen)
				nSeen = areas[i]->GetVisFrameId();
	}
	return nSeen;
}

// Who was seen in any view of the last picture (entities with an animated body).
static std::set<EntityId> s_seenBodies;

static int s_nSeenFrom = 0;       // frame count of the first view of the last picture

bool CCoopManager::LightRoomSeen(IEntityRender *pEnt, bool bNeighbours)
{
	IVisArea *pArea = pEnt->GetEntityVisArea();
	return !pArea || RoomSeenAt(pArea, bNeighbours) >= s_nSeenFrom;
}

int CCoopManager::GetViewFrameIds()
{
	return IsSplitActive() ? s_nViewIds : 0;
}

// The engine counts render frames, and takes what was drawn a few counts ago as
// out of sight: a lamp whose room was not drawn in the last 2 counts is not lit in
// the next picture, a character not drawn in the last 8 is not animated. With one
// view that is right. Here every view counts, and so does every mirror picture
// (water, glass, metal) a view needs, and those are made only every now and then.
// So whether the FIRST view's lamps and characters still counted as seen changed
// from picture to picture with what the LAST view was looking at: rooms and the
// people in them went dark and bright again in player 1's view. After the last
// view, whatever was seen in any view of this frame is marked as seen now.
// nFirstId: the frame count of the first view.
void CCoopManager::KeepSeenThings(int nFirstId)
{
	ISystem *pSystem = m_pGame->GetSystem();
	IEntitySystem *pES = pSystem->GetIEntitySystem();
	const int nNow = pSystem->GetIRenderer()->GetFrameID();
	s_nViewIds = nNow - nFirstId;
	s_nSeenFrom = nFirstId;
	s_seenBodies.clear();
	if (!pES || s_nViewIds < 1 || s_nViewIds > 1000)
		return;
	const bool bKeep = !coop_keep_seen || coop_keep_seen->GetIVal() != 0;
	int nLamps = 0, nBodies = 0;       // those the engine would have dropped this time
	IEntityItPtr pIt = pES->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		if (pE->IsGarbage())
			continue;
		const EEntityUpdateVisLevel e = pE->GetUpdateVisLevel();
		const int nDrawn = pE->GetDrawFrame(0);
		if (nDrawn >= nFirstId && pE->GetCharInterface() && pE->GetCharInterface()->GetCharacter(0))
			s_seenBodies.insert(pE->GetId());
		if (e == eUT_PotVisible)
		{
			// (lamps, smoke and the like; outdoors the engine goes by the time, not by the count)
			IVisArea *pArea = pE->GetEntityVisArea();
			if (!pArea)
				continue;
			CDLight *pLight = pE->GetLight();
			int nSeen = RoomSeenAt(pArea, pLight && !(pLight->m_Flags & DLF_THIS_AREA_ONLY));
			if (nSeen < nFirstId && nDrawn < nFirstId)
				continue;
			if (pLight && nNow - nSeen >= 2 && nNow - nDrawn >= MAX_FRAME_ID_STEP_PER_FRAME)
				nLamps++;
			if (bKeep)
				pE->SetDrawFrame(nNow, 0);
		}
		else if (nDrawn >= nFirstId && e != eUT_Unconditional && pE->GetCharInterface() && pE->GetCharInterface()->GetCharacter(0))
		{
			if (nNow - nDrawn >= MAX_FRAME_ID_STEP_PER_FRAME)
				nBodies++;
			if (bKeep)
				ForceUpdate(pE);
		}
		else if (e == eUT_Unconditional && nDrawn >= nFirstId && s_forced.find(pE->GetId()) != s_forced.end())
			ForceUpdate(pE);
	}
	ReleaseForced(pES, m_nLevelCounter);

	// Tracker, every 10 seconds if there was anything: how often it would have shown.
	static DWORD s_dwLogAt = 0;
	static int s_nFrames = 0, s_nLampFrames = 0, s_nLampMost = 0, s_nBodyFrames = 0, s_nBodyMost = 0, s_nIdsMost = 0, s_nChanges = 0, s_nLampsLast = 0;
	s_nFrames++;
	s_nLampFrames += nLamps ? 1 : 0;
	s_nBodyFrames += nBodies ? 1 : 0;
	s_nChanges += nLamps != s_nLampsLast ? 1 : 0;
	s_nLampsLast = nLamps;
	s_nLampMost = max(s_nLampMost, nLamps);
	s_nBodyMost = max(s_nBodyMost, nBodies);
	s_nIdsMost = max(s_nIdsMost, s_nViewIds);
	DWORD dwNow = GetTickCount();
	if (dwNow - s_dwLogAt < 10000)
		return;
	s_dwLogAt = dwNow;
	if (s_nLampFrames || s_nBodyFrames)
		CoopTrack("seen in another view: %d pictures, up to %d frame counts each; lamps the engine would %s: in %d pictures (up to %d lamps, changed %d times); characters: in %d pictures (up to %d)",
			s_nFrames, s_nIdsMost + 1, bKeep ? "have switched off, kept on" : "switch off, NOT kept (coop_keep_seen 0)", s_nLampFrames, s_nLampMost, s_nChanges, s_nBodyFrames, s_nBodyMost);
	s_nFrames = s_nLampFrames = s_nLampMost = s_nBodyFrames = s_nBodyMost = s_nIdsMost = s_nChanges = 0;
}

// How often the engine moves the bones of a body (CryCharInstance::Update) goes by ONE
// camera, player 1's: in every picture if that camera sees it within 64 m; else only
// when (render frame count & 3 or & 7) equals the same bits of the body's own number, or
// 0.25 s have passed. Every split view uses up frame counts, so with 4 views the count
// goes up by 4 a picture and for some bodies the bits NEVER match: those move 4 times a
// second, right beside others that move normally, however near they are to player 2-4
// (seen by Vortex in player 3's view). So whoever any view saw is moved here first, with
// a place right in front of the camera and no size, which the engine always moves in
// full; its own call later in the same picture then finds nothing left to do.
static void MoveBones(IEntity *pE, bool bThing)
{
	IEntityCharacter *pCI = pE->GetCharInterface();
	if (!pCI)
		return;
	CCamera &cam = GetISystem()->GetViewCamera();
	const Vec3 vNear = cam.GetPos() + ConvertToRadAngles(cam.GetAngles()) * 5.0f;
	for (int i = 0; i < 2; i++)       // body, weapon in hand
	{
		ICryCharInstance *pChar = pCI->GetCharacter(i);
		// (things with a limp body are left to the engine: bones and physics go together)
		if (pChar && (pChar->GetFlags() & CS_FLAG_UPDATE) && !(bThing && pChar->GetCharacterPhysics()))
			pChar->Update(vNear, 0);
	}
}

void CCoopManager::AnimateSeen(IEntity *pE)
{
	if (!IsSplitActive() || !coop_smooth_anim || !coop_smooth_anim->GetIVal())
		return;
	if (s_seenBodies.find(pE->GetId()) != s_seenBodies.end() || GetSlotOfEntity(pE->GetId()) >= 0)
		MoveBones(pE, false);
}

void CCoopManager::AnimateSeenThings()
{
	if (!IsSplitActive() || !coop_smooth_anim || !coop_smooth_anim->GetIVal())
		return;
	for (std::set<EntityId>::iterator it = s_seenBodies.begin(); it != s_seenBodies.end(); ++it)
	{
		// (people were moved in their own update, in the right order with their physics)
		IEntity *pE = GetEntity(*it);
		if (pE && !pE->IsGarbage() && !GetPlayer(*it) && pE->NeedUpdate() && s_forced.find(*it) != s_forced.end())
			MoveBones(pE, true);
	}
}

// Tracker, every 10 s: how many of the pictures in which a living person was seen
// really showed a new pose. Near 100% is right; the fault above shows as about 4 poses
// a second and up to 250 ms and more without one.
void CCoopManager::WatchPoses()
{
	struct SPose { Vec3 vHand, vPos; float fAt, fLongest; int nSeen, nNew; bool bWalks; };
	static std::map<EntityId, SPose> s_pose;
	static float s_fFrom = 0;
	static int s_nPictures = 0, s_nLevel = -1;
	if (!coop_flicker_log || !coop_flicker_log->GetIVal() || (m_pGame->GetSystem()->GetITimer()->GetFrameTime() <= 0))
		return;
	const float fNow = CoopSeconds();
	if (s_nLevel != m_nLevelCounter || fNow - s_fFrom > 15.0f || fNow < s_fFrom)
	{
		s_nLevel = m_nLevelCounter;
		s_pose.clear();
		s_fFrom = fNow;
		s_nPictures = 0;
	}
	s_nPictures++;
	for (std::set<EntityId>::iterator it = s_seenBodies.begin(); it != s_seenBodies.end(); ++it)
	{
		CPlayer *pP = GetPlayer(*it);
		IEntity *pE = pP ? pP->GetEntity() : 0;
		if (!pE || !pP->IsAI() || !pP->IsAlive())
			continue;
		ICryBone *pBone = pE->GetCharInterface()->GetCharacter(0)->GetBoneByName("Bip01 R Hand");
		if (!pBone)
			continue;
		const Vec3 vHand = pBone->GetBonePosition(), vPos = pE->GetPos();
		std::map<EntityId, SPose>::iterator itP = s_pose.find(*it);
		if (itP == s_pose.end())
		{
			SPose n;
			n.vHand = vHand;
			n.vPos = vPos;
			n.fAt = fNow;
			n.fLongest = 0;
			n.nSeen = n.nNew = 0;
			n.bWalks = false;
			s_pose[*it] = n;
			continue;
		}
		SPose &p = itP->second;
		p.nSeen++;
		if ((vPos - p.vPos).len2() > 4.0f)
			p.bWalks = true;
		if (vHand.x != p.vHand.x || vHand.y != p.vHand.y || vHand.z != p.vHand.z)
		{
			p.nNew++;
			p.fLongest = max(p.fLongest, fNow - p.fAt);
			p.fAt = fNow;
			p.vHand = vHand;
		}
	}
	const float fSecs = fNow - s_fFrom;
	if (fSecs < 10.0f)
		return;
	// The worst one (seen for 20 pictures or more, moving at all), walkers before others.
	EntityId idWorst = 0;
	float fWorst = 2.0f;
	int nPeople = 0, nChoppy = 0;
	for (std::map<EntityId, SPose>::iterator it = s_pose.begin(); it != s_pose.end(); ++it)
	{
		const SPose &p = it->second;
		if (p.nSeen < 20 || !p.nNew)
			continue;
		const float fPart = (float)p.nNew / p.nSeen;
		nPeople++;
		if (fPart < 0.6f)
			nChoppy++;
		if (fPart < fWorst)
		{
			fWorst = fPart;
			idWorst = it->first;
		}
	}
	IEntity *pW = idWorst ? GetEntity(idWorst) : 0;
	if (pW)
	{
		const SPose &p = s_pose[idWorst];
		float fD[COOP_MAX_PLAYERS] = { -1, -1, -1, -1 };
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (IEntity *pMe = m_players[i].bActive ? GetEntity(m_players[i].id) : 0)
				fD[i] = (pMe->GetPos() - pW->GetPos()).len();
		CoopTrack("poses: %d people seen, %d choppy (coop_smooth_anim %d, %.0f pictures a second); slowest %s%s: new pose in %d of %d pictures (%.0f%%), longest without one %.0f ms, %.0f/%.0f/%.0f/%.0f m from P1-P4",
			nPeople, nChoppy, coop_smooth_anim ? coop_smooth_anim->GetIVal() : 0, s_nPictures / fSecs, pW->GetName(), p.bWalks ? " (walking)" : "",
			p.nNew, p.nSeen, fWorst * 100.0f, p.fLongest * 1000.0f, fD[0], fD[1], fD[2], fD[3]);
	}
	s_pose.clear();
	s_fFrom = fNow;
	s_nPictures = 0;
}

// The ground is made of squares (64 m), each with ONE texture: a sharp one when the
// camera that draws it is near (about 160 m), a coarse one when it is far. With split
// views the far one throws the sharp texture away and the near one has to load it
// again, and the engine loads at most two in 32 frame counts (about 16 pictures with 2
// views). So whenever player 2, far off, looked towards player 1, the ground around
// player 1 was coarse and sharp for single pictures in turn. Squares near one camera
// and far from another are therefore kept sharp, with the call the level editor
// uses for it. It can't be undone until the level is loaded again, so there is a limit.
void CCoopManager::KeepGroundSharp(const Vec3 *pCams, int nCams, float fSight)
{
	static int s_nLevel = -1, s_nKept = 0, s_nBytes = 0, s_nDim = 128;
	static bool s_bFailed = false, s_bFull = false;
	static std::vector<unsigned char> s_kept;
	const int kMostBytes = 48 * 1024 * 1024;
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	if (!p3D)
		return;
	const int nSize = p3D->GetTerrainSectorSize(), nMap = p3D->GetTerrainSize();
	if (nSize <= 0 || nMap < nSize)
		return;
	const int nRow = nMap / nSize;
	if (s_nLevel != m_nLevelCounter || (int)s_kept.size() != nRow * nRow)
	{
		s_nLevel = m_nLevelCounter;
		s_nKept = s_nBytes = 0;
		s_bFailed = s_bFull = false;
		s_kept.assign(nRow * nRow, 0);
	}
	if (!coop_ground_lock || !coop_ground_lock->GetIVal() || s_bFailed || s_bFull)
		return;
	// (the engine: sharp up to 48 / 0.3 m for 128 x 128 points, less for finer textures)
	const float fSharp = 160.0f * 128.0f / (float)max(s_nDim, 64);
	const float fEdge = 0.667f * (float)nSize;
	int nBest = -1;
	float fBest = fSharp + 24.0f;
	for (int c = 0; c < nCams; c++)
	{
		const int nReach = (int)((fSharp + fEdge) / (float)nSize) + 2;
		const int cx = (int)(pCams[c].x / (float)nSize), cy = (int)(pCams[c].y / (float)nSize);
		for (int x = max(0, cx - nReach); x <= min(nRow - 1, cx + nReach); x++)
		for (int y = max(0, cy - nReach); y <= min(nRow - 1, cy + nReach); y++)
		{
			if (s_kept[x * nRow + y])
				continue;
			float fNear = 1e6f;
			bool bFar = false;
			for (int i = 0; i < nCams; i++)
			{
				float dx = ((float)x + 0.5f) * nSize - pCams[i].x, dy = ((float)y + 0.5f) * nSize - pCams[i].y;
				float f = sqrtf(dx * dx + dy * dy) - fEdge;
				fNear = min(fNear, f);
				bFar = bFar || (f > fSharp - 24.0f && f < fSight + 64.0f);
			}
			if (bFar && fNear < fBest)
			{
				fBest = fNear;
				nBest = x * nRow + y;
			}
		}
	}
	if (nBest < 0)
		return;
	// (the call also switches off the drawing of far squares as one mesh, for the editor)
	ICVar *pMerge = m_pGame->GetSystem()->GetIConsole()->GetCVar("e_terrain_merge_far_sectors");
	const int nMerge = pMerge ? pMerge->GetIVal() : 0;
	int nDim = 0;
	const int nTex = p3D->LockTerrainSectorTexture((nBest / nRow) * nSize, (nBest % nRow) * nSize, nDim);
	if (pMerge && nMerge != pMerge->GetIVal())
	{
		char sz[16];
		_snprintf(sz, sizeof(sz), "%d", nMerge);
		pMerge->ForceSet(sz);
	}
	s_kept[nBest] = 1;
	if (nTex <= 0 || nDim <= 0)
	{
		s_bFailed = true;
		CoopTrack("ground: the engine did not keep square %d %d sharp (texture %d, %d points): not tried again in this level", nBest / nRow, nBest % nRow, nTex, nDim);
		return;
	}
	s_nDim = nDim;
	s_nKept++;
	s_nBytes += nDim * nDim * 4;
	s_bFull = s_nBytes >= kMostBytes;
	if (s_nKept == 1 || s_bFull || s_nKept % 25 == 0)
		CoopTrack("ground: %d squares near one player and far from another kept sharp (%d x %d points each, %d KB in all)%s", s_nKept, nDim, nDim, s_nBytes / 1024, s_bFull ? ", the limit for this level" : "");
}

// Tracker: what flickers in a view. Somebody who stands inside a view's picture, was
// drawn in it, is missing for a few pictures and then drawn again, is written down
// with everything that could explain it; the same for lights that stop reaching the
// view's camera and come back. Screenshots miss such short gaps. A person behind a
// wall for a moment looks the same, so the line says how far the camera and the
// person moved meanwhile, and in how many of those pictures nothing solid stood between
// the camera and their head or chest: none = hidden behind something, not a flicker.
// nIdBefore: the frame count before this view was drawn.
int CoopLightCallCount();       // (CoopManager.cpp)
bool CoopSightClear(IPhysicalWorld *pWorld, const Vec3 &vFrom, const Vec3 &vTo, IPhysicalEntity *pSkip1, IPhysicalEntity *pSkip2, char *szWhy, int nWhy);   // (CoopManager.cpp)
struct SDropout { int nSeen, nMissing, nClear; DWORD dwSeenAt, dwLogAt; Vec3 vCam, vAng, vAt; };
static const int kDropMost = 40;       // pictures; longer = simply out of sight

void CCoopManager::WatchDropouts(int nSlot, int nIdBefore, bool bFirst)
{
	static std::map<EntityId, SDropout> s_people[COOP_MAX_PLAYERS];
	static SDropout s_light[COOP_MAX_PLAYERS];
	static int s_nLights[COOP_MAX_PLAYERS], s_nLightsLow[COOP_MAX_PLAYERS];
	static int s_nLevel = -1, s_nGaps[COOP_MAX_PLAYERS], s_nLightGaps[COOP_MAX_PLAYERS];
	static DWORD s_dwSumAt = 0;
	if (nSlot < 0 || nSlot >= COOP_MAX_PLAYERS)
		return;
	if (s_nLevel != m_nLevelCounter)
	{
		s_nLevel = m_nLevelCounter;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			s_people[i].clear();
		memset(s_nGaps, 0, sizeof(s_nGaps));
		memset(s_nLightGaps, 0, sizeof(s_nLightGaps));
		memset(s_nLights, 0, sizeof(s_nLights));
	}
	ISystem *pSystem = m_pGame->GetSystem();
	IEntitySystem *pES = pSystem->GetIEntitySystem();
	I3DEngine *p3D = pSystem->GetI3DEngine();
	if (!pES || !p3D || (coop_flicker_log && !coop_flicker_log->GetIVal()))
		return;
	// (the first view has the count the frame began with, each later one starts its own)
	const int nFrom = bFirst ? nIdBefore : nIdBefore + 1;
	const int nIds = pSystem->GetIRenderer()->GetFrameID() - nIdBefore;
	CCamera &cam = pSystem->GetViewCamera();
	const Vec3 vCam = cam.GetPos(), vAng = cam.GetAngles();
	const DWORD dwNow = GetTickCount();
	EntityId idMe = m_players[nSlot].id;
	CPlayer *pMe = GetPlayer(idMe);
	IEntity *pRide = pMe && pMe->m_pVehicle ? pMe->m_pVehicle->GetEntity() : 0;
	std::map<EntityId, SDropout> &people = s_people[nSlot];

	IEntityItPtr pIt = pES->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		if (pE->IsGarbage() || pE->GetId() == idMe || pE == pRide || !pE->GetCharInterface() || !pE->GetCharInterface()->GetCharacter(0))
			continue;
		std::map<EntityId, SDropout>::iterator it = people.find(pE->GetId());
		const bool bDrawn = pE->GetDrawFrame(0) >= nFrom;
		if (it == people.end() && !bDrawn)
			continue;
		const Vec3 vAt = pE->GetPos();
		const Vec3 vChest = vAt + Vec3(0, 0, 1.0f);
		const float fDist = (vChest - vCam).Length();
		int nFlags = pE->GetCharInterface()->GetCharacter(0)->GetFlags();
		// (only while the whole chest is inside the picture, and the game wants them drawn)
		bool bInside = fDist < 120.0f && (nFlags & CS_FLAG_DRAW_MODEL) != 0;
		if (bInside)
		{
			float fHalfH = 0.5f * cam.GetFov();
			float fHalfV = atanf(tanf(fHalfH) * cam.GetProjRatio());
			Vec3 vDir = ConvertToRadAngles(vAng), vTo = (vChest - vCam) * (1.0f / max(fDist, 0.01f));
			// (inside the smaller half angle: in the picture whichever way it is turned)
			bInside = vDir.Dot(vTo) > cry_cosf(0.9f * min(fHalfH, fHalfV));
		}
		if (!bInside)
		{
			if (it != people.end())
				people.erase(it);
			continue;
		}
		if (it == people.end())
		{
			SDropout d;
			memset(&d, 0, sizeof(d));
			it = people.insert(std::make_pair(pE->GetId(), d)).first;
		}
		SDropout &d = it->second;
		if (!bDrawn)
		{
			IPhysicalWorld *pW = pSystem->GetIPhysicalWorld();
			IPhysicalEntity *pMyRide = pRide ? pRide->GetPhysics() : 0;
			if (d.nSeen >= 5 && (CoopSightClear(pW, vCam, vAt + Vec3(0, 0, 1.6f), pE->GetPhysics(), pMyRide, 0, 0) || CoopSightClear(pW, vCam, vChest, pE->GetPhysics(), pMyRide, 0, 0)))
				d.nClear++;
			if (++d.nMissing > kDropMost)
				people.erase(it);
			continue;
		}
		if (d.nMissing > 0 && d.nSeen >= 5)
		{
			s_nGaps[nSlot]++;
			if (dwNow - d.dwLogAt > 2000)
			{
				d.dwLogAt = dwNow;
				IVisArea *pHis = pE->GetEntityVisArea(), *pMine = p3D->GetVisAreaFromPos(vCam);
				CoopTrack("flicker: %s missing in P%d's view for %d pictures (%d ms; in %d of them nothing solid was in the way), %.1f m away at %.1f %.1f %.1f; meanwhile the camera moved %.2f m and turned %.1f deg, they moved %.2f m; rooms %s / %s, update level %d, frame counts of this view %d",
					pE->GetName(), nSlot + 1, d.nMissing, (int)(dwNow - d.dwSeenAt), d.nClear, fDist, vAt.x, vAt.y, vAt.z,
					(vCam - d.vCam).Length(), fabsf(CoopAngle180(vAng.z - d.vAng.z)) + fabsf(CoopAngle180(vAng.x - d.vAng.x)), (vAt - d.vAt).Length(),
					pMine ? "camera inside" : "camera outside", pHis ? (pHis == pMine ? "the same one" : "another one") : "them outside",
					(int)pE->GetUpdateVisLevel(), nIds + 1);
			}
			d.nSeen = 0;
		}
		d.nSeen++;
		d.nMissing = d.nClear = 0;
		d.dwSeenAt = dwNow;
		d.vCam = vCam;
		d.vAng = vAng;
		d.vAt = vAt;
	}

	// The lights at the camera (the sun is one of them): fewer for a few pictures, then back.
	{
		unsigned int nMask = p3D->GetLightMaskFromPosition(vCam, 10.0f);
		int nBits = 0;
		for (unsigned int m = nMask; m; m >>= 1)
			nBits += m & 1;
		SDropout &d = s_light[nSlot];
		if (nBits >= s_nLights[nSlot])
		{
			if (d.nMissing > 0 && d.nSeen >= 5 && (vCam - d.vCam).Length() < 1.0f)
			{
				s_nLightGaps[nSlot]++;
				if (dwNow - d.dwLogAt > 2000)
				{
					d.dwLogAt = dwNow;
					CoopTrack("flicker: lights at P%d's camera %d, then %d for %d pictures (%d ms), then %d again; %d lamps in this picture, camera %.1f %.1f %.1f moved %.2f m",
						nSlot + 1, s_nLights[nSlot], s_nLightsLow[nSlot], d.nMissing, (int)(dwNow - d.dwSeenAt), nBits, CoopLightCallCount(), vCam.x, vCam.y, vCam.z, (vCam - d.vCam).Length());
				}
			}
			d.nSeen = (nBits == s_nLights[nSlot] && !d.nMissing) ? d.nSeen + 1 : 1;
			d.nMissing = 0;
			s_nLights[nSlot] = s_nLightsLow[nSlot] = nBits;
			d.vCam = vCam;
			d.dwSeenAt = dwNow;
		}
		else
		{
			s_nLightsLow[nSlot] = min(s_nLightsLow[nSlot], nBits);
			if (++d.nMissing > kDropMost)
			{
				s_nLights[nSlot] = s_nLightsLow[nSlot] = nBits;
				d.nMissing = d.nSeen = 0;
				d.vCam = vCam;
				d.dwSeenAt = dwNow;
			}
		}
	}

	if (bFirst && dwNow - s_dwSumAt >= 10000)
	{
		s_dwSumAt = dwNow;
		int nAll = 0;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			nAll += s_nGaps[i] + s_nLightGaps[i];
		if (nAll)
			CoopTrack("flicker: in the last 10 s, people / lights missing for a moment: P1 %d / %d, P2 %d / %d, P3 %d / %d, P4 %d / %d",
				s_nGaps[0], s_nLightGaps[0], s_nGaps[1], s_nLightGaps[1], s_nGaps[2], s_nLightGaps[2], s_nGaps[3], s_nLightGaps[3]);
		memset(s_nGaps, 0, sizeof(s_nGaps));
		memset(s_nLightGaps, 0, sizeof(s_nLightGaps));
	}
}

// The engine starts every entity asleep in single player and wakes it the
// first time it is drawn (CEntity::DrawEntity); a sleeping entity gets no
// update at all: no script OnUpdate, so a vehicle never lets its driver out
// and never takes its input. Things only players 2-4 have been near (far from
// player 1) could stay asleep, so they are woken here: the vehicles they are
// in every frame, everything within 80 m of them twice a second.
void CCoopManager::KeepPartnersAwake()
{
	if (m_bGuest)
		return;
	if (!IsCoopOn() || GetPlayerCount() < 2)
		return;
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	if (!pES)
		return;
	Vec3 vAt[COOP_MAX_PLAYERS];
	int nAt = 0;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		CPlayer *pPl = p.bActive ? GetPlayer(p.id) : 0;
		if (!pPl || !pPl->GetEntity())
			continue;
		if (pPl->m_pVehicle && pPl->m_pVehicle->GetEntity())
			pPl->m_pVehicle->GetEntity()->SetSleep(false);
		if (p.idRide)
		{
			IEntity *pR = pES->GetEntity(p.idRide);
			if (pR)
				pR->SetSleep(false);
		}
		vAt[nAt++] = pPl->GetEntity()->GetPos();
	}
	float fNow = Now();
	// (the clock starts again with each level or load)
	if (m_fWakeAt > fNow + 1.0f)
		m_fWakeAt = 0;
	if (m_fWakeLogAt > fNow + 61.0f)
		m_fWakeLogAt = 0;
	if (!nAt || fNow < m_fWakeAt)
		return;
	m_fWakeAt = fNow + 0.5f;
	const float kR2 = 80.0f * 80.0f, kFar2 = 100.0f * 100.0f;
	// Animated things (players, enemies, animals) near players 2-4 are updated
	// every frame. The engine animates a character only if it was drawn in the
	// last few render frames; every split view starts its own render frame, and
	// extra passes (water reflections) add more, so a player or enemy seen only in
	// another player's view counted as unseen whenever player 1 looked elsewhere:
	// frozen or "3 fps" animation, wrong shadows, bodies vanishing (build 128).
	ReleaseForced(pES, m_nLevelCounter);
	int nNear = 0, nForced = 0;
	IEntityItPtr pIt = pES->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		if (pE->IsGarbage())
			continue;
		Vec3 v = pE->GetPos();
		float fBest = 1e20f;
		for (int n = 0; n < nAt; n++)
		{
			float d = (v - vAt[n]).len2();
			if (d < fBest)
				fBest = d;
		}
		bool bPerson = GetSlotOfEntity(pE->GetId()) < 0 && GetPlayer(pE->GetId()) != 0;
		if (fBest < kR2)
		{
			// People and mutants wake up when they are first seen, as in the game: every
			// view draws and so wakes them by itself. Woken by distance they fought each
			// other behind closed doors, and on Cooler Valerie shot the last two mutants a
			// floor below the players: the level's final scene came at once (b212).
			if (!bPerson)
				pE->SetSleep(false);
			nNear++;
		}
		bool bPlayer = GetSlotOfEntity(pE->GetId()) >= 0;
		bool bAnimated = pE->GetCharInterface() && pE->GetCharInterface()->GetCharacter(0);
		if (bAnimated && (bPlayer || fBest < kR2))
			ForceUpdate(pE);
		else if (fBest < kFar2 && s_forced.find(pE->GetId()) != s_forced.end())
			ForceUpdate(pE);     // (not on and off at the edge)
	}
	nForced = (int)s_forced.size();
	// logged at each start, then once a minute (the set follows the players)
	if (m_nWakeLogGen != m_nSpawnGen || fNow >= m_fWakeLogAt)
	{
		m_nWakeLogGen = m_nSpawnGen;
		m_fWakeLogAt = fNow + 60.0f;
		CoopTrack("kept awake near players 2-4: %d things within 80 m (twice a second); %d animated ones updated every frame", nNear, nForced);
	}
}

// Getting out of a vehicle the game can put a player on top of it when the
// sides are blocked (a beached boat with riders on its edges: player 1 stood in
// the boat between them). A moment after getting out, someone still over the
// vehicle is put beside it.
void CCoopManager::CheckVehicleExits()
{
	if (m_bGuest)
		return;
	float fNow = Now();
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	for (int i = 0; i < COOP_MAX_PLAYERS && IsCoopOn(); i++)
	{
		SCoopPlayer &p = m_players[i];
		if (!p.bActive)
			continue;
		CPlayer *pPlayer = GetPlayer(i == 0 ? GetP1Id() : p.id);
		if (!pPlayer)
			continue;
		EntityId idNow = (pPlayer->m_pVehicle && pPlayer->m_pVehicle->GetEntity()) ? pPlayer->m_pVehicle->GetEntity()->GetId() : 0;
		if (p.idInVehicle && !idNow)
		{
			p.idExitVehicle = p.idInVehicle;
			p.fExitCheckAt = fNow + 0.6f;
		}
		p.idInVehicle = idNow;
		if (!p.idExitVehicle || fNow < p.fExitCheckAt)
			continue;
		EntityId idV = p.idExitVehicle;
		p.idExitVehicle = 0;
		IEntity *pV = pES ? pES->GetEntity(idV) : 0;
		if (!pV || idNow || p.idRide || p.bDowned || !pPlayer->IsAlive())
			continue;   // (a limp body falls by itself)
		IEntity *pMe = pPlayer->GetEntity();
		Vec3 vMe = pMe->GetPos(), vLo, vHi;
		pV->GetBBox(vLo, vHi);
		// (standing on it: feet above its floor; swimming beside a boat is fine)
		if (vMe.x < vLo.x || vMe.x > vHi.x || vMe.y < vLo.y || vMe.y > vHi.y || vMe.z < vLo.z + 0.25f || vMe.z > vHi.z + 1.0f)
			continue;
		Vec3 vTo;
		int n = FindFreeSpot(pV, pMe, 90.0f, 2.2f, vTo);
		if (n < 0)
			n = FindFreeSpot(pV, pMe, -90.0f, 2.2f, vTo);
		if (n >= 0)
		{
			pMe->SetPos(vTo);
			CoopNetTellPlace(i);
			CoopTrack("P%d got out onto %s: put beside it (place %d) at %.2f %.2f %.2f", i + 1, pV->GetName(), n, vTo.x, vTo.y, vTo.z);
		}
		else
		{
			I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
			Vec3 vVPos = pV->GetPos();
			bool bAfloat = p3D && vVPos.z < p3D->GetWaterLevel(&vVPos) + 0.5f;
			CoopTrack("P%d got out onto %s: no free place beside it%s", i + 1, pV->GetName(), bAfloat ? " (on the water: stays, can swim)" : "");
		}
	}
}

void CCoopManager::CheckSpawnPlaces()
{
	if (m_bGuest)
		return;
	if (m_bHiddenForCutscene)
		return;
	float fNow = Now();
	IEntity *pP1 = GetEntity(GetP1Id());
	for (int i = 1; i < COOP_MAX_PLAYERS && pP1; i++)
	{
		SCoopPlayer &p = m_players[i];
		if (p.fSpawnCheck <= 0 || fNow < p.fSpawnCheck)
			continue;
		p.fSpawnCheck = 0;
		CPlayer *pPlayer = p.bActive ? GetPlayer(p.id) : 0;
		if (!pPlayer || !pPlayer->IsAlive() || p.bDowned || p.idRide || pPlayer->m_pVehicle)
			continue;
		IEntity *pMe = pPlayer->GetEntity();
		Vec3 vPos = pMe->GetPos();
		if ((vPos - p.vSpawnPos).GetLength() > 0.5f)
		{
			CoopTrack("P%d spawn check skipped: already moved %.2f m", i + 1, (vPos - p.vSpawnPos).GetLength());
			continue;   // already walked away
		}
		const char *szWhy = 0;
		IEntity *pIn = BodyBlockedAt(vPos, pMe, pP1);
		if (pIn)
			szWhy = pIn->GetName();
		else
		{
			float fYaw = DEG2RAD(pP1->GetAngles().z);
			Vec3 vFwd(cry_sinf(fYaw), -cry_cosf(fYaw), 0);
			Vec3 d = vPos - pP1->GetPos();
			d.z = 0;
			float fLen = d.GetLength();
			if (fLen < 4.0f && fLen > 0.01f && (d * vFwd) > 0.6f * fLen)
				szWhy = "player 1's view";
		}
		// Someone (Val after the Swamp cutscene) standing right in front of them.
		static char s_szNpc[96];
		IEntity *pNpcAhead = 0;
		if (!szWhy)
		{
			float fMyYaw = DEG2RAD(pMe->GetAngles().z);
			Vec3 vMyFwd(cry_sinf(fMyYaw), -cry_cosf(fMyYaw), 0);
			IEntity *pNpc = LivingAt(vPos + vMyFwd * 0.9f, pMe, pP1, 0.8f);
			if (pNpc && GetSlotOfEntity(pNpc->GetId()) < 0)
			{
				_snprintf(s_szNpc, sizeof(s_szNpc), "front of %s", pNpc->GetName());
				s_szNpc[sizeof(s_szNpc) - 1] = 0;
				szWhy = s_szNpc;
				pNpcAhead = pNpc;
			}
		}
		// Camera in a wall or pipe (Bunker start): rays at eye height.
		static char s_szWall[96];
		{
			float fDist, fDeg;
			bool bWall = EyeBlocked(vPos, DEG2RAD(pMe->GetAngles().z), pMe, pP1, &fDist, &fDeg);
			// (test of the ray itself: the floor under them must be hit)
			IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
			ray_hit gh;
			bool bFloor = pW && pW->RayWorldIntersection(vectorf(vPos + Vec3(0, 0, 1.5f)), vectorf(Vec3(0, 0, -2.5f)),
				ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable, &gh, 1, pMe->GetPhysics(), pP1->GetPhysics()) > 0;
			if (!szWhy && InBadZone(vPos))
				szWhy = "a known spot with scenery in the camera";
			if (!szWhy && bWall)
			{
				_snprintf(s_szWall, sizeof(s_szWall), "a wall %.2f m from the camera", fDist);
				s_szWall[sizeof(s_szWall) - 1] = 0;
				szWhy = s_szWall;
			}
			CoopTrack("P%d spawn check: %s, nearest wall at eye height %.2f m (%+.0f deg), floor ray %s", i + 1, szWhy ? szWhy : "fine",
				bWall ? fDist : -1.0f, fDeg, bFloor ? "hit" : "MISSED");
		}
		if (!szWhy)
			continue;
		// A place beside or behind player 1, never in front of them (in a pipe the
		// only free places can be in front: then they stay where they are,
		// unless they are inside something).
		// Beside first (behind, player 1's back fills their view), then
		// further behind; in a pipe with neither free: well ahead along player
		// 1's view (4.5 m or more, small in their view), never close in front.
		Vec3 vTo;
		m_bSpotNoFront = true;
		m_bSpotAvoid = pNpcAhead != 0;
		if (pNpcAhead)
			m_vSpotAvoid = pNpcAhead->GetPos();
		int n = FindFreeSpot(pP1, pMe, 90.0f, 1.4f, vTo);
		m_bSpotNoFront = false;
		if (n < 0 && !pIn)
		{
			static const float s_ahead[3] = { 4.5f, 6.0f, 7.5f };
			m_bSpotOnlyPreferred = true;
			for (int a = 0; a < 3 && n < 0; a++)
			{
				// one more step for each player, so they do not stand in a line
				float fDist = s_ahead[a] + (i - 1) * 1.2f;
				n = FindFreeSpot(pP1, pMe, 0.0f, fDist, vTo);
				if (n >= 0)
					n += 500;
			}
			m_bSpotOnlyPreferred = false;
		}
		// Last resort: a known bad place (a wall strip in the view) beats
		// standing in player 1's view (Bunker doorway).
		if (n < 0 && !pIn)
		{
			m_bIgnoreBadZones = true;
			m_bSpotNoFront = true;
			n = FindFreeSpot(pP1, pMe, 90.0f, 1.4f, vTo);
			m_bSpotNoFront = false;
			m_bIgnoreBadZones = false;
			if (n >= 0)
				n += 1000;
		}
		// Still nothing (Dam start, b130: P4 in a wall, P2/P3 took the places
		// beside player 1): any free place, in front of player 1 too, or
		// beside another teammate who already stands clear.
		if (n < 0 && !pIn)
		{
			n = FindFreeSpot(pP1, pMe, 180.0f, 1.4f, vTo);
			if (n >= 0)
				n += 2000;
			for (int j = 1; j < COOP_MAX_PLAYERS && n < 0; j++)
			{
				if (j == i || !m_players[j].bActive)
					continue;
				IEntity *pMate = GetEntity(m_players[j].id);
				if (!pMate || (pMate->GetPos() - pP1->GetPos()).GetLength() > 6.0f)
					continue;
				n = FindFreeSpot(pMate, pMe, 90.0f, 1.3f, vTo);
				if (n < 0)
					n = FindFreeSpot(pMate, pMe, -90.0f, 1.3f, vTo);
				if (n >= 0)
					n += 3000 + j * 100;
			}
		}
		m_bSpotAvoid = false;
		// Only "in player 1's view" and the one free place is well ahead or
		// further off: staying beside player 1 is better (b142/b144 Rebellion
		// and Control: P4 went 7 m ahead of the others). Right in front of
		// player 1's crosshair (Control's pipe), a short step sideways first.
		if (n >= 500 && szWhy && strcmp(szWhy, "player 1's view") == 0)
		{
			float a = DEG2RAD(pP1->GetAngles().z);
			Vec3 vFwd(cry_sinf(a), -cry_cosf(a), 0), vSide(cry_cosf(a), cry_sinf(a), 0);
			Vec3 d = vPos - pP1->GetPos();
			d.z = 0;
			float fLat = d * vSide;
			IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
			static const float s_side[4] = { 0.8f, -0.8f, 1.1f, -1.1f };
			bool bStepped = false;
			for (int s = 0; s < 4 && !bStepped && fabsf(fLat) < 0.6f; s++)
			{
				// keep the side they already lean to first
				float fStep = (fLat < 0) ? -s_side[s] : s_side[s];
				Vec3 v = vPos + vSide * fStep;
				float fDist, fDeg;
				ray_hit gh;
				if (BodyBlockedAt(v, pMe, pP1) || InBadZone(v) || EyeBlocked(v, DEG2RAD(pMe->GetAngles().z), pMe, pP1, &fDist, &fDeg))
					continue;
				// the step itself must be clear, and floor under it
				if (pW && pW->RayWorldIntersection(vectorf(vPos + Vec3(0, 0, 1.0f)), vectorf(vSide * fStep),
					ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable, &gh, 1, pMe->GetPhysics(), pP1->GetPhysics()) > 0)
					continue;
				if (!pW || pW->RayWorldIntersection(vectorf(v + Vec3(0, 0, 1.0f)), vectorf(Vec3(0, 0, -1.6f)),
					ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable, &gh, 1, pMe->GetPhysics(), pP1->GetPhysics()) <= 0)
					continue;
				v.z = gh.pt.z;
				if (!SpotSafe(v, pMe, pP1) && SpotSafe(vPos, pMe, pP1))
					continue;            // (not to an edge)
				pMe->SetPos(v);
				CoopTrack("P%d right in front of player 1 after the spawn: stepped %.1f m sideways to %.2f %.2f", i + 1, fStep, v.x, v.y);
				bStepped = true;
			}
			if (!bStepped)
				CoopTrack("P%d in player 1's view after the spawn: the only other free place is %.1f m off, stays beside them", i + 1, (vTo - vPos).GetLength());
			continue;
		}
		if (n >= 0 && (vTo - vPos).GetLength() < 0.3f)
		{
			CoopTrack("P%d was in %s after the spawn: the only free place is where they stand, stays", i + 1, szWhy);
			continue;
		}
		if (n >= 0)
		{
			pMe->SetPos(vTo);
			Vec3 vAng = pMe->GetAngles();
			vAng.z = pP1->GetAngles().z;
			pMe->SetAngles(vAng);
		}
		else if (pIn)
			n = PlaceNextTo(pPlayer, pP1, vTo);
		else
		{
			CoopTrack("P%d was in %s after the spawn: no free place beside or behind P1, stays", i + 1, szWhy);
			continue;
		}
		{
			float fNewDist, fNewDeg;
			bool bNewWall = EyeBlocked(pMe->GetPos(), DEG2RAD(pMe->GetAngles().z), pMe, pP1, &fNewDist, &fNewDeg);
			CoopTrack("P%d was in %s after the spawn: moved next to P1 (place %d) at %.2f %.2f %.2f, new place: nearest wall %.2f m (%+.0f deg)",
				i + 1, szWhy, n, vTo.x, vTo.y, vTo.z, bNewWall ? fNewDist : -1.0f, fNewDeg);
		}
	}
}

void CCoopManager::UpdateCutscene()
{
	bool bCut = IsCoopOn() && IsCutscene();
	if (bCut == m_bHiddenForCutscene)
		return;
	m_bHiddenForCutscene = bCut;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		if (!m_players[i].bActive)
			continue;
		IEntity *pEnt = GetEntity(m_players[i].id);
		if (pEnt)
			pEnt->Hide(bCut);
	}
	if (m_bGuest)
		return;                 // (the host brings the team together)
	OnCutscene(bCut);
	CryLogAlways("[Coop] cutscene %s: players 2-4 %s", bCut ? "started" : "ended", bCut ? "hidden" : "shown");
	// A cutscene can leave an NPC or a vehicle where a player is (Swamp: Val
	// inside player 2; Factory: the forklift): checked again just after.
	for (int i = 1; i < COOP_MAX_PLAYERS && !bCut; i++)
		if (m_players[i].bActive)
		{
			m_players[i].fSpawnCheck = Now() + 0.3f;
			IEntity *pE = GetEntity(m_players[i].id);
			m_players[i].vSpawnPos = pE ? pE->GetPos() : Vec3(0, 0, 0);
		}
}

//////////////////////////////////////////////////////////////////////
// Options > Video: a DISPLAY MODE button (FULLSCREEN / WINDOWED / BORDERLESS)
// takes the place of the Fullscreen check box. The video screen comes from the
// game's own scripts, so the button is added from here. Clicking it sets the
// hidden check box and, for BORDERLESS, picks the desktop resolution in the
// resolution list; APPLY then switches as usual.
//////////////////////////////////////////////////////////////////////
static const char *s_displayModeText[3] = { "DISPLAY MODE: FULLSCREEN", "DISPLAY MODE: WINDOWED", "DISPLAY MODE: BORDERLESS" };

void CCoopManager::AddDisplayModeButton()
{
	CUISystem *pUI = m_pGame->GetUISystem();
	if (!pUI)
		return;
	CUIWidgetList *pList = pUI->GetWidgetList();
	if (!pList)
		return;
	CUIWidget *pBox = 0, *pLabel = 0;
	CUIButton *pOurs = 0, *pStyle = 0;
	for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
	{
		CUIWidget *pW = *it;
		if (pW->m_szName == "widget_fullscreen")
			pBox = pW;
		else if (pW->m_szName == "widget_fullscreen_text")
			pLabel = pW;
		else if (pW->m_szName == COOP_DISPLAY_BUTTON_NAME)
			pOurs = (CUIButton *)pW;
	}
	if (!pBox || !pBox->m_pScreen)
		return;
	for (CUIWidgetItor it = pList->begin(); it != pList->end(); ++it)
	{
		CUIWidget *pW = *it;
		if (pW->m_pScreen == pBox->m_pScreen && pW != pOurs && pW->GetClassName() == UICLASSNAME_BUTTON)
		{
			// The look of the screen's own buttons (Apply, Advanced).
			if (!pStyle || pW->m_szName == "widget_apply")
				pStyle = (CUIButton *)pW;
		}
	}

	// The mode shown follows the game's settings each time the screen opens.
	bool bActive = pUI->IsScreenActive(pBox->m_pScreen) != 0;
	if (bActive && !m_bVideoScreenActive)
	{
		ICVar *pFull = m_pGame->GetSystem()->GetIConsole()->GetCVar("r_Fullscreen");
		m_nDisplayMode = (pFull && pFull->GetIVal()) ? 0 : (coop_borderless->GetIVal() ? 2 : 1);
	}
	m_bVideoScreenActive = bActive;

	if (!pOurs)
	{
		float fLeft = pLabel ? pLabel->m_pRect.fLeft : pBox->m_pRect.fLeft - 160.0f;
		float fRight = pBox->m_pRect.fLeft + max(pBox->m_pRect.fWidth, 20.0f);
		float fHeight = max(pBox->m_pRect.fHeight, 24.0f);
		UIRect rc(fLeft, pBox->m_pRect.fTop + (pBox->m_pRect.fHeight - fHeight) * 0.5f, fRight - fLeft, fHeight);
		int iFlags = pStyle ? pStyle->m_iFlags : UIFLAG_DEFAULT;
		int iStyle = pStyle ? pStyle->m_iStyle : 0;
		if (!pUI->CreateButton(&pOurs, pBox->m_pParent, COOP_DISPLAY_BUTTON_NAME, rc, iFlags | UIFLAG_VISIBLE, iStyle, L"DISPLAY MODE") || !pOurs)
			return;
		if (pStyle)
		{
			pOurs->m_cColor        = pStyle->m_cColor;
			pOurs->m_cGreyedColor  = pStyle->m_cGreyedColor;
			pOurs->m_iGreyedBlend  = pStyle->m_iGreyedBlend;
			pOurs->m_pBorder       = pStyle->m_pBorder;
			pOurs->m_pFont         = pStyle->m_pFont;
			pOurs->m_iMouseCursor  = pStyle->m_iMouseCursor;
			pOurs->m_pTexture      = pStyle->m_pTexture;
			IScriptObject *pFrom = pStyle->GetScriptObject();
			IScriptObject *pTo = pOurs->GetScriptObject();
			if (pFrom && pTo && pFrom->GetValueType("skin") == svtObject)
			{
				_SmartScriptObject pSkin(m_pGame->GetSystem()->GetIScriptSystem(), true);
				if (pFrom->GetValue("skin", pSkin))
					pTo->SetValue("skin", pSkin);
			}
		}
		pOurs->m_iZ = pBox->m_iZ;
		pOurs->m_iHAlignment = UIALIGN_CENTER;
		pOurs->m_iVAlignment = UIALIGN_MIDDLE;
		pOurs->m_szwToolTip = L"Fullscreen, windowed, or borderless (a window covering the screen at your desktop resolution). Press Apply to switch.";
		if (!pOurs->m_pScreen)
			pBox->m_pScreen->AddWidget(pOurs);
		pUI->OnZChanged(pOurs);
		CryLogAlways("[Coop] video options: display mode button added");
	}
	if (pBox->m_iFlags & UIFLAG_VISIBLE)
		pUI->HideWidget(pBox);
	if (pLabel && (pLabel->m_iFlags & UIFLAG_VISIBLE))
		pUI->HideWidget(pLabel);

	const char *szText = s_displayModeText[CLAMP(m_nDisplayMode, 0, 2)];
	wstring szW;
	for (const char *p = szText; *p; p++)
		szW += (wchar_t)*p;
	if (pOurs->m_szText != szW)
		pOurs->SetText(szW);
}

void CCoopManager::CycleDisplayMode()
{
	m_nDisplayMode = (m_nDisplayMode + 1) % 3;
	char szCode[512];
	if (m_nDisplayMode == 0)
		_snprintf(szCode, sizeof(szCode), "UI.PageOptionsVideo.GUI.widget_fullscreen:SetChecked(1);");
	else if (m_nDisplayMode == 1)
	{
		coop_borderless->Set(0);
		_snprintf(szCode, sizeof(szCode), "UI.PageOptionsVideo.GUI.widget_fullscreen:SetChecked(0);");
	}
	else
	{
		// Borderless draws at the desktop resolution of the monitor the game is on.
		coop_borderless->Set(1);
		int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
		IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
		HWND hWnd = pRenderer ? (HWND)pRenderer->GetHWND() : 0;
		MONITORINFO mi;
		mi.cbSize = sizeof(mi);
		if (hWnd && GetMonitorInfo(MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST), &mi))
		{
			w = mi.rcMonitor.right - mi.rcMonitor.left;
			h = mi.rcMonitor.bottom - mi.rcMonitor.top;
		}
		_snprintf(szCode, sizeof(szCode),
			"UI.PageOptionsVideo.GUI.widget_fullscreen:SetChecked(0);"
			"UI.PageOptionsVideo.GUI.widget_resolution:Select(\"%dx%dx32\");", w, h);
	}
	szCode[sizeof(szCode) - 1] = 0;
	RunScript(szCode);
	CryLogAlways("[Coop] display mode: %s (press Apply)", s_displayModeText[m_nDisplayMode]);
}

#endif // FC_LOCAL_COOP
