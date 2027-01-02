//////////////////////////////////////////////////////////////////////
//
//	Far Cry co-op: online play, tests with two PCs (or two copies on one PC).
//
//	The joined PC runs with "cvar.coop_net_test=1" in its settings file. It then
//	- lets the host's tests press its controller's buttons and turn its view, through
//	  its own input path (so the host's self-tests and the route runner can play the
//	  joined players too), leave and come back, lose the connection, stand still;
//	- tells the host several times a second what it shows: the players, the enemies
//	  around, the level's things, the objectives.
//	Only the things in this file can be asked for, and nothing without that setting.
//
//	The host compares the reports with its own game all the time ("SYNC" lines) and
//	has the self-test "online" (coop_selftest=online): what the features do to each
//	other when players leave, join, load and change levels. See docs/coop/ONLINE.md.
//
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopInput.h"
#include "CoopOnline.h"
#include "CoopNetWorld.h"
#include "CoopNetCouch.h"
#include "CoopNetSave.h"
#include "CoopNetTest.h"
#include "CoopNetPlayers.h"
#include "Game.h"
#include "XServer.h"
#include "XServerSlot.h"
#include "XClient.h"
#include "XNetwork.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include "XVehicleSystem.h"
#include "WeaponSystemEx.h"
#include "WeaponClass.h"
#include <IEntitySystem.h>
#include <IScriptSystem.h>
#include <IPhysics.h>
#include <I3DEngine.h>
#include <ITimer.h>
#include <Stream.h>
#include <algorithm>

void CoopTrack(const char *szFormat, ...);
EntityId CoopFetchedEnemy(int nSlot, int &nHealthBefore);   // CoopManager.cpp
EntityId CoopPlacedPickup(int nSlot, int &nWeapon);
extern std::vector<string> g_coopEvents;

static ICVar *coop_net_test = 0;

enum
{
	// host to the joined PC
	eTPad = 1, eTLook, eTLeave, eTLost, eTStill, eTAsk, eTCar, eTCarPic, eTVar, eTOwn, eTWatch, eTKeep, eTBody, eTBreak,
	// joined PC to the host
	eTState = 20, eTThings, eTCarIs, eTText, eTNote
};

static const float kStateEvery  = 0.25f;     // seconds between two reports
static const float kThingsEvery = 0.4f;
static const int   kThings      = 40;        // of the level's things in one report
static const int   kPeople      = 48;
static const float kPeopleRange = 45.0f;
static const int   kFarPeople   = 12;           // of those farther away, as many with each report, in turn

#pragma pack(push, 1)
struct SRepHead
{
	char szLevel[20];
	unsigned char nFlags, nFps, nPlayers, nPeople, nNades;      // (nNades: grenades lying or flying within 45 m)
	unsigned int nGoals;
	short nHealth, nArmor, nClip, nMem;                         // (nMem: MB of address space in use)
};
struct SRepPlayer
{
	unsigned char nSlot;
	unsigned short nFlags;
	unsigned short idBody, idSeat;
	unsigned int nWeapon;
	float v[3];
};
struct SRepPerson
{
	unsigned short id;
	unsigned char nFlags;
	unsigned short v[3];
};
struct STextIs
{
	unsigned char nSlot;
	char szRaw[140], szShown[140], szButton[24];
};
struct SRepThing
{
	unsigned short i;
	unsigned char nFlags;
	unsigned short nState;
	unsigned short v[3];
};
#pragma pack(pop)
enum { RH_MENU = 1, RH_CUT = 2, RH_VIDEO = 4, RH_COOPMENU = 8, RH_IN = 16, RH_QUIET = 32 };
enum { RP_DOWN = 1, RP_LIMP = 2, RP_ALIVE = 4, RP_HIDDEN = 8, RP_THERE = 16, RP_CROUCH = 32, RP_BINOC = 64, RP_LIGHT = 128, RP_HEAT = 256, RP_LADDER = 512 };
enum { RT_GONE = 1, RT_HIDDEN = 2, RT_PLACED = 4, RT_PICKUP = 8, RT_DOOR = 16 };

static CXGame *TGame() { return CoopNetGame(); }

static IEntity *TEntity(EntityId id)
{
	IEntity *pEnt = id ? TGame()->GetSystem()->GetIEntitySystem()->GetEntity(id) : 0;
	return pEnt && !pEnt->IsGarbage() ? pEnt : 0;
}

static CPlayer *TPlayer(IEntity *pEnt)
{
	CPlayer *pPlayer = 0;
	if (!pEnt || !pEnt->GetContainer() || !pEnt->GetContainer()->QueryContainerInterface(CIT_IPLAYER, (void **)&pPlayer))
		return 0;
	return pPlayer;
}

// A thrown hand grenade (not one to pick up).
static bool TNade(IEntity *pEnt)
{
	const char *sz = pEnt->IsGarbage() ? 0 : pEnt->GetEntityClassName();
	return sz && stricmp(sz, "HandGrenade") == 0;
}

static unsigned int THash(const char *sz)
{
	unsigned int h = 2166136261u;
	for (; sz && *sz; sz++)
		h = (h ^ (unsigned char)tolower((unsigned char)*sz)) * 16777619u;
	return h;
}

static unsigned int TWeapon(CPlayer *pPlayer)
{
	int n = pPlayer->GetSelectedWeaponId();
	// (by its id: the plain GetWeaponClass counts the list of this level's weapons)
	CWeaponClass *pW = n >= 0 ? TGame()->GetWeaponSystemEx()->GetWeaponClassByID(n) : 0;
	return pW ? THash(pW->GetName().c_str()) : 0;
}

static const char *TWeaponName(unsigned int nHash)
{
	if (!nHash)
		return "none";
	for (int i = 0; i < 64; i++)
	{
		CWeaponClass *pW = TGame()->GetWeaponSystemEx()->GetWeaponClass(i);
		if (pW && THash(pW->GetName().c_str()) == nHash)
			return pW->GetName().c_str();
	}
	return "another";
}

static unsigned int TGoals()
{
	static float s_fAt = 0;
	static unsigned int s_n = 0;
	float fNow = CoopSeconds();
	if (fNow < s_fAt && s_fAt - fNow < 2.0f)
		return s_n;
	s_fAt = fNow + 1.0f;
	if (!g_pCoop)
		return 0;
	g_pCoop->RunScript("g_NTGoals = \"\"; if (Coop_NW_Objectives) then g_NTGoals = Coop_NW_Objectives(); end");
	const char *sz = 0;
	if (!TGame()->GetSystem()->GetIScriptSystem()->GetGlobalValue("g_NTGoals", sz))
		sz = 0;
	s_n = THash(sz);
	return s_n;
}

static unsigned short TPack(float f) { return (unsigned short)CLAMP((f + 500.0f) * 8.0f, 0.0f, 65535.0f); }
static float TUnpack(unsigned short n) { return n / 8.0f - 500.0f; }

// (one block of bytes per message: the size is known)
struct SOut
{
	BYTE buf[880];
	int n;
	SOut() : n(0) {}
	bool Put(const void *p, int nSize)
	{
		if (n + nSize > (int)sizeof(buf))
			return false;
		memcpy(buf + n, p, nSize);
		n += nSize;
		return true;
	}
	bool Send(int nTo)
	{
		CStream stm;
		stm.WriteBits(buf, n * 8);
		return CoopNetSend(nTo, eNetTest, stm);
	}
};

struct SIn
{
	BYTE buf[904];
	int n, nAt;
	SIn(CStream &stm) : n(0), nAt(0)
	{
		int nBits = (int)stm.GetSize() - (int)stm.GetReadPos();
		if (nBits > 0 && nBits <= 900 * 8 && stm.ReadBits(buf, nBits))
			n = nBits / 8;
	}
	bool Get(void *p, int nSize)
	{
		if (nAt + nSize > n)
			return false;
		memcpy(p, buf + nAt, nSize);
		nAt += nSize;
		return true;
	}
};

//////////////////////////////////////////////////////////////////////
// The joined PC.
//////////////////////////////////////////////////////////////////////
static float  s_fStateAt = 0, s_fThingsAt = 0;
static void CarPedals(float fNow);              // CoopNetTestCars.inl
static int    s_nThing = 0;
static float  s_fBackAt = 0;          // left for a test: joins again then
static string s_szBackTo;
static float  s_fLeaveAt = 0;
static string s_szWasPad;

static void CarAnswer(EntityId id);      // CoopNetTestCars.inl
struct SRepCar;
static void OnCar(const SRepCar &c);
static void OnCarIn(SIn &in);
static void CarPicHere(int nStep, const char *szName);
// CoopNetTestRare.inl
static int   MemUsed();
static void  NotesSend();
static void  OnNote(SIn &in);
static void  RareVarHere(int i, float f);
static void  RareRestore();
static void  OwnStart(int nWho);
static bool  OwnRuns();
static void  WatchStart(float f);
static void  WatchFrame();
static void  KeepFrame();
static void  BodyWatchHere(float f);
static string s_szKept;                // host: what a joined PC said about that
static float s_fKeepUntil = 0;        // a test runs on the host: join again by itself till then
static float s_fQuietAt = -100.0f;    // this PC said "the host's game is not answering"

static void SendThings(const unsigned short *pIdx, int n)
{
	SCoopLevelLook look[kThings];
	n = min(n, kThings);
	CoopNetLevelLook(pIdx, n, look);
	SOut out;
	unsigned char nKind = eTThings, nN = (unsigned char)n;
	out.Put(&nKind, 1);
	out.Put(&nN, 1);
	for (int k = 0; k < n; k++)
	{
		SRepThing t;
		t.i = pIdx[k];
		t.nFlags = (look[k].bGone ? RT_GONE : 0) | (look[k].bHidden ? RT_HIDDEN : 0) | (look[k].bPlaced ? RT_PLACED : 0);
		t.nState = (unsigned short)THash(look[k].szState);
		t.v[0] = TPack(look[k].v.x);
		t.v[1] = TPack(look[k].v.y);
		t.v[2] = TPack(look[k].v.z);
		out.Put(&t, sizeof(t));
	}
	out.Send(0);
}

void CCoopManager::NetTestReport()
{
	SOut out;
	unsigned char nKind = eTState;
	out.Put(&nKind, 1);
	SRepHead h;
	memset(&h, 0, sizeof(h));
	const char *szLevel = m_pGame->GetLevelName();
	strncpy(h.szLevel, szLevel ? szLevel : "", sizeof(h.szLevel) - 1);
	CPlayer *pMe = GetPlayer(GetP1Id());
	h.nFlags = (m_pGame->m_bMenuOverlay ? RH_MENU : 0) | (IsCutscene() ? RH_CUT : 0) | (IsVideoUp() ? RH_VIDEO : 0) | (m_bMenuOpen ? RH_COOPMENU : 0) |
		(pMe && m_bGuest && CoopNetMySlot() >= 0 ? RH_IN : 0) | (CoopSeconds() - s_fQuietAt < 20.0f ? RH_QUIET : 0);
	h.nMem = (short)MemUsed();
	if (h.nFlags & RH_IN)
		NotesSend();
	h.nFps = (unsigned char)CLAMP(m_pGame->GetSystem()->GetITimer()->GetFrameRate(), 0.0f, 255.0f);
	h.nGoals = TGoals();
	Vec3 vMe(0, 0, 0);
	if (pMe)
	{
		h.nHealth = (short)pMe->m_stats.health;
		h.nArmor = (short)pMe->m_stats.armor;
		h.nClip = (short)pMe->m_stats.ammo_in_clip;
		vMe = pMe->GetEntity()->GetPos();
	}
	std::vector<SRepPlayer> players;
	for (int l = 0; l < COOP_MAX_PLAYERS && pMe; l++)
	{
		SCoopPlayer &p = m_players[l];
		EntityId id = l == 0 ? GetP1Id() : p.id;
		CPlayer *pi = p.bActive || l == 0 ? GetPlayer(id) : 0;
		if (!pi || !pi->GetEntity())
			continue;
		SRepPlayer r;
		r.nSlot = (unsigned char)NetSlot(l);
		r.nFlags = RP_THERE | (p.bDowned ? RP_DOWN : 0) | (p.bRagdoll ? RP_LIMP : 0) | (pi->IsAlive() ? RP_ALIVE : 0) |
			(pi->GetEntity()->IsHidden() ? RP_HIDDEN : 0) | (pi->m_CurStance == CPlayer::eCrouch ? RP_CROUCH : 0) |
			((l == 0 && GetPlayerCount() < 2 ? m_bGameBinoc : p.bBinoc) ? RP_BINOC : 0) |
			(pi->m_bLightOn ? RP_LIGHT : 0) | (p.bHeat ? RP_HEAT : 0) | (pi->m_stats.onLadder ? RP_LADDER : 0);
		r.idBody = (unsigned short)id;
		IEntity *pSeat = pi->m_pVehicle ? pi->m_pVehicle->GetEntity() : CoopNetRideOf(id);
		r.idSeat = pSeat ? (unsigned short)pSeat->GetId() : (unsigned short)p.idRide;
		r.nWeapon = TWeapon(pi);
		Vec3 v = pi->GetEntity()->GetPos();
		r.v[0] = v.x; r.v[1] = v.y; r.v[2] = v.z;
		players.push_back(r);
	}
	// The people around me, the nearest first.
	std::vector<std::pair<float, SRepPerson> > people;
	IEntityItPtr pIt = m_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
	IEntity *pE;
	while (pMe && (pE = pIt->Next()) != 0)
	{
		CPlayer *pi = pE->IsGarbage() ? 0 : TPlayer(pE);
		if (!pi && TNade(pE) && (pE->GetPos() - vMe).Length() < kPeopleRange && h.nNades < 255)
			h.nNades++;
		if (!pi || GetSlotOfEntity(pE->GetId()) >= 0 || pE->GetId() == GetP1Id())
			continue;
		Vec3 v = pE->GetPos();
		float d = (v - vMe).Length();
		if (d > kPeopleRange)
			continue;
		SRepPerson r;
		r.id = (unsigned short)pE->GetId();
		r.nFlags = (pi->IsAlive() ? RP_ALIVE : 0) | (pE->IsHidden() ? RP_HIDDEN : 0);
		r.v[0] = TPack(v.x); r.v[1] = TPack(v.y); r.v[2] = TPack(v.z);
		size_t k = 0;
		while (k < people.size() && people[k].first <= d)
			k++;
		if (k < (size_t)kPeople)
			people.insert(people.begin() + k, std::pair<float, SRepPerson>(d, r));
		if (people.size() > (size_t)kPeople)
			people.pop_back();
	}
	// (farther ones: a few at a time)
	{
		static int s_nFarId = 0;
		std::map<int, IEntity *> all;
		pIt = m_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
		while (pMe && (pE = pIt->Next()) != 0)
			if (!pE->IsGarbage() && TPlayer(pE) && GetSlotOfEntity(pE->GetId()) < 0 && pE->GetId() != GetP1Id() && !((pE->GetPos() - vMe).Length() <= kPeopleRange))
				all[(int)pE->GetId()] = pE;
		std::map<int, IEntity *>::iterator it = all.upper_bound(s_nFarId);
		for (int k = 0; k < min(kFarPeople, (int)all.size()); k++, ++it)
		{
			if (it == all.end())
				it = all.begin();
			s_nFarId = it->first;
			SRepPerson r;
			r.id = (unsigned short)it->first;
			r.nFlags = (TPlayer(it->second)->IsAlive() ? RP_ALIVE : 0) | (it->second->IsHidden() ? RP_HIDDEN : 0);
			Vec3 v = it->second->GetPos();
			r.v[0] = TPack(v.x); r.v[1] = TPack(v.y); r.v[2] = TPack(v.z);
			people.push_back(std::pair<float, SRepPerson>(kPeopleRange, r));
		}
	}
	h.nPlayers = (unsigned char)players.size();
	h.nPeople = (unsigned char)people.size();
	out.Put(&h, sizeof(h));
	for (size_t i = 0; i < players.size(); i++)
		out.Put(&players[i], sizeof(SRepPlayer));
	for (size_t i = 0; i < people.size(); i++)
		out.Put(&people[i].second, sizeof(SRepPerson));
	out.Send(0);

	// The use texts on this PC's views, when they change.
	static string s_szSaid[COOP_MAX_PLAYERS];
	static float s_fSaidAt[COOP_MAX_PLAYERS] = { 0 };
	float fNow = CoopSeconds();
	for (int l = 0; l < COOP_MAX_PLAYERS && pMe; l++)
	{
		if (l > 0 && !CoopNetCouchOf(l))
			continue;
		if (s_szSaid[l] == m_szShownRaw[l] && fNow - s_fSaidAt[l] < 2.0f && fNow >= s_fSaidAt[l])
			continue;
		s_szSaid[l] = m_szShownRaw[l];
		s_fSaidAt[l] = fNow;
		STextIs t;
		memset(&t, 0, sizeof(t));
		t.nSlot = (unsigned char)NetSlot(l);
		strncpy(t.szRaw, m_szShownRaw[l].c_str(), sizeof(t.szRaw) - 1);
		strncpy(t.szShown, m_szShown[l].c_str(), sizeof(t.szShown) - 1);
		strncpy(t.szButton, CoopButtonName(PadBind(l, COOP_ACT_WEAPON), PadTypeOf(l)), sizeof(t.szButton) - 1);
		SOut o2;
		nKind = eTText;
		o2.Put(&nKind, 1);
		o2.Put(&t, sizeof(t));
		o2.Send(0);
	}
}

// The host's test asks this PC for something.
void CCoopManager::NetTestDo(int nWhat, const void *pData, int nSize)
{
	struct SReader { const BYTE *p; int n; bool Get(void *q, int k) { if (k > n) return false; memcpy(q, p, k); p += k; n -= k; return true; } } in = { (const BYTE *)pData, nSize };
	int l = CoopNetForLocal();
	if (l < 0 || l >= COOP_MAX_PLAYERS)
		return;
	switch (nWhat)
	{
	case eTPad:
	{
		unsigned int nActions = 0, nButtons = 0;
		float fSec = 0, st[4];
		if (!in.Get(&nActions, 4) || !in.Get(&nButtons, 4) || !in.Get(&fSec, 4) || !in.Get(st, sizeof(st)))
			return;
		int nPad = m_players[l].nPad;
		if (nPad < 0 || nPad >= COOP_MAX_PADS)
		{
			// (nobody has a controller here: one that only the test holds)
			nPad = l;
			m_players[l].nPad = nPad;
			if (l > 0)
				CoopNetCouchSetPad(l, nPad);
		}
		for (int a = 0; a < COOP_ACT_COUNT; a++)
			if (nActions & (1u << a))
				nButtons |= PadBind(l, a);
		m_input.Simulate(nPad, nButtons, CLAMP(fSec, 0.0f, 30.0f), st);
		break;
	}
	case eTLook:
	{
		float a[2];
		if (!in.Get(a, sizeof(a)) || !(a[0] > -90.0f && a[0] < 90.0f) || !(a[1] > -1000.0f && a[1] < 1000.0f))
			return;
		Vec3 vAng(a[0], 0, a[1]);
		if (l == 0 && m_pGame->m_pClient)
			m_pGame->m_pClient->m_PlayerProcessingCmd.SetDeltaAngles(vAng);
		else if (l > 0)
			m_players[l].cmd.SetDeltaAngles(vAng);
		break;
	}
	case eTLeave:
	{
		float f = 0;
		SCoopNetStatus st;
		CoopNetGetStatus(st);
		if (!in.Get(&f, 4) || !st.szHost[0])
			return;
		s_szBackTo = st.szHost;
		s_fBackAt = CoopSeconds() + 0.5f + CLAMP(f, 0.0f, 600.0f);
		s_fLeaveAt = CoopSeconds() + 0.2f;
		CoopTrack("net test: leaves the game, joins again after %.0f s", f);
		break;
	}
	case eTLost:
		CoopTrack("net test: the connection is cut");
		if (m_pGame->m_pClient)
			s_fLeaveAt = -1.0f;
		break;
	case eTStill:
	{
		float f = 0;
		if (!in.Get(&f, 4))
			return;
		f = CLAMP(f, 0.0f, 90.0f);
		CoopTrack("net test: this PC stands still for %.0f s", f);
		Sleep((DWORD)(f * 1000.0f));
		break;
	}
	case eTAsk:
	{
		unsigned char n = 0;
		unsigned short idx[kThings];
		if (in.Get(&n, 1) && n <= kThings && in.Get(idx, n * 2))
			SendThings(idx, n);
		break;
	}
	case eTCar:
	{
		unsigned int id = 0;
		if (in.Get(&id, 4))
			CarAnswer((EntityId)id);
		break;
	}
	case eTKeep:
	{
		float f = 0;
		SCoopNetStatus st;
		CoopNetGetStatus(st);
		if (!in.Get(&f, 4))
			return;
		s_fKeepUntil = f > 0 && st.szHost[0] ? CoopSeconds() + CLAMP(f, 0.0f, 3600.0f) : 0.0f;
		if (st.szHost[0])
			s_szBackTo = st.szHost;
		break;
	}
	case eTVar:
	{
		float a[2];
		if (in.Get(a, sizeof(a)))
			RareVarHere((int)a[0], a[1]);
		break;
	}
	case eTBody:
	{
		float f = 0;
		if (in.Get(&f, 4))
			BodyWatchHere(f);
		break;
	}
	case eTBreak:
		g_pCoop->BreakBody(0);
		break;
	case eTOwn:
	case eTWatch:
	{
		float f = 0;
		SCoopNetStatus st;
		CoopNetGetStatus(st);
		if (!in.Get(&f, 4) || !st.szHost[0])
			return;
		s_szBackTo = st.szHost;
		s_fLeaveAt = CoopSeconds() + 0.2f;
		if (nWhat == eTOwn)
			OwnStart(1);
		else
		{
			s_fBackAt = CoopSeconds() + 1.5f;
			WatchStart(CLAMP(f, 10.0f, 600.0f));
		}
		break;
	}
	case eTCarPic:
	{
		unsigned char nStep = 0;
		char szName[48];
		if (!in.Get(&nStep, 1) || !in.Get(szName, sizeof(szName)))
			return;
		szName[sizeof(szName) - 1] = 0;
		CarPicHere(nStep, szName);
		break;
	}
	}
}

static void ClientFrame()
{
	float fNow = CoopSeconds();
	IConsole *pConsole = TGame()->GetSystem()->GetIConsole();
	ICVar *pJoin = pConsole->GetCVar("coop_online_join");
	if (s_fLeaveAt != 0 && (s_fLeaveAt < 0 || fNow >= s_fLeaveAt))
	{
		bool bLost = s_fLeaveAt < 0;
		s_fLeaveAt = 0;
		if (bLost && TGame()->m_pClient)
			TGame()->m_pClient->XDisconnect("@ServerTimeout");
		else if (pJoin)
			pJoin->Set("leave");
		return;
	}
	if (s_fBackAt > 0 && fNow >= s_fBackAt && !CoopNetClient() && pJoin)
	{
		s_fBackAt = 0;
		CoopTrack("net test: joins %s again", s_szBackTo.c_str());
		pJoin->Set(s_szBackTo.c_str());
	}
	WatchFrame();
	KeepFrame();
	{
		SCoopNetStatus st;
		CoopNetGetStatus(st);
		if (st.nState == 3 && st.fSilent > 4.0f)     // (as CCoopManager::OnlineBanner)
			s_fQuietAt = fNow;
	}
	if (!CoopNetClient() || !g_pCoop || !TGame()->m_pClient || !TGame()->m_pClient->IsConnected() || TGame()->IsLoadingLevelFromFile())
		return;
	if (fNow >= s_fStateAt || s_fStateAt - fNow > 1.0f)
	{
		s_fStateAt = fNow + kStateEvery;
		g_pCoop->NetTestReport();
	}
	CarPedals(fNow);
	if ((fNow >= s_fThingsAt || s_fThingsAt - fNow > 1.0f) && TEntity(TGame()->m_pClient->GetPlayerId()))
	{
		s_fThingsAt = fNow + kThingsEvery;
		int nAll = CoopNetLevelCount(), n = min(nAll, kThings);
		unsigned short idx[kThings];
		for (int k = 0; k < n; k++)
		{
			if (s_nThing >= nAll)
				s_nThing = 0;
			idx[k] = (unsigned short)s_nThing++;
		}
		if (n)
			SendThings(idx, n);
	}
}

//////////////////////////////////////////////////////////////////////
// The host: what the joined PCs show, against what is here.
//////////////////////////////////////////////////////////////////////
enum { CAT_PLAYERS = 0, CAT_PEOPLE, CAT_THINGS, CAT_GOALS, CAT_OTHER, CAT_COUNT };
static const char *s_catName[CAT_COUNT] = { "players", "enemies and other people", "things of the level", "objectives", "menu and cutscene" };

struct SDiff
{
	int    nCat;
	float  fFirst, fLast;
	bool   bSaid;
	string szText;
};
typedef std::map<string, SDiff> DiffMap;

struct SRepIn                                   // the last report of a PC
{
	float fAt;                                  // 0 = none yet
	SRepHead h;
	SRepPlayer players[COOP_MAX_PLAYERS];
	std::vector<SRepPerson> people;
};

static STextIs s_text[COOP_MAX_PLAYERS];        // the use text each joined player reads
static float   s_fTextAt[COOP_MAX_PLAYERS];
static SRepIn  s_rep[COOP_MAX_PLAYERS];         // by the slot of the PC's first player
static DiffMap s_diff[COOP_MAX_PLAYERS];
static std::vector<unsigned short> s_again[COOP_MAX_PLAYERS];   // things to look at again
static float   s_fAgainAt[COOP_MAX_PLAYERS];
static float   s_fQuiet = 0;                    // nothing is compared before this
static int     s_nSyncLevel = -1;
static int     s_nCount[CAT_COUNT], s_nReports = 0, s_nThingsSeen = 0, s_nFarSeen = 0, s_nLowFps = 255;
static float   s_fWorst[CAT_COUNT];
static std::map<string, bool> s_stateSaid;
static string  s_szSumLevel;

static void DiffNote(int nPC, int nCat, const string &szKey, bool bDiffers, float fLimit, const char *szFmt, ...)
{
	DiffMap &m = s_diff[nPC];
	DiffMap::iterator it = m.find(szKey);
	float fNow = CoopSeconds();
	if (!bDiffers)
	{
		if (it == m.end())
			return;
		float f = fNow - it->second.fFirst;
		if (it->second.bSaid)
			CoopTrack("SYNC P%d's PC: the same again after %.1f s: %s", nPC + 1, f, it->second.szText.c_str());
		if (it->second.bSaid && f > s_fWorst[nCat])
			s_fWorst[nCat] = f;
		m.erase(it);
		return;
	}
	char sz[300];
	va_list va;
	va_start(va, szFmt);
	_vsnprintf(sz, sizeof(sz), szFmt, va);
	va_end(va);
	sz[sizeof(sz) - 1] = 0;
	if (it == m.end())
	{
		SDiff d;
		d.nCat = nCat;
		d.fFirst = d.fLast = fNow;
		d.bSaid = false;
		d.szText = sz;
		m[szKey] = d;
		return;
	}
	it->second.fLast = fNow;
	if (!it->second.bSaid)
	{
		it->second.szText = sz;
		if (fNow - it->second.fFirst >= fLimit)
		{
			it->second.bSaid = true;
			s_nCount[nCat]++;
			if (s_nCount[nCat] <= 60)
				CoopTrack("SYNC P%d's PC: DIFFERENT for %.1f s: %s", nPC + 1, fNow - it->second.fFirst, sz);
		}
	}
}

// (somebody the report does not name any more: no longer near)
static void DiffForget(int nPC, int nCat, float fAge)
{
	float fNow = CoopSeconds();
	for (DiffMap::iterator it = s_diff[nPC].begin(); it != s_diff[nPC].end();)
	{
		if (it->second.nCat == nCat && fNow - it->second.fLast > fAge)
			s_diff[nPC].erase(it++);
		else
			++it;
	}
}

static int DiffOpen(int nPC, unsigned int nCats, string *pText)
{
	int n = 0;
	for (DiffMap::iterator it = s_diff[nPC].begin(); it != s_diff[nPC].end(); ++it)
		if ((nCats & (1u << it->second.nCat)) && it->second.bSaid)
		{
			if (pText && n < 4)
				*pText += (n ? "; " : "") + it->second.szText;
			n++;
		}
	return n;
}

void CoopNetTestSum(const char *szWhat)
{
	if (s_nReports < 8)
		return;
	string szBad;
	char sz[160];
	int nHard = 0;
	for (int c = 0; c < CAT_COUNT; c++)
	{
		if (!s_nCount[c])
			continue;
		if (c != CAT_THINGS)
			nHard += s_nCount[c];
		_snprintf(sz, sizeof(sz), "%s%s %d (up to %.1f s)", szBad.empty() ? "" : ", ", s_catName[c], s_nCount[c], s_fWorst[c]);
		sz[sizeof(sz) - 1] = 0;
		szBad += sz;
	}
	CoopTrack("SYNC %s %s: %s - %d reports, %d looks at things of the level, %d at people farther than 45 m, lowest %d frames/s there%s%s", s_szSumLevel.c_str(), szWhat, nHard ? "FAIL" : "PASS", s_nReports,
		s_nThingsSeen, s_nFarSeen, s_nLowFps, szBad.empty() ? ", no differences" : ", differences: ", szBad.c_str());
	memset(s_nCount, 0, sizeof(s_nCount));
	memset(s_fWorst, 0, sizeof(s_fWorst));
	s_nReports = s_nThingsSeen = s_nFarSeen = 0;
	s_nLowFps = 255;
}

static void SyncClear()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		s_diff[i].clear();
		s_again[i].clear();
	}
}

// Can the two be compared now?
bool CCoopManager::NetTestCompares()
{
	if (!CoopNetHosting() || !IsGameRunning() || CoopNetWaiting() || m_pGame->IsLoadingLevelFromFile() || !m_pGame->m_pClient)
		return false;
	return CoopSeconds() >= s_fQuiet;
}

void CCoopManager::NetTestCompare(int nPC)
{
	SRepIn &r = s_rep[nPC];
	s_nReports++;
	const char *szLevel = m_pGame->GetLevelName();
	bool bIn = (r.h.nFlags & RH_IN) != 0;
	DiffNote(nPC, CAT_OTHER, "level", szLevel && stricmp(szLevel, r.h.szLevel) != 0, 10.0f, "level %s, here %s", r.h.szLevel, szLevel ? szLevel : "?");
	DiffNote(nPC, CAT_OTHER, "in", !bIn, 15.0f, "their player is not in the game");
	if (!bIn)
		return;
	bool bCut = IsCutscene(), bCutThere = (r.h.nFlags & RH_CUT) != 0;
	DiffNote(nPC, CAT_OTHER, "cut", bCut != bCutThere, 5.0f, "cutscene %s, here %s", bCutThere ? "on" : "off", bCut ? "on" : "off");
	DiffNote(nPC, CAT_OTHER, "menu", (r.h.nFlags & RH_MENU) && !(r.h.nFlags & RH_VIDEO) && !m_pGame->m_bMenuOverlay && !bCut, 20.0f, "a menu is open");
	if (bCut || bCutThere || IsVideoUp() || (r.h.nFlags & RH_VIDEO))
	{
		s_fQuiet = CoopSeconds() + 1.5f;
		return;
	}
	if (r.h.nFps && r.h.nFps < s_nLowFps)
		s_nLowFps = r.h.nFps;
	unsigned int nGoals = TGoals();
	DiffNote(nPC, CAT_GOALS, "goals", nGoals != r.h.nGoals, 5.0f, "the list of objectives");
	char szKey[64];
	for (int n = 0; n < COOP_MAX_PLAYERS; n++)
	{
		SCoopPlayer &p = m_players[n];
		EntityId id = n == 0 ? GetP1Id() : p.id;
		CPlayer *pi = p.bActive || n == 0 ? GetPlayer(id) : 0;
		if (pi && !pi->GetEntity())
			pi = 0;
		SRepPlayer &q = r.players[n];
		bool bThere = (q.nFlags & RP_THERE) != 0;
		_snprintf(szKey, sizeof(szKey), "p%d there", n);
		if (n > 0 && p.bRemote && !CoopNetSlot(n))
			continue;                                  // (away: their place is kept)
		DiffNote(nPC, CAT_PLAYERS, szKey, bThere != (pi != 0), 5.0f, "P%d is %s, here %s", n + 1, bThere ? "in the level" : "not in the level", pi ? "in it" : "not");
		if (!pi || !bThere)
			continue;
		_snprintf(szKey, sizeof(szKey), "p%d body", n);
		DiffNote(nPC, CAT_PLAYERS, szKey, (unsigned short)id != q.idBody, 3.0f, "P%d is another body (%d, here %d)", n + 1, q.idBody, (int)id);
		bool bDown = (q.nFlags & RP_DOWN) != 0, bAlive = (q.nFlags & RP_ALIVE) != 0;
		_snprintf(szKey, sizeof(szKey), "p%d down", n);
		DiffNote(nPC, CAT_PLAYERS, szKey, bDown != p.bDowned || bAlive != pi->IsAlive(), 2.0f, "P%d is %s%s, here %s%s", n + 1, bDown ? "down" : "up", bAlive ? "" : " (dead)",
			p.bDowned ? "down" : "up", pi->IsAlive() ? "" : " (dead)");
		_snprintf(szKey, sizeof(szKey), "p%d limp", n);
		DiffNote(nPC, CAT_PLAYERS, szKey, ((q.nFlags & RP_LIMP) != 0) != (p.bDowned && p.bRagdoll), 3.0f, "P%d's body is %s, here %s", n + 1, q.nFlags & RP_LIMP ? "limp" : "standing",
			p.bDowned && p.bRagdoll ? "limp" : "standing");
		bool bHidden = pi->GetEntity()->IsHidden();
		_snprintf(szKey, sizeof(szKey), "p%d hidden", n);
		DiffNote(nPC, CAT_PLAYERS, szKey, ((q.nFlags & RP_HIDDEN) != 0) != bHidden, 3.0f, "P%d is %s, here %s", n + 1, q.nFlags & RP_HIDDEN ? "hidden" : "shown", bHidden ? "hidden" : "shown");
		EntityId idSeat = pi->m_pVehicle && pi->m_pVehicle->GetEntity() ? pi->m_pVehicle->GetEntity()->GetId() : p.idRide;
		_snprintf(szKey, sizeof(szKey), "p%d seat", n);
		DiffNote(nPC, CAT_PLAYERS, szKey, (unsigned short)idSeat != q.idSeat, 3.0f, "P%d sits in %d, here in %d (0 = on foot)", n + 1, q.idSeat, (int)idSeat);
		unsigned int nWeapon = TWeapon(pi);
		_snprintf(szKey, sizeof(szKey), "p%d weapon", n);
		DiffNote(nPC, CAT_PLAYERS, szKey, !p.bDowned && !bDown && !idSeat && !q.idSeat && nWeapon != q.nWeapon, 3.0f, "P%d has %s in hand, here %s", n + 1,
			TWeaponName(q.nWeapon), TWeaponName(nWeapon));
		Vec3 v = pi->GetEntity()->GetPos(), w(q.v[0], q.v[1], q.v[2]), vVel(0, 0, 0);
		IEntity *pMoves = idSeat ? TEntity(idSeat) : pi->GetEntity();
		pe_status_dynamics sd;
		if (pMoves && pMoves->GetPhysics() && pMoves->GetPhysics()->GetStatus(&sd))
			vVel = sd.v;
		// (a joined player's body here is put where their PC says: falling off Pier's cliff on run 540
		// its own speed stayed near 0, and the picture 0.1 s behind counted as a wrong place. So also
		// by the way it really went since the last look.)
		static Vec3 s_vSeen[COOP_MAX_PLAYERS];
		static float s_fSeen[COOP_MAX_PLAYERS], s_fSpeed[COOP_MAX_PLAYERS];
		const float fSeenNow = CoopSeconds(), fAgo = fSeenNow - s_fSeen[n];
		if (fAgo < 0 || fAgo > 0.15f)
		{
			float fWent = (v - s_vSeen[n]).Length();
			s_fSpeed[n] = fAgo > 0 && fAgo < 1.0f && fWent < 60.0f * fAgo ? fWent / fAgo : 0;
			s_vSeen[n] = v;
			s_fSeen[n] = fSeenNow;
		}
		float fOff = (v - w).Length(), fMay = (p.bDowned ? 2.0f : 1.2f) + 0.6f * max(vVel.Length(), s_fSpeed[n]);
		_snprintf(szKey, sizeof(szKey), "p%d pos", n);
		DiffNote(nPC, CAT_PLAYERS, szKey, fOff > fMay, 2.0f, "P%d is %.1f m away from where they are here (%.1f %.1f %.1f, here %.1f %.1f %.1f)", n + 1, fOff, w.x, w.y, w.z, v.x, v.y, v.z);
		if (n == nPC)
		{
			DiffNote(nPC, CAT_PLAYERS, "health", !p.bDowned && !bDown && (abs(r.h.nHealth - pi->m_stats.health) > 2 || abs(r.h.nArmor - pi->m_stats.armor) > 2), 2.5f,
				"P%d's own health %d and armor %d, here %d and %d", n + 1, r.h.nHealth, r.h.nArmor, pi->m_stats.health, pi->m_stats.armor);
			DiffNote(nPC, CAT_PLAYERS, "clip", !p.bDowned && !bDown && !idSeat && nWeapon == q.nWeapon && nWeapon && abs(r.h.nClip - pi->m_stats.ammo_in_clip) > 1, 3.0f,
				"P%d's own clip has %d, here %d", n + 1, r.h.nClip, pi->m_stats.ammo_in_clip);
		}
	}
	// The people there.
	std::map<int, bool> named;
	CPlayer *pThem = GetPlayer(m_players[nPC].id);
	Vec3 vThem = pThem && pThem->GetEntity() ? pThem->GetEntity()->GetPos() : Vec3(0, 0, 0);
	for (size_t k = 0; k < r.people.size(); k++)
	{
		SRepPerson &q = r.people[k];
		named[q.id] = true;
		IEntity *pE = TEntity(q.id);
		CPlayer *pi = TPlayer(pE);
		bool bAlive = (q.nFlags & RP_ALIVE) != 0, bHidden = (q.nFlags & RP_HIDDEN) != 0;
		Vec3 w(TUnpack(q.v[0]), TUnpack(q.v[1]), TUnpack(q.v[2]));
		_snprintf(szKey, sizeof(szKey), "e%d ghost", q.id);
		DiffNote(nPC, CAT_PEOPLE, szKey, !pi && !bHidden, 5.0f, "somebody (%d, %s) at %.1f %.1f %.1f who is not in the level here", q.id, bAlive ? "alive" : "dead", w.x, w.y, w.z);
		if (!pi)
			continue;
		bool bHere = pi->IsAlive(), bHiddenHere = pE->IsHidden();
		_snprintf(szKey, sizeof(szKey), "e%d hidden", q.id);
		DiffNote(nPC, CAT_PEOPLE, szKey, bHidden != bHiddenHere, 4.0f, "%s is %s, here %s", pE->GetName(), bHidden ? "hidden" : "shown", bHiddenHere ? "hidden" : "shown");
		if (bHidden || bHiddenHere)
			continue;
		_snprintf(szKey, sizeof(szKey), "e%d alive", q.id);
		DiffNote(nPC, CAT_PEOPLE, szKey, bAlive != bHere, 3.0f, "%s is %s, here %s", pE->GetName(), bAlive ? "alive" : "dead", bHere ? "alive" : "dead");
		if (!bAlive || !bHere)
			continue;
		Vec3 v = pE->GetPos();
		float fOff = (v - w).Length();
		// (somebody nobody has seen yet sleeps: the entity stands, only its body moves, and the
		// body's place is what the others get; 7.2 m for inhouse1 in Training)
		pe_status_pos sp;
		if (!pE->IsBound() && !pi->GetVehicle() && pE->GetPhysics() && pE->GetPhysics()->GetType() == PE_LIVING && pE->GetPhysics()->GetStatus(&sp))
			fOff = min(fOff, ((Vec3)sp.pos - w).Length());
		bool bFar = pThem && (w - vThem).Length() > kPeopleRange;
		if (bFar)
			s_nFarSeen++;
		_snprintf(szKey, sizeof(szKey), "e%d pos", q.id);
		if (q.v[0] == 65535 && q.v[1] == 65535)
		{
			DiffNote(nPC, CAT_PEOPLE, szKey, true, 3.0f, "%s has no real place there (not a number)", pE->GetName());
			continue;
		}
		DiffNote(nPC, CAT_PEOPLE, szKey, fOff > (bFar ? 8.0f : 4.0f), bFar ? 7.0f : 3.0f, "%s is %.1f m away from where they are here (%.1f %.1f %.1f, here %.1f %.1f %.1f%s)", pE->GetName(), fOff,
			w.x, w.y, w.z, v.x, v.y, v.z, pE->IsBound() ? ", in a seat" : "");
	}
	int nNear = 0;
	for (size_t k = 0; k < r.people.size() && pThem; k++)
		nNear += (Vec3(TUnpack(r.people[k].v[0]), TUnpack(r.people[k].v[1]), TUnpack(r.people[k].v[2])) - vThem).Length() < kPeopleRange + 3.0f;
	if (nNear < kPeople && pThem)
	{
		IEntityItPtr pIt = m_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
		IEntity *pE;
		while ((pE = pIt->Next()) != 0)
		{
			CPlayer *pi = pE->IsGarbage() || pE->IsHidden() ? 0 : TPlayer(pE);
			if (!pi || !pi->IsAlive() || GetSlotOfEntity(pE->GetId()) >= 0 || pE->GetId() == GetP1Id() || (pE->GetPos() - vThem).Length() > kPeopleRange - 12.0f)
				continue;
			_snprintf(szKey, sizeof(szKey), "e%d missing", (int)pE->GetId());
			DiffNote(nPC, CAT_PEOPLE, szKey, !named[(unsigned short)pE->GetId()], 4.0f, "%s (alive, %.0f m from P%d) is missing", pE->GetName(), (pE->GetPos() - vThem).Length(), nPC + 1);
		}
	}
	DiffForget(nPC, CAT_PEOPLE, 3.0f);
}

void CCoopManager::NetTestThings(int nPC, const void *pData, int nThings)
{
	const SRepThing *t = (const SRepThing *)pData;
	unsigned short idx[kThings];
	SCoopLevelLook look[kThings];
	nThings = min(nThings, kThings);
	for (int k = 0; k < nThings; k++)
		idx[k] = t[k].i;
	CoopNetLevelLook(idx, nThings, look);
	s_nThingsSeen += nThings;
	char szKey[64];
	for (int k = 0; k < nThings; k++)
	{
		SCoopLevelLook &l = look[k];
		if (!l.szClass)
			continue;                                  // (another list there, or not to be compared now)
		bool bGone = (t[k].nFlags & RT_GONE) != 0, bHidden = (t[k].nFlags & RT_HIDDEN) != 0;
		Vec3 w(TUnpack(t[k].v[0]), TUnpack(t[k].v[1]), TUnpack(t[k].v[2]));
		bool bOpen = false;
		if (!l.bPickup && !l.bPerson)
		{
			_snprintf(szKey, sizeof(szKey), "t%d gone", t[k].i);
			bool b = (bGone || bHidden) != (l.bGone || l.bHidden);
			bOpen = bOpen || b;
			DiffNote(nPC, CAT_THINGS, szKey, b, 5.0f, "%s (%s) is %s, here %s", l.szName, l.szClass, bGone ? "gone" : bHidden ? "hidden" : "shown", l.bGone ? "gone" : l.bHidden ? "hidden" : "shown");
			_snprintf(szKey, sizeof(szKey), "t%d pos", t[k].i);
			float fOff = (l.v - w).Length();
			b = !b && !bGone && !bHidden && l.bPlaced && (t[k].nFlags & RT_PLACED) && fOff > 0.6f;
			bOpen = bOpen || b;
			DiffNote(nPC, CAT_THINGS, szKey, b, 5.0f, "%s (%s) is %.1f m away from where it is here", l.szName, l.szClass, fOff);
		}
		if (l.bDoor || l.bPickup)
		{
			// (a pickup: lies there or not; a door: open or shut)
			static const unsigned short s_nActive = (unsigned short)THash("Active");
			unsigned short nHere = (unsigned short)THash(l.szState);
			bool b = !bGone && !l.bGone && (l.bPickup ? (t[k].nState == s_nActive && !bHidden) != (nHere == s_nActive && !l.bHidden) : t[k].nState != nHere);
			bOpen = bOpen || b;
			_snprintf(szKey, sizeof(szKey), "t%d state", t[k].i);
			DiffNote(nPC, CAT_THINGS, szKey, b, 6.0f, "%s (%s) is in another state, here %s", l.szName, l.szClass, l.szState);
		}
		else if (!bGone && !l.bGone && (unsigned short)THash(l.szState) != t[k].nState)
		{
			// (many scripts only run on the host: said once per class, no error)
			string szSaid = string(l.szClass) + "/" + l.szState;
			if (s_stateSaid.size() < 40 && !s_stateSaid[szSaid])
			{
				s_stateSaid[szSaid] = true;
				CoopTrack("sync info: %s (%s) is in state %s here and in another one on P%d's PC", l.szName, l.szClass, l.szState, nPC + 1);
			}
		}
		if (bOpen && s_again[nPC].size() < (size_t)kThings && std::find(s_again[nPC].begin(), s_again[nPC].end(), t[k].i) == s_again[nPC].end())
			s_again[nPC].push_back(t[k].i);
	}
}

static void OnTest(int nFrom, CStream &stm)
{
	SIn in(stm);
	unsigned char nKind = 0;
	if (!g_pCoop || !in.Get(&nKind, 1))
		return;
	if (CoopNetClient())
	{
		if (coop_net_test && coop_net_test->GetIVal() && nKind < eTState)
			g_pCoop->NetTestDo(nKind, in.buf + in.nAt, in.n - in.nAt);
		return;
	}
	if (nFrom < 1 || nFrom >= COOP_MAX_PLAYERS)
		return;
	if (nKind == eTState)
	{
		SRepIn &r = s_rep[nFrom];
		SRepHead h;
		if (!in.Get(&h, sizeof(h)) || h.nPlayers > COOP_MAX_PLAYERS || h.nPeople > kPeople + kFarPeople)
			return;
		h.szLevel[sizeof(h.szLevel) - 1] = 0;
		if (r.fAt <= 0)
			CoopTrack("net test: P%d's PC answers to tests", nFrom + 1);
		r.h = h;
		memset(r.players, 0, sizeof(r.players));
		r.people.clear();
		for (int i = 0; i < h.nPlayers; i++)
		{
			SRepPlayer p;
			if (!in.Get(&p, sizeof(p)))
				return;
			if (p.nSlot < COOP_MAX_PLAYERS)
				r.players[p.nSlot] = p;
		}
		for (int i = 0; i < h.nPeople; i++)
		{
			SRepPerson p;
			if (!in.Get(&p, sizeof(p)))
				return;
			r.people.push_back(p);
		}
		r.fAt = CoopSeconds();
		if (g_pCoop->NetTestCompares())
			g_pCoop->NetTestCompare(nFrom);
		else
			s_diff[nFrom].clear();
	}
	else if (nKind == eTCarIs)
		OnCarIn(in);
	else if (nKind == eTNote)
		OnNote(in);
	else if (nKind == eTText)
	{
		STextIs t;
		if (!in.Get(&t, sizeof(t)) || t.nSlot >= COOP_MAX_PLAYERS)
			return;
		t.szRaw[sizeof(t.szRaw) - 1] = t.szShown[sizeof(t.szShown) - 1] = t.szButton[sizeof(t.szButton) - 1] = 0;
		s_text[t.nSlot] = t;
		s_fTextAt[t.nSlot] = CoopSeconds();
	}
	else if (nKind == eTThings)
	{
		unsigned char n = 0;
		if (in.Get(&n, 1) && n <= kThings && in.nAt + n * (int)sizeof(SRepThing) <= in.n && g_pCoop->NetTestCompares())
			g_pCoop->NetTestThings(nFrom, in.buf + in.nAt, n);
	}
}

//////////////////////////////////////////////////////////////////////
// The host plays a joined player.
//////////////////////////////////////////////////////////////////////
static int PcOf(int nSlot)
{
	return CoopNetCouchMain(nSlot) > 0 ? CoopNetCouchMain(nSlot) : nSlot;
}

static bool Answers(int nSlot)
{
	if (nSlot < 1 || nSlot >= COOP_MAX_PLAYERS || !CoopNetHosting() || !CoopNetSlot(nSlot))
		return false;
	float f = CoopSeconds() - s_rep[PcOf(nSlot)].fAt;
	return s_rep[PcOf(nSlot)].fAt > 0 && f > -1.0f && f < 10.0f;
}

bool CoopNetTestRemote(int nSlot) { return Answers(nSlot); }

bool CoopNetTestText(int nSlot, string &szRaw, string &szShown, string &szButton)
{
	if (!Answers(nSlot) || s_fTextAt[nSlot] <= 0 || CoopSeconds() - s_fTextAt[nSlot] > 5.0f)
		return false;
	szRaw = s_text[nSlot].szRaw;
	szShown = s_text[nSlot].szShown;
	szButton = s_text[nSlot].szButton;
	return true;
}

int CoopNetTestBinoc(int nSlot)
{
	if (!Answers(nSlot))
		return -1;
	const SRepPlayer &r = s_rep[PcOf(nSlot)].players[nSlot];
	return (r.nFlags & RP_THERE) ? ((r.nFlags & RP_BINOC) ? 1 : 0) : -1;
}

struct SPadOut
{
	unsigned int nActions, nButtons;
	float st[4];
	float fCall, fSent, fSec;
	bool  bRuns;             // asked for again and again: let go of when that ends
	// the view
	bool  bLook;
	float a[2];
	float fLook;
};
static SPadOut s_out[COOP_MAX_PLAYERS];

static void SendPad(int nSlot, float fSec)
{
	SPadOut &o = s_out[nSlot];
	SOut out;
	unsigned char nKind = eTPad;
	out.Put(&nKind, 1);
	out.Put(&o.nActions, 4);
	out.Put(&o.nButtons, 4);
	out.Put(&fSec, 4);
	out.Put(o.st, sizeof(o.st));
	out.Send(nSlot);
	o.fSent = CoopSeconds();
	o.fSec = fSec;
}

bool CoopNetTestPad(int nSlot, unsigned int nActions, unsigned int nButtons, float fSec, const float *pSticks)
{
	if (!Answers(nSlot))
		return false;
	SPadOut &o = s_out[nSlot];
	float fNow = CoopSeconds();
	float st[4] = { 0, 0, 0, 0 };
	bool bSame = nActions == o.nActions && nButtons == o.nButtons;
	for (int k = 0; k < 4; k++)
	{
		st[k] = pSticks ? pSticks[k] : 0;
		bSame = bSame && fabsf(st[k] - o.st[k]) < 0.08f;
	}
	bool bStream = fNow - o.fCall < 0.12f && fNow >= o.fCall;      // (the walking calls this every frame)
	o.fCall = fNow;
	if (bStream)
		o.bRuns = true;
	if (bSame && bStream && fNow - o.fSent < 0.08f)
		return true;
	if (!bSame && bStream && !(nActions | nButtons) && !(o.nActions | o.nButtons) && fNow - o.fSent < 0.04f)
		return true;                                              // (next frame)
	o.nActions = nActions;
	o.nButtons = nButtons;
	memcpy(o.st, st, sizeof(st));
	if (!bStream)
		o.bRuns = false;
	SendPad(nSlot, bStream ? max(fSec, 0.3f) : fSec);
	return true;
}

static void SendLook(int nSlot)
{
	SPadOut &o = s_out[nSlot];
	SOut out;
	unsigned char nKind = eTLook;
	out.Put(&nKind, 1);
	out.Put(o.a, sizeof(o.a));
	out.Send(nSlot);
	o.bLook = false;
	o.fLook = CoopSeconds();
}

bool CoopNetTestLook(int nSlot, const Vec3 &vAng)
{
	if (!Answers(nSlot))
		return false;
	SPadOut &o = s_out[nSlot];
	float fNow = CoopSeconds();
	float x = CLAMP(vAng.x, -85.0f, 85.0f), z = CoopAngle180(vAng.z);
	bool bSame = fabsf(o.a[0] - x) < 0.2f && fabsf(CoopAngle180(o.a[1] - z)) < 0.2f;
	if (bSame && !o.bLook && fNow - o.fLook < 0.5f && fNow >= o.fLook)
		return true;
	o.a[0] = x;
	o.a[1] = z;
	o.bLook = true;                    // (sent now, or a moment later)
	if (fNow - o.fLook > 0.05f || fNow < o.fLook)
		SendLook(nSlot);
	return true;
}

static void Ask(int nSlot, unsigned char nKind, float f)
{
	SOut out;
	out.Put(&nKind, 1);
	out.Put(&f, 4);
	out.Send(nSlot);
}

static void HostFrame()
{
	float fNow = CoopSeconds();
	int nLevel = g_pCoop->GetLevelCounter();
	bool bReady = g_pCoop->CoopGameRunning() && !CoopNetWaiting();
	if (nLevel != s_nSyncLevel || !bReady)
	{
		if (nLevel != s_nSyncLevel)
		{
			CoopNetTestSum("until here");
			s_stateSaid.clear();
		}
		s_nSyncLevel = nLevel;
		SyncClear();
		s_fQuiet = fNow + 6.0f;            // (bodies and things are still on their way)
	}
	if (bReady && TGame()->GetLevelName())
		s_szSumLevel = TGame()->GetLevelName();
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		if (!CoopNetSlot(i))
		{
			s_rep[i].fAt = 0;
			s_diff[i].clear();
			s_again[i].clear();
			memset(&s_out[i], 0, sizeof(s_out[i]));
			continue;
		}
		SPadOut &o = s_out[i];
		if (o.bLook && fNow - o.fLook > 0.05f)
			SendLook(i);
		if (o.bRuns && fNow - o.fCall > 0.1f)
		{
			// The walking has stopped: so do they, at once.
			o.bRuns = false;
			o.nActions = o.nButtons = 0;
			memset(o.st, 0, sizeof(o.st));
			SendPad(i, 0.05f);
		}
		if (!s_again[i].empty() && (fNow - s_fAgainAt[i] > 1.0f || fNow < s_fAgainAt[i]))
		{
			s_fAgainAt[i] = fNow;
			SOut out;
			unsigned char nKind = eTAsk, n = (unsigned char)min((int)s_again[i].size(), kThings);
			out.Put(&nKind, 1);
			out.Put(&n, 1);
			out.Put(&s_again[i][0], n * 2);
			out.Send(i);
			s_again[i].clear();             // (whatever still differs comes on the list again)
		}
	}
}

//////////////////////////////////////////////////////////////////////
// Self-test "online".
//////////////////////////////////////////////////////////////////////
enum
{
	NC_SYNC, NC_MOVE, NC_SHOOT, NC_DOWNJ, NC_DOWNH, NC_GUN, NC_MENU, NC_SCREEN, NC_STILL, NC_LEAVEDOWN, NC_LOSTDOWN, NC_LEAVEDRIVE, NC_LEAVEGUN,
	NC_LOADDOWN, NC_LOADDRIVE, NC_LOADDOWNH, NC_LOADAWAY, NC_BLEED, NC_RESPAWN, NC_SCENEDOWN, NC_SCENEDRIVE, NC_SCENEJOIN, NC_SCENENOVOTE, NC_SCENELATE, NC_SCENEDOWNEND, NC_VIDEO, NC_VIDEOHOST,
	NC_STILLHOST, NC_ALLDOWN, NC_LOADTWICE, NC_LOADRIDE, NC_LEAVERIDE, NC_LEAVEREVIVE, NC_NEXTDOWN, NC_NEXTDRIVE,
	NC_NADE, NC_LIGHT, NC_LADDER, NC_LEAVELADDER, NC_LEAVESCENE,
	NC_GUNSEAT, NC_LEAVEGUNSEAT, NC_LOADGUNSEAT,
	// "online:rare" (CoopNetTestRare.inl); those that change the level last
	NC_RARE_FIRST, NC_STILL15 = NC_RARE_FIRST, NC_STILLH15, NC_STILLBOTH, NC_STILL80, NC_STILLDRIVE, NC_STILLRIDE, NC_LEAVEWATER, NC_LEAVEREVIVED, NC_SAMEITEM, NC_SAMEKILL, NC_FPS, NC_CHEATSJ,
	NC_LEAVEHOSTDOWN, NC_JOINLOAD, NC_LOADFAST, NC_THREE, NC_TENLOADS, NC_NEXTSCREEN, NC_JOINLEVEL, NC_TENLEVELS, NC_OWNJ, NC_JOINQUIT, NC_OWNH, NC_RARE_LAST = NC_OWNH, NC_WATERCAR, NC_BROKENBODY,
	NC_ST_FIRST, NC_ST_TAG = NC_ST_FIRST, NC_ST_DROP, NC_ST_HINT, NC_ST_PICKUP, NC_ST_AMMO, NC_ST_HEAL, NC_ST_FF, NC_ST_GUN, NC_ST_WEAPONS, NC_ST_BODIES, NC_ST_RESPAWN, NC_ST_SEATS, NC_ST_GUNSEAT, NC_ST_MIX, NC_COUNT
};
static const struct { const char *szName, *szWhat; bool bAll; } s_cases[NC_COUNT] =
{
	{ "sync", "both PCs show the same while nothing happens", true },
	{ "move", "the joined player walks and crouches", true },
	{ "shoot", "the joined player kills an enemy", true },
	{ "downj", "joined player down, the host revives them", true },
	{ "downh", "host down, the joined player revives them", true },
	{ "gun", "joined player goes down at a mounted gun", true },
	{ "menu", "the host's pause menu is open, the joined player goes on", true },
	{ "screen", "the joined player opens the co-op screen on their PC and closes it, the host plays on", true },
	{ "still", "the joined PC stands still for 6 s in the middle of a run", true },
	{ "leavedown", "leaves while down, comes back", true },
	{ "lostdown", "the connection is lost while down", true },
	{ "leavedrive", "leaves at the wheel with the host aboard, comes back", true },
	{ "leavegun", "leaves at a mounted gun, comes back", true },
	{ "loaddown", "a checkpoint is loaded while the joined player is down", true },
	{ "loaddrive", "a checkpoint is loaded while the joined player drives", true },
	{ "loaddownh", "a checkpoint is loaded while the host is down", true },
	{ "loadaway", "a checkpoint is loaded while the joined player is away", true },
	{ "bleed", "the joined player bleeds out: everybody back to the checkpoint", true },
	{ "respawn", "BLED-OUT RESPAWN on: the joined player bleeds out and comes back", true },
	{ "scenedown", "a cutscene starts while the joined player is down, they skip it", true },
	{ "scenedrive", "a cutscene starts while the joined player drives", true },
	{ "scenejoin", "comes back in the middle of a cutscene", true },
	{ "scenenovote", "a cutscene: only the host votes to skip, it plays on for both", true },
	{ "scenelate", "a cutscene: the joined PC stands still at its end, the host waits for it, both leave together", true },
	{ "scenedownend", "a cutscene plays to its end by itself while the joined player is down: up again after it", true },
	{ "video", "a story video: both vote, it ends for both", true },
	{ "videohost", "a story video: only the host votes, it plays on", true },
	{ "stillhost", "the host's PC stands still for 12 s, both go on", true },
	{ "alldown", "both go down at the same moment: one restart from the checkpoint", true },
	{ "loadtwice", "a checkpoint is loaded, and again while the joined PC still loads", true },
	{ "loadride", "a checkpoint is loaded while the host drives with the joined player aboard", true },
	{ "leaveride", "leaves while riding with the host, who drives on, and comes back", true },
	{ "leaverevive", "leaves in the middle of reviving the host", true },
	{ "nextdown", "the next level starts while the joined player is down", true },
	{ "nextdrive", "the next level starts while the joined player drives", false },
	{ "nade", "a hand grenade of either player kills an enemy on both PCs", false },
	{ "light", "flashlight and heat goggles of either player, on and off", false },
	{ "ladder", "either player climbs a ladder, jumps off, goes down on it", false },
	{ "leaveladder", "leaves on a ladder, comes back", false },
	{ "leavescene", "leaves in the middle of a cutscene, comes back", false },
	{ "gunseat", "the Buggy's gun seat: host and joined player in turn, goes down at it", false },
	{ "leavegunseat", "leaves at the Buggy's gun while the host drives, comes back", false },
	{ "loadgunseat", "a checkpoint is loaded that was saved with the host at the Buggy's gun", false },
	// "online:rare"
	{ "still15", "the joined PC stands still for 15 s: nothing hurts them, they play on without a load", false },
	{ "stillhost15", "the host's PC stands still for 15 s, the joined PC says so", false },
	{ "stillboth", "both PCs stand still for 30 s, 5 s apart", false },
	{ "still80", "the joined PC stands still for 80 s: taken out, comes back by itself as it was", false },
	{ "stilldrive", "the joined player drives with the host aboard, their PC stands still for 10 s", false },
	{ "stillride", "the host drives with the joined player aboard, whose PC stands still for 10 s", false },
	{ "leavewater", "leaves while swimming, comes back", false },
	{ "leaverevived", "leaves while the host revives them, comes back", false },
	{ "sameitem", "both on the same weapon pickup at the same moment", false },
	{ "samekill", "both shoot the same enemy", false },
	{ "fps", "slow and fast PCs: walking and fire rate stay the same", false },
	{ "cheatsj", "god mode, endless ammo and friendly fire set on the joined PC do nothing", false },
	{ "leavehostdown", "leaves while the host is down: the host starts again alone, they join again", false },
	{ "joinload", "joins while the host loads a checkpoint", false },
	{ "loadfast", "two more loads while the host's game waits for them", false },
	{ "three", "three PCs: one leaves, revive, drive, load, both join in the same second", false },
	{ "tenloads", "ten checkpoint loads in a row, memory", false },
	{ "nextscreen", "the level ends while their co-op screen is open", false },
	{ "joinlevel", "joins while the host loads the next level", false },
	{ "tenlevels", "ten level changes in a row, memory", false },
	{ "ownj", "the joined PC leaves for a splitscreen game of its own, then comes back", false },
	{ "joinquit", "the host goes to the main menu while they load the level, then hosts again", false },
	{ "ownh", "the host plays a splitscreen game of its own, then hosts again", false },
	{ "watercar", "out of a car in shallow and deep water and out of a moving one, the joined player at the wheel and beside player 1", false },
	{ "brokenbody", "a body whose speed is no number is put right, on both PCs", false },
	// the splitscreen self-tests with the joined player as player 2 ("online:features" = all of them)
	{ "tag", "splitscreen self-test: binocular tags", false },
	{ "drop", "splitscreen self-test: drop and swap weapons", false },
	{ "hint", "splitscreen self-test: the weapon swap hint", false },
	{ "pickup", "splitscreen self-test: pick the dropped weapon up again", false },
	{ "ammo", "splitscreen self-test: ammo for the team", false },
	{ "heal", "splitscreen self-test: health packs for the team", false },
	{ "ff", "splitscreen self-test: friendly fire off and on", false },
	{ "st-gun", "splitscreen self-test: down at a mounted gun, revived", false },
	{ "weapons", "splitscreen self-test: every weapon hits", false },
	{ "bodies", "splitscreen self-test: downed bodies, revive, weapon and shot after it", false },
	{ "st-respawn", "splitscreen self-test: bleeding out and coming back", false },
	{ "seats", "splitscreen self-test: seats, bleeding out in them", false },
	{ "st-gunseat", "splitscreen self-test: the Buggy's minigun seat", false },
	{ "mix", "splitscreen self-test: features against each other", false },
};

// Real cutscenes that a level event starts.
static const struct { const char *szLevel, *szEvent; } s_scenes[] =
{
	{ "Training", "ProximityTrigger91 Enter" }, { "Fort", "ProximityTrigger70 Enter" }, { "Carrier", "Message_GotIt Enter" },
};

static struct SNetTest
{
	bool  bOn, bCampaign, bCars;
	std::vector<int> cases;
	int   nAt, nPhase, nStage;                // stage: 0 waits for a normal state, 1 the case, 2 both PCs the same afterwards
	float fPhase, fStage, fCase, fOk, fDo;
	int   nPass, nFail, nSkip;
	int   nBefore;                 // results in all when this case began
	int   n;                                  // the joined player
	string szArg;
	int   nLevel, nSaveLevel;
	bool  bSaved, bSceneUsed;
	Vec3  v1;
	float f1, f2, fYaw;
	int   i1;
	bool  b1;
	EntityId idVeh, idFoe;
	string szWas;
	Vec3  vHome[COOP_MAX_PLAYERS];            // the feature cases begin here, on land
	int   nHomeLevel;
	// as it was before
	int   nPad0, nGod, nRestart;
	float fBleed, fRespawn;
	string szIgnore;
	// a fresh game after one that broke (NetTestFresh)
	int   nFresh, nFreshAt, nFreshAll;
	float fFresh;
	string szFresh;
	SNetTest() : bOn(false), bCampaign(false), bCars(false), nAt(0), nPhase(0), nStage(0), fPhase(0), fStage(0), fCase(0), fOk(0), fDo(0), nPass(0), nFail(0), nSkip(0), n(1),
		nLevel(0), nSaveLevel(-1), bSaved(false), bSceneUsed(false), v1(0, 0, 0), f1(0), fYaw(0), i1(0), b1(false), idVeh(0), idFoe(0), nHomeLevel(-1), nPad0(-1), nGod(0), nRestart(1), fBleed(25), fRespawn(60), nFresh(0), nFreshAt(-1), nFreshAll(0), fFresh(0) {}
} s_nt;

static string s_szNetCase;                       // the vehicle test: which vehicle
static string s_szNetFails;                      // its FAIL texts, for the list

static bool s_bAiHeld = false;                    // the test stopped the enemies' thinking
static void HoldAi(bool bHold);

static void NetResult(int nKind, const char *szFmt, ...)
{
	char sz[500];
	va_list va;
	va_start(va, szFmt);
	_vsnprintf(sz, sizeof(sz), szFmt, va);
	va_end(va);
	sz[sizeof(sz) - 1] = 0;
	static const char *s_k[3] = { "PASS", "FAIL", "SKIPPED" };
	if (nKind == 0) s_nt.nPass++; else if (nKind == 1) s_nt.nFail++; else s_nt.nSkip++;
	const char *szCase = s_nt.nAt < (int)s_nt.cases.size() ? s_cases[s_nt.cases[s_nt.nAt]].szName : s_nt.bCars && !s_szNetCase.empty() ? s_szNetCase.c_str() : "-";
	if (nKind == 1 && s_szNetFails.size() < 700)
		s_szNetFails += string("; ") + sz;
	CoopTrack("SELFTEST online %s: %s - %s", szCase, s_k[nKind], sz);
}

#define FAILED(...) { NetResult(1, __VA_ARGS__); return 2; }
#define PASSED(...) { NetResult(0, __VA_ARGS__); return 2; }
#define SKIP(...)   { NetResult(2, __VA_ARGS__); return 2; }
#define PASS_OR(ok, ...) NetResult((ok) ? 0 : 1, __VA_ARGS__)

static bool CarsStart(const string &szArg);
int CoopSelfTestDone(int &nPass, int &nFail, int &nSkip, bool &bIdle);   // CoopManager.cpp

static ICVar *TVar(const char *sz) { return TGame()->GetSystem()->GetIConsole()->GetCVar(sz); }

static void HoldAi(bool bHold)
{
	static string s_szWas = "1";
	ICVar *pAi = TVar("ai_systemupdate");
	if (!pAi || bHold == s_bAiHeld)
		return;
	if (bHold)
		s_szWas = pAi->GetString();
	pAi->ForceSet(bHold ? "0" : s_szWas.c_str());
	s_bAiHeld = bHold;
}

// coop_selftest=online | online:CASE,CASE,... | online:from:CASE | online:features (the splitscreen self-tests) | online:rare (CoopNetTestRare.inl) | online:campaign[:LEVEL[:one]] | online:vehicles... (CoopNetTestCars.inl) | online:stop
void CCoopManager::NetTestStart(const char *szArg)
{
	string sz = szArg ? szArg : "";
	size_t nTag = sz.find('#');
	if (nTag != string::npos)
		sz = sz.substr(0, nTag);
	while (!sz.empty() && sz[sz.size() - 1] == ' ')
		sz = sz.substr(0, sz.size() - 1);
	if (s_nt.bOn)
	{
		CoopTrack("SELFTEST online: the run before is stopped");
		NetTestEnd();
	}
	if (stricmp(sz.c_str(), "stop") == 0)
		return;
	s_nt = SNetTest();
	if (strnicmp(sz.c_str(), "campaign", 8) == 0)
	{
		s_nt.bCampaign = true;
		s_nt.szArg = sz.size() > 9 ? sz.substr(9) : string("");
	}
	else if (strnicmp(sz.c_str(), "vehicles", 8) == 0)
	{
		s_nt.bCars = true;
		if (!CarsStart(sz.size() > 9 ? sz.substr(9) : string("")))
			return;                          // (nothing has failed)
	}
	else
	{
		int nFrom = -1;
		if (strnicmp(sz.c_str(), "from:", 5) == 0)
		{
			for (int c = 0; c < NC_COUNT; c++)
				if (stricmp(sz.c_str() + 5, s_cases[c].szName) == 0)
					nFrom = c;
		}
		string szList = "," + sz + ",";
		for (int c = 0; c < NC_COUNT; c++)
			if (sz.empty() ? s_cases[c].bAll : nFrom >= 0 ? (c >= nFrom && s_cases[c].bAll) : (strstr(szList.c_str(), (string(",") + s_cases[c].szName + ",").c_str()) != 0 || (c >= NC_ST_FIRST && strstr(szList.c_str(), ",features,")) ||
				(c >= NC_RARE_FIRST && c <= NC_RARE_LAST && strstr(szList.c_str(), ",rare,"))))
				s_nt.cases.push_back(c);
		// (a misspelled name among right ones)
		for (size_t nAt = 0; nFrom < 0 && !sz.empty() && nAt < sz.size(); )
		{
			size_t nEnd = sz.find(',', nAt);
			if (nEnd == string::npos)
				nEnd = sz.size();
			string szOne = sz.substr(nAt, nEnd - nAt);
			bool bKnown = szOne.empty() || szOne == "features" || szOne == "rare";
			for (int c = 0; c < NC_COUNT && !bKnown; c++)
				bKnown = szOne == s_cases[c].szName;
			if (!bKnown)
			{
				s_nt.nFail++;
				s_szNetFails += string("; no such case ") + szOne;
				CoopTrack("SELFTEST online %s: FAIL - there is no such case", szOne.c_str());
			}
			nAt = nEnd + 1;
		}
		if (s_nt.cases.empty())
		{
			string szAll;
			for (int c = 0; c < NC_COUNT; c++)
				szAll += string(c ? " " : "") + s_cases[c].szName;
			CoopTrack("SELFTEST online: no such case '%s' (there are: %s)", sz.c_str(), szAll.c_str());
			return;
		}
	}
	s_nt.bOn = true;
	s_nt.fStage = CoopSeconds();
	s_nt.nStage = -1;
	s_nt.nGod = coop_god ? coop_god->GetIVal() : 0;
	s_nt.nRestart = coop_death_restart->GetIVal();
	s_nt.fBleed = coop_bleedout_time->GetFVal();
	s_nt.fRespawn = coop_respawn_time->GetFVal();
	ICVar *pIgnore = TVar("ai_ignoreplayer");
	s_nt.szIgnore = pIgnore ? pIgnore->GetString() : "0";
	CoopNetLobbySkip();          // (nobody is there to press START)
	CoopTrack("SELFTEST online: waits for a joined PC with coop_net_test 1");
}

void CCoopManager::NetTestEnd()
{
	if (!s_nt.bOn)
		return;
	s_nt.bOn = false;
	HoldAi(false);
	RareRestore();
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (Answers(i) && CoopNetCouchMain(i) <= 0)
			Ask(i, eTKeep, 0);
	if (s_nt.nStage >= 0 && !s_nt.bCampaign)
	{
		coop_god->Set(s_nt.nGod);
		coop_death_restart->Set(s_nt.nRestart);
		coop_bleedout_time->Set(s_nt.fBleed);
		coop_respawn_time->Set(s_nt.fRespawn);
		ICVar *pIgnore = TVar("ai_ignoreplayer");
		if (pIgnore)
			pIgnore->ForceSet(s_nt.szIgnore.c_str());
		if (s_nt.nPad0 < 0)
			m_players[0].nPad = -1;
	}
	if (!s_nt.bCampaign)
	{
		char szF[100] = "";
		if (s_nt.nFreshAll)
			sprintf(szF, " (a fresh online game was needed %d time(s), see the FAIL before each)", s_nt.nFreshAll);
		CoopTrack("SELFTEST online: DONE - %d PASS, %d FAIL, %d SKIPPED%s", s_nt.nPass, s_nt.nFail, s_nt.nSkip, szF);
	}
	CoopNetTestSum("at the end of the test");
}

// The buttons of any player, here or on another PC. bActions: nButtons are this
// player's buttons for actions as this PC has them (another PC takes its own).
void CCoopManager::TestPad(int nSlot, int nPad, unsigned int nButtons, float fSec, const float *pSticks, bool bActions)
{
	if (nSlot > 0 && nSlot < COOP_MAX_PLAYERS && m_players[nSlot].bRemote && m_players[nSlot].bActive)
	{
		unsigned int nActions = 0;
		for (int a = 0; a < COOP_ACT_COUNT && bActions; a++)
		{
			unsigned int b = PadBind(nSlot, a);
			if (b && (nButtons & b))
			{
				nActions |= 1u << a;
				nButtons &= ~b;
			}
		}
		if (CoopNetTestPad(nSlot, nActions, nButtons, fSec, pSticks))
			return;
	}
	m_input.Simulate(nPad, nButtons, fSec, pSticks);
}

void CCoopManager::NetAct(int nSlot, int nAction, float fSec)
{
	TestPad(nSlot, m_players[nSlot].nPad >= 0 ? m_players[nSlot].nPad : nSlot, PadBind(nSlot, nAction), fSec, 0, true);
}

void CCoopManager::NetPut(int nSlot, const Vec3 &v)
{
	IEntity *pEnt = GetEntity(nSlot == 0 ? GetP1Id() : m_players[nSlot].id);
	if (!pEnt)
		return;
	if (nSlot == 0)
	{
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 1.5f;
	}
	pEnt->SetPos(v);
	if (nSlot > 0)
		CoopNetTellPlace(nSlot);
}

// Dry level ground for the splitscreen self-tests, the nearest to "vFrom": free to all sides (an enemy is put 12 m in
// front of them, a pickup 4 m), no vehicle that a test blast could set off, no pickup lying about. vMate = 6 m beside
// it: next to each other they took each other's dropped weapon (build 360: the beach of Training, weapons and use
// hints had nothing to judge there).
static bool TestMeadow(const Vec3 &vFrom, Vec3 &vOut, Vec3 &vMate)
{
	ISystem *pSys = TGame()->GetSystem();
	I3DEngine *p3D = pSys->GetI3DEngine();
	IPhysicalWorld *pW = pSys->GetIPhysicalWorld();
	if (!p3D || !pW || p3D->GetVisAreaFromPos(vFrom + Vec3(0, 0, 1.0f)))
		return false;                                      // (indoors: they stay where they are)
	std::vector<Vec3> cars, picks;
	IEntityItPtr pIt = pSys->GetIEntitySystem()->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		if (pE->IsGarbage() || pE->IsHidden())
			continue;
		const char *szClass = pE->GetEntityClassName();
		if (TGame()->GetVehicleSystem()->IsVehicleClass(pE->GetClassId()))
			cars.push_back(pE->GetPos());
		else if (szClass && strstr(szClass, "ickup"))
			picks.push_back(pE->GetPos());
	}
	const int nTypes = ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid;
	float fMax = (float)p3D->GetTerrainSize() - 20.0f;
	for (int nR = 0; nR <= 20; nR++)
		for (int nA = 0; nA < (nR ? 16 : 1); nA++)
		{
			float fA = DEG2RAD(nA * 22.5f), fR = nR * 8.0f;
			Vec3 v(vFrom.x + sinf(fA) * fR, vFrom.y - cosf(fA) * fR, 0);
			if (v.x < 20.0f || v.y < 20.0f || v.x > fMax || v.y > fMax)
				continue;
			v.z = p3D->GetTerrainElevation(v.x, v.y);
			if (fabsf(v.z - vFrom.z) > 40.0f || p3D->GetWaterLevel(&v) > v.z - 0.7f)
				continue;
			bool bOk = true;
			size_t i;
			for (i = 0; i < cars.size() && bOk; i++)
				bOk = (cars[i] - v).Length() > 25.0f;
			for (i = 0; i < picks.size() && bOk; i++)
				bOk = (picks[i] - v).Length() > 9.0f;
			ray_hit hit;
			// (the ground itself, not a roof or a rock over it)
			if (!bOk || !pW->RayWorldIntersection(vectorf(v + Vec3(0, 0, 4.0f)), vectorf(Vec3(0, 0, -5.0f)), nTypes, rwi_stop_at_pierceable, &hit, 1) || fabsf(hit.pt.z - v.z) > 0.25f)
				continue;
			int nFar = 0, nMate = -1;
			for (int k = 0; k < 8 && bOk; k++)
			{
				Vec3 vDir(sinf(DEG2RAD(k * 45.0f)), -cosf(DEG2RAD(k * 45.0f)), 0);
				bool bFar = true;
				static const float s_fAt[] = { 2.0f, 4.0f, 6.0f, 9.0f, 12.0f };
				for (int j = 0; j < 5 && bFar; j++)
				{
					Vec3 q = v + vDir * s_fAt[j];
					q.z = p3D->GetTerrainElevation(q.x, q.y);
					bFar = fabsf(q.z - v.z) < 0.25f + 0.03f * s_fAt[j] && p3D->GetWaterLevel(&q) < q.z - 0.4f;
					if (!bFar && j < 2)
						bOk = false;
				}
				if (!bOk)
					break;
				if (pW->RayWorldIntersection(vectorf(v + Vec3(0, 0, 0.5f)), vectorf(vDir * 4.5f), nTypes, rwi_stop_at_pierceable, &hit, 1) ||
					pW->RayWorldIntersection(vectorf(v + Vec3(0, 0, 1.2f)), vectorf(vDir * 4.5f), nTypes, rwi_stop_at_pierceable, &hit, 1))
					bOk = false;
				else if (bFar && !pW->RayWorldIntersection(vectorf(v + Vec3(0, 0, 0.9f)), vectorf(vDir * 13.0f), nTypes, rwi_stop_at_pierceable, &hit, 1))
				{
					nFar++;
					nMate = k;
				}
			}
			if (!bOk || nFar < 3)
				continue;
			vOut = v;
			vMate = v + Vec3(sinf(DEG2RAD(nMate * 45.0f)), -cosf(DEG2RAD(nMate * 45.0f)), 0) * 6.0f;
			vMate.z = p3D->GetTerrainElevation(vMate.x, vMate.y);
			return true;
		}
	return false;
}

// A direction with some free level ground.
bool CCoopManager::NetFreeWay(int nSlot, float fDist, float &fYaw)
{
	IEntity *pEnt = GetEntity(m_players[nSlot].id);
	IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
	if (!pEnt || !pW)
		return false;
	Vec3 v0 = pEnt->GetPos();
	for (int k = 0; k < 16; k++)
	{
		float a = DEG2RAD(22.5f * k), fZ = v0.z;
		Vec3 vDir(sinf(a), -cosf(a), 0);
		bool bOk = true;
		ray_hit hit;
		for (int j = 0; j < 3 && bOk; j++)
			bOk = !pW->RayWorldIntersection(vectorf(v0 + Vec3(0, 0, 0.5f + 0.5f * j)), vectorf(vDir * (fDist + 1.0f)), ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid | ent_living,
				rwi_stop_at_pierceable, &hit, 1, pEnt->GetPhysics());
		// (the rays go through other players: P2 walked into player 1 beside them, build 416)
		for (int i = 0; i < COOP_MAX_PLAYERS && bOk; i++)
		{
			IEntity *pO = i != nSlot && m_players[i].bActive ? GetEntity(i == 0 ? GetP1Id() : m_players[i].id) : 0;
			if (!pO || pO == pEnt)
				continue;
			Vec3 vTo = pO->GetPos() - v0;
			float fAlong = vTo.x * vDir.x + vTo.y * vDir.y, fSide = fabsf(vTo.x * vDir.y - vTo.y * vDir.x);
			bOk = fabsf(vTo.z) > 2.0f || fAlong < 0.0f || fAlong > fDist + 1.5f || fSide > 1.1f;
		}
		for (float d = 1.0f; d <= fDist + 1.0f && bOk; d += 1.0f)
		{
			float z = 0;
			bOk = FloorUnder(v0 + vDir * d + Vec3(0, 0, 1.0f), 2.0f, pEnt, z) && fabsf(z - fZ) < 0.5f;
			fZ = z;
		}
		if (bOk)
		{
			fYaw = 22.5f * k;
			return true;
		}
	}
	return false;
}

// Player nSlot and player 1 to ground where they can walk, farther away: 1 = a dry meadow, 2 = where the level's own
// people stand or a player can respawn, the nearest first (Carrier begins inside the ship, Fort in a boat at sea:
// 8 checks of build 416 found no ground near and tested nothing).
bool CCoopManager::NetGround(int nSlot, int nKind)
{
	IEntity *pEnt = GetEntity(m_players[nSlot].id);
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	if (!pEnt || !p3D)
		return false;
	Vec3 v0 = pEnt->GetPos(), v, vMate;
	float fYaw = 0;
	if (nKind == 1)
	{
		if (!TestMeadow(v0, v, vMate))
			return false;
		v.z += 0.1f;
		vMate.z += 0.1f;
		pEnt->SetPos(v);
	}
	else
	{
		std::vector<Vec3> at;
		IEntityItPtr pIt = m_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
		IEntity *pE;
		while ((pE = pIt->Next()) != 0)
		{
			CPlayer *pi = pE->IsGarbage() ? 0 : TPlayer(pE);
			if (pi && !pi->m_pVehicle && IsTaggableEnemy(pE))
				at.push_back(pE->GetPos());
		}
		for (int i = 0; i < 30; i++)
		{
			char sz[24];
			sprintf(sz, "Respawn%d", i);
			ITagPoint *pTag = m_pGame->GetTagPoint(sz);
			if (pTag)
			{
				pTag->GetPos(v);
				at.push_back(v);
			}
		}
		bool bFound = false;
		while (!at.empty() && !bFound)
		{
			size_t nBest = 0;
			for (size_t i = 1; i < at.size(); i++)
				if ((at[i] - v0).len2() < (at[nBest] - v0).len2())
					nBest = i;
			v = at[nBest];
			at.erase(at.begin() + nBest);
			float z = 0;
			if (!FloorUnder(v + Vec3(0, 0, 1.0f), 4.0f, pEnt, z, true))
				continue;
			v.z = z + 0.1f;
			if (p3D->GetWaterLevel(&v) > z + 0.3f)
				continue;
			pEnt->SetPos(v);
			bFound = p3D->GetWaterLevel(pEnt) <= z + 0.3f && NetFreeWay(nSlot, 4.0f, fYaw);
		}
		if (!bFound)
		{
			pEnt->SetPos(v0);
			return false;
		}
		vMate = TestSpotBeside(nSlot, pEnt);
	}
	CoopTrack("SELFTEST ground: player %d and player 1 are put %.0f m away, %s, at %.1f %.1f %.1f", nSlot + 1, (v - v0).Length(), nKind == 1 ? "on a meadow" : "where somebody of the level stands", v.x, v.y, v.z);
	NetPut(nSlot, v);
	NetPut(0, vMate);
	return true;
}

// Everybody up, on foot, together, with a weapon, both PCs in the game.
bool CCoopManager::NetTestReady(string &szWhy)
{
	float fNow = CoopSeconds();
	bool bDo = fNow - s_nt.fDo > 2.0f || fNow < s_nt.fDo;
	if (bDo)
		s_nt.fDo = fNow;
	int n = s_nt.n;
	SRepIn &r = s_rep[n];
	#define NOT_YET(sz) { szWhy = sz; s_nt.fOk = 0; return false; }
	if (!CoopNetHosting() || !IsGameRunning())
		NOT_YET("no online game runs here");
	if (IsVideoUp() || IsCutscene())
	{
		if (bDo)
			TestPad(0, 0, COOP_PAD_A, 1.4f, 0, false);
		NOT_YET("a cutscene plays");
	}
	if (m_pGame->m_bMenuOverlay)
	{
		if (bDo)
			m_pGame->MenuOff();
		NOT_YET("the menu is open here");
	}
	if (m_bMenuOpen)
		CloseMenu(false);
	if (!CanSpawnNow() || CoopNetWaiting() || m_fRestartAt > 0)
		NOT_YET("the game waits or starts again");
	if (!CoopNetSlot(n) || !Answers(n) || fNow - r.fAt > 1.5f || !(r.h.nFlags & RH_IN))
		NOT_YET("the joined player is not in the game");
	CPlayer *pMe[2] = { GetPlayer(GetP1Id()), GetPlayer(m_players[n].id) };
	if (!pMe[0] || !pMe[1] || !pMe[0]->GetEntity() || !pMe[1]->GetEntity())
		NOT_YET("a player has no body");
	if (m_players[0].nPad < 0)
		m_players[0].nPad = 0;
	bool bSeat = false;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		if (!pi || !pi->GetEntity())
			continue;
		if (m_players[i].bDowned)
		{
			if (bDo)
				ReviveSlot(i, pi, "self-test");
			NOT_YET("somebody is down");
		}
		if (!pi->IsAlive())
			NOT_YET("somebody is dead");
		if (pi->m_pVehicle || m_players[i].idRide)
			bSeat = true;
		if (pi->m_pMountedWeapon && bDo)
			LeaveMountedGun(i, pi, "self-test");
		if (pi->m_pMountedWeapon)
			NOT_YET("somebody is at a mounted gun");
	}
	if (bSeat)
	{
		if (bDo)
			SeatsEverybodyOut();
		NOT_YET("somebody sits in a vehicle");
	}
	if ((pMe[0]->GetEntity()->GetPos() - pMe[1]->GetEntity()->GetPos()).Length() > 15.0f || pMe[1]->IsSwimming())
	{
		if (bDo)
		{
			m_players[n].fNextTeleport = 0;
			TeleportToP1(n);
		}
		NOT_YET("the joined player is far away or in the water");
	}
	for (int k = 0; k < 2; k++)
		if (!IsHandWeapon(pMe[k]->GetSelectedWeaponId()))
		{
			if (bDo)
				TestGive(k ? n + 1 : 1, "MP5");
			NOT_YET("somebody has no weapon in hand");
		}
	#undef NOT_YET
	if (s_nt.fOk <= 0 || s_nt.fOk > fNow)
		s_nt.fOk = fNow;
	return fNow - s_nt.fOk > 1.5f;
}

// The joined player at the wheel of the nearest free vehicle. 0 no vehicle, 1 done.
int CCoopManager::NetTestWheel(int nSlot)
{
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	IEntity *pEnt = GetEntity(m_players[nSlot].id);
	char sz[200];
	int nId = 0;
	for (int nKind = 0; nKind < 2 && nId <= 0 && pEnt; nKind++)
	{
		pSS->SetGlobalValue("g_CoopTestVeh", 0);
		_snprintf(sz, sizeof(sz), "Coop_TestVehicle(%d, %d);", (int)pEnt->GetId(), nKind);
		RunScript(sz);
		CoopGetNumber(pSS, "g_CoopTestVeh", nId);
	}
	IEntity *pV = nId > 0 ? GetEntity((EntityId)nId) : 0;
	s_nt.idVeh = pV ? (EntityId)nId : 0;
	if (!pV)
		return 0;
	Vec3 vTo;
	if (FindFreeSpot(pV, pEnt, 90.0f, 2.6f, vTo) < 0)
		vTo = pV->GetPos() + Vec3(3.5f, 0, 1.0f);
	NetPut(nSlot, vTo);
	return 1;
}

// One case, called every frame: 0 = again, 1 = next phase, 2 = over.
int CCoopManager::NetTestCase(int c, int ph)
{
	float fNow = CoopSeconds(), fIn = fNow - s_nt.fPhase;
	int n = s_nt.n;
	SCoopPlayer &p = m_players[n];
	SRepIn &r = s_rep[n];
	SRepPlayer &rn = r.players[n], &r0 = r.players[0];
	bool bAnswers = Answers(n) && fNow - r.fAt < 1.5f;
	CPlayer *pMe = p.bActive ? GetPlayer(p.id) : 0, *pP1 = GetPlayer(GetP1Id());
	IEntity *pEnt = pMe ? pMe->GetEntity() : 0, *pP1Ent = pP1 ? pP1->GetEntity() : 0;
	bool bBoth = pEnt && pP1Ent;
	char sz[256];
	if (c >= NC_ST_FIRST)
	{
		int nP, nF, nS;
		bool bIdle;
		int nDone = CoopSelfTestDone(nP, nF, nS, bIdle);
		if (ph == 0)
		{
			// Every one of them from the same place: both players had ended up in the sea (build 351).
			if (fIn < 2.0f)
			{
				bool bFirst = s_nt.nHomeLevel != m_nLevelCounter, bMeadow = false;
				Vec3 vDry(0, 0, 0), vMate(0, 0, 0);
				if (bFirst && pP1Ent)
				{
					bMeadow = TestMeadow(pP1Ent->GetPos(), vDry, vMate);
					if (bMeadow)
						CoopTrack("SELFTEST online: these cases on dry level ground at %.1f %.1f %.1f, %.0f m away", vDry.x, vDry.y, vDry.z, (vDry - pP1Ent->GetPos()).Length());
					else
						CoopTrack("SELFTEST online: no dry level ground within 160 m, these cases begin where the players are");
				}
				for (int i = 0; i < COOP_MAX_PLAYERS; i++)
				{
					CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
					if (!pi || !pi->GetEntity() || pi->m_pVehicle || m_players[i].idRide || m_players[i].bDowned)
						continue;
					Vec3 vAt = pi->GetEntity()->GetPos();
					if (bFirst)
						s_nt.vHome[i] = !bMeadow ? vAt : (i == 0 ? vDry : vMate + Vec3(0.8f * (i - 1), 0, 0));
					if (fIn > 1.0f)
						continue;                              // (time to land)
					if (pi->IsSwimming() || (vAt - s_nt.vHome[i]).Length() > 2.5f)
					{
						CoopTrack("SELFTEST online: P%d back to where the first of these cases began%s", i + 1, pi->IsSwimming() ? " (swimming)" : "");
						NetPut(i, s_nt.vHome[i] + Vec3(0, 0, 0.1f));
					}
				}
				s_nt.nHomeLevel = m_nLevelCounter;
				return 0;
			}
			s_nt.i1 = nDone;
			s_nt.f1 = 0;
			const char *szMode = s_cases[c].szName;
			StartSelfTest(strncmp(szMode, "st-", 3) == 0 ? szMode + 3 : szMode);
			return 1;
		}
		if (nDone == s_nt.i1)
		{
			// (it ends without a sum when it cannot be done at all)
			if (!bIdle || fIn < 5.0f)
				s_nt.f1 = fNow;
			if (fNow - s_nt.f1 < 5.0f)
				return 0;
		}
		if (nF > 0)
			FAILED("%d PASS, %d FAIL, %d SKIPPED (the lines before)", nP, nF, nS);
		if (!nP)
			SKIP("nothing to judge here (the lines before)");
		PASSED("%d PASS, %d SKIPPED", nP, nS);
	}
	switch (c)
	{
	case NC_SYNC:
	{
		if (fIn < 8.0f)
			return 0;
		string szBad;
		int nBad = DiffOpen(n, ~0u, &szBad);
		if (nBad)
			FAILED("%d differences: %s", nBad, szBad.c_str());
		PASSED("no differences in 8 s, %d people near them, %d frames/s there", (int)r.people.size(), r.h.nFps);
	}
	case NC_MOVE:
		if (!bBoth)
			FAILED("a player is gone");
		if (ph == 0)
		{
			if (!NetFreeWay(n, 4.0f, s_nt.fYaw))
				SKIP("no free level ground around them");
			CoopNetTestLook(n, Vec3(0, 0, s_nt.fYaw));
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 0.6f)
				return 0;
			s_nt.v1 = pEnt->GetPos();
			float st[4] = { 0, 1, 0, 0 };
			TestPad(n, n, 0, 1.0f, st, false);
			return 1;
		}
		if (ph == 2)
		{
			if (fIn < 2.5f)
				return 0;
			float d = (pEnt->GetPos() - s_nt.v1).Length();
			float fOff = (pEnt->GetPos() - Vec3(rn.v[0], rn.v[1], rn.v[2])).Length();
			NetResult(d > 1.5f && fOff < 0.7f ? 0 : 1, "stick forward for 1 s: %.1f m on the host's PC, %.2f m between the two PCs afterwards", d, fOff);
			NetAct(n, COOP_ACT_CROUCH, 0.1f);
			return 1;
		}
		if (ph == 3)
		{
			if (pMe->m_CurStance != CPlayer::eCrouch && fIn < 3.0f)
				return 0;
			NetResult(pMe->m_CurStance == CPlayer::eCrouch ? 0 : 1, "crouch button: stance %d on the host's PC after %.1f s, %s there", (int)pMe->m_CurStance, fIn, rn.nFlags & RP_CROUCH ? "crouches" : "stands");
			NetAct(n, COOP_ACT_CROUCH, 0.1f);
			return 1;
		}
		return fIn < 1.0f ? 0 : 2;
	case NC_SHOOT:
		if (!bBoth)
			FAILED("a player is gone");
		if (ph == 0)
		{
			TestGive(n + 1, "MP5");
			TestFetchEnemy(n + 1, "enemy", 0);
			int nH = 0;
			s_nt.idFoe = CoopFetchedEnemy(n, nH);
			s_nt.i1 = 0;
			if (!TPlayer(TEntity(s_nt.idFoe)))
				SKIP("no enemy or no clear place in front of them (see the 'fetch:' line)");
			return 1;
		}
		if (ph == 1)
		{
			IEntity *pFoe = TEntity(s_nt.idFoe);
			CPlayer *pF = TPlayer(pFoe);
			if (!pF || !pF->IsAlive())
			{
				s_nt.szWas = pFoe ? pFoe->GetName() : "?";
				return 1;
			}
			if (fIn > 25.0f)
				FAILED("%s still has %d health after 25 s of shooting", pFoe->GetName(), pF->m_stats.health);
			if (fIn > 0.8f * s_nt.i1 + 0.8f)
			{
				s_nt.i1++;
				_snprintf(sz, sizeof(sz), "id:%d", (int)s_nt.idFoe);
				TestLookAt(n + 1, sz);
				if (s_nt.i1 > 1)
					NetAct(n, COOP_ACT_FIRE, 0.5f);
				if (pMe->m_stats.ammo_in_clip < 5)
					pMe->m_stats.ammo_in_clip = 30;
			}
			return 0;
		}
		{
			bool bDead = false;
			for (size_t k = 0; k < r.people.size(); k++)
				if (r.people[k].id == (unsigned short)s_nt.idFoe)
					bDead = !(r.people[k].nFlags & RP_ALIVE);
			if (!bDead && fIn < 5.0f)
				return 0;
			NetResult(bDead ? 0 : 1, "%s killed by them; dead on their PC %s", s_nt.szWas.c_str(), bDead ? "too" : "NOT within 5 s");
			return 2;
		}
	case NC_DOWNJ:
	case NC_DOWNH:
	{
		int nDown = c == NC_DOWNJ ? n : 0, nBy = c == NC_DOWNJ ? 0 : n;
		if (!bBoth)
			FAILED("a player is gone");
		SRepPlayer &rd = r.players[nDown];
		CPlayer *pDown = nDown ? pMe : pP1;
		if (ph == 0)
		{
			s_nt.i1 = (int)TWeapon(pDown);
			BodyTestDown(nDown);
			return 1;
		}
		if (ph == 1)
		{
			if ((!m_players[nDown].bDowned || !(rd.nFlags & RP_DOWN) || !(rd.nFlags & RP_LIMP)) && fIn < 5.0f)
				return 0;
			bool bOk = m_players[nDown].bDowned && (rd.nFlags & RP_DOWN) && (rd.nFlags & RP_LIMP);
			NetResult(bOk ? 0 : 1, "P%d %s here, %s and %s there, %.1f s after the hit", nDown + 1, m_players[nDown].bDowned ? "down" : "NOT down", rd.nFlags & RP_DOWN ? "down" : "NOT down",
				rd.nFlags & RP_LIMP ? "limp" : "NOT limp", fIn);
			return m_players[nDown].bDowned ? 1 : 2;
		}
		if (ph == 2)
		{
			if (fIn < 2.0f)
				return 0;
			NetPut(nBy, TestSpotBeside(nDown, pDown->GetEntity()));
			return 1;
		}
		if (ph == 3)
		{
			if (fIn < 1.2f)
				return 0;
			NetAct(nBy, COOP_ACT_USE, coop_revive_time->GetFVal() + 1.5f);
			return 1;
		}
		if (ph == 4)
		{
			if (m_players[nDown].bDowned && fIn < coop_revive_time->GetFVal() + 6.0f)
				return 0;
			if (m_players[nDown].bDowned)
				FAILED("P%d held USE beside them, but P%d is still down (revive %.0f%%, reviver %d)", nBy + 1, nDown + 1, m_players[nDown].fReviveProgress * 100.0f, m_players[nDown].nReviver + 1);
			return 1;
		}
		{
			bool bOk = !(rd.nFlags & (RP_DOWN | RP_LIMP)) && rd.nWeapon == TWeapon(pDown) && rd.nWeapon;
			if (!bOk && fIn < 6.0f)
				return 0;
			PASS_OR(bOk, "P%d revived P%d: %s there after %.1f s, weapon in hand %s (here %s, before %s)", nBy + 1, nDown + 1, rd.nFlags & RP_DOWN ? "STILL down" : rd.nFlags & RP_LIMP ? "STILL limp" : "up", fIn,
				TWeaponName(rd.nWeapon), TWeaponName(TWeapon(pDown)), TWeaponName((unsigned int)s_nt.i1));
			return 2;
		}
	}
	case NC_GUN:
	case NC_LEAVEGUN:
		if (ph == 0)
		{
			if (!pEnt)
				FAILED("a player is gone");
			s_nt.v1 = pEnt->GetPos();
			_snprintf(sz, sizeof(sz), "Coop_TestGunOn(%d);", (int)pEnt->GetId());
			if (LuaTestResult("online", n + 1, sz, false) != 0 || !pMe->m_pMountedWeapon)
				SKIP("no free mounted gun in this level");
			return 1;
		}
		if (c == NC_LEAVEGUN)
		{
			if (ph == 1)
			{
				if (fIn < 2.0f)
					return 0;
				Ask(n, eTLeave, 3.0f);
				return 1;
			}
			if (ph == 2 || ph == 3)
				return NetTestAway(ph == 2, "left at the mounted gun");
			if (ph >= 5)
				return NetTestWalk(ph - 5, "left at the mounted gun");
			PASS_OR(LuaTestResult("online", n + 1, "Coop_TestGunFree();", false) == 0 && !pMe->m_pMountedWeapon, "back in the game, the gun is %s, they are %s",
				LuaTestResult("online", n + 1, "Coop_TestGunFree();", false) == 0 ? "free" : "STILL taken", pMe && pMe->m_pMountedWeapon ? "STILL at a gun" : "on foot");
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 2.0f)
				return 0;
			BodyTestDown(n);
			return 1;
		}
		if (fIn < 3.0f || !bBoth)
			return 0;
		PASS_OR(p.bDowned && !pMe->m_pMountedWeapon && (rn.nFlags & RP_DOWN), "went down at the gun: %s here, %s there, %s the gun", p.bDowned ? "down" : "NOT down", rn.nFlags & RP_DOWN ? "down" : "NOT down",
			pMe->m_pMountedWeapon ? "STILL at" : "off");
		return 2;
	case NC_MENU:
		if (!bBoth)
			FAILED("a player is gone");
		if (ph == 0)
		{
			if (!NetFreeWay(n, 4.0f, s_nt.fYaw))
				SKIP("no free level ground around them");
			m_pGame->SendMessage("Switch");
			CoopNetTestLook(n, Vec3(0, 0, s_nt.fYaw));
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 1.5f)
				return 0;
			s_nt.b1 = m_pGame->m_bMenuOverlay;
			s_nt.v1 = pEnt->GetPos();
			float st[4] = { 0, 1, 0, 0 };
			TestPad(n, n, 0, 1.0f, st, false);
			return 1;
		}
		if (fIn < 2.5f)
			return 0;
		{
			float d = (pEnt->GetPos() - s_nt.v1).Length();
			if (!s_nt.b1)
				NetResult(2, "the pause menu did not open");
			else
				PASS_OR(d > 1.5f, "the host's pause menu is open, the joined player walked %.1f m meanwhile", d);
			if (m_pGame->m_bMenuOverlay)
				m_pGame->MenuOff();
			return 2;
		}
	case NC_SCREEN:
		if (!bBoth)
			FAILED("a player is gone");
		if (ph == 0)
		{
			TestPad(n, n, COOP_PAD_BACK, 0.8f, 0, false);
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 0.3f)
				return 0;
			TestPad(n, n, COOP_PAD_BACK | COOP_PAD_START, 0.3f, 0, false);
			return 1;
		}
		if (ph == 2)
		{
			if (!(r.h.nFlags & RH_COOPMENU) && fIn < 4.0f)
				return 0;
			s_nt.b1 = (r.h.nFlags & RH_COOPMENU) != 0;
			NetResult(s_nt.b1 ? 0 : 1, "BACK + START: the co-op screen is %s on their PC", s_nt.b1 ? "open" : "NOT open");
			if (!s_nt.b1)
				return 2;
			s_nt.i1 = m_pGame->m_bMenuOverlay || m_bMenuOpen ? 1 : 0;
			return 1;
		}
		if (ph == 3)
		{
			if (fIn < 1.5f)
				return 0;
			TestPad(n, n, COOP_PAD_B, 0.2f, 0, false);
			return 1;
		}
		if ((r.h.nFlags & RH_COOPMENU) && fIn < 4.0f)
			return 0;
		PASS_OR(!(r.h.nFlags & (RH_COOPMENU | RH_MENU)) && !s_nt.i1, "B closed it%s%s", r.h.nFlags & (RH_COOPMENU | RH_MENU) ? " NOT" : "", s_nt.i1 ? ", but a menu opened HERE" : "");
		return 2;
	case NC_VIDEO:
	case NC_VIDEOHOST:
		if (ph == 0)
		{
			g_coopEvents.push_back("levelend:video:dam.bik");
			return 1;
		}
		if (ph == 1)
		{
			if (!IsVideoUp())
			{
				if (fIn > 8.0f)
					SKIP("no video came up on the host (dam.bik cannot be played?)");
				return 0;
			}
			if (!(r.h.nFlags & RH_VIDEO) && fIn < 12.0f)
				return 0;
			NetResult(r.h.nFlags & RH_VIDEO ? 0 : 1, "the video %s on their PC (after %.1f s)", r.h.nFlags & RH_VIDEO ? "plays" : "does NOT play", fIn);
			return 1;
		}
		if (ph == 2)
		{
			if (fIn < 2.0f)
				return 0;
			if (!IsVideoUp())
				SKIP("the video was over before the skip");
			// (a skip is a vote: everybody, or only the host = it plays on)
			TestPad(0, 0, COOP_PAD_A, 1.4f, 0, false);
			if (c == NC_VIDEO && (r.h.nFlags & RH_VIDEO))
				TestPad(n, n, COOP_PAD_A, 1.4f, 0, false);
			if (c == NC_VIDEOHOST)
				m_pGame->SendMessage("Switch");     // (and a tap of ESC: the engine's console sends this)
			s_nt.f2 = fNow;
			return 1;
		}
		if (c == NC_VIDEOHOST)
		{
			if (fNow - s_nt.f2 < 5.0f)
				return 0;
			bool bOn = IsVideoUp() && (r.h.nFlags & RH_VIDEO);
			PASS_OR(bOn, "only the host voted: the video is %s here and %s there 5 s later", IsVideoUp() ? "still on" : "OVER", r.h.nFlags & RH_VIDEO ? "still on" : "OVER");
			return 2;
		}
		{
			bool bOver = !IsVideoUp() && !(r.h.nFlags & RH_VIDEO);
			if (!bOver && fIn < 5.0f)
				return 0;
			PASS_OR(bOver, "both held A: the video is %s here and %s there after %.1f s", IsVideoUp() ? "STILL on" : "over", r.h.nFlags & RH_VIDEO ? "STILL on" : "over", fIn);
			return 2;
		}
	case NC_STILL:
		if (!bBoth)
			FAILED("a player is gone");
		if (ph == 0)
		{
			if (!NetFreeWay(n, 4.0f, s_nt.fYaw))
				SKIP("no free level ground around them");
			CoopNetTestLook(n, Vec3(0, 0, s_nt.fYaw));
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 0.6f)
				return 0;
			float st[4] = { 0, 1, 0, 0 };
			TestPad(n, n, 0, 0.8f, st, false);
			return 1;
		}
		if (ph == 2)
		{
			if (fIn < 0.4f)
				return 0;
			Ask(n, eTStill, 6.0f);
			return 1;
		}
		if (ph == 3)
		{
			if (fIn < 2.0f)
				return 0;
			s_nt.v1 = pEnt->GetPos();
			return 1;
		}
		if (ph == 4)
		{
			if (fIn < 3.0f)
				return 0;
			s_nt.f1 = (pEnt->GetPos() - s_nt.v1).Length();
			return 1;
		}
		if (!bAnswers && fIn < 15.0f)
			return 0;
		PASS_OR(bAnswers && s_nt.f1 < 0.5f, "their PC stood still for 6 s: the body here moved %.1f m from the 2nd to the 5th second, %s", s_nt.f1, bAnswers ? "they are back" : "they do NOT answer again");
		return 2;
	case NC_STILLHOST:
		if (ph == 0)
		{
			CoopTrack("net test: this PC stands still for 12 s");
			Sleep(12000);
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 16.0f || (!bAnswers && fIn < 40.0f))
				return 0;
			bool bIn = CoopNetSlot(n) && bAnswers && (r.h.nFlags & RH_IN);
			NetResult(bIn ? 0 : 1, "the host stood still for 12 s: the joined player is %s", bIn ? "still in" : "GONE");
			return bIn ? 1 : 2;
		}
		return NetTestWalk(ph - 2, "after the host stood still");
	case NC_LEAVEDOWN:
	case NC_LOSTDOWN:
		if (ph == 0)
		{
			BodyTestDown(n);
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 2.5f)
				return 0;
			if (!p.bDowned)
				FAILED("they did not go down");
			if (c == NC_LEAVEDOWN)
				Ask(n, eTLeave, 3.0f);
			else
				Ask(n, eTLost, 0);
			return 1;
		}
		if (ph > 3)
			return 2;
		return NetTestAway(ph == 2, c == NC_LEAVEDOWN ? "left while down" : "connection lost while down");
	case NC_LEAVEDRIVE:
	case NC_LOADDRIVE:
	case NC_SCENEDRIVE:
	case NC_NEXTDRIVE:
	case NC_LOADDOWN:
	case NC_LOADDOWNH:
	case NC_LOADAWAY:
	case NC_BLEED:
	case NC_RESPAWN:
	case NC_SCENEDOWN:
	case NC_SCENENOVOTE:
	case NC_SCENELATE:
	case NC_SCENEDOWNEND:
	case NC_SCENEJOIN:
	case NC_LEAVESCENE:
	case NC_NEXTDOWN:
	case NC_ALLDOWN:
	case NC_LOADTWICE:
	case NC_LOADRIDE:
	case NC_LEAVERIDE:
	case NC_LEAVEREVIVE:
		return NetTestLong(c, ph, fIn);
	case NC_NADE:
		return NetTestNade(ph);
	case NC_LIGHT:
		return NetTestLight(ph);
	case NC_LADDER:
	case NC_LEAVELADDER:
		return NetTestLadder(c, ph);
	case NC_GUNSEAT:
	case NC_LEAVEGUNSEAT:
	case NC_LOADGUNSEAT:
		return NetTestGunSeat(c, ph);
	}
	if (c == NC_WATERCAR || c == NC_BROKENBODY)
		return NetTestWater(c, ph);
	if (c >= NC_RARE_FIRST && c <= NC_RARE_LAST)
		return NetTestRare(c, ph);
	FAILED("error in the test: nothing runs this case");
}

void CCoopManager::NetLook(int nSlot, float fPitch, float fYaw)
{
	if (nSlot > 0)
		CoopNetTestLook(nSlot, Vec3(fPitch, 0, fYaw));
	else if (m_pGame->m_pClient)
		m_pGame->m_pClient->m_PlayerProcessingCmd.SetDeltaAngles(Vec3(fPitch, 0, fYaw));
}

// A real hand grenade: the joined player's, then the host's. s_nt.i1 = throws.
int CCoopManager::NetTestNade(int ph)
{
	float fNow = CoopSeconds(), fIn = fNow - s_nt.fPhase;
	int n = s_nt.n, w = ph < 10 ? n : 0;
	SRepIn &r = s_rep[n];
	CPlayer *pWho = GetPlayer(w ? m_players[w].id : GetP1Id());
	IEntity *pWhoEnt = pWho ? pWho->GetEntity() : 0;
	if (!pWhoEnt)
		FAILED("a player is gone");
	char sz[512];
	if (ph == 10)
		return fIn < 1.0f ? 0 : 1;
	if (ph == 0 || ph == 11)
	{
		HoldAi(true);                                  // (or they run from it)
		TestFetchEnemy(w + 1, "enemy", 0);
		int nH = 0;
		s_nt.idFoe = CoopFetchedEnemy(w, nH);
		if (!TPlayer(TEntity(s_nt.idFoe)))
			SKIP("P%d: no enemy or no clear place in front of them (see the 'fetch:' line)", w + 1);
		s_nt.szWas = TEntity(s_nt.idFoe)->GetName();
		_snprintf(sz, sizeof(sz), "local p = System:GetEntity(%d); if (p and p.cnt) then if (type(p.Ammo) ~= \"table\") then p.Ammo = {}; end; p.Ammo.HandGrenade = 6;"
			" if (p.cnt.grenadetype ~= 2) then BasicPlayer.SelectGrenade(p, \"HandGrenade\"); end; if (p.cnt.grenadetype == 2) then p.cnt.numofgrenades = 6; end; end", (int)pWhoEnt->GetId());
		sz[sizeof(sz) - 1] = 0;
		RunScript(sz);
		s_nt.i1 = 0;
		s_nt.b1 = false;
		s_nt.f1 = 0;
		return 1;
	}
	IEntity *pFoe = TEntity(s_nt.idFoe);
	CPlayer *pF = pFoe ? TPlayer(pFoe) : 0;
	s_nt.b1 = s_nt.b1 || r.h.nNades > 0;
	if (ph == 1 || ph == 12)
	{
		// (their PC hears of the grenades)
		if (fIn < 1.5f)
			return 0;
		if (pWho->m_stats.grenadetype != 2)
			FAILED("P%d could not be given hand grenades (kind %d in hand)", w + 1, pWho->m_stats.grenadetype);
		return 1;
	}
	if (ph == 2 || ph == 13)
	{
		if (!pF || !pF->IsAlive())
			return 1;
		static bool s_bThrown = false, s_bMoved = false;
		float fT = fNow - s_nt.f1;                     // since this throw began
		if (s_nt.f1 <= 0 || fT > 6.5f || fT < 0)
		{
			if (s_nt.i1 >= 4)
				FAILED("P%d threw %d hand grenades (%d left), %s still has %d health; grenades %s on the joined PC", w + 1, s_nt.i1, pWho->m_stats.numofgrenades, s_nt.szWas.c_str(), pF->m_stats.health, s_nt.b1 ? "seen" : "NEVER seen");
			s_nt.i1++;
			s_nt.f1 = fNow;
			s_bThrown = s_bMoved = false;
			fT = 0;
			Vec3 d = pFoe->GetPos() + Vec3(0, 0, 1.0f) - pWhoEnt->GetPos() - Vec3(0, 0, 1.6f);
			float fFlat = sqrtf(d.x * d.x + d.y * d.y);
			// at them, then onto the ground half way
			float fPitch = s_nt.i1 & 1 ? -RAD2DEG(atan2f(d.z, max(fFlat, 0.1f))) : RAD2DEG(atan2f(1.6f, max(fFlat * 0.5f, 0.1f)));
			NetLook(w, fPitch, RAD2DEG(atan2f(d.x, -d.y)));
		}
		if (!s_bThrown && fT > 0.6f)
		{
			s_bThrown = true;
			NetAct(w, COOP_ACT_GRENADE, 0.2f);
		}
		if (s_nt.i1 > 2 && !s_bMoved && fT > 2.9f)
		{
			// It bounces on past them (25 m/s): then they stand where it lies.
			s_bMoved = true;
			IEntityItPtr pIt = m_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
			IEntity *pE;
			while ((pE = pIt->Next()) != 0)
				if (TNade(pE))
				{
					pFoe->SetPos(pE->GetPos() + Vec3(1.2f, 0, 0.2f));
					CoopTrack("SELFTEST online: %s is put beside the grenade", pFoe->GetName());
					break;
				}
		}
		return 0;
	}
	bool bDead = false;
	for (size_t k = 0; k < r.people.size(); k++)
		if (r.people[k].id == (unsigned short)s_nt.idFoe)
			bDead = !(r.people[k].nFlags & RP_ALIVE);
	if (!bDead && fIn < 5.0f)
		return 0;
	PASS_OR(bDead && s_nt.b1, "P%d's hand grenade number %d killed %s; dead on the joined PC %s, the grenade was %s there", w + 1, s_nt.i1, s_nt.szWas.c_str(), bDead ? "too" : "NOT within 5 s", s_nt.b1 ? "seen" : "NOT seen");
	if (w == 0)
		return 2;
	s_nt.nPhase = 9;
	return 1;
}

// Flashlight, then heat goggles: on and off, by the joined player and by the host, each with their own button.
int CCoopManager::NetTestLight(int ph)
{
	float fIn = CoopSeconds() - s_nt.fPhase;
	int n = s_nt.n;
	SRepIn &r = s_rep[n];
	CPlayer *pMe = m_players[n].bActive ? GetPlayer(m_players[n].id) : 0, *pP1 = GetPlayer(GetP1Id());
	if (!pMe || !pMe->GetEntity() || !pP1 || !pP1->GetEntity())
		FAILED("a player is gone");
	if (ph == 0)
	{
		char sz[400];
		_snprintf(sz, sizeof(sz), "for i, id in { %d, %d } do local p = System:GetEntity(id); if (p) then Coop_GiveGear(p, \"F\"); Coop_GiveGear(p, \"C\"); p.Energy = p.MaxEnergy or 100; end; end",
			(int)pMe->GetEntity()->GetId(), (int)pP1->GetEntity()->GetId());
		sz[sizeof(sz) - 1] = 0;
		RunScript(sz);
		return 1;
	}
	if (ph == 1)
		return fIn < 2.0f ? 0 : 1;                     // (their PC hears of it)
	int k = (ph - 2) / 2;                              // 0, 1: the joined player's light; 2, 3: the host's; 4-7: goggles
	int w = (k / 2) & 1 ? 0 : n;
	bool bHeat = k >= 4, bWant = !(k & 1);
	CPlayer *pWho = w ? pMe : pP1;
	if ((ph & 1) == 0)
	{
		if (fIn < 0.5f)
			return 0;
		NetAct(w, bHeat ? COOP_ACT_GOGGLES : COOP_ACT_FLASHLIGHT, 0.15f);
		return 1;
	}
	// The light is seen on both PCs; the goggles only by who wears them.
	bool bHere = bHeat ? (w ? bWant : m_players[0].bHeat) : pWho->m_bLightOn;
	bool bThere = bHeat ? (w ? (r.players[n].nFlags & RP_HEAT) != 0 : bWant) : (r.players[w].nFlags & RP_LIGHT) != 0;
	bool bOk = bHere == bWant && bThere == bWant;
	if ((!bOk && fIn < 3.0f) || fIn < 1.0f)
		return 0;
	if (bHeat)
		NetResult(bOk ? 0 : 1, "P%d's heat goggles are %s on their PC%s", w + 1, (w ? bThere : bHere) ? "on" : "off", bOk ? "" : " (WRONG)");
	else
		NetResult(bOk ? 0 : 1, "P%d's flashlight is %s here and %s on the joined PC%s", w + 1, bHere ? "on" : "off", bThere ? "on" : "off", bOk ? "" : " (WRONG)");
	return k >= 7 ? 2 : 1;
}

// Feet of ladders with room in front, the nearest first.
struct SLadderFoot { Vec3 v; float fYaw, fDist; string szName; };
static std::vector<SLadderFoot> s_ladders;
static bool LadderNearer(const SLadderFoot &a, const SLadderFoot &b) { return a.fDist < b.fDist; }

// All of this level, into s_ladders. Returns how many ladders there are at all.
int CCoopManager::FindLadderFeet(IEntity *pEnt)
{
	s_ladders.clear();
	IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	IEntityItPtr pIt = m_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
	IEntity *pE;
	int nAll = 0;
	while ((pE = pIt->Next()) != 0)
	{
		if (pE->IsGarbage() || pE->IsHidden() || !pE->GetEntityClassName() || stricmp(pE->GetEntityClassName(), "Ladder") != 0)
			continue;
		nAll++;
		Vec3 a, b;
		pE->GetBBox(a, b);
		if (b.z - a.z < 3.5f)
			continue;
		Vec3 vMid = (a + b) * 0.5f;
		for (int k = 0; k < 4; k++)
		{
			Vec3 d(k == 0 ? 1.0f : k == 1 ? -1.0f : 0, k == 2 ? 1.0f : k == 3 ? -1.0f : 0, 0);
			float fHalf = k < 2 ? (b.x - a.x) * 0.5f : (b.y - a.y) * 0.5f, z = 0;
			SLadderFoot f;
			f.v = Vec3(vMid.x, vMid.y, a.z) + d * (fHalf + 0.75f);
			if (!FloorUnder(f.v + Vec3(0, 0, 1.2f), 2.4f, pEnt, z, true))
				continue;
			f.v.z = z + 0.05f;
			Vec3 vWet = f.v;
			ray_hit hit;
			const int nTypes = ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid;
			if (!pW || (p3D && p3D->GetWaterLevel(&vWet) > z + 0.3f) ||
				pW->RayWorldIntersection(vectorf(f.v + Vec3(0, 0, 0.5f)), vectorf(Vec3(0, 0, 3.0f)), nTypes, rwi_stop_at_pierceable, &hit, 1) ||
				pW->RayWorldIntersection(vectorf(f.v + Vec3(0, 0, 1.0f)), vectorf(d * 0.6f), nTypes, rwi_stop_at_pierceable, &hit, 1) ||
				pW->RayWorldIntersection(vectorf(f.v + Vec3(0, 0, 1.0f)), vectorf(d * -0.6f), nTypes, rwi_stop_at_pierceable, &hit, 1))
				continue;
			f.fYaw = RAD2DEG(atan2f(-d.x, d.y));       // (towards the ladder)
			f.fDist = (f.v - pEnt->GetPos()).Length();
			f.szName = pE->GetName();
			s_ladders.push_back(f);
		}
	}
	std::sort(s_ladders.begin(), s_ladders.end(), LadderNearer);
	return nAll;
}

bool CCoopManager::LadderFoot(int i, Vec3 &v, float &fYaw, string &szName)
{
	if (i < 0 || i >= (int)s_ladders.size())
		return false;
	v = s_ladders[i].v;
	fYaw = s_ladders[i].fYaw;
	szName = s_ladders[i].szName;
	return true;
}

// Round 0: the joined player climbs and jumps off; 1: the host; 2: the joined player goes down on it.
// s_nt.i1 = 100 * round + which foot.
int CCoopManager::NetTestLadder(int c, int ph)
{
	static bool s_bThere = false;
	float fNow = CoopSeconds(), fIn = fNow - s_nt.fPhase;
	int n = s_nt.n;
	SRepIn &r = s_rep[n];
	bool bLeave = c == NC_LEAVELADDER;
	if (bLeave && ph >= 4)
	{
		if (ph == 4 || ph == 5)
			return NetTestAway(ph == 4, "left on a ladder");
		CPlayer *pMe = m_players[n].bActive ? GetPlayer(m_players[n].id) : 0;
		if (ph == 6)
		{
			if (fIn < 3.0f)
				return 0;
			if (!pMe)
				FAILED("left on a ladder: gone again");
			bool bThere = (r.players[n].nFlags & RP_LADDER) != 0;
			PASS_OR(!pMe->m_stats.onLadder && !bThere, "left on a ladder, back: %s here, %s there, %s in hand (there %s)", pMe->m_stats.onLadder ? "STILL on a ladder" : "on foot", bThere ? "STILL on a ladder" : "on foot",
				TWeaponName(TWeapon(pMe)), TWeaponName(r.players[n].nWeapon));
			return 1;
		}
		return NetTestWalk(ph - 7, "left on a ladder");
	}
	int nRound = s_nt.i1 / 100, w = nRound == 1 ? 0 : n;
	CPlayer *pWho = GetPlayer(w ? m_players[w].id : GetP1Id());
	IEntity *pEnt = pWho ? pWho->GetEntity() : 0;
	if (!pEnt)
		FAILED("a player is gone");
	SRepPlayer &rw = r.players[w];
	bool bOnThere = (rw.nFlags & RP_LADDER) != 0;
	Vec3 vThere(rw.v[0], rw.v[1], rw.v[2]);
	if (ph == 0)
	{
		if (s_nt.i1 == 0)
		{
			int nAll = FindLadderFeet(pEnt);
			if (s_ladders.empty())
				SKIP("no ladder with free ground in front of it in this level (%d ladders)", nAll);
		}
		int nTry = s_nt.i1 % 100;
		if (nTry >= min(8, (int)s_ladders.size()))
			FAILED("P%d walked onto %d ladders from the ground, none took them", w + 1, nTry);
		const SLadderFoot &f = s_ladders[nTry];
		CoopTrack("SELFTEST online: P%d to ladder %s at %.1f %.1f %.1f, %.0f m away", w + 1, f.szName.c_str(), f.v.x, f.v.y, f.v.z, f.fDist);
		TestGive(w + 1, "MP5");
		NetPut(w, f.v);
		return 1;
	}
	int nFoot = s_nt.i1 % 100;
	float fYaw = nFoot < (int)s_ladders.size() ? s_ladders[nFoot].fYaw : 0;
	if (ph == 1)
	{
		NetLook(w, -60.0f, fYaw);                      // up along it
		if (fIn < 1.5f)
			return 0;
		s_nt.b1 = s_bThere = false;
		return 1;
	}
	if (ph == 2)
	{
		if (!s_nt.b1 && pWho->m_stats.onLadder)
		{
			s_nt.b1 = true;
			s_nt.f1 = fIn;
			s_nt.v1 = pEnt->GetPos();
		}
		s_bThere = s_bThere || bOnThere;
		if (!s_nt.b1 && fIn > 2.5f)
		{
			// the next one
			s_nt.i1++;
			s_nt.nPhase = 0;
			s_nt.fPhase = fNow;
			return 0;
		}
		if (!s_nt.b1 || fIn - s_nt.f1 < 1.3f)
		{
			float st[4] = { 0, 1, 0, 0 };
			TestPad(w, m_players[w].nPad >= 0 ? m_players[w].nPad : w, 0, 0.1f, st, false);
			return 0;
		}
		if (fIn - s_nt.f1 < 2.0f)
			return 0;                                  // (hangs still)
		float fUp = pEnt->GetPos().z - s_nt.v1.z, fOff = (pEnt->GetPos() - vThere).Length();
		PASS_OR(fUp > 0.5f && s_bThere && fOff < 0.7f && !TWeapon(pWho) && !rw.nWeapon, "P%d climbed %.1f m up %s; on the joined PC %s a ladder, %.2f m apart, weapon in hand here %s, there %s", w + 1, fUp,
			s_ladders[nFoot].szName.c_str(), s_bThere ? "on" : "NEVER on", fOff, TWeaponName(TWeapon(pWho)), TWeaponName(rw.nWeapon));
		if (!pWho->m_stats.onLadder)
			SKIP("P%d is off the ladder already", w + 1);
		return 1;
	}
	if (ph == 3)
	{
		if (bLeave)
			Ask(n, eTLeave, 3.0f);
		else if (nRound == 2)
			BodyTestDown(n);
		else
			NetAct(w, COOP_ACT_JUMP, 0.2f);
		return 1;
	}
	bool bOff = !pWho->m_stats.onLadder && !bOnThere;
	float fOff = (pEnt->GetPos() - vThere).Length();
	if (nRound == 2)
	{
		bool bDown = m_players[n].bDowned && (rw.nFlags & RP_DOWN) && (rw.nFlags & RP_LIMP);
		if (fIn < 3.0f || (!(bOff && bDown) && fIn < 6.0f))
			return 0;
		PASS_OR(bOff && bDown && fOff < 2.5f, "P%d went down on the ladder: %s here, %s and %s there, %s, %.1f m apart", n + 1, m_players[n].bDowned ? "down" : "NOT down", rw.nFlags & RP_DOWN ? "down" : "NOT down",
			rw.nFlags & RP_LIMP ? "limp" : "NOT limp", bOff ? "off the ladder on both" : "STILL on the ladder", fOff);
		return 2;
	}
	bool bArmed = TWeapon(pWho) && rw.nWeapon == TWeapon(pWho);
	if (fIn < 2.0f || (!(bOff && bArmed) && fIn < 6.0f))
		return 0;
	PASS_OR(bOff && bArmed && fOff < 0.7f, "P%d jumped off: %s, %.2f m apart, weapon in hand here %s, there %s", w + 1, bOff ? "off the ladder on both" : pWho->m_stats.onLadder ? "STILL on the ladder here" : "STILL on the ladder there",
		fOff, TWeaponName(TWeapon(pWho)), TWeaponName(rw.nWeapon));
	s_nt.i1 = (nRound + 1) * 100 + nFoot;              // (that ladder works)
	s_nt.nPhase = 0;
	s_nt.fPhase = fNow;
	return 0;
}

// Gone (bGoing), then back with a body.
static unsigned int s_nOthers = 0;            // joined PCs beside the one that leaves
static unsigned int OthersNow(int n)
{
	unsigned int m = 0;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (i != n && CoopNetSlot(i))
			m |= 1u << i;
	return m;
}

int CCoopManager::NetTestAway(bool bGoing, const char *szWhat)
{
	int n = s_nt.n;
	float fNow = CoopSeconds(), fIn = fNow - s_nt.fPhase;
	if (bGoing)
	{
		s_nOthers = OthersNow(n);
		if (!CoopNetSlot(n))
		{
			s_nt.i1 = m_nLevelCounter;
			return 1;
		}
		if (fIn > 15.0f)
			FAILED("%s: still connected after 15 s", szWhat);
		return 0;
	}
	if (m_fRestartAt > 0 || m_nLevelCounter != s_nt.i1)
		FAILED("%s: the host's game started again from the checkpoint meanwhile", szWhat);
	CPlayer *pMe = m_players[n].bActive ? GetPlayer(m_players[n].id) : 0;
	bool bBack = CoopNetSlot(n) && pMe && Answers(n) && fNow - s_rep[n].fAt < 1.5f && (s_rep[n].h.nFlags & RH_IN);
	if (!bBack)
	{
		for (int i = 1; i < COOP_MAX_PLAYERS && fIn > 5.0f; i++)
			if (i != n && !(s_nOthers & (1u << i)) && m_players[i].bRemote && Answers(i))
			{
				s_nt.n = i;
				FAILED("%s: came back as player %d, not as %d", szWhat, i + 1, n + 1);
			}
		if (fIn > 150.0f)
			FAILED("%s: not back after 150 s", szWhat);
		return 0;
	}
	CPlayer *pP1 = GetPlayer(GetP1Id());
	float d = pP1 && pP1->GetEntity() ? (pP1->GetEntity()->GetPos() - pMe->GetEntity()->GetPos()).Length() : -1.0f;
	NetResult(0, "%s: back as player %d after %.0f s, %s, %.0f m from player 1", szWhat, n + 1, fIn, m_players[n].bDowned ? "down" : "up", d);
	return 1;
}

// Back in the game: can they walk (steps 0 to 2)? By the bodies on both PCs.
static bool s_bWalkSeat = false;            // (they sat in a vehicle when it began)

int CCoopManager::NetTestWalk(int nStep, const char *szWhat)
{
	int n = s_nt.n;
	float fIn = CoopSeconds() - s_nt.fPhase;
	CPlayer *pMe = m_players[n].bActive ? GetPlayer(m_players[n].id) : 0;
	IEntity *pEnt = pMe ? pMe->GetEntity() : 0;
	if (!pEnt)
		FAILED("%s: gone again", szWhat);
	SRepPlayer &rn = s_rep[n].players[n];
	if (nStep == 0)
	{
		if (fIn < 4.0f)
			return 0;                        // (put next to the team, weapon in hand)
		if (m_players[n].bDowned)
			SKIP("%s: walking not looked at, they are down", szWhat);
		// (statics: one walk at a time, a new one begins with a new case or level)
		static int s_nMoved = 0, s_nLevel = -1;
		static float s_fCase = -1.0f;
		if (s_fCase != s_nt.fCase || s_nLevel != m_nLevelCounter)
		{
			s_fCase = s_nt.fCase;
			s_nLevel = m_nLevelCounter;
			s_nMoved = 0;
			s_bWalkSeat = false;
		}
		if (pMe->m_pVehicle || m_players[n].idRide)
		{
			if (s_bWalkSeat)
				FAILED("%s: they do not get out of the vehicle", szWhat);
			s_bWalkSeat = true;                 // (Fort begins in a boat: out of it first)
			SeatsEverybodyOut();
			s_nt.fPhase = CoopSeconds() - 1.0f;
			return 0;
		}
		float fOff = (pEnt->GetPos() - Vec3(rn.v[0], rn.v[1], rn.v[2])).Length();
		if (fOff > 5.0f)
			FAILED("%s: their body stands %.0f m from where it is on the host's PC", szWhat, fOff);
		if (!NetFreeWay(n, 4.0f, s_nt.fYaw) && !NetFreeWay(n, 2.5f, s_nt.fYaw))
		{
			// To some level ground near: what is looked at is whether the stick moves them.
			Vec3 v0 = pEnt->GetPos();
			bool bMoved = false;
			for (int k = 0; k < 48 && !bMoved && s_nMoved == 0; k++)
			{
				float a = DEG2RAD(30.0f * (k % 12)), f = 6.0f + 7.0f * (k / 12), z = 0;
				Vec3 v = v0 + Vec3(sinf(a) * f, cosf(a) * f, 0);
				if (!FloorUnder(v + Vec3(0, 0, 4.0f), 12.0f, pEnt, z, true))
					continue;
				v.z = z + 0.1f;
				pEnt->SetPos(v);
				I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
				// (both: Carrier put them under water, build 416)
				if (p3D->GetWaterLevel(&v) > z + 0.3f || p3D->GetWaterLevel(pEnt) > z + 0.3f || !NetFreeWay(n, 4.0f, s_nt.fYaw))
					continue;
				NetPut(n, v);
				bMoved = true;
			}
			if (!bMoved)
				pEnt->SetPos(v0);
			// (each kind of place once: moved already, and still none = the next kind)
			if (!bMoved && s_nMoved < 0)
				s_nMoved = 0;
			while (!bMoved && s_nMoved < 2)
				bMoved = NetGround(n, ++s_nMoved);
			if (bMoved)
			{
				if (s_nMoved == 0)
					s_nMoved = -1;
				s_nt.fPhase = CoopSeconds() - 1.0f;
				return 0;
			}
			NetPut(n, v0);
			SKIP("%s: walking not looked at, no free level ground near, no meadow, nobody of the level on any", szWhat);
		}
		CoopNetTestLook(n, Vec3(0, 0, s_nt.fYaw));
		return 1;
	}
	if (nStep == 1)
	{
		if (fIn < 0.6f)
			return 0;
		s_nt.v1 = pEnt->GetPos();
		float st[4] = { 0, 1, 0, 0 };
		TestPad(n, n, 0, 1.0f, st, false);
		return 1;
	}
	if (fIn < 2.5f)
		return 0;
	float d = (pEnt->GetPos() - s_nt.v1).Length();
	float fOff = (pEnt->GetPos() - Vec3(rn.v[0], rn.v[1], rn.v[2])).Length();
	NetResult(d > 1.5f && fOff < 0.7f ? 0 : 1, "%s, back in the game: stick forward for 1 s moves them %.1f m on the host's PC, %.2f m between the two PCs afterwards", szWhat, d, fOff);
	CPlayer *pP1 = GetPlayer(GetP1Id());
	if (s_bWalkSeat && pP1 && IsHandWeapon(pP1->GetSelectedWeaponId()))
		NetResult(IsHandWeapon(pMe->GetSelectedWeaponId()) && rn.nWeapon ? 0 : 1, "%s, out of the vehicle: P%d has %s in hand (there %s)", szWhat, n + 1, TWeaponName(TWeapon(pMe)), TWeaponName(rn.nWeapon));
	s_bWalkSeat = false;
	return 2;
}

// A checkpoint here and now.
void CCoopManager::NetTestSave()
{
	RunScript("local p = _localplayer; if (p) then local v, a = p:GetPos(), nil; local q = { x = v.x, y = v.y, z = v.z }; a = p:GetAngles(1);"
		" local b = { x = a.x, y = a.y, z = a.z }; Game:TouchCheckPoint(95, q, b); end");
	s_nt.bSaved = true;
	CoopTrack("SELFTEST online: a checkpoint is saved here");
}

const char *CCoopManager::NetTestScene()
{
	const char *szLevel = m_pGame->GetLevelName();
	for (int i = 0; i < (int)(sizeof(s_scenes) / sizeof(s_scenes[0])) && szLevel; i++)
		if (stricmp(szLevel, s_scenes[i].szLevel) == 0)
			return s_scenes[i].szEvent;
	return 0;
}

// The cases with loads, cutscenes and level changes.
int CCoopManager::NetTestLong(int c, int ph, float fIn)
{
	float fNow = CoopSeconds();
	int n = s_nt.n;
	SCoopPlayer &p = m_players[n];
	SRepIn &r = s_rep[n];
	SRepPlayer &rn = r.players[n];
	CPlayer *pMe = p.bActive ? GetPlayer(p.id) : 0, *pP1 = GetPlayer(GetP1Id());
	IEntity *pEnt = pMe ? pMe->GetEntity() : 0, *pP1Ent = pP1 ? pP1->GetEntity() : 0;
	bool bScene = c == NC_SCENEDOWN || c == NC_SCENEDRIVE || c == NC_SCENEJOIN || c == NC_LEAVESCENE || c == NC_SCENENOVOTE || c == NC_SCENELATE || c == NC_SCENEDOWNEND;
	bool bDrive = c == NC_LEAVEDRIVE || c == NC_LOADDRIVE || c == NC_SCENEDRIVE || c == NC_NEXTDRIVE;
	bool bLoad = c == NC_LOADDOWN || c == NC_LOADDRIVE || c == NC_LOADDOWNH || c == NC_LOADAWAY || c == NC_LOADTWICE || c == NC_LOADRIDE;
	bool bNext = c == NC_NEXTDOWN || c == NC_NEXTDRIVE;
	bool bInNow = CoopNetSlot(n) && pEnt && Answers(n) && fNow - r.fAt < 1.5f && (r.h.nFlags & RH_IN);
	char sz[256];

	// 0-9: the beginning, a checkpoint to go back to.
	if (ph == 0)
	{
		if (bScene && !NetTestScene())
			SKIP("no cutscene known for this level (Training, Fort and Carrier have one)");
		if (bScene && s_nt.bSceneUsed && s_nt.bSaved && s_nt.nSaveLevel >= 0)
		{
			// (it plays once: back to before it)
			s_nt.i1 = m_nLevelCounter;
			g_coopEvents.push_back("load");
			s_nt.nPhase = 5;
			s_nt.fPhase = fNow;
			return 0;
		}
		if ((bLoad || bScene || c == NC_BLEED || c == NC_ALLDOWN || c == NC_LEAVEREVIVE) && !s_nt.bSaved)
		{
			NetTestSave();
			s_nt.nSaveLevel = m_nLevelCounter;
		}
		return 1;
	}
	if (ph == 1)
	{
		if (fIn < 2.5f)
			return 0;
		s_nt.nPhase = 10;
		s_nt.fPhase = fNow;
		return 0;
	}
	if (ph == 5)
	{
		string szWhy;
		if (m_nLevelCounter != s_nt.i1 && NetTestReady(szWhy))
		{
			s_nt.nPhase = 10;
			s_nt.fPhase = fNow;
		}
		else if (fIn > 180.0f)
			FAILED("the checkpoint before the cutscene was not loaded in 180 s (%s)", szWhy.c_str());
		return 0;
	}

	// 10-19: down, at the wheel or away.
	if (ph == 10)
	{
		if (!pEnt || !pP1Ent)
			FAILED("a player is gone");
		if (bDrive || c == NC_LOADRIDE || c == NC_LEAVERIDE)
		{
			if (!NetTestWheel(n))
				SKIP("no free vehicle in this level now");
			if (bDrive)
				return 1;
			s_nt.nPhase = 16;
			s_nt.fPhase = fNow;
			return 0;
		}
		if (c == NC_ALLDOWN || c == NC_LOADTWICE || c == NC_LEAVEREVIVE)
		{
			s_nt.i1 = m_nLevelCounter;
			s_nt.b1 = false;
			coop_death_restart->Set(1);
			if (c == NC_LEAVEREVIVE)
				coop_bleedout_time->Set(15.0f);
			if (c != NC_LOADTWICE)
				BodyTestDown(0);
			if (c == NC_ALLDOWN)
				BodyTestDown(n);
			s_nt.nPhase = c == NC_LOADTWICE ? 30 : c == NC_ALLDOWN ? 31 : 80;
			s_nt.fPhase = fNow;
			return 0;
		}
		if (c == NC_LEAVESCENE || c == NC_SCENENOVOTE || c == NC_SCENELATE)
		{
			// (nobody is put down here: the vote cases watch the scene as it is)
			s_nt.nPhase = 60;
			s_nt.fPhase = fNow;
			return 0;
		}
		if (c == NC_SCENEJOIN || c == NC_LOADAWAY)
		{
			Ask(n, eTLeave, c == NC_LOADAWAY ? 25.0f : 0.5f);
			return 1;
		}
		if (c == NC_BLEED)
			coop_death_restart->Set(1);
		if (c == NC_RESPAWN)
		{
			coop_death_restart->Set(0);
			coop_respawn_time->Set(6.0f);
		}
		if (c == NC_BLEED || c == NC_RESPAWN)
			coop_bleedout_time->Set(4.0f);
		BodyTestDown(c == NC_LOADDOWNH ? 0 : n);
		return 1;
	}
	if (ph == 11)
	{
		if (bDrive)
		{
			if (fIn < 1.2f || !pEnt)
				return 0;
			_snprintf(sz, sizeof(sz), "Coop_TestDrive(%d, %d);", (int)s_nt.idVeh, (int)pEnt->GetId());
			RunScript(sz);
			return 1;
		}
		if (c == NC_SCENEJOIN || c == NC_LOADAWAY)
			return NetTestAway(true, "left") == 1 ? 1 : (fIn > 15.0f ? 2 : 0);
		if (fIn < 2.0f)
			return 0;
		if (c == NC_RESPAWN || c == NC_BLEED)
			return 1;
		if (!m_players[c == NC_LOADDOWNH ? 0 : n].bDowned)
			FAILED("they did not go down");
		return 1;
	}
	if (ph == 12)
	{
		if (bDrive)
		{
			bool bSits = pMe && pMe->m_pVehicle && rn.idSeat == (unsigned short)s_nt.idVeh;
			if (!bSits && fIn < 5.0f)
				return 0;
			if (!bSits)
				FAILED("they did not get in: %s here, seat %d there (vehicle %d)", pMe && pMe->m_pVehicle ? "in" : "NOT in", rn.idSeat, (int)s_nt.idVeh);
			if (c == NC_LEAVEDRIVE && pP1)
			{
				// The host rides along.
				IEntity *pV = GetEntity(s_nt.idVeh);
				if (pV && StartRide(0, pP1, pV, "self-test"))
					CoopTrack("SELFTEST online: player 1 rides along");
			}
			float st[4] = { 0, 1, 0, 0 };
			TestPad(n, n, 0, 1.5f, st, false);
		}
		return 1;
	}
	if (ph == 13)
	{
		if (bDrive && fIn < 2.5f)
			return 0;
		s_nt.i1 = m_nLevelCounter;
		s_nt.szWas = m_pGame->GetLevelName() ? m_pGame->GetLevelName() : "";
		s_nt.nPhase = c == NC_LEAVEDRIVE ? 20 : c == NC_BLEED ? 31 : bLoad ? 30 : bNext ? 40 : c == NC_RESPAWN ? 50 : 60;
		s_nt.fPhase = fNow;
		return 0;
	}

	// 16-18: the host drives, the joined player rides with them.
	if (ph == 16)
	{
		IEntity *pV = GetEntity(s_nt.idVeh);
		if (fIn < 1.2f)
			return 0;
		if (!pEnt || !pP1Ent || !pV)
			FAILED("a player or the vehicle is gone");
		_snprintf(sz, sizeof(sz), "Coop_TestDrive(%d, %d);", (int)s_nt.idVeh, (int)pP1Ent->GetId());
		RunScript(sz);
		StartRide(n, pMe, pV, "self-test");
		return 1;
	}
	if (ph == 17)
	{
		bool bHost = pP1 && pP1->m_pVehicle, bWith = pMe && (pMe->m_pVehicle || p.idRide) && rn.idSeat == (unsigned short)s_nt.idVeh;
		if ((!bHost || !bWith) && fIn < 5.0f)
			return 0;
		if (!bHost || !bWith)
			FAILED("the host is %s, the joined player %s with them (seat %d there, vehicle %d)", bHost ? "at the wheel" : "NOT in", bWith ? "is" : "is NOT", rn.idSeat, (int)s_nt.idVeh);
		float st[4] = { 0, 1, 0, 0 };
		TestPad(0, m_players[0].nPad, 0, 2.5f, st, false);
		return 1;
	}
	if (ph == 18)
	{
		if (fIn < 1.2f)
			return 0;
		s_nt.i1 = m_nLevelCounter;
		s_nt.nPhase = c == NC_LOADRIDE ? 30 : 70;
		s_nt.fPhase = fNow;
		return 0;
	}

	// 20-29: leaves at the wheel.
	if (ph == 20)
	{
		s_nt.b1 = m_players[0].idRide || (pP1 && pP1->m_pVehicle);
		Ask(n, eTLeave, 3.0f);
		return 1;
	}
	if (ph == 21)
	{
		int nR = NetTestAway(true, "left at the wheel");
		if (nR == 1)
			s_nt.fYaw = 0;
		return nR;
	}
	if (ph == 22)
	{
		if (fIn < 2.5f)
			return 0;
		_snprintf(sz, sizeof(sz), "Coop_TestDriver(%d);", (int)s_nt.idVeh);
		bool bFree = LuaTestResult("online", n + 1, sz, false) == 0;
		IEntity *pV = GetEntity(s_nt.idVeh);
		pe_status_dynamics sd;
		float fSpeed = pV && pV->GetPhysics() && pV->GetPhysics()->GetStatus(&sd) ? sd.v.Length() : 0;
		bool bP1 = pP1 && pP1->IsAlive() && !m_players[0].bDowned;
		PASS_OR(bFree && bP1, "left at the wheel%s: the driver's seat is %s, the vehicle runs at %.1f m/s, player 1 is %s", s_nt.b1 ? " with player 1 aboard" : "", bFree ? "free" : "STILL taken",
			fSpeed, bP1 ? "fine" : "NOT up");
		return 1;
	}
	if (ph == 23)
	{
		return NetTestAway(false, "left at the wheel");
	}
	if (ph >= 24 && ph <= 26)
		return NetTestWalk(ph - 24, "left at the wheel");

	// 30-39: a checkpoint is loaded.
	if (ph == 30)
	{
		g_coopEvents.push_back("load");
		return 1;
	}
	if (ph == 31)
	{
		if (m_nLevelCounter == s_nt.i1)
		{
			if (fIn > (c == NC_BLEED ? 40.0f : 25.0f))
				FAILED("%s", c == NC_BLEED ? "bled out, but no checkpoint was loaded in 40 s" : "no checkpoint was loaded in 25 s");
			return 0;
		}
		if (c == NC_BLEED)
			coop_bleedout_time->Set(s_nt.fBleed);
		if (c == NC_LOADTWICE && !s_nt.b1)
		{
			if (!IsGameRunning())
				return 0;
			s_nt.b1 = true;
			s_nt.i1 = m_nLevelCounter;
			s_nt.fPhase = fNow;
			g_coopEvents.push_back("load");
			return 0;
		}
		return 1;
	}
	if (ph == 32 || ph == 42)
	{
		bool bUp = bInNow && IsGameRunning() && !CoopNetWaiting() && pP1Ent && !IsCutscene() && pMe->IsAlive() && !p.bDowned && !(rn.nFlags & RP_DOWN) && !m_players[0].bDowned && pP1->IsAlive();
		if (!bUp)
		{
			if (IsCutscene() && fNow - s_nt.fDo > 3.0f)
			{
				s_nt.fDo = fNow;
				TestPad(0, 0, COOP_PAD_A, 1.4f, 0, false);
			}
			if (fIn > 180.0f)
				FAILED("after the %s: not everybody up in the game after 180 s (joined player %s, %s; player 1 %s)", ph == 32 ? "load" : "level change", bInNow ? "in the game" : "NOT in the game",
					p.bDowned ? "down" : "not down", m_players[0].bDowned ? "down" : "not down");
			return 0;
		}
		return 1;
	}
	if (ph == 33 || ph == 43)
	{
		// (weapons come a moment later)
		if (fIn < 5.0f)
			return 0;
		if (!pEnt || !pP1Ent)
			FAILED("after the %s: a player is gone again", ph == 33 ? "load" : "level change");
		float d = (pEnt->GetPos() - pP1Ent->GetPos()).Length();
		bool bSeat = pMe->m_pVehicle || p.idRide;
		bool bArmed = bSeat || (IsHandWeapon(pMe->GetSelectedWeaponId()) && rn.nWeapon);
		// (a level may begin without weapons)
		if (ph == 43 && !IsHandWeapon(pP1->GetSelectedWeaponId()))
			bArmed = true;
		PASS_OR(d < 30.0f && bArmed && !p.bDowned && !m_players[0].bDowned, "after the %s%s%s: everybody up, %.0f m apart, P%d has %s in hand (there %s)%s", ph == 33 ? "load" : "level change to ", ph == 33 ? "" : m_pGame->GetLevelName(), "",
			d, n + 1, TWeaponName(TWeapon(pMe)), TWeaponName(rn.nWeapon), bSeat ? ", in a vehicle" : "");
		if (ph == 43)
			s_nt.bSaved = s_nt.bSceneUsed = false;
		return 2;
	}

	// 40-49: the next level.
	if (ph == 40)
	{
		g_coopEvents.push_back("levelend");
		return 1;
	}
	if (ph == 41)
	{
		const char *szNow = m_pGame->GetLevelName();
		if (m_nLevelCounter == s_nt.i1 || !szNow || stricmp(szNow, s_nt.szWas.c_str()) == 0 || !IsGameRunning())
		{
			if (IsVideoUp() && fNow - s_nt.fDo > 3.0f)
			{
				s_nt.fDo = fNow;
				TestPad(0, 0, COOP_PAD_A, 1.4f, 0, false);
			}
			if (fIn > 200.0f)
				FAILED("the next level is not there after 200 s");
			return 0;
		}
		return 1;
	}

	// 50-59: comes back after bleeding out.
	if (ph == 50)
	{
		if (p.bBledOut || p.bWaitsBack)
			return 1;
		if (fIn > 15.0f)
			FAILED("they did not bleed out (%s)", p.bDowned ? "still down" : "up");
		return 0;
	}
	if (ph == 51)
	{
		bool bUp = pEnt && !p.bDowned && pMe->IsAlive() && bInNow && !(rn.nFlags & (RP_DOWN | RP_LIMP));
		if (m_nLevelCounter != s_nt.i1 || m_fRestartAt > 0)
			FAILED("the checkpoint was loaded although BLED-OUT RESPAWN is on");
		if (!bUp && fIn < 20.0f)
			return 0;
		coop_bleedout_time->Set(s_nt.fBleed);
		coop_respawn_time->Set(s_nt.fRespawn);
		coop_death_restart->Set(s_nt.nRestart);
		if (!bUp)
			FAILED("bled out: not back after 20 s (%s here, %s there)", p.bDowned ? "down" : "up", rn.nFlags & RP_DOWN ? "down" : "up");
		s_nt.f1 = fIn;
		return 1;
	}
	if (ph == 52)
	{
		if (fIn < 3.0f || !pEnt || !pP1Ent)
			return fIn > 10.0f ? 2 : 0;
		float d = (pEnt->GetPos() - pP1Ent->GetPos()).Length();
		PASS_OR(d < 15.0f && IsHandWeapon(pMe->GetSelectedWeaponId()), "bled out, back after %.0f s, %.0f m from player 1, %s in hand (there %s)", s_nt.f1, d, TWeaponName(TWeapon(pMe)), TWeaponName(rn.nWeapon));
		return 2;
	}

	// 60-69: a cutscene.
	if (ph == 60)
	{
		s_nt.bSceneUsed = true;
		s_nt.v1.x = pEnt && pP1Ent ? (pEnt->GetPos() - pP1Ent->GetPos()).Length() : 0;   // the car may be far off already
		g_coopEvents.push_back(NetTestScene());
		return 1;
	}
	if (ph == 61)
	{
		if (!IsCutscene())
		{
			if (fIn > 12.0f)
				SKIP("the event did not start a cutscene (it plays once)");
			return 0;
		}
		s_nt.f1 = 0;
		return 1;
	}
	if (ph == 62)
	{
		// Seen there too, then skipped: by the joined player, or by the host.
		if (c == NC_SCENEJOIN)
		{
			if (bInNow && s_nt.f1 <= 0)
				s_nt.f1 = max(fIn, 0.1f);
			if (IsCutscene() || (!bInNow && fIn < 150.0f))
				return 0;
			PASS_OR(bInNow, "joined during the cutscene: %s %.0f s after it began", bInNow ? "in the game" : "NOT in the game", s_nt.f1 > 0 ? s_nt.f1 : fIn);
			return 1;
		}
		if (!(r.h.nFlags & RH_CUT) && fIn < 8.0f)
			return 0;
		NetResult(r.h.nFlags & RH_CUT ? 0 : 1, "the cutscene %s on their PC (%.1f s after it began here)", r.h.nFlags & RH_CUT ? "plays" : "does NOT play", fIn);
		return 1;
	}
	if (c == NC_LEAVESCENE && ph >= 63 && ph <= 69)
	{
		if (ph == 63)
		{
			if (fIn < 2.0f)
				return 0;
			if (!IsCutscene())
				FAILED("the cutscene was over before they could leave");
			Ask(n, eTLeave, 1.0f);
			return 1;
		}
		if (ph == 64 || ph == 65)
			return NetTestAway(ph == 64, "left in the middle of a cutscene");
		if (ph == 66)
		{
			// (over by itself: the host's game went on without them)
			if ((IsCutscene() || !bInNow || (r.h.nFlags & RH_CUT) || fIn < 5.0f) && fIn < 120.0f)
				return 0;
			if (!pEnt || !pP1Ent)
				FAILED("after the cutscene: a player is gone");
			float d = (pEnt->GetPos() - pP1Ent->GetPos()).Length();
			PASS_OR(!IsCutscene() && !(r.h.nFlags & RH_CUT) && bInNow && pMe->IsAlive() && !p.bDowned && d < 40.0f, "after it: the cutscene is %s here and %s there, P%d is %s, %.0f m from player 1, %s in hand (there %s)",
				IsCutscene() ? "STILL on" : "over", r.h.nFlags & RH_CUT ? "STILL on" : "over", n + 1, p.bDowned ? "down" : "up", d, TWeaponName(TWeapon(pMe)), TWeaponName(rn.nWeapon));
			return 1;
		}
		return NetTestWalk(ph - 67, "left in the middle of a cutscene");
	}
	if ((c == NC_SCENENOVOTE || c == NC_SCENELATE) && ph >= 61 && ph <= 64)
	{
		// Nobody is hurt while a scene plays (no damage, CoopManager.cpp): one who goes down now is a fault.
		for (int k = 0; k < COOP_MAX_PLAYERS; k++)
			if (m_players[k].bActive && m_players[k].bDowned)
				FAILED("P%d went down during the scene, nobody put them down", k + 1);
	}
	if (c == NC_SCENELATE && (ph == 63 || ph == 64))
	{
		// The joined PC stands still just before the end (a slow PC): the host's cutscene waits for it.
		static int s_nHolds0, s_nGave0;
		static float s_fStill;
		if (ph == 63)
		{
			float fLeft = CoopNetCutLeft();
			if (fLeft < 0 || fLeft > 2.0f)
			{
				if (!IsCutscene() && fIn > 3.0f)
					SKIP("the cutscene was over before the joined PC could be stopped");
				return 0;
			}
			s_nHolds0 = CoopNetCutHolds();
			s_nGave0 = CoopNetCutGaveUp();
			s_fStill = fNow;
			Ask(n, eTStill, 3.5f);
			return 1;
		}
		if (IsCutscene() && fNow - s_fStill < 30.0f)
			return 0;
		if (fNow - s_fStill < 5.0f)
			return 0;        // (they wake up, and tell where they are)
		int nHolds = CoopNetCutHolds() - s_nHolds0, nGave = CoopNetCutGaveUp() - s_nGave0;
		PASS_OR(nHolds > 0 && nGave == 0 && !(r.h.nFlags & RH_CUT) && !IsCutscene(), "the host's cutscene waited %d time(s) for the PC that stood still, gave up %d, over here (%s) and there (%s) together",
			nHolds, nGave, IsCutscene() ? "NOT" : "yes", r.h.nFlags & RH_CUT ? "NOT" : "yes");
		return 1;
	}
	if (ph == 63)
	{
		if (c == NC_SCENEJOIN)
			return fIn < 4.0f ? 0 : 1;
		if (fIn < 3.0f)
			return 0;
		if (c == NC_SCENEDOWNEND)
			return 1;       // (nobody votes: it plays to its end)
		// (a skip is a vote: everybody holds A; in "novote" only the host does)
		for (int k = 0; k < COOP_MAX_PLAYERS; k++)
			if (m_players[k].bActive && (k == 0 || c != NC_SCENENOVOTE))
				TestPad(k, m_players[k].nPad >= 0 ? m_players[k].nPad : k, COOP_PAD_A, 1.6f, 0, false);
		s_nt.f2 = fNow;
		return 1;
	}
	if (ph == 64)
	{
		if (c == NC_SCENEJOIN)
			return 1;
		if (c == NC_SCENEDOWNEND)
		{
			// (the joined player is down on purpose, from the start; the scene runs out by itself)
			if ((IsCutscene() || (r.h.nFlags & RH_CUT)) && fIn < 200.0f)
				return 0;
			return 1;
		}
		if (c == NC_SCENENOVOTE)
		{
			if (fNow - s_nt.f2 < 5.0f)
				return 0;
			PASS_OR(IsCutscene() && (r.h.nFlags & RH_CUT), "only the host voted: the cutscene is %s here and %s there 5 s later", IsCutscene() ? "still on" : "OVER", r.h.nFlags & RH_CUT ? "still on" : "OVER");
			return 1;
		}
		bool bOver = !IsCutscene() && !(r.h.nFlags & RH_CUT);
		if (!bOver && fIn < 8.0f)
			return 0;
		NetResult(bOver ? 0 : 1, "everybody held A: the cutscene is %s here and %s there after %.1f s", IsCutscene() ? "STILL on" : "over", r.h.nFlags & RH_CUT ? "STILL on" : "over", fIn);
		return 1;
	}
	if (ph == 65)
	{
		if (fIn < 4.0f || ((IsCutscene() || !pEnt) && fIn < 90.0f))
			return 0;
		// (the revive at the scene's end takes a moment: look 2.5 s after it)
		static float s_fEndSeen;
		if (s_fEndSeen <= 0 || fNow < s_fEndSeen)
			s_fEndSeen = fNow;
		if (fNow - s_fEndSeen < 2.5f)
			return 0;
		s_fEndSeen = 0;
		if (!pEnt || !pP1Ent)
			FAILED("after the cutscene: a player is gone");
		float d = (pEnt->GetPos() - pP1Ent->GetPos()).Length();
		bool bOk = pMe->IsAlive() && !p.bDowned && (d < 40.0f || (c == NC_SCENEDRIVE && pMe->m_pVehicle && d < s_nt.v1.x + 40.0f));
		PASS_OR(bOk, "after the cutscene: P%d is %s, %.0f m from player 1 (%.0f m before)%s", n + 1, p.bDowned ? "down" : "up", d, s_nt.v1.x, pMe->m_pVehicle ? ", still at the wheel" : "");
		return 2;
	}

	// 70-79: leaves while the host drives them.
	if (ph == 70)
	{
		Ask(n, eTLeave, 3.0f);
		float st[4] = { 0, 1, 0, 0 };
		TestPad(0, m_players[0].nPad, 0, 2.0f, st, false);
		return 1;
	}
	if (ph == 71 || ph == 72)
		return NetTestAway(ph == 71, "left while riding with the host");
	if (ph == 73)
	{
		if (fIn < 2.5f)
			return 0;
		float d = pEnt && pP1Ent ? (pEnt->GetPos() - pP1Ent->GetPos()).Length() : 1e6f;
		bool bWith = pMe && (pMe->m_pVehicle || p.idRide);
		PASS_OR(d < 15.0f && pP1 && pP1->m_pVehicle, "back: %.0f m from the host, %s; the host is %s", d, bWith ? "in the vehicle" : "on foot", pP1 && pP1->m_pVehicle ? "still at the wheel" : "NOT at the wheel any more");
		SeatsEverybodyOut();
		return 1;
	}
	if (ph == 74)
		return fIn < 2.0f ? 0 : 1;
	if (ph >= 75 && ph <= 77)
		return NetTestWalk(ph - 75, "left while riding with the host");

	// 80-89: leaves in the middle of reviving the host. Nobody is up then: the host's game
	// goes back to the checkpoint, and they come back into it.
	if (ph == 80)
	{
		if (fIn < 2.0f)
			return 0;
		if (!m_players[0].bDowned || !pEnt || !pP1Ent)
			FAILED("the host did not go down");
		NetPut(n, TestSpotBeside(0, pP1Ent));
		return 1;
	}
	if (ph == 81)
	{
		if (fIn < 1.2f)
			return 0;
		NetAct(n, COOP_ACT_USE, coop_revive_time->GetFVal() + 1.0f);
		return 1;
	}
	if (ph == 82)
	{
		if (m_players[0].fReviveProgress < 0.3f && fIn < 4.0f)
			return 0;
		NetResult(m_players[0].bDowned && m_players[0].nReviver == n ? 0 : 1, "the joined player revives the host (%.0f%%) and leaves now", m_players[0].fReviveProgress * 100.0f);
		Ask(n, eTLeave, 3.0f);
		return 1;
	}
	if (ph == 83)
	{
		// (0.2 s till they are gone: the revive may just get done)
		int nR = NetTestAway(true, "left while reviving the host");
		if (nR != 1)
			return nR;
		s_nt.nPhase = 32;
		s_nt.fPhase = fNow;
		return 0;
	}
	FAILED("error in the test: phase %d", ph);
}

static float CaseLimit(int c)
{
	return c == NC_TENLOADS || c == NC_TENLEVELS ? 3600.0f : c >= NC_ST_FIRST || c == NC_THREE || c == NC_WATERCAR || c == NC_OWNJ || c == NC_OWNH || c == NC_JOINQUIT ? 900.0f : 420.0f;
}

void CCoopManager::NetTestTick()
{
	if (!s_nt.bOn)
		return;
	float fNow = CoopSeconds();
	if (s_nt.nStage < 0)
	{
		// A joined PC that answers.
		int n = -1;
		for (int i = 1; i < COOP_MAX_PLAYERS && n < 0; i++)
			if (m_players[i].bRemote && CoopNetCouchMain(i) <= 0 && Answers(i) && (s_rep[i].h.nFlags & RH_IN))
				n = i;
		if (n < 0 || !IsGameRunning() || CoopNetWaiting())
		{
			if (fNow - s_nt.fStage > 300.0f)
			{
				CoopTrack("SELFTEST online: SKIPPED - no joined PC with coop_net_test 1 within 5 minutes");
				s_nt.bOn = false;
			}
			return;
		}
		s_nt.n = n;
		if (s_nt.bCampaign)
		{
			s_nt.bOn = false;
			CoopTrack("SELFTEST online: P%d's PC answers, the campaign run starts", n + 1);
			RouteStart(s_nt.szArg.c_str());
			return;
		}
		s_nt.nPad0 = m_players[0].nPad;
		coop_god->Set(1);
		CoopTrack("SELFTEST online: started with P%d on another PC, %d cases%s", n + 1, (int)s_nt.cases.size(), s_nt.bCars ? " (the vehicles)" : "");
		s_nt.nStage = 0;
		s_nt.fStage = fNow;
		s_nt.fOk = 0;
	}
	ICVar *pIgnore = TVar("ai_ignoreplayer");
	if (pIgnore && pIgnore->GetIVal() != 1 && !OwnRuns())
		pIgnore->ForceSet("1");
	if (coop_god->GetIVal() != 1 && !OwnRuns())
		coop_god->Set(1);
	if (s_nt.bCars)
	{
		CarsTick();
		return;
	}
	if (s_nt.nAt >= (int)s_nt.cases.size())
	{
		NetTestEnd();
		return;
	}
	int c = s_nt.cases[s_nt.nAt];
	if (s_nt.nFresh)
	{
		NetTestFresh();
		return;
	}
	if (s_nt.nStage == 0)
	{
		string szWhy;
		if (NetTestReady(szWhy))
		{
			CoopTrack("SELFTEST online %s: begins (%s)", s_cases[c].szName, s_cases[c].szWhat);
			s_nt.nStage = 1;
			s_nt.nPhase = 0;
			s_nt.nBefore = s_nt.nPass + s_nt.nFail + s_nt.nSkip;
			s_nt.fPhase = s_nt.fCase = fNow;
			s_nt.i1 = 0;
			s_nt.nLevel = m_nLevelCounter;
			s_szKept = "";
			for (int i = 1; i < COOP_MAX_PLAYERS; i++)
				if (Answers(i) && CoopNetCouchMain(i) <= 0)
					Ask(i, eTKeep, 1800.0f);
		}
		else if (s_nt.nFreshAt != s_nt.nAt && s_nt.nFreshAll < 6 && fNow - s_nt.fStage > (!CoopNetHosting() || !IsGameRunning() ? 30.0f : 120.0f))
		{
			// The case before broke the game: that is its FAIL, the others get a new one.
			CoopTrack("SELFTEST online: %s for %.0f s: a fresh online game is started for the cases that are left", szWhy.c_str(), fNow - s_nt.fStage);
			s_nt.nFreshAt = s_nt.nAt;
			s_nt.nFreshAll++;
			s_nt.szFresh = m_pGame->GetLevelName() && m_pGame->GetLevelName()[0] ? m_pGame->GetLevelName() : "Training";
			s_nt.nFresh = 1;
			s_nt.fFresh = fNow;
		}
		else if (fNow - s_nt.fStage > 200.0f)
		{
			NetResult(1, "not begun: %s for 200 s", szWhy.c_str());
			if (!CoopNetHosting() || !CoopNetSlot(s_nt.n))
			{
				NetTestEnd();                      // (nobody to test with)
				return;
			}
			s_nt.nAt++;
			s_nt.fStage = fNow;
		}
		return;
	}
	if (s_nt.nStage == 1)
	{
		int nR = NetTestCase(c, s_nt.nPhase);
		if (nR == 1)
		{
			s_nt.nPhase++;
			s_nt.fPhase = fNow;
		}
		else if (nR == 2)
		{
			// (the comparison afterwards alone is no proof: "scenenovote" passed by it and never ran)
			if (s_nt.nPass + s_nt.nFail + s_nt.nSkip == s_nt.nBefore)
				NetResult(1, "error in the test: the case ended in phase %d without checking anything", s_nt.nPhase);
			HoldAi(false);
			RareRestore();
			s_nt.nStage = 2;
			s_nt.fStage = fNow;
			coop_death_restart->Set(s_nt.nRestart);
			coop_bleedout_time->Set(s_nt.fBleed);
			coop_respawn_time->Set(s_nt.fRespawn);
		}
		else if (fNow - s_nt.fCase > CaseLimit(c))
		{
			NetResult(1, "stopped after %.0f minutes in phase %d", CaseLimit(c) / 60.0f, s_nt.nPhase);
			HoldAi(false);
			RareRestore();
			s_nt.nStage = 2;
			s_nt.fStage = fNow;
		}
		return;
	}
	// Both PCs the same afterwards?
	string szBad;
	bool bIn = CoopNetSlot(s_nt.n) && Answers(s_nt.n) && (s_rep[s_nt.n].h.nFlags & RH_IN), bRuns = IsGameRunning();
	int nBad = DiffOpen(s_nt.n, (1 << CAT_PLAYERS) | (1 << CAT_GOALS) | (1 << CAT_OTHER) | (1 << CAT_PEOPLE), &szBad);
	if (fNow - s_nt.fStage < 6.0f || ((nBad || !bIn || !bRuns || fNow < s_fQuiet) && fNow - s_nt.fStage < 20.0f))
		return;
	if (!bRuns)
		NetResult(1, "afterwards: the host's game has no player 1 or does not run");
	else if (!bIn)
		NetResult(1, "afterwards: the joined player is not in the game");
	else
	{
		extern int g_nCoopBodyErrors;
		static int s_nBodyErrors = 0;
		if (g_nCoopBodyErrors != s_nBodyErrors)
			NetResult(1, "player 1 had no body or a partner's %d times and got their own back (\"error: player 1 lost their body\")", g_nCoopBodyErrors - s_nBodyErrors);
		s_nBodyErrors = g_nCoopBodyErrors;
		PASS_OR(nBad == 0, "afterwards: %s%s", nBad ? "different on the two PCs: " : "both PCs show the same", szBad.c_str());
	}
	if (!s_szKept.empty() && c != NC_OWNH)             // (there the host ended the game)
		NetResult(1, "%s", s_szKept.c_str());
	s_nt.nAt++;
	s_nt.nStage = 0;
	s_nt.fStage = fNow;
	s_nt.fOk = 0;
}

#include "CoopNetTestCars.inl"
#include "CoopNetTestRare.inl"
#include "CoopLoadTest.inl"
#include "CoopSaveTest.inl"
#include "CoopWaterTest.inl"

// The Buggy's gun seat: whoever sits there has the gun, the driver has none meanwhile, on
// both PCs. s_nt.v1 = the shots before (x = player 1, y = the joined player).
int CCoopManager::NetTestGunSeat(int c, int ph)
{
	float fNow = CoopSeconds(), fIn = fNow - s_nt.fPhase;
	int n = s_nt.n;
	SCoopPlayer &p = m_players[n];
	SRepIn &r = s_rep[n];
	SRepPlayer &rn = r.players[n], &r0 = r.players[0];
	CPlayer *pMe = p.bActive ? GetPlayer(p.id) : 0, *pP1 = GetPlayer(GetP1Id());
	IEntity *pEnt = pMe ? pMe->GetEntity() : 0, *pP1Ent = pP1 ? pP1->GetEntity() : 0;
	IEntity *pV = ph ? GetEntity(s_nt.idVeh) : 0;
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	char sz[200];
	bool bAway = (ph >= 42 && ph <= 44) || ph == 52;       // (a player or the car may be missing)
	if (!bAway && (!pEnt || !pP1Ent || (ph && ph < 53 && !pV)))
		FAILED("a player or the vehicle is gone");
	#define GS_GO(k) (s_nt.nPhase = (k), s_nt.fPhase = fNow, 0)
	#define GS_SEAT(e, k) (_snprintf(sz, sizeof(sz), "Coop_NT_Seat(%d, %d, %d);", (int)s_nt.idVeh, (int)(e)->GetId(), (k)), LuaTestResult("online", n + 1, sz, false))
	#define GS_OUT(e) (_snprintf(sz, sizeof(sz), "Coop_LeaveVehicle(%d);", (int)(e)->GetId()), RunScript(sz))
	#define GS_MARK() (s_nt.v1.x = pP1->GetWeaponInfo().fireLastShot, s_nt.v1.y = pMe->GetWeaponInfo().fireLastShot)
	unsigned short idV = (unsigned short)s_nt.idVeh;
	// both PCs: who sits in it, as here
	bool bSame = pMe && pP1 && (rn.idSeat == idV) == (pMe->m_pVehicle != 0) && (r0.idSeat == idV) == (pP1->m_pVehicle != 0);
	bool bMine = pMe && TWeapon(pMe) != 0, bHis = pP1 && TWeapon(pP1) != 0;
	bool bShotMe = pMe && pMe->GetWeaponInfo().fireLastShot != s_nt.v1.y, bShotP1 = pP1 && pP1->GetWeaponInfo().fireLastShot != s_nt.v1.x;
	switch (ph)
	{
	case 0:
	{
		CarScripts();
		int nId = 0;
		_snprintf(sz, sizeof(sz), "Coop_NT_GunCar(%d);", (int)pEnt->GetId());
		RunScript(sz);
		CoopGetNumber(pSS, "g_CoopTestVeh", nId);
		pV = nId > 0 ? GetEntity((EntityId)nId) : 0;
		if (!pV)
			SKIP("no free Buggy with a gun in this level (Training, Fort, Pier and Boat have some)");
		s_nt.idVeh = (EntityId)nId;
		Vec3 vTo;
		if (FindFreeSpot(pV, pEnt, 90.0f, 2.6f, vTo) < 0)
			vTo = pV->GetPos() + Vec3(3.5f, 0, 1.0f);
		NetPut(n, vTo);
		return GS_GO(1);
	}
	case 1:
	{
		if (fIn < 1.5f)
			return 0;
		bool bHostGun = c != NC_LEAVEGUNSEAT;
		int nA = GS_SEAT(bHostGun ? pEnt : pP1Ent, 1), nB = GS_SEAT(bHostGun ? pP1Ent : pEnt, 2);
		if (nA != 0 || nB != 0)
			FAILED("the driver %s, the gunner %s", nA ? "did NOT get in" : "sits", nB ? "did NOT get in" : "sits");
		return GS_GO(bHostGun ? 2 : 40);
	}

	// The host at the gun, the joined player at the wheel.
	case 2:
		if (fIn < 2.0f || ((!bSame || rn.nWeapon) && fIn < 6.0f))
			return 0;
		PASS_OR(bSame && bHis && !bMine && !rn.nWeapon, "host at the gun, P%d at the wheel: the PCs %s who sits there, the gunner has %s, the driver has %s here and %s on their PC", n + 1,
			bSame ? "agree" : "do NOT agree", TWeaponName(TWeapon(pP1)), TWeaponName(TWeapon(pMe)), TWeaponName(rn.nWeapon));
		GS_MARK();
		NetAct(0, COOP_ACT_FIRE, 1.0f);
		NetAct(n, COOP_ACT_FIRE, 1.0f);
		return GS_GO(3);
	case 3:
		if (fIn < 1.8f)
			return 0;
		PASS_OR(bShotP1 && !bShotMe, "both hold FIRE: the gunner (host) %s, the driver %s", bShotP1 ? "fires" : "does NOT fire", bShotMe ? "FIRES TOO" : "does not");
		if (c == NC_LOADGUNSEAT)
		{
			NetTestSave();
			return GS_GO(50);
		}
		GS_OUT(pP1Ent);
		return GS_GO(4);
	case 4:
		if (fIn < 1.5f || (!(bMine && rn.nWeapon) && fIn < 5.0f))
			return 0;
		NetResult(bMine && rn.nWeapon ? 0 : 1, "the gunner got out: the driver has %s here, %s on their PC", TWeaponName(TWeapon(pMe)), TWeaponName(rn.nWeapon));
		GS_MARK();
		NetAct(n, COOP_ACT_FIRE, 1.0f);
		return GS_GO(5);
	case 5:
		if (fIn < 1.8f)
			return 0;
		PASS_OR(bShotMe, "the driver alone holds FIRE: the gun %s", bShotMe ? "fires" : "does NOT fire");
		s_nt.i1 = 0;
		NetAct(n, COOP_ACT_SPRINT, 0.15f);
		return GS_GO(6);

	// The joined player changes to the gun by button, the host takes the wheel.
	case 6:
		if (fIn < 1.3f)
			return 0;
		if (!pMe->m_pVehicle)
			FAILED("P%d pressed the button for another seat and is out of it", n + 1);
		if (pMe->m_stats.inVehicleState != CPlayer::PVS_GUNNER)
		{
			if (++s_nt.i1 > 6)
			{
				NetResult(1, "P%d pressed the button for another seat %d times and never came to the gun", n + 1, s_nt.i1);
				if (GS_SEAT(pEnt, 2) != 0)
					return 2;
				return GS_GO(7);
			}
			NetAct(n, COOP_ACT_SPRINT, 0.15f);
			return GS_GO(6);
		}
		NetResult(0, "P%d came to the gun with the button for another seat", n + 1);
		return GS_GO(7);
	case 7:
		if (GS_SEAT(pP1Ent, 1) != 0)
			FAILED("the host does not get the wheel");
		return GS_GO(8);
	case 8:
	case 40:
	{
		if (fIn < 2.0f || ((!bSame || !rn.nWeapon) && fIn < 6.0f))
			return 0;
		float fOff = (pEnt->GetPos() - Vec3(rn.v[0], rn.v[1], rn.v[2])).Length();
		PASS_OR(bSame && bMine && rn.nWeapon && !bHis && fOff < 0.7f, "P%d at the gun, host at the wheel: the PCs %s who sits there, %.2f m apart, the gunner has %s here and %s on their PC, the driver has %s", n + 1,
			bSame ? "agree" : "do NOT agree", fOff, TWeaponName(TWeapon(pMe)), TWeaponName(rn.nWeapon), TWeaponName(TWeapon(pP1)));
		GS_MARK();
		NetAct(0, COOP_ACT_FIRE, 1.0f);
		NetAct(n, COOP_ACT_FIRE, 1.0f);
		return GS_GO(ph + 1);
	}
	case 9:
	case 41:
		if (fIn < 1.8f)
			return 0;
		PASS_OR(bShotMe && !bShotP1, "both hold FIRE: the gunner (P%d) %s, the driver %s", n + 1, bShotMe ? "fires" : "does NOT fire", bShotP1 ? "FIRES TOO" : "does not");
		if (ph == 41)
		{
			Ask(n, eTLeave, 3.0f);
			return GS_GO(42);
		}
		BodyTestDown(n);
		return GS_GO(10);
	case 10:
		if (fIn < 3.0f || (!bHis && fIn < 6.0f))
			return 0;
		PASS_OR(p.bDowned && !pMe->m_pVehicle && rn.idSeat != idV && (rn.nFlags & RP_DOWN) && bHis, "went down at the gun: %s the car here, %s it there, %s there, the driver has %s", pMe->m_pVehicle ? "STILL in" : "out of",
			rn.idSeat == idV ? "STILL in" : "out of", rn.nFlags & RP_DOWN ? "down" : "NOT down", TWeaponName(TWeapon(pP1)));
		return 2;

	// Leaves the game at the gun.
	case 42:
	{
		int nR = NetTestAway(true, "left at the Buggy's gun");
		return nR == 1 ? GS_GO(43) : nR;
	}
	case 43:
	{
		if (fIn < 2.5f)
			return 0;
		if (!pP1 || !pV)
			FAILED("the host or the car is gone");
		const char *szWho = 0;
		_snprintf(sz, sizeof(sz), "Coop_NT_Look(%d);", (int)s_nt.idVeh);
		RunScript(sz);
		if (!pSS->GetGlobalValue("g_NTS", szWho) || !szWho)
			szWho = "";
		bool bFree = strstr(szWho, "2=") == 0;
		PASS_OR(bFree && bHis && pP1->m_pVehicle, "left at the Buggy's gun: its seat is %s, the driver (host) is %s and has %s", bFree ? "free" : "STILL taken", pP1->m_pVehicle ? "at the wheel" : "OUT of it", TWeaponName(TWeapon(pP1)));
		return GS_GO(44);
	}
	case 44:
	{
		int nR = NetTestAway(false, "left at the Buggy's gun");
		return nR == 1 ? GS_GO(45) : nR;
	}
	case 45:
	case 46:
	case 47:
		return NetTestWalk(ph - 45, "left at the Buggy's gun");

	// The checkpoint that was saved with both aboard.
	case 50:
		if (fIn < 2.5f)
			return 0;
		s_nt.i1 = m_nLevelCounter;
		g_coopEvents.push_back("load");
		return GS_GO(52);
	case 52:
	{
		bool bUp = m_nLevelCounter != s_nt.i1 && IsGameRunning() && !CoopNetWaiting() && pEnt && pP1Ent && pMe->IsAlive() && pP1->IsAlive() && CoopNetSlot(n) && Answers(n) && fNow - r.fAt < 1.5f && (r.h.nFlags & RH_IN);
		if (bUp)
			return GS_GO(53);
		if (fIn > 180.0f)
			FAILED("after the load: not everybody up in the game after 180 s");
		return 0;
	}
	case 53:
	{
		if (fIn < 6.0f)
			return 0;
		s_nt.bSaved = false;                   // (the other cases save one on foot)
		bool bGun = pP1->m_pVehicle && pP1->m_stats.inVehicleState == CPlayer::PVS_GUNNER;
		bool bWheel = pMe->m_pVehicle && pMe->m_stats.inVehicleState == CPlayer::PVS_DRIVER;
		float d = (pEnt->GetPos() - pP1Ent->GetPos()).Length();
		PASS_OR(bHis && d < 30.0f && bGun && bWheel && r0.idSeat && rn.idSeat && !bMine && !rn.nWeapon,
			"after the load: the host is %s (there %s) with %s, P%d is %s (there %s) with %s here and %s there, %.0f m apart", bGun ? "at the gun" : pP1->m_pVehicle ? "in another seat" : "on foot", r0.idSeat ? "seated" : "on foot",
			TWeaponName(TWeapon(pP1)), n + 1, bWheel ? "at the wheel" : pMe->m_pVehicle ? "in another seat" : "on foot", rn.idSeat ? "seated" : "on foot", TWeaponName(TWeapon(pMe)), TWeaponName(rn.nWeapon), d);
		GS_MARK();
		NetAct(0, COOP_ACT_FIRE, 1.0f);
		return GS_GO(54);
	}
	case 54:
		if (fIn < 1.8f)
			return 0;
		PASS_OR(bShotP1, "after the load: the host %s", bShotP1 ? "fires" : "does NOT fire");
		return 2;
	}
	#undef GS_GO
	#undef GS_SEAT
	#undef GS_OUT
	#undef GS_MARK
	return 2;
}

static void OnCarIn(SIn &in)
{
	SRepCar c;
	if (!in.Get(&c, sizeof(c)))
		return;
	c.szSeats[sizeof(c.szSeats) - 1] = 0;
	OnCar(c);
}

//////////////////////////////////////////////////////////////////////
void CoopNetTestInit()
{
	coop_net_test = TGame()->GetSystem()->GetIConsole()->CreateVariable("coop_net_test", "0", 0,
		"Test: 1 on a joined PC: the host's tests may use its controller and view, leave and join again, and it reports what it shows");
	CoopNetHandle(eNetTest, OnTest);
}

void CoopNetTestFrame()
{
	if (!TGame() || !g_pCoop || !coop_net_test)
		return;
	if (coop_net_test->GetIVal() && !CoopNetHosting())
		ClientFrame();
	if (CoopNetHosting())
		HostFrame();
	g_pCoop->NetTestOwn();
	g_pCoop->LoadTest();
	g_pCoop->SaveTest();
	g_pCoop->BodyWatchFrame();
	g_pCoop->NetTestTick();
}

#endif // FC_LOCAL_COOP
