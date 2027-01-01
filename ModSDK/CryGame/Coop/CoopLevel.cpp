//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: the campaign's level scripts made co-op ready.
//
// The Lua patches (CoopLevel.lua, built in as CoopLevelLua.inl) make the
// game's triggers, damage areas, vehicles and enemy behaviours treat players
// 2-4 like player 1, and share key cards, mission objects and explosives.
// Entity classes are patched the moment their script is loaded, before any
// entity of the class starts (the engine keeps each state's functions from
// the moment the entity enters the state).
//
// Gliders: a level with a glider gets one for every player next to it.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopOnline.h"
#include "CoopNetWorld.h"
#include "CoopNetPlayers.h"
#include "Game.h"
#include "XServer.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include <map>
#include <IEntitySystem.h>
#include <IScriptSystem.h>

#include "CoopLevelLua.inl"

// The Lua library, once per script state (a reloaded state has lost it).
static void CoopLevelLibrary(IScriptSystem *pSS)
{
	if (!pSS)
		return;
	int nVersion = 0;
	if (CoopGetNumber(pSS, "Coop_LevelVersion", nVersion) && nVersion == 1)
		return;
	string szAll;
	for (int i = 0; i < sizeof(s_coopLevelLua) / sizeof(s_coopLevelLua[0]); i++)
		szAll += s_coopLevelLua[i];
	pSS->ExecuteBuffer(szAll.c_str(), szAll.size());
	nVersion = 0;
	CoopGetNumber(pSS, "Coop_LevelVersion", nVersion);
	CryLogAlways("[Coop] level script patches %s (%d bytes)", nVersion == 1 ? "loaded" : "FAILED to load", (int)szAll.size());
	CoopTrack("level script patches %s", nVersion == 1 ? "loaded" : "FAILED to load (Lua error, see log.txt)");
}

// Called by the entity class registry right after a class's script ran.
// Patched for single player too: every patch does what the game did when no
// co-op game is running.
void CCoopManager::OnEntityScriptLoaded(const char *szClass)
{
	if (!szClass || !szClass[0])
		return;
	// every class goes to Coop_PatchClass: the Lua side picks the ones it
	// patches by name or by shape (pickups, doors, ...). Classes load once.
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	CoopLevelLibrary(pSS);
	char szCode[128];
	_snprintf(szCode, sizeof(szCode), "if (Coop_PatchClass) then Coop_PatchClass(\"%s\"); end", szClass);
	RunScript(szCode);
	CoopNetWorldClass(szClass);
	CoopNetPlayersClass(szClass);
}

// The game is about to drop this player's weapon (pad or key).
void CCoopManager::OnWeaponDropping(EntityId id, const char *szWeapon)
{
	if (m_bGuest)
		return;
	int nSlot = (id == GetP1Id()) ? 0 : GetSlotOfEntity(id);
	if (!IsCoopOn() || nSlot < 0 || !szWeapon)
		return;
	if (m_players[nSlot].bRemote)
	{
		// (their button is read on their PC: this is the first that is seen of it here)
		m_players[nSlot].nDropPickups = 0;
		CoopTrack("P%d drops %s", nSlot + 1, szWeapon);
	}
	CoopLevelLibrary(m_pGame->GetSystem()->GetIScriptSystem());
	char szCode[192];
	_snprintf(szCode, sizeof(szCode), "if (Coop_DropBegin) then Coop_DropBegin(%d, %d, \"%s\"); end", (int)id, nSlot + 1, szWeapon);
	szCode[sizeof(szCode) - 1] = 0;
	RunScript(szCode);
}

void CCoopManager::UpdateLevelScripts()
{
	if (m_bGuest)
		return;
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	if (!pSS)
		return;
	bool bOn = IsCoopOn() && GetPlayerCount() >= 2;
	static int s_nOn = -1;
	if ((bOn ? 1 : 0) != s_nOn)
	{
		s_nOn = bOn ? 1 : 0;
		CoopLevelLibrary(pSS);
		pSS->SetGlobalValue("g_CoopOn", s_nOn);
		pSS->SetGlobalValue("g_CoopInvReset", 1);
	}
	// Weapon swaps also with one player left in a co-op game.
	{
		static float s_fNextSwap = 0;
		float fNowS = Now();
		if (IsCoopOn() && (fNowS >= s_fNextSwap || fNowS < s_fNextSwap - 5.0f))
		{
			s_fNextSwap = fNowS + 0.25f;
			RunScript("if (Coop_SwapTick) then Coop_SwapTick(); end");
			for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			{
				char szVar[32];
				_snprintf(szVar, sizeof(szVar), "g_CoopSwapHint%d", i + 1);
				const char *szHint = 0;
				if (pSS->GetGlobalValue(szVar, szHint) && szHint && szHint[0])
				{
					m_players[i].szSwapHint = szHint;
					m_players[i].fSwapHintUntil = fNowS + 0.6f;
				}
				else
					m_players[i].szSwapHint = "";
			}
		}
	}
	if (!bOn)
		return;
	float fNow = Now();
	static float s_fNextTick = 0, s_fNextItems = 0;
	if (fNow >= s_fNextTick || fNow < s_fNextTick - 5.0f)
	{
		s_fNextTick = fNow + 1.0f;
		CoopLevelLibrary(pSS);
		pSS->SetGlobalValue("g_CoopOn", 1);
		RunScript("g_CoopEscortBring = 0; g_CoopEscortX = 0; g_CoopEscortY = 0; if (Coop_LevelTick) then Coop_LevelTick(); end");
		int nBring = 0;
		if (CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopEscortBring", nBring) && nBring)
		{
			// (Coop_EscortLost, Coop_LeadStuck: the number is the player to put her next to)
			int nTo = (nBring >= 1 && nBring <= COOP_MAX_PLAYERS) ? nBring - 1 : 0;
			IEntity *pHer = m_pGame->GetSystem()->GetIEntitySystem()->GetEntity("Valerie");
			IEntity *pTo = GetEntity(nTo == 0 ? GetP1Id() : m_players[nTo].id);
			Vec3 v;
			float fDeg = 180.0f, fX = 0, fY = 0;
			IScriptSystem *pS = m_pGame->GetSystem()->GetIScriptSystem();
			// (leading: on the side of the point she walks to)
			if (pTo && CoopGetNumber(pS, "g_CoopEscortX", fX) && CoopGetNumber(pS, "g_CoopEscortY", fY) && (fX != 0 || fY != 0))
				fDeg = CoopAngle180(RAD2DEG(atan2f(fY - pTo->GetPos().y, fX - pTo->GetPos().x)) - pTo->GetAngles().z + 90.0f);
			if (pHer && pTo && FindFreeSpot(pTo, pHer, fDeg, 1.6f, v) >= 0)
			{
				pHer->SetPos(v);
				CoopTrack("Valerie: now at %.1f %.1f %.1f, next to player %d", v.x, v.y, v.z, nTo + 1);
			}
			else
				CoopTrack("Valerie: no free place near player %d", nTo + 1);
		}
		UpdateGliders();
	}
	if (fNow >= s_fNextItems || fNow < s_fNextItems - 5.0f)
	{
		s_fNextItems = fNow + 0.25f;
		RunScript("if (Coop_SyncItems) then Coop_SyncItems(); end; if (Coop_TestAmmo) then Coop_TestAmmo(); end; if (Coop_FpWatch) then Coop_FpWatch(); end; if (Coop_ChargeWatch) then Coop_ChargeWatch(); end");
	}
}

//////////////////////////////////////////////////////////////////////
// Gliders (Pier, Rebellion, Boat...): the level has one where player 1 is
// meant to take off. Each player needs their own, so the missing ones are
// put beside it once per level (a checkpoint brings back the ones it saved,
// and those count).
//////////////////////////////////////////////////////////////////////
struct SParked { Vec3 vPos, vAng; };   // a glider copy: where and how it was put

void CCoopManager::UpdateGliders()
{
	if (!m_pGame->m_pServer)
		return;
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	if (!pES)
		return;
	static std::vector<EntityId> s_seen;   // gliders already looked at in this level
	// No ground for a copy beside the glider (Pier's cliff top): the copies come
	// one at a time on the take-off spot itself, each once the one before left.
	struct SGliderQueue { EntityId idOrig; string szOrig; Vec3 vHome, vAng; int nNext, nLast; };
	static std::vector<SGliderQueue> s_queue;
	static std::map<EntityId, SParked> s_parked;   // our copies, where and how they were put
	static int s_nLevel = -1;
	// (a new game of the same level keeps the level count and can reuse entity
	// ids: the spawn count tells it apart)
	// (the spawn count also changes as players 2-4 spawn right after a start:
	// a change within 3 s of the last one is the same start, not a new game;
	// real time: the game clock restarts at each level or load)
	static int s_nLevelCount = -1;
	static float s_fLevelAt = 0;
	int nLevel = m_nLevelCounter * 100000 + m_nSpawnGen;
	float fReal = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
	if (nLevel != s_nLevel && m_nLevelCounter == s_nLevelCount && fReal >= s_fLevelAt && fReal < s_fLevelAt + 3.0f)
		s_nLevel = nLevel;
	if (nLevel != s_nLevel)
	{
		s_nLevel = nLevel;
		s_nLevelCount = m_nLevelCounter;
		s_fLevelAt = fReal;
		s_seen.clear();
		s_queue.clear();
		s_parked.clear();
	}
	// Our copies stay where they were put until someone flies them (b136: an
	// unused copy slid off Rebellion's cliff on its own, so the last player
	// had none): an empty copy that moved is put back and held still.
	for (std::map<EntityId, SParked>::iterator pk = s_parked.begin(); pk != s_parked.end(); )
	{
		IEntity *pC = pES->GetEntity(pk->first);
		bool bFlown = false;
		for (int j = 0; j < COOP_MAX_PLAYERS && pC && !bFlown; j++)
		{
			CPlayer *pj = m_players[j].bActive ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
			if (pj && pj->m_pVehicle && pj->m_pVehicle->GetEntity() == pC)
				bFlown = true;
		}
		if (!pC || pC->IsGarbage() || bFlown)
		{
			if (pC && bFlown)
				CoopTrack("glider %s: taken by a player, no longer held in place", pC->GetName());
			s_parked.erase(pk++);
			continue;
		}
		// (turned too: on the slope a held copy tipped over, 28-37 degrees, and
		// the game refuses a "flipped" vehicle, b138)
		Vec3 dA = pC->GetAngles() - pk->second.vAng;
		for (int c = 0; c < 3; c++) { dA[c] = CoopAngle180(dA[c]); }
		if ((pC->GetPos() - pk->second.vPos).Length() > 0.2f || fabsf(dA.x) > 5.0f || fabsf(dA.y) > 5.0f)
		{
			pC->SetPos(pk->second.vPos);
			pC->SetAngles(pk->second.vAng);
			IScriptObject *pSOg = pC->GetScriptObject();
			if (pSOg)
				pSOg->SetValue("flipTime", 0);
			// (velocity cleared but not put to sleep: a sleeping glider gets no
			// contact, so player 1's USE never reached it, b137)
			IPhysicalEntity *pPh = pC->GetPhysics();
			if (pPh)
			{
				pe_action_reset ar;
				pPh->Action(&ar);
			}
			static float s_fHoldLog = -100.0f;
			if (Now() - s_fHoldLog > 10.0f)
			{
				s_fHoldLog = Now();
				CoopTrack("glider %s: moved by itself with nobody on it, put back at %.1f %.1f %.1f", pC->GetName(), pk->second.vPos.x, pk->second.vPos.y, pk->second.vPos.z);
			}
		}
		++pk;
	}
	int nPlayers = GetPlayerCount();
	std::vector<IEntity *> gliders;
	IEntityItPtr pIt = pES->GetEntityIterator();
	pIt->MoveFirst();
	IEntity *pE;
	while ((pE = pIt->Next()) != NULL)
		if (!pE->IsGarbage() && stricmp(pE->GetEntityClassName(), "Paraglider") == 0)
			gliders.push_back(pE);
	for (unsigned int g = 0; g < gliders.size(); g++)
	{
		IEntity *pG = gliders[g];
		bool bSeen = false;
		for (unsigned int k = 0; k < s_seen.size() && !bSeen; k++)
			bSeen = s_seen[k] == pG->GetId();
		if (bSeen || strncmp(pG->GetName(), "CoopGlider", 10) == 0)
			continue;
		s_seen.push_back(pG->GetId());
		// Gliders already beside it (ours from a checkpoint, or the level's).
		Vec3 vHome = pG->GetPos();
		int nNear = 0;
		for (unsigned int k = 0; k < gliders.size(); k++)
			if ((gliders[k]->GetPos() - vHome).Length() < 15.0f)
				nNear++;
		if (nNear >= nPlayers)
		{
			CoopTrack("glider %s: %d gliders here for %d players", pG->GetName(), nNear, nPlayers);
			continue;
		}
		Vec3 vAng = pG->GetAngles();
		float fYaw = DEG2RAD(vAng.z);
		Vec3 vFwd(cry_sinf(fYaw), -cry_cosf(fYaw), 0);
		Vec3 vRight(vFwd.y, -vFwd.x, 0);
		// Places beside it, then behind it: only where there is ground at the
		// glider's height (a cliff-top take-off spot: Pier's clones beside the
		// edge fell 125 m in build 113).
		static const float s_side[16] = { 3.5f, -3.5f, 7.0f, -7.0f, 0.0f, 3.5f, -3.5f, 0.0f, 7.0f, -7.0f, 3.5f, -3.5f, 0.0f, 7.0f, -7.0f, 0.0f };
		static const float s_back[16] = { 0.0f, 0.0f, 0.0f, 0.0f, 3.5f, 3.5f, 3.5f, 7.0f, 3.5f, 3.5f, 7.0f, 7.0f, 10.5f, 7.0f, 7.0f, 14.0f };
		IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
		// the ground under the glider itself (its origin is not on the ground)
		float fHomeGround = vHome.z;
		{
			ray_hit hit;
			if (pW && pW->RayWorldIntersection(vectorf(vHome + Vec3(0, 0, 1.0f)), vectorf(Vec3(0, 0, -8.0f)),
				ent_terrain | ent_static, rwi_stop_at_pierceable, &hit, 1, pG->GetPhysics()) > 0)
				fHomeGround = hit.pt.z;
		}
		Vec3 vUsed[3];
		int nUsed = 0, nCand = 0;
		for (int k = 0; nNear < nPlayers && k < 3; k++, nNear++)
		{
			char szName[64];
			_snprintf(szName, sizeof(szName), "CoopGlider_%s_%d", pG->GetName(), k + 1);
			if (m_pGame->m_pServer->m_pISystem->GetEntity(szName))
				continue;
			Vec3 vPos = vHome + vRight * 3.5f * (float)(k + 1);
			bool bGround = false;
			for (; nCand < 16 && !bGround; nCand++)
			{
				Vec3 vTry = vHome + vRight * s_side[nCand] - vFwd * s_back[nCand];
				// ground under the whole glider (centre, wing tips, nose, tail),
				// not just its centre: Pier's copies with their centre on the
				// edge slid off in build 116
				static const float s_px[5] = { 0.0f, 2.5f, -2.5f, 0.0f, 0.0f };
				static const float s_py[5] = { 0.0f, 0.0f, 0.0f, 2.0f, -2.0f };
				bool bAll = pW != 0;
				float fCentre = fHomeGround;
				for (int q = 0; q < 5 && bAll; q++)
				{
					Vec3 vQ = vTry + vRight * s_px[q] + vFwd * s_py[q];
					ray_hit hit;
					if (pW->RayWorldIntersection(vectorf(Vec3(vQ.x, vQ.y, fHomeGround + 2.5f)), vectorf(Vec3(0, 0, -5.0f)),
						ent_terrain | ent_static, rwi_stop_at_pierceable, &hit, 1, pG->GetPhysics()) > 0
						&& fabsf(hit.pt.z - fHomeGround) < (q == 0 ? 1.0f : 1.6f))
					{
						if (q == 0)
							fCentre = hit.pt.z;
					}
					else
						bAll = false;
				}
				if (bAll)
				{
					bool bFar = true;
					for (int u = 0; u < nUsed; u++)
						if ((vUsed[u] - vTry).Length() < 3.0f)
							bFar = false;
					if ((vTry - vHome).Length() < 3.0f)
						bFar = false;
					if (bFar)
					{
						vPos = Vec3(vTry.x, vTry.y, vHome.z + (fCentre - fHomeGround));
						bGround = true;
					}
				}
			}
			if (!bGround)
			{
				// no ground: queued for the take-off spot (UpdateGliderQueue below)
				SGliderQueue q;
				q.idOrig = pG->GetId();
				q.szOrig = pG->GetName();
				q.vHome = vHome;
				q.vAng = vAng;
				q.nNext = k + 1;
				q.nLast = k + 1 + (nPlayers - nNear) - 1;
				if (q.nLast > 3) q.nLast = 3;
				s_queue.push_back(q);
				CoopTrack("glider %s: no room beside it for %d more: they come one at a time on its spot, as each takes off", pG->GetName(), q.nLast - q.nNext + 1);
				break;
			}
			if (nUsed < 3)
				vUsed[nUsed++] = vPos;
			CEntityDesc ed;
			ed.ClassId = pG->GetClassId();
			ed.className = pG->GetEntityClassName();
			ed.name = szName;
			ed.pos = vPos;
			ed.angles = vAng;
			IEntity *pNew = m_pGame->m_pServer->m_pISystem->SpawnEntity(ed);
			if (pNew)
				{ SParked sp; sp.vPos = pNew->GetPos(); sp.vAng = pNew->GetAngles(); s_parked[pNew->GetId()] = sp; }
			CoopTrack("glider %s: added %s for another player at %.1f %.1f %.1f (%s%s)", pG->GetName(), szName,
				ed.pos.x, ed.pos.y, ed.pos.z, pNew ? "ok" : "FAILED", bGround ? "" : ", no ground found beside it");
		}
	}
	// Queued copies: the next one appears on the take-off spot once no glider
	// is within 4 m of it (the one there took off).
	for (unsigned int qi = 0; qi < s_queue.size(); qi++)
	{
		SGliderQueue &q = s_queue[qi];
		if (q.nNext > q.nLast)
			continue;
		bool bBusy = false;
		for (unsigned int g = 0; g < gliders.size() && !bBusy; g++)
			if ((gliders[g]->GetPos() - q.vHome).Length() < 4.0f)
				bBusy = true;
		if (bBusy)
			continue;
		char szName[64];
		_snprintf(szName, sizeof(szName), "CoopGlider_%s_%d", q.szOrig.c_str(), q.nNext);
		q.nNext++;
		if (m_pGame->m_pServer->m_pISystem->GetEntity(szName))
			continue;
		CEntityDesc ed;
		ed.ClassId = 0;
		IEntity *pOrigE = pES->GetEntity(q.idOrig);
		if (!pOrigE)
			continue;
		ed.ClassId = pOrigE->GetClassId();
		ed.className = pOrigE->GetEntityClassName();
		ed.name = szName;
		ed.pos = q.vHome;
		ed.angles = q.vAng;
		IEntity *pNew = m_pGame->m_pServer->m_pISystem->SpawnEntity(ed);
		if (pNew)
			{ SParked sp; sp.vPos = pNew->GetPos(); sp.vAng = pNew->GetAngles(); s_parked[pNew->GetId()] = sp; }
		CoopTrack("glider %s: next copy %s on its take-off spot (%s)", q.szOrig.c_str(), szName, pNew ? "ok" : "FAILED");
	}
}

//////////////////////////////////////////////////////////////////////
// Saving a checkpoint while a player is down would load them with 1 health
// (down, but no longer downed): they are saved as if just revived. Whoever stands
// with less health than a revive gives is saved with that much too: a checkpoint in
// the middle of a fight would bring the team back nearly dead each time. Players
// 2-4 are saved with their own bodies, weapons and ammo.
//////////////////////////////////////////////////////////////////////
int CCoopManager::PrepareSave()
{
	if (!ReviveForSave())
		return -2;
	RouteSaved();
	int nChanged = 0;
	// (player 1 riding along: saved with the weapon they had, it is put away again after)
	if (m_players[0].idRide && m_players[0].nRideWeapon >= 0 && GetPlayer(GetP1Id()))
		GetPlayer(GetP1Id())->SelectWeapon(m_players[0].nRideWeapon, false);
	// (players 2-4 too, also one revived by this checkpoint: they came back from the load with
	// empty hands, or with whatever they had held last before it)
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &p = m_players[i];
		CPlayer *pPlayer = (IsCoopOn() && p.bActive && (p.idRide || p.fWeaponRefreshAt > 0)) ? GetPlayer(p.id) : 0;
		int nWeapon = p.idRide && p.nRideWeapon >= 0 ? p.nRideWeapon : p.nLastWeapon;
		m_bSaveArmed[i] = false;
		if (!pPlayer || nWeapon < 0 || !pPlayer->IsAlive() || pPlayer->m_pVehicle || pPlayer->GetSelectedWeaponId() >= 0)
			continue;
		EntityId idWas = m_pGame->m_pClient->m_wPlayerID;
		SetActiveLocalPlayer(p.id);
		m_bSaveArmed[i] = pPlayer->SelectWeapon(nWeapon);
		SetActiveLocalPlayer(idWas);
	}
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		m_nSaveHealth[i] = -1;
		if (!IsCoopOn() || !m_players[i].bActive || (!m_players[i].bDowned && GetPlayerCount() < 2))
			continue;
		CPlayer *pPlayer = GetPlayer(i == 0 ? GetP1Id() : m_players[i].id);
		if (!pPlayer || (!m_players[i].bDowned && !pPlayer->IsAlive()))
			continue;
		int nOld = pPlayer->m_stats.health;
		int nSafe = (int)(pPlayer->m_stats.maxHealth * kReviveHealthPart);
		if (nSafe < 30)
			nSafe = 30;
		if (nOld < nSafe)
		{
			m_nSaveHealth[i] = nOld;
			pPlayer->m_stats.health = nSafe;
			nChanged++;
		}
		if (m_players[i].bDowned || nOld < nSafe)
			CoopTrack("checkpoint: P%d saved with health %d (was %d%s)", i + 1, (int)pPlayer->m_stats.health, nOld, m_players[i].bDowned ? ", down" : "");
	}
	return nChanged;
}

void CCoopManager::SayNotSaved()
{
	strncpy(m_szNotice, "Checkpoint NOT saved - is the disk full?", sizeof(m_szNotice) - 1);
	m_fNoticeTime = Now() + 6.0f;       // (10 s instead of 4, it must not be missed) m_nNoticeSlot = -1;
}

void CCoopManager::FinishSave(int nChanged)
{
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *pPlayer = nChanged != -2 && m_bSaveArmed[i] ? GetPlayer(m_players[i].id) : 0;
		m_bSaveArmed[i] = false;
		if (!pPlayer || !m_players[i].idRide)
			continue;
		EntityId idWas = m_pGame->m_pClient->m_wPlayerID;
		SetActiveLocalPlayer(m_players[i].id);
		pPlayer->SelectWeapon(-1, false);      // (hands free on a ride)
		SetActiveLocalPlayer(idWas);
	}
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (m_nSaveHealth[i] < 0)
			continue;
		CPlayer *pPlayer = GetPlayer(i == 0 ? GetP1Id() : m_players[i].id);
		if (pPlayer)
			pPlayer->m_stats.health = m_nSaveHealth[i];
		m_nSaveHealth[i] = -1;
	}
}

#endif // FC_LOCAL_COOP
