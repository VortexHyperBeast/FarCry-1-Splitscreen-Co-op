//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: the campaign's story parts for a team.
//
// - The end of a level: each player takes their own weapons, ammo and armor
//   to the next one (players 2-4 used to get a copy of player 1's).
// - Cutscenes: no damage, downed players stand up again, the team is brought
//   together when the cutscene moved player 1, any controller can skip it.
// - Story videos: hold A skips them too; the last one ends the game and the
//   co-op session safely, then the credits run.
// - "Outside the map": a player who leaves the level comes back to the team
//   (the Lua side decides, Coop_OutsideMap in CoopLevel.lua).
// - A player who fell through the level (under the terrain, nothing below)
//   comes back to a teammate or to where they last stood.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopWatchdog.h"
#include "CoopNetRoster.h"
#include "CoopOnline.h"
#include "Game.h"
#include "GameShared.h"
#include "XServer.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include <IEntitySystem.h>
#include <IScriptSystem.h>
#include <IMovieSystem.h>
#include <I3DEngine.h>
#include <IPhysics.h>
#include "CoopNetExtra.h"
#include "CoopNetSave.h"
#include "UISystem.h"
#include "UIScreen.h"

// ScriptObjectPlayer.cpp: what the game saves and loads for its one player.
void SavePlayerElementsOf(CPlayer *pPlayer, tPlayerPersistentData *pData, IScriptSystem *pScriptSystem, bool bOnlyLook);
void LoadPlayerElementsOf(CPlayer *pPlayer, tPlayerPersistentData *pData, IScriptSystem *pScriptSystem);

struct SCarried
{
	tPlayerPersistentData data;
	int nLevel;   // m_nLevelCounter of the level they were saved in
	SCarried() : nLevel(-1) { data.m_bDataSaved = false; }
};
static int s_nStatsLevel = -1;   // the level the results are from
static string s_szStatsWho[COOP_MAX_PLAYERS];   // and what everybody was called at its end
static SCarried s_carried[COOP_MAX_PLAYERS];   // players 2-4 (player 1's is the game's own)

IEntity *CCoopManager::GetP1Entity() const
{
	return IsCoopOn() ? GetEntity(GetP1Id()) : 0;
}

// What was saved of a player, made fit for a new body.
void CCoopManager::TidyKept(int nSlot, CPlayer *pPlayer, tPlayerPersistentData &d)
{
	const SCoopPlayer &p = m_players[nSlot];
	// The gun of the vehicle they sit in stays with the vehicle.
	for (int k = 0; k < PLAYER_MAX_WEAPONS; k++)
		if (d.m_vWeaponSlots[k] && !IsHandWeapon(d.m_vWeaponSlots[k]))
		{
			d.m_mapWeapons.erase(d.m_vWeaponSlots[k]);
			d.m_vWeaponSlots[k] = 0;
		}
	if (d.m_nSelectedWeaponID != -1 && !IsHandWeapon(d.m_nSelectedWeaponID))
	{
		d.m_mapWeapons.erase(d.m_nSelectedWeaponID);
		d.m_nSelectedWeaponID = -1;
	}
	// Weapon put away (riding along, just revived): the one they had before.
	if (d.m_nSelectedWeaponID == -1)
	{
		int nFirst = d.m_mapWeapons.empty() ? -1 : d.m_mapWeapons.begin()->first;
		int nWant[4] = { p.idRide ? p.nRideWeapon : -1, p.nFootWeapon, p.nLastWeapon, nFirst };
		for (int k = 0; k < 4 && d.m_nSelectedWeaponID == -1; k++)
			if (nWant[k] > 0 && d.m_mapWeapons.find(nWant[k]) != d.m_mapWeapons.end())
			{
				d.m_nSelectedWeaponID = nWant[k];
				d.m_nAmmo = d.m_nAmmoInClip = -1;   // (its ammo is in the tables)
			}
	}
	// Never more than the 4 weapons the game allows: past that it takes no
	// pickup and no swap. The one in hand stays, then in slot order.
	if (nSlot > 0 && d.m_mapWeapons.size() > 4)
	{
		int nHad = (int)d.m_mapWeapons.size();
		std::map<int, tWeaponPersistentData> mapKeep;
		int vSlots[PLAYER_MAX_WEAPONS], nKept = 0;
		memset(vSlots, 0, sizeof(vSlots));
		for (int k = -1; k < PLAYER_MAX_WEAPONS && nKept < 4; k++)
		{
			int w = k < 0 ? d.m_nSelectedWeaponID : d.m_vWeaponSlots[k];
			if (w <= 0 || d.m_mapWeapons.find(w) == d.m_mapWeapons.end() || mapKeep.find(w) != mapKeep.end())
				continue;
			mapKeep[w] = d.m_mapWeapons[w];
			vSlots[nKept++] = w;
		}
		if (nKept > 0)
		{
			d.m_mapWeapons = mapKeep;
			memcpy(d.m_vWeaponSlots, vSlots, sizeof(vSlots));
			CoopTrack("P%d had %d weapons, the first 4 are kept", nSlot + 1, nHad);
		}
	}
}

bool CCoopManager::HasBody(int nSlot) const
{
	CPlayer *pPlayer = nSlot >= 0 && nSlot < COOP_MAX_PLAYERS && m_players[nSlot].bActive ? GetPlayer(nSlot == 0 ? GetP1Id() : m_players[nSlot].id) : 0;
	return pPlayer && pPlayer->GetEntity() && !pPlayer->GetEntity()->IsGarbage() && pPlayer->IsAlive();
}

// Online: written down when a player from another PC leaves and beside each save.
bool CCoopManager::KeepPlayer(int nSlot, tPlayerPersistentData &d, int &nHealth, bool &bDown)
{
	if (!HasBody(nSlot))
		return false;
	CPlayer *pPlayer = GetPlayer(nSlot == 0 ? GetP1Id() : m_players[nSlot].id);
	SavePlayerElementsOf(pPlayer, &d, m_pGame->GetSystem()->GetIScriptSystem(), true);
	TidyKept(nSlot, pPlayer, d);
	nHealth = pPlayer->m_stats.health;
	bDown = m_players[nSlot].bDowned;
	return true;
}

void CCoopManager::GiveKept(int nSlot, tPlayerPersistentData &d, int nHealth)
{
	if (!HasBody(nSlot))
		return;
	CPlayer *pNew = GetPlayer(m_players[nSlot].id);
	LoadPlayerElementsOf(pNew, &d, m_pGame->GetSystem()->GetIScriptSystem());
	if (pNew->GetSelectedWeaponId() < 0)
		pNew->SelectFirstWeapon();
	int nMax = pNew->m_stats.maxHealth > 0 ? pNew->m_stats.maxHealth : 255;
	pNew->m_stats.health = nHealth == 0 ? nMax : nHealth < 0 ? max(1, (int)(nMax * kReviveHealthPart)) : min(nMax, nHealth);
	CoopTrack("online: P%d has their own %d weapon(s) back, in hand %d, ammo %d + %d, health %d, armor %d", nSlot + 1, (int)d.m_mapWeapons.size(),
		pNew->GetSelectedWeaponId(), pNew->m_stats.ammo_in_clip, pNew->m_stats.ammo, pNew->m_stats.health, pNew->m_stats.armor);
}

// A partner saved in a vehicle gets a new body at the load (the old one cannot walk). It had
// a copy of player 1's weapons and full health instead of their own.
struct SSeatedKept
{
	tPlayerPersistentData data;
	int nHealth;
	bool bUse;
	SSeatedKept() : nHealth(0), bUse(false) {}
};
static SSeatedKept s_seatedKept[COOP_MAX_PLAYERS];

void CCoopManager::KeepSeated(int nSlot, CPlayer *pOld)
{
	if (nSlot < 1 || nSlot >= COOP_MAX_PLAYERS)
		return;
	SSeatedKept &k = s_seatedKept[nSlot];
	k.bUse = false;                          // (only for the spawn that follows)
	if (!pOld)
		return;
	k.data = tPlayerPersistentData();
	SavePlayerElementsOf(pOld, &k.data, m_pGame->GetSystem()->GetIScriptSystem(), true);
	TidyKept(nSlot, pOld, k.data);
	k.nHealth = pOld->m_stats.health;
	k.bUse = !k.data.m_mapWeapons.empty();
}

bool CCoopManager::GiveSeated(int nSlot, CPlayer *pNew)
{
	if (nSlot < 1 || nSlot >= COOP_MAX_PLAYERS || !pNew || !s_seatedKept[nSlot].bUse)
		return false;
	SSeatedKept &k = s_seatedKept[nSlot];
	k.bUse = false;
	LoadPlayerElementsOf(pNew, &k.data, m_pGame->GetSystem()->GetIScriptSystem());
	if (pNew->GetSelectedWeaponId() < 0)
		pNew->SelectFirstWeapon();
	if (k.nHealth > 0)
		pNew->m_stats.health = k.nHealth;
	CoopTrack("P%d was saved in a vehicle: their own %d weapon(s), in hand %d, health %d, armor %d", nSlot + 1, (int)k.data.m_mapWeapons.size(),
		pNew->GetSelectedWeaponId(), pNew->m_stats.health, pNew->m_stats.armor);
	return true;
}

void CCoopManager::NetNotice(const char *szWhat, int nSlot, const char *szName)
{
	string szWho;
	for (const char *q = szName ? szName : ""; *q && szWho.size() < 24; q++)
		if ((unsigned char)*q >= 32 && *q != '$' && *q != '%')
			szWho += *q;
	char szNum[16];
	_snprintf(szNum, sizeof(szNum), "Player %d", nSlot + 1);
	_snprintf(m_szNotice, sizeof(m_szNotice), "%s %s", szWho.empty() ? szNum : szWho.c_str(), szWhat);
	m_szNotice[sizeof(m_szNotice) - 1] = 0;
	m_fNoticeTime = Now();
	m_nNoticeSlot = -1;
}

bool CCoopManager::SaveAllPlayers(tPlayerPersistentData *pP1Data)
{
	if (!IsCoopOn() || !pP1Data || !GetPlayer(GetP1Id()))
		return false;
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		tPlayerPersistentData &d = i == 0 ? *pP1Data : s_carried[i].data;
		if (i > 0)
			d.m_bDataSaved = false;
		if (i > 0 && !p.bActive)
			continue;
		CPlayer *pPlayer = GetPlayer(i == 0 ? GetP1Id() : p.id);
		if (!pPlayer || (i > 0 && !pPlayer->IsAlive()))
			continue;
		// Nobody arrives in the next level the way they lay here.
		if (p.bDowned && pPlayer->IsAlive())
			ReviveSlot(i, pPlayer, "end of the level");
		SavePlayerElementsOf(pPlayer, &d, pSS, false);
		TidyKept(i, pPlayer, d);
		if (i > 0)
			s_carried[i].nLevel = m_nLevelCounter;
		CoopTrack("end of the level: P%d takes %d weapon(s) along, in hand %d, armor %d", i + 1, (int)d.m_mapWeapons.size(), d.m_nSelectedWeaponID, d.m_nArmor);
	}
	// (read in the new level: a script is running now)
	RunScript("if (Coop_StatsEnd) then Coop_StatsEnd(); end");
	m_bStatsWait = GetPlayerCount() > 1;
	s_nStatsLevel = m_nLevelCounter;
	// (in the next level players of other PCs come in one after the other: no names yet)
	for (int k = 0; k < COOP_MAX_PLAYERS; k++)
		s_szStatsWho[k] = m_players[k].bActive ? NameOf(k) : string("");
	return true;
}

void CCoopManager::CountStat(int nSlot, const char *szWhat)
{
	char szCode[64];
	_snprintf(szCode, sizeof(szCode), "if (Coop_Stat) then Coop_Stat(%d, \"%s\"); end", nSlot + 1, szWhat);
	RunScript(szCode);
}

// The level before: kills, revives and downs per player, in every view for the
// first seconds of the new one.
void CCoopManager::TakeStats()
{
	float fReal = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
	if (m_bStatsWait && s_nStatsLevel != m_nLevelCounter)
	{
		m_bStatsWait = false;
		IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
		bool bAny = false;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			char szVar[32];
			_snprintf(szVar, sizeof(szVar), "g_CoopStatLine%d", i + 1);
			const char *sz = 0;
			m_szStats[i][0] = 0;
			if (pSS->GetGlobalValue(szVar, sz) && sz)
			{
				// ("Player 2:  3 kills ...", by their name if they have one)
				const char *pRest = strchr(sz, ':');
				string szWho = pRest ? s_szStatsWho[i] : string("");
				_snprintf(m_szStats[i], sizeof(m_szStats[i]), "%s%s", szWho.c_str(), szWho.empty() ? sz : pRest);
			}
			m_szStats[i][sizeof(m_szStats[i]) - 1] = 0;
			bAny = bAny || m_szStats[i][0];
		}
		m_fStatsUntil = bAny && coop_stats->GetIVal() ? fReal + 12.0f : 0;
		m_fStatsShown = 0;
	}
}

void CCoopManager::DrawStats(int nViews, const int *slots)
{
	static float s_fLast = 0;
	float fReal = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
	bool bHidden = IsCutscene() || CoopNetWaiting();
	if (!bHidden)
		TakeStats();
	// The opening scene, "waiting for others" and a menu do not use up their time.
	float fStep = fReal - s_fLast;
	if (m_fStatsUntil > 0 && s_fLast > 0 && s_fLast <= m_fStatsUntil && fStep > 0 && (bHidden || fStep > 0.5f))
		m_fStatsUntil += fStep;
	s_fLast = fReal;
	if (bHidden || fReal > m_fStatsUntil)
		return;
	if (m_fStatsShown <= 0)
		CoopTrack("results of the last level on the screen: '%s' '%s' '%s' '%s'", m_szStats[0], m_szStats[1], m_szStats[2], m_szStats[3]);
	m_fStatsShown += CLAMP(fStep, 0.001f, 0.1f);
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	float fSize = nViews > 2 ? 11.0f : 14.0f;
	for (int v = 0; v < nViews; v++)
	{
		SCoopRect rc;
		GetViewRect(v, nViews, rc);
		float fUnit = (float)pRenderer->GetHeight() / 600.0f;
		float x = 6.0f * fUnit, y = rc.h * 0.35f, fStep = 1.2f * fSize * CoopTextScale() * fUnit;
		float fHead[4] = { 1, 0.9f, 0.4f, 1 };
		CoopLabel(rc, x, y, fSize, fHead, false, "Last level");
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			if (!m_szStats[i][0])
				continue;
			y += fStep;
			float fOwn[4] = { 1, 1, 1, 1 }, fOther[4] = { 0.7f, 0.7f, 0.7f, 1 };
			CoopLabel(rc, x, y, fSize, i == (m_bGuest ? CoopNetMySlot() : slots[v]) ? fOwn : fOther, false, "%s", m_szStats[i]);
		}
	}
}

void CCoopManager::ClearCarried()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		s_carried[i].data.m_bDataSaved = false;
	CoopNetRosterClear();
}

bool CCoopManager::LoadCarried(int nSlot, CPlayer *pNew)
{
	if (nSlot < 1 || nSlot >= COOP_MAX_PLAYERS || !pNew)
		return false;
	SCarried &c = s_carried[nSlot];
	if (!c.data.m_bDataSaved || c.nLevel == m_nLevelCounter)
		return false;   // nothing saved, or the level it was saved in is still running
	// Only for the level right after; with no weapons a copy of a teammate's is better.
	if (c.nLevel + 1 != m_nLevelCounter || c.data.m_mapWeapons.empty())
	{
		CoopTrack("P%d: weapons saved in level %d not used in level %d (%d weapons)", nSlot + 1, c.nLevel, m_nLevelCounter, (int)c.data.m_mapWeapons.size());
		c.data.m_bDataSaved = false;
		return false;
	}
	LoadPlayerElementsOf(pNew, &c.data, m_pGame->GetSystem()->GetIScriptSystem());
	if (pNew->GetSelectedWeaponId() < 0)
		pNew->SelectFirstWeapon();
	CoopTrack("P%d starts the level with their own %d weapon(s) from the last one, in hand %d, armor %d", nSlot + 1,
		(int)c.data.m_mapWeapons.size(), pNew->GetSelectedWeaponId(), pNew->m_stats.armor);
	// (once: who leaves and joins again later in the level gets a teammate's weapons,
	// not those from the start of the level with full ammo)
	c.data.m_bDataSaved = false;
	return true;
}

static Vec3 s_vCutP1Pos;            // player 1 when the cutscene started
static int s_nCutLevel = -1;        // and the level (-1: not known)

// Where each downed player's body was last frame.
static Vec3 s_vDownSeen[COOP_MAX_PLAYERS];
static float s_fDownSeen[COOP_MAX_PLAYERS];   // the fBodyAt it belongs to

// A level event or a cutscene moved a downed player (a body does not jump by itself). They
// stood up where they had gone down, for player 1 back in the part of the level the event had
// just taken them out of, and the team stayed there with them. Now the new place counts, and
// player 1 is up there at once, so the team follows as for any other move.
void CCoopManager::CheckDownedMoved(bool bCutsceneEnd)
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		CPlayer *pMe = (p.bActive && p.bDowned) ? GetPlayer(i == 0 ? GetP1Id() : p.id) : 0;
		if (!pMe || !pMe->GetEntity() || !pMe->IsAlive() || (p.bBledOut && !p.bWaitsBack))
		{
			s_fDownSeen[i] = -1.0f;
			continue;
		}
		Vec3 vNow = pMe->GetEntity()->GetPos();
		bool bKnown = s_fDownSeen[i] == p.fBodyAt;
		float fJump = bKnown ? (vNow - s_vDownSeen[i]).Length() : 0.0f;
		s_vDownSeen[i] = vNow;
		s_fDownSeen[i] = p.fBodyAt;
		float fMin = 8.0f;
		int nLevelMove = 0;
		if (i == 0 && fJump > 3.0f && CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopLevelMove", nLevelMove) && nLevelMove)
			fMin = 3.0f;
		if (fJump < fMin)
			continue;
		p.vDownPos = vNow;
		p.bSlideStopped = p.bFalls = p.bFarOff = false;
		CoopTrack("P%d was moved %.0f m while down: %.1f %.1f %.1f is their place now", i + 1, fJump, vNow.x, vNow.y, vNow.z);
		if (i == 0 && !bCutsceneEnd)   // (after a cutscene everybody gets up anyway)
			ReviveSlot(0, pMe, "the level moved the team");
	}
}

// 2 s after a scene ended (the revive takes a moment, also for a joined player): anybody still down?
static float s_fCutEndCheck = 0;
void CCoopManager::CheckAfterCutscene()
{
	if (s_fCutEndCheck <= 0 || CoopSeconds() < s_fCutEndCheck && CoopSeconds() > s_fCutEndCheck - 10.0f)
		return;
	s_fCutEndCheck = 0;
	if (IsCutscene())
		return;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive && m_players[i].bDowned)
			CoopTrack("after the cutscene: P%d is still down 2 s later (bled out %d, waits back %d, remote %d)", i + 1, m_players[i].bBledOut ? 1 : 0, m_players[i].bWaitsBack ? 1 : 0, m_players[i].bRemote ? 1 : 0);
}

void CCoopManager::OnCutscene(bool bStart)
{
	CPlayer *pP1 = GetPlayer(GetP1Id());
	IEntity *pP1Ent = pP1 ? pP1->GetEntity() : 0;
	if (bStart)
	{
		s_nCutLevel = pP1Ent ? m_nLevelCounter : -1;
		if (pP1Ent)
			s_vCutP1Pos = pP1Ent->GetPos();
		if (pP1Ent)
			UpdateDamageHook();   // nobody is hurt while it plays
		return;
	}
	s_fCutEndCheck = CoopSeconds() + 2.0f;
	// What was held to skip it does not fire or jump.
	for (int k = 0; k < COOP_MAX_PADS; k++)
		m_nPadSwallow[k] |= m_input.GetPad(k).buttons;
	if (!pP1Ent || !IsCoopOn() || s_nCutLevel != m_nLevelCounter)
		return;
	CheckDownedMoved(true);
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		CPlayer *pPlayer = p.bActive ? GetPlayer(i == 0 ? GetP1Id() : p.id) : 0;
		if (!pPlayer || !pPlayer->IsAlive())
			continue;
		// (bled out and waiting: back with the team now. The restart after bleeding out stays.)
		if (p.bDowned && p.bBledOut && p.bWaitsBack && (i > 0 || (pP1Ent->GetPos() - s_vCutP1Pos).Length() < 6.0f))
		{
			BackToTeam(i, pPlayer, "after the cutscene", true);
			if (i == 0)
				s_vCutP1Pos = pP1Ent->GetPos();   // (not a move of the cutscene's)
		}
		else if (p.bDowned && (!p.bBledOut || p.bWaitsBack))
			ReviveSlot(i, pPlayer, "after the cutscene");
		pPlayer->m_stats.stamina = 100;   // (the game does this for its player)
	}
	Vec3 vP1 = pP1Ent->GetPos();
	float fMoved = (vP1 - s_vCutP1Pos).Length();
	if (fMoved < 6.0f || !pP1->IsAlive() || pP1->m_pVehicle)
		return;
	int nMoved = 0;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		CPlayer *pMe = p.bActive ? GetPlayer(p.id) : 0;
		if (!pMe || !pMe->IsAlive() || p.bDowned)
			continue;
		if (p.idRide || pMe->m_pVehicle)
		{
			// In a vehicle: only when player 1 was taken far away, else they drive there.
			if (fMoved < 30.0f || (pMe->GetEntity()->GetPos() - vP1).Length() < 60.0f)
				continue;
			if (p.idRide)
				EndRide(i, pMe, "the cutscene moved the team");
			else
			{
				char szOut[96];
				_snprintf(szOut, sizeof(szOut), "if (Coop_LeaveVehicle) then Coop_LeaveVehicle(%d); end", (int)p.id);
				RunScript(szOut);
			}
			if (pMe->m_pVehicle)
				continue;
		}
		if ((pMe->GetEntity()->GetPos() - vP1).Length() < 8.0f && SameRoom(pMe->GetEntity(), pP1Ent))
			continue;
		Vec3 vTo;
		PlaceNextTo(pMe, pP1Ent, vTo);
		nMoved++;
	}
	CoopTrack("the cutscene moved player 1 by %.0f m: %d teammate(s) brought along", fMoved, nMoved);
}

bool CCoopManager::IsVideoUp(bool *pCredits) const
{
	CUISystem *pUI = m_pGame->GetUISystem();
	if (!pUI || !m_pGame->m_bMenuOverlay)
		return false;
	CUIScreen *pVideo = pUI->GetScreen(string("CutScenePlayer"));
	CUIScreen *pCred = pUI->GetScreen(string("Credits"));
	bool bCredits = pCred && pUI->IsScreenActive(pCred);
	if (pCredits)
		*pCredits = bCredits;
	return bCredits || (pVideo && pUI->IsScreenActive(pVideo));
}

// Story videos (one player watching) and the credits: A held 0.8 s on any controller,
// where the game has ESC and the space bar.
void CCoopManager::VideoSkip()
{
	static float s_fHeldFrom = -1;
	static bool s_bWait = true;     // an A held since before the video: let go first
	static bool s_bCreditsWas = false;
	static float s_fHeldSeen[COOP_MAX_PADS];
	bool bCredits = false;
	bool bUp = IsVideoUp(&bCredits);
	if (bCredits != s_bCreditsWas)
	{
		// (the credits follow the last video at once: an A still held from there does not count)
		s_bCreditsWas = bCredits;
		s_bWait = true;
		s_fHeldFrom = -1;
	}
	float fReal = CoopSeconds();
	bool bHeld = false;
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		if (m_input.GetPad(k).connected && m_input.GetPad(k).Held(COOP_PAD_A))
			s_fHeldSeen[k] = fReal;
		// (let go = up for a moment: a controller that misses a read is not a new press)
		if (s_fHeldSeen[k] > 0 && fReal - s_fHeldSeen[k] >= 0 && fReal - s_fHeldSeen[k] < (s_bWait ? 0.3f : 0.001f))
			bHeld = true;
	}
	if (!bUp || m_bMenuOpen || (!bCredits && VoteNeeded()))
	{
		// (several players watch a video: a skip is a vote, VotePads; the credits are
		// for whoever holds A, the game is over by then)
		s_bWait = true;
		s_fHeldFrom = -1;
		return;
	}
	if (!bHeld)
	{
		s_bWait = false;
		s_fHeldFrom = -1;
		return;
	}
	if (s_bWait)
		return;
	float fNow = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
	if (s_fHeldFrom < 0 || fNow < s_fHeldFrom)
		s_fHeldFrom = fNow;
	if (fNow - s_fHeldFrom < 0.8f)
		return;
	s_bWait = true;
	s_fHeldFrom = -1;
	CoopTrack("%s skipped (A held)", bCredits ? "credits" : "story video");
	if (bCredits)
		RunScript("UI.PageCredits:Finished();");
	else
		RunScript("if (UI.PageCutScenePlayer.bCanSkip and tonumber(UI.PageCutScenePlayer.bCanSkip) ~= 0) then UI:StopCutScene(); end;");
}

// The campaign's last video ends the game. The script that asks for it can run
// inside a cutscene (without a video, inside its very last step), and closing the
// game there took it away under the cutscene's feet: crash at the end of Volcano.
// So it waits for the end of the frame.
void CCoopManager::EndOfFrame()
{
	static bool s_bCredits = false, s_bWasCoop = false;
	bool bCredits = false;
	IsVideoUp(&bCredits);
	if (s_bCredits && !bCredits)
	{
		CoopTrack("credits over: main menu");
		CleanMainMenu(s_bWasCoop);
		s_bWasCoop = false;
	}
	s_bCredits = bCredits;
	if (!m_bFinalEnd || CoopNetEndWait())
		return;
	m_bFinalEnd = false;
	if (!m_pGame->m_pClient)
		return;
	CoopTrack("end of the campaign: %d player(s), the game ends and the credits start", GetPlayerCount());
	IMovieSystem *pMovie = m_pGame->GetSystem()->GetIMovieSystem();
	if (pMovie)
		pMovie->StopAllCutScenes();
	if (m_bMenuOpen)
		CloseMenu(false);
	m_fRestartAt = 0;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive)
			Leave(i);
	s_bWasCoop = m_bCoopSession;
	m_bCoopSession = false;
	m_nPendingSession = -1;
	// (bInGameOverride: the menu comes up with the credits, not with its own page)
	RunScript(
		"if (Coop_TerminateOrig) then Coop_TerminateOrig(); else UI:TerminateGame(); GotoPage(\"Credits\"); end;"
		"setglobal(\"g_LevelStated\", 0);"
		"UI:EnableSwitch(1);"
		"if (not Game:IsInMenu()) then UI.bInGameOverride = 1; Game:ShowMenu(); end;");
}

// A checkpoint brings partners back where they were when it was saved, or where
// they fell. Every load starts with the team together, next to a teammate, but whoever was
// saved at a mounted gun stays at it.
bool CCoopManager::BringToTeam(int nSlot, CPlayer *pPlayer, IEntity *pNear, const char *szWhy)
{
	const SCoopPlayer &p = m_players[nSlot];
	if (!pPlayer || !pNear || pPlayer->GetEntity() == pNear || !pPlayer->IsAlive() || p.bDowned || p.idRide || pPlayer->m_pVehicle)
		return false;
	Vec3 vWas = pPlayer->GetEntity()->GetPos();
	float fFar = (vWas - pNear->GetPos()).Length();
	if (fFar < 12.0f)
		return false;
	// At a mounted gun: a place they can hold and leave by themselves, and the checkpoint put them
	// back at it (434: taken off it, 58 m to player 1). Only if the gun really is where they are.
	IEntity *pGun = pPlayer->m_pMountedWeapon;
	if (pGun && !pGun->IsGarbage() && (pGun->GetPos() - vWas).Length() < 4.0f)
	{
		CoopTrack("P%d is %.0f m from the team after the %s, at the mounted gun %s as saved: stays there", nSlot + 1, fFar, szWhy, pGun->GetName());
		return false;
	}
	Vec3 vTo;
	PlaceNextTo(pPlayer, pNear, vTo);
	m_players[nSlot].vDownPos = vTo;
	m_players[nSlot].cmd.SetDeltaAngles(Vec3(0, 0, pNear->GetAngles().z));
	CoopTrack("P%d was %.0f m from the team (%.1f %.1f %.1f) after the %s: put next to %s at %.1f %.1f %.1f", nSlot + 1, fFar,
		vWas.x, vWas.y, vWas.z, szWhy, pNear->GetName(), vTo.x, vTo.y, vTo.z);
	return true;
}

static float s_fTeamAt[COOP_MAX_PLAYERS];     // when to look again after a load (0: no)
static float s_fBoardAt[COOP_MAX_PLAYERS];    // revived from a boat: when to get in (0: no)
static EntityId s_idBoard[COOP_MAX_PLAYERS];
static int s_nPlacesLevel = -1;
static float s_fReportAt = 0;                 // CoopSeconds, ReportAfterLoad

// A few seconds after a start or load: everybody's state and weapon in one line each, so the
// log shows whether a restart or the next level left someone with empty hands.
void CCoopManager::ReportAfterLoad()
{
	CoopVoiceSay("after the load", true);
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *pMe = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		if (!m_players[i].bActive)
			continue;
		if (!pMe || !pMe->GetEntity())
		{
			CoopTrack("after the load: P%d is not there", i + 1);
			continue;
		}
		Vec3 v = pMe->GetEntity()->GetPos();
		CoopTrack("after the load: P%d %s, weapon %d in hand, %d carried, clip %d, spare %d, health %d%s%s, at %.1f %.1f %.1f", i + 1,
			!pMe->IsAlive() ? "DEAD" : (m_players[i].bDowned ? "DOWN" : "up"), pMe->GetSelectedWeaponId(), CountHandWeapons(pMe), (int)pMe->m_stats.ammo_in_clip,
			(int)pMe->m_stats.ammo, (int)pMe->m_stats.health, pMe->IsSwimming() ? ", swimming" : "", pMe->m_pVehicle || m_players[i].idRide ? ", in a vehicle" : "", v.x, v.y, v.z);
	}
}

void CCoopManager::CheckTeamAfterLoad(int nSlot)
{
	s_fTeamAt[nSlot] = Now() + 1.0f;
}

void CCoopManager::BoardAfterRevive(int nSlot, EntityId idBoat)
{
	if (nSlot < 1)
		return;   // (player 1 swims to it and presses USE, as in the game)
	s_idBoard[nSlot] = idBoat;
	s_fBoardAt[nSlot] = Now() + 0.5f;   // the new body has settled
}

void CCoopManager::UpdateTeamPlaces()
{
	if (s_nPlacesLevel != m_nLevelCounter)
	{
		// (the load itself set the first check, before this ran)
		s_nPlacesLevel = m_nLevelCounter;
		s_fReportAt = CoopSeconds() + 6.0f;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			s_fBoardAt[i] = 0;
	}
	if (s_fReportAt > 0 && CoopSeconds() > s_fReportAt)
	{
		s_fReportAt = 0;
		ReportAfterLoad();
	}
	float fNow = Now();
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *pMe = m_players[i].bActive ? GetPlayer(m_players[i].id) : 0;
		if (s_fTeamAt[i] > 0 && (fNow >= s_fTeamAt[i] || s_fTeamAt[i] > fNow + 5.0f))
		{
			s_fTeamAt[i] = 0;
			CPlayer *pP1 = GetPlayer(GetP1Id());
			if (pMe && pP1 && pP1->IsAlive() && !m_players[0].bDowned)
				BringToTeam(i, pMe, pP1->GetEntity(), "checkpoint load (second look)");
		}
		if (s_fBoardAt[i] > 0 && fNow >= s_fBoardAt[i])
		{
			s_fBoardAt[i] = 0;
			IEntity *pBoat = GetEntity(s_idBoard[i]);
			if (pMe && pBoat && !pBoat->IsGarbage() && (pBoat->GetPos() - pMe->GetEntity()->GetPos()).Length() < 15.0f)
				StartRide(i, pMe, pBoat, "revived from the boat");
		}
	}
}

// The speed of a fall would hurt them on the new ground.
static void CoopStopFall(IEntity *pEnt)
{
	IPhysicalEntity *pPhys = pEnt->GetPhysics();
	pe_status_dynamics sd;
	if (!pPhys || !pPhys->GetStatus(&sd))
		return;
	pe_action_move am;
	am.dir = sd.v * -1.0f;
	am.iJump = 2;   // (added to the speed)
	pPhys->Action(&am);
}

static const int kCoopGround = ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid;

// The nearest place around vPos (12 m, about the same height) with a floor and room
// for a player: inside a room, or on or above the terrain. Not inside rock.
bool CCoopManager::FindFloorNear(const Vec3 &vPos, int nSlot, Vec3 &vOut)
{
	ISystem *pSystem = m_pGame->GetSystem();
	I3DEngine *p3D = pSystem->GetI3DEngine();
	IPhysicalWorld *pWorld = pSystem->GetIPhysicalWorld();
	if (!p3D || !pWorld)
		return false;
	ray_hit hit;
	for (int r = 0; r < 10; r++)
	{
		for (int a = 0; a < (r ? 16 : 1); a++)
		{
			// (each player starts on their own side: not all on one spot)
			float fA = DEG2RAD(22.5f * a + 90.0f * nSlot);
			float fR = r ? 0.6f + 1.2f * r : 0.0f;
			Vec3 vTry = vPos + Vec3(fR * cry_cosf(fA), fR * cry_sinf(fA), 1.2f);
			p3D->CheckPhysicalized(vTry - Vec3(2, 2, 2), vTry + Vec3(2, 2, 2));
			if (!pWorld->RayWorldIntersection(vectorf(vTry), vectorf(Vec3(0, 0, -5.0f)), kCoopGround, rwi_stop_at_pierceable, &hit, 1))
				continue;
			Vec3 vFloor(hit.pt.x, hit.pt.y, hit.pt.z);
			if (hit.n.z < 0.7f)
				continue;
			if (!p3D->GetVisAreaFromPos(vFloor + Vec3(0, 0, 1.0f)) && vFloor.z < p3D->GetTerrainElevation(vFloor.x, vFloor.y) - 0.5f)
				continue;
			if (pWorld->RayWorldIntersection(vectorf(vFloor + Vec3(0, 0, 0.1f)), vectorf(Vec3(0, 0, 1.9f)), kCoopGround, rwi_stop_at_pierceable, &hit, 1))
				continue;
			bool bRoom = true;
			for (int k = 0; k < 8 && bRoom; k++)
			{
				float fK = DEG2RAD(45.0f * k);
				bRoom = !pWorld->RayWorldIntersection(vectorf(vFloor + Vec3(0, 0, 0.9f)), vectorf(Vec3(0.5f * cry_cosf(fK), 0.5f * cry_sinf(fK), 0)),
					kCoopGround, rwi_stop_at_pierceable, &hit, 1);
			}
			if (!bRoom)
				continue;
			vOut = vFloor + Vec3(0, 0, 0.1f);
			return true;
		}
	}
	return false;
}

// A long jump (a level's own move, BACK, T, a load, a tester warp) can end where the
// engine has not made the rooms solid yet. The player is kept at the place until
// there is ground under them, for 2 s at most; with no ground at all they go to the
// nearest floor (b204, Fort: a warp 7 m beside the tunnel fell out of the level).
void CCoopManager::UpdateHold()
{
	static Vec3 s_vLast[COOP_MAX_PLAYERS], s_vHold[COOP_MAX_PLAYERS];
	static float s_fHeld[COOP_MAX_PLAYERS];
	static int s_nLastLevel[COOP_MAX_PLAYERS] = { -1, -1, -1, -1 };
	static EntityId s_idLast[COOP_MAX_PLAYERS];
	ISystem *pSystem = m_pGame->GetSystem();
	I3DEngine *p3D = pSystem->GetI3DEngine();
	IPhysicalWorld *pWorld = pSystem->GetIPhysicalWorld();
	if (!p3D || !pWorld)
		return;
	float fFrame = pSystem->GetITimer()->GetFrameTime();
	bool bCut = IsCutscene();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &p = m_players[i];
		EntityId id = i == 0 ? GetP1Id() : p.id;
		CPlayer *pMe = (p.bActive && IsCoopOn()) ? GetPlayer(id) : 0;
		if (!pMe || !pMe->GetEntity() || !pMe->IsAlive() || p.bDowned || p.idRide || pMe->m_pVehicle)
		{
			m_bHeld[i] = false;
			s_nLastLevel[i] = -1;
			continue;
		}
		IEntity *pEnt = pMe->GetEntity();
		Vec3 vPos = pEnt->GetPos();
		bool bJump = s_nLastLevel[i] == m_nLevelCounter && s_idLast[i] == id && (vPos - s_vLast[i]).len2() > 12.0f * 12.0f;
		s_vLast[i] = vPos;
		s_nLastLevel[i] = m_nLevelCounter;
		s_idLast[i] = id;
		if (bCut)
		{
			m_bHeld[i] = false;
			continue;
		}
		if (bJump)
		{
			m_bHeld[i] = true;
			s_vHold[i] = vPos;
			s_fHeld[i] = 0;
		}
		if (!m_bHeld[i])
			continue;
		Vec3 vAt = s_vHold[i];
		p3D->CheckPhysicalized(vAt - Vec3(2, 2, 2), vAt + Vec3(2, 2, 2));
		ray_hit hit;
		float fDown = 1e6f;
		if (pWorld->RayWorldIntersection(vectorf(vAt + Vec3(0, 0, 0.5f)), vectorf(Vec3(0, 0, -200.0f)), kCoopGround, rwi_stop_at_pierceable, &hit, 1, pEnt->GetPhysics()))
			fDown = vAt.z - hit.pt.z;
		// Ground right below, or in the water: go. Ground further down (a place in the
		// air): a moment longer, a floor may still come in between.
		if (fDown < 1.0f || vAt.z < p3D->GetWaterLevel(&vAt) || (fDown < 200.0f && s_fHeld[i] > 0.4f))
		{
			if (s_fHeld[i] > 0.1f)
				CoopTrack("P%d kept in place for %.1f s after a long jump, ground %.1f m below", i + 1, s_fHeld[i], fDown);
			m_bHeld[i] = false;
			continue;
		}
		s_fHeld[i] += fFrame;
		if (s_fHeld[i] < 2.0f)
		{
			pEnt->SetPos(vAt);
			CoopStopFall(pEnt);
			s_vLast[i] = vAt;
			continue;
		}
		m_bHeld[i] = false;
		Vec3 vFloor;
		if (FindFloorNear(vAt, i, vFloor))
		{
			pEnt->SetPos(vFloor);
			CoopStopFall(pEnt);
			s_vLast[i] = vFloor;
			CoopTrack("P%d landed at %.1f %.1f %.1f with no ground at all: moved to the nearest floor %.1f %.1f %.1f", i + 1,
				vAt.x, vAt.y, vAt.z, vFloor.x, vFloor.y, vFloor.z);
		}
		else
			CoopTrack("P%d landed at %.1f %.1f %.1f with no ground at all, and none within 12 m", i + 1, vAt.x, vAt.y, vAt.z);
	}
}

// The engine makes rooms and sectors solid only near a camera that is drawn, and
// a view can be left out for a while (one full view while the window has no
// focus, a cutscene). So it is asked for around every player. A player who is
// below the terrain with nothing at all under them (out through a wall, a bad
// place) would fall for ever: after 1.2 s they are put back.
void CCoopManager::UpdateFloors()
{
	static float s_fNext = 0;
	static float s_fVoid[COOP_MAX_PLAYERS];
	static int s_nSolidLevel[COOP_MAX_PLAYERS] = { -1, -1, -1, -1 };
	static Vec3 s_vSolid[COOP_MAX_PLAYERS];
	ISystem *pSystem = m_pGame->GetSystem();
	I3DEngine *p3D = pSystem->GetI3DEngine();
	IPhysicalWorld *pWorld = pSystem->GetIPhysicalWorld();
	if (!p3D || !pWorld || !IsCoopOn())
		return;
	// (with the split views on, the engine does it for every player's camera itself)
	for (int i = 0; i < COOP_MAX_PLAYERS && !IsSplitActive(); i++)
	{
		IEntity *pEnt = m_players[i].bActive ? GetEntity(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		if (pEnt)
			p3D->CheckPhysicalized(pEnt->GetPos() - Vec3(2, 2, 2), pEnt->GetPos() + Vec3(2, 2, 2));
	}
	float fNow = Now();
	if (fNow < s_fNext && s_fNext < fNow + 1.0f)
		return;   // (the clock restarts with a level)
	s_fNext = fNow + 0.2f;
	const int kGround = kCoopGround;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &p = m_players[i];
		CPlayer *pMe = p.bActive ? GetPlayer(i == 0 ? GetP1Id() : p.id) : 0;
		if (!pMe || !pMe->GetEntity() || !pMe->IsAlive() || p.bDowned || p.idRide || pMe->m_pVehicle || m_bHeld[i] || IsCutscene())
		{
			s_fVoid[i] = 0;
			continue;
		}
		IEntity *pEnt = pMe->GetEntity();
		Vec3 vPos = pEnt->GetPos();
		ray_hit hit;
		if (pWorld->RayWorldIntersection(vectorf(vPos + Vec3(0, 0, 0.5f)), vectorf(Vec3(0, 0, -2000.0f)), kGround, rwi_stop_at_pierceable, &hit, 1, pEnt->GetPhysics()))
		{
			s_fVoid[i] = 0;
			if (vPos.z - hit.pt.z < 0.3f)
			{
				s_vSolid[i] = vPos;
				s_nSolidLevel[i] = m_nLevelCounter;
			}
			continue;
		}
		if (vPos.z > p3D->GetTerrainElevation(vPos.x, vPos.y) - 1.0f)
		{
			s_fVoid[i] = 0;
			continue;
		}
		s_fVoid[i] += 0.2f;
		if (s_fVoid[i] < 1.2f)
			continue;
		s_fVoid[i] = 0;
		// The closest teammate who is up and has ground, on foot if possible.
		int nTo = -1;
		float fBest = 1e9f;
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
		{
			CPlayer *pj = (j != i && m_players[j].bActive && !m_players[j].bDowned && s_fVoid[j] <= 0) ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
			if (!pj || !pj->GetEntity() || !pj->IsAlive())
				continue;
			// (fallen as well, but not looked at yet this time)
			Vec3 vj = pj->GetEntity()->GetPos();
			bool bRides = pj->m_pVehicle || m_players[j].idRide;
			if (!bRides && !pWorld->RayWorldIntersection(vectorf(vj + Vec3(0, 0, 0.5f)), vectorf(Vec3(0, 0, -2000.0f)), kGround, rwi_stop_at_pierceable, &hit, 1, pj->GetEntity()->GetPhysics()))
				continue;
			float f = (vj - vPos).Length() + (bRides ? 1e5f : 0.0f);
			if (f < fBest)
			{
				fBest = f;
				nTo = j;
			}
		}
		Vec3 vTo;
		if (nTo >= 0)
			PlaceNextTo(pMe, GetEntity(nTo == 0 ? GetP1Id() : m_players[nTo].id), vTo);
		else if (s_nSolidLevel[i] == m_nLevelCounter)
		{
			vTo = s_vSolid[i] + Vec3(0, 0, 0.1f);
			p3D->CheckPhysicalized(vTo - Vec3(2, 2, 2), vTo + Vec3(2, 2, 2));
			pEnt->SetPos(vTo);
		}
		else
			continue;
		CoopStopFall(pEnt);
		if (i == 0)
			m_nP1PosLevel = -1;   // the others stay where they are
		_snprintf(m_szNotice, sizeof(m_szNotice), "%s fell out of the level: put back", PlayerName(i).c_str());
		m_szNotice[sizeof(m_szNotice) - 1] = 0;
		m_fNoticeTime = fNow; m_nNoticeSlot = i;
		CoopTrack("P%d fell out of the level at %.1f %.1f %.1f: put %s P%d at %.1f %.1f %.1f", i + 1, vPos.x, vPos.y, vPos.z,
			nTo >= 0 ? "next to" : "where they last stood,", (nTo >= 0 ? nTo : i) + 1, vTo.x, vTo.y, vTo.z);
	}
}

void CCoopManager::UpdateStory()
{
	CheckDownedMoved(false);
	UpdateTeamPlaces();
	UpdateHold();
	UpdateFloors();
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	int nAny = 0;
	if (!pSS || !CoopGetNumber(pSS, "g_CoopPullBack", nAny) || !nAny)
		return;
	RunScript("g_CoopPullBack = 0;");
	bool bOut[COOP_MAX_PLAYERS];
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		char szVar[32];
		_snprintf(szVar, sizeof(szVar), "g_CoopPullBack%d", i + 1);
		int n = 0;
		bOut[i] = CoopGetNumber(pSS, szVar, n) && n != 0;
		if (bOut[i])
			pSS->SetGlobalValue(szVar, 0);
	}
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *pMe = (bOut[i] && m_players[i].bActive) ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		if (!pMe || !pMe->IsAlive())
			continue;
		// The closest teammate who is up and inside.
		IEntity *pTo = 0;
		int nTo = -1;
		float fBest = 1e9f;
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
		{
			CPlayer *pj = (j != i && !bOut[j] && m_players[j].bActive && !m_players[j].bDowned) ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
			if (!pj || !pj->IsAlive())
				continue;
			float f = (pj->GetEntity()->GetPos() - pMe->GetEntity()->GetPos()).Length();
			if (f < fBest)
			{
				fBest = f;
				pTo = pj->GetEntity();
				nTo = j;
			}
		}
		if (!pTo)
		{
			// Nobody left inside after all: what the level does in single player.
			RunScript("if (_localplayer) then _localplayer.timetodie = 1; _localplayer:SetTimer(100); end");
			return;
		}
		Vec3 vTo;
		PlaceNextTo(pMe, pTo, vTo);
		if (i == 0)
			m_nP1PosLevel = -1;   // the others stay where they are
		_snprintf(m_szNotice, sizeof(m_szNotice), "%s left the area: back to %s", PlayerName(i).c_str(), PlayerName(nTo, true).c_str());
		m_fNoticeTime = Now(); m_nNoticeSlot = -1;
		CoopTrack("P%d was outside the map: put next to P%d at %.1f %.1f %.1f", i + 1, nTo + 1, vTo.x, vTo.y, vTo.z);
	}
}

// ---- A downed player's limp body --------------------------------------------------------------
// The body falls by itself and is never moved: only when it lies and slides away down a slope it is
// put to sleep there. If it fell far (a cliff, Pier b133: 67 m down), the teammates still find and
// revive the player where they went down.
// Never pe_action_reset on a limp body: it turns every joint back to the pose the body was made
// from, i.e. the walking pose at the moment of the hit, and with the "asleep" after it the player
// stood there frozen. And the entity's own position is no measure: it goes down with the hips, so
// an ordinary fall on level ground already counted as "1.3 m down".

// The space the body takes (world). False: there is no limp body.
bool CoopBodyBox(IEntity *pEnt, Vec3 &vMin, Vec3 &vMax)
{
	IPhysicalEntity *pPhys = pEnt ? pEnt->GetPhysics() : 0;
	if (!pPhys || pPhys->GetType() != PE_ARTICULATED)
		return false;
	pe_status_pos sp;
	if (!pPhys->GetStatus(&sp))
		return false;
	vMin = Vec3(sp.pos.x + sp.BBox[0].x, sp.pos.y + sp.BBox[0].y, sp.pos.z + sp.BBox[0].z);
	vMax = Vec3(sp.pos.x + sp.BBox[1].x, sp.pos.y + sp.BBox[1].y, sp.pos.z + sp.BBox[1].z);
	return vMax.z - vMin.z > 0.05f && vMax.z - vMin.z < 5.0f;
}

bool CCoopManager::FloorUnder(const Vec3 &vFrom, float fDepth, IEntity *pSkip, float &fZ, bool bSolid)
{
	IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
	ray_hit hit;
	if (!pWorld || !pWorld->RayWorldIntersection(vectorf(vFrom), vectorf(Vec3(0, 0, -fDepth)), bSolid ? (ent_terrain | ent_static) : kCoopGround, rwi_stop_at_pierceable, &hit, 1, pSkip ? pSkip->GetPhysics() : 0))
		return false;
	fZ = hit.pt.z;
	return true;
}

// Limp, as the game's dead body (MakeDeadbody without the death). bAnew: the character's own
// physics is made first (without it the engine has nothing to go limp).
void CCoopManager::MakeLimp(IEntity *pEnt, bool bAnew)
{
	char szCode[1024];
	_snprintf(szCode, sizeof(szCode),
		"local e = System:GetEntity(%d);"
		"if (e) then "
		" if (%d == 1 and e.PhysParams and e.BulletImpactParams) then "
		"  local m = Game:GetMaterialIDByName(\"mat_flesh\");"
		"  e:CreateLivingEntity(e.PhysParams, m);"
		"  e:PhysicalizeCharacter(e.PhysParams.mass, m, e.BulletImpactParams.stiffness_scale, 0);"
		" end;"
		" e:KillCharacter(0);"
		" if (e.DeadBodyParams) then "
		"  e:SetPhysicParams(PHYSICPARAM_SIMULATION, e.DeadBodyParams);"
		"  e:SetPhysicParams(PHYSICPARAM_ARTICULATED, e.DeadBodyParams);"
		"  e:SetPhysicParams(PHYSICPARAM_BUOYANCY, e.DeadBodyParams);"
		" end;"
		"end;", (int)pEnt->GetId(), bAnew ? 1 : 0);
	szCode[sizeof(szCode) - 1] = 0;
	RunScript(szCode);
}

// How high a limp body's head is over the ground below it. -1: no ground within 3 m (falling, swimming).
// (Not the height of the whole body: one that lies down a steep slope is 1.5 m high, Pier b242.)
float CCoopManager::HeadOverGround(CPlayer *pPlayer)
{
	Vec3 vHead;
	float fZ = 0;
	if (!pPlayer->CoopGetHeadPos(vHead) || !FloorUnder(vHead, 3.25f, pPlayer->GetEntity(), fZ))
		return -1.0f;
	return max(0.0f, vHead.z - 0.25f - fZ);
}

// What a limp body does: its speed, whether it rests, and its pose at the hit (to tell a stiff body
// from a limp one).
struct SBodyWatch
{
	float       fFor;         // the fBodyAt this belongs to
	float       fLookAt;      // time of the last look
	Vec3        vLast;
	float       fSpeed;       // m/s, -1 = not known yet
	int         nStill;       // looks in a row without movement
	bool        bBrake;       // slides lying down: braked
	int         nParts;
	int         id[24];
	quaternionf q[24];        // turned against the first part
};
static SBodyWatch s_bw[COOP_MAX_PLAYERS];

static int CoopBodyPose(IPhysicalEntity *pPhys, int *id, quaternionf *q, int nMax)
{
	int n = 0;
	quaternionf q0;
	for (int k = 0; k < 120 && n < nMax; k++)
	{
		pe_status_pos sp;
		sp.partid = k;            // (by id: an index past the last part is not checked by the engine)
		if (!pPhys->GetStatus(&sp))
			continue;
		if (n == 0)
			q0 = sp.q;
		id[n] = k;
		q[n++] = !q0 * sp.q;
	}
	return n;
}

// Degrees the joints have turned since the hit, on average. A limp body: 20 and more.
static float CoopBodyBent(int nSlot, IPhysicalEntity *pPhys)
{
	const SBodyWatch &w = s_bw[nSlot];
	int id[24], nSame = 0;
	quaternionf q[24];
	int n = CoopBodyPose(pPhys, id, q, 24);
	float fSum = 0;
	for (int i = 1; i < n && i < w.nParts; i++)
		if (id[i] == w.id[i])
		{
			quaternionf d = !w.q[i] * q[i];
			float c = fabsf(d.w);
			fSum += 2.0f * RAD2DEG(cry_acosf(c > 1.0f ? 1.0f : c));
			nSame++;
		}
	return nSame ? fSum / nSame : -1.0f;
}

void CCoopManager::UpdateLimpBody(int nSlot, CPlayer *pPlayer)
{
	SCoopPlayer &p = m_players[nSlot];
	SBodyWatch &w = s_bw[nSlot];
	IEntity *pEnt = pPlayer->GetEntity();
	IPhysicalEntity *pPhys = pEnt->GetPhysics();
	float fAge = Now() - p.fBodyAt;
	Vec3 vMin, vMax;
	if (!CoopBodyBox(pEnt, vMin, vMax))
	{
		if (fAge > 0.2f + 0.7f * p.nBodyFixes && p.nBodyFixes < 4)
		{
			p.nBodyFixes++;
			CoopTrack("P%d body is not limp %.1f s after going down (physics type %d): made limp again (try %d)", nSlot + 1, fAge, pPhys ? (int)pPhys->GetType() : -1, p.nBodyFixes);
			MakeLimp(pEnt, true);
		}
		return;
	}
	Vec3 vMid = (vMin + vMax) * 0.5f;
	if (w.fFor != p.fBodyAt || w.nParts == 0)
	{
		w.fFor = p.fBodyAt;
		w.fLookAt = Now();
		w.vLast = vMid;
		w.fSpeed = -1.0f;
		w.nStill = 0;
		w.bBrake = false;
		w.nParts = CoopBodyPose(pPhys, w.id, w.q, 24);
		return;
	}
	if (Now() - w.fLookAt < 0.25f)
		return;
	w.fSpeed = (vMid - w.vLast).Length() / (Now() - w.fLookAt);
	w.nStill = w.fSpeed < 0.1f ? w.nStill + 1 : 0;
	w.vLast = vMid;
	w.fLookAt = Now();
	if (fAge < 1.0f)
		return;
	if ((p.bFalls || p.bFarOff) && SettleFallen(nSlot, pPlayer, vMin, vMax, w.fSpeed))
		return;
	float fHead = HeadOverGround(pPlayer);
	bool bLies = fHead >= 0 && fHead < 0.7f;
	pe_action_awake aw;
	if (p.bSlideStopped)
	{
		if (bLies)
		{
			aw.bAwake = 0;
			pPhys->Action(&aw);
		}
		else if (fHead > 1.0f)
		{
			// (shot off its place, or held a moment too early: it falls on)
			p.bSlideStopped = false;
			aw.bAwake = 1;
			pPhys->Action(&aw);
		}
		return;
	}
	// Lying, but sliding away down a slope: braked first, so it settles limply on the ground, and
	// held once it hardly moves. (Put to sleep at once, a body still tumbling hung there, b243.)
	// (while somebody revives them: at once, so it does not slide away from under their hands.
	// Not on a lift or a deck: asleep it would not go along)
	float fSolid = 0;
	bool bHold = p.nReviver >= 0 && w.fSpeed > 0.15f && FloorUnder(vMid, 1.5f, pEnt, fSolid, true);
	float dx = vMid.x - p.vDownPos.x, dy = vMid.y - p.vDownPos.y;
	if (bLies && (dx * dx + dy * dy > 1.0f || bHold))
	{
		if (!w.bBrake)
		{
			pe_simulation_params ps;     // (only while it touches something: a fall stays a fall)
			ps.damping = 8.0f;
			pPhys->SetParams(&ps);
			w.bBrake = true;
		}
		else if (w.fSpeed < 0.9f)
		{
			aw.bAwake = 0;
			pPhys->Action(&aw);
			p.bSlideStopped = true;
			CoopTrack("P%d limp body lies %.1f m from where they went down (%.1f m lower): held there", nSlot + 1, sqrtf(dx * dx + dy * dy), p.vDownPos.z - vMin.z);
		}
		return;
	}
	// Still upright and not moving: it never fell. A push wakes it.
	if (fHead > 0.9f && w.nStill >= 2 && p.nBodyFixes < 4)
	{
		p.nBodyFixes++;
		w.nStill = 0;
		CoopTrack("P%d body stands still %.1f s after going down (head %.2f m up, joints turned %.0f degrees): pushed over (try %d)", nSlot + 1, fAge, fHead, CoopBodyBent(nSlot, pPhys), p.nBodyFixes);
		aw.bAwake = 1;
		pPhys->Action(&aw);
		pe_action_set_velocity sv;   // (a limp body takes it as a push)
		float fA = DEG2RAD(pEnt->GetAngles().z + 90.0f * p.nBodyFixes);
		sv.v = vectorf(Vec3(1.5f * cry_cosf(fA), 1.5f * cry_sinf(fA), 0.0f));
		pPhys->Action(&sv);
	}
}

// After a revive the weapon from before is taken out again. That can fail (on a ladder, or the
// weapon is gone): tried again, else any other weapon they carry. Nobody stays empty-handed.
void CCoopManager::CheckRevivedWeapons()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		if (p.fWeaponCheckAt <= 0 || Now() < p.fWeaponCheckAt)
			continue;
		CPlayer *pMe = p.bActive ? GetPlayer(i == 0 ? GetP1Id() : p.id) : 0;
		if (!pMe || p.bDowned || !pMe->IsAlive() || pMe->m_pVehicle || p.idRide || pMe->m_pMountedWeapon)
		{
			p.fWeaponCheckAt = 0;    // (getting out brings their weapon back)
			continue;
		}
		int nHand = pMe->GetSelectedWeaponId();
		if (nHand >= 0 || CountHandWeapons(pMe) == 0 || p.nWeaponTries >= 10)
		{
			CoopTrack("P%d after the revive: weapon %d in hand (before: %d), %d carried, clip %d%s", i + 1, nHand, p.nLastWeapon, CountHandWeapons(pMe),
				(int)pMe->m_stats.ammo_in_clip, nHand < 0 && p.nWeaponTries >= 10 ? ", given up: EMPTY HANDS" : "");
			p.fWeaponCheckAt = 0;
			continue;
		}
		p.fWeaponCheckAt = Now() + 0.6f;
		if (pMe->m_stats.onLadder)
			continue;                // (hands on the ladder)
		int nWant = -1;
		for (int k = 0; k < PLAYER_MAX_WEAPONS; k++)
		{
			int nW = pMe->m_vWeaponSlots[k];
			if (IsHandWeapon(nW) && (nWant < 0 || nW == p.nLastWeapon))
				nWant = nW;
		}
		p.nWeaponTries++;
		CoopTrack("P%d has empty hands after the revive (before: weapon %d): takes out %d (try %d)", i + 1, p.nLastWeapon, nWant, p.nWeaponTries);
		p.nLastWeapon = nWant;
		if (i == 0)
			pMe->SelectWeapon(nWant);
		else
			p.fWeaponRefreshAt = Now();   // in their own turn, as them
	}
}

// Self-test: at rest = held, or no movement at three looks in a row.
bool CCoopManager::BodyRests(int nSlot) const
{
	return m_players[nSlot].bSlideStopped || s_bw[nSlot].nStill >= 3;
}

// Where a downed teammate is shown and looked for: the body, or where they went down if it is
// far from there (down a cliff).
Vec3 CCoopManager::DownedPlace(int nSlot, IEntity *pEnt)
{
	if (m_bGuest)
		return m_players[nSlot].vDownPos;
	const SCoopPlayer &p = m_players[nSlot];
	Vec3 vMin, vMax;
	if (!CoopBodyBox(pEnt, vMin, vMax))
		return pEnt->GetPos();
	Vec3 vAt((vMin.x + vMax.x) * 0.5f, (vMin.y + vMax.y) * 0.5f, vMin.z);
	if (p.bFalls)
		return vAt;
	return (vAt - p.vDownPos).Length() > 4.0f ? p.vDownPos : vAt;
}

// A place beside a teammate who stands: who helps them first.
bool CCoopManager::BesideMate(int nSlot, int nBy, Vec3 &vOut)
{
	for (int k = -1; k < COOP_MAX_PLAYERS; k++)
	{
		int j = k < 0 ? nBy : k;
		CPlayer *pj = (j >= 0 && j != nSlot && m_players[j].bActive && !m_players[j].bDowned && !m_players[j].idRide) ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
		if (!pj || !pj->GetEntity() || !pj->IsAlive() || pj->m_pVehicle || pj->IsSwimming() || IsHighUp(pj))
			continue;
		float fA = DEG2RAD(90.0f * nSlot);
		if (FindFloorNear(pj->GetEntity()->GetPos() + Vec3(1.2f * cry_cosf(fA), 1.2f * cry_sinf(fA), 0), nSlot, vOut))
			return true;
	}
	return false;
}

// Where a downed player stands up: where they went down (they stood there), or on the floor under
// the body if it lies further away and the helper is nearer to it, or the first floor is gone (a lift).
Vec3 CCoopManager::ReviveSpot(int nSlot, IEntity *pEnt, int nBy)
{
	Vec3 vAt = ReviveSpotRaw(nSlot, pEnt, nBy), vFloor;
	float fSurface = 0;
	// Up again without help (checkpoint, cutscene) while the body still falls, or lies where
	// nobody gets to: beside the team at once.
	if ((m_players[nSlot].bFalls || m_players[nSlot].bFarOff) && nBy < 0 && BesideMate(nSlot, nBy, vFloor))
	{
		CoopTrack("P%d fell far from the team: up beside a teammate at %.1f %.1f %.1f", nSlot + 1, vFloor.x, vFloor.y, vFloor.z);
		return vFloor;
	}
	if (OverWater(vAt, pEnt, fSurface))
		return vAt;
	// Too steep to stand (hit while running off the edge, Pier b243: they slid down after the
	// revive), or no floor: the nearest place with room to stand.
	IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
	ray_hit hit;
	bool bFloor = pWorld && pWorld->RayWorldIntersection(vectorf(vAt + Vec3(0, 0, 0.6f)), vectorf(Vec3(0, 0, -1.8f)), kCoopGround, rwi_stop_at_pierceable, &hit, 1, pEnt->GetPhysics());
	if (bFloor && hit.n.z >= 0.7f)
		return vAt;
	const char *szBad = bFloor ? "a slope too steep to stand on" : "no floor";
	bool bFound = FindFloorNear(vAt, nSlot, vFloor);
	const char *szWhere = "up near it";
	float fZ = 0;
	if (!bFound && !bFloor && FloorUnder(vAt + Vec3(0, 0, 0.6f), 300.0f, pEnt, fZ, true))
	{
		// High in the air: the ground or the sea below.
		Vec3 vLow(vAt.x, vAt.y, fZ);
		szWhere = "up below it";
		I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
		fSurface = p3D ? p3D->GetWaterLevel(&vLow) : -1000.0f;
		if (fZ < fSurface - 1.0f)
		{
			vFloor = Vec3(vAt.x, vAt.y, fSurface - 0.4f);
			bFound = true;
		}
		else
			bFound = FindFloorNear(vLow, nSlot, vFloor);
	}
	if (!bFound && BesideMate(nSlot, nBy, vFloor))
	{
		bFound = true;
		szWhere = "up beside a teammate";
	}
	if (bFound)
		CoopTrack("P%d revive place %.1f %.1f %.1f has %s: %s at %.1f %.1f %.1f", nSlot + 1, vAt.x, vAt.y, vAt.z, szBad, szWhere, vFloor.x, vFloor.y, vFloor.z);
	else
		CoopTrack("P%d revive place %.1f %.1f %.1f has %s, and there is no better one", nSlot + 1, vAt.x, vAt.y, vAt.z, szBad);
	return bFound ? vFloor : vAt;
}

Vec3 CCoopManager::ReviveSpotRaw(int nSlot, IEntity *pEnt, int nBy)
{
	const SCoopPlayer &p = m_players[nSlot];
	Vec3 vUp(0, 0, 0.15f), vMin, vMax;
	if (!CoopBodyBox(pEnt, vMin, vMax))
	{
		Vec3 vPos = pEnt->GetPos();
		return ((vPos - p.vDownPos).GetLength() > 2.5f ? p.vDownPos : vPos) + Vec3(0, 0, 0.25f);
	}
	float fZ = 0, fSurface = 0;
	Vec3 vBody((vMin.x + vMax.x) * 0.5f, (vMin.y + vMax.y) * 0.5f, vMin.z);
	bool bFirst = OverWater(p.vDownPos, pEnt, fSurface) || FloorUnder(p.vDownPos + Vec3(0, 0, 0.6f), 1.6f, pEnt, fZ);
	bool bBody = FloorUnder(vBody + Vec3(0, 0, 0.8f), 1.8f, pEnt, fZ);
	if (!bBody)
		return p.vDownPos + vUp;
	vBody.z = fZ;
	if (!bFirst)
		return vBody + vUp;
	if ((vBody - p.vDownPos).Length() < 1.5f)
		return p.vDownPos + vUp;
	IEntity *pBy = nBy >= 0 ? GetEntity(nBy == 0 ? GetP1Id() : m_players[nBy].id) : 0;
	return (pBy && (pBy->GetPos() - vBody).len2() < (pBy->GetPos() - p.vDownPos).len2() ? vBody : p.vDownPos) + vUp;
}

// The downed teammate this player would revive: the one they are reviving, else the one they
// look at, else the nearest. -1 = nobody in reach.
int CCoopManager::PickReviveTarget(int nBy)
{
	const SCoopPlayer &r = m_players[nBy];
	CPlayer *pBy = (r.bActive && !r.bDowned) ? GetPlayer(nBy == 0 ? GetP1Id() : r.id) : 0;
	if (!pBy || !pBy->IsAlive())
		return -1;
	Vec3 vEye = pBy->GetEntity()->GetPos() + Vec3(0, 0, 1.6f);
	RouteEye(nBy, vEye);
	Vec3 vLook = ConvertToRadAngles(pBy->m_vEyeAngles);
	int nBest = -1;
	float fBest = 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &d = m_players[i];
		IEntity *pD = (i != nBy && d.bActive && d.bDowned && !d.bBledOut) ? GetEntity(i == 0 ? GetP1Id() : d.id) : 0;
		if (!pD || !InReviveReach(nBy, pD, d, d.nReviver == nBy))
			continue;
		if (d.nReviver == nBy)
			return i;
		Vec3 vAt = DownedPlace(i, pD) + Vec3(0, 0, 0.3f);
		Vec3 vTo = vAt - vEye;
		float fDist = vTo.Length();
		float fCos = fDist > 0.01f ? (vTo * vLook) / fDist : 1.0f;
		// within 30 degrees of the middle of the view: the closest to it; the others by distance
		float fScore = fCos > 0.866f ? (1.0f - fCos) : 10.0f + fDist;
		if (nBest < 0 || fScore < fBest)
		{
			nBest = i;
			fBest = fScore;
		}
	}
	return nBest;
}

// ---- Self-test "bodies" -----------------------------------------------------------------------
// Every player goes down standing, running, crouched, in a jump and with the body shoved off the
// spot; then all but one at once. Each body must lie, each player must stand again after it.
static Vec3 s_bdHome[COOP_MAX_PLAYERS];
static float s_bdShot[COOP_MAX_PLAYERS];     // their last shot and clip before the test shot
static int s_bdClip[COOP_MAX_PLAYERS];
static const char *s_bdKind[] = { "standing", "running", "crouched", "in a jump", "body shoved away", "all at once" };

void CCoopManager::BodyTestDown(int nSlot)
{
	EntityId id = m_players[nSlot].bActive ? (nSlot == 0 ? GetP1Id() : m_players[nSlot].id) : 0;
	if (!id)
		return;
	char szCode[512];
	_snprintf(szCode, sizeof(szCode), "local p = System:GetEntity(%d); if (p and p.cnt and GameRules and GameRules.ApplyDamage) then"
		" local g = g_CoopGod; g_CoopGod = 0; g_CoopTestHit = 1; GameRules:ApplyDamage(p, p.cnt.health + p.cnt.armor + 10, \"normal\"); g_CoopTestHit = 0; g_CoopGod = g; end", (int)id);
	szCode[sizeof(szCode) - 1] = 0;
	RunScript(szCode);
}

// Returns -2: not yet, ask again in half a second.
// nStep 0: down, 1: shove the body, 2: does it lie (and revive), 3: up again?, 4: back to the start place,
// 5: weapon back and does it fire
int CCoopManager::BodyTestStep(int nStep, int nKind, int nSlot, char *szText, int nText)
{
	SCoopPlayer &p = m_players[nSlot];
	CPlayer *pMe = p.bActive ? GetPlayer(nSlot == 0 ? GetP1Id() : p.id) : 0;
	IEntity *pEnt = pMe ? pMe->GetEntity() : 0;
	const char *szKind = s_bdKind[nKind];
	Vec3 vMin, vMax;
	if (!pEnt)
	{
		_snprintf(szText, nText, "%s: player not there", szKind);
		return 2;
	}
	switch (nStep)
	{
	case 0:
		BodyTestDown(nSlot);
		return -1;
	case 1:
		if (CoopBodyBox(pEnt, vMin, vMax))
		{
			pe_params_pos pp;
			Vec3 vTo = pEnt->GetPos() + Vec3(3.5f, 0, 0.3f);
			pp.pos = vectorf(vTo);
			pEnt->GetPhysics()->SetParams(&pp);
			pEnt->SetPos(vTo);
		}
		return -1;
	case 2:
	{
		if (!p.bDowned)
		{
			_snprintf(szText, nText, "%s: a deadly hit did not put them down (health %d)", szKind, (int)pMe->m_stats.health);
			return 1;
		}
		int nR = 1;
		float fSurface = 0;
		if (!CoopBodyBox(pEnt, vMin, vMax))
			_snprintf(szText, nText, "%s: body not limp (physics type %d)", szKind, pEnt->GetPhysics() ? (int)pEnt->GetPhysics()->GetType() : -1);
		else
		{
			Vec3 vMid = (vMin + vMax) * 0.5f, vHead = vMid;
			bool bWater = OverWater(p.vDownPos, pEnt, fSurface) || OverWater(vMid, pEnt, fSurface);
			// Judged once it rests (12 s at most): on a slope it still falls after 3 s, b243.
			if (!bWater && !BodyRests(nSlot) && Now() - p.fBodyAt < 12.0f)
				return -2;
			float fZ = 0, fHead = -1.0f, fBent = CoopBodyBent(nSlot, pEnt->GetPhysics());
			pMe->CoopGetHeadPos(vHead);
			if (FloorUnder(vHead, 200.0f, pEnt, fZ))
				fHead = max(0.0f, vHead.z - 0.25f - fZ);
			pe_status_pos sp;
			bool bAwake = pEnt->GetPhysics()->GetStatus(&sp) && sp.iSimClass != 1;
			float dx = vMid.x - p.vDownPos.x, dy = vMid.y - p.vDownPos.y;
			const char *szIs = "lies";
			nR = 0;
			if (bWater)
				nR = 2, szIs = "in deep water, not judged";
			else if (!BodyRests(nSlot))
				nR = 2, szIs = "still moves, not judged";
			else if (fHead > 1.0f && fHead < 1.4f && fBent >= 20.0f && p.nBodyFixes >= 2)
				szIs = "limp, leans on something (pushed, it stays there)";
			else if (fHead < 0 || fHead > 1.0f)
				nR = 1, szIs = fBent >= 0 && fBent < 12.0f ? "is STIFF, not fallen" : "is limp but its head HANGS up there";
			_snprintf(szText, nText, "%s: %s after %.1f s, head %.2f m over the ground, joints turned %.0f degrees, %.2f m/s, %s, %.1f m from the spot and %.1f m lower%s, pushed or remade %d times", szKind,
				szIs, Now() - p.fBodyAt, fHead, fBent, s_bw[nSlot].fSpeed, bAwake ? "awake" : "asleep", sqrtf(dx * dx + dy * dy), p.vDownPos.z - vMin.z,
				p.bSlideStopped ? ", held there" : "", p.nBodyFixes);
		}
		ReviveSlot(nSlot, pMe, "self-test");
		return nR;
	}
	case 5:
	{
		// the weapon from before in hand, and it fires
		int nWpn = pMe->GetSelectedWeaponId();
		if (p.nLastWeapon < 0)
		{
			_snprintf(szText, nText, "%s: weapon after the revive: had none before (go where the players have weapons)", szKind);
			return 2;
		}
		if (nWpn != p.nLastWeapon)
		{
			_snprintf(szText, nText, "%s: after the revive weapon %d in hand, before it was %d", szKind, nWpn, p.nLastWeapon);
			return 1;
		}
		if (pMe->IsSwimming())
		{
			_snprintf(szText, nText, "%s: weapon %d back in hand, but in the water (nobody can shoot there)", szKind, nWpn);
			return 2;
		}
		float fShot = pMe->GetWeaponInfo().fireLastShot;
		bool bShot = fShot > s_bdShot[nSlot] || (int)pMe->m_stats.ammo_in_clip < s_bdClip[nSlot];
		_snprintf(szText, nText, "%s: weapon %d back in hand after the revive, %s (clip %d -> %d)", szKind, nWpn, bShot ? "fires" : "does NOT fire", s_bdClip[nSlot], (int)pMe->m_stats.ammo_in_clip);
		return bShot ? 0 : 1;
	}
	case 4:
		// (every fall from the same place: running players ended up in the sea, b242)
		if (nKind == 0)
			s_bdHome[nSlot] = pEnt->GetPos();
		else if (nSlot == 0)
		{
			m_fNoFollowUntil = Now() + 2.0f;
			pEnt->SetPos(s_bdHome[0] + Vec3(0, 0, 0.1f));
		}
		else
		{
			pEnt->SetPos(s_bdHome[nSlot] + Vec3(0, 0, 0.1f));
			CoopNetTellPlace(nSlot);
		}
		// (with an empty gun nobody can fire afterwards: build 351, weapon 18 "clip 0 -> 0"
		// three times, it had been picked up empty two tests before)
		if (IsHandWeapon(pMe->GetSelectedWeaponId()) && pMe->m_stats.ammo_in_clip < 5)
			pMe->m_stats.ammo_in_clip = 5;
		return -1;
	default:
	{
		float fZ = 0, fSurface = 0;
		Vec3 vPos = pEnt->GetPos();
		bool bLiving = pEnt->GetPhysics() && pEnt->GetPhysics()->GetType() == PE_LIVING;
		bool bFloor = FloorUnder(vPos + Vec3(0, 0, 0.6f), 1.4f, pEnt, fZ);
		bool bSwims = OverWater(vPos, pEnt, fSurface);   // (Fort and Pier on b242: they swam, no fault)
		bool bUp = !p.bDowned && pMe->IsAlive() && bLiving && (bFloor || bSwims);
		if (bUp)
		{
			s_bdShot[nSlot] = pMe->GetSelectedWeaponId() >= 0 ? pMe->GetWeaponInfo().fireLastShot : 0;
			s_bdClip[nSlot] = (int)pMe->m_stats.ammo_in_clip;
			return -1;   // (only said when it went wrong)
		}
		float fDeep = FloorUnder(vPos + Vec3(0, 0, 0.6f), 200.0f, pEnt, fZ) ? vPos.z - fZ : -1.0f;
		_snprintf(szText, nText, "%s: after the revive: %s, physics %s, at %.1f %.1f %.1f, ground %.1f m below", szKind, p.bDowned ? "still down" : "up", bLiving ? "living" : "NOT living", vPos.x, vPos.y, vPos.z, fDeep);
		return 1;
	}
	}
}

// ---- Self-test "respawn" ----------------------------------------------------------------------
// The option BLED-OUT RESPAWN: off after DEFAULTS; off = the checkpoint is announced (called off
// here, so the test goes on); on = back next to a teammate after coop_respawn_time seconds.
// Returns as BodyTestStep.
// Steps 16 on: what can happen during the wait (checkpoint, cutscene, option off, several, leaving).
EntityId CoopFetchedEnemy(int nSlot, int &nHealthBefore);   // CoopManager.cpp
bool CoopWayBullet(IPhysicalWorld *pW, const Vec3 &a, const Vec3 &b, IPhysicalEntity *pMe, IEntity *pTarget, char *szWhat, int nWhat);

int CCoopManager::RespawnTestStep(int nStep, int nSlot, char *szText, int nText)
{
	static int s_nWasRestart = -1;
	static float s_fWasBleed = 25.0f, s_fWasTime = 60.0f, s_fStep = 0, s_fOutAt = 0;
	static float s_fShot = 0;
	static int s_nClip = 0, s_nWpn = -1;
	static Vec3 s_vWas;
	static const char *s_szCase = "";
	static int s_nLevel = -1;
	SCoopPlayer &p = m_players[nSlot];
	CPlayer *pMe = p.bActive ? GetPlayer(nSlot == 0 ? GetP1Id() : p.id) : 0;
	if (nStep == 7)
	{
		if (s_nWasRestart >= 0)
		{
			coop_death_restart->Set(s_nWasRestart);
			coop_bleedout_time->Set(s_fWasBleed);
			coop_respawn_time->Set(s_fWasTime);
			CoopTrack("respawn test: settings as before (coop_death_restart %d, coop_bleedout_time %g)", s_nWasRestart, s_fWasBleed);
			s_nWasRestart = -1;
		}
		return -1;
	}
	if (nStep == 0)
	{
		s_nWasRestart = coop_death_restart->GetIVal() ? 1 : 0;
		s_fWasBleed = coop_bleedout_time->GetFVal();
		s_fWasTime = coop_respawn_time->GetFVal();
		s_nLevel = m_nLevelCounter;
		int nDef = RespawnDefault();
		float fTime = coop_respawn_time->GetFVal();
		_snprintf(szText, nText, "DEFAULTS sets the option to %s, the time is %g s, the option is %s now", nDef < 0 ? "? (no co-op screen now)" : (nDef ? "ON" : "off"), fTime, s_nWasRestart ? "off" : "ON");
		return nDef < 0 ? 2 : (nDef == 0 && fTime == 60.0f ? 0 : 1);
	}
	if (nStep >= 24 && nStep <= 26 && nSlot > 0 && p.bRemote)
	{
		// (Leave here throws them out of the host's game and Join puts a player of this PC in
		// their place: build 351. The online case "leaverespawn" does it from their side.)
		_snprintf(szText, nText, "left during the wait and joined again: a player on another PC, see the online cases");
		return nStep == 24 ? 2 : -1;
	}
	if (nStep == 25)
	{
		// (they left in the step before)
		if (nSlot > 0 && !p.bActive && s_nWasRestart >= 0)
			Join(nSlot);
		return -1;
	}
	if (!pMe || !pMe->GetEntity() || s_nWasRestart < 0 || s_nLevel != m_nLevelCounter)
	{
		if (nStep == 26 || nStep >= 16)
		{
			_snprintf(szText, nText, "wait, case %d: %s", nStep - 15, !pMe ? "player not there" : "the level was loaded again meanwhile");
			return 1;
		}
		_snprintf(szText, nText, "step %d: %s", nStep, !pMe ? "player not there" : "the level was loaded again meanwhile");
		return nStep == 2 || nStep == 5 ? 1 : -1;
	}
	float fNow = CoopSeconds();
	switch (nStep)
	{
	case 1:
	case 3:
		coop_death_restart->Set(nStep == 1 ? 1 : 0);
		coop_bleedout_time->Set(3.0f);
		s_fStep = fNow;
		s_fOutAt = 0;
		BodyTestDown(nSlot);
		return -1;
	case 2:
		if (m_fRestartAt <= 0 && fNow - s_fStep < 8.0f)
			return -2;
		_snprintf(szText, nText, "option off: bled out, %s", m_fRestartAt > 0 ? "everyone goes back to the checkpoint" : "but NO restart came");
		{
			bool bOk = m_fRestartAt > 0 && p.bBledOut;
			m_fRestartAt = 0;            // (called off: the test goes on here)
			if (p.bDowned)
				ReviveSlot(nSlot, pMe, "self-test");
			return bOk ? 0 : 1;
		}
	case 4:
		if (p.bDowned && !p.bBledOut && fNow - s_fStep < 8.0f)
			return -2;
		if (p.bBledOut)
			s_fOutAt = fNow - (Now() - p.fDownedTime);
		return -1;
	case 5:
	{
		float fWant = coop_respawn_time->GetFVal();
		if (s_fOutAt > 0 && p.bDowned && fNow - s_fOutAt < fWant + 6.0f)
			return -2;
		if (s_fOutAt <= 0)
			_snprintf(szText, nText, "option on: did not bleed out (%s)", p.bDowned ? "still down" : "up");
		else if (p.bDowned)
			_snprintf(szText, nText, "option on: NOT back %.0f s after bleeding out", fNow - s_fOutAt);
		else
			_snprintf(szText, nText, "option on: back %.1f s after bleeding out (%g s set)", fNow - s_fOutAt, fWant);
		bool bOk = s_fOutAt > 0 && !p.bDowned && fNow - s_fOutAt > fWant - 0.6f && fNow - s_fOutAt < fWant + 1.6f;
		if (p.bDowned)
			ReviveSlot(nSlot, pMe, "self-test");
		return bOk ? 0 : 1;
	}
	case 9:
		s_vWas = pMe->GetEntity()->GetPos();
		s_nWpn = pMe->GetSelectedWeaponId();
		if (pMe->m_stats.ammo_in_clip < 5)
			pMe->m_stats.ammo_in_clip = 5;   // (a gun got for the test may be empty, b360)
		s_nClip = (int)pMe->m_stats.ammo_in_clip;
		s_fShot = s_nWpn >= 0 ? pMe->GetWeaponInfo().fireLastShot : 0;
		return -1;
	case 8:
	{
		int nBefore = -1;
		EntityId idE = CoopFetchedEnemy(nSlot, nBefore);
		CPlayer *pE = idE ? GetPlayer(idE) : 0;
		bool bShot = pMe->GetSelectedWeaponId() >= 0 && (pMe->GetWeaponInfo().fireLastShot > s_fShot || (int)pMe->m_stats.ammo_in_clip < s_nClip);
		int nHurt = pE && nBefore >= 0 ? nBefore - (int)pE->m_stats.health : 0;
		bool bLine = false;
		if (pE && pE->GetEntity())
		{
			Vec3 vGun = ConvertToRadAngles(pMe->m_vEyeAngles);
			bLine = CoopWayBullet(m_pGame->GetSystem()->GetIPhysicalWorld(), pMe->m_vEyePos, pMe->m_vEyePos + vGun * 14.0f, pMe->GetEntity()->GetPhysics(), pE->GetEntity(), 0, 0);
		}
		_snprintf(szText, nText, "after the respawn: weapon %d %s (clip %d -> %d), %s", pMe->GetSelectedWeaponId(), bShot ? "fires" : (pMe->IsSwimming() ? "does not fire: swimming (the game's rule)" : "does NOT fire"), s_nClip, (int)pMe->m_stats.ammo_in_clip,
			!pE ? "no enemy near to hit" : (nBefore < 0 ? "the enemy was dead before the shot" : (nHurt > 0 ? "the enemy is hurt" : (bLine ? "the enemy is NOT hurt" : "the enemy was not in the line of fire"))));
		if (pE && nHurt > 0)
			_snprintf(szText + strlen(szText), nText - strlen(szText), " (%d damage)", nHurt);
		s_vWas = pMe->GetEntity()->GetPos();
		return !bShot ? (pMe->IsSwimming() ? 2 : 1) : (nHurt > 0 ? 0 : (pE && nBefore >= 0 && bLine ? 1 : 2));
	}
	case 10:
	{
		Vec3 d = pMe->GetEntity()->GetPos() - s_vWas;
		float fWay = sqrtf(d.x * d.x + d.y * d.y);
		s_nWpn = pMe->GetSelectedWeaponId();
		bool bSwims = pMe->IsSwimming();
		_snprintf(szText, nText, "after the respawn: %s %.1f m in 0.9 s", bSwims ? "in deep water, swam" : "walked", fWay);
		return fWay > (bSwims ? 0.3f : 1.0f) ? 0 : 1;
	}
	case 11:
		_snprintf(szText, nText, "after the respawn: weapon button: %d -> %d (%d carried)", s_nWpn, pMe->GetSelectedWeaponId(), CountHandWeapons(pMe));
		return CountHandWeapons(pMe) < 2 ? 2 : (pMe->GetSelectedWeaponId() >= 0 && pMe->GetSelectedWeaponId() != s_nWpn ? 0 : 1);
	case 12:
		coop_bleedout_time->Set(30.0f);
		BodyTestDown(nSlot);
		return -1;
	case 13:
		// a teammate next to them, who then holds USE
		for (int j = (nSlot == 0 ? COOP_MAX_PLAYERS - 1 : 0); j >= 0 && j < COOP_MAX_PLAYERS; j += (nSlot == 0 ? -1 : 1))
		{
			CPlayer *pj = (j != nSlot && m_players[j].bActive && !m_players[j].bDowned) ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
			if (!pj || !pj->IsAlive())
				continue;
			if (j == 0)
				m_nP1PosLevel = -1;
			pj->GetEntity()->SetPos(TestSpotBeside(nSlot, pMe->GetEntity()));
			CoopNetTellPlace(j);
			break;
		}
		return -1;
	case 14:
	{
		bool bUp = !p.bDowned && pMe->IsAlive();
		_snprintf(szText, nText, "after the respawn: down once more and %s", bUp ? "revived by a teammate" : (p.bBledOut ? "bled out, NOT revived" : "NOT revived"));
		if (!bUp)
			ReviveSlot(nSlot, pMe, "self-test");
		return bUp ? 0 : 1;
	}
	case 16:      // a checkpoint during the wait
		s_szCase = "checkpoint during the wait";
		s_fOutAt = p.bBledOut ? 1.0f : 0.0f;
		ReviveForSave();
		return -1;
	case 17:      // a cutscene starts and ends
		s_szCase = "cutscene during the wait";
		s_fOutAt = p.bBledOut ? 1.0f : 0.0f;
		OnCutscene(true);
		OnCutscene(false);
		return -1;
	case 18:      // the option is switched off
		s_szCase = "option switched off during the wait";
		s_fOutAt = p.bBledOut ? 1.0f : 0.0f;
		coop_death_restart->Set(1);
		return -1;
	case 20:
		if (s_fStep > 0 && s_szCase[0] == 'o')
		{
			// (3 s later: still waiting, no restart. Then the rest of the wait is cut short.)
			if (m_fRestartAt > 0 || !p.bDowned)
			{
				_snprintf(szText, nText, "%s: %s", s_szCase, m_fRestartAt > 0 ? "everyone is sent back to the checkpoint" : "back too early");
				m_fRestartAt = 0;
				if (p.bDowned)
					ReviveSlot(nSlot, pMe, "self-test");
				return 1;
			}
			coop_respawn_time->Set(5.0f);
			s_fStep = 0;
			s_fShot = fNow;
			return -2;
		}
		if ((p.bDowned || pMe->GetSelectedWeaponId() < 0) && fNow - s_fShot < 12.0f)
			return -2;
		coop_respawn_time->Set(s_fWasTime);
		coop_death_restart->Set(0);
		// (goes on as the others)
	case 19:
	{
		float fNear = 1e9f;
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
		{
			CPlayer *pj = (j != nSlot && m_players[j].bActive) ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
			if (pj && pj->GetEntity())
				fNear = min(fNear, (pj->GetEntity()->GetPos() - pMe->GetEntity()->GetPos()).Length());
		}
		IPhysicalEntity *pPhys = pMe->GetEntity()->GetPhysics();
		bool bLiving = pPhys && pPhys->GetType() == PE_LIVING;
		bool bUp = !p.bDowned && pMe->IsAlive() && m_fRestartAt <= 0;
		_snprintf(szText, nText, "%s: %s, %s body, %.1f m from a teammate, weapon %d in hand%s", s_szCase, bUp ? "back up" : "NOT up", bLiving ? "living" : "LIMP", fNear,
			pMe->GetSelectedWeaponId(), s_fOutAt > 0 ? "" : " (they had not bled out)");
		if (p.bDowned)
			ReviveSlot(nSlot, pMe, "self-test");
		return bUp && bLiving && fNear < 8.0f && pMe->GetSelectedWeaponId() >= 0 && s_fOutAt > 0 ? 0 : 1;
	}
	case 21:      // all but player 1 at once
		coop_bleedout_time->Set(3.0f);
		coop_respawn_time->Set(6.0f);
		coop_death_restart->Set(0);
		s_fStep = fNow;
		for (int j = 1; j < COOP_MAX_PLAYERS; j++)
			if (m_players[j].bActive)
				BodyTestDown(j);
		return -1;
	case 22:
	{
		int nDown = 0;
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
			nDown += m_players[j].bActive && m_players[j].bDowned ? 1 : 0;
		return nDown && fNow - s_fStep < 25.0f ? -2 : -1;
	}
	case 23:
	{
		int nUp = 0, nAll = 0, nArmed = 0;
		float fClose = 1e9f;
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
		{
			CPlayer *pj = m_players[j].bActive ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
			if (!pj)
				continue;
			nAll++;
			nUp += pj->IsAlive() && !m_players[j].bDowned ? 1 : 0;
			nArmed += pj->GetSelectedWeaponId() >= 0 ? 1 : 0;
			for (int i = 0; i < j; i++)
			{
				CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
				if (pi)
					fClose = min(fClose, (pi->GetEntity()->GetPos() - pj->GetEntity()->GetPos()).Length());
			}
			if (m_players[j].bDowned)
				ReviveSlot(j, pj, "self-test");
		}
		coop_respawn_time->Set(s_fWasTime);
		_snprintf(szText, nText, "all but player 1 out at once: %d of %d up again, %d armed, the closest two %.1f m apart", nUp, nAll, nArmed, fClose);
		return nUp == nAll && nArmed == nAll && fClose > 0.4f ? 0 : 1;
	}
	case 24:      // leaves while waiting (step 25: joins again)
		s_szCase = "left during the wait and joined again";
		s_fOutAt = p.bBledOut ? 1.0f : 0.0f;
		Leave(nSlot);
		return -1;
	case 26:
	{
		bool bUp = !p.bDowned && !p.bBledOut && pMe->IsAlive() && m_fRestartAt <= 0;
		_snprintf(szText, nText, "%s: %s, weapon %d in hand", s_szCase, bUp ? "up" : "NOT up", pMe->GetSelectedWeaponId());
		return bUp && pMe->GetSelectedWeaponId() >= 0 ? 0 : 1;
	}
	default:
	{
		float fNear = 1e9f;
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
		{
			CPlayer *pj = (j != nSlot && m_players[j].bActive) ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
			if (pj && pj->GetEntity())
				fNear = min(fNear, (pj->GetEntity()->GetPos() - pMe->GetEntity()->GetPos()).Length());
		}
		int nWpn = pMe->GetSelectedWeaponId();
		bool bWpn = p.nLastWeapon < 0 || nWpn == p.nLastWeapon;
		_snprintf(szText, nText, "option on: %s, %.1f m from a teammate, weapon %d in hand (before: %d), health %d", pMe->IsAlive() && !p.bDowned ? "up" : "NOT up", fNear, nWpn, p.nLastWeapon, (int)pMe->m_stats.health);
		return pMe->IsAlive() && !p.bDowned && fNear < 8.0f && bWpn ? 0 : 1;
	}
	}
}

// ---- Self-test "seats" ------------------------------------------------------------------------
// Bled out (respawn on, 6 s) at a mounted gun, as a rider with player 1 at the wheel, and player 1
// on foot while player 2 drives; with a car and with a boat of the level. nKind: 0 car, 1 boat.
// Returns as BodyTestStep. A step that can't be done skips the rest of its case (s_bSeatsOk).
static bool s_bSeatsOn = false, s_bSeatsOk = false;
static EntityId s_idSeats = 0;
static Vec3 s_vSeatsHome[COOP_MAX_PLAYERS];

void CCoopManager::SeatsEverybodyOut()
{
	for (int i = COOP_MAX_PLAYERS - 1; i >= 0; i--)
	{
		CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		if (!pi || !pi->GetEntity())
			continue;
		if (m_players[i].idRide)
			EndRide(i, pi, "self-test");
		else if (pi->m_pVehicle)
		{
			char szLeave[96];
			_snprintf(szLeave, sizeof(szLeave), "if (Coop_LeaveVehicle) then Coop_LeaveVehicle(%d); end", (int)pi->GetEntity()->GetId());
			RunScript(szLeave);
		}
	}
}

int CCoopManager::SeatsTestStep(int nStep, int nKind, int nSlot, char *szText, int nText)
{
	static int s_nWasRestart = 0, s_nClip = 0, s_nLevel = -1;
	static float s_fWasBleed = 25.0f, s_fWasTime = 60.0f, s_fDown = 0, s_fShot = 0;
	static bool s_bOut = false;
	const char *szKind = nKind ? "boat" : "car";
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	SCoopPlayer &p = m_players[nSlot];
	CPlayer *pMe = p.bActive ? GetPlayer(nSlot == 0 ? GetP1Id() : p.id) : 0;
	IEntity *pEnt = pMe ? pMe->GetEntity() : 0;
	IEntity *pV = s_idSeats ? GetEntity(s_idSeats) : 0;
	char szCode[256];
	if (nStep == 13)
	{
		if (!s_bSeatsOn)
			return -1;
		s_bSeatsOn = false;
		coop_death_restart->Set(s_nWasRestart);
		coop_bleedout_time->Set(s_fWasBleed);
		coop_respawn_time->Set(s_fWasTime);
		if (s_nLevel != m_nLevelCounter)
			return -1;
		SeatsEverybodyOut();
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 2.0f;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			IEntity *pi = m_players[i].bActive ? GetEntity(i == 0 ? GetP1Id() : m_players[i].id) : 0;
			if (pi && !m_players[i].bDowned)
			{
				pi->SetPos(s_vSeatsHome[i]);
				CoopNetTellPlace(i);
			}
		}
		return -1;
	}
	if (nStep == 0)
	{
		s_bSeatsOn = true;
		s_nLevel = m_nLevelCounter;
		s_nWasRestart = coop_death_restart->GetIVal() ? 1 : 0;
		s_fWasBleed = coop_bleedout_time->GetFVal();
		s_fWasTime = coop_respawn_time->GetFVal();
		coop_death_restart->Set(0);
		coop_bleedout_time->Set(3.0f);
		coop_respawn_time->Set(6.0f);
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (IEntity *pi = m_players[i].bActive ? GetEntity(i == 0 ? GetP1Id() : m_players[i].id) : 0)
				s_vSeatsHome[i] = pi->GetPos();
		return -1;
	}
	if (nStep == 10)
	{
		// (also after a case that went wrong: b262 left them seated, and the next case
		// said "the driver did not get in")
		SeatsEverybodyOut();
		return -1;
	}
	if (s_bSeatsOn && s_nLevel == m_nLevelCounter)
	{
		// (b262: the settings file, read again in the middle, brought the 25 s and 60 s back)
		coop_death_restart->Set(0);
		coop_bleedout_time->Set(3.0f);
		coop_respawn_time->Set(6.0f);
	}
	if (nKind == 2)
	{
		// (the Buggy's gun seat: its own steps, the settings and the places are shared)
		if (nStep == 1)
		{
			s_bSeatsOk = s_bSeatsOn && s_nLevel == m_nLevelCounter && pEnt;
			if (!s_bSeatsOk)
			{
				_snprintf(szText, nText, "the player is gone or the level was loaded again meanwhile");
				return 1;
			}
		}
		if (!s_bSeatsOk || !s_bSeatsOn || !pEnt || s_nLevel != m_nLevelCounter)
			return -1;
		return GunSeatTestStep(nStep, nSlot, szText, nText);
	}
	if (nStep == 1 || nStep == 5)
	{
		s_bSeatsOk = s_bSeatsOn && s_nLevel == m_nLevelCounter && pEnt;
		if (!s_bSeatsOk)
		{
			_snprintf(szText, nText, "the player is gone or the level was loaded again meanwhile");
			return 1;
		}
	}
	if (!s_bSeatsOk || !s_bSeatsOn || !pEnt || s_nLevel != m_nLevelCounter)
		return -1;
	float fNow = CoopSeconds();
	switch (nStep)
	{
	case 1:      // at a mounted gun
	{
		_snprintf(szCode, sizeof(szCode), "Coop_TestGunOn(%d);", (int)pEnt->GetId());
		RunScript(szCode);
		int nR = -1;
		const char *sz = 0;
		CoopGetNumber(pSS, "g_CoopTR", nR);
		pSS->GetGlobalValue("g_CoopTRText", sz);
		s_bSeatsOk = nR == 0 && pMe->m_pMountedWeapon;
		if (s_bSeatsOk)
			return -1;
		_snprintf(szText, nText, "mounted gun: %s", nR == 0 ? "the gun took them but the game does not know it" : (sz ? sz : "?"));
		return nR == 2 ? 2 : 1;
	}
	case 2:      // down
		s_bOut = false;
		s_fDown = fNow;
		BodyTestDown(nSlot);
		return -1;
	case 3:      // wait: bled out, back
		s_bOut = s_bOut || p.bBledOut;
		if (p.bDowned && fNow - s_fDown < 25.0f)
			return -2;
		if (p.bDowned || !s_bOut)
		{
			_snprintf(szText, nText, "%s after bleeding out: %s", nSlot ? "back" : "back while a teammate drives", !p.bDowned ? "they did not bleed out" : (p.bBledOut ? "NOT back after 25 s" : "still not bled out after 25 s (the test's settings were changed)"));
			if (p.bDowned)
				ReviveSlot(nSlot, pMe, "self-test");
			s_bSeatsOk = false;
			return 1;
		}
		return -1;
	case 4:      // the gun
	{
		float fNear = 1e6f;
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
			if (IEntity *pj = (j != nSlot && m_players[j].bActive) ? GetEntity(j == 0 ? GetP1Id() : m_players[j].id) : 0)
				fNear = min(fNear, (pj->GetPos() - pEnt->GetPos()).Length());
		RunScript("Coop_TestGunFree();");
		int nR = -1;
		CoopGetNumber(pSS, "g_CoopTR", nR);
		int nW = pMe->GetSelectedWeaponId();
		// (back in a teammate's vehicle: hands free, the weapon is kept for getting out)
		if (p.idRide)
			nW = p.nRideWeapon;
		_snprintf(szText, nText, "bled out at a mounted gun: back, %s the gun, the gun is %s, %.1f m from a teammate, weapon %d %s", pMe->m_pMountedWeapon ? "STILL HELD by" : "off",
			nR == 0 ? "free" : "NOT free", fNear, nW, p.idRide ? "kept while riding" : "in hand");
		return !pMe->m_pMountedWeapon && nR == 0 && fNear < 8.0f && IsHandWeapon(nW) ? 0 : 1;
	}
	case 5:      // everyone beside the vehicle
	{
		pSS->SetGlobalValue("g_CoopTestVeh", 0);
		_snprintf(szCode, sizeof(szCode), "Coop_TestVehicle(%d, %d);", (int)GetP1Id(), nKind);
		RunScript(szCode);
		int nId = 0;
		CoopGetNumber(pSS, "g_CoopTestVeh", nId);
		s_idSeats = (EntityId)nId;
		pV = nId > 0 ? GetEntity(s_idSeats) : 0;
		if (!pV)
		{
			s_bSeatsOk = false;
			_snprintf(szText, nText, "no free %s in this level now", szKind);
			return 2;
		}
		Vec3 vV = pV->GetPos();
		CoopTrack("seats test: %s '%s' at %.1f %.1f %.1f", szKind, pV->GetName(), vV.x, vV.y, vV.z);
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 3.0f;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			IEntity *pi = m_players[i].bActive ? GetEntity(i == 0 ? GetP1Id() : m_players[i].id) : 0;
			if (!pi || m_players[i].bDowned)
				continue;
			Vec3 vTo;
			if (FindFreeSpot(pV, pi, i & 1 ? 90.0f : -90.0f, i < 2 ? 2.6f : 4.0f, vTo) < 0)
			{
				float fA = (float)i * gf_PI * 0.5f;
				vTo = vV + Vec3(3.5f * cry_cosf(fA), 3.5f * cry_sinf(fA), 1.0f);
			}
			pi->SetPos(vTo);
			CoopNetTellPlace(i);
		}
		return -1;
	}
	case 6:      // the driver
		if (!pV)
			return -1;
		_snprintf(szCode, sizeof(szCode), "Coop_TestDrive(%d, %d);", (int)s_idSeats, (int)pEnt->GetId());
		RunScript(szCode);
		return -1;
	case 7:      // the others (player 1 stays on foot: the case is about them)
		for (int i = 1; i < COOP_MAX_PLAYERS && pV; i++)
			if (CPlayer *pi = (i != nSlot && m_players[i].bActive) ? GetPlayer(m_players[i].id) : 0)
				StartRide(i, pi, pV, "self-test");
		return -1;
	case 8:
	{
		string szWho;
		bool bDriver = pV && pMe->m_pVehicle && pMe->m_pVehicle->GetEntity() == pV;
		bool bAll = bDriver;
		for (int i = 1; i < COOP_MAX_PLAYERS && pV; i++)
		{
			CPlayer *pi = (i != nSlot && m_players[i].bActive) ? GetPlayer(m_players[i].id) : 0;
			if (!pi)
				continue;
			bool bIn = m_players[i].idRide == s_idSeats || (pi->m_pVehicle && pi->m_pVehicle->GetEntity() == pV);
			bAll = bAll && bIn;
			if (!bIn)
			{
				char sz[16];
				_snprintf(sz, sizeof(sz), " P%d", i + 1);
				szWho += sz;
			}
		}
		s_bSeatsOk = bAll;
		_snprintf(szText, nText, "%s: %s%s%s", szKind, bDriver ? "P1/P2 drives" : "the driver did NOT get in", szWho.empty() ? ", the others are aboard" : ", not aboard:", szWho.c_str());
		if (!bAll)
			SeatsEverybodyOut();
		return bAll ? 0 : 1;
	}
	case 9:      // back
	{
		bool bIn = p.idRide == s_idSeats || (pMe->m_pVehicle && pV && pMe->m_pVehicle->GetEntity() == pV);
		float fFar = pV ? (pV->GetPos() - pEnt->GetPos()).Length() : 1e6f;
		if (nSlot > 0)
			_snprintf(szText, nText, "bled out with the team in a %s: back %s", szKind, bIn ? "in a seat" : "but NOT aboard");
		else
			_snprintf(szText, nText, "player 1 bled out while player 2 drives a %s: back %s, %.1f m from its centre%s", szKind, bIn ? "in a seat" : "beside it", fFar, pMe->IsSwimming() ? ", swimming" : "");
		return pMe->IsAlive() && !p.bDowned && fFar < 10.0f && (bIn || nSlot == 0) ? 0 : 1;
	}
	case 11:
		s_fShot = pMe->GetSelectedWeaponId() >= 0 ? pMe->GetWeaponInfo().fireLastShot : 0;
		s_nClip = (int)pMe->m_stats.ammo_in_clip;
		return -1;
	case 12:
	{
		int nW = pMe->GetSelectedWeaponId();
		bool bShot = nW >= 0 && (pMe->GetWeaponInfo().fireLastShot > s_fShot || (int)pMe->m_stats.ammo_in_clip < s_nClip);
		bool bSwims = pMe->IsSwimming();
		_snprintf(szText, nText, "out of the %s after that: weapon %d in hand, %s", szKind, nW, bShot ? "fires" : (bSwims ? "does not fire: swimming (the game's rule)" : "does NOT fire"));
		return !IsHandWeapon(nW) ? 1 : (bShot ? 0 : (bSwims ? 2 : 1));
	}
	}
	return -1;
}

static Vec3 GunVehicleToWorld(IEntity *pVehicle, const Vec3 &vLocal)
{
	Matrix44 mat = Matrix44::CreateRotationZYX(-pVehicle->GetAngles() * gf_DEGTORAD);
	return pVehicle->GetPos() + mat.TransformPointOLD(vLocal);
}

// ---- Self-test "gunseat" ----------------------------------------------------------------------
int CCoopManager::GunSeatGunner(IEntity *pV)
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		if (pi && pV && pi->m_pVehicle && pi->m_pVehicle->GetEntity() == pV && pi->m_stats.inVehicleState == CPlayer::PVS_GUNNER)
			return i;
	}
	return -1;
}

static bool GunShot(CPlayer *pPl, float fLast, int nClip)
{
	return pPl && pPl->GetSelectedWeaponId() >= 0 && (pPl->GetWeaponInfo().fireLastShot > fLast || (int)pPl->m_stats.ammo_in_clip < nClip);
}

// Steps: 1 everyone beside a free Buggy, 2 player 1 drives, 3 the others get in, 4 who sits where,
// 5 baseline, 6 the driver's fire, 7 at the gun, 8 baseline, 9 the fire of both, 12 down at the gun,
// 14 back from the gun, 15 free gun and revive.
int CCoopManager::GunSeatTestStep(int nStep, int nSlot, char *szText, int nText)
{
	static float s_fLast[COOP_MAX_PLAYERS];
	static int s_nClip[COOP_MAX_PLAYERS], s_nPic = 0;
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	SCoopPlayer &p = m_players[nSlot];
	CPlayer *pMe = p.bActive ? GetPlayer(nSlot == 0 ? GetP1Id() : p.id) : 0;
	CPlayer *pP1 = GetPlayer(GetP1Id());
	IEntity *pEnt = pMe ? pMe->GetEntity() : 0;
	IEntity *pV = s_idSeats ? GetEntity(s_idSeats) : 0;
	char szCode[256];
	int nActive = 0;
	for (int j = 0; j < COOP_MAX_PLAYERS; j++)
		if (m_players[j].bActive)
			nActive++;
	if (!pMe || !pEnt || !pP1)
		return -1;
	if (nStep != 1 && !pV)
		return -1;
	switch (nStep)
	{
	case 1:
	{
		pSS->SetGlobalValue("g_CoopTestVeh", 0);
		_snprintf(szCode, sizeof(szCode), "Coop_TestBuggy(%d);", (int)GetP1Id());
		RunScript(szCode);
		int nId = 0;
		CoopGetNumber(pSS, "g_CoopTestVeh", nId);
		s_idSeats = (EntityId)nId;
		pV = nId > 0 ? GetEntity(s_idSeats) : 0;
		if (!pV)
		{
			s_bSeatsOk = false;
			_snprintf(szText, nText, "no free Buggy in this level now (Fort, Boat and Rebellion have one)");
			return 2;
		}
		Vec3 vV = pV->GetPos();
		CoopTrack("gunseat test: Buggy '%s' at %.1f %.1f %.1f, %d players", pV->GetName(), vV.x, vV.y, vV.z, nActive);
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 3.0f;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			IEntity *pi = m_players[i].bActive ? GetEntity(i == 0 ? GetP1Id() : m_players[i].id) : 0;
			if (!pi || m_players[i].bDowned)
				continue;
			Vec3 vTo;
			if (FindFreeSpot(pV, pi, i & 1 ? 90.0f : -90.0f, i < 2 ? 2.6f : 4.0f, vTo) < 0)
			{
				float fA = (float)i * gf_PI * 0.5f;
				vTo = vV + Vec3(3.5f * cry_cosf(fA), 3.5f * cry_sinf(fA), 1.0f);
			}
			pi->SetPos(vTo);
			CoopNetTellPlace(i);
		}
		return -1;
	}
	case 2:
		_snprintf(szCode, sizeof(szCode), "Coop_TestDrive(%d, %d);", (int)s_idSeats, (int)pEnt->GetId());
		RunScript(szCode);
		return -1;
	case 3:
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (CPlayer *pi = m_players[i].bActive ? GetPlayer(m_players[i].id) : 0)
				StartRide(i, pi, pV, "self-test");
		return -1;
	case 4:
	{
		int nG = GunSeatGunner(pV);
		bool bDriver = pP1->m_pVehicle && pP1->m_pVehicle->GetEntity() == pV && pP1->m_stats.inVehicleState == CPlayer::PVS_DRIVER;
		CPlayer *pG = nG >= 0 ? GetPlayer(nG == 0 ? GetP1Id() : m_players[nG].id) : 0;
		bool bWeapon = pG && pG->m_pVehicle && pG->m_pVehicle->GetWeaponUser() == pG;
		bool bDrvNone = pP1->GetSelectedWeaponId() < 0 || !pP1->m_pVehicle || pP1->m_pVehicle->GetWeaponUser() != pP1;
		// (the 4th player aboard is put at the gun, with fewer the driver keeps it)
		bool bOk = bDriver && (nActive >= 4 ? (nG == 3 && bWeapon && bDrvNone) : nG < 0);
		char szGun[48];
		if (nG >= 0)
			_snprintf(szGun, sizeof(szGun), "taken by P%d, %s", nG + 1, bWeapon ? "has the weapon" : "has NO weapon");
		else
			_snprintf(szGun, sizeof(szGun), "free%s", nActive >= 4 ? " (the 4th player should sit there)" : "");
		_snprintf(szText, nText, "%d players, Buggy: driver %s, gun seat %s", nActive, bDriver ? "P1" : "NOBODY", szGun);
		if (!bOk)
			s_bSeatsOk = false;
		{
			char szPic[64];
			_snprintf(szPic, sizeof(szPic), "coop_pic_gunseat-%d-%dplayers.jpg", ++s_nPic, nActive);
			if (IRenderer *pR = m_pGame->GetSystem()->GetIRenderer())
				pR->ScreenShot(szPic);
			CoopTrack("gunseat test: picture %s", szPic);
		}
		return bOk ? 0 : 1;
	}
	case 5:
	case 8:
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0)
			{
				s_fLast[i] = pi->GetSelectedWeaponId() >= 0 ? pi->GetWeaponInfo().fireLastShot : 0;
				s_nClip[i] = (int)pi->m_stats.ammo_in_clip;
			}
		return -1;
	case 6:
	{
		int nG = GunSeatGunner(pV);
		bool bShot = GunShot(pP1, s_fLast[0], s_nClip[0]);
		_snprintf(szText, nText, "the driver holds FIRE with %s at the gun: %s", nG >= 0 ? "a gunner" : "nobody", bShot ? "the gun fires" : "no shot");
		return bShot == (nG < 0) ? 0 : 1;
	}
	case 7:
	{
		int nG = GunSeatGunner(pV);
		CPlayer *pG = nG >= 0 ? GetPlayer(nG == 0 ? GetP1Id() : m_players[nG].id) : 0;
		bool bWeapon = pG && pG->m_pVehicle->GetWeaponUser() == pG && pG->GetSelectedWeaponId() >= 0;
		bool bDrvNone = pP1->GetSelectedWeaponId() < 0 || !pP1->m_pVehicle || pP1->m_pVehicle->GetWeaponUser() != pP1;
		bool bDrvSits = pP1->m_pVehicle && pP1->m_stats.inVehicleState == CPlayer::PVS_DRIVER;
		bool bOk = nG == nSlot && bWeapon && bDrvNone && bDrvSits;
		_snprintf(szText, nText, "P%d at the gun seat: %s, gunner %s the weapon, driver %s, P1 %s the wheel", nSlot + 1, nG == nSlot ? "in it" : "NOT in it",
			bWeapon ? "has" : "has NOT", bDrvNone ? "has no weapon and no crosshair" : "STILL HAS THE WEAPON", bDrvSits ? "keeps" : "LOST");
		{
			char szPic[64];
			_snprintf(szPic, sizeof(szPic), "coop_pic_gunseat-%d-at-the-gun.jpg", ++s_nPic);
			if (IRenderer *pR = m_pGame->GetSystem()->GetIRenderer())
				pR->ScreenShot(szPic);
			CoopTrack("gunseat test: picture %s", szPic);
		}
		if (!bOk)
			s_bSeatsOk = false;
		return bOk ? 0 : 1;
	}
	case 9:
	{
		bool bDrv = GunShot(pP1, s_fLast[0], s_nClip[0]);
		bool bGun = GunShot(pMe, s_fLast[nSlot], s_nClip[nSlot]);
		_snprintf(szText, nText, "both hold FIRE: the gunner %s, the driver %s", bGun ? "fires" : "does NOT fire", bDrv ? "FIRES TOO" : "does not");
		return bGun && !bDrv ? 0 : 1;
	}
	case 11:
	{
		// The look of the seat: 2 poses x 3 heights. Per candidate three calls: seat it and
		// put player 1 beside the Buggy (side picture next), the side picture and player 1
		// in front of it, the front picture. The gunner is player nSlot, the camera player 1.
		static int s_nCall = 0;
		static const float s_dz[3] = { -0.3f, -0.65f, -1.0f };
		int nCand = s_nCall / 3, nPhase = s_nCall % 3;
		int nPose = 1 + nCand / 3;
		float fDZ = s_dz[nCand % 3];
		s_nCall++;
		if (nCand >= 6 || nSlot == 0)
			return nCand >= 6 ? -1 : 2;
		char szPic[96];
		Vec3 vTo;
		if (nPhase == 0)
		{
			RunScript("g_CoopSeatResult = 0;");
			_snprintf(szCode, sizeof(szCode), "Coop_TestGunSit(%d, %d, %d, %.2f);", (int)s_idSeats, (int)pEnt->GetId(), nPose, fDZ);
			RunScript(szCode);
			if (pP1->m_pVehicle && pP1->GetEntity())
			{
				_snprintf(szCode, sizeof(szCode), "if (Coop_LeaveVehicle) then Coop_LeaveVehicle(%d); end", (int)pP1->GetEntity()->GetId());
				RunScript(szCode);
			}
			vTo = GunVehicleToWorld(pV, Vec3(4.0f, -1.0f, 0.4f));
			pP1->GetEntity()->SetPos(vTo);
			CoopNetTellPlace(0);
			TestLookAt(1, pV->GetName());
			CoopTrack("gunseat test: candidate %d, pose %s, height %.2f", nCand, nPose == 2 ? "humvee_gunner_sit" : "buggy_passenger_sit", fDZ);
			return -1;
		}
		_snprintf(szPic, sizeof(szPic), "coop_pic_gunlook-%d-%s-%+.2f-%s.jpg", nCand, nPose == 2 ? "stand" : "sit", fDZ, nPhase == 1 ? "side" : "front");
		if (IRenderer *pR = m_pGame->GetSystem()->GetIRenderer())
			pR->ScreenShot(szPic);
		CoopTrack("gunseat test: picture %s", szPic);
		if (nPhase == 1)
		{
			vTo = GunVehicleToWorld(pV, Vec3(0.0f, 6.0f, 0.4f));
			pP1->GetEntity()->SetPos(vTo);
			CoopNetTellPlace(0);
			TestLookAt(1, pV->GetName());
		}
		_snprintf(szText, nText, "gun seat look %d: %s, height %+.2f, picture %s", nCand, nPose == 2 ? "standing" : "seated", fDZ, szPic);
		return 0;
	}
	case 12:
		BodyTestDown(nSlot);
		return -1;
	case 14:
	{
		bool bGone = GunSeatGunner(pV) != nSlot;
		bool bDrv = pP1->m_pVehicle && pP1->m_pVehicle->GetWeaponUser() == pP1 && pP1->GetSelectedWeaponId() >= 0;
		_snprintf(szText, nText, "P%d changed seats again: %s the gun seat, the driver %s the weapon", nSlot + 1, bGone ? "left" : "STILL in", bDrv ? "has" : "has NOT");
		return bGone && bDrv ? 0 : 1;
	}
	case 15:
	{
		int nG = GunSeatGunner(pV);
		bool bDrv = pP1->m_pVehicle && pP1->m_pVehicle->GetWeaponUser() == pP1 && pP1->GetSelectedWeaponId() >= 0;
		bool bLeft = nG != nSlot;
		bool bOk = bLeft && bDrv;
		_snprintf(szText, nText, "P%d went down at the gun: %s the gun seat, the driver %s the weapon", nSlot + 1, bLeft ? "out of" : "STILL at", bDrv ? "has" : "has NOT");
		if (p.bDowned)
			ReviveSlot(nSlot, pMe, "self-test");
		return bOk ? 0 : 1;
	}
	}
	return -1;
}

// Tester (coop_event=lineup): two pairs face each other 9 m apart near player 1, so each view
// shows two teammates and their markers. (Markers are hidden within 5 m on purpose.)
void CCoopManager::TestLineUp()
{
	IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	IEntity *pP1 = GetEntity(GetP1Id());
	if (!pWorld || !p3D || !pP1 || !IsCoopOn())
		return;
	const int kGround = ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid;
	Vec3 vC = pP1->GetPos();
	for (int nTry = 0; nTry < 24 * 9; nTry++)
	{
		// around where player 1 stands, then in rings of 10 and 20 m
		int nPlace = nTry / 24;
		Vec3 vM = vC;
		if (nPlace > 0)
		{
			float b = (float)(nPlace - 1) * gf_PI * 0.5f, fR = nPlace > 4 ? 20.0f : 10.0f;
			vM = vM + Vec3(fR * cry_cosf(b), fR * cry_sinf(b), 0);
		}
		float a = (float)(nTry % 24) * gf_PI / 12.0f;
		Vec3 vF(cry_cosf(a), cry_sinf(a), 0), vR(-vF.y, vF.x, 0);
		Vec3 vAt[COOP_MAX_PLAYERS];
		bool bOk = true;
		ray_hit hit;
		for (int i = 0; i < COOP_MAX_PLAYERS && bOk; i++)
		{
			vAt[i] = vM + vF * (i < 2 ? 0.0f : 9.0f) + vR * (i & 1 ? 2.0f : 0.0f);
			bOk = pWorld->RayWorldIntersection(vectorf(vAt[i] + Vec3(0, 0, 2.5f)), vectorf(0, 0, -5.0f), kGround, rwi_stop_at_pierceable, &hit, 1, pP1->GetPhysics()) > 0;
			if (bOk)
				vAt[i].z = hit.pt.z + 0.05f;
			bOk = bOk && fabsf(vAt[i].z - vAt[0].z) < 1.2f && vAt[i].z > p3D->GetWaterLevel(&vAt[i]) - 0.2f;
		}
		for (int i = 0; i < 2 && bOk; i++)
			for (int j = 2; j < 4 && bOk; j++)
			{
				Vec3 vEye = vAt[i] + Vec3(0, 0, 1.6f);
				bOk = !pWorld->RayWorldIntersection(vectorf(vEye), vectorf(vAt[j] + Vec3(0, 0, 1.6f) - vEye), kGround, rwi_stop_at_pierceable, &hit, 1, pP1->GetPhysics());
			}
		if (!bOk)
			continue;
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 2.0f;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (IEntity *pi = (m_players[i].bActive && !m_players[i].bDowned) ? GetEntity(i == 0 ? GetP1Id() : m_players[i].id) : 0)
				pi->SetPos(vAt[i]);
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			int j = i < 2 ? i + 2 : i - 2;
			char sz[8];
			_snprintf(sz, sizeof(sz), "P%d", j + 1);
			if (m_players[i].bActive && m_players[j].bActive)
				TestLookAt(i + 1, sz);
		}
		CoopTrack("lineup: P1 and P2 face P3 and P4, 9 m apart, at %.1f %.1f %.1f", vAt[0].x, vAt[0].y, vAt[0].z);
		return;
	}
	CoopTrack("lineup: no open ground within 20 m of player 1");
}

#endif // FC_LOCAL_COOP
