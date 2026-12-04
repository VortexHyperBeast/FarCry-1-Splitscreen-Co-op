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
#include "Game.h"
#include "XClient.h"
#include "XPlayer.h"
#include <IMovieSystem.h>

static const char *s_effectVars[4] = { "r_MotionBlur", "r_Glare", "r_HeatHaze", "r_EnhanceImage" };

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
	for (int i = 0; i < 4; i++)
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
		for (int i = 0; i < 4; i++)
		{
			ICVar *pVar = pConsole->GetCVar(s_effectVars[i]);
			m_savedEffects[i] = pVar ? pVar->GetIVal() : 0;
			if (pVar && pVar->GetIVal())
				pVar->Set(0);
		}
		m_bEffectsOff = true;
		CryLogAlways("[Coop] splitscreen: motion blur, glare, heat haze and image enhance off (coop_split_effects 1 keeps them)");
	}
	else if (!bWantOff && m_bEffectsOff)
		RestoreScreenEffects();

	// Player 1's body: hidden again for first person once splitscreen ends.
	if (m_bBodiesForced && !IsSplitActive())
	{
		m_bBodiesForced = false;
		CPlayer *pP1 = GetPlayer(GetP1Id());
		if (pP1 && !pP1->m_pVehicle && pP1->m_bFirstPerson)
			pP1->GetEntity()->DrawCharacter(0, ETY_DRAW_NONE);
	}

	// Borderless window, checked twice a second.
	float fNow = pSystem->GetITimer()->GetAsyncCurTime();
	if (fNow < m_fNextWindowCheck)
		return;
	m_fNextWindowCheck = fNow + 0.5f;
	ICVar *pFullscreen = pConsole->GetCVar("r_Fullscreen");
	IRenderer *pRenderer = pSystem->GetIRenderer();
	if (!coop_borderless->GetIVal() || !pFullscreen || pFullscreen->GetIVal() || !pRenderer)
		return;
	HWND hWnd = (HWND)pRenderer->GetHWND();
	if (!hWnd || !IsWindow(hWnd))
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
	if (!bFramed && bPlaced)
		return;

	LONG lNew = (lStyle & ~(WS_CAPTION | WS_THICKFRAME | WS_BORDER | WS_DLGFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) | WS_POPUP;
	SetWindowLong(hWnd, GWL_STYLE, lNew);
	LONG lEx = GetWindowLong(hWnd, GWL_EXSTYLE);
	SetWindowLong(hWnd, GWL_EXSTYLE, lEx & ~(WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME | WS_EX_STATICEDGE));
	SetWindowPos(hWnd, HWND_TOP, rm.left, rm.top, rm.right - rm.left, rm.bottom - rm.top,
		SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
	CryLogAlways("[Coop] borderless window %dx%d (render size %dx%d)", (int)(rm.right - rm.left), (int)(rm.bottom - rm.top),
		pRenderer->GetWidth(), pRenderer->GetHeight());
}

void CCoopManager::UpdateCutscene()
{
	bool bCut = coop_enable->GetIVal() && IsCutscene();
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
	CryLogAlways("[Coop] cutscene %s: players 2-4 %s", bCut ? "started" : "ended", bCut ? "hidden" : "shown");
}

#endif // FC_LOCAL_COOP
