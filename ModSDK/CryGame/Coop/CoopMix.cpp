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
#include "Game.h"
#include "GameShared.h"
#include "XServer.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include <IEntitySystem.h>
#include <IScriptSystem.h>
#include <I3DEngine.h>
#include <IPhysics.h>

static bool s_bMixOn = false;
static bool s_bMixOk = false;          // the case can go on (its first step worked)
static int s_nMixLevel = -1;
static float s_fMixBleed = 25.0f;
static int s_nMixRestart = 1;
static Vec3 s_vMixHome[COOP_MAX_PLAYERS];
static Vec3 s_vMixTo;
static EntityId s_idMixVehicle = 0;
static float s_fMixStart = 0, s_fMixLeft = 0;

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
		MIX_LUA("Coop_TestLadder(%d);", (int)pEnt->GetId(), 0);
		s_bMixOk = nR == 0 && pMe->m_stats.onLadder;
		if (s_bMixOk)
			return -1;
		_snprintf(szText, nText, "ladder: %s", nR == 0 ? "the ladder did not take them" : (sz ? sz : "?"));
		return nR == 2 ? 2 : 1;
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
	// ---- player 1 next to the downed teammate, who then holds USE
	case 50:
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 1.0f;
		pP1->GetEntity()->SetPos(DownedPlace(nSlot, pEnt) + Vec3(0.9f, 0, 0.3f));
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
	}
	#undef MIX_LUA
	return -1;
}

#endif // FC_LOCAL_COOP
