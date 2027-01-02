//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, the people. What the game's own network code does
// not send about players, enemies and pickups in a campaign level.
//
// Host to clients (channel eNetPlayers, scripts in CoopNetPlayers.lua):
// - the team: who plays, who is down, bleeding out, being revived, their health;
// - messages of the co-op mode ("Player 2 is back up"), binocular tags;
// - animations and voices the enemies' brains start (their moves are in the snapshots);
// - pickups that were hidden, moved or are gone; a player's pockets; hits.
// A client is a "guest" of the co-op mode: its own player is player 1 of the local
// lists (m_players[0]), whatever number the host gave them; the teammates fill the
// others. NumOf() gives the number everybody knows a player by.
//
// Limp bodies: a downed player's body is limp in every game. Its state cannot be in
// a snapshot meanwhile (another kind of physics), and after a revive only once every
// client has stood it up again: clients say so with their commands (CoopNetGuestState).
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopChat.h"
#include "CoopManager.h"
#include "CoopOnline.h"
#include "CoopNetPlayers.h"
#include "CoopSkin.h"
#include "CoopProfiles.h"
#include "Game.h"
#include "XServer.h"
#include "XServerSlot.h"
#include "XClient.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include "WeaponClass.h"
#include "WeaponSystemEx.h"
#include <IEntitySystem.h>
#include <IScriptSystem.h>
#include <ICryAnimation.h>
#include <ILipSync.h>
#include <IInput.h>
#include <IConsole.h>
#include <ITimer.h>
#include <map>
#include <algorithm>
#include <windows.h>
#include <float.h>
#include "CoopNetPlayersLua.inl"
#include "CoopNetCouch.h"

void CoopTagBy(EntityId id, int nSlot);     // CoopManager.cpp

void CoopTrack(const char *szFormat, ...);
float CoopSeconds();
bool CoopBodyBox(IEntity *pEnt, Vec3 &vMin, Vec3 &vMax);

enum { MSG_TEAM = 1, MSG_NOTICE, MSG_TAGS, MSG_TAGREQ, MSG_TELEPORT, MSG_ANIM, MSG_PICKS, MSG_ME, MSG_FLASH, MSG_STATS };

int g_nCoopInPlayerUpdate = 0;       // > 0: CPlayer::Update runs (its animations follow from the snapshot)

static int s_nScriptRole = 0;

static void PlayersScript(const char *szCode)
{
	CoopNetGame()->GetSystem()->GetIScriptSystem()->ExecuteBuffer(szCode, strlen(szCode));
}

static void WriteText(CStream &stm, const char *sz, int nMax)
{
	int n = min((int)strlen(sz), nMax);
	stm.Write((unsigned char)n);
	if (n)
		stm.WriteBits((BYTE *)sz, n * 8);
}

static bool ReadText(CStream &stm, char *sz, int nMax)      // sz: nMax + 1 bytes
{
	unsigned char n = 0;
	sz[0] = 0;
	if (!stm.Read(n) || n > nMax)
		return false;
	if (n && !stm.ReadBits((BYTE *)sz, n * 8))
		return false;
	sz[n] = 0;
	return true;
}

static CPlayer *PlayerOf(IEntity *pEnt)
{
	CPlayer *pPlayer = 0;
	if (pEnt && !pEnt->IsGarbage() && pEnt->GetContainer())
		pEnt->GetContainer()->QueryContainerInterface(CIT_IPLAYER, (void **)&pPlayer);
	return pPlayer;
}

static IEntity *EntityOf(EntityId id)
{
	return CoopNetGame()->GetSystem()->GetIEntitySystem()->GetEntity(id);
}

//////////////////////////////////////////////////////////////////////
// The scripts' part.
//////////////////////////////////////////////////////////////////////
static void PlayersRole()
{
	int nRole = CoopNetHosting() ? 1 : CoopNetClient() ? 2 : 0;
	if (nRole == 0 && s_nScriptRole == 0)
		return;
	IScriptSystem *pSS = CoopNetGame()->GetSystem()->GetIScriptSystem();
	int nVersion = 0;
	if (!CoopGetNumber(pSS, "Coop_NP_Version", nVersion) || nVersion != 1)
	{
		string szAll;
		for (int i = 0; i < sizeof(s_coopNetPlayersLua) / sizeof(s_coopNetPlayersLua[0]); i++)
			szAll += s_coopNetPlayersLua[i];
		pSS->ExecuteBuffer(szAll.c_str(), szAll.size());
		nVersion = 0;
		CoopGetNumber(pSS, "Coop_NP_Version", nVersion);
		CoopTrack("online: player scripts %s", nVersion == 1 ? "loaded" : "FAILED to load (error, see log.txt)");
		s_nScriptRole = 0;
	}
	if (nRole != s_nScriptRole)
	{
		s_nScriptRole = nRole;
		PlayersScript("if (Coop_NP_Start) then Coop_NP_Start(); end");
	}
}

void CoopNetPlayersClass(const char *szClass)
{
	if (s_nScriptRole == 0 || !szClass)
		return;
	char sz[160];
	_snprintf(sz, sizeof(sz), "if (Coop_NP_PatchClass) then Coop_NP_PatchClass(\"%s\"); end", szClass);
	sz[sizeof(sz) - 1] = 0;
	PlayersScript(sz);
}

//////////////////////////////////////////////////////////////////////
// Host: limp bodies and snapshots.
//////////////////////////////////////////////////////////////////////
struct SNetBody
{
	bool         bOff;          // left out of the snapshots
	bool         bUp;           // stands again here
	unsigned int nUpSeq;        // the team message that says so
	float        fUpAt;
};
static SNetBody s_body[COOP_MAX_PLAYERS];
static unsigned int s_nTeamSeq = 0;                 // host: last one sent; client: last one read
static unsigned int s_nAck[COOP_MAX_PLAYERS];       // host, by player: the last one their PC has read
static BYTE s_nAckLimp[COOP_MAX_PLAYERS];           // ... and the bodies that are still limp there
static bool s_bUseHeld[COOP_MAX_PLAYERS];

void CoopNetGuestState(int nSlot, unsigned int nSeq, BYTE nLimp, bool bUse)
{
	if (nSlot < 0 || nSlot >= COOP_MAX_PLAYERS)
		return;
	s_nAck[nSlot] = nSeq;
	s_nAckLimp[nSlot] = nLimp;
	s_bUseHeld[nSlot] = bUse;
}

// Client: a body gets a weapon that was not loaded yet when the body was made here.
void CoopNetKnowWeapon(CPlayer *pPlayer, int nWeapon)
{
	CXGame *pGame = CoopNetGame();
	CWeaponClass *pWC = pGame && pPlayer->GetEntity() ? pGame->GetWeaponSystemEx()->GetWeaponClassByID(nWeapon) : 0;
	if (!pWC || !g_pCoop)
		return;
	char sz[160];
	_snprintf(sz, sizeof(sz), "if (Coop_NP_KnowWeapon) then Coop_NP_KnowWeapon(\"%s\", %d); end", pWC->GetName().c_str(), (int)pPlayer->GetEntity()->GetId());
	sz[sizeof(sz) - 1] = 0;
	PlayersScript(sz);
}

void CoopNetGuestForget(int nSlot)
{
	CoopNetGuestState(nSlot, 0, 0, false);
}

bool CoopNetUseHeld(int nSlot)
{
	return nSlot > 0 && nSlot < COOP_MAX_PLAYERS && CoopNetSlot(nSlot) && s_bUseHeld[nSlot];
}

// Host: may this body be in the snapshots? (asked for people who are not in them)
bool CCoopManager::NetBodyMaySend(IEntity *pEnt, CPlayer *pPlayer)
{
	if (!pPlayer->IsAlive())
		return false;            // (the game takes the dead out itself)
	int n = GetSlotOfEntity(pEnt->GetId());
	return n < 0 || !s_body[n].bOff;
}

void CCoopManager::NetHostBodies()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		SNetBody &b = s_body[i];
		IEntity *pEnt = p.bActive ? GetEntity(i == 0 ? GetP1Id() : p.id) : 0;
		if (!pEnt)
		{
			b.bOff = false;
			continue;
		}
		if (p.bDowned && p.bRagdoll)
		{
			if (!b.bOff || pEnt->GetNetPresence())
				pEnt->SetNetPresence(false);
			b.bOff = true;
			b.bUp = false;
			continue;
		}
		if (!b.bOff)
			continue;
		if (!b.bUp)
		{
			b.bUp = true;
			b.nUpSeq = s_nTeamSeq + 1;          // (the change is sent below)
			b.fUpAt = CoopSeconds();
			continue;
		}
		bool bAll = true;
		for (int j = 1; j < COOP_MAX_PLAYERS; j++)
			if (CoopNetSlot(j) && (s_nAck[j] < b.nUpSeq || (s_nAckLimp[j] & (1 << i))))
				bAll = false;
		if (!bAll && CoopSeconds() - b.fUpAt < 3.0f)
			continue;
		if (!bAll)
			CoopTrack("net players: P%d stands again, but not every PC said so within 3 s", i + 1);
		b.bOff = false;
		pEnt->SetNetPresence(true);
	}
}

//////////////////////////////////////////////////////////////////////
// The team.
//////////////////////////////////////////////////////////////////////
static const BYTE TF_DOWN = 1, TF_OUT = 2, TF_BACK = 4, TF_LIMP = 8, TF_LIGHT = 16;

void CCoopManager::NetWriteTeam(CStream &stm)
{
	stm.Write((unsigned char)MSG_TEAM);
	stm.Write(s_nTeamSeq);
	stm.Write(coop_bleedout_time->GetFVal());
	stm.Write(coop_respawn_time->GetFVal());
	stm.Write((bool)(m_fRestartAt > 0));
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &p = m_players[i];
		EntityId id = i == 0 ? GetP1Id() : p.id;
		CPlayer *pPlayer = p.bActive ? GetPlayer(id) : 0;
		stm.Write((bool)(pPlayer != 0));
		if (!pPlayer)
			continue;
		stm.Write((unsigned short)id);
		stm.Write((unsigned char)((p.bDowned ? TF_DOWN : 0) | (p.bBledOut ? TF_OUT : 0) | (p.bWaitsBack ? TF_BACK : 0) |
			(p.bDowned && p.bRagdoll ? TF_LIMP : 0) | (pPlayer->m_bLightOn ? TF_LIGHT : 0)));
		stm.Write((short)pPlayer->m_stats.health);
		stm.Write((short)pPlayer->m_stats.armor);
		stm.Write((unsigned short)(p.idRide ? p.idRide : 0));
		stm.Write(Vec3(pPlayer->GetEntity()->GetPos()));
		if (p.bDowned)
		{
			stm.Write(Now() - p.fDownedTime);
			stm.Write(p.fReviveProgress);
			stm.Write(p.vDownPos);
			stm.Write((unsigned char)(p.nReviver + 1));
			stm.Write((unsigned char)(p.nHelperNear + 1));
		}
		stm.Write((unsigned char)(m_nReviveTarget[i] + 1));
	}
}

int CCoopManager::NetSlot(int nHost) const
{
	if (!m_bGuest || nHost < 0)
		return nHost;
	int nMe = CoopNetMySlot();
	if (nMe < 0)
		return nHost;
	return nHost == nMe ? 0 : (nHost == 0 ? nMe : nHost);     // (the way back is the same)
}

int CCoopManager::NumOf(int nSlot) const
{
	return NetSlot(nSlot) + 1;
}

float CCoopManager::BleedTime() const   { return m_bGuest ? m_fNetBleed : coop_bleedout_time->GetFVal(); }
float CCoopManager::RespawnTime() const { return m_bGuest ? m_fNetRespawn : coop_respawn_time->GetFVal(); }

// On a joined PC a teammate's body is moved to the host's place with every news and then pushed out of whatever it
// touches here. Beside a car that stands a hand's breadth elsewhere, that is a place 1.3 m off, for as long as they stand
// there (build 360, "leaveride"). Once they stand still on the host and are off here, their body goes without collisions
// to where they really are, until they move again.
struct SMateBody
{
	EntityId id;
	Vec3 vHost;
	float fSince;
	bool bOff;
	int nLevel;
	SMateBody() : id(0), vHost(0, 0, 0), fSince(0), bOff(false), nLevel(-1) {}
};
static SMateBody s_mateBody[COOP_MAX_PLAYERS];

static void MateCollides(IEntity *pEnt, bool bOn)
{
	IPhysicalEntity *pPhys = pEnt->GetPhysics();
	if (!pPhys || pPhys->GetType() != PE_LIVING)
		return;
	pe_player_dynamics pd;
	pd.bActive = bOn ? 1 : 0;
	pPhys->SetParams(&pd);
}

static void PlaceMate(int l, int nNum, EntityId id, const Vec3 &vHost, bool bFree)
{
	SMateBody &m = s_mateBody[l];
	IEntity *pEnt = CoopNetGame()->GetSystem()->GetIEntitySystem()->GetEntity(id);
	int nLevel = g_pCoop->GetLevelCounter();
	if (m.id != id || m.nLevel != nLevel)
	{
		m = SMateBody();
		m.id = id;
		m.nLevel = nLevel;
		m.vHost = vHost;
		m.fSince = CoopSeconds();
	}
	if (!pEnt || pEnt->IsGarbage() || !bFree || !pEnt->GetPhysics() || pEnt->GetPhysics()->GetType() != PE_LIVING)
	{
		// (a seat and a limp body have their own ways, and give the body its collisions back)
		if (m.bOff && pEnt && !pEnt->IsGarbage() && pEnt->IsHidden())
			MateCollides(pEnt, true);
		m.bOff = false;
		m.fSince = CoopSeconds();
		return;
	}
	if ((vHost - m.vHost).Length() > 0.15f)
	{
		m.vHost = vHost;
		m.fSince = CoopSeconds();
		if (m.bOff)
		{
			m.bOff = false;
			MateCollides(pEnt, true);
		}
		return;
	}
	float fOff = (pEnt->GetPos() - vHost).Length();
	if (!m.bOff && fOff > 0.5f && CoopSeconds() - m.fSince > 0.7f)
	{
		m.bOff = true;
		CoopTrack("net players: P%d stands %.1f m from where they are on the host (%.1f %.1f %.1f), put there", nNum, fOff, vHost.x, vHost.y, vHost.z);
		MateCollides(pEnt, false);
	}
	if (m.bOff && fOff > 0.05f)
		pEnt->SetPos(vHost);
}

void CCoopManager::NetReadTeam(CStream &stm)
{
	unsigned int nSeq = 0;
	bool bRestart = false;
	stm.Read(nSeq);
	stm.Read(m_fNetBleed);
	stm.Read(m_fNetRespawn);
	if (!stm.Read(bRestart) || !m_bGuest || CoopNetMySlot() < 0)
		return;
	m_fRestartAt = bRestart ? 1e9f : 0;
	for (int h = 0; h < COOP_MAX_PLAYERS; h++)
	{
		int l = NetSlot(h);
		SCoopPlayer &p = m_players[l];
		bool bIn = false;
		if (!stm.Read(bIn))
			return;
		if (!bIn)
		{
			if (l > 0)
			{
				if (p.bActive)
					CoopTrack("net players: P%d is not in the game any more", h + 1);
				p.bActive = p.bDowned = p.bBledOut = p.bRagdoll = false;
				p.id = INVALID_WID;
				p.idRide = 0;
			}
			continue;
		}
		unsigned short id = 0, idRide = 0;
		unsigned char f = 0, nBy = 0, nNear = 0, nTarget = 0;
		short nHealth = 0, nArmor = 0;
		Vec3 vPos, vDown(0, 0, 0);
		float fDown = 0, fProgress = 0;
		stm.Read(id);
		stm.Read(f);
		stm.Read(nHealth);
		stm.Read(nArmor);
		stm.Read(idRide);
		stm.Read(vPos);
		if (f & TF_DOWN)
		{
			stm.Read(fDown);
			stm.Read(fProgress);
			stm.Read(vDown);
			stm.Read(nBy);
			stm.Read(nNear);
		}
		if (!stm.Read(nTarget))
			return;
		bool bWasDown = p.bDowned;
		if (l > 0)
		{
			if (!p.bActive || p.id != id)
				CoopTrack("net players: P%d is entity %d", h + 1, (int)id);
			p.id = id;
			if (!CoopNetCouchOf(l))          // (else played here too: UpdateCouch)
			{
				p.nPad = -1;
				p.bRemote = true;
			}
			p.idRide = idRide;
		}
		p.bActive = true;
		p.bDowned = (f & TF_DOWN) != 0;
		p.bBledOut = (f & TF_OUT) != 0;
		p.bWaitsBack = (f & TF_BACK) != 0;
		p.bRagdoll = (f & TF_LIMP) != 0;
		p.fReviveProgress = fProgress;
		p.nReviver = NetSlot((int)nBy - 1);
		p.nHelperNear = NetSlot((int)nNear - 1);
		m_nReviveTarget[l] = NetSlot((int)nTarget - 1);
		p.vDownPos = p.bDowned ? vDown : vPos;
		if (p.bDowned)
			p.fDownedTime = Now() - fDown;
		if (p.bDowned && !bWasDown)
		{
			CoopTrack("net players: P%d is down", h + 1);
			if (l == 0 && GetPlayer(p.id))
				DropViewLayers(GetPlayer(p.id));
			p.bAiming = p.bSprint = p.bBinoc = p.bHeat = false;
			p.fZoom = 1.0f;
		}
		else if (!p.bDowned && bWasDown)
			CoopTrack("net players: P%d is up again, health %d", h + 1, (int)nHealth);
		CPlayer *pPlayer = GetPlayer(l == 0 ? GetP1Id() : (EntityId)id);
		if (pPlayer && pPlayer->IsAlive() && nHealth > 0 && (l > 0 || p.bDowned || bWasDown))
		{
			pPlayer->m_stats.health = nHealth;
			pPlayer->m_stats.armor = nArmor;
		}
		if (pPlayer && l > 0 && p.bRemote && !CoopNetCouchOf(l))
			PlaceMate(l, h + 1, id, vPos, !p.bDowned && !idRide && !pPlayer->GetVehicle() && pPlayer->IsAlive() && !pPlayer->GetEntity()->IsBound() && !pPlayer->GetEntity()->IsHidden());
		if (pPlayer && l > 0 && pPlayer->m_bLightOn != ((f & TF_LIGHT) != 0))
			pPlayer->SwitchFlashLight((f & TF_LIGHT) != 0);
	}
	s_nTeamSeq = nSeq;
	m_bGuestTeam = true;
}

//////////////////////////////////////////////////////////////////////
// Host: every frame, after everybody moved.
//////////////////////////////////////////////////////////////////////
struct SPickState { bool bHidden; Vec3 vPos, vLast; };
typedef std::map<EntityId, SPickState> TPicks;
static TPicks s_picks;
static bool s_bPicksNew = true;                  // first look in this level: nothing to tell, a joiner gets all
static std::map<string, bool> s_pickClass;
static std::vector<EntityId> s_sentTags;
static string s_szSentAlert;
static char s_szSentNotice[128] = "";
static float s_fSentNotice = 0;

static void ResetHost()
{
	s_picks.clear();
	s_bPicksNew = true;
	s_sentTags.clear();
	s_szSentAlert = "";
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		s_body[i].bOff = s_body[i].bUp = false;
		CoopNetGuestForget(i);
	}
}

static bool IsPickup(IEntity *pE)
{
	const char *szClass = pE->GetEntityClassName();
	if (!szClass || !szClass[0])
		return false;
	std::map<string, bool>::iterator it = s_pickClass.find(szClass);
	if (it != s_pickClass.end())
		return it->second;
	char sz[160];
	_snprintf(sz, sizeof(sz), "g_NPIs = 0; if (Coop_NP_IsPick) then Coop_NP_IsPick(\"%s\"); end", szClass);
	sz[sizeof(sz) - 1] = 0;
	PlayersScript(sz);
	int n = 0;
	CoopGetNumber(CoopNetGame()->GetSystem()->GetIScriptSystem(), "g_NPIs", n);
	s_pickClass[szClass] = n != 0;
	return n != 0;
}

struct SPickOut { EntityId id; bool bHidden; Vec3 vPos; string szState; };

static void SendPicks(int nTo, const std::vector<SPickOut> &list, bool bAll)
{
	// (bAll: everything there is; what a client has beyond that is gone)
	size_t n = 0;
	bool bFirst = true;
	do
	{
		size_t nPart = min(list.size() - n, (size_t)30);
		CStream stm;
		stm.Write((unsigned char)MSG_PICKS);
		stm.Write((bool)(bAll && bFirst));
		stm.Write((bool)(bAll && n + nPart >= list.size()));
		stm.Write((unsigned char)nPart);
		for (size_t k = 0; k < nPart; k++, n++)
		{
			stm.Write((unsigned short)list[n].id);
			stm.Write(list[n].bHidden);
			stm.Write(list[n].vPos);
			WriteText(stm, list[n].szState.c_str(), 12);
		}
		CoopNetSend(nTo, eNetPlayers, stm);
		bFirst = false;
	}
	while (n < list.size());
}

static void HostPicks(int nJoined)      // -1: what changed goes to everybody; else all to one player
{
	std::vector<SPickOut> out;
	IEntityItPtr pIt = CoopNetGame()->GetSystem()->GetIEntitySystem()->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		if (pE->IsGarbage() || !IsPickup(pE))
			continue;
		SPickOut o;
		o.id = pE->GetId();
		o.bHidden = pE->IsHidden();
		o.vPos = pE->GetPos();
		const char *szState = pE->GetState();
		o.szState = szState && szState[0] ? szState : "-";
		if (nJoined >= 0)
		{
			out.push_back(o);
			continue;
		}
		TPicks::iterator it = s_picks.find(o.id);
		if (it == s_picks.end())
		{
			SPickState s;
			s.bHidden = o.bHidden;
			s.vPos = s.vLast = o.vPos;
			s_picks[o.id] = s;
			if (!s_bPicksNew && o.bHidden)
				out.push_back(o);
			continue;
		}
		SPickState &s = it->second;
		bool bStill = (o.vPos - s.vLast).Length() < 0.02f;
		s.vLast = o.vPos;
		if (o.bHidden != s.bHidden || (bStill && (o.vPos - s.vPos).Length() > 0.15f))
		{
			s.bHidden = o.bHidden;
			s.vPos = o.vPos;
			out.push_back(o);
		}
	}
	if (nJoined < 0)
		s_bPicksNew = false;
	if (nJoined >= 0 || !out.empty())
		SendPicks(nJoined, out, nJoined >= 0);
}

static void OnJoined(int nSlot)
{
	if (!g_pCoop)
		return;
	CoopNetGuestForget(nSlot);
	PlayersRole();
	char sz[96];
	_snprintf(sz, sizeof(sz), "if (Coop_NP_Joined) then Coop_NP_Joined(%d); end", nSlot + 1);
	PlayersScript(sz);
	HostPicks(nSlot);
	g_pCoop->NetTeamDirty();
	s_sentTags.clear();
	s_szSentAlert = "none";
}

void CoopNetPlayersCouch(int nSlot)
{
	char sz[96];
	_snprintf(sz, sizeof(sz), "if (Coop_NP_Joined) then Coop_NP_Joined(%d); end", nSlot + 1);
	PlayersScript(sz);
}

static float s_fNextTeam = 0, s_fNextTags = 0, s_fNextPicks = 0, s_fNextInv = 0, s_fNextMe = 0;
static string s_szTeamKey;

void CCoopManager::NetTeamDirty()
{
	s_szTeamKey = "";
}

static bool Due(float &fNext, float fNow, float fEvery)
{
	if (fNow < fNext && fNext - fNow < fEvery * 4.0f)
		return false;
	fNext = fNow + fEvery;
	return true;
}

//////////////////////////////////////////////////////////////////////
// A joined player's own body: the engine leaves out everything it gets for a body
// that is not to be moved (theirs is moved on their own PC), so health, the weapon in
// hand and its ammo stayed as at the first moment (builds 292, 295: no weapon on the
// joiner's screen). They come here instead: at once when something changes, else every 2 s.
//////////////////////////////////////////////////////////////////////
struct SMe
{
	short nHealth, nArmor, nWeapon, nClip, nAmmo, nGrenades;
	short nGrenadeType, nMode;
	short nReload, nCar;
	short nSlot[PLAYER_MAX_WEAPONS];
};
static SMe s_meSent[COOP_MAX_PLAYERS], s_me[COOP_MAX_PLAYERS];   // (s_me by local slot)
static float s_fMeSent[COOP_MAX_PLAYERS] = { 0 };
static bool s_bMe[COOP_MAX_PLAYERS] = { false };

void CCoopManager::NetHostMe(int nSlot)
{
	SCoopPlayer &p = m_players[nSlot];
	CPlayer *pPlayer = p.bActive && p.bRemote && CoopNetSlot(nSlot) ? GetPlayer(p.id) : 0;
	if (!pPlayer)
	{
		s_fMeSent[nSlot] = 0;
		return;
	}
	SMe m;
	memset(&m, 0, sizeof(m));
	const CPlayer::PlayerStats &st = pPlayer->m_stats;
	m.nHealth = (short)CLAMP(st.health, 0, 255);
	m.nArmor = (short)CLAMP(st.armor, 0, 255);
	m.nWeapon = (short)pPlayer->GetSelectedWeaponId();
	m.nClip = (short)CLAMP(st.ammo_in_clip, 0, 9999);
	m.nAmmo = (short)CLAMP(st.ammo, 0, 9999);
	m.nGrenades = (short)CLAMP(st.numofgrenades, 0, 255);
	m.nGrenadeType = (short)st.grenadetype;
	m.nMode = (short)st.firemode;
	m.nReload = st.reloading ? 1 : 0;
	m.nCar = pPlayer->m_pVehicle || pPlayer->m_pMountedWeapon ? 1 : 0;
	for (int k = 0; k < PLAYER_MAX_WEAPONS; k++)
		m.nSlot[k] = (short)pPlayer->m_vWeaponSlots[k];
	float fNow = CoopSeconds();
	float fAge = fNow - s_fMeSent[nSlot];
	if (s_fMeSent[nSlot] > 0 && fAge >= 0 && fAge < 2.0f && memcmp(&m, &s_meSent[nSlot], sizeof(m)) == 0)
		return;
	s_meSent[nSlot] = m;
	s_fMeSent[nSlot] = fNow;
	CStream stm;
	stm.Write((unsigned char)MSG_ME);
	const short *pn = (const short *)&m;
	for (int k = 0; k < (int)(sizeof(m) / sizeof(short)); k++)
		stm.Write(pn[k]);
	CoopNetSend(nSlot, eNetPlayers, stm);
}

void CCoopManager::NetReadMe(CStream &stm)
{
	SMe m;
	short *pn = (short *)&m;
	for (int k = 0; k < (int)(sizeof(m) / sizeof(short)); k++)
		if (!stm.Read(pn[k]))
			return;
	int l = CoopNetForLocal();
	s_me[l] = m;
	s_bMe[l] = true;
	if (l == 0)
		NetApplyMe(0);                       // (the others: UpdateCouch)
}

// Also every frame: the body's own scripts empty the hands when it is made.
void CCoopManager::NetApplyMe(int nSlot)
{
	CPlayer *pMe = m_bGuest && s_bMe[nSlot] ? GetPlayer(nSlot == 0 ? GetP1Id() : m_players[nSlot].id) : 0;
	if (!pMe || !pMe->GetEntity())
		return;
	const SMe &m = s_me[nSlot];
	CPlayer::PlayerStats &st = pMe->m_stats;
	st.health = m.nHealth;
	st.armor = m.nArmor;
	st.numofgrenades = m.nGrenades;
	st.grenadetype = m.nGrenadeType;
	if (m.nCar || pMe->m_pVehicle || pMe->m_pMountedWeapon)
	{
		// (the vehicle's or mounted gun comes with the seat or the gun)
		if (m.nWeapon == pMe->GetSelectedWeaponId())
		{
			st.ammo_in_clip = m.nClip;
			st.ammo = m.nAmmo;
		}
		return;
	}
	CWeaponSystemEx *pWS = m_pGame->GetWeaponSystemEx();
	int nHas = pMe->GetSelectedWeaponId();
	static float s_fNextTries[COOP_MAX_PLAYERS] = { 0 };
	static int s_nTolds[COOP_MAX_PLAYERS] = { -2, -2, -2, -2 };
	float &s_fNextTry = s_fNextTries[nSlot];
	int &s_nTold = s_nTolds[nSlot];
	float fNow = CoopSeconds();
	bool bTry = nHas == m.nWeapon || fNow >= s_fNextTry || s_fNextTry - fNow > 1.0f;
	for (int k = 0; k < PLAYER_MAX_WEAPONS && bTry; k++)
	{
		int w = m.nSlot[k];
		if (w <= 0)
			continue;
		CPlayer::PlayerWeaponsItor it = pMe->m_mapPlayerWeapons.find(w);
		if (it != pMe->m_mapPlayerWeapons.end() && it->second.owns)
			continue;
		CWeaponClass *pWC = pWS->GetWeaponClassByID(w);
		if (!pWC)
			continue;
		if (it == pMe->m_mapPlayerWeapons.end())
			pMe->m_mapPlayerWeapons[w] = WeaponInfo();   // (a weapon this level had not loaded when the body was made)
		pMe->MakeWeaponAvailable(w, true);
		CoopNetKnowWeapon(pMe, w);
		CoopTrack("net players: P%d has %s now", NumOf(nSlot), pWC->GetName().c_str());
	}
	for (CPlayer::PlayerWeaponsItor it = pMe->m_mapPlayerWeapons.begin(); it != pMe->m_mapPlayerWeapons.end(); ++it)
	{
		if (!it->second.owns || it->first == nHas)
			continue;
		bool bHas = false;
		for (int k = 0; k < PLAYER_MAX_WEAPONS; k++)
			bHas = bHas || m.nSlot[k] == it->first;
		if (!bHas)
			it->second.owns = false;
	}
	for (int k = 0; k < PLAYER_MAX_WEAPONS; k++)
		pMe->m_vWeaponSlots[k] = m.nSlot[k];
	if (nHas != m.nWeapon && bTry && !st.onLadder)
	{
		s_fNextTry = fNow + 0.5f;
		if (m.nWeapon <= 0)
			pMe->DeselectWeapon();
		else
		{
			if (nHas == -1)
				st.weapon = -1;      // (else the game takes it for the one already in hand)
			pMe->SelectWeapon(m.nWeapon, false);
		}
		st.firing = false;
		int nNow = pMe->GetSelectedWeaponId();
		if (nNow != m.nWeapon && m.nWeapon > 0 && s_nTold != m.nWeapon)
			CoopTrack("error: net players: weapon %d cannot be taken in hand here (class %s, have %d)", m.nWeapon, pWS->GetWeaponClassByID(m.nWeapon) ? "known" : "NOT KNOWN", nNow);
		else if (nNow == m.nWeapon)
			CoopTrack("net players: in my hands: weapon %d (%d + %d)", nNow, m.nClip, m.nAmmo);
		s_nTold = m.nWeapon;
	}
	if (pMe->GetSelectedWeaponId() != m.nWeapon || m.nWeapon <= 0)
		return;
	if (m.nMode != st.firemode)
	{
		st.firemode = m.nMode;
		pMe->SwitchFiremode(m.nMode);
	}
	if (m.nReload && !st.reloading)
	{
		CWeaponClass *pWC = pMe->GetSelectedWeapon();
		if (pWC)
		{
			pWC->ScriptOnStopFiring(pMe->GetEntity());
			pWC->ScriptReload(pMe->GetEntity());
		}
	}
	st.reloading = m.nReload != 0;
	st.ammo_in_clip = m.nClip;
	st.ammo = m.nAmmo;
}

// A joined PC: the bodies of the others touch its own copy of a ladder, which takes them by its
// own rules. The host may have refused (run 544: player 1 jumped off and stood in the ladder's
// box: on foot with a gun on the host, hanging with empty hands here until they walked away).
// What the host sends tells it: a gun in the hands = not on a ladder; empty hands in the box of
// one = on it. A moment's patience, the two do not see them enter at the same time.
void CCoopManager::NetLadderSays(CPlayer *pPlayer, int nWeapon)
{
	static float s_fSince[COOP_MAX_PLAYERS];
	static int s_nSaid[COOP_MAX_PLAYERS];
	IEntity *pEnt = pPlayer->GetEntity();
	int n = pEnt && IsCoopSession() && !IsLocalPlayer(pEnt->GetId()) ? GetSlotOfEntity(pEnt->GetId()) : -1;
	if (n < 0 || !m_pGame->m_pClient || pEnt->GetId() == m_pGame->m_pClient->GetPlayerId())
		return;
	const float fNow = CoopSeconds();
	const int nSays = nWeapon == 255 ? 1 : nWeapon > 0 ? 2 : 0;      // (1 = empty hands, 2 = a gun)
	const bool bOff = nSays == 2 && pPlayer->m_stats.onLadder;
	const bool bOn = nSays == 1 && !pPlayer->m_stats.onLadder && pPlayer->IsAlive() && !pPlayer->m_pVehicle && !pPlayer->IsSwimming();
	if (!bOff && !bOn)
	{
		s_fSince[n] = 0;
		return;
	}
	if (s_fSince[n] <= 0 || fNow < s_fSince[n] || s_nSaid[n] != nSays)
	{
		s_fSince[n] = fNow;
		s_nSaid[n] = nSays;
	}
	if (fNow - s_fSince[n] < 0.3f)
		return;
	s_fSince[n] = 0;                         // (again in 0.3 s if it did not help)
	char szCode[96];
	_snprintf(szCode, sizeof(szCode), "if (Coop_NetLadder) then Coop_NetLadder(%d, %d); end", (int)pEnt->GetId(), bOn ? 1 : 0);
	RunScript(szCode);
	if (pPlayer->m_stats.onLadder == bOn)
		CoopTrack("net players: P%d %s, as on the host", n + 1, bOn ? "on the ladder" : "off the ladder");
}

void CCoopManager::NetHostPlayers()
{
	float fNow = CoopSeconds();
	NetHostBodies();
	// The team: at once when somebody goes down, stands up, comes or goes.
	string szKey;
	bool bDown = false, bReviving = false;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &p = m_players[i];
		CPlayer *pPlayer = p.bActive ? GetPlayer(i == 0 ? GetP1Id() : p.id) : 0;
		char sz[96];
		_snprintf(sz, sizeof(sz), "%d %d %d%d%d%d %d %d %d %d %d|", pPlayer != 0, pPlayer ? (int)pPlayer->GetEntity()->GetId() : 0, p.bDowned, p.bBledOut, p.bWaitsBack, p.bRagdoll,
			p.nReviver, p.nHelperNear, m_nReviveTarget[i], (int)p.idRide, pPlayer ? (int)pPlayer->m_bLightOn : 0);
		sz[sizeof(sz) - 1] = 0;
		szKey += sz;
		bDown = bDown || (pPlayer && p.bDowned);
		bReviving = bReviving || (pPlayer && p.bDowned && (p.nReviver >= 0 || p.fReviveProgress > 0));
	}
	szKey += m_fRestartAt > 0 ? "R" : "-";
	if (szKey != s_szTeamKey)
		s_fNextTeam = 0;
	if (Due(s_fNextTeam, fNow, bReviving ? 0.1f : bDown ? 0.2f : 0.5f))
	{
		s_szTeamKey = szKey;
		s_nTeamSeq++;
		CStream stm;
		NetWriteTeam(stm);
		CoopNetSend(-1, eNetPlayers, stm);
	}
	// What the co-op mode says to a player on another PC, or to everybody.
	if (m_szNotice[0] && (m_fNoticeTime != s_fSentNotice || strcmp(m_szNotice, s_szSentNotice) != 0))
	{
		s_fSentNotice = m_fNoticeTime;
		strncpy(s_szSentNotice, m_szNotice, sizeof(s_szSentNotice) - 1);
		int nTo = m_nNoticeSlot;
		if (nTo != 0 && (nTo < 0 || m_players[nTo].bRemote))
		{
			CStream stm;
			stm.Write((unsigned char)MSG_NOTICE);
			stm.Write((bool)(nTo > 0));      // for this player only
			WriteText(stm, m_szNotice, 200);
			CoopNetSend(nTo < 0 ? -1 : nTo, eNetPlayers, stm);
		}
	}
	if (Due(s_fNextTags, fNow, 0.25f))
	{
		PruneBinocTags();
		string szAlert;
		int n = min((int)m_binocTags.size(), 200);
		for (int t = 0; t < n; t++)
			szAlert += IsBinocTagAlert(m_binocTags[t]) ? '1' : '0';
		if (m_binocTags != s_sentTags || szAlert != s_szSentAlert)
		{
			s_sentTags = m_binocTags;
			s_szSentAlert = szAlert;
			CStream stm;
			stm.Write((unsigned char)MSG_TAGS);
			stm.Write((unsigned char)n);
			for (int t = 0; t < n; t++)
			{
				stm.Write((unsigned short)m_binocTags[t]);
				stm.Write((bool)(szAlert[t] == '1'));
			}
			CoopNetSend(-1, eNetPlayers, stm);
		}
	}
	if (Due(s_fNextMe, fNow, 0.05f))
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			NetHostMe(i);
	if (Due(s_fNextInv, fNow, 0.25f))
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive && m_players[i].bRemote && CoopNetSlot(i) && GetPlayer(m_players[i].id))
			{
				char sz[96];
				_snprintf(sz, sizeof(sz), "if (Coop_NP_Inv) then Coop_NP_Inv(%d, %d); end", i + 1, (int)m_players[i].id);
				RunScript(sz);
			}
	if (Due(s_fNextPicks, fNow, 0.5f))
		HostPicks(-1);
	NetHostExtras();
}

// A flashbang blinds a player on their own PC (Coop_FlashExplode found out who saw it);
// the results of the last level, once they are in the new one.
static float s_fFlashSent[COOP_MAX_PLAYERS];
static int s_nStatsSent[COOP_MAX_PLAYERS];

void CCoopManager::NetHostExtras()
{
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	float fTime = 0;
	if (!CoopGetNumber(pSS, "_time", fTime))
		return;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		if (!m_players[i].bActive || !m_players[i].bRemote || !CoopNetSlot(i) || !GetPlayer(m_players[i].id))
			continue;
		char sz[32];
		float fEnd = 0;
		_snprintf(sz, sizeof(sz), "g_CoopFlash%d", i + 1);
		if (CoopGetNumber(pSS, sz, fEnd) && fEnd != s_fFlashSent[i])
		{
			s_fFlashSent[i] = fEnd;
			if (fEnd > fTime && fEnd - fTime < 60.0f)
			{
				CStream stm;
				stm.Write((unsigned char)MSG_FLASH);
				stm.Write(fEnd - fTime);
				CoopNetSend(i, eNetPlayers, stm);
			}
		}
		if (s_nStatsSent[i] == m_nLevelCounter || CoopNetCouchMain(i))
			continue;
		s_nStatsSent[i] = m_nLevelCounter;
		TakeStats();
		if (m_fStatsUntil <= 0 || m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime() > m_fStatsUntil + 120.0f)
			continue;
		CStream stm;
		stm.Write((unsigned char)MSG_STATS);
		for (int k = 0; k < COOP_MAX_PLAYERS; k++)
			WriteText(stm, m_szStats[k], 100);
		CoopNetSend(i, eNetPlayers, stm);
	}
}

//////////////////////////////////////////////////////////////////////
// Animations the enemies' brains and scripts start on the host.
//////////////////////////////////////////////////////////////////////
typedef bool (__fastcall *PFN_StartAnimation)(IEntity *pThis, void *pEdx, int pos, const char *szName, int nLayer, float fBlend, bool bPhase);
static PFN_StartAnimation s_pfnStartAnimation = 0;

static bool __fastcall Hook_StartAnimation(IEntity *pThis, void *pEdx, int pos, const char *szName, int nLayer, float fBlend, bool bPhase)
{
	bool bOk = s_pfnStartAnimation(pThis, pEdx, pos, szName, nLayer, fBlend, bPhase);
	if (!bOk || g_nCoopInPlayerUpdate > 0 || pos != 0 || !szName || !szName[0] || szName[0] == '#' || !CoopNetHosting() || CoopNetRemoteCount() == 0)
		return bOk;
	if (strncmp(szName, "pain_", 5) == 0 || strlen(szName) > 60)
		return bOk;
	CPlayer *pPlayer = PlayerOf(pThis);
	if (!pPlayer || !pPlayer->IsAI() || !pPlayer->IsAlive())
		return bOk;
	// (the same one asked for again and again: once in a while is enough)
	static EntityId s_idLast = 0;
	static string s_szLast;
	static float s_fLast = 0;
	float fNow = CoopSeconds();
	if (s_idLast == pThis->GetId() && s_szLast == szName && fNow - s_fLast < 0.1f)
		return bOk;
	s_idLast = pThis->GetId();
	s_szLast = szName;
	s_fLast = fNow;
	CStream stm;
	stm.Write((unsigned char)MSG_ANIM);
	stm.Write((unsigned short)pThis->GetId());
	stm.Write((unsigned char)nLayer);
	stm.Write(fBlend);
	stm.Write(bPhase);
	WriteText(stm, szName, 60);
	CoopNetSend(-1, eNetPlayers, stm);
	return bOk;
}

static void HookAnimations(IEntity *pAny)
{
	static bool s_bTried = false;
	if (s_bTried || !pAny)
		return;
	s_bTried = true;
	bool (IEntity::*pmf)(int, const char *, int, float, bool) = &IEntity::StartAnimation;
	int nSlot = CoopVirtualSlot(*(void **)&pmf);
	void **pVTable = *(void ***)pAny;
	DWORD dwOld;
	if (nSlot < 0 || nSlot > 400 || !VirtualProtect(&pVTable[nSlot], sizeof(void *), PAGE_READWRITE, &dwOld))
	{
		CoopTrack("error: net players: IEntity::StartAnimation not found, the enemies' special animations are not sent");
		return;
	}
	s_pfnStartAnimation = (PFN_StartAnimation)pVTable[nSlot];
	pVTable[nSlot] = (void *)&Hook_StartAnimation;
	VirtualProtect(&pVTable[nSlot], sizeof(void *), dwOld, &dwOld);
	CoopTrack("net players: animation hook installed (slot %d)", nSlot);
}

// Voices the AI's sound packs start (AIHandler.cpp); the scripts' own go through BasicAI:Say.
void CoopNetSpeech(IEntity *pEnt, const char *szFile, int nVolume, float fMin, float fMax)
{
	if (!pEnt || !szFile || !CoopNetHosting() || CoopNetRemoteCount() == 0)
		return;
	char sz[320];
	_snprintf(sz, sizeof(sz), "%d %d %.2f %.2f 30 %s", (int)pEnt->GetId(), nVolume, fMin, fMax, szFile);
	sz[sizeof(sz) - 1] = 0;
	CoopNetSendText(-1, "Say", sz);
}

void CoopNetRadio(const char *szFile, int nVolume)
{
	if (!szFile || !CoopNetHosting() || CoopNetRemoteCount() == 0)
		return;
	char sz[320];
	_snprintf(sz, sizeof(sz), "%d %s", nVolume, szFile);
	sz[sizeof(sz) - 1] = 0;
	CoopNetSendText(-1, "Radio", sz);
}

//////////////////////////////////////////////////////////////////////
// Client.
//////////////////////////////////////////////////////////////////////
// A voice was loaded: on the host the AI's handler starts it, here nobody would.
struct SSpeakSink : public IDialogLoadSink
{
	virtual void OnDialogLoaded(struct ILipSync *pLipSync) { if (pLipSync) pLipSync->PlayDialog(); }
	virtual void OnDialogFailed(struct ILipSync *pLipSync) {}
};
static SSpeakSink s_speak;

static std::map<EntityId, bool> s_alert;         // tagged enemies: after somebody?
static struct SGuestBody { EntityId id; bool bLimp; float fAt; int nTry; } s_guest[COOP_MAX_PLAYERS];   // local slots
static std::vector<EntityId> s_pickAll;          // the host's full list, while it comes in

bool CoopNetTagAlert(EntityId id)
{
	std::map<EntityId, bool>::iterator it = s_alert.find(id);
	return it != s_alert.end() && it->second;
}

void CoopNetSendTag(EntityId id)
{
	CStream stm;
	stm.Write((unsigned char)MSG_TAGREQ);
	stm.Write((unsigned short)id);
	CoopNetSend(0, eNetPlayers, stm);
}

void CoopNetAskTeleport()
{
	CStream stm;
	stm.Write((unsigned char)MSG_TELEPORT);
	CoopNetSend(0, eNetPlayers, stm);
}

unsigned int CoopNetTeamSeq() { return s_nTeamSeq; }

// The bodies that are limp here, by the host's numbers.
BYTE CCoopManager::NetLimpMask() const
{
	BYTE n = 0;
	for (int l = 0; l < COOP_MAX_PLAYERS; l++)
		if (s_guest[l].bLimp)
			n |= 1 << NetSlot(l);
	return n;
}

bool CCoopManager::NetUseHeld(int nSlot)
{
	const SCoopPlayer &p = m_players[nSlot];
	if (m_pGame->m_bMenuOverlay || m_bMenuOpen)
		return false;
	if (p.nPad >= 0 && m_input.GetPad(p.nPad).connected && m_input.GetPad(p.nPad).Held(PadBind(nSlot, COOP_ACT_USE)))
		return true;
	if (nSlot > 0)
		return false;
	return KeyHeldFor(ACTION_USE);
}

void CCoopManager::GuestBegin()
{
	m_bGuest = true;
	m_bGuestTeam = false;
	m_bCoopSession = true;
	m_nPendingSession = -1;
	m_fNetBleed = coop_bleedout_time->GetFVal();
	m_fNetRespawn = coop_respawn_time->GetFVal();
	s_nTeamSeq = 0;
	m_binocTags.clear();
	s_alert.clear();
	ResetTimers();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		p.bActive = i == 0;
		p.bRemote = i > 0;
		p.szNearLabel = "";
		s_bMe[i] = false;
		p.fBackHeld = 0;
		p.bDowned = p.bBledOut = p.bWaitsBack = p.bRagdoll = p.bJoinWaits = false;
		p.bBinoc = p.bHeat = p.bAiming = p.bSprint = false;
		p.fZoom = 1.0f;
		p.fReviveProgress = 0;
		p.nReviver = p.nHelperNear = -1;
		p.idRide = 0;
		p.id = INVALID_WID;
		m_nReviveTarget[i] = -1;
		s_guest[i].id = 0;
		s_guest[i].bLimp = false;
	}
	CoopTrack("net players: playing along as player %d", CoopNetMySlot() + 1);
}

void CCoopManager::GuestEnd()
{
	m_bGuest = m_bGuestTeam = false;
	CoopSkinGuestReset();
	CoopNamesGuestReset();
	m_bCoopSession = false;
	m_fRestartAt = 0;
	m_binocTags.clear();
	s_alert.clear();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		p.bActive = i == 0;
		p.bRemote = false;
		p.szNearLabel = "";
		s_bMe[i] = false;
		p.bDowned = p.bBledOut = p.bWaitsBack = p.bRagdoll = false;
		p.bBinoc = p.bHeat = p.bAiming = false;
		p.fZoom = 1.0f;
		p.nReviver = p.nHelperNear = -1;
		p.idRide = 0;
		p.id = INVALID_WID;
		m_nReviveTarget[i] = -1;
		s_guest[i].bLimp = false;
	}
	LoadPadAssignment();
	CoopTrack("net players: not playing along any more");
}

// A client's own share of what the co-op mode does every frame (the host does the rest).
void CCoopManager::UpdateNetClient()
{
	float fFrameTime = m_pGame->GetSystem()->GetITimer()->GetFrameTime();
	m_players[0].id = GetP1Id();
	NetApplyMe(0);
	// Limp and standing bodies as the host says.
	for (int l = 0; l < COOP_MAX_PLAYERS; l++)
	{
		SCoopPlayer &p = m_players[l];
		SGuestBody &g = s_guest[l];
		IEntity *pEnt = p.bActive ? GetEntity(p.id) : 0;
		CPlayer *pPlayer = pEnt ? GetPlayer(p.id) : 0;
		if (!pPlayer)
		{
			g.id = 0;
			g.bLimp = false;
			continue;
		}
		if (g.id != p.id)
		{
			g.id = p.id;
			g.bLimp = false;
		}
		if (p.bRagdoll && !g.bLimp)
		{
			g.bLimp = true;
			g.fAt = p.fBodyAt = Now();
			g.nTry = 0;
			if ((pEnt->GetPos() - p.vDownPos).Length() > 3.0f)
				pEnt->SetPos(p.vDownPos);      // (joined while they lie there)
			MakeLimp(pEnt, false);
		}
		else if (p.bRagdoll)
		{
			Vec3 vMin, vMax;
			if (g.nTry < 4 && Now() - g.fAt > 0.3f + 0.7f * g.nTry && !CoopBodyBox(pEnt, vMin, vMax))
			{
				g.nTry++;
				CoopTrack("net players: P%d's body is not limp here: made limp again (try %d)", NumOf(l), g.nTry);
				MakeLimp(pEnt, true);
			}
		}
		else if (g.bLimp)
		{
			g.bLimp = false;
			MakeLiving(pEnt, p.vDownPos);
			char sz[160];
			_snprintf(sz, sizeof(sz), "local e = System:GetEntity(%d); if (e) then e.isDedbody = nil; if (e.DoRandomExpressions) then e:DoRandomExpressions(\"Scripts/Expressions/DefaultRandomExpressions.lua\", 0); end; end;", (int)pEnt->GetId());
			sz[sizeof(sz) - 1] = 0;
			RunScript(sz);
			pPlayer->CoopForceStand();
		}
	}
	UpdateCouch(fFrameTime);
	SCoopPlayer &p = m_players[0];
	CPlayer *pMe = GetPlayer(p.id);
	if (!pMe)
		return;
	if (p.bDowned && m_pGame->m_pClient)
	{
		// (the look only turns the camera then: in range)
		Vec3 &a = m_pGame->m_pClient->m_PlayerProcessingCmd.GetDeltaAngles();
		a.x = CoopAngle180(a.x);
		a.x = a.x > 80.0f ? 80.0f : (a.x < -80.0f ? -80.0f : a.x);
	}
	IInput *pIn = m_pGame->GetSystem()->GetIInput();
	IConsole *pCon = m_pGame->GetSystem()->GetIConsole();
	if (pIn && GetPlayerCount() > 1 && !m_bMenuOpen && !m_pGame->m_bMenuOverlay && !(pCon && pCon->IsOpened()) && pIn->KeyPressed(XKEY_T) && !CoopChatTyping())
		TeleportP1ToTeammate();
	int nReq = 0;
	if (CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopGadgetReq", nReq) && nReq > 0)
	{
		RunScript("g_CoopGadgetReq = 0;");
		ToggleGadget(0, pMe, nReq % 10);
	}
	UpdateGadgets(0, pMe, fFrameTime);
	float fTarget = p.bBinoc ? (p.bAiming ? 8.0f : 4.0f) : 1.0f;
	float fStep = fFrameTime * 8.0f;
	p.fZoom += (fTarget - p.fZoom) * (fStep > 1.0f ? 1.0f : fStep);
	if (fabsf(p.fZoom - fTarget) < 0.01f)
		p.fZoom = fTarget;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *pi = m_players[i].bActive ? GetPlayer(m_players[i].id) : 0;
		if (pi)
			UpdatePlayerFixes(i, pi);
	}
	RumbleWhenHurt();
	RunScript("if (Coop_NP_Frame) then Coop_NP_Frame(); end");
	UpdateSkins();
	UpdateNames();
}

//////////////////////////////////////////////////////////////////////
// Messages.
//////////////////////////////////////////////////////////////////////
static void ClientPicks(CStream &stm)
{
	bool bFirst = false, bLast = false;
	unsigned char n = 0;
	stm.Read(bFirst);
	stm.Read(bLast);
	if (!stm.Read(n))
		return;
	IEntitySystem *pES = CoopNetGame()->GetSystem()->GetIEntitySystem();
	if (bFirst)
		s_pickAll.clear();
	int nHere = 0;
	for (int k = 0; k < n; k++)
	{
		unsigned short id = 0;
		bool bHidden = false;
		Vec3 v;
		char szState[16];
		stm.Read(id);
		stm.Read(bHidden);
		stm.Read(v);
		if (!ReadText(stm, szState, 12))
			return;
		s_pickAll.push_back(id);
		IEntity *pE = pES->GetEntity(id);
		if (!pE || pE->IsGarbage() || !IsPickup(pE))
			continue;
		nHere++;
		if ((pE->GetPos() - v).Length() > 0.25f)
			pE->SetPos(v);
		if (pE->IsHidden() != bHidden)
			pE->Hide(bHidden);
		bool bPlain = true;
		for (const char *c = szState; *c; c++)
			bPlain = bPlain && (isalpha((unsigned char)*c) || *c == '-');
		if (bPlain && szState[0])
		{
			char sz[128];
			_snprintf(sz, sizeof(sz), "if (Coop_NP_SetPick) then Coop_NP_SetPick(%d, \"%s\"); end", (int)id, szState);
			PlayersScript(sz);
		}
	}
	if (!bLast)
		return;
	// Picked up on the host before this level was loaded here (they are not in its save any more).
	int nGone = 0;
	IEntityItPtr pIt = pES->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		if (pE->IsGarbage() || pE->IsHidden() || !IsPickup(pE) || std::find(s_pickAll.begin(), s_pickAll.end(), pE->GetId()) != s_pickAll.end())
			continue;
		pE->Hide(true);
		nGone++;
	}
	CoopTrack("net players: the host has %d pickups, %d not there any more taken away here", (int)s_pickAll.size(), nGone);
	s_pickAll.clear();
}

void CCoopManager::NetPlayersMessage(int nFrom, CStream &stm)
{
	unsigned char nMsg = 0;
	if (!stm.Read(nMsg))
		return;
	if (CoopNetHosting())
	{
		if (nFrom < 1 || nFrom >= COOP_MAX_PLAYERS || !m_players[nFrom].bActive)
			return;
		if (nMsg == MSG_TAGREQ)
		{
			unsigned short id = 0;
			if (!stm.Read(id) || !IsTaggableEnemy(EntityOf(id)) || std::find(m_binocTags.begin(), m_binocTags.end(), (EntityId)id) != m_binocTags.end())
				return;
			m_binocTags.push_back(id);
			CoopTagBy(id, nFrom);
			CoopTrack("net players: P%d tagged %s", nFrom + 1, EntityOf(id)->GetName());
		}
		else if (nMsg == MSG_TELEPORT)
			TeleportToP1(nFrom);
		return;
	}
	if (nMsg == MSG_TEAM)
		NetReadTeam(stm);
	else if (nMsg == MSG_NOTICE)
	{
		char sz[201];
		bool bOne = false;
		if (!stm.Read(bOne) || !ReadText(stm, sz, 200) || !m_bGuest)
			return;
		strncpy(m_szNotice, sz, sizeof(m_szNotice) - 1);
		m_szNotice[sizeof(m_szNotice) - 1] = 0;
		m_fNoticeTime = Now() + (strncmp(sz, "Checkpoint NOT", 14) == 0 ? 6.0f : 0.0f);   // (as SayNotSaved)
		m_nNoticeSlot = bOne ? CoopNetForLocal() : -1;
	}
	else if (nMsg == MSG_TAGS)
	{
		unsigned char n = 0;
		if (!stm.Read(n))
			return;
		m_binocTags.clear();
		s_alert.clear();
		for (int t = 0; t < n; t++)
		{
			unsigned short id = 0;
			bool bAlert = false;
			stm.Read(id);
			if (!stm.Read(bAlert))
				return;
			m_binocTags.push_back(id);
			s_alert[id] = bAlert;
		}
	}
	else if (nMsg == MSG_ANIM)
	{
		unsigned short id = 0;
		unsigned char nLayer = 0;
		float fBlend = 0;
		bool bPhase = false;
		char szName[61];
		stm.Read(id);
		stm.Read(nLayer);
		stm.Read(fBlend);
		stm.Read(bPhase);
		if (!ReadText(stm, szName, 60))
			return;
		IEntity *pE = EntityOf(id);
		CPlayer *pPlayer = PlayerOf(pE);
		if (pPlayer && pPlayer->IsAI() && pPlayer->IsAlive())
			pE->StartAnimation(0, szName, nLayer, fBlend, bPhase);
	}
	else if (nMsg == MSG_PICKS)
		ClientPicks(stm);
	else if (nMsg == MSG_ME)
		NetReadMe(stm);
	else if (nMsg == MSG_FLASH)
	{
		float fLen = 0;
		if (!stm.Read(fLen) || !(fLen > 0) || !(fLen < 60.0f) || !m_bGuest)
			return;
		char sz[128];
		_snprintf(sz, sizeof(sz), "g_CoopFlash%d = _time + %.2f; g_CoopFlashLen%d = %.2f;", CoopNetForLocal() + 1, fLen, CoopNetForLocal() + 1, fLen);
		RunScript(sz);
	}
	else if (nMsg == MSG_STATS)
	{
		char sz[COOP_MAX_PLAYERS][101];
		for (int k = 0; k < COOP_MAX_PLAYERS; k++)
			if (!ReadText(stm, sz[k], 100))
				return;
		for (int k = 0; k < COOP_MAX_PLAYERS; k++)
		{
			strncpy(m_szStats[k], sz[k], sizeof(m_szStats[k]) - 1);
			m_szStats[k][sizeof(m_szStats[k]) - 1] = 0;
		}
		m_bStatsWait = false;
		m_fStatsShown = 0;
		m_fStatsUntil = coop_stats->GetIVal() ? m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime() + 12.0f : 0;
	}
}

static void OnPlayers(int nFrom, CStream &stm)
{
	if (g_pCoop)
		g_pCoop->NetPlayersMessage(nFrom, stm);
}

//////////////////////////////////////////////////////////////////////
void CoopNetPlayersInit()
{
	CoopNetHandle(eNetPlayers, OnPlayers);
	CoopNetOnJoined(OnJoined);
	ResetHost();
}

void CoopNetPlayersNewLevel()
{
	ResetHost();
}

// Every frame, before the game's own update.
// Whether this is a place in a level (a value that is no number fails every compare, so it is asked for by name).
bool CoopNetRealPlace(const Vec3 &v)
{
	return _finite(v.x) && _finite(v.y) && _finite(v.z) && fabsf(v.x) < 7000.0f && fabsf(v.y) < 7000.0f && fabsf(v.z) < 7000.0f;
}

// On a joined PC: somebody whose place is no number any more (seen after a checkpoint load) stays lost for good, because
// the physics keeps such a value in its smoothing whatever the host sends. New physics at the last good place; the next
// news from the host moves them on.
static std::map<int, Vec3> s_goodPlace;
static int s_nGoodLevel = -1;   // the level they are from

static void CheckPlace(IEntity *pE, CPlayer *pPlayer)
{
	int nId = (int)pE->GetId();
	Vec3 v = pE->GetPos(), a = pE->GetAngles();
	bool bTurn = _finite(a.x) && _finite(a.y) && _finite(a.z);
	if (CoopNetRealPlace(v) && bTurn)
	{
		s_goodPlace[nId] = v;
		return;
	}
	std::map<int, Vec3>::iterator it = s_goodPlace.find(nId);
	Vec3 vTo = it != s_goodPlace.end() ? it->second : Vec3(0, 0, 0);
	pe_status_dynamics dyn;
	bool bDyn = pE->GetPhysics() && pE->GetPhysics()->GetStatus(&dyn);
	CoopTrack("online: %s has no real place here (%.1f %.1f %.1f, turned %.1f %.1f %.1f, speed %.1f %.1f %.1f, legs %.1f, %s%s%s): made anew at %.1f %.1f %.1f",
		pE->GetName(), v.x, v.y, v.z, a.x, a.y, a.z, bDyn ? dyn.v.x : 0.0f, bDyn ? dyn.v.y : 0.0f, bDyn ? dyn.v.z : 0.0f, pPlayer->m_LegAngle,
		pPlayer->IsAlive() ? "alive" : "dead", pE->IsHidden() ? ", hidden" : "", pPlayer->GetVehicle() ? ", in a vehicle" : "", vTo.x, vTo.y, vTo.z);
	if (!bTurn)
		pE->SetAngles(Vec3(0, 0, 0));
	pE->SetPos(vTo);
	if (!pPlayer->IsAlive() || pPlayer->GetVehicle())
		return;
	CoopNetNewBody(pE, vTo);
}

// New physics for somebody alive and on foot (also for players, in splitscreen too: CPlayer::CoopSoundBody).
void CoopNetNewBody(IEntity *pE, const Vec3 &vTo)
{
	char szCode[1024];
	_snprintf(szCode, sizeof(szCode),
		"local e = System:GetEntity(%d);"
		"if (e and e.PhysParams) then "
		" local m = Game:GetMaterialIDByName(\"mat_flesh\");"
		" e:CreateLivingEntity(e.PhysParams, m);"
		" if (e.BulletImpactParams) then "
		"  e:PhysicalizeCharacter(e.PhysParams.mass, m, e.BulletImpactParams.stiffness_scale, 0);"
		"  e:SetCharacterPhysicParams(0, \"\", PHYSICPARAM_SIMULATION, e.BulletImpactParams);"
		" end;"
		" if (e.PlayerDimNormal) then e.cnt:SetDimNormal(e.PlayerDimNormal); end;"
		" if (e.PlayerDimCrouch) then e.cnt:SetDimCrouch(e.PlayerDimCrouch); end;"
		" if (e.PlayerDimProne) then e.cnt:SetDimProne(e.PlayerDimProne); end;"
		" if (e.DynProp) then e.cnt:SetDynamicsProperties(e.DynProp); end;"
		" e.isPhysicalized = 1; e:EnablePhysics(%d);"
		"end;", (int)pE->GetId(), pE->IsHidden() ? 0 : 1);
	szCode[sizeof(szCode) - 1] = 0;
	g_pCoop->RunScript(szCode);
	pE->SetPos(vTo);
	// (the engine never sets the place its smoothing starts from: what the memory held before,
	// here the lost body's, unless a state was read once)
	if (pE->GetPhysics() && pE->GetPhysics()->GetType() == PE_LIVING)
	{
		CStream stm;
		if (pE->GetPhysics()->GetStateSnapshot(stm))
			pE->GetPhysics()->SetStateFromSnapshot(stm);
	}
}

// A new body on a joined PC, before the engine's first smoothed step with it: the place that the
// smoothing starts from (CLivingEntity::m_posLocal) is not set in the engine's constructor, only
// when a state is read. A step without one (nothing read for it: loading, a body made anew) took
// whatever the memory held, and "no number" stays in the body for good (run 499: "body broken"
// on both joined copies while a level loaded). One read of its own state sets it.
void CoopNetPrimeBody(IEntity *pE)
{
	static std::map<int, IPhysicalEntity *> s_primed;
	static int s_nLevel = -1;
	IPhysicalEntity *pPhys = pE ? pE->GetPhysics() : 0;
	if (!pE || !g_pCoop || !CoopNetClient())
		return;
	if (!pPhys || pPhys->GetType() != PE_LIVING)
	{
		// (gone or limp: the next living one is a new one, also when it gets the same address)
		s_primed.erase((int)pE->GetId());
		return;
	}
	if (s_nLevel != g_pCoop->GetLevelCounter() || s_primed.size() > 2000)
	{
		s_nLevel = g_pCoop->GetLevelCounter();
		s_primed.clear();
	}
	IPhysicalEntity *&pKnown = s_primed[(int)pE->GetId()];
	if (pKnown == pPhys)
		return;
	pKnown = pPhys;
	CStream stm;
	if (pPhys->GetStateSnapshot(stm))
		pPhys->SetStateFromSnapshot(stm);
}

void CoopNetPlayersFrame()
{
	CXGame *pGame = CoopNetGame();
	if (!pGame || !g_pCoop)
		return;
	static float s_fNextRole = 0;
	if (Due(s_fNextRole, CoopSeconds(), 0.25f))
	{
		PlayersRole();
		if (CoopNetClient() && pGame->m_pClient)
		{
			if (s_nGoodLevel != g_pCoop->GetLevelCounter())
			{
				s_goodPlace.clear();
				s_nGoodLevel = g_pCoop->GetLevelCounter();
			}
			IEntityItPtr pIt = pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
			IEntity *pE;
			while ((pE = pIt->Next()) != 0)
			{
				CPlayer *pPlayer = PlayerOf(pE);
				if (pPlayer && !pE->IsGarbage() && pPlayer->IsAI())
					CheckPlace(pE, pPlayer);
				if (!pPlayer || !pPlayer->IsAI() || !pE->GetCharInterface() || !pE->GetCharInterface()->GetCharacter(0))
					continue;
				ILipSync *pLip = pE->GetCharInterface()->GetLipSyncInterface();
				if (pLip)
					pLip->SetCallbackSink(&s_speak);
			}
		}
	}
	SCoopNetStatus st;
	CoopNetGetStatus(st);
	bool bGuest = CoopNetClient() && st.nState == 3 && CoopNetMySlot() >= 0;
	if (bGuest && !g_pCoop->IsGuest())
		g_pCoop->GuestBegin();
	else if (!bGuest && g_pCoop->IsGuest())
		g_pCoop->GuestEnd();
}

// Every frame, after everybody moved.
void CoopNetPlayersLate()
{
	CXGame *pGame = CoopNetGame();
	if (!pGame || !g_pCoop || !CoopNetHosting() || !pGame->m_pServer || !pGame->m_pClient || pGame->IsLoadingLevelFromFile())
		return;
	if (CoopNetRemoteCount() == 0)
		return;
	HookAnimations(EntityOf(pGame->m_pClient->GetPlayerId()));
	g_pCoop->NetHostPlayers();
}

#endif // FC_LOCAL_COOP
