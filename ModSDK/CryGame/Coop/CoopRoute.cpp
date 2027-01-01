//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: test driver (tester tool, off unless a test
// line starts it).
//
// Plays a level's steps with the players themselves: they walk (their own
// left stick, so triggers fire as they do for players), press their use
// button, pick things up, shoot and drive. One step per line:
//
//   walk  P2 TARGET            walk there (a trigger's name: it has to fire)
//   use   P2 TARGET [hold=S]   walk there and press USE
//   pick  P2 TARGET            walk onto a pickup until it is taken
//   kill  P2 NAME [with=RL]    shoot until dead; a helicopter: until it is down
//   drive P2 VEHICLE x y z     get in as the driver and drive there
//   end   P2 TARGET            as walk, then the next level has to load
//   warp  P2|ALL TARGET        put them there
//   team  P2                   the others next to player 2
//   wait  SECONDS, or: wait see="TEXT"
//   wait  P1 NAME see="TEXT"   the same, player 1 stays with NAME (an escort) and
//                              keeps those who fight away
//   event ENTITY EVENT[@N]     a level event by hand (counts as FORCED)
//
// TARGET: "x y z" or an entity's name. Options after it: t=SECONDS (time limit),
// r=METRES (how close), see="TEXT" (this text has to come up in the tracker),
// else="ENTITY EVENT@N" (fired when the step fails: FORCED), opt (may fail).
//
// Started with coop_selftest=route[:LEVEL[:STEP]] (all levels from there on),
// coop_event=walk:N TARGET and coop_event=do:N use|pick|kill|drive TARGET.
// The steps come from coop_route_LEVEL.txt in the game folder, else from
// CoopRouteData.inl.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopOnline.h"
#include "CoopNetSave.h"
#include "CoopNetTest.h"
#include "Game.h"
#include "GameShared.h"
#include "XServer.h"
#include "XPlayer.h"
#include "WeaponSystemEx.h"
#include "WeaponClass.h"
#include "XVehicle.h"
#include <IEntitySystem.h>
#include <IScriptSystem.h>
#include <I3DEngine.h>
#include <IPhysics.h>
#include <vector>
#include <map>
#include <set>
#include <algorithm>

static const struct { const char *szLevel; const char *szSteps; } s_routes[] =
{
#include "CoopRouteData.inl"
	{ 0, 0 }
};

enum { RS_WALK, RS_USE, RS_PICK, RS_KILL, RS_DRIVE, RS_END, RS_WARP, RS_TEAM, RS_WAIT, RS_EVENT };
static const char *s_kindName[] = { "walk", "use", "pick", "kill", "drive", "end", "warp", "team", "wait", "event", 0 };
enum { RES_PASS, RES_FAIL, RES_FORCED, RES_SKIPPED };
static const char *s_resName[] = { "PASS", "FAIL", "FORCED", "SKIPPED" };

struct SRouteStep
{
	int nKind;
	int nPlayer;          // 0-3, -1 = everybody
	string szTarget;      // name, or "" with vPos
	Vec3 vPos;
	Vec3 vTo;             // drive
	float fTime, fR, fHold, fWait;
	string szSee, szElse, szLine, szWith;
	bool bOpt;
	SRouteStep() : nKind(0), nPlayer(1), vPos(0, 0, 0), vTo(0, 0, 0), fTime(0), fR(0), fHold(0), fWait(0), bOpt(false) {}
};

struct SRouteRun
{
	bool bOn, bWhole, bChain;
	bool bReal;                 // no god mode, normal ammo (route:LEVEL:real)
	string szLevel;             // whose steps these are ("" = one step by hand)
	string szWant;              // the level still to be started
	std::vector<SRouteStep> steps;
	int nStep, nFirst;
	int nOnline;                // players on other PCs when the level before began
	int nLevel;                 // level counter the steps belong to
	int nPhase;
	float fClock, fLast;        // seconds of play, menus, videos and loading left out
	float fStepAt, fPhaseAt, fLevelAt, fGuardAt, fGunAt;
	int nTries, nReloads;
	int nCount[4], nAll[4], nPushed;
	bool bEndForced;
	int nGod, nAmmo, nEnemy;       // (coop_god, coop_test_ammo, coop_enemy_health before the run)
	bool bCheats, bWarped, bForcedOff, bBegun;
	string szNote;
	EntityId idTarget;
	Vec3 vGoal, vBox;
	float fRealStart, fPausedAt, fSkipAt, fSaidAt;
	int nSkipPad;
	size_t nSeenFrom;
	EntityId idHurt;            // kill: whose health is watched
	int nHurt;                  // it, when it last went down
	float fHurtAt;
};
static SRouteRun s_rt;
static float s_fRouteBox[3];
static std::vector<string> s_seen;       // tracker lines since the step began

//--------------------------------------------------------------------
// The way: a search over the floor in 0.6 m steps, a little each frame.
//--------------------------------------------------------------------
static const float kCell = 0.6f;
static const int kWallMask = ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid;
static const int kRayFlags = rwi_stop_at_pierceable | rwi_ignore_noncolliding;

struct SWayNode { Vec3 v; float g, f; int nParent; int ix, iy; bool bDone; };
struct SWayKey
{
	int x, y, z;
	bool operator<(const SWayKey &o) const { return x != o.x ? x < o.x : (y != o.y ? y < o.y : z < o.z); }
};
struct SWalk
{
	bool bOn, bPlanning, bNear;
	Vec3 vGoal, vOrigin;
	Vec3 vBox;            // half size of the trigger to stand in (0 = none)
	EntityId idShoot;     // an enemy in the way
	float fShootUntil;
	float fR;
	std::vector<SWayNode> nodes;
	std::map<SWayKey, int> index;
	std::vector<std::pair<float, int> > open;
	std::map<SWayKey, int> solid;       // 4 m blocks whose scenery is loaded into the physics
	std::vector<Vec3> path;
	size_t nAt;
	int nBest;
	float fBest;
	Vec3 vLast;
	float fLastAt, fDodgeUntil;
	int nStuck;
	float fDodge;
	string szWhy;
};
static SWalk s_walk;       // one player walks at a time

// A run under real conditions (route:LEVEL:real): the players fight, revive each other
// and look for ammo; what happened is counted for the line at the end of the level.
struct SRealMan
{
	EntityId idFoe, idBad;      // whom they shoot at; whom shots do not hurt (left alone for a while)
	int nHp;                    // the foe's health when it last went down
	bool bHead;                 // only their head can be hit (behind a mounted gun, sandbags)
	float fFoeAt, fHurtAt, fBadUntil, fLookAt, fGunAt, fReloadAt, fBout, fRestUntil, fQuestAt;
	int nBest;                  // a carried gun with bullets (0 = none)
	bool bDry;
	float fDryAt;
	Vec3 vRef;                  // stuck: where they were when they last got on
	float fRefAt, fSeenAt;
};
struct SRealRun
{
	SRealMan man[COOP_MAX_PLAYERS];
	std::vector<EntityId> foes;
	float fScanAt;
	int nBody, nHelper, nHelpPhase, nHelpTries;      // who is down, who goes there
	float fHelpAt;
	int nQuest, nQuestPhase;                         // who walks to a pickup
	EntityId idQuest;
	float fQuestFrom, fQuestAt;
	std::set<EntityId> tried;
	bool bHeld, bHijack;                             // the step waits; its walk was replaced
	int nSaveStep, nSame;                            // the step at the last checkpoint, loads since then
	bool bHelp, bRestart;                            // god mode until the next checkpoint; a restart is on its way
	// counted for the level
	int nDown[COOP_MAX_PLAYERS], nRevived, nBled, nRespawn, nRestart, nDry, nGiven, nMoved, nHelped;
	int nHits, nHurt;                                // by enemies, all players
	string szFrom[COOP_MAX_PLAYERS];                 // who hurt them last
	std::map<string, int> by;                        // downs by cause
	string szCharge;                                 // a charge that is ticking
	float fChargeAt;
	float fStuck, fStepMax;
	int nStuckWho, nStepMax;
	Vec3 vStuck;
	SRealRun() { memset(man, 0, sizeof(man)); fScanAt = 0; nBody = nHelper = nQuest = -1; nHelpPhase = nHelpTries = nQuestPhase = 0; fHelpAt = fQuestFrom = fQuestAt = 0;
		idQuest = 0; fChargeAt = 0; bHeld = bHijack = bHelp = bRestart = false; nSaveStep = nSame = 0; ClearCounts(); }
	void ClearCounts() { memset(nDown, 0, sizeof(nDown)); nRevived = nBled = nRespawn = nRestart = nDry = nGiven = nMoved = nHelped = nHits = nHurt = 0; by.clear(); fStuck = fStepMax = 0; nStuckWho = nStepMax = -1; vStuck = Vec3(0, 0, 0); }
	void ClearState()          // after a load: nobody is where they were
	{
		memset(man, 0, sizeof(man));
		foes.clear();
		tried.clear();
		fScanAt = 0;
		szCharge = "";
		nBody = nHelper = nQuest = -1;
		bHeld = bHijack = bRestart = false;
	}
};
static SRealRun s_real;

static bool WayDoor(IPhysicalEntity *pHit)
{
	IEntity *pE = pHit ? (IEntity *)pHit->GetForeignData(OT_ENTITY) : 0;
	const char *sz = pE ? pE->GetEntityClassName() : 0;
	return sz && (strstr(sz, "Door") || strstr(sz, "door"));
}

// 0 = clear, 1 = a door in the way (it opens, or a lever opened it), 2 = blocked
static int WayRay(IPhysicalWorld *pW, const Vec3 &a, const Vec3 &b, IPhysicalEntity *pMe)
{
	ray_hit hit;
	if (pW->RayWorldIntersection(vectorf(a), vectorf(b - a), kWallMask, kRayFlags, &hit, 1, pMe) <= 0)
		return 0;
	return (!hit.bTerrain && WayDoor(hit.pCollider)) ? 1 : 2;
}

// A bullet's way from a towards b, as the game's guns cast it (glass, railings and people
// count): true = it reaches pTarget. szWhat = what it met, for the tracker.
bool CoopWayBullet(IPhysicalWorld *pW, const Vec3 &a, const Vec3 &b, IPhysicalEntity *pMe, IEntity *pTarget, char *szWhat, int nWhat)
{
	ray_hit hits[5];
	memset(hits, 0, sizeof(hits));
	Vec3 vDir = b - a;
	float f = vDir.Length();
	if (szWhat)
		_snprintf(szWhat, nWhat, "nothing at all");
	if (!pW || f < 0.01f)
		return false;
	vDir = vDir * ((f + 2.0f) / f);
	pW->RayWorldIntersection(vectorf(a), vectorf(vDir), ent_all, rwi_separate_important_hits, hits, 5, pMe);
	int nAt = 0;
	bool bIt = false;
	for (int i = 0; i < 5; i++)
	{
		if (hits[i].dist <= 0 || (!hits[i].pCollider && !hits[i].bTerrain))
			continue;
		int nType = hits[i].pCollider ? hits[i].pCollider->GetiForeignData() : -1;
		IEntity *pE = nType == OT_ENTITY ? (IEntity *)hits[i].pCollider->GetForeignData(OT_ENTITY) : 0;
		IEntityRender *pS = nType == OT_STAT_OBJ ? (IEntityRender *)hits[i].pCollider->GetForeignData(OT_STAT_OBJ) : 0;
		if (pE && pE == pTarget)
			bIt = true;
		if (szWhat && nAt < nWhat - 90)
		{
			const char *szName = pE ? pE->GetName() : (pS ? pS->GetName() : (hits[i].bTerrain ? "terrain" : "level geometry"));
			_snprintf(szWhat + nAt, nWhat - nAt, "%s%.60s (material %d) at %.1f m", nAt ? ", " : "", szName ? szName : "?", (int)hits[i].surface_idx, hits[i].dist);
			szWhat[nWhat - 1] = 0;
			nAt = (int)strlen(szWhat);
		}
	}
	return bIt;
}

static bool WayFloor(IPhysicalWorld *pW, const Vec3 &v, float fUp, float fDown, IPhysicalEntity *pMe, float &z)
{
	ray_hit hit;
	if (pW->RayWorldIntersection(vectorf(v + Vec3(0, 0, fUp)), vectorf(Vec3(0, 0, -(fUp + fDown))), kWallMask, kRayFlags, &hit, 1, pMe) <= 0)
		return false;
	z = hit.pt.z;
	return true;
}

// From the floor at a to the floor at b (z filled in). 0 = no way, 1 = free, 2 = through
// a door, 3 = along an edge.
static int WayStep(IPhysicalWorld *pW, I3DEngine *p3D, const Vec3 &a, Vec3 &b, IPhysicalEntity *pMe)
{
	float z;
	b.z = a.z;
	if (!WayFloor(pW, b, 0.95f, 2.6f, pMe, z) || z - a.z > 0.7f)
		return 0;
	b.z = z;
	if (p3D)
	{
		Vec3 vB = b;
		if (p3D->GetWaterLevel(&vB) > z + 1.3f)
			return 0;
	}
	Vec3 d(b.x - a.x, b.y - a.y, 0);
	float fLen = sqrtf(d.x * d.x + d.y * d.y);
	if (fLen < 0.01f)
		return 1;
	d = d * (1.0f / fLen);
	Vec3 s(d.y * 0.27f, -d.x * 0.27f, 0);
	float zTop = max(a.z, z);
	Vec3 a1(a.x, a.y, zTop), b1(b.x + d.x * 0.25f, b.y + d.y * 0.25f, zTop);
	int nDoor = 0;
	for (int k = 0; k < 4; k++)
	{
		Vec3 vUp(0, 0, k == 3 ? 1.5f : (k == 0 ? 0.45f : 0.8f));
		Vec3 vSide = k == 1 ? s : (k == 2 ? s * -1.0f : Vec3(0, 0, 0));
		int n = WayRay(pW, a1 + vUp + vSide, b1 + vUp + vSide, pMe);
		if (n == 2)
			return 0;
		nDoor |= n;
	}
	if (WayRay(pW, Vec3(b.x, b.y, z + 0.4f), Vec3(b.x, b.y, z + 1.7f), pMe) == 2)
		return 0;
	// room for the body: no high step beside or ahead (the side of a stair)
	bool bEdge = false;
	for (int i = 0; i < 3; i++)
	{
		Vec3 vP = Vec3(b.x, b.y, z) + (i == 2 ? d * 0.33f : s * (i ? -1.25f : 1.25f));
		float zP;
		if (!WayFloor(pW, vP, 1.0f, 0.7f, pMe, zP))
			bEdge = true;
		else if (zP - z > (i == 2 ? 0.8f : 0.65f))
			return 0;
	}
	return nDoor ? 2 : (bEdge ? 3 : 1);
}

static bool WayAtGoal(IPhysicalWorld *pW, const Vec3 &v, const Vec3 &vGoal, float fR, IPhysicalEntity *pMe)
{
	float dx = vGoal.x - v.x, dy = vGoal.y - v.y, dz = vGoal.z - v.z;
	float d2 = dx * dx + dy * dy;
	// in the trigger's own box, wherever its walls are
	const Vec3 &b = s_walk.vBox;
	if (b.x > 0)
		return fabsf(dx) < b.x && fabsf(dy) < b.y && v.z < vGoal.z + b.z && v.z + 1.6f > vGoal.z - b.z;
	if (d2 > fR * fR || dz < -1.0f || dz > 2.0f)
		return false;
	// not from the other side of a wall (a lever's own wall is behind it)
	float d = sqrtf(d2);
	if (d < 0.45f)
		return true;
	float f = (d - 0.35f) / d;
	return WayRay(pW, v + Vec3(0, 0, 1.1f), v + Vec3(dx * f, dy * f, 1.1f), pMe) != 2;
}

static void WayPush(int n, float f)
{
	s_walk.open.push_back(std::make_pair(-f, n));
	std::push_heap(s_walk.open.begin(), s_walk.open.end());
}

void CCoopManager::RouteWalkBegin(int nSlot, const Vec3 &vGoal, float fR)
{
	SWalk &w = s_walk;
	w.bOn = w.bPlanning = true;
	w.bNear = false;
	w.vGoal = vGoal;
	w.fR = fR;
	w.nodes.clear();
	w.index.clear();
	w.open.clear();
	w.solid.clear();
	w.path.clear();
	w.nAt = 0;
	w.nBest = -1;
	w.fBest = 1e9f;
	w.nStuck = 0;
	w.fDodgeUntil = 0;
	w.szWhy = "";
	w.vBox = s_rt.vBox;
	w.idShoot = 0;
	IEntity *pMe = GetEntity(nSlot == 0 ? GetP1Id() : m_players[nSlot].id);
	IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
	if (!pMe || !pW)
	{
		w.bOn = false;
		w.szWhy = "player not there";
		return;
	}
	Vec3 v = pMe->GetPos();
	float z;
	if (WayFloor(pW, v, 0.6f, 2.0f, pMe->GetPhysics(), z))
		v.z = z;
	w.vOrigin = v;
	w.vLast = pMe->GetPos();
	w.fLastAt = s_rt.fClock;
	SWayNode n0;
	n0.v = v; n0.g = 0; n0.f = (vGoal - v).Length(); n0.nParent = -1; n0.ix = n0.iy = 0; n0.bDone = false;
	w.nodes.push_back(n0);
	WayPush(0, n0.f);
}

// The scenery is loaded into the physics only near the views: load it where the way goes.
void CCoopManager::RouteSolid(const Vec3 &v)
{
	SWayKey k;
	k.x = (int)floorf(v.x / 4.0f); k.y = (int)floorf(v.y / 4.0f); k.z = (int)floorf(v.z / 4.0f);
	if (s_walk.solid.find(k) != s_walk.solid.end())
		return;
	s_walk.solid[k] = 1;
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	if (p3D)
		p3D->CheckPhysicalized(Vec3(k.x * 4.0f - 1.5f, k.y * 4.0f - 1.5f, k.z * 4.0f - 3.0f), Vec3(k.x * 4.0f + 5.5f, k.y * 4.0f + 5.5f, k.z * 4.0f + 6.5f));
}

static void WayFinish(int n)
{
	SWalk &w = s_walk;
	w.path.clear();
	for (int i = n; i >= 0; i = w.nodes[i].nParent)
		w.path.push_back(w.nodes[i].v);
	std::reverse(w.path.begin(), w.path.end());
	w.nAt = w.path.size() > 1 ? 1 : 0;
	w.bPlanning = false;
	w.nodes.clear();
	w.index.clear();
	w.open.clear();
}

// 0 = still walking, 1 = there, 2 = no way or stuck (s_walk.szWhy)
int CCoopManager::RouteWalkTick(int nSlot)
{
	SWalk &w = s_walk;
	if (!w.bOn)
		return 2;
	IEntity *pMe = GetEntity(nSlot == 0 ? GetP1Id() : m_players[nSlot].id);
	IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	if (!pMe || !pW)
	{
		w.bOn = false;
		w.szWhy = "player not there";
		return 2;
	}
	IPhysicalEntity *pPhys = pMe->GetPhysics();
	char sz[200];
	if (w.bPlanning)
	{
		static const int s_dx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 }, s_dy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
		for (int it = 0; it < 120; it++)
		{
			if (w.open.empty() || w.nodes.size() > 25000)
			{
				// no way all through: as near as it gets, if that is near enough
				float fNear = w.nBest >= 0 ? sqrtf((w.nodes[w.nBest].v.x - w.vGoal.x) * (w.nodes[w.nBest].v.x - w.vGoal.x) + (w.nodes[w.nBest].v.y - w.vGoal.y) * (w.nodes[w.nBest].v.y - w.vGoal.y)) : 1e9f;
				if (w.nBest >= 0 && fNear < w.fR + 0.7f && fabsf(w.nodes[w.nBest].v.z - w.vGoal.z) < 2.0f)
				{
					w.bNear = true;
					WayFinish(w.nBest);
					break;
				}
				_snprintf(sz, sizeof(sz), "no way found (%s, nearest place %.1f m away)", w.open.empty() ? "all tried" : "too far", w.fBest);
				sz[sizeof(sz) - 1] = 0;
				w.szWhy = sz;
				w.bOn = false;
				return 2;
			}
			std::pop_heap(w.open.begin(), w.open.end());
			int n = w.open.back().second;
			w.open.pop_back();
			if (w.nodes[n].bDone)
				continue;
			w.nodes[n].bDone = true;
			SWayNode cur = w.nodes[n];
			RouteSolid(cur.v);
			float fD = (cur.v - w.vGoal).Length();
			if (fD < w.fBest)
			{
				w.fBest = fD;
				w.nBest = n;
			}
			if (WayAtGoal(pW, cur.v, w.vGoal, w.fR, pPhys))
			{
				WayFinish(n);
				break;
			}
			for (int k = 0; k < 8; k++)
			{
				SWayNode nx;
				nx.ix = cur.ix + s_dx[k];
				nx.iy = cur.iy + s_dy[k];
				nx.v = Vec3(w.vOrigin.x + nx.ix * kCell, w.vOrigin.y + nx.iy * kCell, cur.v.z);
				SWayKey key;
				key.x = nx.ix; key.y = nx.iy;
				int nWay = WayStep(pW, p3D, cur.v, nx.v, pPhys);
				if (!nWay)
					continue;
				key.z = (int)floorf(nx.v.z / 1.2f + 0.5f);
				nx.g = cur.g + kCell * (k < 4 ? 1.0f : 1.41f) + (nWay == 2 ? 2.0f : (nWay == 3 ? 0.9f : 0.0f)) + 0.5f * fabsf(nx.v.z - cur.v.z);
				std::map<SWayKey, int>::iterator itI = w.index.find(key);
				if (itI != w.index.end() && w.nodes[itI->second].g <= nx.g + 0.01f)
					continue;
				nx.f = nx.g + 1.3f * (nx.v - w.vGoal).Length();
				nx.nParent = n;
				nx.bDone = false;
				w.nodes.push_back(nx);
				w.index[key] = (int)w.nodes.size() - 1;
				WayPush((int)w.nodes.size() - 1, nx.f);
			}
		}
		if (w.bPlanning)
			return 0;
		w.vLast = pMe->GetPos();
		w.fLastAt = s_rt.fClock;
	}

	Vec3 vMe = pMe->GetPos();
	if (s_rt.bReal)
	{
		SRealMan &m = s_real.man[nSlot];
		if (s_rt.fClock > m.fSeenAt + 0.5f || (vMe - m.vRef).len2() > 1.0f || w.idShoot)
		{
			m.vRef = vMe;
			m.fRefAt = s_rt.fClock;
		}
		else if (s_rt.fClock - m.fRefAt > s_real.fStuck)
		{
			s_real.fStuck = s_rt.fClock - m.fRefAt;
			s_real.nStuckWho = nSlot;
			s_real.vStuck = vMe;
		}
		m.fSeenAt = s_rt.fClock;
	}
	if (w.idShoot)
	{
		CPlayer *pE = GetPlayer(w.idShoot);
		if (pE && pE->IsAlive() && s_rt.fClock < w.fShootUntil)
		{
			float stS[4] = { 0, 0, 0, 0 };
			RouteFace(nSlot, pE->GetEntity()->GetPos() + Vec3(0, 0, 1.1f), false);
			if (fmodf(s_rt.fClock, 0.5f) < 0.35f)
				RoutePad(nSlot, PadBind(nSlot, COOP_ACT_FIRE), 0.1f, stS);
			w.vLast = vMe;
			w.fLastAt = s_rt.fClock;
			return 0;
		}
		w.idShoot = 0;
	}
	// on to the next place of the way
	while (w.nAt + 1 < w.path.size())
	{
		float dx = w.path[w.nAt].x - vMe.x, dy = w.path[w.nAt].y - vMe.y;
		if (dx * dx + dy * dy > 0.4f * 0.4f)
			break;
		w.nAt++;
	}
	// straight across the bends while there is nothing in between
	size_t nAim = w.nAt;
	for (size_t k = w.nAt + 1; k < w.path.size() && k <= w.nAt + 5; k++)
	{
		Vec3 vA(vMe.x, vMe.y, w.path[w.nAt].z);
		if (fabsf(w.path[k].z - vA.z) > 0.25f)
			break;
		Vec3 vMid = (vA + w.path[k]) * 0.5f, vM = vMid, vB = w.path[k];
		if (WayStep(pW, p3D, vA, vM, pPhys) != 1 || fabsf(vM.z - vMid.z) > 0.3f || WayStep(pW, p3D, vM, vB, pPhys) != 1)
			break;
		nAim = k;
	}
	if (nAim > w.nAt)
		w.nAt = nAim;
	Vec3 vEnd = w.path.empty() ? w.vGoal : w.path.back();
	float ex = vEnd.x - vMe.x, ey = vEnd.y - vMe.y;
	float fEnd = sqrtf(ex * ex + ey * ey);
	float gx = w.vGoal.x - vMe.x, gy = w.vGoal.y - vMe.y;
	float fGoal = sqrtf(gx * gx + gy * gy);
	if (w.nAt + 1 >= w.path.size() && (fEnd < 0.35f || fGoal < min(0.35f, w.fR)))
	{
		w.bOn = false;
		return 1;
	}
	Vec3 vTo = w.nAt < w.path.size() ? w.path[w.nAt] : w.vGoal;
	unsigned int nBtn = 0;
	float st[4] = { 0, fEnd < 1.6f ? 0.5f : 1.0f, 0, 0 };
	// not getting on: jump, step aside, then look for another way
	if (s_rt.fClock - w.fLastAt > 1.2f)
	{
		if ((vMe - w.vLast).Length() < 0.35f)
		{
			w.nStuck++;
			// somebody in the way
			if (w.nStuck <= 6)
			{
				IEntityItPtr pIt = m_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
				IEntity *pE;
				while ((pE = pIt->Next()) != 0)
					if (pE != pMe && !pE->IsGarbage() && (pE->GetPos() - vMe).len2() < 2.5f * 2.5f && GetPlayer(pE->GetId()) && GetPlayer(pE->GetId())->IsAlive() && IsTaggableEnemy(pE))
					{
						CoopTrack("ROUTE: %s stands in the way of P%d: shot", pE->GetName(), nSlot + 1);
						w.idShoot = pE->GetId();
						w.fShootUntil = s_rt.fClock + 3.0f;
						return 0;
					}
			}
			if (w.nStuck == 4 || w.nStuck == 8)
			{
				int nS = w.nStuck;
				RouteWalkBegin(nSlot, w.vGoal, w.fR);
				w.nStuck = nS;
				return 0;
			}
			if (w.nStuck > 11)
			{
				_snprintf(sz, sizeof(sz), "stuck at %.1f %.1f %.1f, %.1f m to go", vMe.x, vMe.y, vMe.z, fGoal);
				sz[sizeof(sz) - 1] = 0;
				w.szWhy = sz;
				w.bOn = false;
				return 2;
			}
			nBtn = PadBind(nSlot, COOP_ACT_JUMP);
			w.fDodge = (w.nStuck & 1) ? 1.0f : -1.0f;
			w.fDodgeUntil = w.nStuck % 4 == 1 ? 0.0f : s_rt.fClock + 0.45f;
		}
		w.vLast = vMe;
		w.fLastAt = s_rt.fClock;
	}
	if (s_rt.fClock < w.fDodgeUntil)
		st[0] = w.fDodge;
	RouteFace(nSlot, vTo + Vec3(0, 0, 1.6f), true);
	RoutePad(nSlot, nBtn, nBtn ? 0.2f : 0.12f, st);
	return 0;
}

//--------------------------------------------------------------------
// Hands and eyes.
//--------------------------------------------------------------------
void CCoopManager::RoutePad(int nSlot, unsigned int nButtons, float fSec, const float *pSticks)
{
	int nPad = m_players[nSlot].nPad >= 0 ? m_players[nSlot].nPad : nSlot;
	// (a press that is still held is not cut short by the walking)
	static DWORD s_dwUntil[COOP_MAX_PADS] = { 0, 0, 0, 0 };
	static unsigned int s_nHeld[COOP_MAX_PADS] = { 0, 0, 0, 0 };
	DWORD dwNow = GetTickCount();
	if (nPad < 0 || nPad >= COOP_MAX_PADS)
		return;
	if (nButtons)
	{
		s_dwUntil[nPad] = dwNow + (DWORD)(fSec * 1000.0f);
		s_nHeld[nPad] = nButtons;
	}
	else if ((int)(s_dwUntil[nPad] - dwNow) > 0 && (int)(s_dwUntil[nPad] - dwNow) < 20000)
		nButtons = s_nHeld[nPad];
	TestPad(nSlot, nPad, nButtons, fSec, pSticks, true);
}

void CCoopManager::RouteFace(int nSlot, const Vec3 &vAt, bool bLevel)
{
	IEntity *pMe = GetEntity(nSlot == 0 ? GetP1Id() : m_players[nSlot].id);
	CXEntityProcessingCmd *pC = nSlot == 0 ? (m_pGame->m_pClient ? &m_pGame->m_pClient->m_PlayerProcessingCmd : 0) : &m_players[nSlot].cmd;
	if (!pMe || !pC)
		return;
	Vec3 vEye = pMe->GetPos() + Vec3(0, 0, 1.6f);
	RouteEye(nSlot, vEye);
	Vec3 v = vAt - vEye;
	if (v.x * v.x + v.y * v.y < 0.0025f)
		return;
	float fPitch = bLevel ? 0.0f : -RAD2DEG(atan2f(v.z, sqrtf(v.x * v.x + v.y * v.y)));
	Vec3 vAng(fPitch < -75.0f ? -75.0f : (fPitch > 75.0f ? 75.0f : fPitch), 0, RAD2DEG(atan2f(v.x, -v.y)));
	pC->SetDeltaAngles(vAng);
	if (m_players[nSlot].bRemote)
		CoopNetTestLook(nSlot, vAng);       // (their view is on another PC)
}

// A free place near vAt with nothing between, for a short warp: from there they walk.
bool CCoopManager::RouteSpot(IEntity *pMe, const Vec3 &vAt, float fMin, Vec3 &vOut)
{
	static const float s_d[] = { 4.0f, 3.0f, 2.2f, 1.5f, 1.1f, 0 };
	IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	if (!pW || !pMe)
		return false;
	s_walk.solid.clear();
	s_walk.vBox = Vec3(0, 0, 0);
	for (int x = -1; x <= 1; x++)
		for (int y = -1; y <= 1; y++)
			RouteSolid(vAt + Vec3(x * 4.0f, y * 4.0f, 0));
	for (int i = 0; s_d[i] > 0; i++)
	{
		if (s_d[i] < fMin)
			break;
		for (int k = 0; k < 16; k++)
		{
			float a = k * gf_PI / 8.0f;
			Vec3 v = vAt + Vec3(cosf(a) * s_d[i], sinf(a) * s_d[i], 0);
			float z;
			if (!WayFloor(pW, v, 0.6f, 2.4f, pMe->GetPhysics(), z))
				continue;
			v.z = z;
			// all the way to it, on foot
			Vec3 vCur = v;
			int nParts = (int)(s_d[i] / kCell);
			bool bOk = true;
			for (int n = 1; n <= nParts && bOk; n++)
			{
				Vec3 vNext = v + Vec3(vAt.x - v.x, vAt.y - v.y, 0) * ((float)n / (float)(nParts + 1));
				int nWay = WayStep(pW, p3D, vCur, vNext, pMe->GetPhysics());
				if (nWay == 0 || nWay == 2)
					bOk = false;
				vCur = vNext;
			}
			if (!bOk || !WayAtGoal(pW, vCur, vAt, kCell * 2.0f, pMe->GetPhysics()) || BodyBlockedAt(v, pMe, pMe) || InBadZone(v))
				continue;
			vOut = v;
			return true;
		}
	}
	// nothing around it: the place itself (a respawn point of the level, a ledge)
	float zAt;
	if (WayFloor(pW, vAt, 0.6f, 2.4f, pMe->GetPhysics(), zAt) && !InBadZone(vAt))
	{
		vOut = Vec3(vAt.x, vAt.y, zAt);
		return true;
	}
	return false;
}

//--------------------------------------------------------------------
// Reading the steps.
//--------------------------------------------------------------------
static string RouteLower(const char *sz)
{
	string s = sz ? sz : "";
	for (size_t i = 0; i < s.size(); i++)
		s[i] = (char)tolower((unsigned char)s[i]);
	return s;
}

static bool RouteParse(const char *szLine, SRouteStep &st, string &szBad)
{
	st = SRouteStep();
	std::vector<string> tok;
	const char *p = szLine;
	while (*p)
	{
		while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
		if (!*p || *p == '#')
			break;
		string s;
		bool bQuote = false;
		for (; *p && (bQuote || (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')); p++)
		{
			if (*p == '"')
				bQuote = !bQuote;
			else
				s += *p;
		}
		tok.push_back(s);
	}
	if (tok.empty())
	{
		szBad = "";
		return false;
	}
	for (size_t i = 0; i < tok.size(); i++)
		st.szLine += (i ? " " : "") + tok[i];
	st.nKind = -1;
	for (int k = 0; s_kindName[k]; k++)
		if (stricmp(tok[0].c_str(), s_kindName[k]) == 0)
			st.nKind = k;
	if (st.nKind < 0)
	{
		szBad = "unknown step '" + tok[0] + "'";
		return false;
	}
	size_t i = 1;
	if (st.nKind != RS_WAIT && st.nKind != RS_EVENT)
	{
		if (i >= tok.size())
		{
			szBad = "no player";
			return false;
		}
		if (stricmp(tok[i].c_str(), "all") == 0)
			st.nPlayer = -1;
		else
		{
			const char *q = tok[i].c_str();
			if (*q == 'P' || *q == 'p') q++;
			st.nPlayer = atoi(q) - 1;
			if (st.nPlayer < 0 || st.nPlayer >= COOP_MAX_PLAYERS)
			{
				szBad = "no player '" + tok[i] + "'";
				return false;
			}
		}
		i++;
	}
	std::vector<string> plain;
	for (; i < tok.size(); i++)
	{
		const string &s = tok[i];
		if (strnicmp(s.c_str(), "t=", 2) == 0) st.fTime = (float)atof(s.c_str() + 2);
		else if (strnicmp(s.c_str(), "r=", 2) == 0) st.fR = (float)atof(s.c_str() + 2);
		else if (strnicmp(s.c_str(), "hold=", 5) == 0) st.fHold = (float)atof(s.c_str() + 5);
		else if (strnicmp(s.c_str(), "see=", 4) == 0) st.szSee = s.substr(4);
		else if (strnicmp(s.c_str(), "else=", 5) == 0) st.szElse = s.substr(5);
		else if (strnicmp(s.c_str(), "with=", 5) == 0) st.szWith = s.substr(5);
		else if (stricmp(s.c_str(), "opt") == 0) st.bOpt = true;
		else plain.push_back(s);
	}
	size_t n = 0;
	if (st.nKind == RS_WAIT)
	{
		int nWho = 0;
		if (plain.size() >= 2 && sscanf(plain[0].c_str(), "P%d", &nWho) == 1 && nWho >= 1 && nWho <= COOP_MAX_PLAYERS)
		{
			st.nPlayer = nWho - 1;
			st.szTarget = plain[1];
			plain.erase(plain.begin(), plain.begin() + 2);
		}
		st.fWait = plain.empty() ? 0.0f : (float)atof(plain[0].c_str());
		if (st.fWait <= 0 && st.szSee.empty())
		{
			szBad = "wait for what?";
			return false;
		}
		return true;
	}
	if (st.nKind == RS_EVENT)
	{
		for (; n < plain.size(); n++)
			st.szTarget += (n ? " " : "") + plain[n];
		szBad = "no event";
		return !st.szTarget.empty();
	}
	if (st.nKind == RS_TEAM)
		return st.nPlayer >= 0;
	float x, y, z;
	if (plain.size() >= 3 && sscanf(plain[0].c_str(), "%f", &x) == 1 && sscanf(plain[1].c_str(), "%f", &y) == 1 && sscanf(plain[2].c_str(), "%f", &z) == 1)
	{
		st.vPos = Vec3(x, y, z);
		n = 3;
	}
	else if (!plain.empty())
	{
		st.szTarget = plain[0];
		n = 1;
	}
	else
	{
		szBad = "no target";
		return false;
	}
	if (st.nKind == RS_DRIVE)
	{
		if (st.szTarget.empty() || plain.size() < n + 3)
		{
			szBad = "drive needs a vehicle's name and x y z";
			return false;
		}
		st.vTo = Vec3((float)atof(plain[n].c_str()), (float)atof(plain[n + 1].c_str()), (float)atof(plain[n + 2].c_str()));
	}
	if (st.nPlayer < 0 && st.nKind != RS_WARP)
	{
		szBad = "ALL only with warp";
		return false;
	}
	return true;
}

// The steps of a level: the text file in the game folder first, then the built-in ones.
static bool RouteRead(const string &szLevel, std::vector<SRouteStep> &out)
{
	out.clear();
	string szText, szFrom;
	string szFile = "coop_route_" + RouteLower(szLevel.c_str()) + ".txt";
	FILE *f = fopen(szFile.c_str(), "rb");
	if (f)
	{
		char buf[1024];
		size_t n;
		while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
			szText.append(buf, n);
		fclose(f);
		szFrom = szFile;
	}
	else
		for (int i = 0; s_routes[i].szLevel; i++)
			if (stricmp(s_routes[i].szLevel, szLevel.c_str()) == 0)
			{
				szText = s_routes[i].szSteps;
				szFrom = "the built-in steps";
			}
	size_t nPos = 0;
	int nLine = 0;
	while (nPos < szText.size())
	{
		size_t nEnd = szText.find('\n', nPos);
		if (nEnd == string::npos)
			nEnd = szText.size();
		string szLine = szText.substr(nPos, nEnd - nPos), szBad;
		nPos = nEnd + 1;
		nLine++;
		SRouteStep st;
		if (RouteParse(szLine.c_str(), st, szBad))
			out.push_back(st);
		else if (!szBad.empty())
			CoopTrack("ROUTE %s: line %d of %s left out: %s", szLevel.c_str(), nLine, szFrom.c_str(), szBad.c_str());
	}
	if (!out.empty())
		CoopTrack("ROUTE %s: %d steps from %s", szLevel.c_str(), (int)out.size(), szFrom.c_str());
	return !out.empty();
}

//--------------------------------------------------------------------
// The runner.
//--------------------------------------------------------------------
void CoopRouteSeen(const char *szText)
{
	if (!s_rt.bOn || strncmp(szText, "ROUTE", 5) == 0)
		return;
	if (s_seen.size() < 4000)
		s_seen.push_back(szText);
	if (!s_rt.bReal)
		return;
	if (strncmp(szText, "RESTART from", 12) == 0)
	{
		s_real.nRestart++;
		s_real.bRestart = true;
	}
	if (strncmp(szText, "charge placed at ", 17) == 0)
	{
		const char *szCd = strstr(szText, "countdown ");
		s_real.szCharge = string(szText + 17);
		s_real.szCharge = s_real.szCharge.substr(0, s_real.szCharge.find(' '));
		s_real.fChargeAt = s_rt.fClock + (szCd ? (float)atof(szCd + 10) : 5.0f);
	}
	int n = szText[0] == 'P' ? szText[1] - '1' : -1;
	if (n < 0 || n >= COOP_MAX_PLAYERS)
		return;
	if (strncmp(szText + 2, " damage from ", 13) == 0)
	{
		string szBy = szText + 15;
		szBy = szBy.substr(0, szBy.find(": "));
		const char *szHp = strstr(szText, "health ");
		int a = 0, b = 0;
		if (szHp && sscanf(szHp, "health %d -> %d", &a, &b) == 2 && a > b)
		{
			s_real.szFrom[n] = szBy;
			if (strstr(szBy.c_str(), "(enemy)"))
			{
				s_real.nHits++;
				s_real.nHurt += a - b;
			}
		}
	}
	else if (strncmp(szText + 2, " DOWN at", 8) == 0)
	{
		s_real.nDown[n]++;
		s_real.by[s_real.szFrom[n].empty() ? string("?") : s_real.szFrom[n]]++;
	}
	else if (strncmp(szText + 2, " BACK UP (revived", 17) == 0)
		s_real.nRevived++;
	else if (strncmp(szText + 2, " BLED OUT", 9) == 0)
		s_real.nBled++;
	else if (strncmp(szText + 2, " is back (respawn", 17) == 0)
		s_real.nRespawn++;
}

// The triggers that went off during the step, for its result line.
static string RouteFired()
{
	string sz;
	int n = 0;
	for (size_t i = 0; i < s_seen.size() && n < 4; i++)
		if (strncmp(s_seen[i].c_str(), "trigger ", 8) == 0 && !strstr(s_seen[i].c_str(), "switched off"))
		{
			sz += (n++ ? ", " : "fired: ") + s_seen[i].substr(8);
		}
	return sz;
}

static bool RouteSaw(const string &szSee, size_t nFrom)
{
	for (size_t i = nFrom; i < s_seen.size(); i++)
		if (strstr(s_seen[i].c_str(), szSee.c_str()) && !strstr(s_seen[i].c_str(), "switched off"))
			return true;
	return false;
}

static bool RouteSawTrigger(const char *szBy, size_t nFrom)
{
	for (size_t i = nFrom; i < s_seen.size(); i++)
		if (strncmp(s_seen[i].c_str(), "trigger ", 8) == 0 && strstr(s_seen[i].c_str(), szBy) && !strstr(s_seen[i].c_str(), "switched off"))
			return true;
	return false;
}

static void RouteFileLine(const char *sz)
{
	FILE *f = fopen("coop_route_results.txt", "at");
	if (!f)
		return;
	SYSTEMTIME t;
	GetLocalTime(&t);
	fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d %s\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, sz);
	fclose(f);
}

static string RouteLevelName(IScriptSystem *pSS)
{
	const char *sz = 0;
	if (!pSS || !pSS->GetGlobalValue("g_LevelName", sz) || !sz)
		return "";
	return RouteLower(sz);
}

void CCoopManager::RouteStop(const char *szWhy)
{
	if (!s_rt.bOn)
		return;
	s_rt.bOn = false;
	s_walk.bOn = false;
	if (s_rt.bReal && !s_rt.szLevel.empty())
		RouteRealSum("stopped before its end");
	if (s_rt.bWhole)
	{
		char sz[300];
		_snprintf(sz, sizeof(sz), "ROUTE: DONE (%s) - all levels: %d PASS, %d FAIL, %d FORCED, %d SKIPPED, %.0f s", szWhy,
			s_rt.nAll[0], s_rt.nAll[1], s_rt.nAll[2], s_rt.nAll[3], CoopSeconds() - s_rt.fRealStart);
		sz[sizeof(sz) - 1] = 0;
		CoopTrack("%s", sz);
		RouteFileLine(sz);
	}
	if (s_rt.bCheats)
	{
		if (coop_god)
			coop_god->Set(s_rt.nGod);
		if (coop_test_ammo)
			coop_test_ammo->Set(s_rt.nAmmo);
		if (s_rt.bReal && coop_enemy_health)
			coop_enemy_health->Set(s_rt.nEnemy);
		CoopTrack("ROUTE: god mode %d and endless ammo %d, as before the run", s_rt.nGod, s_rt.nAmmo);
	}
	s_seen.clear();
}

// God mode and endless ammo for the whole run, damage as in a real game. Set again
// every frame: each time coop_settings.cfg is read (a test line added, a new level)
// its 0 came back, and the players shot their guns empty (River on build 222).
void CCoopManager::RouteCheats()
{
	if (s_rt.bReal)
	{
		// (god mode only where the players died at the same checkpoint again and again)
		int nGod = s_real.bHelp ? 1 : 0;
		if (coop_god && coop_god->GetIVal() != nGod)
			coop_god->Set(nGod);
		if (coop_test_ammo && coop_test_ammo->GetIVal())
			coop_test_ammo->Set(0);
		if (coop_test_cheats && coop_test_cheats->GetIVal())
			coop_test_cheats->Set(0);
		if (coop_test_damage && coop_test_damage->GetFVal() != 1.0f)
			coop_test_damage->Set(1);
		if (coop_enemy_health && coop_enemy_health->GetIVal())
			coop_enemy_health->Set(0);
		return;
	}
	if (coop_god && !coop_god->GetIVal())
		coop_god->Set(1);
	if (coop_test_ammo && !coop_test_ammo->GetIVal())
		coop_test_ammo->Set(1);
}

// coop_selftest=route, route:LEVEL, route:LEVEL:STEP, route:one (this level only), route:stop;
// with :one (only that level) and :real (no god mode, normal ammo) after it, as in route:fort:one:real
void CCoopManager::RouteStart(const char *szArg)
{
	string szLevel = szArg ? szArg : "";
	size_t nTag = szLevel.find('#');       // ("route:boat #2": the tag only makes the line new)
	if (nTag != string::npos)
		szLevel = szLevel.substr(0, nTag);
	while (!szLevel.empty() && szLevel[szLevel.length() - 1] == ' ')
		szLevel = szLevel.substr(0, szLevel.length() - 1);
	if (stricmp(szLevel.c_str(), "stop") == 0)
	{
		RouteStop("stopped by a test line");
		return;
	}
	RouteStop("another run started");
	s_rt = SRouteRun();
	s_rt.bOn = s_rt.bWhole = s_rt.bChain = true;
	string szParts = szLevel;
	szLevel = "";
	while (!szParts.empty())
	{
		size_t nCol = szParts.find(':');
		string szPart = nCol == string::npos ? szParts : szParts.substr(0, nCol);
		szParts = nCol == string::npos ? string("") : szParts.substr(nCol + 1);
		if (stricmp(szPart.c_str(), "one") == 0)
			s_rt.bChain = false;
		else if (stricmp(szPart.c_str(), "real") == 0)
			s_rt.bReal = true;
		else if (!szPart.empty() && isdigit((unsigned char)szPart.c_str()[0]))
			s_rt.nFirst = max(0, atoi(szPart.c_str()) - 1);
		else
			szLevel = szPart;
	}
	s_real = SRealRun();
	s_rt.szWant = RouteLower(szLevel.c_str());
	s_rt.nLevel = -1;
	s_rt.fLast = s_rt.fRealStart = CoopSeconds();
	s_seen.clear();
	s_rt.nGod = coop_god ? coop_god->GetIVal() : 0;
	s_rt.nAmmo = coop_test_ammo ? coop_test_ammo->GetIVal() : 0;
	s_rt.nEnemy = coop_enemy_health ? coop_enemy_health->GetIVal() : 0;
	s_rt.bCheats = true;
	RouteCheats();
	CoopTrack("ROUTE: started%s%s, %s, %d player(s)", szLevel.empty() ? "" : " with ", szLevel.c_str(),
		s_rt.bReal ? "REAL CONDITIONS: no god mode, normal ammo, enemy health 100%" : "god mode and endless ammo on", GetPlayerCount());
	if (s_rt.bReal)
		CoopTrack("ROUTE: bled out = %s", coop_death_restart->GetIVal() ? "everybody back to the checkpoint" : "back with the team after the wait");
}

// coop_event=walk:N TARGET, do:N KIND TARGET: one step by hand
void CCoopManager::RouteOne(const char *szLine)
{
	SRouteStep st;
	string szBad;
	if (!RouteParse(szLine, st, szBad))
	{
		CoopTrack("ROUTE step '%s': %s", szLine, szBad.empty() ? "empty" : szBad.c_str());
		return;
	}
	if (s_rt.bOn && !s_rt.bWhole)
	{
		s_rt.steps.push_back(st);     // after the ones before it
		return;
	}
	RouteStop("a single step started");
	s_rt = SRouteRun();
	s_rt.bOn = true;
	s_rt.bBegun = true;
	s_rt.nLevel = m_nLevelCounter;
	s_rt.fLast = s_rt.fRealStart = CoopSeconds();
	s_rt.steps.push_back(st);
	s_seen.clear();
}

void CCoopManager::RouteResult(int nRes, const string &szNote)
{
	if (s_rt.nStep >= (int)s_rt.steps.size())
		return;
	const SRouteStep &st = s_rt.steps[s_rt.nStep];
	if (s_rt.bReal && st.nKind != RS_WAIT && s_rt.fClock - s_rt.fStepAt > s_real.fStepMax)
	{
		s_real.fStepMax = s_rt.fClock - s_rt.fStepAt;
		s_real.nStepMax = s_rt.nStep;
	}
	if (nRes == RES_FAIL && st.bOpt)
		nRes = RES_SKIPPED;
	s_rt.nCount[nRes]++;
	s_rt.nAll[nRes]++;
	string szAll = s_rt.szNote;
	if (!szNote.empty())
		szAll += (szAll.empty() ? "" : "; ") + szNote;
	string szFired = RouteFired();
	if (!szFired.empty())
		szAll += (szAll.empty() ? "" : "; ") + szFired;
	char sz[600];
	_snprintf(sz, sizeof(sz), "ROUTE %s %d/%d [%s]: %s after %.0f s%s%s", s_rt.szLevel.empty() ? "step" : s_rt.szLevel.c_str(), s_rt.nStep + 1, (int)s_rt.steps.size(),
		st.szLine.c_str(), s_resName[nRes], s_rt.fClock - s_rt.fStepAt, szAll.empty() ? "" : " - ", szAll.c_str());
	sz[sizeof(sz) - 1] = 0;
	CoopTrack("%s", sz);
	if (s_rt.bWhole)
		RouteFileLine(sz);
	s_walk.bOn = false;
	s_rt.nReloads = 0;
	s_rt.szNote = "";
	s_seen.clear();
	s_rt.nStep++;
	s_rt.bBegun = false;
}

void CCoopManager::RouteLevelDone(const char *szEnd)
{
	if (!s_rt.bWhole)
		return;
	char sz[300];
	_snprintf(sz, sizeof(sz), "ROUTE %s: LEVEL DONE, %s - %d PASS, %d FAIL, %d FORCED, %d SKIPPED, %.0f s of play", s_rt.szLevel.c_str(), szEnd,
		s_rt.nCount[0], s_rt.nCount[1], s_rt.nCount[2], s_rt.nCount[3], s_rt.fClock - s_rt.fLevelAt);
	sz[sizeof(sz) - 1] = 0;
	CoopTrack("%s", sz);
	RouteFileLine(sz);
	if (s_rt.bReal)
		RouteRealSum(szEnd);
	memset(s_rt.nCount, 0, sizeof(s_rt.nCount));
	s_rt.steps.clear();
	s_rt.nStep = 0;
	s_rt.nFirst = 0;
	s_rt.szLevel = "";
	s_rt.nPushed = 0;
	s_rt.bEndForced = false;
}

IEntity *CCoopManager::RouteTarget(const SRouteStep &st, Vec3 &vAt)
{
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	IEntity *pE = 0;
	if (!st.szTarget.empty())
		pE = pES->GetEntity(st.szTarget.c_str());
	else
	{
		vAt = st.vPos;
		if (st.nKind != RS_PICK)
			return 0;
		if (s_rt.idTarget)
			return pES->GetEntity(s_rt.idTarget);
		// the pickup lying there
		float fBest = 2.5f * 2.5f;
		IEntityItPtr pIt = pES->GetEntityIterator();
		IEntity *pI;
		while ((pI = pIt->Next()) != 0)
		{
			const char *szC = pI->GetEntityClassName();
			if (pI->IsGarbage() || !szC || !(strstr(szC, "ickup") || strstr(szC, "KeyCard") || strstr(szC, "Ammo") || strstr(szC, "ealth") || strstr(szC, "rmor")))
				continue;
			float d = (pI->GetPos() - vAt).len2();
			if (d < fBest)
			{
				fBest = d;
				pE = pI;
			}
		}
	}
	if (pE && pE->IsGarbage())
		pE = 0;
	if (pE)
		vAt = pE->GetPos();
	return pE;
}

// A yes or no from the level scripts about an entity.
static bool RouteAsk(CCoopManager *pMgr, CXGame *pGame, const char *szFunc, EntityId id, int nElse)
{
	char sz[200];
	_snprintf(sz, sizeof(sz), "g_CoopRoutePick = %d; if (%s) then g_CoopRoutePick = %s(%d); end", nElse, szFunc, szFunc, (int)id);
	sz[sizeof(sz) - 1] = 0;
	pMgr->RunScript(sz);
	int n = nElse;
	CoopGetNumber(pGame->GetSystem()->GetIScriptSystem(), "g_CoopRoutePick", n);
	return n != 0;
}

// A pickup: still lying there?
static bool RoutePickThere(CCoopManager *pMgr, CXGame *pGame, EntityId id)
{
	IEntity *pE = pGame->GetSystem()->GetIEntitySystem()->GetEntity(id);
	if (!pE || pE->IsGarbage() || pE->IsHidden())
		return false;
	return RouteAsk(pMgr, pGame, "Coop_RoutePickThere", id, 1);
}

// A weapon pickup: is its weapon still missing? (Slots full: only the ammo was taken.)
static bool RouteLacks(CCoopManager *pMgr, CXGame *pGame, EntityId id, EntityId idWho)
{
	char sz[160];
	_snprintf(sz, sizeof(sz), "g_CoopRoutePick = 0; if (Coop_RouteLacks) then g_CoopRoutePick = Coop_RouteLacks(%d, %d); end", (int)id, (int)idWho);
	sz[sizeof(sz) - 1] = 0;
	pMgr->RunScript(sz);
	int n = 0;
	CoopGetNumber(pGame->GetSystem()->GetIScriptSystem(), "g_CoopRoutePick", n);
	return n != 0;
}

// Does this player carry the weapon of this pickup already?
static bool RouteOwns(CCoopManager *pMgr, CXGame *pGame, EntityId id, EntityId idWho)
{
	char sz[160];
	_snprintf(sz, sizeof(sz), "g_CoopRoutePick = 0; if (Coop_RouteOwns) then g_CoopRoutePick = Coop_RouteOwns(%d, %d); end", (int)id, (int)idWho);
	sz[sizeof(sz) - 1] = 0;
	pMgr->RunScript(sz);
	int n = 0;
	CoopGetNumber(pGame->GetSystem()->GetIScriptSystem(), "g_CoopRoutePick", n);
	return n != 0;
}

// A gun this player carries that has bullets, the one in hand first (0 = none); nGuns = how many guns.
static int RouteBullets(CCoopManager *pMgr, CXGame *pGame, EntityId idWho, int &nGuns)
{
	char sz[120];
	_snprintf(sz, sizeof(sz), "g_CoopRoutePick = 0; g_CoopRouteGuns = 0; if (Coop_RouteBullets) then Coop_RouteBullets(%d); end", (int)idWho);
	sz[sizeof(sz) - 1] = 0;
	pMgr->RunScript(sz);
	int n = 0;
	nGuns = 0;
	IScriptSystem *pSS = pGame->GetSystem()->GetIScriptSystem();
	CoopGetNumber(pSS, "g_CoopRoutePick", n);
	CoopGetNumber(pSS, "g_CoopRouteGuns", nGuns);
	return n;
}

// Nothing but waits from step n on (the level may end any moment)?
static bool RouteOnlyWaits(int n)
{
	for (; n < (int)s_rt.steps.size(); n++)
		if (s_rt.steps[n].nKind != RS_WAIT)
			return false;
	return true;
}

void CCoopManager::RouteForce(const SRouteStep &st, const string &szWhy)
{
	string szEv = st.szElse;
	int nP = st.nPlayer < 0 ? 0 : st.nPlayer;
	char sz[300];
	if (szEv.empty() && !st.szTarget.empty() && (st.nKind == RS_WALK || st.nKind == RS_USE || st.nKind == RS_END))
	{
		IEntity *pE = m_pGame->GetSystem()->GetIEntitySystem()->GetEntity(st.szTarget.c_str());
		const char *szC = pE ? pE->GetEntityClassName() : 0;
		if (szC && strstr(szC, "Trigger"))
		{
			_snprintf(sz, sizeof(sz), "%s %s@%d", st.szTarget.c_str(), strstr(szC, "KeyTrigger") ? "Unlocked" : "Enter", nP + 1);
			szEv = sz;
		}
	}
	if (szEv.empty() && st.nKind == RS_KILL)
	{
		_snprintf(sz, sizeof(sz), "%s kill@%d", st.szTarget.c_str(), nP + 1);
		szEv = sz;
	}
	if (szEv.empty() && st.nKind == RS_END)
		szEv = "real";       // the level's own ending, by hand
	if ((st.nKind == RS_END || (!szEv.empty() && RouteOnlyWaits(s_rt.nStep + 1))) && !st.bOpt)
		s_rt.bEndForced = true;
	if (st.bOpt || (szEv.empty() && !(st.nKind == RS_PICK && s_rt.idTarget)))
	{
		RouteResult(RES_FAIL, szWhy);
		return;
	}
	if (szEv.empty())
	{
		_snprintf(sz, sizeof(sz), "if (Coop_RoutePick) then Coop_RoutePick(%d, %d); end", (int)s_rt.idTarget, (int)(nP == 0 ? GetP1Id() : m_players[nP].id));
		RunScript(sz);
		RouteResult(RES_FORCED, szWhy + "; handed to them by the test");
		return;
	}
	RouteFire(szEv);
	RouteResult(RES_FORCED, szWhy + "; fired " + szEv);
}

void CCoopManager::RouteFire(const string &szEv)
{
	size_t nSp = szEv.find(' ');
	char sz[300];
	if (nSp == string::npos)
		_snprintf(sz, sizeof(sz), "if (Coop_LevelEnd) then Coop_LevelEnd(\"%s\"); end", szEv.c_str());
	else
		_snprintf(sz, sizeof(sz), "if (Coop_FireEvent) then Coop_FireEvent(\"%s\", \"%s\"); end", szEv.substr(0, nSp).c_str(), szEv.substr(nSp + 1).c_str());
	sz[sizeof(sz) - 1] = 0;
	RunScript(sz);
}

// A place on the floor from which the button's box is reached, as a player would stand
// there: in front of the console, not on top of it (Regulator's ProximityTrigger_ExplosionMain
// on 381) and not pushed against the corner beside it (ProximityKeyTrigger1 on 283, 381).
bool CCoopManager::RouteStandAt(IEntity *pMe, const Vec3 &vAt, Vec3 &vOut)
{
	IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
	const Vec3 &b = s_rt.vBox;
	if (!pW || !pMe || b.x <= 0)
		return false;
	IPhysicalEntity *pPhys = pMe->GetPhysics();
	RouteSolid(vAt);
	RouteSolid(vAt - Vec3(0, 0, 2.0f));
	// (vBox is the box less 0.2 m; Coop_AtTrigger lets a body reach 0.4 m out of it)
	float fX = b.x + 0.4f, fY = b.y + 0.4f, fBest = 1e9f;
	for (float dx = -fX; dx <= fX + 0.01f; dx += 0.25f)
		for (float dy = -fY; dy <= fY + 0.01f; dy += 0.25f)
		{
			Vec3 v = vAt + Vec3(dx, dy, 0);
			float z, zTop;
			// the floor below the top of the box, and nothing on it (a console, a shelf)
			if (!WayFloor(pW, v, b.z - 0.05f, b.z + 1.6f, pPhys, z))
				continue;
			v.z = z;
			if (WayFloor(pW, v, 1.95f, -0.3f, pPhys, zTop) || BodyBlockedAt(v, pMe, pMe) || InBadZone(v))
				continue;
			// (room for the body)
			bool bRoom = true;
			for (int k = 0; k < 8 && bRoom; k++)
			{
				Vec3 vFrom = v + Vec3(0, 0, k < 4 ? 0.7f : 1.4f);
				bRoom = WayRay(pW, vFrom, vFrom + Vec3((k & 3) == 0 ? 0.3f : ((k & 3) == 1 ? -0.3f : 0), (k & 3) == 2 ? 0.3f : ((k & 3) == 3 ? -0.3f : 0), 0), pPhys) == 0;
			}
			if (!bRoom)
				continue;
			float d = sqrtf(dx * dx + dy * dy), fScore = d;
			if (d > 0.45f)
			{
				// (one that sees it first; a button's own console may hide its middle)
				float f = (d - 0.35f) / d;
				if (WayRay(pW, v + Vec3(0, 0, 1.1f), v + Vec3(-dx * f, -dy * f, 1.1f), pPhys) == 2)
					fScore += 2.0f;
			}
			if (fScore < fBest)
			{
				fBest = fScore;
				vOut = v;
			}
		}
	return fBest < 1e8f;
}

// Near the target by a short warp, ready to walk the last part. False: no place found.
bool CCoopManager::RouteWarpNear(int nSlot, const Vec3 &vAt, const char *szWhy)
{
	IEntity *pMe = GetEntity(nSlot == 0 ? GetP1Id() : m_players[nSlot].id);
	Vec3 v;
	char sz[160];
	// (outside a trigger's box: being put into it does not set it off)
	if (!RouteSpot(pMe, vAt, min(3.9f, max(1.0f, max(s_rt.vBox.x, s_rt.vBox.y) + 0.8f)), v))
		return false;
	// (nothing free around it, only the place itself: beside the thing, not on top of it)
	Vec3 vStand;
	if (v.x == vAt.x && v.y == vAt.y && RouteStandAt(pMe, vAt, vStand))
		v = vStand;
	float fFar = pMe ? (pMe->GetPos() - vAt).Length() : 0.0f;
	_snprintf(sz, sizeof(sz), "%.2f %.2f %.2f", v.x, v.y, v.z);
	if (!WarpOne(nSlot, sz, 1))
		return false;
	_snprintf(sz, sizeof(sz), "%swarped to %.1f m from it (%s, %.0f m away)", s_rt.szNote.empty() ? "" : "; ", (v - vAt).Length(), szWhy, fFar);
	sz[sizeof(sz) - 1] = 0;
	s_rt.szNote += sz;
	return true;
}

// Shooting does nothing: a place around the enemy from which a bullet does arrive.
bool CCoopManager::RouteWarpToShoot(int nSlot, IEntity *pT, const Vec3 &vChest)
{
	static const float s_d[] = { 2.5f, 1.8f, 3.5f, 1.3f, 5.0f, 0 };
	IEntity *pMe = GetEntity(nSlot == 0 ? GetP1Id() : m_players[nSlot].id);
	IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
	if (!pMe || !pT || !pW)
		return false;
	Vec3 vAt = pT->GetPos();
	char sz[160];
	for (int i = 0; s_d[i] > 0; i++)
		for (int k = 0; k < 16; k++)
		{
			float a = k * gf_PI / 8.0f, z;
			Vec3 v = vAt + Vec3(cosf(a) * s_d[i], sinf(a) * s_d[i], 0);
			if (!WayFloor(pW, v, 0.6f, 2.4f, pMe->GetPhysics(), z))
				continue;
			v.z = z;
			if (InBadZone(v) || BodyBlockedAt(v, pMe, pMe) || !CoopWayBullet(pW, v + Vec3(0, 0, 1.6f), vChest, pMe->GetPhysics(), pT, 0, 0))
				continue;
			_snprintf(sz, sizeof(sz), "%.2f %.2f %.2f", v.x, v.y, v.z);
			if (!WarpOne(nSlot, sz, 1))
				continue;
			_snprintf(sz, sizeof(sz), "%swarped to %.1f m from it (shots did not arrive)", s_rt.szNote.empty() ? "" : "; ", s_d[i]);
			s_rt.szNote += sz;
			return true;
		}
	return false;
}

void CCoopManager::RoutePhase(int n)
{
	s_rt.nPhase = n;
	s_rt.fPhaseAt = s_rt.fClock;
}

// Player st.nPlayer keeps close to st.szTarget, who walks by themselves.
void CCoopManager::RouteStay(const SRouteStep &st)
{
	int n = m_players[st.nPlayer].bActive ? st.nPlayer : 0;
	CPlayer *pMe = GetPlayer(n == 0 ? GetP1Id() : m_players[n].id);
	Vec3 vAt(0, 0, 0);
	IEntity *pT = RouteTarget(st, vAt);
	CPlayer *pHer = pT ? GetPlayer(pT->GetId()) : 0;
	if (!pMe || !pMe->GetEntity() || !pT || !pHer || !pHer->IsAlive())
		return;
	if (m_players[n].bDowned && s_rt.bReal)
		return;      // (out until they come back: nobody walks with her meanwhile)
	if (m_players[n].bDowned)
	{
		if (s_rt.fClock - s_rt.fPhaseAt > 2.0f)
		{
			ReviveSlot(n, pMe, "route");
			RoutePhase(0);
		}
		return;
	}
	if ((s_rt.fClock > s_rt.fGuardAt + 1.0f || s_rt.fClock < s_rt.fGuardAt) && (!s_rt.bReal || s_real.bHelp))
	{
		s_rt.fGuardAt = s_rt.fClock;
		char sz[120];
		_snprintf(sz, sizeof(sz), "if (Coop_RouteGuard) then Coop_RouteGuard(%d, %d); end", (int)pT->GetId(), n + 1);
		RunScript(sz);
	}
	// (she drives: wait until she is out)
	if (pHer->m_pVehicle)
	{
		s_walk.bOn = false;
		RoutePhase(0);
		return;
	}
	float fIn = s_rt.fClock - s_rt.fPhaseAt;
	float fD = (pMe->GetEntity()->GetPos() - vAt).Length();
	if (s_rt.nPhase == 1)
	{
		int nW = RouteWalkTick(n);
		if (nW == 2)
		{
			if (fD > 6.0f)
				RouteBesideEnt(n, pT);
			RoutePhase(0);
		}
		else if (nW == 1 || fIn > 5.0f)     // (she walks on: a new way every 5 s)
		{
			s_walk.bOn = false;
			RoutePhase(0);
		}
		return;
	}
	if (fD > 3.0f && fIn > 0.7f)
	{
		if (fD > 30.0f || pMe->m_pVehicle || m_players[n].idRide)
		{
			RouteBesideEnt(n, pT);
			RoutePhase(0);
			return;
		}
		RouteWalkBegin(n, vAt, 1.6f);
		RoutePhase(1);
	}
}

// One step, called every frame of play.
void CCoopManager::RouteStepTick()
{
	SRouteStep &st = s_rt.steps[s_rt.nStep];
	float fIn = 0, fNow = s_rt.fClock;
	char sz[400];
	if (!s_rt.bBegun)
	{
		s_rt.bBegun = true;
		s_rt.fStepAt = fNow;
		s_rt.fGunAt = fNow;
		s_rt.nTries = 0;
		s_rt.szNote = "";
		s_rt.bWarped = false;
		s_rt.idTarget = 0;
		s_rt.vBox = Vec3(0, 0, 0);
		s_rt.nSeenFrom = 0;
		s_seen.clear();
		RoutePhase(0);
	}
	fIn = fNow - s_rt.fPhaseAt;
	float fLimit = st.fTime > 0 ? st.fTime : (st.nKind == RS_DRIVE ? 120.0f : (st.nKind == RS_WAIT ? st.fWait + 60.0f : 75.0f));
	bool bLate = fNow - s_rt.fStepAt > fLimit;

	// Steps without a player of their own.
	if (st.nKind == RS_WAIT)
	{
		if (fNow == s_rt.fStepAt && st.szSee.length() > 16 && strnicmp(st.szSee.c_str(), "trigger ", 8) == 0)
		{
			// (it went off while the step before was still on)
			string szT = st.szSee.substr(8);
			size_t nSp = szT.find(' ');
			if (nSp != string::npos)
				szT = szT.substr(0, nSp);
			IEntity *pTr = m_pGame->GetSystem()->GetIEntitySystem()->GetEntity(szT.c_str());
			if (pTr && RouteAsk(this, m_pGame, "Coop_RouteTrigDone", pTr->GetId(), 0))
			{
				RouteResult(RES_PASS, "went off earlier");
				return;
			}
		}
		if (st.szSee.empty() ? fNow - s_rt.fStepAt >= st.fWait : RouteSaw(st.szSee, 0))
			RouteResult(RES_PASS, "");
		else if (!st.szSee.empty() && bLate)
			RouteForce(st, "'" + st.szSee + "' did not come up");
		else if (!st.szTarget.empty())
			RouteStay(st);
		return;
	}
	if (st.nKind == RS_EVENT)
	{
		RouteFire(st.szTarget);
		RouteResult(RES_FORCED, "fired by the route");
		return;
	}
	Vec3 vAt(0, 0, 0);
	if (s_rt.bReal && st.nPlayer >= 0 && m_players[st.nPlayer].bActive && m_players[st.nPlayer].bDowned)
	{
		// (bled out, waiting to come back: another player does it)
		int nWho = -1;
		for (int i = 0; i < COOP_MAX_PLAYERS && nWho < 0; i++)
		{
			CPlayer *pI = m_players[i].bActive && !m_players[i].bDowned ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
			if (pI && pI->IsAlive())
				nWho = i;
		}
		if (nWho < 0)
			return;
		_snprintf(sz, sizeof(sz), "by P%d, P%d is out", nWho + 1, st.nPlayer + 1);
		s_rt.szNote = sz;
		st.nPlayer = nWho;
		if (s_rt.nPhase < 9)
			RoutePhase(0);
		return;
	}
	if (st.nKind == RS_WARP)
	{
		IEntity *pT = RouteTarget(st, vAt);
		if (!st.szTarget.empty() && !pT)
		{
			RouteResult(RES_FAIL, "no such entity");
			return;
		}
		if (st.nPlayer > 0 && !m_players[st.nPlayer].bActive)
		{
			// (a route for 4 played by fewer: whoever does this player's other steps goes there; on 251
			// nobody was moved and P2 had to do the next step from far away)
			while (st.nPlayer > 0 && !m_players[st.nPlayer].bActive)
				st.nPlayer--;
			_snprintf(sz, sizeof(sz), "by P%d", st.nPlayer + 1);
			s_rt.szNote = sz;
		}
		int nDone = 0;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive && (st.nPlayer < 0 || st.nPlayer == i) && !(s_rt.bReal && m_players[i].bDowned))
			{
				if (st.nPlayer < 0 && nDone > 0)
				{
					RouteBeside(i, st.nPlayer < 0 ? 0 : st.nPlayer);
					nDone++;
					continue;
				}
				_snprintf(sz, sizeof(sz), "%.2f %.2f %.2f", vAt.x, vAt.y, vAt.z);
				if (!st.szTarget.empty())
					_snprintf(sz, sizeof(sz), "%s", st.szTarget.c_str());
				if (WarpOne(i, sz, 1))
					nDone++;
			}
		RouteResult(nDone ? RES_PASS : RES_FAIL, nDone ? "" : "nobody could be moved");
		return;
	}

	int n = st.nPlayer;
	CPlayer *pMe = m_players[n].bActive ? GetPlayer(n == 0 ? GetP1Id() : m_players[n].id) : 0;
	if (!pMe && n > 0)
	{
		// (a route for 4 players played by fewer)
		int nWho = n;
		while (nWho > 0 && !m_players[nWho].bActive)
			nWho--;
		pMe = GetPlayer(nWho == 0 ? GetP1Id() : m_players[nWho].id);
		if (pMe && !m_players[n].bActive)
		{
			st.nPlayer = n = nWho;
			_snprintf(sz, sizeof(sz), "by P%d", nWho + 1);
			s_rt.szNote = sz;
		}
	}
	if (!pMe || !pMe->GetEntity())
	{
		if (bLate)
			RouteResult(RES_FAIL, "player not there");
		return;
	}
	IEntity *pEnt = pMe->GetEntity();
	if (m_players[n].bDowned)
	{
		if (!pMe->IsAlive() || fIn > 2.0f)
			ReviveSlot(n, pMe, "route");
		return;
	}
	if (st.nKind == RS_TEAM)
	{
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (i != n && m_players[i].bActive && !(s_rt.bReal && m_players[i].bDowned))
				RouteBeside(i, n);
		RouteResult(RES_PASS, "");
		return;
	}

	IEntity *pT = RouteTarget(st, vAt);
	const char *szC = pT ? pT->GetEntityClassName() : 0;
	bool bTrig = szC && strstr(szC, "Trigger") != 0;
	if (s_rt.nPhase == 0 && s_rt.idTarget == 0)
	{
		if (!pT && (!st.szTarget.empty() || st.nKind == RS_PICK))
		{
			if (bLate || fIn > 8.0f)   // (a body or an item may only just appear)
				RouteForce(st, st.nKind == RS_KILL ? "no such entity (dead and gone already?)" : "no such entity there");
			return;
		}
		if (pT)
			s_rt.idTarget = pT->GetId();
		if (bTrig && strstr(szC, "Proximity") && st.fR <= 0)
		{
			_snprintf(sz, sizeof(sz), "if (Coop_RouteBox) then Coop_RouteBox(%d); end", (int)s_rt.idTarget);
			s_fRouteBox[0] = s_fRouteBox[1] = s_fRouteBox[2] = 0;
			RunScript(sz);
			IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
			if (CoopGetNumber(pSS, "g_CoopRouteBX", s_fRouteBox[0]) && CoopGetNumber(pSS, "g_CoopRouteBY", s_fRouteBox[1]) && CoopGetNumber(pSS, "g_CoopRouteBZ", s_fRouteBox[2]) && s_fRouteBox[0] > 0)
				s_rt.vBox = Vec3(max(0.35f, s_fRouteBox[0] * 0.5f - 0.2f), max(0.35f, s_fRouteBox[1] * 0.5f - 0.2f), max(0.4f, s_fRouteBox[2] * 0.5f));
		}
	}
	string szSee = st.szSee;
	if (szSee.empty() && bTrig && st.nKind != RS_END)
	{
		szSee = "trigger " + st.szTarget + (strstr(szC, "KeyTrigger") ? " unlocked" : " entered");
	}

	// (fired already, by a start inside it or on the way: a trigger that works once)
	if ((st.nKind == RS_WALK || st.nKind == RS_USE) && bTrig && s_rt.nPhase == 0 && RouteAsk(this, m_pGame, "Coop_RouteTrigDone", s_rt.idTarget, 0))
	{
		RouteResult(RES_PASS, "went off earlier");
		return;
	}

	if (st.nKind == RS_KILL)
	{
		CPlayer *pEnemy = s_rt.idTarget ? GetPlayer(s_rt.idTarget) : 0;
		if (pT && !pEnemy && (strstr(szC, "Gunship") || strstr(szC, "Chopper")))
		{
			RouteShootDown(n, pMe, st, pT, bLate);
			return;
		}
		if (pT && !pEnemy && strstr(szC, "ChainSwing"))
		{
			RouteShootChain(n, pMe, st, vAt, bLate);
			return;
		}
		if (pT && !pEnemy)
		{
			RouteForce(st, "not a person (a vehicle)");
			return;
		}
		if (pEnemy && !pEnemy->IsAlive() && s_rt.nPhase == 0)
		{
			RouteResult(RES_PASS, "was dead already");
			return;
		}
		if (!pEnemy || !pT || !pEnemy->IsAlive() || RouteSaw("KILL: " + st.szTarget + " ", 0))
		{
			RouteResult(RES_PASS, "dead");
			return;
		}
		if (bLate)
		{
			_snprintf(sz, sizeof(sz), "still alive (weapon %d in hand, clip %d, spare %d)", pMe->GetSelectedWeaponId(), (int)pMe->m_stats.ammo_in_clip, (int)pMe->m_stats.ammo);
			sz[sizeof(sz) - 1] = 0;
			RouteForce(st, sz);
			return;
		}
		// (the middle of the body: small and crouching ones are lower)
		Vec3 vLo, vHi;
		pT->GetBBox(vLo, vHi);
		float fMid = (vHi.z - vAt.z) * 0.62f;
		Vec3 vChest = vAt + Vec3(0, 0, max(0.35f, min(1.15f, fMid))), vEye = pEnt->GetPos() + Vec3(0, 0, 1.6f);
		IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
		float fD = (vChest - vEye).Length();
		bool bSight = fD < 40.0f && WayRay(pW, vEye, vChest, pEnt->GetPhysics()) == 0;
		bool bFar = bSight && fD > 8.0f && fIn > 12.0f;     // (shoots and misses: closer)
		if (bFar || (!bSight && (s_rt.nPhase == 0 || fIn > 4.0f)))
		{
			if (!RouteWarpNear(n, vAt, bFar ? "too far to hit him" : "no sight of him") && s_rt.nTries++ > 5)
			{
				RouteForce(st, "no place to shoot him from");
				return;
			}
			RoutePhase(1);
			return;
		}
		if (fIn < 0.15f || pMe->GetSelectedWeaponId() < 0)
			RouteGun(pMe);
		else if (fIn > 1.0f && pMe->m_stats.ammo_in_clip <= 0 && pMe->m_stats.ammo <= 0 && fNow - s_rt.fGunAt > 2.0f)
		{
			// (empty: the next gun, as a player would)
			s_rt.fGunAt = fNow;
			int nWas = pMe->GetSelectedWeaponId();
			RouteGun(pMe, nWas);
			CoopTrack("route: P%d's weapon %d is empty, takes %d", n + 1, nWas, pMe->GetSelectedWeaponId());
		}
		RouteFace(n, vChest, false);
		// Is it hurt at all? If not for 5 s: what the shots meet, then another place.
		int nHealth = pEnemy->m_stats.health;
		if (s_rt.idHurt != s_rt.idTarget || nHealth < s_rt.nHurt)
		{
			s_rt.idHurt = s_rt.idTarget;
			s_rt.nHurt = nHealth;
			s_rt.fHurtAt = fNow;
		}
		if (bSight && fNow - s_rt.fHurtAt > 5.0f)
		{
			char szA[400], szB[400];
			IPhysicalEntity *pPh = pEnt->GetPhysics();
			Vec3 vGun = ConvertToRadAngles(pMe->m_vEyeAngles + pMe->m_vShake), vTo = vChest - pMe->m_vEyePos;
			CoopWayBullet(pW, pMe->m_vEyePos, pMe->m_vEyePos + vGun * max(1.0f, fD), pPh, pT, szA, sizeof(szA));
			CoopWayBullet(pW, vEye, vChest, pPh, pT, szB, sizeof(szB));
			CoopTrack("route: P%d at %.1f %.1f %.1f does not hurt %s (health %d) at %.1f %.1f %.1f, %.1f m away: the gun points at %s", n + 1,
				pEnt->GetPos().x, pEnt->GetPos().y, pEnt->GetPos().z, pT->GetName(), nHealth, vAt.x, vAt.y, vAt.z, fD, szA);
			CoopTrack("route: P%d: straight to its body is %s; box %.1f %.1f %.1f to %.1f %.1f %.1f, weapon %d, clip %d", n + 1, szB,
				vLo.x, vLo.y, vLo.z, vHi.x, vHi.y, vHi.z, (int)pMe->GetSelectedWeaponId(), (int)pMe->m_stats.ammo_in_clip);
			CoopTrack("route: P%d: eye %.1f %.1f %.1f, looks pitch %.1f yaw %.1f, needs pitch %.1f yaw %.1f, shake %.1f %.1f, stance %d, angle limits %d%s", n + 1,
				pMe->m_vEyePos.x, pMe->m_vEyePos.y, pMe->m_vEyePos.z, pMe->m_vEyeAngles.x, CoopAngle180(pMe->m_vEyeAngles.z),
				-RAD2DEG(atan2f(vTo.z, sqrtf(vTo.x * vTo.x + vTo.y * vTo.y))), RAD2DEG(atan2f(vTo.x, -vTo.y)),
				pMe->m_vShake.x, pMe->m_vShake.z, (int)pMe->m_CurStance, (int)pMe->IsAngleLimitVOn(), pMe->IsSwimming() ? ", SWIMMING (cannot fire)" : "");
			s_rt.fHurtAt = fNow;
			if (RouteWarpToShoot(n, pT, vChest))
			{
				RoutePhase(1);
				return;
			}
			CoopTrack("route: no place around %s from which a shot arrives", pT->GetName());
		}
		// bursts, so one-shot weapons fire again too
		float st4[4] = { 0, 0, 0, 0 };
		if (s_rt.bReal && pMe->m_stats.ammo_in_clip <= 0 && pMe->m_stats.ammo > 0)
		{
			if (fNow - s_real.man[n].fReloadAt > 3.0f)
			{
				s_real.man[n].fReloadAt = fNow;
				RoutePad(n, PadBind(n, COOP_ACT_RELOAD), 0.15f, st4);
			}
		}
		else if (bSight && fmodf(fNow, 0.5f) < 0.35f)
			RoutePad(n, PadBind(n, COOP_ACT_FIRE), 0.1f, st4);
		if (s_rt.nPhase == 0)
			RoutePhase(1);
		return;
	}

	if (st.nKind == RS_DRIVE)
	{
		RouteDrive(n, pMe, st, pT, bLate);
		return;
	}

	// walk, use, pick, end: there first.
	if (st.nKind == RS_PICK && s_rt.idTarget && s_rt.nPhase > 0 && !RoutePickThere(this, m_pGame, s_rt.idTarget)
		&& (s_rt.nTries >= 5 || !RouteLacks(this, m_pGame, s_rt.idTarget, pEnt->GetId())))
	{
		RouteResult(RES_PASS, "taken");
		return;
	}
	if (st.nKind != RS_END && !szSee.empty() && s_rt.nPhase > 0 && RouteSaw(szSee, 0))
	{
		RouteResult(RES_PASS, "");
		return;
	}
	if (bLate && s_rt.nPhase != 9)
	{
		RouteForce(st, s_walk.szWhy.empty() ? "time is up" : s_walk.szWhy);
		return;
	}
	if ((s_rt.nPhase == 2 || s_rt.nPhase == 3 || s_rt.nPhase == 5) && (pEnt->GetPos() - s_rt.vGoal).Length() > 45.0f)
	{
		// (a cutscene or the rescue took them away on the way there, Steam and Control on 251)
		CoopTrack("route: P%d was taken %.0f m away from it, from the start again", n + 1, (pEnt->GetPos() - s_rt.vGoal).Length());
		RoutePhase(0);
		return;
	}
	float fR = st.fR > 0 ? st.fR : (st.nKind == RS_USE ? 0.55f : (st.nKind == RS_PICK ? 0.45f : 0.6f));
	switch (s_rt.nPhase)
	{
	case 0:
	{
		if (s_rt.vBox.z > 1.0f)
		{
			// (a high box: its middle is far above the floor)
			float z;
			RouteSolid(vAt);
			if (WayFloor(m_pGame->GetSystem()->GetIPhysicalWorld(), vAt, 0.6f, s_rt.vBox.z + 1.0f, pEnt->GetPhysics(), z))
				vAt.z = z;
		}
		else if (st.nKind == RS_WALK || st.nKind == RS_END)
		{
			// (a marker hanging in the air: the floor below it)
			float z;
			IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
			for (int i = 0; i < 4; i++)
				RouteSolid(vAt - Vec3(0, 0, i * 4.0f));
			if (!WayFloor(pW, vAt, 0.6f, 2.0f, pEnt->GetPhysics(), z) && WayFloor(pW, vAt, 0.6f, 12.0f, pEnt->GetPhysics(), z))
			{
				CoopTrack("route: the place is %.1f m above the floor, going to the floor below it", vAt.z - z);
				vAt.z = z;
			}
		}
		s_rt.vGoal = vAt;
		if (st.nKind == RS_PICK && !RoutePickThere(this, m_pGame, s_rt.idTarget))
		{
			if (fIn > 1.0f && s_rt.idTarget && RouteOwns(this, m_pGame, s_rt.idTarget, pEnt->GetId()))
				RouteResult(RES_SKIPPED, "they carry this weapon already (walked over it on the way, Boat's launcher on 251 and 280)");
			else if (fIn > 6.0f)
				RouteResult(RES_FAIL, "not there to take (taken already, or the level has not brought it yet)");
			return;
		}
		bool bSeat = pMe->m_pVehicle || m_players[n].idRide;
		LeaveMountedGun(n, pMe, "route");
		if (bSeat || (pEnt->GetPos() - vAt).Length() > 32.0f)
		{
			s_rt.bWarped = true;
			if (!RouteWarpNear(n, vAt, bSeat ? "was in a vehicle" : "far"))
			{
				RouteForce(st, "no free place near it");
				return;
			}
			RoutePhase(1);
			return;
		}
		RouteWalkBegin(n, vAt, fR);
		RoutePhase(2);
		break;
	}
	case 1:        // just warped: on the ground first
		if (fIn > 0.7f)
		{
			RouteWalkBegin(n, s_rt.vGoal, fR);
			RoutePhase(2);
		}
		break;
	case 2:
	{
		int nW = RouteWalkTick(n);
		if (nW == 1)
		{
			if (st.nKind == RS_WALK && szSee.empty())
			{
				RouteResult(RES_PASS, "arrived");
				return;
			}
			RoutePhase(st.nKind == RS_USE ? 3 : 4);
		}
		else if (nW == 2)
		{
			if (!s_rt.szNote.empty())
				s_rt.szNote += "; ";
			s_rt.szNote += s_walk.szWhy;
			if (s_rt.bWarped || !RouteWarpNear(n, s_rt.vGoal, "no way"))
			{
				// straight at it, for what the search cannot see (a narrow gap, a step)
				RoutePhase(5);
				return;
			}
			s_rt.bWarped = true;
			RoutePhase(1);
		}
		break;
	}
	case 3:        // use: look at it, press, wait for it
		RouteFace(n, s_rt.vGoal, false);
		if (fIn > 0.35f)
		{
			float st4[4] = { 0, 0, 0, 0 };
			s_rt.nSeenFrom = s_seen.size();
			RoutePad(n, PadBind(n, COOP_ACT_USE), st.fHold > 0 ? st.fHold : 0.2f, st4);
			RoutePhase(4);
		}
		break;
	case 4:
	{
		float fWait = (st.nKind == RS_USE ? 1.6f + st.fHold : (st.nKind == RS_END ? 12.0f : 2.0f));
		if (fIn < fWait)
		{
			if (st.nKind == RS_USE && st.fHold > 0 && fIn < st.fHold)
				RouteFace(n, s_rt.vGoal, false);
			break;
		}
		if (st.nKind == RS_USE && szSee.empty())
		{
			// nothing to check it by: the trigger that answered
			char szP[40];
			_snprintf(szP, sizeof(szP), " by P%d", n + 1);
			if (RouteSawTrigger(szP, s_rt.nSeenFrom))
			{
				RouteResult(RES_PASS, "a trigger answered");
				return;
			}
		}
		if (st.nKind == RS_PICK && s_rt.idTarget && RouteOwns(this, m_pGame, s_rt.idTarget, pEnt->GetId()))
		{
			// (it stays lying for the others when they have one and their pockets are full, Boat b251)
			RouteResult(RES_PASS, "has one already, only its ammo could be taken");
			return;
		}
		if (st.nKind == RS_PICK && s_rt.nTries == 0 && strncmp(szC ? szC : "", "Pickup", 6) == 0 && pMe->CountAvaliableWeapons() >= 4)
		{
			// a weapon with the slots full: swapped by holding the weapon button
			float st4[4] = { 0, 0, 0, 0 };
			s_rt.nTries++;
			s_rt.szNote += s_rt.szNote.empty() ? "swapped" : "; swapped";
			RoutePad(n, PadBind(n, COOP_ACT_WEAPON), 1.0f, st4);
			RoutePhase(4);
			break;
		}
		if (++s_rt.nTries >= 5)
		{
			if (st.nKind == RS_USE)
			{
				// where they stand and who is in the way (a teammate on a small trigger)
				Vec3 vMe = pMe->GetEntity()->GetPos();
				CoopTrack("route: P%d presses at %.1f %.1f %.1f, the place is %.1f %.1f %.1f", n + 1, vMe.x, vMe.y, vMe.z, s_rt.vGoal.x, s_rt.vGoal.y, s_rt.vGoal.z);
				for (int k = 0; k < COOP_MAX_PLAYERS; k++)
				{
					CPlayer *pMate = k != n ? GetPlayer(k == 0 ? GetP1Id() : m_players[k].id) : 0;
					if (pMate && m_players[k].bActive && (pMate->GetEntity()->GetPos() - vMe).Length() < 1.5f)
						CoopTrack("route:   P%d stands %.1f m beside them", k + 1, (pMate->GetEntity()->GetPos() - vMe).Length());
				}
			}
			if (st.nKind == RS_END)
			{
				// (the tries also run out for one who never got there, Research b246)
				Vec3 vMe = pMe->GetEntity()->GetPos();
				float fOff = (vMe - s_rt.vGoal).Length();
				CoopTrack("route: P%d ends at %.1f %.1f %.1f, the place is %.1f %.1f %.1f (%.1f m)", n + 1, vMe.x, vMe.y, vMe.z, s_rt.vGoal.x, s_rt.vGoal.y, s_rt.vGoal.z, fOff);
				if (fOff > 2.0f)
				{
					char szOff[64];
					_snprintf(szOff, sizeof(szOff), "never got to it (%.1f m away)", fOff);
					RouteForce(st, szOff);
					return;
				}
			}
			RouteForce(st, st.nKind == RS_PICK ? "on it, but it is not taken" : (st.nKind == RS_END ? "in it, but no level change" : "there, but nothing answered"));
			return;
		}
		if (st.nKind == RS_USE && s_rt.nTries == 2)
		{
			// (pushed against something beside it: to where a player would stand)
			Vec3 v;
			if (RouteStandAt(pEnt, s_rt.vGoal, v))
			{
				Vec3 vMe = pEnt->GetPos();
				char szTo[80];
				_snprintf(szTo, sizeof(szTo), "%.2f %.2f %.2f", v.x, v.y, v.z);
				CoopTrack("route: P%d pressed at %.1f %.1f %.1f and nothing answered, put in front of it at %s", n + 1, vMe.x, vMe.y, vMe.z, szTo);
				if (WarpOne(n, szTo, 1))
				{
					s_rt.szNote += s_rt.szNote.empty() ? "put in front of it" : "; put in front of it";
					RoutePhase(7);
					break;
				}
			}
		}
		// closer, from another side, or out and in again
		RoutePhase(s_rt.nTries == 3 ? 6 : 5);
		break;
	}
	case 5:        // straight at it for a moment
	{
		float st4[4] = { 0, 0.5f, 0, 0 };
		float dx = pEnt->GetPos().x - s_rt.vGoal.x, dy = pEnt->GetPos().y - s_rt.vGoal.y;
		if (fIn < 1.0f && dx * dx + dy * dy > 0.02f)
		{
			RouteFace(n, s_rt.vGoal + Vec3(0, 0, 1.6f), true);
			RoutePad(n, 0, 0.12f, st4);
		}
		else
		{
			if (st.nKind == RS_WALK && szSee.empty())
			{
				if (dx * dx + dy * dy < (fR + 0.5f) * (fR + 0.5f))
					RouteResult(RES_PASS, "arrived");
				else
					RouteForce(st, "did not get there");
				return;
			}
			RoutePhase(st.nKind == RS_USE ? 3 : 4);
		}
		break;
	}
	case 7:        // just put in front of it: on the ground first (a joined player is told by a message)
		if (fIn > 0.9f)
			RoutePhase(3);
		break;
	case 6:        // backwards, out of it, and in again
	{
		float st4[4] = { 0, -1.0f, 0, 0 };
		if (fIn < 0.7f)
		{
			RouteFace(n, s_rt.vGoal + Vec3(0, 0, 1.6f), true);
			RoutePad(n, 0, 0.12f, st4);
		}
		else
			RoutePhase(5);
		break;
	}
	}
}

// Get in as the driver and drive to a place: by the way they really move, as
// vehicles and boats turn differently.
// A helicopter: from where the player stands, aimed ahead of it for a rocket.
// A gun that shoots bullets in hand, for a step that shoots people: with their own
// weapons from the last level players stood there with a machete or a launcher.
void CCoopManager::RouteGun(CPlayer *pMe, int nNot)
{
	static const char *s_guns[] = { "AG36", "M4", "OICW", "MP5", "P90", "M249", "Falcon", "Shotgun", "SniperRifle", 0 };
	if (s_rt.bReal && pMe->GetEntity())
	{
		// (only guns with bullets left; with none RouteReal looks for ammo)
		int nGuns = 0, nBest = RouteBullets(this, m_pGame, pMe->GetEntity()->GetId(), nGuns);
		if (nBest > 0 && pMe->GetSelectedWeaponId() != nBest)
			pMe->SelectWeapon(nBest);
		if (nGuns > 0)
			return;
	}
	for (int i = 0; s_guns[i]; i++)
	{
		int nId = m_pGame->GetWeaponSystemEx()->GetWeaponClassIDByName(s_guns[i]);
		if (nId < 0 || nId == nNot || !CoopCarries(pMe, nId))
			continue;
		if (pMe->GetSelectedWeaponId() != nId)
			pMe->SelectWeapon(nId);
		return;
	}
	if (nNot < 0 && pMe->GetEntity())
	{
		// (jumped past every pickup of the level: the test's doing, so the test helps)
		s_rt.szNote += s_rt.szNote.empty() ? "had no gun, the test gave an AG36" : "; had no gun, the test gave an AG36";
		TestGive(GetSlotOfEntity(pMe->GetEntity()->GetId()) + 1, "AG36");
		return;
	}
	if (pMe->GetSelectedWeaponId() < 0)
		pMe->SelectFirstWeapon();
}

// A hanging chain (Carrier's boat), from where the player stands: aims up and down along it.
void CCoopManager::RouteShootChain(int n, CPlayer *pMe, const SRouteStep &st, const Vec3 &vTop, bool bLate)
{
	if (RouteAsk(this, m_pGame, "Coop_RouteChainCut", s_rt.idTarget, 0))
	{
		RouteResult(RES_PASS, s_rt.nPhase == 0 ? "was cut already" : "cut");
		return;
	}
	if (bLate)
	{
		RouteForce(st, "the chain still holds");
		return;
	}
	float fIn = s_rt.fClock - s_rt.fPhaseAt;
	if (s_rt.nPhase == 0)
	{
		RouteGun(pMe);
		RoutePhase(1);
		return;
	}
	float f = fmodf(fIn, 4.0f);
	RouteFace(n, vTop - Vec3(0, 0, 0.2f + 0.8f * (f < 2.0f ? f : 4.0f - f)), false);
	float st4[4] = { 0, 0, 0, 0 };
	if (fIn > 0.7f && fmodf(fIn, 0.5f) < 0.35f)
		RoutePad(n, PadBind(n, COOP_ACT_FIRE), 0.1f, st4);
}

void CCoopManager::RouteShootDown(int n, CPlayer *pMe, const SRouteStep &st, IEntity *pT, bool bLate)
{
	static Vec3 s_vLast(0, 0, 0), s_vSpeed(0, 0, 0);
	static float s_fLast = 0;
	float fNow = s_rt.fClock;
	if (RouteAsk(this, m_pGame, "Coop_RouteDown", s_rt.idTarget, 0))
	{
		RouteResult(RES_PASS, "down");
		return;
	}
	if (bLate)
	{
		RouteForce(st, "still flying");
		return;
	}
	Vec3 vMin, vMax;
	pT->GetBBox(vMin, vMax);
	Vec3 vAt = (vMin + vMax) * 0.5f;
	if (s_rt.nPhase == 0)
	{
		LeaveMountedGun(n, pMe, "route");
		if (!st.szWith.empty())
		{
			int nId = m_pGame->GetWeaponSystemEx()->GetWeaponClassIDByName(st.szWith.c_str());
			if (nId >= 0 && CoopCarries(pMe, nId))
				pMe->SelectWeapon(nId);
			else
				s_rt.szNote = "has no " + st.szWith;
		}
		if (st.szWith.empty() || pMe->GetSelectedWeaponId() < 0 || !s_rt.szNote.empty())
			RouteGun(pMe);
		s_vLast = vAt;
		s_vSpeed = Vec3(0, 0, 0);
		s_fLast = fNow;
		RoutePhase(1);
		return;
	}
	if (fNow - s_fLast > 0.1f)
	{
		Vec3 v = (vAt - s_vLast) * (1.0f / (fNow - s_fLast));
		s_vSpeed = s_vSpeed * 0.5f + v * 0.5f;
		s_vLast = vAt;
		s_fLast = fNow;
	}
	IEntity *pEnt = pMe->GetEntity();
	Vec3 vEye = pEnt->GetPos() + Vec3(0, 0, 1.6f), vAim = vAt;
	bool bRocket = stricmp(st.szWith.c_str(), "RL") == 0 && s_rt.szNote.empty();
	for (int i = 0; bRocket && i < 3; i++)
		vAim = vAt + s_vSpeed * ((vAim - vEye).Length() / 36.0f);     // (rockets fly 36 m/s)
	float fD = (vAt - vEye).Length();
	RouteFace(n, vAim, false);
	// (the last metres are the helicopter itself)
	bool bSight = fD > 12.0f && fD < 130.0f && WayRay(m_pGame->GetSystem()->GetIPhysicalWorld(), vEye, vEye + (vAt - vEye) * ((fD - 9.0f) / fD), pEnt->GetPhysics()) == 0;
	static float s_fSaid = 0;
	if (fNow < s_fSaid || fNow - s_fSaid > 10.0f)
	{
		s_fSaid = fNow;
		CoopTrack("route: P%d at %.1f %.1f %.1f aims at %s, %.0f m away at %.1f %.1f %.1f, flying %.1f m/s, %s; weapon %d, clip %d, spare %d", n + 1,
			vEye.x, vEye.y, vEye.z - 1.6f, pT->GetName(), fD, vAt.x, vAt.y, vAt.z, s_vSpeed.Length(), bSight ? "clear shot" : "no clear shot",
			(int)pMe->GetSelectedWeaponId(), (int)pMe->m_stats.ammo_in_clip, (int)pMe->m_stats.ammo);
	}
	float st4[4] = { 0, 0, 0, 0 };
	if (bSight && fNow - s_rt.fPhaseAt > 1.0f && fmodf(fNow, 0.5f) < 0.35f)
		RoutePad(n, PadBind(n, COOP_ACT_FIRE), 0.1f, st4);
}

void CCoopManager::RouteDrive(int n, CPlayer *pMe, const SRouteStep &st, IEntity *pV, bool bLate)
{
	static Vec3 s_vWas, s_vDir;
	static float s_fWasAt, s_fBackUntil;
	static float s_fMoved;
	float fIn = s_rt.fClock - s_rt.fPhaseAt;
	float st4[4] = { 0, 0, 0, 0 };
	char sz[200];
	if (!st.szSee.empty() && RouteSaw(st.szSee, 0))
	{
		RouteResult(RES_PASS, "");
		return;
	}
	if (!pV)
	{
		RouteResult(RES_FAIL, "the vehicle is gone");
		return;
	}
	if (s_rt.nPhase < 3)
	{
		if (pMe->m_pVehicle)
		{
			s_vWas = pV->GetPos();
			s_vDir = Vec3(0, 0, 0);
			s_fWasAt = s_rt.fClock;
			s_fBackUntil = 0;
			s_fMoved = 0;
			RoutePhase(3);
			return;
		}
		if (bLate || s_rt.nTries > 4)
		{
			RouteForce(st, "could not get in");
			return;
		}
		if (s_rt.nPhase == 0)
		{
			WarpOne(n, st.szTarget.c_str(), 1);
			RoutePhase(1);
		}
		else if (s_rt.nPhase == 1 && fIn > 0.9f)
		{
			RouteFace(n, pV->GetPos() + Vec3(0, 0, 0.8f), false);
			RoutePad(n, PadBind(n, COOP_ACT_USE), 0.2f, st4);
			s_rt.nTries++;
			RoutePhase(2);
		}
		else if (s_rt.nPhase == 2 && fIn > 2.5f)
			RoutePhase(0);
		return;
	}
	if (!pMe->m_pVehicle)
	{
		_snprintf(sz, sizeof(sz), "out of the vehicle after %.0f m", s_fMoved);
		RouteForce(st, sz);
		return;
	}
	Vec3 vNow = pV->GetPos();
	Vec3 vTo = st.vTo - vNow;
	vTo.z = 0;
	float fLeft = vTo.Length();
	float fR = st.fR > 0 ? st.fR : 7.0f;
	if (s_rt.nPhase == 4)
	{
		if (fIn > 1.5f)
		{
			_snprintf(sz, sizeof(sz), "drove %.0f m", s_fMoved);
			RouteResult(RES_PASS, sz);
		}
		return;
	}
	if (fLeft < fR && st.szSee.empty())
	{
		RoutePhase(4);     // (rolls out; the next step gets them off)
		return;
	}
	if (bLate)
	{
		_snprintf(sz, sizeof(sz), "%.0f m driven, still %.0f m to go", s_fMoved, fLeft);
		RouteForce(st, sz);
		return;
	}
	if (s_rt.fClock - s_fWasAt > 0.35f)
	{
		Vec3 d = vNow - s_vWas;
		d.z = 0;
		float f = d.Length();
		s_fMoved += f;
		if (s_rt.fClock >= s_fBackUntil)
		{
			if (f > 0.25f)
			{
				s_vDir = d * (1.0f / f);
				s_rt.nTries = 0;
			}
			else if (++s_rt.nTries > 9)
			{
				s_fBackUntil = s_rt.fClock + 1.8f;     // against something: back, the other way round
				s_rt.nTries = 0;
			}
		}
		s_vWas = vNow;
		s_fWasAt = s_rt.fClock;
	}
	st4[1] = 1.0f;
	if (s_rt.fClock < s_fBackUntil)
	{
		st4[0] = 0.8f;
		st4[1] = -1.0f;
	}
	else if (s_vDir.x != 0 || s_vDir.y != 0)
	{
		float fSide = (s_vDir.x * vTo.y - s_vDir.y * vTo.x) / (fLeft > 0.1f ? fLeft : 0.1f);   // + = to the left
		float fAhead = (s_vDir.x * vTo.x + s_vDir.y * vTo.y);
		if (fAhead < 0 || fabsf(fSide) > 0.12f)
			st4[0] = fSide > 0 ? -1.0f : 1.0f;
	}
	RoutePad(n, 0, 0.15f, st4);
}

// Player i next to player n.
void CCoopManager::RouteBeside(int i, int n)
{
	RouteBesideEnt(i, GetEntity(n == 0 ? GetP1Id() : m_players[n].id));
}

void CCoopManager::RouteBesideEnt(int i, IEntity *pN)
{
	CPlayer *pI = GetPlayer(i == 0 ? GetP1Id() : m_players[i].id);
	if (!pI || !pI->GetEntity() || !pN || m_players[i].bDowned)
		return;
	if (pI->m_pVehicle)
	{
		char sz[96];
		_snprintf(sz, sizeof(sz), "if (Coop_LeaveVehicle) then Coop_LeaveVehicle(%d); end", (int)pI->GetEntity()->GetId());
		RunScript(sz);
	}
	if (m_players[i].idRide)
		EndRide(i, pI, "route");
	if (i == 0)
	{
		m_nP1PosLevel = -1;
		m_fNoFollowUntil = Now() + 2.0f;
	}
	Vec3 v;
	PlaceNextTo(pI, pN, v);
}

//--------------------------------------------------------------------
// Real conditions (route:LEVEL:real).
//--------------------------------------------------------------------
// The checkpoint being saved: a restart goes on from the step of this moment.
void CCoopManager::RouteSaved()
{
	if (!s_rt.bOn || !s_rt.bReal || s_rt.szLevel.empty() || s_rt.nPhase == -1 || s_rt.nLevel != m_nLevelCounter)
		return;
	s_real.nSaveStep = s_rt.nStep;
	s_real.nSame = 0;
	s_real.bHelp = false;
	CoopTrack("ROUTE %s: checkpoint at step %d", s_rt.szLevel.c_str(), s_rt.nStep + 1);
}

void CCoopManager::RouteRealSum(const char *szEnd)
{
	const SRealRun &r = s_real;
	char sz[600];
	int nDown = 0;
	string szWho;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		nDown += r.nDown[i];
		if (r.nDown[i])
		{
			_snprintf(sz, sizeof(sz), "%sP%d %d", szWho.empty() ? "" : ", ", i + 1, r.nDown[i]);
			szWho += sz;
		}
	}
	float fTime = s_rt.fClock - s_rt.fLevelAt;
	_snprintf(sz, sizeof(sz), "ROUTE %s: REAL CONDITIONS (%s) - %d downs%s%s%s, %d revives, %d bled out, %d respawns, %d restarts, %d times out of ammo, %d min %02d s of play",
		s_rt.szLevel.c_str(), szEnd, nDown, nDown ? " (" : "", szWho.c_str(), nDown ? ")" : "", r.nRevived, r.nBled, r.nRespawn, r.nRestart, r.nDry, (int)fTime / 60, (int)fTime % 60);
	sz[sizeof(sz) - 1] = 0;
	CoopTrack("%s", sz);
	RouteFileLine(sz);
	string szBy;
	for (std::map<string, int>::const_iterator it = r.by.begin(); it != r.by.end() && szBy.length() < 380; ++it)
	{
		_snprintf(sz, sizeof(sz), "%s%.60s x%d", szBy.empty() ? "" : ", ", it->first.c_str(), it->second);
		szBy += sz;
	}
	_snprintf(sz, sizeof(sz), "ROUTE %s: hit by enemies %d times (%d health); downs by: %s", s_rt.szLevel.c_str(), r.nHits, r.nHurt, szBy.empty() ? "-" : szBy.c_str());
	sz[sizeof(sz) - 1] = 0;
	CoopTrack("%s", sz);
	RouteFileLine(sz);
	char szStuck[100] = "nobody was stuck while walking";
	if (r.nStuckWho >= 0)
		_snprintf(szStuck, sizeof(szStuck), "longest stuck: P%d for %.0f s at %.1f %.1f %.1f", r.nStuckWho + 1, r.fStuck, r.vStuck.x, r.vStuck.y, r.vStuck.z);
	_snprintf(sz, sizeof(sz), "ROUTE %s: %s; longest step: %d with %.0f s; help from the test: ammo %d times, a player moved %d times, god mode after repeated restarts %d times",
		s_rt.szLevel.c_str(), szStuck, r.nStepMax + 1, r.fStepMax, r.nGiven, r.nMoved, r.nHelped);
	sz[sizeof(sz) - 1] = 0;
	CoopTrack("%s", sz);
	RouteFileLine(sz);
	s_real.ClearCounts();
}

// A short warp that leaves the step's own notes and box alone.
bool CCoopManager::RouteRealWarp(int n, const Vec3 &vAt, IEntity *pBeside)
{
	Vec3 vBox = s_rt.vBox;
	string szNote = s_rt.szNote;
	s_rt.vBox = Vec3(0, 0, 0);
	bool bOk = false;
	if (pBeside)
	{
		RouteBesideEnt(n, pBeside);
		bOk = true;
	}
	else
		bOk = RouteWarpNear(n, vAt, "real");
	s_rt.vBox = vBox;
	s_rt.szNote = szNote;
	if (bOk)
		s_real.nMoved++;
	return bOk;
}

void CCoopManager::RouteRealWalk(int n, const Vec3 &vAt, float fR)
{
	Vec3 vBox = s_rt.vBox;
	s_rt.vBox = Vec3(0, 0, 0);
	RouteWalkBegin(n, vAt, fR);
	s_rt.vBox = vBox;
	s_real.bHijack = true;
}

static Vec3 RealChest(IEntity *pE, bool bHead = false)
{
	Vec3 vLo, vHi, v = pE->GetPos();
	pE->GetBBox(vLo, vHi);
	if (bHead)
		return Vec3(v.x, v.y, vHi.z - 0.15f);
	return v + Vec3(0, 0, max(0.35f, min(1.15f, (vHi.z - v.z) * 0.62f)));
}

// Stands, aims, fires in bursts, reloads. As a person with a controller: a second until the
// first shot, and off the mark by 3 degrees at first, 1 after 3 s (on 266 four players with a
// perfect aim killed everybody in Fort before one enemy had hit anybody).
void CCoopManager::RouteRealShoot(int n, CPlayer *pMe, IEntity *pFoe)
{
	SRealMan &m = s_real.man[n];
	float fNow = s_rt.fClock;
	float st4[4] = { 0, 0, 0, 0 };
	float fOn = fNow - m.fFoeAt;
	if (fOn < 0.4f)
		return;
	Vec3 vAim = RealChest(pFoe, m.bHead), vTo = vAim - (pMe->GetEntity()->GetPos() + Vec3(0, 0, 1.6f));
	float fD = max(1.0f, vTo.Length()), fOff = fD * tanf(DEG2RAD(max(1.0f, 3.0f - fOn * 0.67f)));
	float fSide = fOff * sinf(fNow * 1.7f + n * 2.0f);
	vAim = vAim + Vec3(-vTo.y / fD * fSide, vTo.x / fD * fSide, fOff * 0.7f * sinf(fNow * 2.3f + n));
	RouteFace(n, vAim, false);
	if (pMe->m_stats.ammo_in_clip <= 0)
	{
		if (pMe->m_stats.ammo > 0 && fNow - m.fReloadAt > 3.0f)
		{
			m.fReloadAt = fNow;
			RoutePad(n, PadBind(n, COOP_ACT_RELOAD), 0.15f, st4);
		}
	}
	else if (fOn > 1.0f && fmodf(fNow + n * 0.3f, 1.2f) < 0.6f)
		RoutePad(n, PadBind(n, COOP_ACT_FIRE), 0.1f, st4);
	// not hurt for 15 s (the level made him invulnerable, something is in between): somebody else
	CPlayer *pE = GetPlayer(pFoe->GetId());
	int nHp = pE ? pE->m_stats.health : 0;
	if (nHp < m.nHp)
	{
		m.nHp = nHp;
		m.fHurtAt = fNow;
	}
	else if (fNow - m.fHurtAt > 15.0f)
	{
		CoopTrack("route: P%d does not hurt %s (health %d, weapon %d, clip %d): left alone for 25 s", n + 1, pFoe->GetName(), nHp, (int)pMe->GetSelectedWeaponId(), (int)pMe->m_stats.ammo_in_clip);
		m.idBad = m.idFoe;
		m.fBadUntil = fNow + 25.0f;
		m.idFoe = 0;
	}
}

bool CCoopManager::RouteReal(float fDt)
{
	SRealRun &r = s_real;
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
	float fNow = s_rt.fClock;
	float st4[4] = { 0, 0, 0, 0 };
	SRouteStep *pSt = s_rt.nStep < (int)s_rt.steps.size() ? &s_rt.steps[s_rt.nStep] : 0;
	// (a plain wait goes on whatever the players do)
	bool bFree = !pSt || pSt->nKind == RS_EVENT || (pSt->nKind == RS_WAIT && pSt->szTarget.empty());
	int nMine = bFree ? -1 : max(0, pSt->nPlayer);
	CPlayer *pl[COOP_MAX_PLAYERS];
	bool bUp[COOP_MAX_PLAYERS];
	int nUp = 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		pl[i] = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		if (pl[i] && !pl[i]->GetEntity())
			pl[i] = 0;
		bUp[i] = pl[i] && pl[i]->IsAlive() && !m_players[i].bDowned;
		if (bUp[i])
			nUp++;
	}
	if (nUp == 0 || m_fRestartAt > 0 || r.bRestart || !pW)
		return true;

	// Who can be fought: twice a second.
	if (fNow - r.fScanAt > 0.5f || fNow < r.fScanAt)
	{
		r.fScanAt = fNow;
		r.foes.clear();
		IEntityItPtr pIt = pES->GetEntityIterator();
		IEntity *pE;
		while ((pE = pIt->Next()) != 0)
		{
			bool bNear = false;
			for (int i = 0; i < COOP_MAX_PLAYERS && !bNear; i++)
				bNear = bUp[i] && (pl[i]->GetEntity()->GetPos() - pE->GetPos()).len2() < 40.0f * 40.0f;
			if (bNear && !pE->IsGarbage() && IsTaggableEnemy(pE))
				r.foes.push_back(pE->GetId());
		}
	}
	bool bAfoot[COOP_MAX_PLAYERS];
	float fFoe[COOP_MAX_PLAYERS];
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SRealMan &m = r.man[i];
		bAfoot[i] = bUp[i] && !pl[i]->m_pVehicle && !m_players[i].idRide;
		fFoe[i] = 1e9f;
		if (!bAfoot[i])
		{
			m.idFoe = 0;
			m.fBout = 0;
			continue;
		}
		IEntity *pMe = pl[i]->GetEntity();
		if (fNow - m.fLookAt > 0.25f || fNow < m.fLookAt)
		{
			// the nearest one a bullet reaches; the one they are at stays, if so
			m.fLookAt = fNow;
			EntityId idWas = m.idFoe, idNow = 0;
			float fBest = 1e9f;
			bool bHeadNow = false;
			Vec3 vEye = pMe->GetPos() + Vec3(0, 0, 1.6f);
			for (size_t k = 0; k < r.foes.size(); k++)
			{
				IEntity *pE = pES->GetEntity(r.foes[k]);
				CPlayer *pP = pE ? GetPlayer(r.foes[k]) : 0;
				if (!pP || !pP->IsAlive() || (r.foes[k] == m.idBad && fNow < m.fBadUntil))
					continue;
				Vec3 vC = RealChest(pE);
				float f = (vC - vEye).Length();
				if (f > 40.0f || (r.foes[k] == idWas ? f * 0.5f : f) >= fBest)
					continue;
				bool bChest = CoopWayBullet(pW, vEye, vC, pMe->GetPhysics(), pE, 0, 0);
				if (!bChest && !CoopWayBullet(pW, vEye, RealChest(pE, true), pMe->GetPhysics(), pE, 0, 0))
					continue;
				bHeadNow = !bChest;
				fBest = r.foes[k] == idWas ? f * 0.5f : f;
				idNow = r.foes[k];
			}
			m.idFoe = idNow;
			m.bHead = bHeadNow;
			if (idNow && idNow != idWas)
			{
				m.nHp = GetPlayer(idNow)->m_stats.health;
				m.fFoeAt = fNow;
				m.fHurtAt = fNow;
			}
		}
		IEntity *pFoe = m.idFoe ? pES->GetEntity(m.idFoe) : 0;
		if (!pFoe || !GetPlayer(m.idFoe) || !GetPlayer(m.idFoe)->IsAlive())
			m.idFoe = 0;
		else
			fFoe[i] = (pFoe->GetPos() - pMe->GetPos()).Length();
		// bullets left? another gun when this one is empty
		if (fNow - m.fGunAt > 1.0f || fNow < m.fGunAt)
		{
			m.fGunAt = fNow;
			int nGuns = 0;
			m.nBest = RouteBullets(this, m_pGame, pMe->GetId(), nGuns);
			if (m.nBest > 0)
			{
				if (m.bDry)
					CoopTrack("route: P%d has bullets again", i + 1);
				m.bDry = false;
				if (m.idFoe && pl[i]->GetSelectedWeaponId() != m.nBest)
					pl[i]->SelectWeapon(m.nBest);
			}
			else if (nGuns > 0 && !m.bDry)
			{
				m.bDry = true;
				m.fDryAt = fNow;
				r.nDry++;
				CoopTrack("route: P%d has no bullets left in any gun", i + 1);
			}
			// a pause in the fight: a full clip
			if (!m.idFoe && i != nMine && i != r.nHelper && i != r.nQuest && pl[i]->m_stats.ammo_in_clip < 6 && pl[i]->m_stats.ammo > 0 && fNow - m.fReloadAt > 5.0f)
			{
				m.fReloadAt = fNow;
				RoutePad(i, PadBind(i, COOP_ACT_RELOAD), 0.15f, st4);
			}
		}
	}

	// A charge about to go off: away from it, to a teammate who is out of its reach.
	if (!r.szCharge.empty() && fNow > r.fChargeAt - 3.0f)
	{
		IEntity *pC = pES->GetEntity(r.szCharge.c_str());
		r.szCharge = "";
		int nR = 0;
		if (pC)
		{
			char sz[160];
			_snprintf(sz, sizeof(sz), "g_CoopRoutePick = 0; local e = System:GetEntity(%d); if (type(e) == \"table\" and e.Properties and e.Properties.explRadius) then g_CoopRoutePick = e.Properties.explRadius; end", (int)pC->GetId());
			sz[sizeof(sz) - 1] = 0;
			RunScript(sz);
			CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopRoutePick", nR);
			int nOut = -1;
			for (int i = 0; i < COOP_MAX_PLAYERS && nOut < 0; i++)
				if (bUp[i] && (pl[i]->GetEntity()->GetPos() - pC->GetPos()).Length() > nR + 3.0f)
					nOut = i;
			for (int i = 0; i < COOP_MAX_PLAYERS; i++)
				if (bUp[i] && (pl[i]->GetEntity()->GetPos() - pC->GetPos()).Length() <= nR + 3.0f)
				{
					CoopTrack("route: P%d is %.0f m from the charge (reach %d m), %s", i + 1, (pl[i]->GetEntity()->GetPos() - pC->GetPos()).Length(), nR,
						nOut >= 0 ? "brought to the others" : "nobody is out of its reach");
					if (nOut >= 0)
						RouteRealWarp(i, Vec3(0, 0, 0), pl[nOut]->GetEntity());
				}
		}
	}

	bool bHold = false;
	int nBusy = -1;

	// A teammate down: the nearest one up goes there and holds USE.
	if (r.nBody >= 0 && (!pl[r.nBody] || !m_players[r.nBody].bDowned || m_players[r.nBody].bBledOut))
		r.nBody = r.nHelper = -1;
	if (r.nBody < 0)
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (pl[i] && m_players[i].bDowned && !m_players[i].bBledOut && (r.nBody < 0 || m_players[i].fDownedTime < m_players[r.nBody].fDownedTime))
				r.nBody = i;
	if (r.nBody >= 0)
	{
		IEntity *pBody = pl[r.nBody]->GetEntity();
		Vec3 vAt = DownedPlace(r.nBody, pBody);
		if (r.nHelper < 0 || !bUp[r.nHelper])
		{
			float fBest = 1e9f;
			r.nHelper = -1;
			for (int i = 0; i < COOP_MAX_PLAYERS; i++)
				if (bUp[i] && (pl[i]->GetEntity()->GetPos() - vAt).Length() < fBest)
				{
					fBest = (pl[i]->GetEntity()->GetPos() - vAt).Length();
					r.nHelper = i;
				}
			r.nHelpPhase = r.nHelpTries = 0;
			r.fHelpAt = fNow;
			r.nQuest = -1;
			s_walk.bOn = false;
			r.bHijack = true;
		}
		int h = r.nHelper;
		IEntity *pH = pl[h]->GetEntity();
		float fD = (pH->GetPos() - vAt).Length(), fIn = fNow - r.fHelpAt;
		float fLeft = coop_bleedout_time->GetFVal() > 0 ? coop_bleedout_time->GetFVal() - (Now() - m_players[r.nBody].fDownedTime) : 999.0f;
		bHold = true;
		if (InReviveReach(h, pBody, m_players[r.nBody], false))
		{
			nBusy = h;
			s_walk.bOn = false;
			r.nHelpPhase = 0;
			LeaveMountedGun(h, pl[h], "route");
			RouteFace(h, vAt + Vec3(0, 0, 0.3f), false);
			RoutePad(h, PadBind(h, COOP_ACT_USE), 0.3f, st4);
		}
		else if (fFoe[h] < 25.0f && fLeft > 12.0f && r.man[h].nBest > 0)
		{
			// (first whoever would shoot them beside the body)
			s_walk.fLastAt = fNow;
		}
		else
		{
			nBusy = h;
			if (r.nHelpPhase == 0)
			{
				LeaveMountedGun(h, pl[h], "route");
				bool bSeat = pl[h]->m_pVehicle || m_players[h].idRide;
				if (bSeat || fD > 25.0f || r.nHelpTries > 0)
				{
					CoopTrack("route: P%d is brought near P%d who is down (%.0f m%s)", h + 1, r.nBody + 1, fD, bSeat ? ", in a vehicle" : (r.nHelpTries ? ", no way on foot" : ""));
					if (r.nHelpTries > 1 || !RouteRealWarp(h, vAt, 0))
						RouteRealWarp(h, vAt, pBody);
					r.nHelpPhase = 1;
				}
				else
				{
					RouteRealWalk(h, vAt, 1.0f);
					r.nHelpPhase = 2;
				}
				r.nHelpTries++;
				r.fHelpAt = fNow;
			}
			else if (r.nHelpPhase == 1 && fIn > 0.7f)
			{
				RouteRealWalk(h, vAt, 1.0f);
				r.nHelpPhase = 2;
				r.fHelpAt = fNow;
			}
			else if (r.nHelpPhase == 2)
			{
				int nW = RouteWalkTick(h);
				if (nW)
				{
					if (nW == 2)
						CoopTrack("route: P%d on the way to P%d who is down: %s", h + 1, r.nBody + 1, s_walk.szWhy.c_str());
					r.nHelpPhase = 0;
				}
			}
		}
	}

	// No bullets, or badly hurt: the nearest pickup lying around.
	if (r.nBody < 0 && r.nQuest < 0)
		for (int i = 0; i < COOP_MAX_PLAYERS && r.nQuest < 0; i++)
		{
			SRealMan &m = r.man[i];
			bool bHurt = bAfoot[i] && pl[i]->m_stats.health < pl[i]->m_stats.maxHealth * 0.4f;
			if (!bAfoot[i] || (m.idFoe && !m.bDry) || !(m.bDry || bHurt) || fNow < m.fQuestAt)
				continue;
			static const char *s_what[] = { "Assault", "AG36", "M4", "OICW", "MP5", "SMG", "P90", "M249", "Falcon", "Pistol", "Shotgun", "Sniper", 0 };
			float fBest = m.bDry ? 40.0f : 15.0f;
			EntityId id = 0;
			IEntityItPtr pIt = pES->GetEntityIterator();
			IEntity *pE;
			while ((pE = pIt->Next()) != 0)
			{
				const char *szC = pE->GetEntityClassName();
				Vec3 d = pE->GetPos() - pl[i]->GetEntity()->GetPos();
				if (!szC || pE->IsGarbage() || pE->IsHidden() || d.Length() >= fBest || fabsf(d.z) > 6.0f || r.tried.count(pE->GetId()))
					continue;
				bool bIt = false;
				if (!m.bDry)
					bIt = strcmp(szC, "Health") == 0;
				else if ((strncmp(szC, "Ammo", 4) == 0 && !strstr(szC, "Grenade")) || strncmp(szC, "Pickup", 6) == 0)
					for (int k = 0; s_what[k] && !bIt; k++)
						bIt = strstr(szC, s_what[k]) != 0;
				if (!bIt || !RoutePickThere(this, m_pGame, pE->GetId()))
					continue;
				fBest = d.Length();
				id = pE->GetId();
			}
			if (id)
			{
				r.tried.insert(id);
				r.nQuest = i;
				r.idQuest = id;
				r.nQuestPhase = 0;
				r.fQuestFrom = fNow;
				CoopTrack("route: P%d goes to %s (%s), %.0f m away", i + 1, pES->GetEntity(id)->GetName(), m.bDry ? "no bullets" : "badly hurt", fBest);
				RouteRealWalk(i, pES->GetEntity(id)->GetPos(), 0.45f);
			}
			else
			{
				m.fQuestAt = fNow + (m.bDry ? 3.0f : 15.0f);
				if (m.bDry && fNow - m.fDryAt > 15.0f)
				{
					char sz[100];
					_snprintf(sz, sizeof(sz), "if (Coop_RouteAmmo) then Coop_RouteAmmo(%d); end", (int)pl[i]->GetEntity()->GetId());
					RunScript(sz);
					r.nGiven++;
					CoopTrack("route: P%d found no ammo near, the test gives 60 rounds", i + 1);
					m.fDryAt = fNow;
				}
			}
		}
	if (r.nQuest >= 0)
	{
		int q = r.nQuest;
		SRealMan &m = r.man[q];
		IEntity *pItem = pES->GetEntity(r.idQuest);
		bool bThere = pItem && RoutePickThere(this, m_pGame, r.idQuest);
		bool bDone = !bAfoot[q] || fNow - r.fQuestFrom > 30.0f || (!bThere && r.nQuestPhase == 0);
		if (!bDone && m.idFoe && !m.bDry)
			bDone = true;       // (a fight comes first)
		if (!bDone && r.nQuestPhase == 0)
		{
			int nW = RouteWalkTick(q);
			if (nW == 2)
				bDone = true;
			else if (nW == 1)
			{
				r.nQuestPhase = 1;
				r.fQuestAt = fNow;
			}
		}
		else if (!bDone && r.nQuestPhase == 1 && fNow - r.fQuestAt > 1.5f)
		{
			if (!m.bDry || !bThere || strncmp(pItem->GetEntityClassName(), "Pickup", 6) != 0)
				bDone = true;
			else
			{
				// a gun with the slots full: swapped by holding the weapon button
				RoutePad(q, PadBind(q, COOP_ACT_WEAPON), 1.0f, st4);
				r.nQuestPhase = 2;
				r.fQuestAt = fNow;
			}
		}
		else if (!bDone && r.nQuestPhase == 2 && fNow - r.fQuestAt > 2.2f)
			bDone = true;
		if (bDone)
		{
			s_walk.bOn = false;
			r.nQuest = -1;
			m.fGunAt = 0;
			m.fQuestAt = fNow + (m.bDry ? 1.5f : 10.0f);
		}
		else
			nBusy = q;
		bHold = true;
	}

	// Everybody else shoots at whom they see.
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SRealMan &m = r.man[i];
		if (!bAfoot[i] || i == nBusy || !m.idFoe || m.bDry)
		{
			m.fBout = 0;
			continue;
		}
		if (i == nMine)
		{
			// the one the step is about: a while, then on with it for some seconds
			bool bOwn = pSt->nKind == RS_KILL && m.idFoe == s_rt.idTarget && s_rt.nPhase > 0;
			if (!bHold && (bOwn || fNow < m.fRestUntil))
				continue;
			m.fBout += fDt;
			if (m.fBout > 20.0f)
			{
				m.fBout = 0;
				m.fRestUntil = fNow + 8.0f;
			}
			bHold = true;
		}
		RouteRealShoot(i, pl[i], pES->GetEntity(m.idFoe));
	}
	if (bFree)
		bHold = false;

	if (bHold)
	{
		s_walk.fLastAt = r.bHijack ? s_walk.fLastAt : fNow;
		r.bHeld = true;
		return true;
	}
	if (r.bHeld)
	{
		// on with the step; its way is looked for again if somebody else has walked meanwhile
		r.bHeld = false;
		if (r.bHijack && s_rt.bBegun && s_rt.nPhase > 0)
		{
			bool bDriving = pSt && pSt->nKind == RS_DRIVE && s_rt.nPhase >= 3;
			bool bTaken = pSt && pSt->nKind == RS_PICK && s_rt.idTarget && !RoutePickThere(this, m_pGame, s_rt.idTarget);
			if (!bDriving)
				RoutePhase(bTaken ? 4 : 0);
			s_rt.bWarped = false;
		}
	}
	r.bHijack = false;
	return false;
}

// Every frame (HandleConsoleCommands).
void CCoopManager::RouteTick()
{
	if (!s_rt.bOn)
		return;
	float fReal = CoopSeconds();
	float fDt = fReal - s_rt.fLast;
	s_rt.fLast = fReal;
	fDt = fDt < 0 ? 0 : (fDt > 0.25f ? 0.25f : fDt);
	if (s_rt.bCheats)
		RouteCheats();
	bool bVideo = IsVideoUp();
	bool bGame = IsGameRunning() && GetPlayer(GetP1Id()) != 0;
	bool bCut = bGame && IsCutscene();

	// The level to begin with.
	if (!s_rt.szWant.empty() && !bVideo && !m_pGame->IsLoadingLevelFromFile())
	{
		if (bGame && RouteLevelName(m_pGame->GetSystem()->GetIScriptSystem()) == s_rt.szWant)
			s_rt.szWant = "";
		else if (bGame)
		{
			CoopTrack("ROUTE: going to %s", s_rt.szWant.c_str());
			RouteFire(s_rt.szWant);
			s_rt.fSaidAt = fReal;
			s_rt.nLevel = m_nLevelCounter;
			s_rt.szWant = "";
			s_rt.bForcedOff = true;     // (wait for the level to change)
		}
		else if (fReal - s_rt.fRealStart > 3.0f && fReal - s_rt.fSaidAt > 20.0f)
		{
			s_rt.fSaidAt = fReal;
			OpenMenu();
			for (size_t i = 0; m_bMenuOpen && i < m_levels.size(); i++)
				if (stricmp(m_levels[i].c_str(), s_rt.szWant.c_str()) == 0)
				{
					CoopTrack("ROUTE: new co-op game in %s with %d players", s_rt.szWant.c_str(), m_nMenuCount);
					m_nMenuLevel = (int)i;
					MenuStartGame(false);
					break;
				}
			if (m_bMenuOpen)
			{
				CloseMenu(false);
				RouteStop("no such level");
				return;
			}
		}
	}

	// Videos, cutscenes: watched for 3 s, then skipped with A by another player each time.
	if (bVideo || bCut)
	{
		if (s_rt.fPausedAt <= 0)
			s_rt.fPausedAt = s_rt.fSkipAt = fReal;
		if (fReal - s_rt.fSkipAt > 3.0f)
		{
			s_rt.fSkipAt = fReal;
			int nPad = -1;
			for (int k = 0; k < COOP_MAX_PLAYERS && nPad < 0; k++)
			{
				s_rt.nSkipPad = (s_rt.nSkipPad + 1) % COOP_MAX_PLAYERS;
				if (m_players[s_rt.nSkipPad].bActive)
					nPad = m_players[s_rt.nSkipPad].nPad >= 0 ? m_players[s_rt.nSkipPad].nPad : s_rt.nSkipPad;
			}
			TestPad(s_rt.nSkipPad, nPad < 0 ? 0 : nPad, COOP_PAD_A, 1.3f, 0, false);
		}
		return;
	}
	s_rt.fPausedAt = 0;
	if (!bGame || m_pGame->m_bMenuOverlay || m_bMenuOpen)
	{
		// The campaign's end: back in the main menu.
		if (s_rt.bWhole && s_rt.szWant.empty() && s_rt.nLevel >= 0 && !bGame && m_pGame->m_bMenuOverlay && !m_pGame->IsLoadingLevelFromFile())
		{
			if (s_rt.szLevel == "volcano")
			{
				if (s_rt.nStep < (int)s_rt.steps.size())
					RouteResult(RES_PASS, "the campaign is over: main menu");
				RouteLevelDone("real end");
				RouteStop("the campaign is over");
			}
		}
		return;
	}
	if (CoopNetWaiting())
		return;             // (online: the game stands till everybody is there)
	s_rt.fClock += fDt;

	// A new level or load.
	if (m_nLevelCounter != s_rt.nLevel)
	{
		string szNow = RouteLevelName(m_pGame->GetSystem()->GetIScriptSystem());
		if (!s_rt.bWhole)
		{
			if (!s_rt.steps.empty() && s_rt.nStep < (int)s_rt.steps.size())
				RouteResult(s_rt.steps[s_rt.nStep].nKind == RS_END ? RES_PASS : RES_FAIL, "the level is now " + szNow);
			RouteStop("");
			return;
		}
		s_rt.nLevel = m_nLevelCounter;
		bool bForced = s_rt.bForcedOff;
		s_rt.bForcedOff = false;
		s_walk.bOn = false;
		s_rt.nPhase = -1;
		s_rt.fPhaseAt = s_rt.fClock;
		bool bAgain = s_rt.bReal && s_real.bRestart && !s_rt.szLevel.empty();
		if (s_rt.bReal)
			s_real.ClearState();
		if (bAgain && szNow != s_rt.szLevel)
		{
			CoopTrack("ROUTE %s: the last checkpoint is in %s, from its first step again", s_rt.szLevel.c_str(), szNow.c_str());
			s_rt.szLevel = "";
			s_rt.steps.clear();
			s_rt.nFirst = 0;
			s_real.nSaveStep = 0;
		}
		else if (bAgain)
		{
			int nWas = s_rt.nStep;
			s_rt.nStep = min(s_rt.nStep, s_real.nSaveStep);
			s_rt.bEndForced = false;
			CoopTrack("ROUTE %s: back at the checkpoint, from step %d to step %d", szNow.c_str(), nWas + 1, s_rt.nStep + 1);
			if (++s_real.nSame >= 4 && !s_real.bHelp)
			{
				s_real.bHelp = true;
				s_real.nHelped++;
				CoopTrack("ROUTE %s: %d restarts at this checkpoint, god mode until the next one", szNow.c_str(), s_real.nSame);
			}
			s_rt.fStepAt = s_rt.fClock + 6.0f;
		}
		else if (!s_rt.szLevel.empty() && szNow == s_rt.szLevel)
		{
			CoopTrack("ROUTE %s: the level was loaded again at step %d", szNow.c_str(), s_rt.nStep + 1);
			if (++s_rt.nReloads > 2)
				RouteResult(RES_FAIL, "the level was loaded again three times");
			s_rt.fStepAt = s_rt.fClock + 6.0f;
		}
		else if (!s_rt.szLevel.empty())
		{
			// the level before is over
			bool bLast = s_rt.nStep >= (int)s_rt.steps.size() || s_rt.steps[s_rt.nStep].nKind == RS_END || RouteOnlyWaits(s_rt.nStep + 1);
			if (s_rt.nStep < (int)s_rt.steps.size() && bLast && !bForced)
				RouteResult(RES_PASS, "loads " + szNow);
			const char *szEnd = bForced ? "end FORCED" : (s_rt.bEndForced ? "end FORCED (the ending event was fired)" : (!bLast ? "ended by itself BEFORE the last step" : "real end"));
			while (s_rt.nStep < (int)s_rt.steps.size())
			{
				s_rt.fStepAt = s_rt.fClock;
				s_rt.szNote = "";
				RouteResult(RES_SKIPPED, "the level ended before it (" + szNow + " loaded)");
			}
			RouteLevelDone(szEnd);
			if (!s_rt.bChain)
			{
				RouteStop("one level played");
				return;
			}
		}
		return;
	}
	if (s_rt.bForcedOff)
	{
		// (a level end was fired: its fade and video come first)
		if (fReal - s_rt.fSaidAt > 90.0f)
		{
			RouteFire("next");
			s_rt.fSaidAt = fReal;
		}
		return;
	}

	// The first seconds of a level: everybody there, the intro over.
	if (s_rt.nPhase == -1)
	{
		bool bAll = true;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive && !GetPlayer(i == 0 ? GetP1Id() : m_players[i].id))
				bAll = false;
		float fIn = s_rt.fClock - s_rt.fPhaseAt;
		if (fIn < 6.0f || (!bAll && fIn < 30.0f))
			return;
		s_rt.nPhase = 0;
		if (!s_rt.szLevel.empty())
		{
			s_rt.bBegun = false;    // the same level again: this step from its beginning
			return;
		}
		s_rt.szLevel = RouteLevelName(m_pGame->GetSystem()->GetIScriptSystem());
		s_rt.fLevelAt = s_rt.fClock;
		s_real.nSaveStep = s_rt.nFirst;
		s_real.nSame = 0;
		s_real.bHelp = false;
		s_rt.nStep = 0;
		s_rt.bBegun = false;
		if (!RouteRead(s_rt.szLevel, s_rt.steps))
		{
			SRouteStep st;
			string szBad;
			RouteParse("wait 1", st, szBad);
			st.szLine = "no steps for this level";
			s_rt.steps.clear();
			s_rt.steps.push_back(st);
			s_rt.nFirst = 0;
		}
		else if (s_rt.nFirst > 0 && s_rt.nFirst < (int)s_rt.steps.size())
			s_rt.nStep = s_rt.nFirst;
		CoopTrack("ROUTE %s: LEVEL STARTED, %d player(s), %d of them on another PC, step %d first", s_rt.szLevel.c_str(), GetPlayerCount(), CoopNetRemoteCount(), s_rt.nStep + 1);
		if (CoopNetRemoteCount() < s_rt.nOnline)
		{
			string szGone = "ROUTE " + s_rt.szLevel + ": FAIL - a player from another PC did not come along into this level";
			CoopTrack("%s", szGone.c_str());
			RouteFileLine(szGone.c_str());
			s_rt.nCount[RES_FAIL]++;
			s_rt.nAll[RES_FAIL]++;
		}
		s_rt.nOnline = CoopNetRemoteCount();
	}
	if (s_rt.bReal && RouteReal(fDt))
	{
		s_rt.fStepAt += fDt;
		s_rt.fPhaseAt += fDt;
		s_rt.fHurtAt += fDt;
		return;
	}
	if (s_rt.nStep < (int)s_rt.steps.size())
	{
		int nBefore = s_rt.nStep;
		RouteStepTick();
		if (s_rt.nStep != nBefore)
			s_rt.fPhaseAt = s_rt.fClock;
		return;
	}
	if (!s_rt.bWhole)
	{
		RouteStop("");
		return;
	}
	// All steps played, but the level goes on: a little patience, then on by hand.
	if (s_rt.fClock - s_rt.fPhaseAt < 25.0f)
		return;
	CoopTrack("ROUTE %s: the level did not end by itself, forced to its end", s_rt.szLevel.c_str());
	if (++s_rt.nPushed > 3)
	{
		RouteStop("the level cannot be left");
		return;
	}
	RouteFileLine(("ROUTE " + s_rt.szLevel + ": the level did not end by itself, FORCED to its end").c_str());
	s_rt.nCount[RES_FORCED]++;
	s_rt.nAll[RES_FORCED]++;
	if (!s_rt.bChain)
	{
		RouteLevelDone("no end");
		RouteStop("one level played, its end did not come");
		return;
	}
	s_rt.fSaidAt = fReal;
	s_rt.bForcedOff = true;
	RouteFire("next");
}

//--------------------------------------------------------------------
// Tracker, every 10 s: frames per second and how fast each player really
// walks while their stick is pushed all the way.
//--------------------------------------------------------------------
void CCoopManager::TrackSpeed()
{
	static DWORD s_dwLast = 0;
	static float s_fSum = 0, s_fWorst = 0;
	static int s_nFrames = 0, s_nLevel = -1;
	static Vec3 s_vWas[COOP_MAX_PLAYERS];
	static bool s_bWas[COOP_MAX_PLAYERS];
	static float s_fWalk[COOP_MAX_PLAYERS], s_fTime[COOP_MAX_PLAYERS], s_fStood[COOP_MAX_PLAYERS], s_fSecD[COOP_MAX_PLAYERS], s_fSecT[COOP_MAX_PLAYERS], s_fBest[COOP_MAX_PLAYERS];
	DWORD dwNow = GetTickCount();
	float fDt = (dwNow - s_dwLast) * 0.001f;
	s_dwLast = dwNow;
	if (!g_bCoopTracker)
		return;
	if (s_nLevel != m_nLevelCounter || fDt > 2.0f)
	{
		// a level start or a pause: not counted
		s_nLevel = m_nLevelCounter;
		s_fSum = s_fWorst = 0;
		s_nFrames = 0;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			s_bWas[i] = false;
			s_fWalk[i] = s_fTime[i] = s_fStood[i] = s_fSecD[i] = s_fSecT[i] = s_fBest[i] = 0;
		}
		return;
	}
	s_fSum += fDt;
	s_nFrames++;
	if (fDt > s_fWorst)
		s_fWorst = fDt;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *p = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		int nPad = m_players[i].nPad;
		bool bWalk = p && nPad >= 0 && nPad < COOP_MAX_PADS && !p->m_pVehicle && !m_players[i].idRide && !m_players[i].bDowned && !m_players[i].bAiming;
		if (bWalk)
		{
			const SCoopPadState &pad = m_input.GetPad(nPad);
			bWalk = pad.lx * pad.lx + pad.ly * pad.ly > 0.8f * 0.8f;
		}
		Vec3 v = p ? p->GetEntity()->GetPos() : Vec3(0, 0, 0);
		if (bWalk && s_bWas[i])
		{
			float dx = v.x - s_vWas[i].x, dy = v.y - s_vWas[i].y;
			float d = sqrtf(dx * dx + dy * dy);
			if (d < 3.0f)      // (not a teleport)
			{
				s_fWalk[i] += d;
				s_fTime[i] += fDt;
				if (d < 0.3f * fDt)
					s_fStood[i] += fDt;
				s_fSecD[i] += d;
				s_fSecT[i] += fDt;
				if (s_fSecT[i] >= 1.0f)
				{
					s_fBest[i] = max(s_fBest[i], s_fSecD[i] / s_fSecT[i]);
					s_fSecD[i] = s_fSecT[i] = 0;
				}
			}
		}
		if (!bWalk)
			s_fSecD[i] = s_fSecT[i] = 0;
		s_bWas[i] = bWalk;
		s_vWas[i] = v;
	}
	if (s_fSum < 10.0f)
		return;
	string szWalk;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (s_fTime[i] > 0.5f)
		{
			char sz[120];
			_snprintf(sz, sizeof(sz), "; P%d walked %.1f m in %.1f s (best second %.1f m/s, %.1f s of it against something)", i + 1, s_fWalk[i], s_fTime[i], s_fBest[i], s_fStood[i]);
			sz[sizeof(sz) - 1] = 0;
			szWalk += sz;
		}
		s_fWalk[i] = s_fTime[i] = s_fStood[i] = s_fBest[i] = 0;
	}
	CoopTrack("speed: %.0f fps on average, slowest frame %.0f fps%s", s_nFrames / s_fSum, s_fWorst > 0 ? 1.0f / s_fWorst : 0.0f, szWalk.c_str());
	s_fSum = s_fWorst = 0;
	s_nFrames = 0;
}

#endif // FC_LOCAL_COOP
