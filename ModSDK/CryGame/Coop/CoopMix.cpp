//////////////////////////////////////////////////////////////////////
//
//	Self-test "mix" (coop_selftest=mix): features that can get into each
//	other's way, each case with the state that has to come out of it.
//	The order of the steps is in CCoopManager::AddMixTest (CoopManager.cpp).
//
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopOnline.h"
#include "Game.h"
#include "GameShared.h"
#include "XServer.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include <IEntitySystem.h>
#include <IScriptSystem.h>
#include <I3DEngine.h>
#include <IPhysics.h>

bool CoopBodyBox(IEntity *pEnt, Vec3 &vMin, Vec3 &vMax);   // CoopStory.cpp: the space a limp body takes

static bool s_bMixOn = false;
static bool s_bMixOk = false;          // the case can go on (its first step worked)
static int s_nMixLevel = -1;
static float s_fMixBleed = 25.0f;
static int s_nMixRestart = 1;
static Vec3 s_vMixHome[COOP_MAX_PLAYERS];
static Vec3 s_vMixTo, s_vMixBoat;
static EntityId s_idMixVehicle = 0;
static float s_fMixStart = 0, s_fMixLeft = 0;

// Level ground next to a downed player, not on a cliff's edge (Pier b277: put 0.9 m to one
// side of the body, player 1 slid down the rock in the middle of the revive).
Vec3 CCoopManager::TestSpotBeside(int nSlot, IEntity *pEnt)
{
	// (beside the body, else beside the place where they went down: a revive works from both)
	for (int n = 0; n < 8; n++)
	{
		Vec3 vAt = n < 4 ? DownedPlace(nSlot, pEnt) : m_players[nSlot].vDownPos;
		int r = n & 3;
		for (int a = 0; a < 12; a++)
		{
			float fA = DEG2RAD(30.0f * a), fR = 0.9f + 0.25f * r, fZ = 0, fZ2 = 0;
			Vec3 v = vAt + Vec3(fR * cry_cosf(fA), fR * cry_sinf(fA), 0);
			bool bOk = FloorUnder(v + Vec3(0, 0, 1.0f), 2.0f, pEnt, fZ) && fabsf(fZ - vAt.z) < 0.7f;
			for (int k = 0; k < 8 && bOk; k++)
			{
				float fK = DEG2RAD(45.0f * k);
				bOk = FloorUnder(Vec3(v.x + 0.5f * cry_cosf(fK), v.y + 0.5f * cry_sinf(fK), fZ + 0.8f), 1.6f, pEnt, fZ2) && fabsf(fZ2 - fZ) < 0.35f;
			}
			if (bOk)
				return Vec3(v.x, v.y, fZ + 0.1f);
		}
	}
	// A narrow ledge (Pier's start): where a player stood when the test began.
	for (int i = 0; i < COOP_MAX_PLAYERS && s_bMixOn && s_nMixLevel == m_nLevelCounter; i++)
	{
		Vec3 vD = s_vMixHome[i] - m_players[nSlot].vDownPos;
		if (i != nSlot && m_players[i].bActive && vD.x * vD.x + vD.y * vD.y < 2.5f * 2.5f && fabsf(vD.z) < 1.2f)
			return s_vMixHome[i] + Vec3(0, 0, 0.1f);
	}
	CoopTrack("test: no level ground next to P%d's body", nSlot + 1);
	return DownedPlace(nSlot, pEnt) + Vec3(0.9f, 0, 0.3f);
}

// Returns as BodyTestStep: -2 again in half a second, -1 nothing to say, 0 PASS, 1 FAIL, 2 SKIPPED.
int CCoopManager::MixTestStep(int nStep, int nSlot, char *szText, int nText)
{
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	SCoopPlayer &p = m_players[nSlot];
	CPlayer *pMe = p.bActive ? GetPlayer(nSlot == 0 ? GetP1Id() : p.id) : 0;
	IEntity *pEnt = pMe ? pMe->GetEntity() : 0;
	CPlayer *pP1 = GetPlayer(GetP1Id());
	char szCode[256];
	int nR = -1;
	const char *sz = 0;
	// one line of Lua that answers with Coop_TR
	#define MIX_LUA(fmt, a, b) { nR = -1; sz = 0; _snprintf(szCode, sizeof(szCode), fmt, a, b); RunScript(szCode); CoopGetNumber(pSS, "g_CoopTR", nR); pSS->GetGlobalValue("g_CoopTRText", sz); }

	if (nStep == 0)
	{
		s_bMixOn = true;
		s_nMixLevel = m_nLevelCounter;
		s_fMixBleed = coop_bleedout_time->GetFVal();
		s_nMixRestart = coop_death_restart->GetIVal();
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (IEntity *pi = m_players[i].bActive ? GetEntity(i == 0 ? GetP1Id() : m_players[i].id) : 0)
				s_vMixHome[i] = pi->GetPos();
		return -1;
	}
	if (!s_bMixOn || s_nMixLevel != m_nLevelCounter)
	{
		if (nStep == 99 && s_bMixOn)
		{
			s_bMixOn = false;
			_snprintf(szText, nText, "the level was loaded again during the test, the cases after that did not run");
			return 1;
		}
		return -1;
	}
	if (nStep == 99 || nStep == 1)
	{
		// everybody up, out, off and back to the start
		if (m_bMenuOpen)
			CloseMenu(false);
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
			if (pi && pi->GetEntity() && pi->IsAlive() && m_players[i].bDowned)
				ReviveSlot(i, pi, "self-test");
		}
		SeatsEverybodyOut();
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 1.0f;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
			if (!pi || !pi->GetEntity() || pi->m_pVehicle)
				continue;
			LeaveMountedGun(i, pi, "self-test");
			pi->GetEntity()->SetPos(s_vMixHome[i] + Vec3(0, 0, 0.1f));
			CoopNetTellPlace(i);
		}
		coop_death_restart->Set(s_nMixRestart);
		coop_bleedout_time->Set(s_fMixBleed);
		if (nStep == 99)
			s_bMixOn = false;
		else
			s_bMixOk = true;
		return -1;
	}
	if (nStep == 23 && !p.bActive)
	{
		Join(nSlot);
		return -1;
	}
	if (!s_bMixOk)
		return -1;
	if (!pEnt || !pP1 || !pP1->GetEntity())
	{
		if (nStep == 24)
		{
			_snprintf(szText, nText, "left at the wheel: they did not come back");
			return 1;
		}
		s_bMixOk = false;
		_snprintf(szText, nText, "step %d: the player is not there", nStep);
		return 1;
	}
	if (coop_bleedout_time->GetFVal() < 25.0f)
		coop_bleedout_time->Set(25.0f);
	bool bArmed = IsHandWeapon(pMe->GetSelectedWeaponId());
	float fToP1 = (pEnt->GetPos() - pP1->GetEntity()->GetPos()).Length();
	switch (nStep)
	{
	// ---- ladder: down on it, the ladder's own event later, revived
	case 10:
	{
		// (beside the nearest ladder with free ground in front of it, 1.5 m up)
		Vec3 vFoot;
		float fYaw = 0;
		string szName;
		FindLadderFeet(pEnt);
		if (!LadderFoot(0, vFoot, fYaw, szName))
		{
			s_bMixOk = false;
			_snprintf(szText, nText, "ladder: none with free ground in front of it in this level");
			return 2;
		}
		vFoot += Vec3(-0.4f * cry_sinf(DEG2RAD(fYaw)), 0.4f * cry_cosf(DEG2RAD(fYaw)), 1.5f);
		if (nSlot == 0)
			m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 3.0f;
		pEnt->SetPos(vFoot);
		CoopNetTellPlace(nSlot);
		MIX_LUA("Coop_TestLadder(%d);", (int)pEnt->GetId(), 0);
		s_bMixOk = nR == 0 && pMe->m_stats.onLadder;
		if (s_bMixOk)
			return -1;
		_snprintf(szText, nText, "ladder: %s", nR == 0 ? "the ladder did not take them" : (sz ? sz : "?"));
		return nR == 2 ? 2 : 1;
	}
	case 11:
	case 30:
		BodyTestDown(nSlot);
		return -1;
	case 12:
	{
		bool bOff = !pMe->m_stats.onLadder;
		_snprintf(szCode, sizeof(szCode), "Coop_TestLadderLate(%d);", (int)pEnt->GetId());
		RunScript(szCode);
		int nW = pMe->GetSelectedWeaponId();
		bool bOk = p.bDowned && bOff && nW < 0;
		_snprintf(szText, nText, "down on a ladder: %s, %s the ladder, weapon in hand %d", p.bDowned ? "down" : "NOT down", bOff ? "off" : "STILL on", nW);
		ReviveSlot(nSlot, pMe, "self-test");
		return bOk ? 0 : 1;
	}
	case 13:
		_snprintf(szText, nText, "revived after that: %s the ladder, weapon %d in hand, %s", pMe->m_stats.onLadder ? "STILL on" : "off", pMe->GetSelectedWeaponId(), p.bDowned || !pMe->IsAlive() ? "NOT up" : "up");
		return !pMe->m_stats.onLadder && bArmed && !p.bDowned && pMe->IsAlive() ? 0 : 1;
	case 14:     // BACK on a ladder
		p.fNextTeleport = 0;
		TeleportToP1(nSlot);
		return -1;
	case 15:
		_snprintf(szText, nText, "BACK on a ladder: %.1f m from player 1, %s the ladder, weapon %d in hand", fToP1, pMe->m_stats.onLadder ? "STILL on" : "off", pMe->GetSelectedWeaponId());
		return fToP1 < 6.0f && !pMe->m_stats.onLadder && bArmed ? 0 : 1;
	case 16:     // BACK while player 1 is on a ladder (step 10 for player 1 before it)
	{
		if (!pP1->m_stats.onLadder)
		{
			_snprintf(szText, nText, "BACK while player 1 climbs: player 1 is not on the ladder any more");
			return 2;
		}
		p.fNextTeleport = 0;
		bool bWent = TeleportToP1(nSlot);
		_snprintf(szText, nText, "BACK while player 1 climbs: %s", bWent ? "put into the air next to them" : "refused, they stay where they are");
		return bWent ? 1 : 0;
	}
	// ---- leaves the game at the wheel
	case 20:
	{
		for (int nKind = 0; nKind < 2; nKind++)
		{
			pSS->SetGlobalValue("g_CoopTestVeh", 0);
			_snprintf(szCode, sizeof(szCode), "Coop_TestVehicle(%d, %d);", (int)pEnt->GetId(), nKind);
			RunScript(szCode);
			int nId = 0;
			CoopGetNumber(pSS, "g_CoopTestVeh", nId);
			s_idMixVehicle = (EntityId)nId;
			if (nId > 0)
				break;
		}
		IEntity *pV = s_idMixVehicle ? GetEntity(s_idMixVehicle) : 0;
		s_bMixOk = pV != 0;
		if (!pV)
		{
			_snprintf(szText, nText, "left at the wheel: no free vehicle in this level now");
			return 2;
		}
		Vec3 vTo;
		if (FindFreeSpot(pV, pEnt, 90.0f, 2.6f, vTo) < 0)
			vTo = pV->GetPos() + Vec3(3.5f, 0, 1.0f);
		pEnt->SetPos(vTo);
		CoopNetTellPlace(nSlot);
		return -1;
	}
	case 21:
		_snprintf(szCode, sizeof(szCode), "Coop_TestDrive(%d, %d);", (int)s_idMixVehicle, (int)pEnt->GetId());
		RunScript(szCode);
		return -1;
	case 22:
		s_bMixOk = pMe->m_pVehicle != 0;
		if (!s_bMixOk)
		{
			_snprintf(szText, nText, "left at the wheel: they did not get in");
			return 1;
		}
		if (p.bRemote)
		{
			s_bMixOk = false;
			_snprintf(szText, nText, "left at the wheel: a player on another PC, see the online cases");
			return 2;
		}
		Leave(nSlot);
		return -1;
	case 24:
		MIX_LUA("Coop_TestDriver(%d);", (int)s_idMixVehicle, 0);
		_snprintf(szText, nText, "left at the wheel and joined again: %s, they are %s, weapon %d in hand", sz ? sz : "?", pMe->IsAlive() && !p.bDowned ? "up" : "NOT up", pMe->GetSelectedWeaponId());
		return nR == 0 && pMe->IsAlive() && !p.bDowned && bArmed ? 0 : 1;
	// ---- player 1 is down and the level moves them: in a cutscene (31), by an event (32)
	case 31:
	case 32:
	{
		bool bFound = false;
		for (int a = 0; a < 16 && !bFound; a++)
		{
			float fA = DEG2RAD(22.5f * a);
			Vec3 vTry = s_vMixHome[0] + Vec3(20.0f * cry_cosf(fA), 20.0f * cry_sinf(fA), 0.5f), vF;
			float fS = 0;
			bFound = FindFloorNear(vTry, 0, vF) && (vF - s_vMixHome[0]).Length() > 9.0f && fabsf(vF.z - s_vMixHome[0].z) < 4.0f && !OverWater(vF, pEnt, fS);
			if (bFound)
				s_vMixTo = vF;
		}
		s_bMixOk = bFound && p.bDowned;
		if (!s_bMixOk)
		{
			_snprintf(szText, nText, "moved while down: %s", p.bDowned ? "no second place 20 m from here" : "player 1 did not go down");
			return p.bDowned ? 2 : 1;
		}
		if (nStep == 31)
			OnCutscene(true);
		else
			RunScript("g_CoopLevelMove = 1;");
		pEnt->SetPos(s_vMixTo);
		CoopNetTellPlace(nSlot);
		if (nStep == 31)
			OnCutscene(false);
		return -1;
	}
	case 33:
	case 34:
	{
		float fOff = (pEnt->GetPos() - s_vMixTo).Length(), fTeam = 0;
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (IEntity *pi = m_players[i].bActive ? GetEntity(m_players[i].id) : 0)
				fTeam = max(fTeam, (pi->GetPos() - pEnt->GetPos()).Length());
		_snprintf(szText, nText, "player 1 down, moved by %s: %s, %.1f m from the new place, the farthest teammate %.1f m away, weapon %d in hand", nStep == 33 ? "a cutscene" : "a level event",
			p.bDowned ? "STILL down" : "up", fOff, fTeam, pMe->GetSelectedWeaponId());
		return !p.bDowned && fOff < 5.0f && fTeam < 9.0f && bArmed ? 0 : 1;
	}
	// ---- the co-op screen is open while a teammate bleeds out
	case 40:
		if (!p.bDowned)
		{
			s_bMixOk = false;
			_snprintf(szText, nText, "screen open while down: they did not go down");
			return 1;
		}
		p.fDownedTime = Now() - coop_bleedout_time->GetFVal() + 3.0f;   // 3 s left
		OpenMenu();
		s_fMixStart = CoopSeconds();
		s_bMixOk = m_bMenuOpen;
		return -1;
	case 41:
		if (CoopSeconds() - s_fMixStart < 6.0f)
			return -2;
		s_fMixLeft = coop_bleedout_time->GetFVal() - (Now() - p.fDownedTime);
		CloseMenu(false);
		return -1;
	case 42:
	{
		bool bOk = p.bDowned && !p.bBledOut && s_fMixLeft > 2.0f;
		_snprintf(szText, nText, "co-op screen open for 6 s with 3 s left to live: %s, %.1f s were left when it closed", p.bBledOut ? "BLED OUT" : (p.bDowned ? "still down" : "up"), s_fMixLeft);
		m_fRestartAt = 0;
		ReviveSlot(nSlot, pMe, "self-test");
		return bOk ? 0 : 1;
	}
	// ---- the settings changed while a teammate is down
	case 45:
	{
		static const char *s_opt[] = { "friendly", "respawn", "text", "markers", "ammo", "health", 0 };
		for (int k = 0; k < 2; k++)             // changed and back again
			for (int i = 0; s_opt[i]; i++)
				TestMenuOption(s_opt[i]);
		return -1;
	}
	case 46:
		_snprintf(szText, nText, "six options switched over and back while down: %s", p.bDowned && !p.bBledOut ? "still down, can be revived" : "NOT down any more");
		return p.bDowned && !p.bBledOut ? 0 : 1;
	// ---- out by the co-op screen while down: no way to a free revive
	case 47:
	{
		int nPad = p.nPad, nCount = coop_count ? coop_count->GetIVal() : 0;
		float fNow = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
		OpenMenu();
		s_bMixOk = m_bMenuOpen && p.bDowned && nPad >= 0 && nPad < COOP_MAX_PADS;
		if (!s_bMixOk)
		{
			if (m_bMenuOpen)
				CloseMenu(false);
			_snprintf(szText, nText, "leaves by the co-op screen while down: needs a controller and the screen");
			return 2;
		}
		MenuRemovePlayer(nSlot);
		CloseMenu(true);
		float fWait = m_fJoinFrom[nPad] - fNow;
		bool bOut = !p.bActive;
		// back in for the next cases
		m_fJoinFrom[nPad] = 0;
		p.nPad = nPad;
		SavePadAssignment();
		if (coop_count && nCount > 0)
			coop_count->Set(nCount);
		_snprintf(szText, nText, "leaves by the co-op screen while down: %s, START works again after %.0f s", bOut ? "out" : "STILL in", fWait);
		return bOut && fWait > 15.0f ? 0 : 1;
	}
	// ---- player 1 next to the downed teammate, who then holds USE
	case 50:
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 1.0f;
		pP1->GetEntity()->SetPos(TestSpotBeside(nSlot, pEnt));
		return -1;
	case 51:      // a checkpoint in the middle of it
	case 52:      // a cutscene in the middle of it
	{
		bool bBusy = p.nReviver == 0 && p.fReviveProgress > 0;
		float fPart = p.fReviveProgress;
		if (nStep == 51)
			ReviveForSave();
		else
		{
			OnCutscene(true);
			OnCutscene(false);
		}
		if (bBusy)
			return -1;
		s_bMixOk = false;
		_snprintf(szText, nText, "in the middle of a revive: player 1 was not reviving them (%.0f%%)", fPart * 100.0f);
		return 2;
	}
	case 53:
		_snprintf(szText, nText, "%s: %s, revive %.0f%%, weapon %d in hand, player 1 has weapon %d", "checkpoint or cutscene in the middle of a revive", p.bDowned ? "STILL down" : "up", p.fReviveProgress * 100.0f, pMe->GetSelectedWeaponId(), pP1->GetSelectedWeaponId());
		return !p.bDowned && bArmed && p.nReviver < 0 && !m_players[0].bDowned && IsHandWeapon(pP1->GetSelectedWeaponId()) ? 0 : 1;
	case 54:      // revived in the normal way
		_snprintf(szText, nText, "revived by player 1 after that: %s, weapon %d in hand", p.bDowned ? "STILL down" : "up", pMe->GetSelectedWeaponId());
		return !p.bDowned && bArmed ? 0 : 1;
	case 55:      // the helper goes down in the middle of it
	{
		s_bMixOk = p.nReviver == 0;
		if (!s_bMixOk)
		{
			_snprintf(szText, nText, "the helper goes down: player 1 was not reviving them");
			return 2;
		}
		BodyTestDown(0);
		return -1;
	}
	case 56:
	{
		bool bOk = p.bDowned && m_players[0].bDowned && p.nReviver < 0 && m_fRestartAt <= 0;
		_snprintf(szText, nText, "the helper goes down in the middle of a revive: %s, player 1 %s, %s, %s", p.bDowned ? "still down" : "UP", m_players[0].bDowned ? "down" : "NOT down",
			p.nReviver < 0 ? "nobody revives them" : "STILL being revived", m_fRestartAt > 0 ? "a restart was started" : "the third player can help");
		return bOk ? 0 : 1;
	}
	// ---- a weapon lies where a downed player lies
	case 60:
	{
		int nBefore = CountHandWeapons(pMe);
		MIX_LUA("Coop_TestPickDown(%d);", (int)pEnt->GetId(), 0);
		_snprintf(szText, nText, "a pickup touches a downed player: %s, weapon in hand %d, carries %d (before %d)", sz ? sz : "?", pMe->GetSelectedWeaponId(), CountHandWeapons(pMe), nBefore);
		int nRes = nR == 0 && (pMe->GetSelectedWeaponId() >= 0 || CountHandWeapons(pMe) != nBefore) ? 1 : nR;
		ReviveSlot(nSlot, pMe, "self-test");
		return nRes;
	}
	// ---- binoculars and heat goggles at a mounted gun, then down there
	case 70:
		pMe->m_stats.has_binoculars = true;
		p.bBinoc = false;
		ToggleGadget(nSlot, pMe, 0);
		if (!p.bBinoc)
		{
			s_bMixOk = false;
			_snprintf(szText, nText, "binoculars at a mounted gun: they could not be raised");
			return pMe->IsSwimming() ? 2 : 1;
		}
		MIX_LUA("Coop_TestGunOn(%d);", (int)pEnt->GetId(), 0);
		s_bMixOk = nR == 0 && pMe->m_pMountedWeapon;
		if (s_bMixOk)
			return -1;
		p.bBinoc = false;
		_snprintf(szText, nText, "binoculars at a mounted gun: %s", sz ? sz : "?");
		return nR == 2 ? 2 : 1;
	case 71:
	{
		bool bUp = p.bBinoc;
		ToggleGadget(nSlot, pMe, 0);
		bool bAgain = !bUp && p.bBinoc;
		p.bBinoc = false;
		_snprintf(szText, nText, "binoculars at a mounted gun: %s, raised there %s", bUp ? "STAYED up" : "put down", bAgain ? "they CAN be" : "they can't be");
		return bUp || bAgain ? 1 : 0;
	}
	case 72:      // leaves the gun by going down: BodyTestDown (30) before it
	{
		_snprintf(szText, nText, "down at the gun: %s, %s the gun, weapon in hand %d", p.bDowned ? "down" : "NOT down", pMe->m_pMountedWeapon ? "STILL at" : "off", pMe->GetSelectedWeaponId());
		bool bOk = p.bDowned && !pMe->m_pMountedWeapon && pMe->GetSelectedWeaponId() < 0;
		ReviveSlot(nSlot, pMe, "self-test");
		return bOk ? 0 : 1;
	}
	case 73:
		_snprintf(szText, nText, "revived after the gun: weapon %d in hand", pMe->GetSelectedWeaponId());
		return bArmed ? 0 : 1;
	// ---- hit while flying a glider: off it, down to the ground, revived there
	case 80:
	{
		pSS->SetGlobalValue("g_CoopTestVeh", 0);
		_snprintf(szCode, sizeof(szCode), "Coop_TestGlider(%d);", (int)pEnt->GetId());
		RunScript(szCode);
		int nId = 0;
		CoopGetNumber(pSS, "g_CoopTestVeh", nId);
		IEntity *pV = nId > 0 ? GetEntity((EntityId)nId) : 0;
		s_idMixVehicle = pV ? (EntityId)nId : 0;
		s_bMixOk = pV != 0;
		if (!pV)
		{
			_snprintf(szText, nText, "down on a glider: no free glider in this level");
			return 2;
		}
		Vec3 vTo;
		if (FindFreeSpot(pV, pEnt, 90.0f, 2.0f, vTo) < 0)
			vTo = pV->GetPos() + Vec3(0, 0, 0.5f);
		pEnt->SetPos(vTo);
		return -1;
	}
	case 81:
		_snprintf(szCode, sizeof(szCode), "Coop_EnterNearby(%d);", (int)pEnt->GetId());
		RunScript(szCode);
		return -1;
	case 82:      // up into the air
	{
		IEntity *pV = pMe->m_pVehicle ? pMe->m_pVehicle->GetEntity() : 0;
		s_bMixOk = pV != 0;
		if (!pV)
		{
			_snprintf(szText, nText, "down on a glider: they did not get on it (%.1f m away)", GetEntity(s_idMixVehicle) ? (GetEntity(s_idMixVehicle)->GetPos() - pEnt->GetPos()).Length() : -1.0f);
			return 1;
		}
		s_idMixVehicle = pV->GetId();
		pV->SetPos(pV->GetPos() + Vec3(0, 0, 25.0f));
		return -1;
	}
	case 83:
	{
		float fZ = 0, fSurface = 0;
		bool bFlies = pMe->m_pVehicle != 0;
		float fAbove = FloorUnder(pEnt->GetPos(), 400.0f, pEnt, fZ) ? pEnt->GetPos().z - fZ : -1.0f;
		CoopTrack("mix: P%d %s, %.1f m above the floor%s", nSlot + 1, bFlies ? "flies" : "is NOT on the glider", fAbove, OverWater(pEnt->GetPos(), pEnt, fSurface) ? ", over water" : "");
		s_bMixOk = bFlies;
		if (!bFlies)
		{
			_snprintf(szText, nText, "down on a glider: thrown off it before they were hit");
			return 1;
		}
		BodyTestDown(nSlot);
		s_fMixStart = CoopSeconds();
		return -1;
	}
	case 84:      // the body comes down to the place where the others can revive it
	{
		Vec3 vMin, vMax, vBody = pEnt->GetPos();
		if (CoopBodyBox(pEnt, vMin, vMax))
			vBody = Vec3((vMin.x + vMax.x) * 0.5f, (vMin.y + vMax.y) * 0.5f, vMin.z);
		float fHigh = vBody.z - p.vDownPos.z;
		if (p.bDowned && (p.bFalls || p.bFarOff || !BodyRests(nSlot)) && CoopSeconds() - s_fMixStart < 30.0f)
			return -2;
		// in reach: the place for the revive is near a teammate's, not at the foot of the cliff
		float fMate = 1e9f, fMateZ = 0;
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
		{
			IEntity *pj = (j != nSlot && m_players[j].bActive) ? GetEntity(j == 0 ? GetP1Id() : m_players[j].id) : 0;
			if (pj && (pj->GetPos() - p.vDownPos).Length() < fMate)
			{
				fMate = (pj->GetPos() - p.vDownPos).Length();
				fMateZ = pj->GetPos().z - p.vDownPos.z;
			}
		}
		CoopTrack("mix: the nearest teammate is %.1f m from the place for the revive (%.1f m higher)", fMate, fMateZ);
		bool bOk = p.bDowned && !pMe->m_pVehicle && fabsf(fHigh) < 3.0f && pMe->GetSelectedWeaponId() < 0 && fMate < 62.0f && fabsf(fMateZ) < 11.0f;
		_snprintf(szText, nText, "down on a glider: %s, %s the glider, the body is %.1f m from the place marked for the revive (%.1f m higher) after %.1f s, weapon in hand %d",
			p.bDowned ? "down" : "NOT down", pMe->m_pVehicle ? "STILL on" : "off", (vBody - p.vDownPos).Length(), fHigh, CoopSeconds() - s_fMixStart, pMe->GetSelectedWeaponId());
		ReviveSlot(nSlot, pMe, "self-test");
		return bOk ? 0 : 1;
	}
	case 85:
	{
		float fZ = 0;
		bool bSwims = pMe->IsSwimming();
		bool bFloor = bSwims || FloorUnder(pEnt->GetPos() + Vec3(0, 0, 0.5f), 3.0f, pEnt, fZ);
		_snprintf(szText, nText, "revived after the glider: %s, %s, weapon %d in hand", p.bDowned || !pMe->IsAlive() ? "NOT up" : "up", bSwims ? "swims" : (bFloor ? "on the ground" : "IN THE AIR"), pMe->GetSelectedWeaponId());
		return !p.bDowned && pMe->IsAlive() && bFloor && !pMe->m_pVehicle && (bArmed || bSwims) ? 0 : 1;
	}
	// ---- player 1 revives a swimmer from a boat, and a cutscene starts
	case 90:
	{
		pSS->SetGlobalValue("g_CoopTestVeh", 0);
		_snprintf(szCode, sizeof(szCode), "Coop_TestVehicle(%d, 1);", (int)GetP1Id());
		RunScript(szCode);
		int nId = 0;
		CoopGetNumber(pSS, "g_CoopTestVeh", nId);
		IEntity *pV = nId > 0 ? GetEntity((EntityId)nId) : 0;
		s_idMixVehicle = pV ? (EntityId)nId : 0;
		// deep water around it, with room for the swimmer
		bool bFound = false;
		float fSurface = 0, fS2 = 0;
		Vec3 vW;
		for (int r = 0; pV && r <= 10 && !bFound; r++)
			for (int a = 0; a < (r ? 12 : 1) && !bFound; a++)
			{
				float fA = DEG2RAD(30.0f * a);
				vW = pV->GetPos() + Vec3(8.0f * r * cry_cosf(fA), 8.0f * r * cry_sinf(fA), 0);
				Vec3 vLow = vW;
				I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
				vLow.z = p3D ? p3D->GetWaterLevel(&vW) + 2.0f : vW.z;
				bFound = OverWater(vLow, pV, fSurface) && OverWater(vLow + Vec3(5.0f, 0, 0), pV, fS2) && OverWater(vLow + Vec3(-5.0f, 0, 0), pV, fS2);
			}
		s_bMixOk = bFound;
		if (!bFound)
		{
			_snprintf(szText, nText, "a cutscene while a boat revives a swimmer: %s", pV ? "no deep water within 80 m of the boat" : "no free boat in this level");
			return 2;
		}
		s_vMixBoat = pV->GetPos();
		s_vMixTo = Vec3(vW.x, vW.y, fSurface);
		pV->SetPos(Vec3(vW.x, vW.y, fSurface + 0.3f));
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 12.0f;
		pP1->GetEntity()->SetPos(Vec3(vW.x, vW.y, fSurface + 2.0f));
		return -1;
	}
	case 91:
		_snprintf(szCode, sizeof(szCode), "Coop_TestDrive(%d, %d);", (int)s_idMixVehicle, (int)GetP1Id());
		RunScript(szCode);
		return -1;
	case 92:
	{
		IEntity *pV = GetEntity(s_idMixVehicle);
		s_bMixOk = pV && pP1->m_pVehicle;
		if (!s_bMixOk)
		{
			_snprintf(szText, nText, "a cutscene while a boat revives a swimmer: player 1 did not get into the boat");
			return 2;
		}
		pEnt->SetPos(Vec3(pV->GetPos().x + 3.5f, pV->GetPos().y, s_vMixTo.z - 1.2f));
		return -1;
	}
	case 93:
	{
		bool bBusy = p.nReviver == 0 && p.fReviveProgress > 0;
		float fPart = p.fReviveProgress;
		OnCutscene(true);
		OnCutscene(false);
		if (bBusy)
			return -1;
		s_bMixOk = false;
		_snprintf(szText, nText, "a cutscene while a boat revives a swimmer: player 1 was not reviving them (%s, %.0f%%, %.1f m away)", p.bDowned ? "down" : "up", fPart * 100.0f, fToP1);
		return 1;
	}
	case 94:
	{
		bool bIn = pP1->m_pVehicle && pP1->m_pVehicle->GetEntity() == GetEntity(s_idMixVehicle);
		bool bOk = !p.bDowned && pMe->IsAlive() && p.nReviver < 0 && bIn && !m_players[0].bDowned;
		_snprintf(szText, nText, "a cutscene while a boat revives a swimmer: they are %s, %.1f m from the boat, player 1 is %s the boat", p.bDowned || !pMe->IsAlive() ? "NOT up" : "up", fToP1, bIn ? "still in" : "NOT in");
		return bOk ? 0 : 1;
	}
	case 95:      // the boat goes back (everybody got out in step 1)
		if (IEntity *pV = GetEntity(s_idMixVehicle))
			pV->SetPos(s_vMixBoat + Vec3(0, 0, 0.2f));
		return -1;
	// ---- self-test "ladder": up by the stick, off by one press of the jump button
	case 100:
	case 110:    // (walks to it and is taken by touching it, as when playing; some can't be reached: the next one)
	{
		static int s_nFoot = 0, s_nPushed = 0;
		Vec3 vFoot;
		float fYaw = 0;
		string szName;
		if (nStep == 100)
		{
			s_nFoot = s_nPushed = 0;
			FindLadderFeet(pEnt);
		}
		if (nStep == 110 && pMe->m_stats.onLadder)
		{
			s_vMixTo = pEnt->GetPos();
			return -1;
		}
		if (nStep == 110 && ++s_nPushed > 5)
		{
			s_nFoot++;
			s_nPushed = 0;
		}
		if (s_nFoot >= 8 || !LadderFoot(s_nFoot, vFoot, fYaw, szName))
		{
			s_bMixOk = false;
			_snprintf(szText, nText, s_nFoot ? "walked onto %d ladders from the ground, none took them" : "no ladder with free ground in front of it in this level", s_nFoot);
			return s_nFoot ? 1 : 2;
		}
		m_fNoFollowUntil = Now() + 3.0f;
		if (s_nPushed == 0)
		{
			CoopTrack("SELFTEST ladder: P%d to %s at %.1f %.1f %.1f", nSlot + 1, szName.c_str(), vFoot.x, vFoot.y, vFoot.z);
			if (nSlot == 0)
				m_nP1PosLevel = -1;
			pEnt->SetPos(vFoot);
			CoopNetTellPlace(nSlot);
		}
		(nSlot == 0 ? m_pGame->m_pClient->m_PlayerProcessingCmd : p.cmd).SetDeltaAngles(Vec3(-60.0f, 0, fYaw));
		if (nStep == 100)
			return -1;
		if (s_nPushed > 0)
		{
			float st[4] = { 0, 1, 0, 0 };
			TestPad(nSlot, p.nPad >= 0 ? p.nPad : nSlot, 0, 0.55f, st, false);
		}
		return -2;
	}
	case 101:
		m_fNoFollowUntil = Now() + 3.0f;
		_snprintf(szText, nText, "climbed %.1f m by the stick, %s the ladder", pEnt->GetPos().z - s_vMixTo.z, pMe->m_stats.onLadder ? "on" : "OFF");
		s_bMixOk = pMe->m_stats.onLadder;
		return pMe->m_stats.onLadder && pEnt->GetPos().z - s_vMixTo.z > 0.5f ? 0 : 1;
	case 102:
		_snprintf(szText, nText, "one press of jump: %s the ladder, weapon %d in hand", pMe->m_stats.onLadder ? "STILL on" : "off", pMe->GetSelectedWeaponId());
		return !pMe->m_stats.onLadder && bArmed ? 0 : 1;
	case 108:    // (back to the same ladder: it takes who jumped off it when they walk up to it again)
	{
		m_fNoFollowUntil = Now() + 3.0f;
		s_bMixOk = !pMe->m_stats.onLadder;
		if (!s_bMixOk)
			return -1;                                 // (step 102 said it)
		Vec3 vTo = pMe->m_vLadderPosition - pEnt->GetPos();
		Vec3 vLook(-30.0f, 0, RAD2DEG(atan2f(-vTo.x, vTo.y)));
		(nSlot == 0 ? m_pGame->m_pClient->m_PlayerProcessingCmd : p.cmd).SetDeltaAngles(vLook);
		return -1;
	}
	case 109:
	{
		Vec3 vTo = pMe->m_vLadderPosition - pEnt->GetPos();
		float fFar = sqrtf(vTo.x * vTo.x + vTo.y * vTo.y);
		_snprintf(szText, nText, "walked to the same ladder again: %s it, %.1f m from its middle", pMe->m_stats.onLadder ? "on" : "NOT on", fFar);
		return pMe->m_stats.onLadder ? 0 : fFar > 1.5f ? 2 : 1;
	}
	// ---- self-test "swim": 5 m under water, how far up in 1.2 s, without and with jump held
	case 103:
	case 105:
	{
		I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
		if (nStep == 105)
		{
			s_fMixLeft = pEnt->GetPos().z - s_fMixStart;
			if (!pMe->IsSwimming())
			{
				s_bMixOk = false;
				_snprintf(szText, nText, "jump under water: not swimming at %.1f %.1f %.1f", pEnt->GetPos().x, pEnt->GetPos().y, pEnt->GetPos().z);
				return 2;
			}
		}
		else
		{
			bool bFound = false;
			Vec3 vMe = pEnt->GetPos();
			for (float r = 10.0f; r <= 600.0f && !bFound; r += 15.0f)
				for (int a = 0; a < 24 && !bFound; a++)
				{
					Vec3 v(vMe.x + r * cry_cosf(DEG2RAD(15.0f * a)), vMe.y + r * cry_sinf(DEG2RAD(15.0f * a)), vMe.z);
					if (v.x < 20 || v.y < 20 || v.x > 2020 || v.y > 2020)
						continue;
					float fW = p3D->GetWaterLevel(&v), fG = p3D->GetTerrainElevation(v.x, v.y);
					if (fG < 1.0f || fW - fG < 8.0f)
						continue;
					s_vMixTo = Vec3(v.x, v.y, fW - 5.0f);
					bFound = true;
				}
			if (!bFound)
			{
				s_bMixOk = false;
				_snprintf(szText, nText, "jump under water: no water 8 m deep within 600 m");
				return 2;
			}
		}
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 3.0f;
		pEnt->SetPos(s_vMixTo);
		CoopNetTellPlace(nSlot);
		return -1;
	}
	case 104:     // (half a second later: swimming, what the move did to them is over)
		m_fNoFollowUntil = Now() + 3.0f;
		s_fMixStart = pEnt->GetPos().z;
		return -1;
	case 107:
	{
		float fUp = pEnt->GetPos().z - s_fMixStart;
		_snprintf(szText, nText, "under water for 1.2 s at %.0f %.0f: %.1f m up with jump held, %.1f m without", s_vMixTo.x, s_vMixTo.y, fUp, s_fMixLeft);
		return fUp > s_fMixLeft + 0.8f ? 0 : 1;
	}
	}
	#undef MIX_LUA
	return -1;
}

#endif // FC_LOCAL_COOP
