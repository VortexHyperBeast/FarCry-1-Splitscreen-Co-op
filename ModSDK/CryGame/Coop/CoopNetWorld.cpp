//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, the level's world and story.
//
// The host's game decides everything here. The game's own network code already
// carries the script state of every level entity (doors, lifts, blown up things)
// and who sits in a vehicle's own seats. This adds what it leaves out:
//  - things of the level that moved, were hidden or removed (crates, wrecks, ...)
//  - cutscenes and other sequences: start, end, and the skip of one
//  - riders: players 2-4 sitting along in a vehicle (CoopRide.cpp)
//  - the use text ("Press USE to ...") of a player on another PC
//  - through the scripts (CoopNetWorld.lua): events that are only seen or heard,
//    objectives, messages, sounds, videos, water levels
// Bodies, health, weapons and pickups: CoopNetPlayers.cpp.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopInput.h"
#include "CoopOnline.h"
#include "CoopNetWorld.h"
#include "CoopNetDrive.h"
#include "CoopNetSave.h"
#include "CoopNetCouch.h"
#include "Game.h"
#include "XServer.h"
#include "XClient.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include <vector>
#include <map>
#include <IEntitySystem.h>
#include <IScriptSystem.h>
#include <IMovieSystem.h>
#include <IPhysics.h>
#include <ICryAnimation.h>

#include "CoopNetWorldLua.inl"

enum EWorldMsg
{
	eWFull = 1,    // what is hidden and gone, for somebody who joined
	eWChange,      // one thing was hidden, shown or removed
	eWMove,        // things that moved
	eWSeq,         // a sequence starts or stops
	eWRide,        // a player sits along in a vehicle, or not any more
	eWLabel,       // the use text for your view
	eWSkip         // client: skip the cutscene
};
enum { eSeqStop = 0, eSeqPlay, eSeqSync, eSeqSynced, eSeqTime };

static const float kMoveMin  = 0.03f;    // metres
static const float kTurnMin  = 2.0f;     // degrees
static const int   kPerMove  = 25;       // things in one message (900 bytes at most, check bytes too)
static const int   kPerFull  = 1600;     // (a multiple of 4)

struct SWorldEnt
{
	EntityId id;
	string   szClass;
	Vec3     vXmlPos, vXmlAng;
	Vec3     vSent, aSent;     // host: what the others know; client: what the host said last
	float    fSentAt;
	float    fToldAt;          // client: when the host's last word came (fSentAt is moved on here too)
	bool     bLooked;          // the flags below are known
	bool     bPickup;          // not ours
	bool     bLift;            // moves by itself on every PC while it runs
	bool     bDoor;            // moves by itself on every PC
	bool     bFlies;           // a helicopter
	bool     bGone, bHidden;
};
static std::vector<SWorldEnt> s_ents;
static int   s_nNext = 0;             // the next one to look at
static bool  s_bMatch = true;         // client: the same level file as the host's

struct SWorldMove { int n; Vec3 vPos, vAng, vVel; float fAt; bool bLead; };
static std::vector<SWorldMove> s_moves;    // client: on their way

struct SWorldSeq
{
	string szName;
	float  fTime;              // host: when last seen; client: the same
	bool   bCut;
	bool   bSeen;
	float  fStopAt;            // client: the host's has ended, ours should too by then (0 = still running there)
	bool   bAsked;             // client: skip asked for
};
static std::vector<SWorldSeq> s_seqs;      // host: playing now; client: playing on the host
static std::vector<string>    s_synced;    // client: while the list comes in

struct SWorldRide
{
	EntityId idBody, idVehicle;
	Vec3     vLocal;
	string   szAnim;
	float    fYaw;             // client: the vehicle's, for the own look
	bool     bOn;              // client: held in the seat
	bool     bAnim;
	void Clear() { idBody = idVehicle = 0; vLocal = Vec3(0, 0, 0); szAnim = ""; fYaw = 0; bOn = bAnim = false; }
};
static SWorldRide s_rides[COOP_MAX_PLAYERS];
static string s_szLabel[COOP_MAX_PLAYERS];     // host: sent; client: [0] = mine
static int    s_nRole = 0;
static float  s_fNextScript = 0, s_fNextSlow = 0;

static IEntity *WorldEntity(EntityId id)
{
	IEntity *pEnt = id ? CoopNetGame()->GetSystem()->GetIEntitySystem()->GetEntity(id) : 0;
	return pEnt && !pEnt->IsGarbage() ? pEnt : 0;
}

static CPlayer *WorldPlayer(IEntity *pEnt)
{
	CPlayer *pPlayer = 0;
	if (!pEnt || !pEnt->GetContainer() || !pEnt->GetContainer()->QueryContainerInterface(CIT_IPLAYER, (void **)&pPlayer))
		return 0;
	return pPlayer;
}

static void WorldScript(const char *szCode)
{
	if (g_pCoop)
		g_pCoop->RunScript(szCode);
}

static bool Differs(const Vec3 &vA, const Vec3 &aA, const Vec3 &vB, const Vec3 &aB)
{
	return (vA - vB).Length() > kMoveMin || fabsf(CoopAngle180(aA.x - aB.x)) > kTurnMin ||
		fabsf(CoopAngle180(aA.y - aB.y)) > kTurnMin || fabsf(CoopAngle180(aA.z - aB.z)) > kTurnMin;
}

//////////////////////////////////////////////////////////////////////
// The scripts.
//////////////////////////////////////////////////////////////////////
static void WorldLibrary()
{
	IScriptSystem *pSS = CoopNetGame()->GetSystem()->GetIScriptSystem();
	int nVersion = 0;
	if (CoopGetNumber(pSS, "Coop_NW_Version", nVersion) && nVersion == 1)
		return;
	string szAll;
	for (int i = 0; i < sizeof(s_coopNetWorldLua) / sizeof(s_coopNetWorldLua[0]); i++)
		szAll += s_coopNetWorldLua[i];
	pSS->ExecuteBuffer(szAll.c_str(), szAll.size());
	nVersion = 0;
	CoopGetNumber(pSS, "Coop_NW_Version", nVersion);
	CoopTrack("online: world scripts %s", nVersion == 1 ? "loaded" : "FAILED to load (error, see log.txt)");
	s_nRole = 0;
}

void CoopNetWorldRole()
{
	int nRole = CoopNetHosting() ? 1 : CoopNetClient() ? 2 : 0;
	if (!CoopNetGame() || (nRole == 0 && s_nRole == 0))
		return;
	WorldLibrary();       // (a script system that started anew has lost it: s_nRole is 0 then)
	if (nRole == s_nRole)
		return;
	s_nRole = nRole;
	char sz[64];
	_snprintf(sz, sizeof(sz), "if (Coop_NW_Start) then Coop_NW_Start(%d); end", nRole);
	WorldScript(sz);
	CoopTrack("online: world of the level: %s", nRole == 1 ? "sent to the others" : nRole == 2 ? "the host's" : "our own again");
}

void CoopNetWorldClass(const char *szClass)
{
	if (s_nRole == 0 || !szClass)
		return;
	char sz[160];
	_snprintf(sz, sizeof(sz), "if (Coop_NW_PatchClass) then Coop_NW_PatchClass(\"%s\"); end", szClass);
	sz[sizeof(sz) - 1] = 0;
	WorldScript(sz);
}

//////////////////////////////////////////////////////////////////////
// The level's entities.
//////////////////////////////////////////////////////////////////////
void CoopNetLevelClear()
{
	s_ents.clear();
	s_moves.clear();
	s_seqs.clear();
	s_synced.clear();
	s_nNext = 0;
	s_bMatch = true;
	if (CoopNetClient())
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			s_rides[i].Clear();
			s_szLabel[i] = "";
		}
}

void CoopNetLevelEntity(EntityId id, const char *szClass, const Vec3 &vPos, const Vec3 &vAng)
{
	SWorldEnt e;
	e.id = id;
	e.szClass = szClass ? szClass : "";
	e.vXmlPos = e.vSent = vPos;
	e.vXmlAng = e.aSent = vAng;
	e.fSentAt = e.fToldAt = 0;
	e.bLooked = e.bPickup = e.bLift = e.bDoor = e.bFlies = e.bGone = e.bHidden = false;
	if (s_ents.size() < 65000)
		s_ents.push_back(e);
}

static void LookUp(SWorldEnt &e)
{
	if (e.bLooked)
		return;
	e.bLooked = true;
	const char *sz = e.szClass.c_str();
	e.bLift = strstr(sz, "Elevator") != 0;
	e.bDoor = strstr(sz, "Door") != 0;
	e.bFlies = strcmp(sz, "Gunship") == 0 || strcmp(sz, "V22") == 0;
	EntityClass *pClass = CoopNetGame()->GetClassRegistry()->GetByClass(sz, false);
	if (pClass)
	{
		string szPath = pClass->strFullScriptFile.empty() ? pClass->strScriptFile : pClass->strFullScriptFile;
		string szLow;
		for (size_t i = 0; i < szPath.size(); i++)
			szLow += (char)tolower((unsigned char)szPath.c_str()[i]);
		e.bPickup = strstr(szLow.c_str(), "pickup") != 0;
	}
}

// Its place is ours to send (people and vehicles have their own way).
static bool Placed(SWorldEnt &e, IEntity *pEnt)
{
	if (e.bPickup || e.bDoor || pEnt->GetNetPresence() || pEnt->GetContainer() || pEnt->IsBound())
		return false;
	if (e.bLift)
	{
		const char *szState = pEnt->GetState();
		if (szState && (strstr(szState, "Opening") || strstr(szState, "Closing")))
			return false;
	}
	return true;
}

static bool InSequence(IEntity *pEnt, const std::vector<IEntity *> &list)
{
	for (size_t i = 0; i < list.size(); i++)
		if (list[i] == pEnt)
			return true;
	return false;
}

// A node with keys for its place or angles. Many only get events: Fort's "patrolboat" sends its
// two gunships off and lists them for 125 s, while the host's AI flies them. Nobody told the
// joined PC where they were, they stood at the start with their crews (runs 381, 416).
static bool NodeMoves(IAnimSequence *pSeq, int n)
{
	IAnimBlock *pBlock = pSeq->GetAnimBlock(n);
	IAnimTrack *pPos = pBlock ? pBlock->GetTrack(APARAM_POS) : 0, *pRot = pBlock ? pBlock->GetTrack(APARAM_ROT) : 0;
	return (pPos && pPos->GetNumKeys() > 0) || (pRot && pRot->GetNumKeys() > 0);
}

// What the sequences that run now move by themselves (on every PC).
static void SequenceEntities(std::vector<IEntity *> &list)
{
	IMovieSystem *pMovie = CoopNetGame()->GetSystem()->GetIMovieSystem();
	for (size_t i = 0; pMovie && i < s_seqs.size(); i++)
	{
		IAnimSequence *pSeq = pMovie->FindSequence(s_seqs[i].szName.c_str());
		for (int n = 0; pSeq && n < pSeq->GetNodeCount(); n++)
		{
			IAnimNode *pNode = pSeq->GetNode(n);
			IEntity *pEnt = pNode ? pNode->GetEntity() : 0;
			if (pEnt && NodeMoves(pSeq, n))
				list.push_back(pEnt);
		}
	}
}

int CoopNetLevelCount() { return s_bMatch ? (int)s_ents.size() : 0; }

void CoopNetLevelLook(const unsigned short *pIdx, int n, SCoopLevelLook *pOut)
{
	std::vector<IEntity *> seqEnts;
	SequenceEntities(seqEnts);
	for (int k = 0; k < n; k++)
	{
		SCoopLevelLook &o = pOut[k];
		memset(&o, 0, sizeof(o));
		o.szName = o.szState = "";
		if (!s_bMatch || pIdx[k] >= s_ents.size())
			continue;
		SWorldEnt &e = s_ents[pIdx[k]];
		LookUp(e);
		IEntity *pEnt = WorldEntity(e.id);
		if (pEnt && InSequence(pEnt, seqEnts))
			continue;
		o.szClass = e.szClass.c_str();
		o.bPickup = e.bPickup;
		o.bDoor = e.bDoor;
		o.bGone = pEnt == 0;
		if (!pEnt)
			continue;
		o.szName = pEnt->GetName() ? pEnt->GetName() : "";
		o.szState = pEnt->GetState() ? pEnt->GetState() : "";
		o.bPerson = WorldPlayer(pEnt) != 0;
		o.bHidden = pEnt->IsHidden();
		o.bPlaced = Placed(e, pEnt);
		o.v = pEnt->GetPos();
	}
}

struct SMoveOut
{
	CStream stm;
	int n;
	int nTo;
	SMoveOut(int nSlot) : n(0), nTo(nSlot) {}
	void Add(int nEnt, const Vec3 &v, const Vec3 &a)
	{
		if (n == 0)
			stm.Write((unsigned char)eWMove);
		stm.Write(true);
		stm.Write((unsigned short)nEnt);
		float f[6] = { v.x, v.y, v.z, a.x, a.y, a.z };
		stm.WriteBits((BYTE *)f, sizeof(f) * 8);
		if (++n >= kPerMove)
			Flush();
	}
	void Flush()
	{
		if (n == 0)
			return;
		stm.Write(false);
		CoopNetSend(nTo, eNetWorld, stm);
		stm.Reset();
		n = 0;
	}
};

static void HostEntities()
{
	int nAll = (int)s_ents.size();
	if (nAll == 0)
		return;
	std::vector<IEntity *> seqEnts;
	SequenceEntities(seqEnts);
	float fNow = CoopSeconds();
	SMoveOut out(-1);
	int nLook = nAll / 6 + 1;
	for (int k = 0; k < nLook; k++)
	{
		if (s_nNext >= nAll)
			s_nNext = 0;
		int i = s_nNext++;
		SWorldEnt &e = s_ents[i];
		LookUp(e);
		if (e.bPickup)
			continue;
		IEntity *pEnt = WorldEntity(e.id);
		bool bGone = pEnt == 0;
		bool bHidden = pEnt && !WorldPlayer(pEnt) && pEnt->IsHidden();
		if (bGone != e.bGone || bHidden != e.bHidden)
		{
			e.bGone = bGone;
			e.bHidden = bHidden;
			CStream stm;
			stm.Write((unsigned char)eWChange);
			stm.Write((unsigned short)i);
			stm.Write(bGone);
			stm.Write(bHidden);
			CoopNetSend(-1, eNetWorld, stm);
		}
		if (!pEnt || !Placed(e, pEnt) || (fNow - e.fSentAt < (e.bFlies ? 0.08f : 0.15f) && fNow >= e.fSentAt))
			continue;
		Vec3 v = pEnt->GetPos(), a = pEnt->GetAngles();
		if (!Differs(v, a, e.vSent, e.aSent) || InSequence(pEnt, seqEnts))
			continue;
		e.vSent = v;
		e.aSent = a;
		e.fSentAt = fNow;
		out.Add(i, v, a);
	}
	out.Flush();
}

// Somebody has the level now: how it looks here.
static void SendWorld(int nSlot)
{
	int nAll = (int)s_ents.size(), nMoved = 0, nGone = 0;
	for (int nAt = 0; nAt < nAll || nAt == 0; nAt += kPerFull)
	{
		int n = min(kPerFull, nAll - nAt);
		CStream stm;
		stm.Write((unsigned char)eWFull);
		stm.Write((unsigned short)nAll);
		stm.Write((unsigned short)nAt);
		stm.Write((unsigned short)n);
		BYTE bits[kPerFull / 4];       // 2 bits each: gone, hidden
		memset(bits, 0, sizeof(bits));
		for (int i = nAt; i < nAt + n; i++)
		{
			SWorldEnt &e = s_ents[i];
			LookUp(e);
			IEntity *pEnt = WorldEntity(e.id);
			bool bGone = pEnt == 0 && !e.bPickup;
			bool bHidden = pEnt && !e.bPickup && !WorldPlayer(pEnt) && pEnt->IsHidden();
			int k = i - nAt;
			bits[k / 4] |= ((bGone ? 1 : 0) | (bHidden ? 2 : 0)) << (k % 4 * 2);
			if (bGone)
				nGone++;
		}
		if (n > 0)
			stm.WriteBits(bits, (n + 3) / 4 * 8);
		CoopNetSend(nSlot, eNetWorld, stm);
	}
	SMoveOut out(nSlot);
	for (int i = 0; i < nAll; i++)
	{
		SWorldEnt &e = s_ents[i];
		IEntity *pEnt = WorldEntity(e.id);
		if (!pEnt || !Placed(e, pEnt))
			continue;
		Vec3 v = pEnt->GetPos(), a = pEnt->GetAngles();
		if (Differs(v, a, e.vXmlPos, e.vXmlAng))
		{
			out.Add(i, v, a);
			nMoved++;
		}
	}
	out.Flush();
	CoopTrack("online: P%d gets the level: %d things, %d gone, %d somewhere else", nSlot + 1, nAll, nGone, nMoved);
}

static void ApplyFlags(int i, bool bGone, bool bHidden)
{
	SWorldEnt &e = s_ents[i];
	IEntity *pEnt = WorldEntity(e.id);
	if (!pEnt)
		return;
	if (bGone)
	{
		if (pEnt->GetId() != CoopNetGame()->m_pClient->GetPlayerId())
			CoopNetGame()->GetSystem()->GetIEntitySystem()->RemoveEntity(e.id);
		return;
	}
	LookUp(e);
	if (!e.bPickup && !WorldPlayer(pEnt) && pEnt->IsHidden() != bHidden)
		pEnt->Hide(bHidden);
}

static void SetMove(int i, const Vec3 &v, const Vec3 &a)
{
	SWorldEnt &e = s_ents[i];
	LookUp(e);
	// (a helicopter is shown where it is by now, not where it was: 2 to 3 m behind on 381, so
	// a joined player's shots, which the host judges, went past it)
	float fNow = CoopSeconds(), fPast = fNow - e.fToldAt;
	Vec3 vVel(0, 0, 0);
	if (e.bFlies && fPast > 0.03f && fPast < 0.6f && (v - e.vSent).Length() < 60.0f * fPast)
		vVel = (v - e.vSent) * (1.0f / fPast);
	e.vSent = v;
	e.aSent = a;
	e.fSentAt = e.fToldAt = fNow;
	for (size_t k = 0; k < s_moves.size(); k++)
		if (s_moves[k].n == i)
		{
			s_moves[k].vPos = v;
			s_moves[k].vAng = a;
			s_moves[k].vVel = s_moves[k].vVel * 0.5f + vVel * 0.5f;      // (messages come unevenly)
			s_moves[k].fAt = fNow;
			s_moves[k].bLead = e.bFlies;
			return;
		}
	SWorldMove m;
	m.n = i;
	m.vPos = v;
	m.vAng = a;
	m.vVel = vVel;
	m.fAt = fNow;
	m.bLead = e.bFlies;
	s_moves.push_back(m);
}

static void ClientMoves(float fDt)
{
	float fPart = min(1.0f, fDt / 0.1f);
	for (size_t k = 0; k < s_moves.size(); )
	{
		SWorldMove &m = s_moves[k];
		IEntity *pEnt = WorldEntity(s_ents[m.n].id);
		bool bDone = pEnt == 0;
		if (pEnt)
		{
			Vec3 v = pEnt->GetPos(), a = pEnt->GetAngles();
			Vec3 vTo = m.vPos;
			float fAge = CoopSeconds() - m.fAt;
			bool bLead = m.bLead && fAge >= 0 && fAge < 0.35f;
			if (bLead)
				vTo += m.vVel * (fAge + 0.1f);       // (0.1 = what fPart lags behind)
			Vec3 d = vTo - v;
			Vec3 t(CoopAngle180(m.vAng.x - a.x), CoopAngle180(m.vAng.y - a.y), CoopAngle180(m.vAng.z - a.z));
			float fOff = d.Length();
			if (fOff > (m.bLead ? 12.0f : 3.0f) || (!bLead && fOff < 0.01f && t.Length() < 0.5f))
			{
				pEnt->SetPos(vTo);
				pEnt->SetAngles(m.vAng);
				bDone = !bLead;
			}
			else
			{
				pEnt->SetPos(v + d * fPart);
				pEnt->SetAngles(a + t * fPart);
				// (a loose thing the physics hold elsewhere: not for ever)
				bDone = CoopSeconds() - s_ents[m.n].fSentAt > 1.0f;
			}
		}
		if (bDone)
		{
			s_moves[k] = s_moves.back();
			s_moves.pop_back();
		}
		else
			k++;
	}
	// Coop_NW_PatchLift stops a lift at its stop. This is only the net under it: a lift that stands
	// and still has its speed loses it. Its place is left alone: e.vSent is still the stop it came
	// from until the host's next word, and it would drop whoever stands on it.
	for (size_t i = 0; i < s_ents.size() && s_bMatch; i++)
	{
		if (!s_ents[i].bLift)
			continue;
		IEntity *pEnt = WorldEntity(s_ents[i].id);
		if (!pEnt || !Placed(s_ents[i], pEnt) || !pEnt->GetPhysics() || pEnt->GetPhysics()->GetType() != PE_RIGID)
			continue;
		pe_status_dynamics sd;
		if (!pEnt->GetPhysics()->GetStatus(&sd) || !(Vec3(sd.v).Length() > 0.01f))
			continue;
		pe_action_set_velocity sv;
		sv.v = vectorf(0, 0, 0);
		pEnt->GetPhysics()->Action(&sv);
		static int s_nSaid = 0;
		if (s_nSaid++ < 20)
			CoopTrack("online: %s stands on the host's PC and still moved here (%.1f m/s): stopped", pEnt->GetName(), Vec3(sd.v).Length());
	}
	// Loose things that were pushed on this PC only go back to where they are for the host.
	int nAll = (int)s_ents.size();
	float fNow = CoopSeconds();
	std::vector<IEntity *> seqEnts;
	SequenceEntities(seqEnts);
	for (int c = 0; c < nAll / 120 + 1 && nAll && s_bMatch; c++)
	{
		if (s_nNext >= nAll)
			s_nNext = 0;
		int i = s_nNext++;
		SWorldEnt &e = s_ents[i];
		LookUp(e);
		IEntity *pEnt = WorldEntity(e.id);
		if (!pEnt || !Placed(e, pEnt) || !pEnt->GetPhysics() || pEnt->GetPhysics()->GetType() != PE_RIGID)
		{
			e.fSentAt = fNow;       // (a lift under way: 3 s from here on, not from its last stop)
			continue;
		}
		if ((pEnt->GetPos() - e.vSent).Length() < 0.5f || InSequence(pEnt, seqEnts))
			e.fSentAt = fNow;
		else if (fNow - e.fSentAt > 3.0f)
			SetMove(i, e.vSent, e.aSent);
	}
}

//////////////////////////////////////////////////////////////////////
// Cutscenes and other sequences.
//////////////////////////////////////////////////////////////////////
static void SendSeq(int nTo, int nWhat, const char *szName, float fTime, bool bEarly)
{
	CStream stm;
	stm.Write((unsigned char)eWSeq);
	stm.Write((unsigned char)nWhat);
	stm.Write(szName);
	stm.Write(fTime);
	stm.Write(bEarly);
	CoopNetSend(nTo, eNetWorld, stm);
}

static int FindSeq(const char *szName)
{
	for (size_t i = 0; i < s_seqs.size(); i++)
		if (stricmp(s_seqs[i].szName.c_str(), szName) == 0)
			return (int)i;
	return -1;
}

static bool SeqEarly(IMovieSystem *pMovie, const SWorldSeq &s)
{
	IAnimSequence *pSeq = pMovie->FindSequence(s.szName.c_str());
	return pSeq && s.fTime < pSeq->GetTimeRange().end - 0.5f;
}


//////////////////////////////////////////////////////////////////////
// Everybody leaves a cutscene together. A joined PC that plays it more slowly (it loads,
// its window stutters) reports where it is four times a second; the host holds its own
// cutscene 0.35 s before the end until every PC is there, so the level script that the
// end triggers (the next level, a checkpoint) never runs while somebody still watches.
// A PC that does not answer is waited for 5 s, one that reports and lags 12 s.
//////////////////////////////////////////////////////////////////////
struct SCutRep { bool bIn; float fTime; float fWhen; };
static SCutRep s_cutRep[COOP_MAX_PLAYERS];
static bool  s_bCutHold = false, s_bCutGaveUp = false;
static float s_fCutHoldFrom = 0, s_fCutHoldStale = 0;
static int   s_nCutHolds = 0, s_nCutGaveUp = 0;

static void CutReport(int nFrom, CStream &stm)
{
	unsigned char bIn = 0;
	float fTime = 0;
	if (nFrom < 1 || nFrom >= COOP_MAX_PLAYERS || !stm.Read(bIn) || !stm.Read(fTime))
		return;
	s_cutRep[nFrom].bIn = bIn != 0;
	s_cutRep[nFrom].fTime = fTime;
	s_cutRep[nFrom].fWhen = CoopSeconds();
}

int CoopNetCutHolds() { return s_nCutHolds; }
int CoopNetCutGaveUp() { return s_nCutGaveUp; }

float CoopNetCutLeft()
{
	IMovieSystem *pMovie = CoopNetGame()->GetSystem()->GetIMovieSystem();
	ISequenceIt *pIt = pMovie ? pMovie->GetSequences() : 0;
	float fLeft = -1;
	for (IAnimSequence *p = pIt ? pIt->first() : 0; p; p = pIt->next())
		if ((p->GetFlags() & IAnimSequence::CUT_SCENE) && pMovie->IsPlaying(p))
		{
			float f = p->GetTimeRange().end - pMovie->GetPlayingTime(p);
			if (fLeft < 0 || f < fLeft)
				fLeft = f;
		}
	if (pIt)
		pIt->Release();
	return fLeft;
}

// The movie system stands still while the end waits: whatever ends the wait lets it go on
// (the last joined PC is gone, another level or a load, no online game any more).
static void CutRelease(const char *szWhy)
{
	s_bCutGaveUp = false;
	if (!s_bCutHold)
		return;
	s_bCutHold = false;
	IMovieSystem *pMovie = CoopNetGame() ? CoopNetGame()->GetSystem()->GetIMovieSystem() : 0;
	if (pMovie && !CoopNetWaiting())        // (the waiting screen starts it again itself)
		pMovie->Resume();
	CoopTrack("online: the cutscene's end waits no longer: %s", szWhy);
}

static void CutBarrier(IMovieSystem *pMovie, bool bAtEnd, float fEnd)
{
	float fNow = CoopSeconds();
	if (CoopNetWaiting())
	{
		// (the whole game waits, the scenes too: that time does not count)
		s_fCutHoldFrom = fNow;
		return;
	}
	bool bHold = false, bStale = false;
	int nWho = 0;
	if (bAtEnd && !s_bCutGaveUp && CoopNetRemoteCount() > 0)
	{
		for (int k = 1; k < COOP_MAX_PLAYERS; k++)
		{
			if (CoopNetCouchMain(k) > 0 || !CoopNetSlot(k))
				continue;
			const SCutRep &r = s_cutRep[k];
			bool bFresh = r.fWhen > 0 && fNow >= r.fWhen && fNow - r.fWhen < 1.5f;
			if (!bFresh)
			{
				bHold = bStale = true;
				nWho = k;
			}
			else if (r.bIn && r.fTime < fEnd - 0.6f)
			{
				bHold = true;
				nWho = k;
			}
		}
	}
	if (bHold)
	{
		if (!s_bCutHold)
		{
			s_bCutHold = true;
			s_fCutHoldFrom = fNow;
			s_fCutHoldStale = -100.0f;
			s_nCutHolds++;
			CoopTrack("online: the cutscene waits at its end for the PC of P%d (%s)", nWho + 1, bStale ? "no word from it" : "still in it");
		}
		if (bStale)
			s_fCutHoldStale = fNow;
		float fMax = fNow - s_fCutHoldStale < 0.2f ? 5.0f : 12.0f;
		if (fNow - s_fCutHoldFrom > fMax || fNow < s_fCutHoldFrom)
		{
			s_bCutGaveUp = true;
			s_nCutGaveUp++;
			bHold = false;
			CoopTrack("online: waited %.0f s for the PC of P%d at the end of the cutscene, it goes on", fNow - s_fCutHoldFrom, nWho + 1);
		}
	}
	if (bHold)
	{
		pMovie->Pause();
		return;
	}
	if (s_bCutHold)
	{
		s_bCutHold = false;
		pMovie->Resume();
		if (!s_bCutGaveUp)
			CoopTrack("online: every PC is at the end of the cutscene, it goes on after %.1f s", fNow - s_fCutHoldFrom);
	}
	if (!bAtEnd)
		s_bCutGaveUp = false;
}

static void HostSequences()
{
	IMovieSystem *pMovie = CoopNetGame()->GetSystem()->GetIMovieSystem();
	ISequenceIt *pIt = pMovie ? pMovie->GetSequences() : 0;
	if (!pIt)
		return;
	for (size_t i = 0; i < s_seqs.size(); i++)
		s_seqs[i].bSeen = false;
	// How far a cutscene is, once a second: each PC plays it by its own frames, and one that
	// stutters (loads, a slow window) fell behind for the rest of it.
	static float s_fNextTell = 0;
	float fNow = CoopSeconds();
	bool bTell = fNow >= s_fNextTell || s_fNextTell - fNow > 5.0f;
	if (bTell)
		s_fNextTell = fNow + 1.0f;
	bool bAtEnd = false;
	float fEndOf = 0;
	for (IAnimSequence *pSeq = pIt->first(); pSeq; pSeq = pIt->next())
	{
		if (!pMovie->IsPlaying(pSeq) || !pSeq->GetName())
			continue;
		float fTime = pMovie->GetPlayingTime(pSeq);
		bool bCut = (pSeq->GetFlags() & IAnimSequence::CUT_SCENE) != 0;
		if (bCut && pSeq->GetTimeRange().end > 1.0f && fTime >= pSeq->GetTimeRange().end - 0.35f)
		{
			bAtEnd = true;
			fEndOf = pSeq->GetTimeRange().end;
		}
		int n = FindSeq(pSeq->GetName());
		if (n < 0)
		{
			SWorldSeq s;
			s.szName = pSeq->GetName();
			s.fStopAt = 0;
			s.bAsked = false;
			s_seqs.push_back(s);
			n = (int)s_seqs.size() - 1;
			SendSeq(-1, eSeqPlay, s.szName.c_str(), fTime, false);
			if (bCut)
				CoopTrack("online: cutscene %s goes to the others", s.szName.c_str());
		}
		else if (fTime < s_seqs[n].fTime - 0.5f && !(pSeq->GetFlags() & IAnimSequence::ORT_LOOP))
			SendSeq(-1, eSeqPlay, pSeq->GetName(), fTime, false);     // from the start again
		else if (bCut && bTell)
			SendSeq(-1, eSeqTime, pSeq->GetName(), fTime, false);
		s_seqs[n].bSeen = true;
		s_seqs[n].fTime = fTime;
		s_seqs[n].bCut = bCut;
	}
	pIt->Release();
	CutBarrier(pMovie, bAtEnd, fEndOf);
	for (size_t i = 0; i < s_seqs.size(); )
	{
		if (s_seqs[i].bSeen)
		{
			i++;
			continue;
		}
		SendSeq(-1, eSeqStop, s_seqs[i].szName.c_str(), s_seqs[i].fTime, SeqEarly(pMovie, s_seqs[i]));
		s_seqs.erase(s_seqs.begin() + i);
	}
}

// The wait ends: everybody's scenes stand where the host's do, so that all see them from
// the same moment on.
void CoopNetSeqAgain()
{
	if (!CoopNetHosting() || CoopNetRemoteCount() == 0)
		return;
	HostSequences();
	for (size_t i = 0; i < s_seqs.size(); i++)
		SendSeq(-1, eSeqPlay, s_seqs[i].szName.c_str(), s_seqs[i].fTime, false);
}

static void ClientSeq(int nWhat, const char *szName, float fTime, bool bEarly)
{
	IMovieSystem *pMovie = CoopNetGame()->GetSystem()->GetIMovieSystem();
	if (!pMovie)
		return;
	if (nWhat == eSeqSynced)
	{
		// (what the level starts by itself, but is over for the host)
		std::vector<IAnimSequence *> stop;
		ISequenceIt *pIt = pMovie->GetSequences();
		for (IAnimSequence *p = pIt ? pIt->first() : 0; p; p = pIt->next())
		{
			if (!pMovie->IsPlaying(p) || !p->GetName())
				continue;
			bool bThere = false;
			for (size_t i = 0; i < s_synced.size(); i++)
				bThere = bThere || stricmp(s_synced[i].c_str(), p->GetName()) == 0;
			if (!bThere)
				stop.push_back(p);
		}
		if (pIt)
			pIt->Release();
		for (size_t i = 0; i < stop.size(); i++)
			pMovie->StopSequence(stop[i]);
		s_synced.clear();
		return;
	}
	IAnimSequence *pSeq = pMovie->FindSequence(szName);
	if (!pSeq)
	{
		CoopTrack("error: online: no sequence %s here", szName);
		return;
	}
	if (nWhat == eSeqTime)
	{
		// (over or skipped here: nothing to put right)
		float fOff = pMovie->IsPlaying(pSeq) ? fTime - pMovie->GetPlayingTime(pSeq) : 0;
		if (fabsf(fOff) > 0.3f && !CoopNetWaiting())
		{
			pMovie->SetPlayingTime(pSeq, fTime);
			CoopTrack("online: cutscene %s was %.1f s %s the host's, put right at %.1f s", szName, fabsf(fOff), fOff > 0 ? "behind" : "ahead of", fTime);
		}
		return;
	}
	bool bCut = (pSeq->GetFlags() & IAnimSequence::CUT_SCENE) != 0;
	int n = FindSeq(szName);
	if (nWhat == eSeqStop)
	{
		if (n >= 0 && bEarly)
			s_seqs.erase(s_seqs.begin() + n);
		else if (n >= 0)
			s_seqs[n].fStopAt = CoopSeconds() + 1.5f;
		if (bEarly && pMovie->IsPlaying(pSeq))
			pMovie->StopSequence(pSeq);
		return;
	}
	if (nWhat == eSeqSync)
		s_synced.push_back(szName);
	bool bWas = pMovie->IsPlaying(pSeq);
	if (!bWas)
		pMovie->PlaySequence(pSeq, bCut);
	if (fabsf(pMovie->GetPlayingTime(pSeq) - fTime) > 0.2f)
		pMovie->SetPlayingTime(pSeq, fTime);
	if (n < 0)
	{
		SWorldSeq s;
		s.szName = szName;
		s_seqs.push_back(s);
		n = (int)s_seqs.size() - 1;
	}
	s_seqs[n].bCut = bCut;
	s_seqs[n].bSeen = true;
	s_seqs[n].bAsked = false;
	s_seqs[n].fStopAt = 0;
	s_seqs[n].fTime = fTime;
	if (bCut)
		CoopTrack("online: cutscene %s from %.1f s", szName, fTime);
}

static void ClientSequences()
{
	IMovieSystem *pMovie = CoopNetGame()->GetSystem()->GetIMovieSystem();
	{
		// Where this PC is in the host's cutscene, four times a second (the host waits at its end).
		static float s_fRepAt = 0;
		static bool s_bRepCut = false;
		bool bAny = false, bIn = false;
		float fT = 0;
		for (size_t i = 0; pMovie && i < s_seqs.size(); i++)
			if (s_seqs[i].bCut)
			{
				bAny = true;
				IAnimSequence *pSeq = pMovie->FindSequence(s_seqs[i].szName.c_str());
				if (pSeq && pMovie->IsPlaying(pSeq))
				{
					bIn = true;
					fT = pMovie->GetPlayingTime(pSeq);
				}
			}
		float fNow = CoopSeconds();
		if ((bAny || s_bRepCut) && (fNow - s_fRepAt > 0.25f || fNow < s_fRepAt))
		{
			s_fRepAt = fNow;
			CStream stm;
			stm.Write((unsigned char)eWCutAt);
			stm.Write((unsigned char)(bIn ? 1 : 0));
			stm.Write(fT);
			CoopNetSend(0, eNetWorld, stm);
		}
		s_bRepCut = bAny;
	}
	for (size_t i = 0; pMovie && i < s_seqs.size(); )
	{
		SWorldSeq &s = s_seqs[i];
		IAnimSequence *pSeq = pMovie->FindSequence(s.szName.c_str());
		bool bPlays = pSeq && pMovie->IsPlaying(pSeq);
		if (bPlays)
			s.fTime = pMovie->GetPlayingTime(pSeq);
		else if (s.bCut && !s.bAsked && s.fStopAt == 0 && SeqEarly(pMovie, s))
		{
			// Skipped here: it ends for everybody, as in the splitscreen game.
			s.bAsked = true;
			CStream stm;
			stm.Write((unsigned char)eWSkip);
			CoopNetSend(0, eNetWorld, stm);
			CoopTrack("online: skipping the cutscene %s", s.szName.c_str());
		}
		if (s.fStopAt > 0 && (!bPlays || CoopSeconds() > s.fStopAt))
		{
			if (bPlays)
				pMovie->StopSequence(pSeq);
			s_seqs.erase(s_seqs.begin() + i);
		}
		else
			i++;
	}
}

//////////////////////////////////////////////////////////////////////
// Riders (CoopRide.cpp) and use texts.
//////////////////////////////////////////////////////////////////////
static void Axes(IEntity *pVehicle, Vec3 &ax, Vec3 &ay, Vec3 &az)
{
	Matrix44 mat = Matrix44::CreateRotationZYX(-pVehicle->GetAngles() * gf_DEGTORAD);
	ax = mat.TransformPointOLD(Vec3(1, 0, 0));
	ay = mat.TransformPointOLD(Vec3(0, 1, 0));
	az = mat.TransformPointOLD(Vec3(0, 0, 1));
}

static void SendRide(int nTo, int nSlot)
{
	SWorldRide &r = s_rides[nSlot];
	CStream stm;
	stm.Write((unsigned char)eWRide);
	stm.Write((unsigned char)nSlot);
	stm.Write((unsigned int)r.idBody);
	stm.Write((unsigned int)r.idVehicle);
	stm.Write(r.vLocal);
	stm.Write(r.szAnim.c_str());
	CoopNetSend(nTo, eNetWorld, stm);
}

//////////////////////////////////////////////////////////////////////
// People whose walking physics is off on the host (too far from everybody, asleep). The game
// sends nothing about their place then, and a joined PC lets them walk on at the speed it
// heard last.
//////////////////////////////////////////////////////////////////////
struct SWorldRest { Vec3 v; float fAt; };
static std::map<EntityId, SWorldRest> s_rest;

static void HostRest()
{
	float fNow = CoopSeconds();
	Vec3 vAt[COOP_MAX_PLAYERS];
	int nAt = 0;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		IEntity *pBody = g_pCoop->GetSlot(i).bActive && g_pCoop->GetSlot(i).bRemote ? WorldEntity(g_pCoop->GetSlot(i).id) : 0;
		if (pBody)
			vAt[nAt++] = pBody->GetPos();
	}
	CStream stm;
	stm.Write((unsigned char)eWRest);
	int n = 0;
	IEntityItPtr pIt = CoopNetGame()->GetSystem()->GetIEntitySystem()->GetEntityIterator();
	IEntity *pE;
	while (nAt && n < 50 && (pE = pIt->Next()) != 0)
	{
		CPlayer *pPlayer = pE->IsGarbage() ? 0 : WorldPlayer(pE);
		if (!pPlayer || !pPlayer->IsAI())
			continue;
		IPhysicalEntity *pPhys = pE->GetPhysics();
		pe_player_dynamics pd;
		pd.bActive = 1;
		bool bRest = pPlayer->IsAlive() && !pE->IsHidden() && !pE->IsBound() && !pPlayer->GetVehicle() && pPhys && pPhys->GetType() == PE_LIVING &&
			pPhys->GetParams(&pd) && !pd.bActive;
		std::map<EntityId, SWorldRest>::iterator it = s_rest.find(pE->GetId());
		if (!bRest)
		{
			if (it != s_rest.end())
				s_rest.erase(it);
			continue;
		}
		Vec3 v = pE->GetPos();
		bool bNear = false;
		for (int k = 0; k < nAt; k++)
			bNear = bNear || (v - vAt[k]).Length() < 250.0f;
		if (!bNear || (it != s_rest.end() && (v - it->second.v).Length() < 0.3f && fNow - it->second.fAt < 4.0f))
			continue;
		SWorldRest &r = s_rest[pE->GetId()];
		r.v = v;
		r.fAt = fNow;
		stm.Write(true);
		stm.Write((unsigned int)pE->GetId());
		stm.Write(v);
		n++;
	}
	stm.Write(false);
	if (n)
		CoopNetSend(-1, eNetWorld, stm);
}

static void ClientRest(CStream &stm)
{
	bool bMore = false;
	while (stm.Read(bMore) && bMore)
	{
		unsigned int id = 0;
		Vec3 v;
		if (!stm.Read(id) || !stm.Read(v))
			return;
		IEntity *pE = WorldEntity(id);
		CPlayer *pPlayer = WorldPlayer(pE);
		IPhysicalEntity *pPhys = pE ? pE->GetPhysics() : 0;
		if (!pPlayer || !pPlayer->IsAI() || !pPlayer->IsAlive() || pPlayer->GetVehicle() || pE->IsBound() || !pPhys || pPhys->GetType() != PE_LIVING)
			continue;
		float fOff = (pE->GetPos() - v).Length();
		pe_status_dynamics sd;
		bool bMoves = pPhys->GetStatus(&sd) && !(sd.v.Length() < 0.1f);
		if (fOff < 0.5f && !bMoves)
			continue;
		pe_action_reset ar;             // (stands: speed and wanted speed 0)
		pPhys->Action(&ar);
		if (fOff < 0.5f)
			continue;
		pE->SetPos(v);
		static int s_nSaid = 0;
		if (fOff > 3.0f && s_nSaid++ < 40)
			CoopTrack("online: %s rests on the host's PC %.1f m from here, put there", pE->GetName(), fOff);
	}
}

//////////////////////////////////////////////////////////////////////
// Enemies in a seat. The engine tells a seat once, when it is taken or when the vehicle is
// first told to a PC. Somebody whose body was not there yet at that moment stood where the
// level starts them, for good, while the vehicle drove or flew on without them (run 360,
// Training: crowe2 of Gunship3 after a checkpoint load). The host says who sits where, all of
// it, to who joins, at every change and every few seconds.
//////////////////////////////////////////////////////////////////////
struct SWorldBind
{
	EntityId idIn, id;
	unsigned char n;
	bool bSeat;                             // the scripts have them in a seat
	Vec3 vLocal;                            // where on it (not compared: they climb in)
	bool operator==(const SWorldBind &o) const { return idIn == o.idIn && id == o.id && n == o.n && bSeat == o.bSeat; }
};
static const size_t kBinds = 52;           // (17 bytes each, a message takes 900)
static std::vector<SWorldBind> s_binds, s_bindMates;     // as told last
static float s_fBindsAt = 0;

static bool HasSeat(IEntity *pE)
{
	_SmartScriptObject o(CoopNetGame()->GetSystem()->GetIScriptSystem(), true);
	return pE->GetScriptObject() && pE->GetScriptObject()->GetValue("theVehicle", o);
}

struct SBindSink : public IEntitySystemSink
{
	std::vector<SWorldBind> all;
	std::vector<SWorldBind> mates;          // the players, only who has a seat
	void OnSpawnContainer(CEntityDesc &ed, IEntity *pEntity) {}
	void OnSpawn(IEntity *e, CEntityDesc &ed) {}
	void OnRemove(IEntity *e) {}
	void OnUnbind(EntityId id, EntityId child, unsigned char param) {}
	void OnBind(EntityId id, EntityId child, unsigned char param)
	{
		IEntity *pE = WorldEntity(child);
		CPlayer *pPlayer = pE && !pE->IsGarbage() ? WorldPlayer(pE) : 0;
		if (!pPlayer)
			return;
		bool bMate = g_pCoop->GetSlotOfEntity(child) >= 0;
		if (bMate ? !HasSeat(pE) || mates.size() >= COOP_MAX_PLAYERS : !pPlayer->IsAI() || all.size() >= kBinds)
			return;
		SWorldBind b;
		b.idIn = id;
		b.id = child;
		b.n = param;
		b.bSeat = HasSeat(pE);
		b.vLocal = pE->GetPos(false);
		(bMate ? mates : all).push_back(b);
	}
};

static void FindBinds(SBindSink &sink)
{
	IEntityItPtr pIt = CoopNetGame()->GetSystem()->GetIEntitySystem()->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
		if (!pE->IsGarbage())
			pE->SinkRebind(&sink);
}

static void HostBinds(int nTo)              // -1 = everybody, when there is something new or it is time
{
	SBindSink sink;
	FindBinds(sink);
	float fNow = CoopSeconds();
	if (nTo < 0)
	{
		if (sink.all == s_binds && sink.mates == s_bindMates && fNow - s_fBindsAt < 4.0f && fNow >= s_fBindsAt)
			return;
		s_binds = sink.all;
		s_bindMates = sink.mates;
		s_fBindsAt = fNow;
	}
	CStream stm;
	stm.Write((unsigned char)eWBinds);
	stm.Write((unsigned char)sink.all.size());
	for (size_t i = 0; i < sink.all.size(); i++)
	{
		stm.Write((unsigned short)sink.all[i].idIn);
		stm.Write((unsigned short)sink.all[i].id);
		stm.Write(sink.all[i].n);
		stm.Write(sink.all[i].bSeat);
		stm.Write(sink.all[i].vLocal);
	}
	stm.Write((unsigned char)sink.mates.size());
	for (size_t i = 0; i < sink.mates.size(); i++)
	{
		stm.Write((unsigned short)sink.mates[i].idIn);
		stm.Write((unsigned short)sink.mates[i].id);
		stm.Write(sink.mates[i].n);
	}
	CoopNetSend(nTo, eNetWorld, stm);
}

// Their place on the vehicle and the pose of the seat. The game's script gives both only on
// the host when somebody climbed in, and a helicopter has no seats at all on a joined PC (its
// tables are made in InitServer): crowe2 was 1600 m off (run 374).
static void SitRight(const SWorldBind &w, IEntity *pIn, IEntity *pE)
{
	if (!pE->IsBound() || !(w.vLocal.Length() < 60.0f))      // (not a number: no)
		return;
	float fOff = (pE->GetPos(false) - w.vLocal).Length();
	bool bOff = !(fOff < 0.5f), bNoSeat = w.bSeat && !HasSeat(pE);
	if (!bOff && !bNoSeat)
		return;
	if (bOff)
		pE->SetPos(w.vLocal, false);
	char sz[96];
	_snprintf(sz, sizeof(sz), "if (Coop_NW_Sit) then Coop_NW_Sit(%d, %d, %d); end", (int)w.idIn, (int)w.id, (int)w.n);
	sz[sizeof(sz) - 1] = 0;
	WorldScript(sz);
	static int s_nSaid = 0;
	if (s_nSaid++ < 40)
		CoopTrack("online: %s in %s (%d): %.1f m off their seat here, put right%s", pE->GetName(), pIn->GetName(), (int)w.n, bOff ? fOff : 0.0f,
			!bNoSeat ? "" : HasSeat(pE) ? ", sits now" : ", still without a seat");
}

// Who sits somewhere moves with it, wherever that is. The engine leaves somebody asleep, whom
// this PC has never drawn, where they climbed in, and never draws them because they are not
// in the picture there. Only a net: found by reading, no log has shown it yet (Fort's crews,
// 381, stood in helicopters that were left behind themselves, see NodeMoves).
struct SSeated { SWorldBind b; int nBad; };
static std::vector<SSeated> s_seated;

static void ClientSeated()
{
	for (size_t i = 0; i < s_seated.size(); i++)
	{
		SSeated &s = s_seated[i];
		IEntity *pIn = WorldEntity(s.b.idIn), *pE = WorldEntity(s.b.id);
		if (!pIn || !pE || !pE->IsBound() || !WorldPlayer(pE))
			continue;
		pE->SetSleep(false);
		Vec3 ax, ay, az, l = pE->GetPos(false);
		Axes(pIn, ax, ay, az);
		Vec3 v = pIn->GetPos() + ax * l.x + ay * l.y + az * l.z;
		float fOff = (pE->GetPos() - v).Length();
		if (fOff < 3.0f || !(l.Length() < 60.0f))
		{
			s.nBad = 0;
			continue;
		}
		if (++s.nBad < 4)               // (the engine moves them after their vehicle)
			continue;
		pE->SetPos(v);
		static int s_nSaid = 0;
		if (s.nBad == 4 && s_nSaid++ < 20)
			CoopTrack("online: %s did not move along with %s, %.1f m off: put there", pE->GetName(), pIn->GetName(), fOff);
	}
}

// The players' seats. The engine tells every PC when somebody takes one, but a body that is
// seated in the moment it is made (who comes back while the team sits in a car) is not there
// yet on the other PC: that PC had them on foot inside the car (run 399). Only who has been
// without the seat for a while is put in, the engine's own message comes first. Run 405: the
// body is tied to the car there, but without a seat (the car's script had no state yet when it
// was tied, and a second Bind of the same body does nothing): it is untied first.
struct SMateSeat { SWorldBind b; float fSince; int nTries; };
static std::vector<SMateSeat> s_mates;

struct SParentSink : public IEntitySystemSink
{
	EntityId idChild;
	std::vector<std::pair<EntityId, unsigned char> > in;
	void OnSpawnContainer(CEntityDesc &ed, IEntity *pEntity) {}
	void OnSpawn(IEntity *e, CEntityDesc &ed) {}
	void OnRemove(IEntity *e) {}
	void OnUnbind(EntityId id, EntityId child, unsigned char param) {}
	void OnBind(EntityId id, EntityId child, unsigned char param)
	{
		if (child == idChild)
			in.push_back(std::make_pair(id, param));
	}
};

// Free of whatever a body is tied to on this PC only.
void CoopNetUntie(IEntity *pEnt)
{
	SParentSink sink;
	sink.idChild = pEnt->GetId();
	IEntityItPtr pIt = CoopNetGame()->GetSystem()->GetIEntitySystem()->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
		if (!pE->IsGarbage())
			pE->SinkRebind(&sink);
	for (size_t i = 0; i < sink.in.size(); i++)
		if (IEntity *pIn = WorldEntity(sink.in[i].first))
			pIn->Unbind(sink.idChild, sink.in[i].second, true);
	pEnt->ForceBindCalculation(false);
}

static void ClientMates()
{
	float fNow = CoopSeconds();
	for (size_t i = 0; i < s_mates.size(); i++)
	{
		SMateSeat &s = s_mates[i];
		IEntity *pIn = WorldEntity(s.b.idIn), *pE = WorldEntity(s.b.id);
		CPlayer *pPlayer = pE && !pE->IsGarbage() ? WorldPlayer(pE) : 0;
		if (!pIn || pIn->IsGarbage() || !pPlayer || !pPlayer->IsAlive() || pPlayer->GetVehicle() || CoopNetWaiting())
		{
			s.fSince = 0;
			continue;
		}
		if (s.fSince <= 0 || s.fSince > fNow)
			s.fSince = fNow;
		if (fNow - s.fSince < 1.5f || s.nTries >= 3)
			continue;
		s.nTries++;
		s.fSince = 0;
		bool bTied = pE->IsBound();
		if (bTied)
			CoopNetUntie(pE);
		pIn->Bind(s.b.id, s.b.n, true, false);       // (runs the vehicle's own script for the seat)
		CoopTrack("online: %s sits in %s (%d) on the host's PC, %s here: put in%s", pE->GetName(), pIn->GetName(), (int)s.b.n, bTied ? "tied to it without a seat" : "on foot",
			pPlayer->GetVehicle() ? "" : ", but the seat was not taken");
	}
}

static void ClientBinds(CStream &stm)
{
	unsigned char n = 0;
	if (!stm.Read(n))
		return;
	std::vector<SWorldBind> want;
	for (int i = 0; i < n; i++)
	{
		unsigned short idIn = 0, id = 0;
		SWorldBind b;
		if (!stm.Read(idIn) || !stm.Read(id) || !stm.Read(b.n) || !stm.Read(b.bSeat) || !stm.Read(b.vLocal))
			return;
		b.idIn = idIn;
		b.id = id;
		want.push_back(b);
	}
	unsigned char nMates = 0;
	std::vector<SMateSeat> mates;
	if (stm.Read(nMates))
		for (int i = 0; i < nMates; i++)
		{
			unsigned short idIn = 0, id = 0;
			SMateSeat m;
			if (!stm.Read(idIn) || !stm.Read(id) || !stm.Read(m.b.n))
				break;
			m.b.idIn = idIn;
			m.b.id = id;
			m.b.bSeat = true;
			m.b.vLocal = Vec3(0, 0, 0);
			m.fSince = 0;
			m.nTries = 0;
			for (size_t k = 0; k < s_mates.size(); k++)
				if (s_mates[k].b == m.b)
					m = s_mates[k];
			mates.push_back(m);
		}
	s_mates = mates;
	s_seated.clear();
	for (size_t i = 0; i < want.size(); i++)
	{
		SSeated s;
		s.b = want[i];
		s.nBad = 0;
		s_seated.push_back(s);
	}
	SBindSink here;
	FindBinds(here);
	static int s_nSaid = 0;
	// out of what they are not in any more
	for (size_t i = 0; i < here.all.size(); i++)
	{
		const SWorldBind &h = here.all[i];
		bool bRight = want.size() >= kBinds;      // (more than were told: nothing is known of the rest)
		for (size_t k = 0; k < want.size(); k++)
			bRight = bRight || (want[k].id == h.id && want[k].idIn == h.idIn);
		IEntity *pIn = WorldEntity(h.idIn), *pE = WorldEntity(h.id);
		if (bRight || !pIn || !pE)
			continue;
		pIn->Unbind(h.id, h.n, true);
		CoopNetLeftSeat(h.idIn, h.id);
		if (s_nSaid++ < 40)
			CoopTrack("online: %s does not sit in %s on the host's PC: taken out", pE->GetName(), pIn->GetName());
	}
	// and into what they are in
	static std::map<EntityId, int> s_tries;
	static int s_nLevel = -1;
	if (s_nLevel != g_pCoop->GetLevelCounter())
	{
		s_nLevel = g_pCoop->GetLevelCounter();
		s_tries.clear();
	}
	for (size_t k = 0; k < want.size(); k++)
	{
		const SWorldBind &w = want[k];
		IEntity *pIn = WorldEntity(w.idIn), *pE = WorldEntity(w.id);
		if (!pIn || !pE || pIn->IsGarbage() || pE->IsGarbage() || !WorldPlayer(pE))
			continue;
		bool bIn = false;
		for (size_t i = 0; i < here.all.size(); i++)
			bIn = bIn || (here.all[i].id == w.id && here.all[i].idIn == w.idIn);
		if (bIn)
			SitRight(w, pIn, pE);
		if (bIn && (!w.bSeat || HasSeat(pE)))
		{
			s_tries.erase(w.id);
			continue;
		}
		if (++s_tries[w.id] > 5)
			continue;
		if (bIn)
			pIn->Unbind(w.id, w.n, true);
		pIn->Bind(w.id, w.n, true, false);       // (runs the vehicle's own script for the seat)
		SitRight(w, pIn, pE);
		if (s_nSaid++ < 40)
			CoopTrack("online: %s sits in %s (%d) on the host's PC, %s here: put in%s", pE->GetName(), pIn->GetName(), (int)w.n, bIn ? "tied to it without a seat" : "not",
				w.bSeat && !HasSeat(pE) ? ", but the seat was not taken" : "");
	}
}

//////////////////////////////////////////////////////////////////////
// People sleep in the engine till they are drawn for the first time (their body then walks on
// the spot, their scripts do not run). The host never draws what only a joined player sees:
// each joined PC says whom it draws.
//////////////////////////////////////////////////////////////////////
static void ClientSeen()
{
	static std::map<EntityId, float> s_said;
	float fNow = CoopSeconds();
	int nFrame = CoopNetGame()->GetSystem()->GetIRenderer()->GetFrameID();
	std::vector<EntityId> seen;
	IEntityItPtr pIt = CoopNetGame()->GetSystem()->GetIEntitySystem()->GetEntityIterator();
	IEntity *pE;
	while (seen.size() < 60 && (pE = pIt->Next()) != 0)
	{
		if (pE->IsGarbage() || pE->IsHidden() || !pE->GetDrawFrame(0) || abs(nFrame - pE->GetDrawFrame(0)) > 8)
			continue;
		CPlayer *pPlayer = WorldPlayer(pE);
		if (!pPlayer || !pPlayer->IsAI())
			continue;
		float &fAt = s_said[pE->GetId()];
		if (fAt > 0 && fNow >= fAt && fNow - fAt < 5.0f)
			continue;
		fAt = fNow;
		seen.push_back(pE->GetId());
	}
	if (seen.empty())
		return;
	CStream stm;
	stm.Write((unsigned char)eWSeen);
	stm.Write((unsigned char)seen.size());
	for (size_t i = 0; i < seen.size(); i++)
		stm.Write((unsigned short)seen[i]);
	CoopNetSend(0, eNetWorld, stm);
}

static void HostSeen(int nFrom, CStream &stm)
{
	unsigned char n = 0;
	if (!stm.Read(n))
		return;
	for (int i = 0; i < n; i++)
	{
		unsigned short id = 0;
		if (!stm.Read(id))
			return;
		IEntity *pE = WorldEntity(id);
		CPlayer *pPlayer = pE && !pE->IsGarbage() ? WorldPlayer(pE) : 0;
		if (!pPlayer || !pPlayer->IsAI())
			continue;
		static int s_nSaid = 0;
		static std::map<EntityId, int> s_level;
		if (!pE->GetDrawFrame(0) && s_level[id] != g_pCoop->GetLevelCounter() + 1)
		{
			s_level[id] = g_pCoop->GetLevelCounter() + 1;
			if (s_nSaid++ < 40)
				CoopTrack("online: %s was first seen by P%d: awake", pE->GetName(), nFrom + 1);
		}
		pE->SetSleep(false);
	}
}

static void HostRides()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &p = g_pCoop->GetSlot(i);
		SWorldRide &r = s_rides[i];
		IEntity *pBody = p.bActive ? WorldEntity(p.id) : 0;
		IEntity *pVeh = pBody && p.idRide ? WorldEntity(p.idRide) : 0;
		if (!pVeh)
		{
			if (r.idVehicle)
			{
				r.idVehicle = 0;
				SendRide(-1, i);
			}
			continue;
		}
		Vec3 ax, ay, az;
		Axes(pVeh, ax, ay, az);
		Vec3 d = pBody->GetPos() - pVeh->GetPos();
		Vec3 vLocal(d.Dot(ax), d.Dot(ay), d.Dot(az));
		if (r.idVehicle == p.idRide && r.idBody == p.id && r.szAnim == p.szRideAnim && (r.vLocal - vLocal).Length() < 0.05f)
			continue;
		r.idBody = p.id;
		r.idVehicle = p.idRide;
		r.vLocal = vLocal;
		r.szAnim = p.szRideAnim;
		SendRide(-1, i);
	}
}

static void EndSeat(SWorldRide &r)
{
	if (!r.bOn)
		return;
	r.bOn = r.bAnim = false;
	IEntity *pEnt = WorldEntity(r.idBody);
	CPlayer *pPlayer = WorldPlayer(pEnt);
	if (!pPlayer)
		return;
	CoopRideLock(pEnt, false);
	pPlayer->m_AnimationSystemEnabled = 1;
	if (pPlayer->GetVehicle())
		return;                              // (the word of their real seat was faster: it has their pose and place)
	pEnt->ActivatePhysics(true);
	pEnt->ResetAnimations(0);
	pPlayer->CoopForceStand();
	if (CoopNetGame()->m_pClient && CoopNetGame()->m_pClient->GetPlayerId() == r.idBody)
		CoopNetGame()->SetViewMode(false);
}

// Client: the host puts me on my feet somewhere. That word can come before the one
// that the ride is over: the seat must not take the body back, or it is left in the
// boat, and the host's copy is pulled there.
void CoopNetEndMyRide(EntityId idBody)
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (s_rides[i].idVehicle && s_rides[i].idBody == idBody)
		{
			EndSeat(s_rides[i]);
			s_rides[i].idVehicle = 0;
			CoopTrack("online: out of the vehicle, the host puts me beside it");
		}
}

void CoopNetLeftSeat(EntityId idVehicle, EntityId idBody)
{
	IEntity *pEnt = WorldEntity(idBody), *pVeh = WorldEntity(idVehicle);
	CPlayer *pPlayer = WorldPlayer(pEnt);
	if (pPlayer && pVeh && pPlayer->IsAI() && !pEnt->IsBound())
	{
		char szOut[80];                      // (out of a helicopter's seat, see SitRight)
		_snprintf(szOut, sizeof(szOut), "if (Coop_NW_HeliOut) then Coop_NW_HeliOut(%d); end", (int)idBody);
		szOut[sizeof(szOut) - 1] = 0;
		WorldScript(szOut);
	}
	if (!pPlayer || !pVeh || !pPlayer->GetVehicle() || pPlayer->GetVehicle()->GetEntity() != pVeh)
		return;                              // (the game did it)
	char sz[96];
	_snprintf(sz, sizeof(sz), "if (Coop_NW_LeftOut) then Coop_NW_LeftOut(%d, %d); end", (int)idVehicle, (int)idBody);
	sz[sizeof(sz) - 1] = 0;
	WorldScript(sz);
	bool bByScript = !pPlayer->GetVehicle();
	if (!bByScript)
	{
		pPlayer->LeaveVehicle();
		pEnt->ActivatePhysics(true);
		pPlayer->m_AnimationSystemEnabled = 1;
		pEnt->ResetAnimations(0);
		if (pEnt->GetScriptObject())
			pEnt->GetScriptObject()->SetToNull("theVehicle");
	}
	CoopTrack("online: %s is out of %s, as on the host's PC%s", pEnt->GetName(), pVeh->GetName(), bByScript ? "" : " (by force)");
}

// Nobody stays in a wreck, whatever way they came or stayed there: the game puts everybody
// out in the moment of the blast, once. Looked at on every PC, all seats.
static void LeaveWrecks(float fNow)
{
	static float s_fIn[COOP_MAX_PLAYERS] = { 0 };
	for (int i = 0; i < COOP_MAX_PLAYERS && g_pCoop; i++)
	{
		EntityId id = i == 0 ? CoopNetGame()->m_pClient->GetPlayerId() : g_pCoop->GetSlot(i).id;
		IEntity *pEnt = WorldEntity(id);
		CPlayer *pPlayer = WorldPlayer(pEnt);
		IEntity *pVeh = pPlayer && pPlayer->GetVehicle() ? pPlayer->GetVehicle()->GetEntity() : 0;
		int nWreck = 0;
		if (!pVeh || !pVeh->GetScriptObject() || !pVeh->GetScriptObject()->GetValue("bExploded", nWreck) || !nWreck)
		{
			s_fIn[i] = 0;
			continue;
		}
		if (s_fIn[i] <= 0 || fNow < s_fIn[i])
			s_fIn[i] = max(fNow, 0.001f);
		if (fNow - s_fIn[i] < 1.0f)
			continue;
		s_fIn[i] = 0;
		CoopTrack("online: P%d still sits in the wreck of %s: put out", g_pCoop->NumOf(i), pVeh->GetName());
		if (CoopNetHosting())
		{
			char sz[80];
			_snprintf(sz, sizeof(sz), "if (Coop_LeaveVehicle) then Coop_LeaveVehicle(%d); end", (int)id);
			sz[sizeof(sz) - 1] = 0;
			WorldScript(sz);
		}
		else if (pEnt->IsBound())
			pVeh->Unbind(id, 0, true);
		CoopNetLeftSeat(pVeh->GetId(), id);  // (nothing left to do if that was enough)
	}
}

IEntity *CoopNetRideOf(EntityId idBody)
{
	if (CoopNetHosting() && g_pCoop && g_pCoop->GetSlot(0).idRide && g_pCoop->GetSlot(0).id == idBody)
		return WorldEntity(g_pCoop->GetSlot(0).idRide);
	if (!CoopNetClient() || !idBody)
		return 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (s_rides[i].bOn && s_rides[i].idVehicle && s_rides[i].idBody == idBody)
			return WorldEntity(s_rides[i].idVehicle);
	return 0;
}

// Client, riding along: the camera at the sitting body's eyes, or (F1) around
// the vehicle, turned by the player's own look. The game's camera would stand
// at a standing player's eyes. Runs after the game set this frame's camera.
void CoopNetRideEye(CPlayer *pPlayer, IEntity *pVeh, const Vec3 &vLook, Vec3 &vEye)
{
	IEntity *pEnt = pPlayer->GetEntity();
	ISystem *pSystem = CoopNetGame()->GetSystem();
	if (pPlayer->m_bFirstPerson)
	{
		Vec3 vHead;
		vEye = pEnt->GetPos() + Vec3(0, 0, 0.9f);
		if (pPlayer->CoopGetHeadPos(vHead) && fabsf(vHead.z - vEye.z) < 0.6f && (vHead - vEye).Length() < 1.2f)
			vEye = vHead - Vec3(0, 0, 0.15f);
	}
	else
	{
		CVehicle *pV = 0;
		float fRange = 7.0f;
		if (pVeh->GetContainer() && pVeh->GetContainer()->QueryContainerInterface(CIT_IVEHICLE, (void **)&pV) && pV
			&& (pV->GetType() == VHT_BOAT || pV->GetType() == VHT_PARAGLIDER))
			fRange = max(4.0f, min(20.0f, pV->CoopCameraDist()));
		Vec3 vFrom = pVeh->GetPos() + Vec3(0, 0, 1.7f);
		Vec3 vBack = ConvertToRadAngles(vLook) * -fRange;
		IPhysicalWorld *pW = pSystem->GetIPhysicalWorld();
		ray_hit hit;
		float fPart = 1.0f;
		if (pW && pW->RayWorldIntersection(vectorf(vFrom), vectorf(vBack), ent_terrain | ent_static, rwi_stop_at_pierceable, &hit, 1, pVeh->GetPhysics()))
			fPart = max(0.15f, hit.dist / fRange - 0.05f);
		vEye = vFrom + vBack * fPart;
		I3DEngine *p3D = pSystem->GetI3DEngine();
		float fWater = p3D ? p3D->GetWaterLevel(&vEye) : -1e6f;
		if (fWater > -1e5f && pVeh->GetPos().z > fWater - 1.0f && vEye.z < fWater + 0.4f)
			vEye.z = fWater + 0.4f;
	}
}

static void RideCamera(CXClient *pClient, CPlayer *pPlayer, IEntity *pVeh)
{
	IEntity *pEnt = pPlayer->GetEntity();
	IEntityCamera *pEntCam = pEnt->GetCamera();
	ISystem *pSystem = CoopNetGame()->GetSystem();
	IMovieSystem *pMovie = pSystem->GetIMovieSystem();
	if (!pEntCam || !pPlayer->IsAlive() || (pClient->m_CameraParams && pClient->m_CameraParams->nCameraId)
		|| (pMovie && pMovie->GetCameraParams().cameraNode))
		return;
	Vec3 vLook = pClient->m_PlayerProcessingCmd.GetDeltaAngles();
	vLook.x = max(-80.0f, min(80.0f, CoopAngle180(vLook.x)));
	vLook.y = 0;
	Vec3 vEye;
	CoopNetRideEye(pPlayer, pVeh, vLook, vEye);
	pEntCam->SetPos(vEye);
	pEntCam->SetAngles(vLook);
	CCamera cam = pEntCam->GetCamera();
	cam.SetPos(vEye);
	cam.SetAngle(vLook + pPlayer->m_vShake);
	cam.Update();
	pSystem->SetViewCamera(cam);
}

void CoopNetP1Camera()
{
	CXClient *pClient = CoopNetGame() ? CoopNetGame()->m_pClient : 0;
	if (!pClient || !CoopNetP1Rides())
		return;
	CPlayer *pPlayer = WorldPlayer(WorldEntity(pClient->GetPlayerId()));
	IEntity *pVeh = WorldEntity(g_pCoop->GetSlot(0).idRide);
	if (pPlayer && pVeh)
		RideCamera(pClient, pPlayer, pVeh);
}

// Tester (coop_event=view): what F1 does on this PC, then where everybody sits.
static float s_fViewSaid = 0;

void CoopNetTestView()
{
	CXClient *pClient = CoopNetGame() ? CoopNetGame()->m_pClient : 0;
	if (!pClient)
		return;
	pClient->m_PlayerProcessingCmd.AddAction(ACTION_CHANGE_VIEW);
	s_fViewSaid = CoopSeconds() + 1.0f;
}

static void ViewReport()
{
	if (!s_fViewSaid || CoopSeconds() < s_fViewSaid || !CoopNetGame() || !CoopNetGame()->m_pClient || !g_pCoop)
		return;
	s_fViewSaid = 0;
	EntityId idMe = CoopNetGame()->m_pClient->GetPlayerId();
	CPlayer *pMe = WorldPlayer(WorldEntity(idMe));
	Vec3 vCam = CoopNetGame()->GetSystem()->GetViewCamera().GetPos();
	CoopTrack("view: %s person, camera at %.1f %.1f %.1f", !pMe ? "no player," : pMe->m_bFirstPerson ? "first" : "third", vCam.x, vCam.y, vCam.z);
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &p = g_pCoop->GetSlot(i);
		IEntity *pEnt = p.bActive ? WorldEntity(p.id) : 0;
		CPlayer *pPlayer = WorldPlayer(pEnt);
		if (!pPlayer)
			continue;
		IEntity *pVeh = pPlayer->GetVehicle() ? pPlayer->GetVehicle()->GetEntity() : CoopNetClient() ? CoopNetRideOf(p.id) : p.idRide ? WorldEntity(p.idRide) : 0;
		if (!pVeh)
		{
			CoopTrack("view: P%d%s on foot", i + 1, p.id == idMe ? " (this PC)" : "");
			continue;
		}
		Vec3 ax, ay, az;
		Axes(pVeh, ax, ay, az);
		Vec3 d = pEnt->GetPos() - pVeh->GetPos();
		Vec3 vV = pVeh->GetPos();
		CoopTrack("view: P%d%s in %s (at %.1f %.1f %.1f%s), %s, at %.2f %.2f %.2f of it", i + 1, p.id == idMe ? " (this PC)" : "", pVeh->GetName(),
			vV.x, vV.y, vV.z, pVeh->IsHidden() ? ", HIDDEN" : "", pPlayer->GetVehicle() ? "the game's own seat" : "rides along", d.Dot(ax), d.Dot(ay), d.Dot(az));
	}
}

// Client: held in their seats, as the host holds them (UpdateRide).
static void ClientRides(bool bLate)
{
	CXClient *pClient = CoopNetGame()->m_pClient;
	if (!pClient)
		return;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SWorldRide &r = s_rides[i];
		if (!r.idVehicle)
			continue;
		IEntity *pEnt = WorldEntity(r.idBody), *pVeh = WorldEntity(r.idVehicle);
		CPlayer *pPlayer = WorldPlayer(pEnt);
		if (!pPlayer || !pVeh || pPlayer->GetVehicle())
		{
			EndSeat(r);
			continue;
		}
		bool bMe = pClient->GetPlayerId() == r.idBody;
		int nLocal = g_pCoop ? g_pCoop->GetSlotOfEntity(r.idBody) : -1;
		Vec3 *pLook = bMe ? &pClient->m_PlayerProcessingCmd.GetDeltaAngles() : CoopNetCouchOf(nLocal) ? &g_pCoop->NetLook(nLocal) : 0;
		float fYaw = pVeh->GetAngles().z;
		if (!r.bOn)
		{
			r.bOn = true;
			r.bAnim = false;
			r.fYaw = fYaw;
			pEnt->ActivatePhysics(false);
			pEnt->ResetAnimations(0);
			if (pLook)
				*pLook = Vec3(0, 0, fYaw + 180.0f);
		}
		pPlayer->m_AnimationSystemEnabled = 0;
		ICryCharInstance *pChar = pEnt->GetCharInterface() ? pEnt->GetCharInterface()->GetCharacter(0) : 0;
		if (pChar && !r.szAnim.empty() && !bLate)
		{
			const char *szCur = pChar->GetCurAnimation();
			if (!r.bAnim || !szCur || stricmp(szCur, r.szAnim.c_str()) != 0)
			{
				pChar->EnableStartAnimation(true);
				pEnt->StartAnimation(0, r.szAnim.c_str(), 0, 0.15f);
				CoopRideLock(pEnt, true);
				r.bAnim = true;
			}
		}
		Vec3 ax, ay, az;
		Axes(pVeh, ax, ay, az);
		pEnt->SetPos(pVeh->GetPos() + ax * r.vLocal.x + ay * r.vLocal.y + az * r.vLocal.z);
		// (without a word to the player: that would turn my own look straight ahead again)
		pEnt->SetAngles(Vec3(0, 0, fYaw + 180.0f), false, false);
		if (pLook)
		{
			// The look turns with the vehicle, as far as a seated person can turn their head.
			Vec3 &a = *pLook;
			a.z += CoopAngle180(fYaw - r.fYaw);
			float fRel = CoopAngle180(a.z - (fYaw + 180.0f));
			if (pPlayer->m_bFirstPerson)     // (the outside view goes all the way round)
				fRel = max(-110.0f, min(110.0f, fRel));
			a.z = fYaw + 180.0f + fRel;
			a.x = max(-70.0f, min(70.0f, CoopAngle180(a.x)));
			if (bLate && bMe)                // (the others' cameras: RenderView)
				RideCamera(pClient, pPlayer, pVeh);
		}
		r.fYaw = fYaw;
	}
}

// The use text a player on another PC should read now (as Render picks it for a view).
const char *CCoopManager::NetLabel(int nSlot)
{
	SCoopPlayer &p = m_players[nSlot];
	if (m_bHudLabel && m_idHudLabelOwner != INVALID_WID && m_idHudLabelOwner == p.id)
		return m_szHudLabel.c_str();
	if (const char *sz = ScriptLabel(nSlot))
		return sz;
	if (!p.szSwapLabel.empty() && Now() < p.fSwapLabelUntil)
		return p.szSwapLabel.c_str();
	if (!p.szNearLabel.empty())
		return p.szNearLabel.c_str();
	if (!p.szSwapHint.empty() && Now() < p.fSwapHintUntil && !p.bDowned)
		return p.szSwapHint.c_str();
	return "";
}

static void HostLabels()
{
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		if (!g_pCoop->GetSlot(i).bRemote || !CoopNetSlot(i))
			continue;
		const char *sz = g_pCoop->NetLabel(i);
		char szText[240];
		_snprintf(szText, sizeof(szText), "%s", sz);
		szText[sizeof(szText) - 1] = 0;
		if (s_szLabel[i] == szText)
			continue;
		s_szLabel[i] = szText;
		CStream stm;
		stm.Write((unsigned char)eWLabel);
		stm.Write(s_szLabel[i].c_str());
		CoopNetSend(i, eNetWorld, stm);
	}
}

static void ClientLabel()
{
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (CoopNetCouchOf(i))
			g_pCoop->NetShowLabel(i, s_szLabel[i].c_str());
	if (s_szLabel[0].empty())
		return;
	IScriptSystem *pSS = CoopNetGame()->GetSystem()->GetIScriptSystem();
	_SmartScriptObject soHud(pSS, true);
	const char *sz = 0;
	if (pSS->GetGlobalValue("Hud", soHud) && (!soHud->GetValue("label", sz) || !sz || !sz[0]))
		soHud->SetValue("label", s_szLabel[0].c_str());
}

//////////////////////////////////////////////////////////////////////
// Messages.
//////////////////////////////////////////////////////////////////////
static void OnWorld(int nFrom, CStream &stm)
{
	unsigned char nType = 0;
	if (!stm.Read(nType))
		return;
	if (CoopNetHosting())
	{
		IMovieSystem *pMovie = CoopNetGame()->GetSystem()->GetIMovieSystem();
		if (nType == eWSkip)
			CoopVoteNet(nFrom);                 // (a vote: the scene is skipped when everybody agreed, CoopVote.cpp)
		if (nType == eWVote)
			CoopVoteNetMsg(nFrom, stm);
		if (nType == eWCutAt)
			CutReport(nFrom, stm);
		if (nType == eWReady)
			CoopNetReadyMsg(nFrom, stm);
		if (nType == eWSeen)
			HostSeen(nFrom, stm);
		return;
	}
	if (!CoopNetClient() || !CoopNetGame()->m_pClient)
		return;
	int nAll = (int)s_ents.size();
	switch (nType)
	{
	case eWFull:
	{
		unsigned short nTotal = 0, nAt = 0, n = 0;
		if (!stm.Read(nTotal) || !stm.Read(nAt) || !stm.Read(n))
			return;
		if (nTotal != nAll)
		{
			if (s_bMatch)
				CoopTrack("error: online: the host's level has %d things, this one %d: they are not kept the same", (int)nTotal, nAll);
			s_bMatch = false;
			return;
		}
		s_bMatch = true;
		int nGone = 0;
		BYTE bits[kPerFull / 4];
		if (n > kPerFull || (n > 0 && !stm.ReadBits(bits, (n + 3) / 4 * 8)))
			return;
		for (int i = nAt; i < nAt + n && i < nAll; i++)
		{
			int nBits = bits[(i - nAt) / 4] >> ((i - nAt) % 4 * 2);
			bool bGone = (nBits & 1) != 0, bHidden = (nBits & 2) != 0;
			nGone += bGone ? 1 : 0;
			ApplyFlags(i, bGone, bHidden);
		}
		CoopTrack("online: the host's level: things %d to %d of %d, %d gone", (int)nAt, nAt + n, nAll, nGone);
		return;
	}
	case eWChange:
	{
		unsigned short i = 0;
		bool bGone = false, bHidden = false;
		if (stm.Read(i) && stm.Read(bGone) && stm.Read(bHidden) && s_bMatch && i < nAll)
			ApplyFlags(i, bGone, bHidden);
		return;
	}
	case eWMove:
	{
		bool bMore = false;
		while (stm.Read(bMore) && bMore)
		{
			unsigned short i = 0;
			float f[6];
			if (!stm.Read(i) || !stm.ReadBits((BYTE *)f, sizeof(f) * 8))
				return;
			if (s_bMatch && i < nAll)
				SetMove(i, Vec3(f[0], f[1], f[2]), Vec3(f[3], f[4], f[5]));
		}
		return;
	}
	case eWSeq:
	{
		unsigned char nWhat = 0;
		string szName;
		float fTime = 0;
		bool bEarly = false;
		if (stm.Read(nWhat) && stm.Read(szName) && stm.Read(fTime) && stm.Read(bEarly))
			ClientSeq(nWhat, szName.c_str(), fTime, bEarly);
		return;
	}
	case eWRide:
	{
		unsigned char nSlot = 0;
		unsigned int idBody = 0, idVehicle = 0;
		Vec3 vLocal;
		string szAnim;
		if (!stm.Read(nSlot) || !stm.Read(idBody) || !stm.Read(idVehicle) || !stm.Read(vLocal) || !stm.Read(szAnim) || nSlot >= COOP_MAX_PLAYERS)
			return;
		SWorldRide &r = s_rides[nSlot];
		if (!idVehicle || r.idBody != idBody || r.idVehicle != idVehicle)
		{
			EndSeat(r);
			CoopTrack("online: P%d %s", nSlot + 1, idVehicle ? "sits along in a vehicle" : "is out of the vehicle");
		}
		if (r.szAnim != szAnim)
			r.bAnim = false;
		r.idBody = (EntityId)idBody;
		r.idVehicle = (EntityId)idVehicle;
		r.vLocal = vLocal;
		r.szAnim = szAnim;
		return;
	}
	case eWLabel:
		stm.Read(s_szLabel[CoopNetForLocal()]);
		return;
	case eWVoteInfo:
		CoopVoteInfoMsg(stm);
		return;
	case eWRest:
		ClientRest(stm);
		return;
	case eWBinds:
		ClientBinds(stm);
		return;
	case eWWait:
		CoopNetWaitMsg(stm);
		return;
	default:
		CoopNetDriveMsg(nType, stm);
		return;
	}
}

static void OnJoined(int nSlot)
{
	if (!CoopNetHosting() || nSlot <= 0 || nSlot >= COOP_MAX_PLAYERS)
		return;
	CoopNetWorldRole();
	SendWorld(nSlot);
	HostSequences();
	for (size_t i = 0; i < s_seqs.size(); i++)
		SendSeq(nSlot, eSeqSync, s_seqs[i].szName.c_str(), s_seqs[i].fTime, false);
	SendSeq(nSlot, eSeqSynced, "", 0, false);
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (s_rides[i].idVehicle)
			SendRide(nSlot, i);
	s_szLabel[nSlot] = "";
	CoopNetDriveJoined(nSlot);
	HostBinds(nSlot);
	char sz[128];
	_snprintf(sz, sizeof(sz), "if (Coop_NW_Joined) then Coop_NW_Joined(%d); end", nSlot + 1);
	WorldScript(sz);
	// (what a checkpoint started again without an event, and the lifts)
	for (size_t i = 0; i < s_ents.size(); i++)
	{
		const char *szClass = s_ents[i].szClass.c_str();
		if (!s_ents[i].bLift && !strstr(szClass, "BasicEntity") && strcmp(szClass, "ChainSwing") != 0 && strcmp(szClass, "SoundSpot") != 0)
			continue;
		_snprintf(sz, sizeof(sz), "if (Coop_NW_JoinEntity) then Coop_NW_JoinEntity(%d, %d); end", (int)s_ents[i].id, nSlot + 1);
		WorldScript(sz);
	}
}

//////////////////////////////////////////////////////////////////////
// Every frame.
//////////////////////////////////////////////////////////////////////
void CoopNetWorldInit()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		s_rides[i].Clear();
	CoopNetHandle(eNetWorld, OnWorld);
	CoopNetOnJoined(OnJoined);
}

void CoopNetWorldCouch(int nSlot)
{
	s_szLabel[nSlot] = "-";             // (said again)
}

void CoopNetWorldNewLevel()
{
	CutRelease("another level or a load");
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		s_rides[i].Clear();
		s_szLabel[i] = "";
	}
	s_seqs.clear();
	s_rest.clear();
	s_binds.clear();
	s_bindMates.clear();
	s_mates.clear();
	s_seated.clear();
	s_fBindsAt = 0;
	CoopNetDriveClear();
	if (s_nRole)
		WorldScript("if (Coop_NW_Reset) then Coop_NW_Reset(); end");
}

void CoopNetWorldGone()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		s_rides[i].Clear();
		s_szLabel[i] = "";
	}
	s_moves.clear();
	s_seqs.clear();
	s_synced.clear();
	CoopNetDriveClear();
	if (s_nRole)
		WorldScript("if (Coop_NW_Gone) then Coop_NW_Gone(); end");
}

void CoopNetWorldFrame()
{
	CXGame *pGame = CoopNetGame();
	if (pGame && s_bCutHold && CoopNetRemoteCount() == 0)
		CutRelease("nobody else is there");
	if (!pGame || !g_pCoop || (!CoopNetOn() && !s_nRole))
		return;
	float fNow = CoopSeconds();
	bool bScript = fNow >= s_fNextScript || s_fNextScript - fNow > 1.0f;
	if (bScript || (CoopNetHosting() ? 1 : CoopNetClient() ? 2 : 0) != s_nRole)
	{
		s_fNextScript = fNow + 0.25f;
		CoopNetWorldRole();
		if (s_nRole)
			WorldScript("if (Coop_NW_Tick) then Coop_NW_Tick(); end");
	}
	if (!CoopNetOn() || !pGame->m_pClient)
		return;
	if (CoopNetHosting())
	{
		if (!pGame->m_pServer || pGame->IsLoadingLevelFromFile())
			return;
		static float s_fNextDrive = 0;
		if (fNow >= s_fNextDrive || s_fNextDrive - fNow > 1.0f)
		{
			s_fNextDrive = fNow + 0.1f;
			CoopNetDriveHost();              // (also when the only one is gone)
		}
		if (CoopNetRemoteCount() == 0)
			return;
		HostSequences();
		HostEntities();
		if (fNow >= s_fNextSlow || s_fNextSlow - fNow > 1.0f)
		{
			s_fNextSlow = fNow + 0.1f;
			HostRides();
			HostLabels();
		}
		LeaveWrecks(fNow);
		static float s_fNextRest = 0;
		if (fNow >= s_fNextRest || s_fNextRest - fNow > 2.0f)
		{
			s_fNextRest = fNow + 0.5f;
			HostRest();
			HostBinds(-1);
		}
		return;
	}
	if (!pGame->m_pClient->IsConnected() || !WorldEntity(pGame->m_pClient->GetPlayerId()))
		return;
	ClientMoves(pGame->GetSystem()->GetITimer()->GetFrameTime());
	ClientSeated();
	ClientMates();
	ClientSequences();
	ClientRides(false);
	CoopNetDriveClient();
	LeaveWrecks(fNow);
	ClientLabel();
	static float s_fNextSeen = 0;
	if (fNow >= s_fNextSeen || s_fNextSeen - fNow > 1.0f)
	{
		s_fNextSeen = fNow + 0.25f;
		ClientSeen();
	}
}

void CoopNetWorldLate()
{
	ViewReport();
	if (!CoopNetClient() || !CoopNetGame() || !CoopNetGame()->m_pClient)
		return;
	ClientRides(true);
	ClientLabel();
}

#endif // FC_LOCAL_COOP
