//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, more than one player on a joining PC.
//
// START on a free controller of the joining PC asks the host for one more player.
// On the host that is a player from another PC like the first one, only their
// connection is shared (SRemote::nMain in CoopOnline.cpp). Here they are played
// exactly as the first one is: their command goes out with every packet, this PC
// moves their body itself, and the host's word for health, weapon and ammo is put
// on. The screen splits by itself, because they are not "bRemote" here.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopProfiles.h"
#include "CoopOnline.h"
#include "CoopNetCouch.h"
#include "CoopNetDrive.h"
#include "CoopNetWorld.h"
#include "Game.h"
#include "GameShared.h"
#include "XClient.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include <IEntitySystem.h>
#include <IScriptSystem.h>

void CoopTrack(const char *szFormat, ...);
float CoopSeconds();

struct SCouch
{
	bool  bWant;                 // plays here (also while the connection is away)
	int   nPad;
	int   nHost;                 // the host's slot for them, -1 = not answered yet
	float fAsk;                  // asked at
	bool  bSent;
	SCoopNetHist hist;
	bool  bTp, bTpYaw;
	unsigned char nTpSeq, nTpAck;
	Vec3  vTp;
	float fTpYaw;
	SCouch() { Clear(); }
	void NewLink()
	{
		nHost = -1;
		fAsk = 0;
		bSent = bTp = bTpYaw = false;
		nTpSeq = nTpAck = 0;
		vTp = Vec3(0, 0, 0);
		fTpYaw = 0;
		hist.Clear();
	}
	void Clear()
	{
		bWant = false;
		nPad = -1;
		NewLink();
	}
};
static SCouch s_couch[COOP_MAX_PLAYERS];      // [0] is not used

static void Tell(unsigned char nWhat, int c)
{
	CStream stm;
	stm.Write(nWhat);
	stm.Write((unsigned char)c);
	ICVar *pModel = 0;
	char sz[32];
	_snprintf(sz, sizeof(sz), "coop_p%d_model", c + 1);
	pModel = CoopNetGame()->GetSystem()->GetIConsole()->GetCVar(sz);
	stm.Write(pModel && pModel->GetString() ? pModel->GetString() : "");
	stm.Write(CoopNetMyName(c).c_str());
	CoopNetSend(0, eNetCouch, stm);
}

bool CoopNetCouchAsk(int nPad)
{
	if (!CoopNetClient() || CoopNetCouchHasPad(nPad))
		return false;
	for (int c = 1; c < COOP_MAX_PLAYERS; c++)
	{
		SCouch &s = s_couch[c];
		if (s.bWant)
			continue;
		s.Clear();
		s.bWant = true;
		s.nPad = nPad;
		CoopTrack("online couch: controller %d wants to play here too, as this PC's player %d", nPad + 1, c + 1);
		return true;
	}
	return false;
}

void CoopNetCouchLeave(int nLocal)
{
	int c = CoopNetCouchOf(nLocal);
	if (!c)
		return;
	Tell(2, c);
	s_couch[c].Clear();
	CoopTrack("online couch: this PC's player %d leaves", c + 1);
}

int CoopNetCouchSlot(int c)
{
	if (!CoopNetClient() || !g_pCoop || !g_pCoop->IsGuest() || c < 1 || c >= COOP_MAX_PLAYERS || !s_couch[c].bWant || s_couch[c].nHost < 0)
		return -1;
	int l = g_pCoop->NetSlot(s_couch[c].nHost);
	return l > 0 && l < COOP_MAX_PLAYERS ? l : -1;
}

int CoopNetCouchHostOf(int nLocal)
{
	int c = CoopNetCouchOf(nLocal);
	return c > 0 ? s_couch[c].nHost : -1;
}

int CoopNetCouchOf(int nLocal)
{
	if (nLocal > 0)
		for (int c = 1; c < COOP_MAX_PLAYERS; c++)
			if (CoopNetCouchSlot(c) == nLocal)
				return c;
	return 0;
}

int CoopNetCouchPad(int c) { return s_couch[c].nPad; }

bool CoopNetCouchHasPad(int nPad)
{
	for (int c = 1; c < COOP_MAX_PLAYERS; c++)
		if (s_couch[c].bWant && s_couch[c].nPad == nPad)
			return true;
	return false;
}

void CoopNetCouchSetPad(int nLocal, int nPad)
{
	int c = CoopNetCouchOf(nLocal);
	if (c)
		s_couch[c].nPad = nPad;
}

bool CoopNetCouchSent(int c)
{
	bool b = s_couch[c].bSent;
	s_couch[c].bSent = false;
	return b;
}

void CoopNetCouchLost()
{
	for (int c = 1; c < COOP_MAX_PLAYERS; c++)
		s_couch[c].NewLink();
}

void CoopNetCouchClear()
{
	for (int c = 1; c < COOP_MAX_PLAYERS; c++)
		s_couch[c].Clear();
}

static CPlayer *CouchPlayer(int c)
{
	int l = CoopNetCouchSlot(c);
	if (l < 0 || !g_pCoop->GetSlot(l).bActive)
		return 0;
	IEntity *pEnt = CoopNetGame()->GetSystem()->GetIEntitySystem()->GetEntity(g_pCoop->GetSlot(l).id);
	CPlayer *pPlayer = 0;
	if (pEnt && !pEnt->IsGarbage() && pEnt->GetContainer())
		pEnt->GetContainer()->QueryContainerInterface(CIT_IPLAYER, (void **)&pPlayer);
	return pPlayer;
}

void CoopNetCouchFrame()
{
	if (!g_pCoop || CoopNetMySlot() < 0)
		return;
	float fNow = CoopSeconds();
	for (int c = 1; c < COOP_MAX_PLAYERS; c++)
	{
		SCouch &s = s_couch[c];
		if (!s.bWant)
			continue;
		if (s.nHost < 0)
		{
			// (no answer while the host is in a cutscene: asked again)
			if (s.fAsk <= 0 || fNow - s.fAsk > 2.0f || fNow < s.fAsk)
			{
				s.fAsk = max(fNow, 0.001f);
				Tell(1, c);
			}
			continue;
		}
		CPlayer *pPlayer = s.bTp ? CouchPlayer(c) : 0;
		if (!pPlayer)
			continue;
		s.bTp = false;
		pPlayer->GetEntity()->SetPos(s.vTp);
		if (s.bTpYaw)
			g_pCoop->NetLook(CoopNetCouchSlot(c)) = Vec3(0, 0, s.fTpYaw);
		s.nTpAck = s.nTpSeq;
		CoopTrack("online couch: the host puts this PC's player %d at %.1f %.1f %.1f", c + 1, s.vTp.x, s.vTp.y, s.vTp.z);
	}
}

void CoopNetCouchWrite(CStream &stm)
{
	int n = 0;
	for (int c = 1; c < COOP_MAX_PLAYERS; c++)
		if (CoopNetCouchSlot(c) > 0)
			n++;
	stm.Write((unsigned char)n);
	for (int c = 1; c < COOP_MAX_PLAYERS; c++)
	{
		int l = CoopNetCouchSlot(c);
		if (l <= 0)
			continue;
		SCouch &s = s_couch[c];
		CPlayer *pPlayer = CouchPlayer(c);
		stm.Write((unsigned char)s.nHost);
		stm.Write((bool)(pPlayer != 0));
		if (!pPlayer)
			continue;
		CoopNetWritePlayer(stm, s.hist, g_pCoop->NetCmd(l), pPlayer, s.nTpAck, g_pCoop->NetUseHeld(l));
		s.bSent = true;
		CoopNetDriveWrite(stm, pPlayer);
	}
}

bool CoopNetCouchCommand(const char *szCmd)
{
	int c = 0, n = 0;
	if (sscanf(szCmd, "COOP COUCH %d %d", &c, &n) == 2)
	{
		if (c < 1 || c >= COOP_MAX_PLAYERS)
			return true;
		SCouch &s = s_couch[c];
		if (n > 0 && s.bWant)
		{
			if (s.nHost != n - 1)
				CoopTrack("online couch: this PC's player %d is player %d", c + 1, n);
			s.nHost = n - 1;
		}
		else if (n <= 0 && s.bWant)
		{
			CoopTrack("online couch: this PC's player %d is not in the game (%s)", c + 1, n < 0 ? "four players are in" : "the host says so");
			if (n < 0 && g_pCoop)
				g_pCoop->NetSay("Four players are in the game already");
			s.Clear();
		}
		return true;
	}
	float x, y, z, yaw;
	int nSeq = 0;
	if (sscanf(szCmd, "COOP CTP %d %d %f %f %f %f", &c, &nSeq, &x, &y, &z, &yaw) == 6)
	{
		if (c < 1 || c >= COOP_MAX_PLAYERS)
			return true;
		SCouch &s = s_couch[c];
		s.bTp = true;
		s.nTpSeq = (unsigned char)nSeq;
		s.vTp = Vec3(x, y, z);
		s.bTpYaw = yaw > -999.0f;
		s.fTpYaw = yaw;
		int l = CoopNetCouchSlot(c);
		if (l > 0)
			CoopNetEndMyRide(g_pCoop->GetSlot(l).id);
		return true;
	}
	return false;
}

//////////////////////////////////////////////////////////////////////
// The mod's part.
//////////////////////////////////////////////////////////////////////
// Meanwhile this player is the game's local player, with their own look in the
// client's command (the game's scripts and code turn that one).
SCoopLocalAs::SCoopLocalAs(int nLocal) : m_nSlot(0), m_idPrev(INVALID_WID)
{
	CXGame *pGame = CoopNetGame();
	CXClient *pClient = pGame ? pGame->m_pClient : 0;
	if (nLocal <= 0 || !g_pCoop || !pClient || !g_pCoop->GetPlayer(g_pCoop->m_players[nLocal].id) || pClient->GetPlayerId() == g_pCoop->m_players[nLocal].id)
		return;
	m_nSlot = nLocal;
	m_idPrev = pClient->GetPlayerId();
	m_vLook = pClient->m_PlayerProcessingCmd.GetDeltaAngles();
	pClient->m_PlayerProcessingCmd.SetDeltaAngles(g_pCoop->m_players[nLocal].cmd.GetDeltaAngles());
	g_pCoop->SetActiveLocalPlayer(g_pCoop->m_players[nLocal].id);
	pGame->GetSystem()->GetIScriptSystem()->SetGlobalValue("g_CoopCouch", 1);
}

SCoopLocalAs::~SCoopLocalAs()
{
	CXClient *pClient = m_nSlot > 0 ? CoopNetGame()->m_pClient : 0;
	if (!pClient)
		return;
	CoopNetGame()->GetSystem()->GetIScriptSystem()->SetGlobalValue("g_CoopCouch", 0);
	g_pCoop->SetActiveLocalPlayer(m_idPrev);
	g_pCoop->m_players[m_nSlot].cmd.SetDeltaAngles(pClient->m_PlayerProcessingCmd.GetDeltaAngles());
	pClient->m_PlayerProcessingCmd.SetDeltaAngles(m_vLook);
}

// Settings (buttons, look speed, skin) belong to this PC's second, third ... player,
// whatever number they have in the host's game.
int CCoopManager::CfgSlot(int nSlot) const
{
	int c = m_bGuest ? CoopNetCouchOf(nSlot) : 0;
	return c ? c : nSlot;
}

void CCoopManager::NetSay(const char *sz)
{
	strncpy(m_szNotice, sz, sizeof(m_szNotice) - 1);
	m_szNotice[sizeof(m_szNotice) - 1] = 0;
	m_fNoticeTime = Now();
	m_nNoticeSlot = -1;
}

void CCoopManager::NetShowLabel(int nSlot, const char *sz)
{
	if (nSlot > 0 && nSlot < COOP_MAX_PLAYERS)
		m_players[nSlot].szNearLabel = sz;
}

// Every frame, after everybody moved.
void CCoopManager::UpdateCouch(float fFrameTime)
{
	char szIds[256] = "g_CoopCouchIds = {};";
	const int nIdsNone = (int)strlen(szIds);
	int nIds = nIdsNone;
	for (int c = 1; c < COOP_MAX_PLAYERS; c++)
	{
		int l = CoopNetCouchSlot(c);
		if (l <= 0 || !m_players[l].bActive)
			continue;
		SCoopPlayer &p = m_players[l];
		p.bRemote = false;
		p.nPad = CoopNetCouchPad(c);
		CPlayer *pPlayer = GetPlayer(p.id);
		if (!pPlayer)
			continue;
		bool bSent = CoopNetCouchSent(c);
		{
			SCoopLocalAs as(l);
			// The engine made this body as somebody else's: seen from outside, and the
			// weapon taken out as such. (A pad has no button for the outside view.)
			if (!pPlayer->m_bFirstPerson)
			{
				pPlayer->m_bFirstPerson = true;
				p.fWeaponRefreshAt = Now() + 0.4f;
				CoopTrack("online couch: P%d looks through their own eyes", NumOf(l));
			}
			NetApplyMe(l);
			if (p.fWeaponRefreshAt > Now() + 1.0f)
				p.fWeaponRefreshAt = Now();     // (the clock starts again with each level)
			if (p.fWeaponRefreshAt > 0 && Now() >= p.fWeaponRefreshAt && pPlayer->IsAlive() && !p.bDowned && !p.idRide
				&& !pPlayer->m_pVehicle && !pPlayer->m_pMountedWeapon)
			{
				int nGun = pPlayer->GetSelectedWeaponId();
				if (nGun >= 0)               // (else it waits for the first weapon)
				{
					p.fWeaponRefreshAt = 0;
					pPlayer->SelectWeapon(-1, false);
					if (!pPlayer->SelectWeapon(nGun))
						CoopTrack("error: online couch: P%d weapon %d is not taken out again", NumOf(l), nGun);
				}
			}
			if (bSent && pPlayer->IsAlive() && !p.bDowned && !p.idRide)
			{
				// As the game's client does for its own player: moved with the command that
				// just went out, and the shots are seen and heard at once (they count on the host).
				pPlayer->ProcessMovements(p.cmd);
				CXEntityProcessingCmd fire;
				if (p.cmd.CheckAction(ACTION_FIRE0))
					fire.AddAction(ACTION_FIRE0);
				if (p.cmd.CheckAction(ACTION_FIRE_GRENADE))
					fire.AddAction(ACTION_FIRE_GRENADE);
				pPlayer->ProcessWeapons(fire);
			}
		}
		if (bSent)
			p.cmd.Reset();
		if (p.nPad >= 0 && m_input.GetPad(p.nPad).connected && pPlayer->IsAlive() && !m_bMenuOpen && !m_pGame->m_bMenuOverlay)
			BuildPadCmd(l, pPlayer, m_input.GetPad(p.nPad), p.cmd, fFrameTime);
		else
			p.bAiming = p.bSprint = false;
		p.nZoomEvent = -1;
		if (p.bDowned)
			p.bAiming = p.bSprint = false;
		if (!p.idRide)                       // (the seat holds the body then)
			pPlayer->ProcessAngles(p.cmd);
		if (!pPlayer->IsAlive() || pPlayer->m_pVehicle || p.idRide)
			p.bAiming = false;
		UpdateGadgets(l, pPlayer, fFrameTime);
		ScopeMoves(l, pPlayer);
		const bool bScope = p.bAiming && !p.bBinoc && HasScope(pPlayer);
		float fTarget = p.bAiming && (bScope ? IsScoped(l, pPlayer) : !pPlayer->m_stats.reloading) ? GetAimZoom(pPlayer) : 1.0f;
		if (p.bBinoc)
			fTarget = p.bAiming ? 8.0f : 4.0f;
		float fStep = fFrameTime * 8.0f;
		p.fZoom += (fTarget - p.fZoom) * (fStep > 1.0f ? 1.0f : fStep);
		if (fabsf(p.fZoom - fTarget) < 0.01f)
			p.fZoom = fTarget;
		AimState(l, pPlayer, bScope);
		if (nIds > 0 && nIds < (int)sizeof(szIds) - 40)
			nIds += sprintf(szIds + nIds, " g_CoopCouchIds[%d] = %d;", (int)p.id, l + 1);
	}
	// Which bodies are this PC's other players (Coop_Net_Hit in CoopNetPlayers.lua).
	static string s_szIds;
	static float s_fIdsAt = 0;
	const float fNow = CoopSeconds();
	if (s_szIds != szIds || (nIds > nIdsNone && (fNow - s_fIdsAt > 1.0f || fNow < s_fIdsAt)))
	{
		s_szIds = szIds;
		s_fIdsAt = fNow;
		RunScript(szIds);
	}
}

#endif // FC_LOCAL_COOP
