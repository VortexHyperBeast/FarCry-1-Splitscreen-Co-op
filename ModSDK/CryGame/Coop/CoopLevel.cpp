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
#include "Game.h"
#include "XServer.h"
#include "XPlayer.h"
#include <IEntitySystem.h>
#include <IScriptSystem.h>

#include "CoopLevelLua.inl"

// The Lua library, once per script state (a reloaded state has lost it).
static void CoopLevelLibrary(IScriptSystem *pSS)
{
	if (!pSS)
		return;
	int nVersion = 0;
	if (pSS->GetGlobalValue("Coop_LevelVersion", nVersion) && nVersion == 1)
		return;
	string szAll;
	for (int i = 0; i < sizeof(s_coopLevelLua) / sizeof(s_coopLevelLua[0]); i++)
		szAll += s_coopLevelLua[i];
	pSS->ExecuteBuffer(szAll.c_str(), szAll.size());
	nVersion = 0;
	pSS->GetGlobalValue("Coop_LevelVersion", nVersion);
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
	static const char *s_classes[] =
	{
		"ProximityTrigger", "ProximityKeyTrigger", "SmartProximityTrigger", "AreaTrigger",
		"ImpulseTrigger", "MultipleTrigger", "DamageArea", "ProximityDamage", "Waypoint",
		"MountedWeaponMG", "MountedWeaponMortar", "MountedWeaponVehicle", "Player"
	};
	bool bOurs = false;
	for (int i = 0; i < sizeof(s_classes) / sizeof(s_classes[0]) && !bOurs; i++)
		bOurs = stricmp(szClass, s_classes[i]) == 0;
	if (!bOurs)
		return;
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	CoopLevelLibrary(pSS);
	char szCode[128];
	_snprintf(szCode, sizeof(szCode), "if (Coop_PatchClass) then Coop_PatchClass(\"%s\"); end", szClass);
	RunScript(szCode);
}

void CCoopManager::UpdateLevelScripts()
{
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
	if (!bOn)
		return;
	float fNow = Now();
	static float s_fNextTick = 0, s_fNextItems = 0;
	if (fNow >= s_fNextTick || fNow < s_fNextTick - 5.0f)
	{
		s_fNextTick = fNow + 1.0f;
		CoopLevelLibrary(pSS);
		pSS->SetGlobalValue("g_CoopOn", 1);
		RunScript("if (Coop_LevelTick) then Coop_LevelTick(); end");
		UpdateGliders();
	}
	if (fNow >= s_fNextItems || fNow < s_fNextItems - 5.0f)
	{
		s_fNextItems = fNow + 0.25f;
		RunScript("if (Coop_SyncItems) then Coop_SyncItems(); end");
	}
}

//////////////////////////////////////////////////////////////////////
// Gliders (Pier, Rebellion, Boat...): the level has one where player 1 is
// meant to take off. Each player needs their own, so the missing ones are
// put beside it once per level (a checkpoint brings back the ones it saved,
// and those count).
//////////////////////////////////////////////////////////////////////
void CCoopManager::UpdateGliders()
{
	if (!m_pGame->m_pServer)
		return;
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	if (!pES)
		return;
	static std::vector<EntityId> s_seen;   // gliders already looked at in this level
	static int s_nLevel = -1;
	int nLevel = m_nLevelCounter;
	if (nLevel != s_nLevel)
	{
		s_nLevel = nLevel;
		s_seen.clear();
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
		static const float s_side[3] = { 3.5f, -3.5f, 7.0f };
		for (int k = 0; nNear < nPlayers && k < 3; k++, nNear++)
		{
			char szName[64];
			_snprintf(szName, sizeof(szName), "CoopGlider_%s_%d", pG->GetName(), k + 1);
			if (m_pGame->m_pServer->m_pISystem->GetEntity(szName))
				continue;
			CEntityDesc ed;
			ed.ClassId = pG->GetClassId();
			ed.className = pG->GetEntityClassName();
			ed.name = szName;
			ed.pos = vHome + vRight * s_side[k];
			ed.angles = vAng;
			IEntity *pNew = m_pGame->m_pServer->m_pISystem->SpawnEntity(ed);
			CoopTrack("glider %s: added %s for another player at %.1f %.1f %.1f (%s)", pG->GetName(), szName,
				ed.pos.x, ed.pos.y, ed.pos.z, pNew ? "ok" : "FAILED");
		}
	}
}

//////////////////////////////////////////////////////////////////////
// Saving a checkpoint while player 1 is down would load them with 1 health
// (down, but no longer downed): they are saved as if just revived.
//////////////////////////////////////////////////////////////////////
int CCoopManager::PrepareSave()
{
	if (!IsCoopOn() || !m_players[0].bDowned)
		return -1;
	CPlayer *pP1 = GetPlayer(GetP1Id());
	if (!pP1)
		return -1;
	int nOld = pP1->m_stats.health;
	int nSafe = (int)(pP1->m_stats.maxHealth * 0.35f);
	if (nSafe < 30)
		nSafe = 30;
	if (nOld < nSafe)
		pP1->m_stats.health = nSafe;
	CoopTrack("checkpoint saved while P1 is down: saved with health %d (was %d)", pP1->m_stats.health, nOld);
	return nOld;
}

void CCoopManager::FinishSave(int nOldHealth)
{
	if (nOldHealth < 0)
		return;
	CPlayer *pP1 = GetPlayer(GetP1Id());
	if (pP1)
		pP1->m_stats.health = nOldHealth;
}

#endif // FC_LOCAL_COOP
