//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: joining and leaving a running game.
//
// START on a controller nobody plays with joins as the next player, up to four;
// the screen splits again to fit. Pressed when nobody can come in (a cutscene, the
// pause menu, a level that loads, a restart), it is remembered and they join as
// soon as it is possible. A player whose controller is gone is taken over the same
// way. A controller that belongs to player 1, who plays with keyboard and mouse,
// joins as a new player too. Holding BACK for three seconds leaves (players 2-4),
// with a bar on the screen; any other button during that calls it off.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopNetCouch.h"
#include "Game.h"
#include "GameShared.h"
#include "XServer.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include <IEntitySystem.h>
#include <IScriptSystem.h>
#include <IInput.h>
#include <IMovieSystem.h>

const float *CoopPlayerColor(int nSlot);

static const float kJoinDelay     = 3.0f;    // no joining in the first seconds after a spawn
static const float kLeaveHoldTime = 3.0f;    // hold BACK this long to leave
static const float kLeaveShowTime = 0.5f;    // from here on the bar is shown (a shorter tap teleports)

static const float kSceneRest     = 1.0f;    // no joining this long after a cutscene: often the next one follows at once
static float s_fSceneSeen = -100.0f;         // a cutscene played at this time (real time)

static bool s_bPadSeen[COOP_MAX_PADS];       // it was there at some time in this run

// The self-tests at the end of this file.
static struct SJoinTest
{
	const char *szName;
	bool  bOn, bBlock;               // bBlock: as if a cutscene played
	int   nStep, nSlot, nPad, nCount, nLevel, nMask, nP1Pad;
	int   nPass, nFail, nSkip;
	float fNext, fWaitEnd;
	int   nWasFake, nWasDropin;
	EntityId idVeh;
	Vec3  vHome[COOP_MAX_PLAYERS];
	int   pads[COOP_MAX_PLAYERS];
	bool  in[COOP_MAX_PLAYERS];
	int   nA, nB, nLow;
	EntityId idT[2], idOn;           // shared: a card slot, a button, the one in use
	int   nCase, nMan[3], nText;
	float fWalk;
	Vec3  vMid, vDir;
	Vec3  vA, vB;
} s_jt;

// Why nobody can come in now, 0 = they can.
bool CCoopManager::SceneUp()
{
	if (s_jt.bOn && s_jt.bBlock)
		return true;
	if (!IsCoopOn())
		return false;
	float fNow = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
	if ((GetPlayer(GetP1Id()) && IsCutscene()) || IsVideoUp())
		s_fSceneSeen = fNow;
	return fNow >= s_fSceneSeen && fNow - s_fSceneSeen < kSceneRest;
}

bool CCoopManager::NetSceneUp() { return SceneUp(); }

const char *CCoopManager::JoinBlocked()
{
	if (SceneUp())
		return "after this scene";
	if (m_bMenuOpen || m_pGame->m_bMenuOverlay)
		return "when the game goes on";
	float fNow = Now();
	if (!CanSpawnNow() || m_fRestartAt > 0 || (fNow >= m_players[0].fJoinTime && fNow - m_players[0].fJoinTime < kJoinDelay))
		return "in a moment";
	// Somebody to stand next to. (On a glider there is no ground beside them.)
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		CVehicle *pV = pi ? pi->m_pVehicle : 0;
		bool bGlider = pV && pV->GetEntity() && stricmp(pV->GetEntity()->GetEntityClassName(), "Paraglider") == 0;
		if (pi && pi->IsAlive() && !m_players[i].bDowned && !bGlider && !IsHighUp(pi))
			return 0;
	}
	return "when a teammate has their feet on the ground";
}

// What START on this controller does: the slot it comes in as, -1 = nothing (it is
// playing already), -2 = the game is full.
int CCoopManager::PadFreeFor(int nPad)
{
	int nOwner = GetSlotOfPad(nPad, true);
	if (nOwner > 0)
		return -1;
	// Player 1 plays with keyboard and mouse and has not touched "their" controller:
	// somebody else is holding it.
	bool bKeys = m_fKbUse > 1.0f && m_fKbUse > 2.0f * m_fP1PadUse && m_fP1PadUse < 2.5f;
	if (nOwner == 0 && !bKeys)
		return -1;
	if (nOwner < 0)
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			// (player 1 may play with the keyboard: only if they had a controller)
			int nHad = m_players[i].nPad;
			if (m_players[i].bActive && !m_players[i].bRemote && (nHad >= 0 ? !m_input.GetPad(nHad).connected && (i > 0 || (s_bPadSeen[nHad] && !bKeys)) : i > 0))
				return i;
		}
	if (!coop_dropin->GetIVal() || CoopNetCouchHasPad(nPad))   // (joined game: asked the host already)
		return -1;
	int nSaved = GetSlotOfPad(nPad, false);
	// Who played before gets their own place back (weapons, buttons, colour); everybody
	// else the lowest free one. (Not the place saved for controller 3 while player 2 is free.)
	if (nSaved > 0 && !m_players[nSaved].bActive && m_players[nSaved].bLeftPlace)
		return nSaved;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (!m_players[i].bActive)
			return i;
	return -2;
}

bool CCoopManager::JoinByPad(int nPad)
{
	int nSlot = PadFreeFor(nPad);
	if (nSlot < 0)
		return false;
	const SCoopPadState &pad = m_input.GetPad(nPad);
	m_nPadSwallow[nPad] |= pad.buttons;   // (START is also USE)
	if (m_players[nSlot].bActive)
	{
		CoopTrack("P%d had controller %d, not connected: controller %d takes over", nSlot + 1, m_players[nSlot].nPad + 1, nPad + 1);
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].nPad == nPad)
				m_players[i].nPad = -1;   // (saved for somebody who is not playing)
		m_players[nSlot].nPad = nPad;
		CoopNetCouchSetPad(nSlot, nPad);
		m_players[nSlot].fBackHeld = 0;
		_snprintf(m_szNotice, sizeof(m_szNotice), "%s now plays with controller %d", PlayerName(nSlot).c_str(), nPad + 1);
		m_nNoticeSlot = nSlot;
	}
	else
	{
		bool bFromP1 = m_players[0].nPad == nPad;
		if (bFromP1)
		{
			SCoopPlayer &p1 = m_players[0];
			p1.nPad = -1;
			p1.fBackHeld = 0;
			p1.bAiming = p1.bSprint = false;
			p1.fBHeld = p1.fWeaponHeld = -1;
			m_fP1PadUse = 0;
			m_input.SetRumble(nPad, 0, 0);
			CoopTrack("controller %d was player 1's, who plays with keyboard and mouse: it joins as player %d", nPad + 1, nSlot + 1);
		}
		if (m_bGuest)
		{
			// In somebody else's game: the host gives the number, and says who joined.
			CoopNetCouchAsk(nPad);
			return true;
		}
		Join(nSlot, nPad);
		if (bFromP1)
			_snprintf(m_szNotice, sizeof(m_szNotice), "%s joined - %s: keyboard and mouse", PlayerName(nSlot).c_str(), PlayerName(0, true).c_str());
		m_nNoticeSlot = -1;
	}
	m_szNotice[sizeof(m_szNotice) - 1] = 0;
	m_fNoticeTime = Now();
	SavePadAssignment();
	return true;
}

// Every frame, also in menus and cutscenes: who presses START on a free controller.
void CCoopManager::UpdateJoins()
{
	float fNow = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
	float fDt = CLAMP(fNow - m_fJoinTick, 0.0f, 0.1f);
	m_fJoinTick = fNow;
	for (int k = 0; k < COOP_MAX_PADS; k++)
		if (m_input.GetPad(k).connected)
			s_bPadSeen[k] = true;
	if (!IsCoopOn())
	{
		for (int k = 0; k < COOP_MAX_PADS; k++)
		{
			m_fJoinAsked[k] = m_fJoinFrom[k] = m_fJoinHint[k] = 0;
			m_bJoinSeen[k] = m_input.GetPad(k).connected;
		}
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			m_players[i].bLeftPlace = m_players[i].bJoinWaits = false;
		m_fKbUse = m_fP1PadUse = 0;
		m_nJoinHintLevel = -1;
		return;
	}

	bool bPlaying = InGameNow() && !m_bMenuOpen && !m_pGame->m_bMenuOverlay;

	// Does player 1 play with the keyboard or with the controller? Seconds of use, fading.
	IInput *pInput = m_pGame->GetSystem()->GetIInput();
	IConsole *pConsole = m_pGame->GetSystem()->GetIConsole();
	if (bPlaying && fDt > 0)
	{
		float fKeep = 1.0f - fDt / 15.0f;
		m_fKbUse *= fKeep;
		m_fP1PadUse *= fKeep;
		if (pInput && !pConsole->IsOpened() && (pInput->KeyDown(XKEY_W) || pInput->KeyDown(XKEY_A) || pInput->KeyDown(XKEY_S) || pInput->KeyDown(XKEY_D) ||
			pInput->MouseDown(XKEY_MOUSE1) || pInput->MouseDown(XKEY_MOUSE2) || fabsf(pInput->MouseGetDeltaX()) + fabsf(pInput->MouseGetDeltaY()) > 0.0f))
			m_fKbUse += fDt;
		if (m_players[0].nPad >= 0)
		{
			const SCoopPadState &pad = m_input.GetPad(m_players[0].nPad);
			if (pad.connected && ((pad.buttons & ~(COOP_PAD_START | COOP_PAD_BACK)) || fabsf(pad.lx) + fabsf(pad.ly) > 0.35f || fabsf(pad.rx) + fabsf(pad.ry) > 0.35f))
				m_fP1PadUse += fDt;
		}
	}

	const char *szBlocked = JoinBlocked();
	bool bSayAll = bPlaying && !szBlocked && m_nJoinHintLevel != m_nLevelCounter;   // once per level
	if (bSayAll)
		m_nJoinHintLevel = m_nLevelCounter;
	bool bMenu = m_bMenuOpen || m_nFrame == m_nMenuCloseFrame;
	// Put in on the co-op screen while a cutscene played: before anybody with START.
	bool bCameIn = false;
	for (int i = 1; i < COOP_MAX_PLAYERS && !szBlocked; i++)
	{
		SCoopPlayer &p = m_players[i];
		if (!p.bJoinWaits)
			continue;
		p.bJoinWaits = false;
		if (p.bActive)
			continue;
		int nPad = GetSlotOfPad(p.nPad, true) >= 0 ? -1 : p.nPad;   // (somebody plays with it by now)
		p.nPad = nPad;
		Join(i, nPad);
		bCameIn = true;
		if (nPad >= 0)
		{
			m_fJoinAsked[nPad] = 0;
			m_nPadSwallow[nPad] |= m_input.GetPad(nPad).buttons;
		}
	}
	if (bCameIn)
		SavePadAssignment();
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		const SCoopPadState &pad = m_input.GetPad(k);
		if (!pad.connected)
		{
			// (one missed read is nothing)
			if (m_fJoinAsked[k] > 0 && fNow - m_fJoinAsked[k] > 10.0f)
				m_fJoinAsked[k] = 0;
			m_bJoinSeen[k] = false;
			continue;
		}
		bool bNew = !m_bJoinSeen[k];
		m_bJoinSeen[k] = true;
		int nFor = PadFreeFor(k);
		// (another controller for somebody who is in the game needs no place: also in a cutscene)
		bool bNow = !szBlocked || (nFor >= 0 && m_players[nFor].bActive && !m_bMenuOpen && !m_pGame->m_bMenuOverlay);
		if (nFor == -1)
		{
			m_fJoinAsked[k] = m_fJoinHint[k] = 0;
			continue;
		}
		if (pad.Pressed(COOP_PAD_START) && !pad.Held(COOP_PAD_BACK) && !bMenu &&
			!(m_players[0].nPad == k && m_pGame->m_bMenuOverlay))   // (player 1's own closes the pause menu)
		{
			if (nFor == -2)
			{
				m_fJoinAsked[k] = 0;
				CoopTrack("controller %d START: four players are in the game already", k + 1);
				_snprintf(m_szNotice, sizeof(m_szNotice), "PAD %d: four players are in the game already", k + 1);
				m_szNotice[sizeof(m_szNotice) - 1] = 0;
				m_fNoticeTime = Now(); m_nNoticeSlot = -1;
			}
			else
			{
				m_fJoinAsked[k] = fNow > 0 ? fNow : 0.001f;
				m_fJoinHint[k] = 0;
				if ((szBlocked && !bNow) || fNow < m_fJoinFrom[k])
					CoopTrack("controller %d START: wants to come in as player %d, %s", k + 1, nFor + 1, fNow < m_fJoinFrom[k] ? "they left while down and wait a little" : szBlocked);
			}
		}
		else if (nFor == -2)
		{
			if (m_fJoinAsked[k] > 0)
			{
				_snprintf(m_szNotice, sizeof(m_szNotice), "PAD %d: four players are in the game already", k + 1);
				m_szNotice[sizeof(m_szNotice) - 1] = 0;
				m_fNoticeTime = Now(); m_nNoticeSlot = -1;
			}
			m_fJoinAsked[k] = 0;   // (somebody else was faster: not in by itself when one leaves, minutes later)
		}
		else if (nFor >= 0 && (bSayAll || bNew))
			m_fJoinHint[k] = fNow + 12.0f;
		else if (nFor >= 0 && bPlaying && pad.pressed && m_fJoinHint[k] < fNow + 5.0f)
			m_fJoinHint[k] = fNow + 5.0f;

		if (m_fJoinAsked[k] > 0 && nFor >= 0 && bNow && (fNow >= m_fJoinFrom[k] || m_players[nFor].bActive))
		{
			m_fJoinAsked[k] = 0;
			m_fJoinFrom[k] = 0;
			JoinByPad(k);
		}
	}
}

// Players 2-4: BACK held leaves the game, tapped teleports to player 1. Only while
// playing (not in a cutscene), and not together with another button.
void CCoopManager::UpdateLeaveHold(int nSlot, float fFrameTime, bool bInGame)
{
	SCoopPlayer &p = m_players[nSlot];
	const SCoopPadState &pad = m_input.GetPad(p.nPad);
	bool bPlaying = bInGame && !m_bMenuOpen && !m_pGame->m_bMenuOverlay;
	if (pad.connected && pad.Held(COOP_PAD_BACK) && bPlaying)
	{
		if (pad.buttons & ~COOP_PAD_BACK)
			p.bBackCombo = true;   // BACK + START (the co-op screen) or another button
		if (p.bBackCombo || (m_nPadSwallow[p.nPad] & COOP_PAD_BACK))
		{
			p.fBackHeld = 0;       // (or held since before a menu closed)
			return;
		}
		p.fBackHeld += fFrameTime;
		if (p.fBackHeld >= kLeaveHoldTime)
		{
			CoopTrack("P%d leaves the game (BACK held)", nSlot + 1);
			m_nPadSwallow[p.nPad] |= COOP_PAD_BACK;
			Leave(nSlot);
			_snprintf(m_szNotice, sizeof(m_szNotice), "%s left - %s joins again", PlayerName(nSlot).c_str(), CoopButtonName(COOP_PAD_START, PadTypeOf(nSlot)));
			m_szNotice[sizeof(m_szNotice) - 1] = 0;
		}
		return;
	}
	// BACK (Share / View) tapped: teleport next to player 1.
	if (pad.connected && p.fBackHeld > 0 && p.fBackHeld < kLeaveShowTime && !p.bBackCombo && bPlaying)
		TeleportToP1(nSlot);
	p.fBackHeld = 0;
	p.bBackCombo = false;
}

// Over the picture, with one view or several: who can join, who waits, who is leaving.
void CCoopManager::DrawJoinTexts()
{
	if (!IsCoopOn() || m_bMenuOpen || m_pGame->m_bMenuOverlay || !GetPlayer(GetP1Id()))
		return;
	if (!m_bGuest)
		DrawNetWait();
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	int W = pRenderer ? pRenderer->GetWidth() : 0, H = pRenderer ? pRenderer->GetHeight() : 0;
	if (W < 1 || H < 1)
		return;
	const float fUnit = (float)H / 600.0f;
	float fNow = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
	bool bCut = IsCutscene();
	SCoopRect rcAll;
	rcAll.x = rcAll.y = 0; rcAll.w = W; rcAll.h = H;

	// Top middle, one line per controller.
	const char *szBlocked = JoinBlocked();
	float fSize = 13.0f, fLine = (fSize + 7.0f) * CoopTextScale(), y = 10.0f;
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		if (!m_input.GetPad(k).connected)
			continue;
		char szText[128] = "";
		bool bAsked = m_fJoinAsked[k] > 0;
		int nFor = bAsked || (!bCut && fNow < m_fJoinHint[k]) ? PadFreeFor(k) : -1;
		if (nFor < 0)
			continue;
		if (bAsked && fNow < m_fJoinFrom[k])
			_snprintf(szText, sizeof(szText), "PAD %d: back in the game in %d s", k + 1, (int)(m_fJoinFrom[k] - fNow) + 1);
		else if (bAsked && szBlocked)
			_snprintf(szText, sizeof(szText), "PAD %d joins %s", k + 1, szBlocked);
		else if (!bAsked && !m_players[nFor].bActive && (m_bGuest || !m_players[nFor].bLeftPlace))   // (several may read this: the first one gets the place)
			_snprintf(szText, sizeof(szText), "PAD %d: press %s to join", k + 1, CoopButtonName(COOP_PAD_START, PadTypeOf(nFor)));
		else if (!bAsked)
			_snprintf(szText, sizeof(szText), "PAD %d: press %s to %s %s", k + 1, CoopButtonName(COOP_PAD_START, PadTypeOf(nFor)), m_players[nFor].bActive ? "play as" : "join as", PlayerName(nFor, true).c_str());
		szText[sizeof(szText) - 1] = 0;
		if (!szText[0])
			continue;
		float w = MenuTextWidth(szText, fSize * CoopTextScale()) + 20.0f;
		pRenderer->Set2DMode(1, W, H);
		MenuRect(400.0f - w * 0.5f, y - 3.0f, w, fLine - 2.0f, 0, 0, 0, 0.55f);
		pRenderer->Set2DMode(0, 0, 0);
		const float *c = CoopPlayerColor(NumOf(nFor) - 1);
		float fColor[4] = { 0.4f + 0.6f * c[0], 0.4f + 0.6f * c[1], 0.4f + 0.6f * c[2], 1 };
		CoopLabel(rcAll, W * 0.5f, y * fUnit, fSize, fColor, true, "%s", szText);
		y += fLine;
	}
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		if (!m_players[i].bJoinWaits || m_players[i].bActive || !szBlocked)
			continue;
		const float *c = CoopPlayerColor(i);
		float fColor[4] = { 0.4f + 0.6f * c[0], 0.4f + 0.6f * c[1], 0.4f + 0.6f * c[2], 1 };
		CoopLabel(rcAll, W * 0.5f, y * fUnit, fSize, fColor, true, "%s joins %s", PlayerName(i).c_str(), szBlocked);
		y += fLine;
	}
	if (bCut)
		return;

	// Which view is whose. With one view the co-op messages are drawn here too
	// (the split's own drawing does it otherwise).
	int slots[COOP_MAX_PLAYERS], nViews = 0;
	bool bSplit = IsSplitActive() && CanRenderSplit();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive && GetPlayer(i == 0 ? GetP1Id() : m_players[i].id))
			slots[nViews++] = i;
	if (!bSplit && m_szNotice[0] && m_nNoticeSlot <= 0 && Now() - m_fNoticeTime < 4.0f)
	{
		float fColor[4] = { 1, 0.9f, 0.4f, 1 };
		CoopLabel(rcAll, 6.0f * fUnit, 6.0f * fUnit, 14.0f, fColor, false, "%s", m_szNotice);
	}
	for (int v = 0; v < nViews && bSplit; v++)
	{
		int s = slots[v];
		SCoopPlayer &p = m_players[s];
		if (s == 0 || p.fBackHeld < kLeaveShowTime)
			continue;
		SCoopRect rc;
		GetViewRect(v, nViews, rc);
		float fColor[4] = { 1, 1, 1, 1 };
		CoopLabel(rc, rc.w * 0.5f, rc.h * 0.72f, nViews > 2 ? 13.0f : 15.0f, fColor, true, "Keep holding %s to leave the game", CoopButtonName(COOP_PAD_BACK, PadTypeOf(s)));
		float sx = 800.0f / W, sy = 600.0f / H;
		float bw = rc.w * sx * 0.32f, bh = 6.0f;
		float bx = rc.x * sx + (rc.w * sx - bw) * 0.5f, by = (rc.y + rc.h * 0.72f) * sy + 22.0f * CoopTextScale();
		float f = CLAMP((p.fBackHeld - kLeaveShowTime) / (kLeaveHoldTime - kLeaveShowTime), 0.0f, 1.0f);
		const float *c = CoopPlayerColor(NumOf(s) - 1);
		pRenderer->Set2DMode(1, W, H);
		MenuRect(bx - 2, by - 2, bw + 4, bh + 4, 0, 0, 0, 0.7f);
		MenuRect(bx, by, bw, bh, 0.2f, 0.2f, 0.2f, 0.8f);
		MenuRect(bx, by, bw * f, bh, c[0], c[1], c[2], 0.95f);
		pRenderer->Set2DMode(0, 0, 0);
	}
}

//////////////////////////////////////////////////////////////////////
// Self-tests: coop_selftest=dropin (in a loaded level, 2-4 players, on foot) and
// coop_selftest=slots (the controllers on the split screen, in a level or in the
// main menu). They use the stand-in controllers (coop_fakepad) by themselves.
// Results: "SELFTEST dropin / slots" lines in coop_tracker.log.
//////////////////////////////////////////////////////////////////////
void CCoopManager::JoinTestResult(int nKind, const char *szFormat, ...)
{
	char szMsg[400];
	va_list va;
	va_start(va, szFormat);
	_vsnprintf(szMsg, sizeof(szMsg), szFormat, va);
	va_end(va);
	szMsg[sizeof(szMsg) - 1] = 0;
	static const char *s_k[3] = { "PASS", "FAIL", "SKIPPED" };
	if (nKind == 0) s_jt.nPass++; else if (nKind == 1) s_jt.nFail++; else s_jt.nSkip++;
	CoopTrack("SELFTEST %s: %s - %s", s_jt.szName, s_k[nKind], szMsg);
}

// The picture on the screen into the game folder.
void CCoopManager::JoinTestPicture(const char *szWhat)
{
	char szFile[96];
	_snprintf(szFile, sizeof(szFile), "coop_pic_%s.jpg", szWhat);
	szFile[sizeof(szFile) - 1] = 0;
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	if (pRenderer)
		pRenderer->ScreenShot(szFile);
	FILE *f = fopen(szFile, "rb");
	JoinTestResult(f ? 0 : 2, "%s: %s", szWhat, f ? szFile : "no file was written, take the picture from outside (shown for 4 s)");
	if (f)
		fclose(f);
}

void CCoopManager::JoinTestStart(const char *szTest)
{
	if (s_jt.bOn)
	{
		CoopTrack("SELFTEST %s: another one is running", szTest);
		return;
	}
	s_jt = SJoinTest();
	s_jt.bOn = true;
	bool bScene = strcmp(szTest, "scene") == 0;
	bool bVote = strcmp(szTest, "vote") == 0;
	bool bPlace = strcmp(szTest, "place") == 0;
	s_jt.szName = bPlace ? "place" : bVote ? "vote" : bScene ? "scene" : strcmp(szTest, "shared") == 0 ? "shared" : (szTest[0] == 's' ? "slots" : (szTest[0] == 'p' ? "pictures" : "dropin"));
	s_jt.nStep = bPlace ? 600 : bVote ? 500 : bScene ? 400 : strcmp(szTest, "shared") == 0 ? 300 : (szTest[0] == 's' ? 100 : (szTest[0] == 'p' ? 200 : 0));
	ICVar *pFake = m_pGame->GetSystem()->GetIConsole()->GetCVar("coop_fakepad");
	s_jt.nWasFake = pFake ? pFake->GetIVal() : 0;
	if (pFake)
		pFake->Set(1);
	s_jt.nWasDropin = coop_dropin->GetIVal();
	coop_dropin->Set(1);
	s_jt.fNext = CoopSeconds() + 1.0f;
	CoopTrack("SELFTEST %s: started (%d player(s) in the game)", szTest, GetPlayerCount());
}

// A self-test started while the level's opening scene plays judged a game that stands still.
// It waits until the players can play.
static char s_szTestWaits[64];
static float s_fTestOkFrom, s_fTestWaitEnd;

bool CCoopManager::SelfTestWait(const char *szMode)
{
	static const char *s_any[] = { "menu", "pages", "slots", "binds", "controls", 0 };   // need no running game
	for (int i = 0; s_any[i]; i++)
		if (szMode && stricmp(szMode, s_any[i]) == 0)
			return false;
	if (!szMode || !szMode[0] || !IsCoopOn() || !GetPlayer(GetP1Id()) || m_bMenuOpen || m_pGame->m_bMenuOverlay || !JoinBlocked())
		return false;
	_snprintf(s_szTestWaits, sizeof(s_szTestWaits), "%s", szMode);
	s_szTestWaits[sizeof(s_szTestWaits) - 1] = 0;
	s_fTestOkFrom = 0;
	s_fTestWaitEnd = CoopSeconds() + 180.0f;
	CoopTrack("SELFTEST %s: waits, a scene plays or the level has just started", s_szTestWaits);
	return true;
}

void CCoopManager::JoinTestTick()
{
	if (s_szTestWaits[0])
	{
		float fNow = CoopSeconds();
		if (JoinBlocked())
			s_fTestOkFrom = 0;
		else if (s_fTestOkFrom <= 0)
			s_fTestOkFrom = fNow;
		if (fNow > s_fTestWaitEnd)
		{
			CoopTrack("SELFTEST %s: not started, nobody could play for 3 minutes", s_szTestWaits);
			s_szTestWaits[0] = 0;
		}
		else if (s_fTestOkFrom > 0 && fNow - s_fTestOkFrom > 2.0f)
		{
			char szMode[64];
			strcpy(szMode, s_szTestWaits);
			s_szTestWaits[0] = 0;
			StartSelfTest(szMode);
		}
	}
	if (!s_jt.bOn || CoopSeconds() < s_jt.fNext)
		return;
	int nWas = s_jt.nStep;
	int nWait = JoinTestStep();       // tenths of a second; -1 = the end
	if (nWait >= 0)
	{
		if (s_jt.nStep == nWas)
			s_jt.nStep++;
		s_jt.fNext = CoopSeconds() + nWait * 0.1f;
		return;
	}
	s_jt.bOn = s_jt.bBlock = false;
	coop_dropin->Set(s_jt.nWasDropin);
	ICVar *pFake = m_pGame->GetSystem()->GetIConsole()->GetCVar("coop_fakepad");
	if (pFake)
		pFake->Set(s_jt.nWasFake);
	CoopTrack("SELFTEST %s: DONE - %d PASS, %d FAIL, %d SKIPPED", s_jt.szName, s_jt.nPass, s_jt.nFail, s_jt.nSkip);
}

// coop_selftest=shared: two players at one card slot or button. Both walk to it, one
// after the other; each of them must be able to use it while the other one stands there.
struct SSharedCase { int nKind, nFirst, nSecond, nPress; };   // kind: 0 card slot, 1 button, 2 button switched on later
static const SSharedCase s_shared[] =
{
	{ 0, 0, 1, 1 }, { 0, 0, 1, 0 }, { 0, 1, 0, 0 }, { 0, 1, 0, 1 }, { 0, 1, 2, 2 },
	{ 1, 0, 1, 1 }, { 1, 0, 1, 0 }, { 1, 1, 0, 0 }, { 1, 1, 0, 1 }, { 1, 1, 2, 2 },
	{ 2, 0, 1, 1 }, { 2, 0, 1, 0 },
};
static const int kSharedCases = sizeof(s_shared) / sizeof(s_shared[0]);

int CCoopManager::SharedAsk(EntityId id, const char *szOp, const char *szResult)
{
	char szCode[200];
	_snprintf(szCode, sizeof(szCode), "g_CoopShOk = 0; if (Coop_ShTest) then Coop_ShTest(%d, \"%s\", %.3f, %.3f, %.3f); end", (int)id, szOp, s_jt.vMid.x, s_jt.vMid.y, s_jt.vMid.z + 1.0f);
	szCode[sizeof(szCode) - 1] = 0;
	RunScript(szCode);
	int n = 0;
	CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), szResult ? szResult : "g_CoopShOk", n);
	return n;
}

// A level line, 5 m long, for two players to walk towards each other.
bool CCoopManager::SharedFindPlace()
{
	IEntity *pP1 = GetEntity(GetP1Id());
	IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
	if (!pP1 || !pWorld)
		return false;
	Vec3 vHome = pP1->GetPos();
	for (int c = 0; c < 25; c++)
	{
		float fC = DEG2RAD(45.0f * c), fR = c ? 2.0f * (1 + (c - 1) / 8) : 0.0f, fZ0 = 0, fZ = 0;
		Vec3 vC = vHome + Vec3(fR * cry_cosf(fC), fR * cry_sinf(fC), 0);
		if (!FloorUnder(vC + Vec3(0, 0, 1.0f), 2.2f, pP1, fZ0))
			continue;
		vC.z = fZ0;
		for (int a = 0; a < 6; a++)
		{
			Vec3 vD(cry_cosf(DEG2RAD(30.0f * a)), cry_sinf(DEG2RAD(30.0f * a)), 0);
			Vec3 vSide(-vD.y, vD.x, 0);
			bool bOk = true;
			for (int k = -6; k <= 6 && bOk; k++)
				for (int s = -1; s <= 1 && bOk; s++)
					bOk = FloorUnder(vC + vD * (k * 0.4f) + vSide * (s * 0.35f) + Vec3(0, 0, 1.0f), 1.6f, pP1, fZ) && fabsf(fZ - fZ0) < 0.25f;
			for (int s = -1; s <= 1 && bOk; s++)
				for (int h = 0; h < 2 && bOk; h++)
				{
					ray_hit hit;
					bOk = !pWorld->RayWorldIntersection(vectorf(vC - vD * 2.6f + vSide * (s * 0.35f) + Vec3(0, 0, h ? 1.5f : 0.5f)), vectorf(vD * 5.2f),
						ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable, &hit, 1);
				}
			for (int j = 0; j < COOP_MAX_PLAYERS && bOk; j++)
			{
				IEntity *pj = m_players[j].bActive && j != s_jt.nMan[0] && j != s_jt.nMan[1] && j != s_jt.nMan[2] ? GetEntity(m_players[j].id) : 0;
				bOk = !pj || (pj->GetPos() - vC).Length() > 3.2f;
			}
			if (bOk)
			{
				s_jt.vMid = vC;
				s_jt.vDir = vD;
				return true;
			}
		}
	}
	return false;
}

int CCoopManager::SharedTestStep()
{
	static const char *s_kind[3] = { "card slot", "button", "button switched on later" };
	if (s_jt.nStep > 300 && s_jt.nLevel != m_nLevelCounter)
	{
		JoinTestResult(2, "another level or a load in the middle of it");
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			m_players[i].nPad = s_jt.pads[i];
		return -1;
	}
	const SSharedCase &c = s_shared[min(s_jt.nCase, kSharedCases - 1)];
	int nFirst = s_jt.nMan[c.nFirst], nSecond = s_jt.nMan[c.nSecond], nPress = s_jt.nMan[c.nPress];
	#define MAN(slot) ((slot) < 0 ? 0 : GetEntity((slot) == 0 ? GetP1Id() : m_players[slot].id))

	switch (s_jt.nStep)
	{
	case 300:
		s_jt.nLevel = m_nLevelCounter;
		s_jt.nCase = 0;
		s_jt.idT[0] = s_jt.idT[1] = s_jt.idOn = 0;
		s_jt.nMan[0] = 0; s_jt.nMan[1] = s_jt.nMan[2] = -1;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			s_jt.pads[i] = m_players[i].nPad;
			if (i > 0 && m_players[i].bActive && GetPlayer(m_players[i].id) && s_jt.nMan[2] < 0)
				s_jt.nMan[s_jt.nMan[1] < 0 ? 1 : 2] = i;
		}
		if (!IsCoopOn() || !InGameNow() || m_bMenuOpen || s_jt.nMan[1] < 0)
		{
			JoinTestResult(2, "needs a loaded level and two players or more");
			return -1;
		}
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive && m_players[i].nPad < 0)
				for (int k = 0; k < COOP_MAX_PADS && m_players[i].nPad < 0; k++)
					if (GetSlotOfPad(k, false) < 0)
						m_players[i].nPad = k;
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 90.0f;
		SeatsEverybodyOut();
		return 25;
	case 301:
	{
		// a card slot and a button nobody has used yet
		string szDummy;
		m_fNextTriggerScan = 0;
		if (CPlayer *pP1 = GetPlayer(GetP1Id()))
			UseTriggers(0, pP1, false, &szDummy);
		for (size_t k = 0; k < m_keyTriggers.size() && !s_jt.idT[0]; k++)
			if (SharedAsk(m_keyTriggers[k], "free", 0))
				s_jt.idT[0] = m_keyTriggers[k];
		for (size_t k = 0; k < m_useTriggers.size() && !s_jt.idT[1]; k++)
			if (SharedAsk(m_useTriggers[k], "free", 0))
				s_jt.idT[1] = m_useTriggers[k];
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (IEntity *pi = m_players[i].bActive ? MAN(i) : 0)
				s_jt.vHome[i] = pi->GetPos();
		if (!s_jt.idT[0])
			JoinTestResult(2, "%s: this level has none that is still unused", s_kind[0]);
		if (!s_jt.idT[1])
			JoinTestResult(2, "%s: this level has none that is still unused", s_kind[1]);
		if (!s_jt.idT[0] && !s_jt.idT[1])
		{
			s_jt.nStep = 320;
			return 0;
		}
		if (!SharedFindPlace())
		{
			JoinTestResult(2, "no level place 5 m long near player 1: go to open ground");
			s_jt.nStep = 320;
			return 0;
		}
		return 2;
	}
	case 302:
	{
		// the next case: the trigger between the two, both 2.2 m from it
		if (s_jt.nCase >= kSharedCases)
		{
			s_jt.nStep = 320;
			return 1;
		}
		EntityId idT = s_jt.idT[c.nKind ? 1 : 0];
		if (!idT || nFirst < 0 || nSecond < 0 || !MAN(nFirst) || !MAN(nSecond))
		{
			s_jt.nCase++;
			s_jt.nStep = 303;
			return 0;
		}
		if (s_jt.idOn != idT)
		{
			if (s_jt.idOn)
				SharedAsk(s_jt.idOn, "end", 0);
			s_jt.idOn = SharedAsk(idT, "begin", 0) ? idT : 0;
			if (!s_jt.idOn)
			{
				JoinTestResult(2, "%s: could not be used for the test", s_kind[c.nKind]);
				s_jt.idT[c.nKind ? 1 : 0] = 0;
				s_jt.nStep = 303;
				return 0;
			}
		}
		for (int i = 0; i < 3; i++)
			if (IEntity *pi = MAN(s_jt.nMan[i]))
			{
				int nS = s_jt.nMan[i];
				Vec3 v = nS == nFirst ? s_jt.vMid - s_jt.vDir * 2.2f : (nS == nSecond ? s_jt.vMid + s_jt.vDir * 2.2f : s_jt.vHome[nS]);
				if (nS != nFirst && nS != nSecond && (v - s_jt.vMid).Length() < 3.0f)
					v = s_jt.vMid + Vec3(-s_jt.vDir.y, s_jt.vDir.x, 0) * 2.0f;
				pi->SetPos(v + Vec3(0, 0, 0.1f));
			}
		SharedAsk(s_jt.idOn, c.nKind == 2 ? "off" : "on", 0);
		s_jt.nStep = 304;
		return 8;
	}
	case 303:
		s_jt.nStep = 302;
		return 0;
	case 304:      // the first one walks to it
	case 307:      // the second one, the first still stands there
		s_jt.fWalk = CoopSeconds() + 4.0f;
		return 0;
	case 305:
	case 308:
	{
		int nWho = s_jt.nStep == 305 ? nFirst : nSecond;
		IEntity *pi = MAN(nWho);
		Vec3 v = pi ? pi->GetPos() - s_jt.vMid : Vec3(0, 0, 0);
		if (pi && v.x * v.x + v.y * v.y > 0.6f * 0.6f && CoopSeconds() < s_jt.fWalk)
		{
			float st[4] = { 0, 0.5f, 0, 0 };
			RouteFace(nWho, s_jt.vMid + Vec3(0, 0, 1.6f), true);
			RoutePad(nWho, 0, 0.12f, st);
			s_jt.nStep = s_jt.nStep == 305 ? 330 : 331;   // (again in the next frame)
			return 0;
		}
		return 5;
	}
	case 330:
		s_jt.nStep = 305;
		return 0;
	case 331:
		s_jt.nStep = 308;
		return 0;
	case 306:
		s_jt.nA = SharedAsk(s_jt.idOn, "look", "g_CoopShWho") - 1;
		return 0;
	case 309:
		if (c.nKind == 2)
			SharedAsk(s_jt.idOn, "switch", 0);
		return 4;
	case 310:
	{
		// (the text for the one the game does not look at)
		s_jt.nB = SharedAsk(s_jt.idOn, "look", "g_CoopShWho") - 1;
		int nReads = c.nKind == 2 ? nPress : nSecond;
		s_jt.nText = nReads == s_jt.nB || !m_players[nReads].szNearLabel.empty() ? 1 : 0;
		RouteFace(nPress, s_jt.vMid + Vec3(0, 0, 1.0f), true);
		TestPad(nPress, m_players[nPress].nPad, PadBind(nPress, COOP_ACT_USE), 0.2f, 0, true);
		return 8;
	}
	case 311:
	{
		int nWho = SharedAsk(s_jt.idOn, "look", "g_CoopShWho") - 1, nDone = 0;
		CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopShDone", nDone);
		float fOff[2] = { 99.0f, 99.0f };
		for (int i = 0; i < 2; i++)
			if (IEntity *pi = MAN(i ? nSecond : nFirst))
				fOff[i] = sqrtf((pi->GetPos().x - s_jt.vMid.x) * (pi->GetPos().x - s_jt.vMid.x) + (pi->GetPos().y - s_jt.vMid.y) * (pi->GetPos().y - s_jt.vMid.y));
		// not a judgement: the players did not get there, or the game did not see the first one come in
		if (fOff[0] > 0.7f || fOff[1] > 0.7f)
			JoinTestResult(2, "%s, player %d presses: the players stood %.1f m and %.1f m from it (pushed, or no way)", s_kind[c.nKind], nPress + 1, fOff[0], fOff[1]);
		else if (c.nKind != 2 && s_jt.nA != nFirst)
			JoinTestResult(2, "%s, player %d presses: the game did not notice player %d coming in first (it has player %d)", s_kind[c.nKind], nPress + 1, nFirst + 1, s_jt.nA + 1);
		else
			JoinTestResult(nDone && nWho == nPress && s_jt.nText ? 0 : 1, "%s, player %d there first, player %d beside them, player %d presses: %s (by player %d), its text %s", s_kind[c.nKind],
				nFirst + 1, nSecond + 1, nPress + 1, nDone ? "it works" : "NO ANSWER", nWho + 1, s_jt.nText ? "is shown to the other one too" : "is NOT shown to the other one");
		s_jt.nCase++;
		s_jt.nStep = 302;
		return 3;
	}
	case 320:
		if (s_jt.idOn)
			SharedAsk(s_jt.idOn, "end", 0);
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			if (IEntity *pi = m_players[i].bActive ? MAN(i) : 0)
				pi->SetPos(s_jt.vHome[i] + Vec3(0, 0, 0.1f));
			m_players[i].nPad = s_jt.pads[i];
		}
		m_fNoFollowUntil = Now() + 3.0f;
		return -1;
	}
	#undef MAN
	return -1;
}

// coop_selftest=place: every partner on this PC leaves and comes back while the others
// stand still, once as it is and once with a teammate on the place they had. Nobody in the
// game may be moved, and the new one needs ground, room and no edge beside them.
int CCoopManager::PlaceTestStep()
{
	static Vec3 s_vWas[COOP_MAX_PLAYERS], s_vJoin;
	static int s_nAi = 1;
	ICVar *pAi = m_pGame->GetSystem()->GetIConsole()->GetCVar("ai_systemupdate");
	#define MAN(slot) (m_players[slot].bActive ? GetEntity((slot) == 0 ? GetP1Id() : m_players[slot].id) : 0)
	const int n = 1 + s_jt.nCase / 2;              // who leaves
	const bool bOnPlace = (s_jt.nCase & 1) != 0;   // a teammate goes to their old place
	if (s_jt.nStep > 600 && s_jt.nLevel != m_nLevelCounter)
	{
		JoinTestResult(2, "another level or a load in the middle of it");
		if (pAi)
			pAi->Set(s_nAi);
		return -1;
	}
	switch (s_jt.nStep)
	{
	case 600:
		if (!IsCoopOn() || m_bGuest || !InGameNow() || m_bMenuOpen || GetPlayerCount() < 2)
		{
			JoinTestResult(2, "needs a loaded level and two players or more, on the host");
			return -1;
		}
		s_jt.nLevel = m_nLevelCounter;
		s_jt.nCase = 0;
		// (no bullets: they push people too)
		s_nAi = pAi ? pAi->GetIVal() : 1;
		if (pAi)
			pAi->Set(0);
		m_fNoFollowUntil = Now() + 120.0f;
		SeatsEverybodyOut();
		return 20;
	case 601:
	{
		if (n >= COOP_MAX_PLAYERS)
		{
			s_jt.nStep = 605;
			return 0;
		}
		IEntity *pMe = MAN(n);
		if (!pMe || m_players[n].bRemote || m_players[n].bDowned)
		{
			s_jt.nCase++;
			s_jt.nStep = 606;
			return 0;
		}
		s_jt.vMid = pMe->GetPos();
		s_jt.nPad = m_players[n].nPad;
		Leave(n);
		if (bOnPlace)
		{
			// the last partner still in the game; with two players that is player 1
			int nWho = 0;
			for (int j = 1; j < COOP_MAX_PLAYERS; j++)
				if (MAN(j) && !m_players[j].bRemote)
					nWho = j;
			if (IEntity *pj = MAN(nWho))
				pj->SetPos(s_jt.vMid + Vec3(0, 0, 0.05f));
		}
		return 20;
	}
	case 602:
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
			if (IEntity *pj = MAN(j))
				s_vWas[j] = pj->GetPos();
		Join(n, s_jt.nPad);
		return 8;      // (the place is checked and put right within the first moment)
	case 603:
		s_vJoin = MAN(n) ? MAN(n)->GetPos() : Vec3(0, 0, 0);
		return 30;
	case 604:
	{
		IEntity *pMe = MAN(n);
		if (!pMe)
		{
			JoinTestResult(1, "player %d did not come back", n + 1);
			s_jt.nCase++;
			s_jt.nStep = 601;
			return 0;
		}
		Vec3 v = pMe->GetPos();
		float fMost = 0, fNear = 1e6f, fFloor = 0;
		int nMost = -1;
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
		{
			IEntity *pj = j != n ? MAN(j) : 0;
			if (!pj)
				continue;
			float fWent = (pj->GetPos() - s_vWas[j]).Length();
			if (fWent > fMost) { fMost = fWent; nMost = j; }
			fNear = min(fNear, (pj->GetPos() - v).Length());
		}
		bool bFloor = FloorUnder(v + Vec3(0, 0, 0.5f), 1.2f, pMe, fFloor);
		bool bSafe = SpotSafe(v, pMe, 0);
		float fSlid = (v - s_vJoin).Length();
		JoinTestResult(fMost < 0.3f && bFloor && fNear > 0.55f && fNear < 12.0f && fSlid < 0.5f ? (bSafe ? 0 : 2) : 1,
			"player %d joins%s: at %.1f %.1f %.1f, %s, %s, %.2f m from the nearest teammate, slid %.2f m; player %d moved most: %.2f m", n + 1,
			bOnPlace ? " while a teammate stands on their place" : "", v.x, v.y, v.z, bFloor ? "on the ground" : "NO GROUND", bSafe ? "no edge" : "AT AN EDGE (no better place?)",
			fNear, fSlid, nMost + 1, fMost);
		s_jt.nCase++;
		s_jt.nStep = 601;
		return 3;
	}
	case 605:
		if (pAi)
			pAi->Set(s_nAi);
		m_fNoFollowUntil = Now() + 3.0f;
		return -1;
	case 606:      // (nobody to test there: the next one)
		s_jt.nStep = 601;
		return 0;
	}
	#undef MAN
	return -1;
}

// coop_selftest=scene: nobody comes in while a cutscene plays. The level's camera goes to
// an entity as a cutscene's does (the mod sees no difference), so every moment can be
// tried in any level: before, during, the end, a skip, two scenes in a row.
void CCoopManager::SceneTestCamera(bool bOn)
{
	CXClient *pClient = m_pGame->m_pClient;
	if (!pClient)
		return;
	SCameraParams cam;
	IEntity *pP1 = GetEntity(GetP1Id());
	if (bOn && pP1)
	{
		IEntityCamera *pCam = pP1->GetCamera();
		cam.nCameraId = (unsigned short)pP1->GetId();
		cam.fFOV = pCam ? pCam->GetFov() : DEG2RAD(90.0f);
	}
	pClient->SetEntityCamera(cam);
}

void CoopVoteState(int &nKind, int &nHave, int &nNeed, bool &bDecided);
int CoopVoteSkips();
extern std::vector<string> g_coopEvents;

// coop_selftest=vote: the scene's skip vote with the players of this PC (a level, 2-4 players,
// each with a controller; player 1 votes with the skip key). The test scene is a camera
// like a cutscene's (SceneTestCamera). Joined PCs: the online self-test / checklist.
int CCoopManager::VoteTestStep()
{
	int nKind, nHave, nNeed, nAct = 0, act[COOP_MAX_PLAYERS];
	bool bDone;
	CoopVoteState(nKind, nHave, nNeed, bDone);
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive && !m_players[i].bRemote)
			act[nAct++] = i;
	if (s_jt.nStep > 500 && (s_jt.nLevel != m_nLevelCounter || !GetPlayer(GetP1Id())))
	{
		SceneTestCamera(false);
		JoinTestResult(2, "another level or a load in the middle of it");
		return -1;
	}
	// every player but the ones named in nSkipBits holds A
	#define HOLDA(skipbits) for (int k = 0; k < nAct; k++) if (act[k] > 0 && !((skipbits) & (1 << act[k])) && m_players[act[k]].nPad >= 0) m_input.Simulate(m_players[act[k]].nPad, COOP_PAD_A, 1.2f, 0)
	switch (s_jt.nStep)
	{
	case 500:
		if (nAct < 2)
		{
			JoinTestResult(2, "needs 2 or more players on this PC");
			return -1;
		}
		for (int k = 1; k < nAct; k++)
			if (m_players[act[k]].nPad < 0)
			{
				JoinTestResult(2, "player %d has no controller", act[k] + 1);
				return -1;
			}
		s_jt.nLevel = m_nLevelCounter;
		s_jt.nCount = nAct;
		s_jt.nSlot = act[nAct - 1];          // the one who does not vote and leaves
		s_jt.nPad = m_players[s_jt.nSlot].nPad;
		SceneTestCamera(true);
		return 6;
	case 501:
		JoinTestResult(nKind == 1 && nNeed == nAct ? 0 : 1, "scene begins: kind %d, %d of %d must agree", nKind, nHave, nNeed);
		VoteCast(0);                       // player 1's vote
		return 6;
	case 502:
		JoinTestResult(nHave == 1 && !bDone && IsCutscene() ? 0 : 1, "one vote of %d: the scene plays on (have %d, decided %d)", nAct, nHave, bDone ? 1 : 0);
		HOLDA(1 << s_jt.nSlot);
		return 20;
	case 503:
		JoinTestResult(nHave == nAct - 1 && !bDone && IsCutscene() ? 0 : 1, "all but one hold A: 0.8 s later %d of %d, the scene plays on (decided %d)", nHave, nAct, bDone ? 1 : 0);
		s_jt.nA = CoopVoteSkips();
		Leave(s_jt.nSlot);               // the one who did not vote leaves: the rest decide
		return 8;
	case 504:
		// (nAct counts those still here: one less than at the start)
		JoinTestResult(CoopVoteSkips() > s_jt.nA && nAct == s_jt.nCount - 1 && (nNeed == nAct || nAct < 2) ? 0 : 1, "that one leaves: %d of %d agree, skipped %d time(s), %d player(s) left", nHave, nNeed, CoopVoteSkips() - s_jt.nA, nAct);
		SceneTestCamera(false);
		return 10;
	case 505:
		JoinTestResult(nKind == 0 ? 0 : 1, "scene over: the vote is cleared (kind %d)", nKind);
		SceneTestCamera(true);
		return 6;
	case 506:
		JoinTestResult(nKind == 1 && nHave == 0 && !bDone ? 0 : 1, "new scene: votes start fresh (have %d, decided %d)", nHave, bDone ? 1 : 0);
		s_jt.nA = CoopVoteSkips();
		VoteCast(0);
		HOLDA(0);
		return 20;
	case 507:
		// (one player left watching: the key skips at once, no vote; else the vote is won)
		JoinTestResult(CoopVoteSkips() > s_jt.nA ? 0 : 1, "everybody now (%d player(s)): skipped %d time(s) (have %d of %d)", nAct, CoopVoteSkips() - s_jt.nA, nHave, nNeed);
		SceneTestCamera(false);
		m_input.Simulate(s_jt.nPad, COOP_PAD_START, 0.2f, 0);      // the one who left comes back
		return 60;
	case 508:
		JoinTestResult(GetPlayerCount() >= s_jt.nCount ? 0 : 2, "the one who left is back (%d player(s))", GetPlayerCount());
		if (GetPlayerCount() < 2)
			return -1;
		s_jt.nA = CoopVoteSkips();
		g_coopEvents.push_back("levelend:video:dam.bik");       // a story video with several players
		return 20;
	case 509:
		if (!IsVideoUp())
		{
			JoinTestResult(2, "no video came up (dam.bik cannot be played?)");
			return -1;
		}
		// (what a key does: the video page calls the game's own stop)
		RunScript("UI:StopCutScene();");
		RunScript("Game:CoopSkipKey();");          // SPACE / F7 as the game binds them
		m_pGame->SendMessage("Switch");            // ESC: the engine's console sends this by itself
		return 15;
	case 510:
		JoinTestResult(IsVideoUp() && CoopVoteSkips() == s_jt.nA ? 0 : 1, "one tap (the page's stop, the skip key, ESC) during a video with %d players: the video plays on (video %s, skips %d)", GetPlayerCount(), IsVideoUp() ? "on" : "OVER", CoopVoteSkips() - s_jt.nA);
		VoteCast(0);
		for (int k = 1; k < COOP_MAX_PLAYERS; k++)
			if (m_players[k].bActive && !m_players[k].bRemote && m_players[k].nPad >= 0)
				m_input.Simulate(m_players[k].nPad, COOP_PAD_A, 1.4f, 0);
		return 25;
	case 511:
		JoinTestResult(!IsVideoUp() && !m_pGame->m_bMenuOverlay ? 0 : 1, "everybody voted: the video is %s, the menu is %s", IsVideoUp() ? "STILL ON" : "over", m_pGame->m_bMenuOverlay ? "OPEN" : "closed");
		return -1;
	}
	#undef HOLDA
	return -1;
}

int CCoopManager::SceneTestStep()
{
	const int n = s_jt.nSlot, nPad = s_jt.nPad;
	if (s_jt.nStep > 400 && (s_jt.nLevel != m_nLevelCounter || !GetPlayer(GetP1Id())))
	{
		SceneTestCamera(false);
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			m_players[i].nPad = s_jt.pads[i];
		JoinTestResult(2, "another level or a load in the middle of it");
		return -1;
	}
	SCoopPlayer &p = m_players[n];
	CPlayer *pMe = n > 0 && p.bActive ? GetPlayer(p.id) : 0;
	bool bBody = pMe && pMe->GetEntity();
	bool bUp = bBody && pMe->IsAlive() && !pMe->GetEntity()->IsHidden() && p.nPad == nPad && GetPlayerCount() == s_jt.nCount;
	bool bOut = !p.bActive && !bBody && GetPlayerCount() == s_jt.nCount - 1;
	bool bAsked = m_fJoinAsked[nPad < 0 ? 0 : nPad] > 0;
	char szState[128];
	_snprintf(szState, sizeof(szState), "player %d %s, %d player(s), START %s", n + 1, !p.bActive ? "is out" : (!bBody ? "is in, no body yet" : (pMe->GetEntity()->IsHidden() ? "is in, hidden" : "is in")),
		GetPlayerCount(), bAsked ? "remembered" : "not waiting");
	szState[sizeof(szState) - 1] = 0;
	#define START() m_input.Simulate(nPad, COOP_PAD_START, 0.2f, 0)

	switch (s_jt.nStep)
	{
	case 400:
	{
		int nLast = 0;
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive && GetPlayer(m_players[i].id))
				nLast = i;
		if (!IsCoopOn() || !InGameNow() || m_bMenuOpen || !nLast)
		{
			JoinTestResult(2, "needs a loaded level and two players or more");
			return -1;
		}
		s_jt.nLevel = m_nLevelCounter;
		s_jt.nSlot = nLast;
		s_jt.nCount = GetPlayerCount();
		s_jt.nMask = 0;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			s_jt.pads[i] = m_players[i].nPad;
			if (m_players[i].bActive)
				s_jt.nMask |= 1 << i;
			if (m_players[i].bActive && m_players[i].nPad < 0)
				for (int k = 0; k < COOP_MAX_PADS && m_players[i].nPad < 0; k++)
					if (GetSlotOfPad(k, true) < 0)
						m_players[i].nPad = k;
		}
		s_jt.nPad = m_players[nLast].nPad;
		s_jt.nP1Pad = m_players[0].nPad;
		if (s_jt.nPad < 0)
		{
			JoinTestResult(2, "player %d has no controller", nLast + 1);
			return -1;
		}
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 3.0f;
		SeatsEverybodyOut();
		return 25;
	}
	case 401:
		Leave(n);
		return 10;
	case 402:
		START();
		return 45;
	case 403:
		JoinTestResult(bUp ? 0 : 1, "no cutscene, START: joins (%s)", szState);
		Leave(n);
		return 10;

	// during
	case 404:
		SceneTestCamera(true);
		return 3;
	case 405:
	case 406:
		START();
		return s_jt.nStep == 405 ? 5 : 10;
	case 407:
		JoinTestResult(IsCutscene() && bOut && bAsked ? 0 : 1, "START twice during a cutscene: nobody comes in (%s)", szState);
		SceneTestCamera(false);
		return 4;
	case 408:
		JoinTestResult(bOut ? 0 : 1, "0.4 s after its end: not yet (%s)", szState);
		return 40;
	case 409:
		JoinTestResult(bUp ? 0 : 1, "after it: joins once (%s)", szState);
		Leave(n);
		return 10;

	// just before
	case 410:
		START();
		return 1;
	case 411:
		SceneTestCamera(true);
		return 3;
	case 412:
		s_jt.nA = bBody ? 1 : 0;
		return 12;
	case 413:
		JoinTestResult((bBody ? 1 : 0) == s_jt.nA && (!bBody || pMe->GetEntity()->IsHidden()) ? 0 : 1, "START 0.1 s before a cutscene: nobody appears during it (body at its start %d, now %d; %s)", s_jt.nA, bBody ? 1 : 0, szState);
		SceneTestCamera(false);
		return 45;
	case 414:
		JoinTestResult(bUp ? 0 : 1, "after it (%s)", szState);
		Leave(n);
		return 10;

	// in the frame it ends
	case 415:
		SceneTestCamera(true);
		return 12;
	case 416:
		SceneTestCamera(false);
		START();
		return 4;
	case 417:
		JoinTestResult(bOut ? 0 : 1, "START in the frame a cutscene ends: not at once (%s)", szState);
		return 40;
	case 418:
		JoinTestResult(bUp ? 0 : 1, "a moment later: joins (%s)", szState);
		Leave(n);
		return 10;

	// right after a skip
	case 419:
		SceneTestCamera(true);
		return 5;
	case 420:
		if (s_jt.nP1Pad >= 0)
			m_input.Simulate(s_jt.nP1Pad, COOP_PAD_A, 1.0f, 0);
		return 10;
	case 421:
		SceneTestCamera(false);
		return 1;
	case 422:
		START();
		return 3;
	case 423:
		JoinTestResult(bOut ? 0 : 1, "START right after a cutscene was skipped with A: not at once (%s)", szState);
		return 40;
	case 424:
		JoinTestResult(bUp ? 0 : 1, "a moment later: joins (%s)", szState);
		Leave(n);
		return 10;

	// two cutscenes with a short gap
	case 425:
		SceneTestCamera(true);
		return 5;
	case 426:
		START();
		return 8;
	case 427:
		SceneTestCamera(false);
		return 4;
	case 428:
		SceneTestCamera(true);
		return 12;
	case 429:
		JoinTestResult(bOut && bAsked ? 0 : 1, "two cutscenes 0.4 s apart: nobody comes in between (%s)", szState);
		SceneTestCamera(false);
		return 50;
	case 430:
		JoinTestResult(bUp ? 0 : 1, "after the second: joins (%s)", szState);
		Leave(n);
		return 10;

	// the co-op screen
	case 431:
		SceneTestCamera(true);
		return 8;
	case 432:
		OpenMenu();
		if (!m_bMenuOpen)
		{
			JoinTestResult(2, "the co-op screen could not be opened during a cutscene");
			START();
			return 8;
		}
		MenuAddPlayer(n);
		MenuPlacePad(nPad, n);
		CloseMenu(true);
		JoinTestResult(!p.bActive && p.bJoinWaits ? 0 : 1, "put in on the co-op screen during a cutscene: %s", p.bActive ? "IS IN at once" : (p.bJoinWaits ? "waits" : "FORGOTTEN"));
		return 10;
	case 433:
		JoinTestResult(bOut ? 0 : 1, "still during it (%s)", szState);
		SceneTestCamera(false);
		return 50;
	case 434:
		JoinTestResult(bUp ? 0 : 1, "after it: in the game (%s)", szState);
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			Leave(i);
		return 10;

	// everybody at once
	case 435:
		SceneTestCamera(true);
		return 8;
	case 436:
		s_jt.nB = 0;
		for (int k = 0; k < COOP_MAX_PADS; k++)
			if (k != s_jt.nP1Pad && m_input.GetPad(k).connected && s_jt.nB < COOP_MAX_PLAYERS - 1)
			{
				m_input.Simulate(k, COOP_PAD_START, 0.2f, 0);
				s_jt.nB++;
			}
		return 12;
	case 437:
	{
		int nAsked = 0;
		for (int k = 0; k < COOP_MAX_PADS; k++)
			nAsked += m_fJoinAsked[k] > 0 ? 1 : 0;
		JoinTestResult(GetPlayerCount() == 1 && nAsked == s_jt.nB ? 0 : 1, "START on %d controllers during a cutscene: %d player(s) in, %d wait", s_jt.nB, GetPlayerCount(), nAsked);
		SceneTestCamera(false);
		return 60;
	}
	case 438:
	case 439:
	{
		int nBodies = 0;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
			if (pi && pi->IsAlive() && !pi->GetEntity()->IsHidden())
				nBodies++;
		}
		if (s_jt.nStep == 439)
		{
			JoinTestResult(nBodies == s_jt.nCount && GetPlayerCount() == s_jt.nCount ? 0 : 1, "as at the start: %d player(s), %d standing there", GetPlayerCount(), nBodies);
			Leave(n);
			return 10;
		}
		JoinTestResult(nBodies == s_jt.nB + 1 && GetPlayerCount() == nBodies ? 0 : 1, "after it all come in, each once: %d player(s), %d standing there", GetPlayerCount(), nBodies);
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (!(s_jt.nMask & (1 << i)))
				Leave(i);
		m_players[n].nPad = nPad;
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if ((s_jt.nMask & (1 << i)) && !m_players[i].bActive)
				Join(i);
		return 45;
	}
	case 440:
		START();
		return 45;
	case 441:
		JoinTestResult(bUp ? 0 : 1, "no cutscene, START again at the end: joins (%s)", szState);
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			m_players[i].nPad = s_jt.pads[i];
		SavePadAssignment();
		return -1;
	}
	#undef START
	SceneTestCamera(false);
	return -1;
}

int CCoopManager::JoinTestStep()
{
	const int n = s_jt.nSlot, nPad = s_jt.nPad;
	SCoopPlayer &p = m_players[n];
	CPlayer *pMe = p.bActive ? GetPlayer(p.id) : 0;
	CPlayer *pP1 = GetPlayer(GetP1Id());
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	float fReal = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
	const int nPlayersIn = GetPlayerCount();
	char szCode[256];

	// How the tested player is doing.
	float fNear = 1e6f;
	for (int j = 0; j < COOP_MAX_PLAYERS && pMe; j++)
	{
		IEntity *pj = (j != n && m_players[j].bActive) ? GetEntity(j == 0 ? GetP1Id() : m_players[j].id) : 0;
		if (pj)
			fNear = min(fNear, (pj->GetPos() - pMe->GetEntity()->GetPos()).Length());
	}
	bool bUp = pMe && pMe->IsAlive() && !p.bDowned && p.nPad == nPad && GetPlayerCount() == s_jt.nCount && fNear < 12.0f &&
		(CountHandWeapons(pMe) > 0 || CountHandWeapons(pP1) == 0);
	bool bOut = !p.bActive && !pMe && GetPlayerCount() == s_jt.nCount - 1 && pP1 && pP1->IsAlive();
	char szState[160];
	_snprintf(szState, sizeof(szState), "player %d %s, %.1f m from a teammate, %d weapon(s), controller %d, %d player(s) in the game", n + 1,
		!p.bActive ? "is out" : (!pMe ? "has NO body" : (p.bDowned ? "is down" : "is up")), pMe ? fNear : 0.0f, pMe ? CountHandWeapons(pMe) : 0, p.nPad + 1, GetPlayerCount());
	szState[sizeof(szState) - 1] = 0;
	#define HOLD(pad, buttons, sec) m_input.Simulate(pad, buttons, sec, 0)

	switch (s_jt.nStep)
	{
	case 0:
	{
		int nLast = 0;
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive && GetPlayer(m_players[i].id))
				nLast = i;
		if (!IsCoopOn() || !InGameNow() || m_bMenuOpen || !nLast)
		{
			JoinTestResult(2, "needs a loaded level and two players or more");
			return -1;
		}
		s_jt.nSlot = nLast;
		s_jt.nCount = GetPlayerCount();
		// (every player their own controller for the test)
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive && m_players[i].nPad < 0)
				for (int k = 0; k < COOP_MAX_PADS && m_players[i].nPad < 0; k++)
					if (GetSlotOfPad(k, false) < 0)
						m_players[i].nPad = k;
		s_jt.nPad = m_players[nLast].nPad;
		s_jt.nP1Pad = m_players[0].nPad;
		if (s_jt.nPad < 0)
		{
			JoinTestResult(2, "player %d has no controller", nLast + 1);
			return -1;
		}
		// (some levels start in a boat)
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 3.0f;
		SeatsEverybodyOut();
		return 25;
	}
	case 1:
		HOLD(nPad, COOP_PAD_BACK | COOP_PAD_LB, 3.8f);
		return 43;
	case 2:
		JoinTestResult(bUp ? 0 : 1, "BACK held with another button does not leave: %s", szState);
		HOLD(nPad, COOP_PAD_BACK, 1.8f);
		return 25;
	case 3:
		JoinTestResult(bUp ? 0 : 1, "BACK let go after 1.8 s does not leave: %s", szState);
		HOLD(nPad, COOP_PAD_BACK, 3.6f);
		return 42;
	case 4:
		JoinTestResult(bOut ? 0 : 1, "BACK held for 3 s leaves: %s", szState);
		HOLD(nPad, COOP_PAD_START, 0.2f);
		return 40;
	case 5:
		JoinTestResult(bUp ? 0 : 1, "START joins again: %s", szState);
		HOLD(nPad, COOP_PAD_START, 0.2f);
		return 12;
	case 6:
		JoinTestResult(bUp ? 0 : 1, "START once more adds nobody: %s", szState);
		s_jt.bBlock = true;
		Leave(n);
		return 10;
	case 7:
		HOLD(nPad, COOP_PAD_START, 0.2f);
		return 20;
	case 8:
		JoinTestResult(bOut && m_fJoinAsked[nPad] > 0 ? 0 : 1, "START in a cutscene waits (asked %d): %s", m_fJoinAsked[nPad] > 0 ? 1 : 0, szState);
		s_jt.bBlock = false;
		return 40;
	case 9:
		JoinTestResult(bUp ? 0 : 1, "and joins after it: %s", szState);
		Leave(n);
		m_pGame->SendMessage("Switch");
		return 15;
	case 10:
		if (!m_pGame->m_bMenuOverlay)
		{
			JoinTestResult(2, "the pause menu did not open");
			Join(n, nPad);
			s_jt.nStep = 12;
			return 40;
		}
		HOLD(nPad, COOP_PAD_START, 0.2f);
		return 15;
	case 11:
		JoinTestResult(m_pGame->m_bMenuOverlay && !p.bActive && m_fJoinAsked[nPad] > 0 ? 0 : 1, "START in the pause menu waits (menu up %d, asked %d)", m_pGame->m_bMenuOverlay ? 1 : 0, m_fJoinAsked[nPad] > 0 ? 1 : 0);
		if (m_pGame->m_bMenuOverlay)
			m_pGame->SendMessage("Switch");
		return 45;
	case 12:
		JoinTestResult(bUp ? 0 : 1, "and joins when the game goes on: %s", szState);
		BodyTestDown(n);
		return 15;
	case 13:
		if (!p.bDowned)
		{
			JoinTestResult(2, "player %d did not go down", n + 1);
			s_jt.nStep = 16;
			return 5;
		}
		HOLD(nPad, COOP_PAD_BACK, 3.6f);
		return 42;
	case 14:
		JoinTestResult(bOut && m_fJoinFrom[nPad] > fReal + 5.0f ? 0 : 1, "leaves while down, may come back in %.0f s: %s", m_fJoinFrom[nPad] - fReal, szState);
		HOLD(nPad, COOP_PAD_START, 0.2f);
		return 25;
	case 15:
		JoinTestResult(bOut && m_fJoinAsked[nPad] > 0 ? 0 : 1, "START after leaving while down waits: %s", szState);
		m_fJoinFrom[nPad] = fReal + 1.0f;
		return 50;
	case 16:
	{
		JoinTestResult(bUp ? 0 : 1, "and joins after the wait: %s", szState);
		// a vehicle, everybody beside it
		int nId = 0;
		for (int nBoat = 0; nBoat < 2 && nId <= 0; nBoat++)
		{
			pSS->SetGlobalValue("g_CoopTestVeh", 0);
			_snprintf(szCode, sizeof(szCode), "Coop_TestVehicle(%d, %d);", (int)GetP1Id(), nBoat);
			RunScript(szCode);
			CoopGetNumber(pSS, "g_CoopTestVeh", nId);
		}
		IEntity *pV = nId > 0 ? GetEntity((EntityId)nId) : 0;
		if (!pV || !pMe)
		{
			JoinTestResult(2, "no free vehicle in this level now");
			s_jt.nStep = 22;
			return 5;
		}
		s_jt.idVeh = (EntityId)nId;
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 5.0f;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			IEntity *pi = m_players[i].bActive ? GetEntity(i == 0 ? GetP1Id() : m_players[i].id) : 0;
			if (!pi)
				continue;
			s_jt.vHome[i] = pi->GetPos();
			Vec3 vTo;
			if (FindFreeSpot(pV, pi, i & 1 ? 90.0f : -90.0f, i < 2 ? 2.6f : 4.0f, vTo) < 0)
				vTo = pV->GetPos() + Vec3(3.5f * cry_cosf(i * 1.57f), 3.5f * cry_sinf(i * 1.57f), 1.0f);
			pi->SetPos(vTo);
		}
		return 15;
	}
	case 17:
		_snprintf(szCode, sizeof(szCode), "Coop_TestDrive(%d, %d);", (int)s_jt.idVeh, (int)p.id);
		RunScript(szCode);
		return 20;
	case 18:
		if (!pMe || !pMe->m_pVehicle)
		{
			JoinTestResult(2, "player %d did not get into the driver's seat", n + 1);
			s_jt.nStep = 21;
			return 5;
		}
		HOLD(nPad, COOP_PAD_BACK, 3.6f);
		return 42;
	case 19:
		JoinTestResult(bOut ? 0 : 1, "the driver leaves the game: %s", szState);
		_snprintf(szCode, sizeof(szCode), "Coop_TestDrive(%d, %d);", (int)s_jt.idVeh, (int)GetP1Id());
		RunScript(szCode);
		return 20;
	case 20:
	{
		bool bIn = pP1 && pP1->m_pVehicle && pP1->m_pVehicle->GetEntity() == GetEntity(s_jt.idVeh);
		JoinTestResult(bIn ? 0 : 1, "their seat is %s for player 1", bIn ? "free" : "NOT free");
		HOLD(nPad, COOP_PAD_START, 0.2f);
		return 70;
	}
	case 21:
	{
		bool bIn = p.idRide || (pMe && pMe->m_pVehicle);
		if (pP1 && pP1->m_pVehicle)
			JoinTestResult(bUp && bIn ? 0 : 1, "joining while player 1 drives: %s the vehicle, %s", bIn ? "in" : "NOT in", szState);
		else if (!p.bActive)
			Join(n, nPad);
		SeatsEverybodyOut();
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 3.0f;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (IEntity *pi = m_players[i].bActive ? GetEntity(i == 0 ? GetP1Id() : m_players[i].id) : 0)
				pi->SetPos(s_jt.vHome[i]);
		return 25;
	}
	case 22:
		// everybody but player 1 leaves
		s_jt.nMask = 0;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			s_jt.pads[i] = m_players[i].nPad;
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive)
			{
				s_jt.nMask |= 1 << i;
				Leave(i);
			}
		return 12;
	case 23:
		JoinTestResult(GetPlayerCount() == 1 && !IsSplitActive() && pP1 && pP1->IsAlive() ? 0 : 1, "all partners leave: %d player(s), %s", GetPlayerCount(), IsSplitActive() ? "STILL SPLIT" : "one full view");
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (s_jt.nMask & (1 << i))
				HOLD(s_jt.pads[i], COOP_PAD_START, 0.2f);
		return 50;
	case 24:
	{
		int nIn = 0, nMask = 0;
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		{
			CPlayer *pi = m_players[i].bActive ? GetPlayer(m_players[i].id) : 0;
			if (pi && pi->IsAlive())
				nIn++;
			if (m_players[i].bActive && m_players[i].nPad == s_jt.pads[i])
				nMask |= 1 << i;
		}
		JoinTestResult(nIn == s_jt.nCount - 1 && nMask == s_jt.nMask && IsSplitActive() ? 0 : 1, "all press START at once: %d of %d back, %s", nIn, s_jt.nCount - 1, nMask == s_jt.nMask ? "each with their own controller and number" : "NOT with their old numbers");
		if (s_jt.nCount < 3 || !m_players[1].bActive)
		{
			JoinTestResult(2, "a player in the middle leaves: needs three players");
			s_jt.nStep = 27;
			return 5;
		}
		Leave(1);
		return 8;
	}
	case 25:
	{
		OpenMenu();
		bool bOk = m_bMenuOpen && !m_menuIn[1] && m_nMenuCount == s_jt.nCount - 1;
		JoinTestResult(bOk ? 0 : 1, "player 2 left, the co-op screen shows %d player(s), player 2 %s", m_nMenuCount, m_menuIn[1] ? "IS among them" : "is not among them");
		if (m_bMenuOpen)
			CloseMenu(true);
		return 20;
	}
	case 26:
		JoinTestResult(!m_players[1].bActive && GetPlayerCount() == s_jt.nCount - 1 ? 0 : 1, "APPLY & CLOSE brings nobody back: %d player(s)", GetPlayerCount());
		HOLD(s_jt.pads[1], COOP_PAD_START, 0.2f);
		return 45;
	case 27:
		if (s_jt.nCount >= 3)
			JoinTestResult(m_players[1].bActive && GetPlayer(m_players[1].id) && m_players[1].nPad == s_jt.pads[1] ? 0 : 1, "START: player 2 is back, controller %d", m_players[1].nPad + 1);
		// player 1 with the keyboard, somebody else takes "their" controller
		Leave(n);
		if (s_jt.nP1Pad < 0)
		{
			JoinTestResult(2, "player 1 has no controller to take");
			s_jt.nStep = 29;
			HOLD(nPad, COOP_PAD_START, 0.2f);
			return 45;
		}
		m_fKbUse = 0;
		m_fP1PadUse = 10.0f;
		HOLD(s_jt.nP1Pad, COOP_PAD_START, 0.2f);
		return 15;
	case 28:
		JoinTestResult(GetPlayerCount() == s_jt.nCount - 1 && m_players[0].nPad == s_jt.nP1Pad ? 0 : 1, "player 1 plays with the controller, START adds nobody: %d player(s)", GetPlayerCount());
		m_fKbUse = 40.0f;
		m_fP1PadUse = 0;
		for (s_jt.nLow = 1; s_jt.nLow < COOP_MAX_PLAYERS && m_players[s_jt.nLow].bActive; )
			s_jt.nLow++;
		s_jt.nA = -1;
		HOLD(s_jt.nP1Pad, COOP_PAD_START, 0.2f);
		return 45;
	case 29:
	{
		int nNew = GetSlotOfPad(s_jt.nP1Pad, true);
		if (s_jt.nP1Pad < 0)
			return 40;
		CPlayer *pNew = nNew > 0 ? GetPlayer(m_players[nNew].id) : 0;
		JoinTestResult(nNew == s_jt.nLow && pNew && pNew->IsAlive() && m_players[0].nPad == -1 && GetPlayerCount() == s_jt.nCount ? 0 : 1,
			"player 1 plays with keyboard and mouse, START on controller %d: %s player %d (lowest free place %d), player 1's controller %d", s_jt.nP1Pad + 1, nNew > 0 ? "joins as" : "did NOT join,", nNew + 1, s_jt.nLow + 1, m_players[0].nPad + 1);
		s_jt.nStep = 140;
		return 5;
	}
	// More controllers than places: all press START in a scene. One is too late, must be
	// told so and forgotten: it may not come in by itself when somebody leaves.
	case 140:
	{
		if (nPlayersIn == COOP_MAX_PLAYERS)
			Leave(GetSlotOfPad(s_jt.nP1Pad, true));
		s_jt.bBlock = true;
		m_fKbUse = 40.0f;   // (player 1 stays with the keyboard: "their" controller is a free one)
		m_fP1PadUse = 0;
		return 10;
	}
	case 141:
	{
		int nFree = 0;
		for (int k = 0; k < COOP_MAX_PADS; k++)
			if (GetSlotOfPad(k, true) <= 0 && m_input.GetPad(k).connected)
			{
				HOLD(k, COOP_PAD_START, 0.2f);
				nFree++;
			}
		if (nFree != COOP_MAX_PLAYERS - nPlayersIn + 1)
		{
			JoinTestResult(2, "START on one controller too many: %d free controller(s) for %d free place(s)", nFree, COOP_MAX_PLAYERS - nPlayersIn);
			s_jt.bBlock = false;
			s_jt.nStep = 145;
		}
		return 10;
	}
	case 142:
	{
		int nAsked = 0;
		for (int k = 0; k < COOP_MAX_PADS; k++)
			nAsked += m_fJoinAsked[k] > 0 ? 1 : 0;
		JoinTestResult(nAsked == COOP_MAX_PLAYERS - nPlayersIn + 1 ? 0 : 1, "more controllers than places press START in a scene: %d wait for %d place(s)", nAsked, COOP_MAX_PLAYERS - nPlayersIn);
		m_fKbUse = 40.0f;
		s_jt.bBlock = false;
		return 45;
	}
	case 143:
	{
		s_jt.nA = -1;
		for (int k = 0; k < COOP_MAX_PADS; k++)
			if (GetSlotOfPad(k, true) <= 0)
				s_jt.nA = k;
		bool bAsked = s_jt.nA >= 0 && m_fJoinAsked[s_jt.nA] > 0;
		JoinTestResult(nPlayersIn == COOP_MAX_PLAYERS && s_jt.nA >= 0 && !bAsked ? 0 : 1, "the game is full, controller %d was too late: %d players, its START is %s", s_jt.nA + 1, nPlayersIn, bAsked ? "STILL REMEMBERED" : "forgotten");
		m_fKbUse = 40.0f;
		m_fP1PadUse = 0;
		// (a player in the middle: their place is the only free one)
		s_jt.nB = 2;
		Leave(s_jt.nB);
		return 40;
	}
	case 144:
		JoinTestResult(nPlayersIn == COOP_MAX_PLAYERS - 1 && !m_players[s_jt.nB].bActive ? 0 : 1, "player %d leaves, nobody comes in by themselves: %d players", s_jt.nB + 1, nPlayersIn);
		m_fKbUse = 40.0f;
		m_fP1PadUse = 0;
		if (s_jt.nA >= 0)
			HOLD(s_jt.nA, COOP_PAD_START, 0.2f);
		return 45;
	case 145:
		if (s_jt.nA >= 0)
			JoinTestResult(nPlayersIn == COOP_MAX_PLAYERS && m_players[s_jt.nB].bActive && m_players[s_jt.nB].nPad == s_jt.nA ? 0 : 1, "START on controller %d again: %s, controller %d, %d players", s_jt.nA + 1,
				m_players[s_jt.nB].bActive ? "in the free place" : "did NOT join", m_players[s_jt.nB].nPad + 1, nPlayersIn);
		// Everybody as they were at the start.
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive && !(s_jt.nMask & (1 << i)))
				Leave(i);
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			m_players[i].nPad = s_jt.pads[i];
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (!m_players[i].bActive && (s_jt.nMask & (1 << i)))
				Join(i, s_jt.pads[i]);
		m_fKbUse = m_fP1PadUse = 0;
		SavePadAssignment();
		s_jt.nStep = 30;
		return 40;
	case 30:
		JoinTestResult(bUp ? 0 : 1, "everybody has their controller again: %s", szState);
		Leave(n);
		ScanCoopSaves();
		if (m_saves.empty())
		{
			JoinTestResult(2, "no co-op checkpoint to load");
			s_jt.nStep = 32;
			HOLD(nPad, COOP_PAD_START, 0.2f);
			return 45;
		}
		s_jt.nLevel = m_nLevelCounter;
		s_jt.fWaitEnd = CoopSeconds() + 120.0f;
		TestLoadSave("");
		return 20;
	case 31:
	{
		if ((s_jt.nLevel == m_nLevelCounter || !InGameNow() || JoinBlocked()) && CoopSeconds() < s_jt.fWaitEnd)
		{
			s_jt.nStep = 131;   // (again in a moment)
			return 10;
		}
		char szName[32];
		_snprintf(szName, sizeof(szName), "CoopPlayer%d", n + 1);
		IEntity *pBody = m_pGame->m_pServer ? m_pGame->m_pServer->m_pISystem->GetEntity(szName) : 0;
		JoinTestResult(bOut && (!pBody || pBody->IsGarbage()) ? 0 : 1, "a checkpoint loaded without player %d: %s, %d player(s)", n + 1, pBody && !pBody->IsGarbage() ? "their old body STANDS THERE" : "no body of theirs", GetPlayerCount());
		HOLD(nPad, COOP_PAD_START, 0.2f);
		return 50;
	}
	case 131:
		s_jt.nStep = 31;
		return 10;
	case 32:
		JoinTestResult(bUp ? 0 : 1, "START after it joins: %s", szState);
		return -1;

	//////////////////////////////////////////////////////////////////
	// coop_selftest=slots
	//////////////////////////////////////////////////////////////////
	case 100:
	{
		if (!m_bMenuOpen)
			OpenMenu();
		if (!m_bMenuOpen)
		{
			JoinTestResult(2, "the co-op screen could not be opened now");
			return -1;
		}
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			s_jt.in[i] = m_menuIn[i];
			s_jt.pads[i] = m_menuPads[i];
		}
		s_jt.nMask = m_nMenuLayout;
		// The mouse: every controller to every other part of the screen, for each split.
		for (int nCase = 0; nCase < 4; nCase++)
		{
			int nPl = nCase == 0 ? 4 : (nCase == 1 ? 3 : 2), nOk = 0, nAll = 0;
			m_nMenuLayout = nCase == 3 ? 1 : 0;
			MenuSetCount(1);
			MenuSetCount(nPl);
			for (int a = 0; a < nPl; a++)
				for (int b = -2; b < nPl; b++)
				{
					if (a == b)
						continue;
					for (int i = 0; i < COOP_MAX_PLAYERS; i++)
						m_menuPads[i] = i < nPl ? i : -1;
					float x, y, w, h;
					MenuChipRect(a, x, y, w, h);
					m_fCursorX = x + w * 0.5f; m_fCursorY = y + h * 0.5f;
					nAll++;
					if (!MenuGrab() || m_nDragPad != a)
					{
						m_nDragPad = -1;
						continue;
					}
					if (b >= 0)
					{
						MenuRegionRect(b, x, y, w, h);
						m_fCursorX = x + w * 0.5f; m_fCursorY = y + h * 0.7f;
					}
					else
					{
						m_fCursorX = b == -1 ? 400.0f : 5.0f;    // the tray / beside the monitor
						m_fCursorY = b == -1 ? 76.0f : 300.0f;
					}
					MenuDrop();
					if (b >= 0 ? (m_menuPads[b] == a && m_menuPads[a] == b) : (b == -1 ? m_menuPads[a] == -1 : m_menuPads[a] == a))
						nOk++;
				}
			JoinTestResult(nOk == nAll ? 0 : 1, "mouse, %d players%s: %d of %d drags right (each controller to each part, the tray and beside the screen)", nPl, nCase == 3 ? " side by side" : "", nOk, nAll);
		}
		// Now a controller moves its own: 4 players, PAD 2 to the bottom right.
		m_nMenuPage = 0;
		m_bClaimPads = false;
		m_nMenuLayout = 0;
		MenuSetCount(4);
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			m_menuPads[i] = i;
		HOLD(1, COOP_PAD_A, 0.1f);
		return 5;
	}
	case 101:
		JoinTestResult(m_carryAt[1] == 1 ? 0 : 1, "PAD 2, A: picks its icon up (over %d)", m_carryAt[1] + 1);
		HOLD(1, COOP_PAD_DOWN, 0.1f);
		return 5;
	case 102:
		JoinTestResult(m_carryAt[1] == 3 ? 0 : 1, "D-pad down: over player %d, the bottom right", m_carryAt[1] + 1);
		HOLD(1, COOP_PAD_A, 0.1f);
		return 5;
	case 103:
		JoinTestResult(m_menuPads[3] == 1 && m_menuPads[1] == 3 && m_carryAt[1] == -2 ? 0 : 1, "A: PAD 2 plays the bottom right (controllers %d %d %d %d)", m_menuPads[0] + 1, m_menuPads[1] + 1, m_menuPads[2] + 1, m_menuPads[3] + 1);
		HOLD(1, COOP_PAD_A, 0.1f);
		return 5;
	case 104:
	{
		float st[4] = { -1.0f, 0, 0, 0 };
		m_input.Simulate(1, 0, 0.2f, st);
		return 6;
	}
	case 105:
		JoinTestResult(m_carryAt[1] == 2 ? 0 : 1, "stick left: over player %d, the bottom left", m_carryAt[1] + 1);
		HOLD(1, COOP_PAD_B, 0.1f);
		return 5;
	case 106:
		JoinTestResult(m_bMenuOpen && m_menuPads[3] == 1 && m_menuPads[2] == 2 && m_carryAt[1] == -2 ? 0 : 1, "B: put back, the screen stays open (%d)", m_bMenuOpen ? 1 : 0);
		if (!m_bMenuOpen)
			return -1;
		HOLD(1, COOP_PAD_A, 0.1f);
		return 5;
	case 107:
	case 108:
		HOLD(1, COOP_PAD_UP, 0.1f);
		return 5;
	case 109:
		JoinTestResult(m_carryAt[1] == -1 ? 0 : 1, "D-pad up twice: over the tray (%d)", m_carryAt[1] + 1);
		HOLD(1, COOP_PAD_A, 0.1f);
		return 5;
	case 110:
		JoinTestResult(MenuSlotOfPad(1) == -1 && m_menuPads[3] == -1 ? 0 : 1, "A: PAD 2 lies in the tray, player 4 has controller %d", m_menuPads[3] + 1);
		HOLD(1, COOP_PAD_A, 0.1f);
		return 5;
	case 111:
		JoinTestResult(m_menuPads[3] == 1 ? 0 : 1, "A: joins the player without a controller (player %d)", MenuSlotOfPad(1) + 1);
		HOLD(1, COOP_PAD_X, 0.1f);
		return 5;
	case 112:
	{
		JoinTestResult(!m_menuIn[3] && m_nMenuCount == 3 ? 0 : 1, "X: player 4 leaves, %d players", m_nMenuCount);
		// Player 2 has PAD 4: with it off, A on a free one takes player 2's place, else it adds player 4.
		int nOff = m_menuPads[1] == 3 ? MenuJoinSlot(0x7) : -2, nOn = MenuJoinSlot(0xF);
		JoinTestResult(nOff == 1 && nOn == 3 ? 0 : 1, "A on a free controller: player %d while PAD 4 is off, player %d while it is on", nOff + 1, nOn + 1);
		float x = 0, y = 0, w = 0, h = 0;
		MenuLeaveRect(1, x, y, w, h);
		int nHit = MenuLeaveAt(x + w * 0.5f, y + h * 0.5f);
		if (nHit > 0)
			MenuRemovePlayer(nHit);
		JoinTestResult(nHit == 1 && !m_menuIn[1] && m_menuIn[2] && m_nMenuCount == 2 ? 0 : 1, "LEAVE X of player 2 (hit %d): %d players, player 3 stays", nHit + 1, m_nMenuCount);

		// As it was; in a game two players change controllers and play with them.
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			m_menuIn[i] = s_jt.in[i];
			m_menuPads[i] = s_jt.pads[i];
			m_carryAt[i] = -2;
		}
		m_nMenuCount = 0;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			m_nMenuCount += m_menuIn[i] ? 1 : 0;
		m_nMenuLayout = s_jt.nMask;
		s_jt.nA = -1; s_jt.nB = -1;
		for (int i = COOP_MAX_PLAYERS - 1; i >= 0; i--)
			if (m_players[i].bActive && m_menuIn[i] && m_menuPads[i] >= 0)
			{
				if (s_jt.nA < 0) s_jt.nA = i;
				else if (s_jt.nB < 0) s_jt.nB = i;
			}
		if (!CoopGameRunning() || s_jt.nB < 0)
		{
			JoinTestResult(2, "changing controllers in the game: needs a running game with two players and controllers");
			CloseMenu(false);
			return -1;
		}
		MenuPlacePad(m_menuPads[s_jt.nA], s_jt.nB);
		CloseMenu(true);   // (what APPLY & CLOSE does)
		return 15;
	}
	case 113:
	{
		int a = s_jt.nA, b = s_jt.nB;
		bool bOk = !m_bMenuOpen && m_players[a].nPad == s_jt.pads[b] && m_players[b].nPad == s_jt.pads[a];
		JoinTestResult(bOk ? 0 : 1, "APPLY & CLOSE: player %d has controller %d, player %d controller %d", a + 1, m_players[a].nPad + 1, b + 1, m_players[b].nPad + 1);
		IEntity *pA = GetEntity(a == 0 ? GetP1Id() : m_players[a].id), *pB = GetEntity(b == 0 ? GetP1Id() : m_players[b].id);
		if (!pA || !pB || !bOk)
			return -1;
		s_jt.vA = pA->GetPos();
		s_jt.vB = pB->GetPos();
		float st[4] = { 0, 1.0f, 0, 0 };
		m_input.Simulate(s_jt.pads[b], 0, 1.0f, st);
		return 13;
	}
	case 114:
	{
		int a = s_jt.nA, b = s_jt.nB;
		IEntity *pA = GetEntity(a == 0 ? GetP1Id() : m_players[a].id), *pB = GetEntity(b == 0 ? GetP1Id() : m_players[b].id);
		float fA = pA ? (pA->GetPos() - s_jt.vA).Length() : -1.0f, fB = pB ? (pB->GetPos() - s_jt.vB).Length() : -1.0f;
		JoinTestResult(fA > 0.5f && fB >= 0 && fB < 0.5f ? 0 : 1, "the stick of controller %d moves player %d by %.1f m and player %d by %.1f m", s_jt.pads[b] + 1, a + 1, fA, b + 1, fB);
		OpenMenu();
		if (m_bMenuOpen)
		{
			for (int i = 0; i < COOP_MAX_PLAYERS; i++)
				m_menuPads[i] = m_menuIn[i] ? s_jt.pads[i] : -1;
			CloseMenu(true);
		}
		return 10;
	}
	case 115:
		JoinTestResult(m_players[s_jt.nA].nPad == s_jt.pads[s_jt.nA] && m_players[s_jt.nB].nPad == s_jt.pads[s_jt.nB] ? 0 : 1, "everybody has their own controller again");
		return -1;

	//////////////////////////////////////////////////////////////////
	// coop_selftest=pictures: shows what cannot be judged by numbers, 4 s each, and
	// saves a screenshot of it. In a game with two players or more it goes on there.
	//////////////////////////////////////////////////////////////////
	case 200:
		if (!m_bMenuOpen)
			OpenMenu();
		if (!m_bMenuOpen)
		{
			JoinTestResult(2, "the co-op screen could not be opened now");
			return -1;
		}
		m_nMenuPage = 0;
		m_bClaimPads = false;
		m_nMenuLayout = 0;
		MenuSetCount(1);
		MenuSetCount(4);
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			m_menuPads[i] = i;
		return 40;
	case 201:
		JoinTestPicture("screen-4-players");
		HOLD(1, COOP_PAD_A, 0.2f);
		return 6;
	case 202:
		HOLD(1, COOP_PAD_DOWN, 0.2f);
		return 40;
	case 203:
		JoinTestPicture("pad-2-carried-to-bottom-right");
		HOLD(1, COOP_PAD_A, 0.2f);
		return 40;
	case 204:
		JoinTestPicture("pad-2-plays-bottom-right");
		MenuSetCount(3);
		return 40;
	case 205:
		JoinTestPicture("screen-3-players");
		MenuSetCount(2);
		return 40;
	case 206:
		JoinTestPicture("screen-2-players");
		m_nMenuLayout = 1;
		return 40;
	case 207:
	{
		JoinTestPicture("screen-2-players-side-by-side");
		CloseMenu(false);
		int nLast = 0;
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive && GetPlayer(m_players[i].id) && m_players[i].nPad >= 0)
				nLast = i;
		if (!CoopGameRunning() || !nLast)
			return -1;
		s_jt.nSlot = nLast;
		s_jt.nPad = m_players[nLast].nPad;
		return 15;
	}
	case 208:
		HOLD(nPad, COOP_PAD_BACK, 2.4f);
		return 18;
	case 209:
		JoinTestPicture("back-held-bar");
		return 20;
	case 210:
		Leave(n);
		m_fJoinHint[nPad] = fReal + 12.0f;
		return 15;
	case 211:
		JoinTestPicture("press-start-to-join");
		s_jt.bBlock = true;
		HOLD(nPad, COOP_PAD_START, 0.2f);
		return 20;
	case 212:
		JoinTestPicture("joins-after-this-scene");
		s_jt.bBlock = false;
		return 40;
	case 213:
		JoinTestPicture("joined-again");
		return -1;
	}
	if (s_jt.nStep >= 600)
		return PlaceTestStep();
	if (s_jt.nStep >= 500)
		return VoteTestStep();
	if (s_jt.nStep >= 400)
		return SceneTestStep();
	if (s_jt.nStep >= 300)
		return SharedTestStep();
	#undef HOLD
	return -1;
}

#endif // FC_LOCAL_COOP
