//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, vehicles a joined player drives, and guns they use.
//
// The driver's own PC moves the vehicle (the game's own physics there, no waiting
// for the host), and says with every command where it is. The host moves the same
// vehicle along that path, a tenth of a second behind, so its
// passengers, the enemies and everybody else's PC see it there; the driver gets no
// place for it from the host. All else (damage, seats, who gets in) stays the host's.
// When the host itself moves the vehicle (level event), it tells the driver.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopInput.h"
#include "CoopOnline.h"
#include "CoopNetDrive.h"
#include "CoopNetCouch.h"
#include "CoopNetSave.h"
#include "Game.h"
#include "XServer.h"
#include "XClient.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include <IEntitySystem.h>
#include <IScriptSystem.h>
#include <IPhysics.h>

static const float kDriveOld   = 0.5f;    // seconds: older news do not move the vehicle
static const float kDriveSnap  = 4.0f;    // metres off: put there at once
static const float kHostMoved  = 4.0f;    // metres it jumped here by itself: the host's own move
static const float kDriverGone = 3.0f;    // seconds without a word: somebody else may drive

// Host: who was at the wheel or gun when their PC went silent (NetDriverGone) gets that seat
// back when it answers again and nobody took it.
struct SSeatBack { EntityId idVeh, idBody; int nLevel; float fSince; };
static SSeatBack s_seatBack[COOP_MAX_PLAYERS];
static const float kBrakeAfter = 1.0f;    // seconds without a word: their vehicle is slowed down
static const float kBrakeFor   = 20.0f;   // seconds at most

static const float kPathBehind = 0.1f;    // seconds the host shows a driven vehicle late (even steps, whatever the network does)
static const float kPathAhead  = 0.25f;   // seconds it goes on by itself when nothing new comes
static const int   kPathPoints = 24;

struct SDrivePoint
{
	float t;                  // the driver's clock
	Vec3  vPos, vAng, vVel, vRot;
};

struct SDrive                 // host, by co-op slot
{
	SDrivePoint path[kPathPoints];   // oldest first
	int      nPath;
	bool     bOnPath;
	float    fPlay;           // where on it we are (the driver's clock)
	float    fClock;          // our clock then
	float    fNewestAt;       // our clock when the newest point came
	Vec3     vOff, aOff;      // still to go: a correction, faded out
	float    fMaxGap, fMaxFrame;
	void ClearPath()
	{
		nPath = 0;
		bOnPath = false;
		fPlay = fClock = fNewestAt = 0;
		vOff = aOff = Vec3(0, 0, 0);
	}
	EntityId id;              // 0 = drives nothing
	Vec3     vPos, vAng, vVel, vRot;
	float    fAt;
	EntityId idMine;          // the vehicle vMine belongs to
	Vec3     vMine;           // where we left it
	float    fMineAt;
	float    fWait;           // the host moved it: till then the driver's place does not count
	Vec3     vTold;           // where the host put it
	float    fNear;           // metres: nearer than this to vTold, and they have heard of it
	EntityId idBegun;         // the vehicle this drive began with (the driver's first place was compared)
	float    fHealth, fHealthAt;
	EntityId idGun;           // sent: the gun they stand at
	float    fMaxOff;
	int      nSnaps;
	void Clear()
	{
		id = idMine = idGun = 0;
		vPos = vAng = vVel = vRot = vMine = Vec3(0, 0, 0);
		fAt = fMineAt = fWait = fHealthAt = fMaxOff = 0;
		fHealth = -1.0f;
		vTold = Vec3(0, 0, 0);
		fNear = 0;
		idBegun = 0;
		nSnaps = 0;
		fMaxGap = fMaxFrame = 0;
		ClearPath();
	}
	SDrive() { Clear(); }
};
static SDrive s_drive[COOP_MAX_PLAYERS];
static EntityId s_idBrake[COOP_MAX_PLAYERS];   // host: vehicles whose driver's PC is gone
static float    s_fBrakeAt[COOP_MAX_PLAYERS];
static EntityId s_idGun[COOP_MAX_PLAYERS] = { 0 };       // client, by local slot: the gun they stand at, by the host
static bool     s_bGunSet[COOP_MAX_PLAYERS] = { false };
static float    s_fGunAt[COOP_MAX_PLAYERS] = { 0 };

static IEntity *DriveEntity(EntityId id)
{
	CXGame *pGame = CoopNetGame();
	IEntity *pEnt = pGame && id ? pGame->GetSystem()->GetIEntitySystem()->GetEntity(id) : 0;
	return pEnt && !pEnt->IsGarbage() ? pEnt : 0;
}

static CVehicle *DriveVehicle(IEntity *pEnt)
{
	CVehicle *pVeh = 0;
	if (!pEnt || !pEnt->GetContainer() || !pEnt->GetContainer()->QueryContainerInterface(CIT_IVEHICLE, (void **)&pVeh))
		return 0;
	return pVeh;
}

static bool Drives(CPlayer *pPlayer)
{
	return pPlayer && pPlayer->IsAlive() && pPlayer->GetVehicle() && pPlayer->GetVehicle()->GetEntity()
		&& pPlayer->m_stats.inVehicleState == CPlayer::PVS_DRIVER;
}

// (exact: CoopSeconds goes in steps of 16 ms, a third of a metre in a fast boat)
static float DriveClock()
{
	volatile float f = CoopNetGame()->GetSystem()->GetITimer()->GetAsyncCurTime();     // (volatile: see CoopSeconds)
	return f;
}

static bool Sane(const Vec3 &v, float fMax)
{
	// (a number that is none compares false)
	return fabsf(v.x) < fMax && fabsf(v.y) < fMax && fabsf(v.z) < fMax;
}

void CoopNetDriveClear()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		s_drive[i].Clear();
		s_idBrake[i] = 0;
		s_idGun[i] = 0;
		s_bGunSet[i] = false;
		s_fGunAt[i] = 0;
	}
}

//////////////////////////////////////////////////////////////////////
// The driver's PC.
//////////////////////////////////////////////////////////////////////
void CoopNetDriveWrite(CStream &stm, CPlayer *pPlayer)
{
	IEntity *pVeh = Drives(pPlayer) ? pPlayer->GetVehicle()->GetEntity() : 0;
	IPhysicalEntity *pPhys = pVeh ? pVeh->GetPhysics() : 0;
	pe_status_dynamics sd;
	bool bOn = pPhys && !pVeh->IsHidden() && pPhys->GetStatus(&sd);
	stm.Write(bOn);
	if (!bOn)
		return;
	stm.Write((unsigned int)pVeh->GetId());
	stm.Write(DriveClock());
	stm.Write(Vec3(pVeh->GetPos()));
	stm.Write(Vec3(pVeh->GetAngles()));
	stm.Write(Vec3(sd.v));
	stm.Write(Vec3(sd.w));
}

bool CoopNetDriveMsg(int nWhat, CStream &stm)
{
	unsigned int id = 0;
	if (nWhat == eWGun)
	{
		if (stm.Read(id))
		{
			int l = CoopNetForLocal();
			s_idGun[l] = (EntityId)id;
			s_bGunSet[l] = true;
			s_fGunAt[l] = 0;
			CoopTrack(id ? "online: at a mounted gun (%d)" : "online: at no mounted gun", (int)id);
		}
		return true;
	}
	if (nWhat == eWHealth)
	{
		float f = 0;
		if (stm.Read(id) && stm.Read(f))
		{
			CVehicle *pVeh = DriveVehicle(DriveEntity((EntityId)id));
			if (pVeh)
				pVeh->m_fEngineHealth = f;
		}
		return true;
	}
	if (nWhat == eWPlace)
	{
		Vec3 vPos, vAng;
		if (stm.Read(id) && stm.Read(vPos) && stm.Read(vAng))
		{
			IEntity *pEnt = DriveEntity((EntityId)id);
			if (pEnt)
			{
				pEnt->SetPos(vPos);
				pEnt->SetAngles(vAng);
				pe_action_set_velocity sv;
				sv.v = vectorf(0, 0, 0);
				sv.w = vectorf(0, 0, 0);
				if (pEnt->GetPhysics())
					pEnt->GetPhysics()->Action(&sv);
				CoopTrack("online: the host moved my vehicle to %.1f %.1f %.1f", vPos.x, vPos.y, vPos.z);
			}
		}
		return true;
	}
	return false;
}

// What is in the way of a boat that does not move: once in the log, and it is lifted a little.
struct SPush { EntityId id; Vec3 v; float fAt; bool bDone; SPush() : id(0), v(0, 0, 0), fAt(0), bDone(false) {} };
static SPush s_push[COOP_MAX_PLAYERS];

static void StuckBoat(SPush &p, IEntity *pVeh, float fNow)
{
	p.bDone = true;
	IPhysicalWorld *pWorld = CoopNetGame()->GetSystem()->GetIPhysicalWorld();
	Vec3 vLo, vHi, v = pVeh->GetPos();
	pVeh->GetBBox(vLo, vHi);
	pe_status_dynamics sd;
	bool bDyn = pVeh->GetPhysics()->GetStatus(&sd) != 0;
	string sz;
	IPhysicalEntity **ppList = 0;
	int n = pWorld->GetEntitiesInBox(vectorf(vLo), vectorf(vHi), ppList, ent_living | ent_rigid | ent_sleeping_rigid | ent_static | ent_independent);
	for (int i = 0; i < n && sz.size() < 200; i++)
	{
		if (ppList[i] == pVeh->GetPhysics())
			continue;
		IEntity *pE = (IEntity *)ppList[i]->GetForeignData(0);
		char szOne[96];
		_snprintf(szOne, sizeof(szOne), "%s%s (type %d)", sz.empty() ? "" : ", ", pE ? pE->GetName() : "scenery", (int)ppList[i]->GetType());
		szOne[sizeof(szOne) - 1] = 0;
		sz += szOne;
	}
	CoopTrack("online: %s does not move at %.2f %.2f %.2f with its driver pushing, mass %.0f, beside it: %s; lifted a little", pVeh->GetName(), v.x, v.y, v.z,
		bDyn ? sd.mass : 0.0f, sz.empty() ? "nothing" : sz.c_str());
	pVeh->SetPos(v + Vec3(0, 0, 0.3f));
}

static void ClientPushes(float fNow)
{
	for (int i = 0; i < COOP_MAX_PLAYERS && g_pCoop; i++)
	{
		SPush &p = s_push[i];
		EntityId id = i == 0 ? CoopNetGame()->m_pClient->GetPlayerId() : g_pCoop->GetSlot(i).id;
		IEntity *pEnt = i == 0 || g_pCoop->IsLocalPlayer(id) ? DriveEntity(id) : 0;
		CPlayer *pPlayer = 0;
		if (pEnt && pEnt->GetContainer())
			pEnt->GetContainer()->QueryContainerInterface(CIT_IPLAYER, (void **)&pPlayer);
		IEntity *pVeh = Drives(pPlayer) ? pPlayer->GetVehicle()->GetEntity() : 0;
		if (!pVeh || !pVeh->GetPhysics())
		{
			p.id = 0;
			continue;
		}
		Vec3 v = pVeh->GetPos();
		if (p.id != pVeh->GetId())
		{
			p.id = pVeh->GetId();
			p.bDone = false;
			p.v = v;
			p.fAt = fNow;
			char sz[80];
			_snprintf(sz, sizeof(sz), "if (Coop_NW_FreeChains) then Coop_NW_FreeChains(%d); end", (int)p.id);
			sz[sizeof(sz) - 1] = 0;
			CoopNetGame()->GetSystem()->GetIScriptSystem()->ExecuteBuffer(sz, strlen(sz));
		}
		CVehicle *pV = pPlayer->GetVehicle();
		CXEntityProcessingCmd &cmd = pV->CoopLastMove();
		bool bPush = cmd.CheckAction(ACTION_MOVE_FORWARD) || cmd.CheckAction(ACTION_MOVE_BACKWARD);
		if (!bPush || !pV->IsBoat() || !pV->m_btInWater || (v - p.v).Length() > 0.3f || fNow < p.fAt)
		{
			p.v = v;
			p.fAt = fNow;
		}
		else if (!p.bDone && fNow - p.fAt > 1.0f)
			StuckBoat(p, pVeh, fNow);
	}
}

void CoopNetDriveClient()
{
	CXGame *pGame = CoopNetGame();
	IScriptSystem *pSS = pGame->GetSystem()->GetIScriptSystem();
	float fNow = CoopSeconds();
	ClientPushes(fNow);
	for (int l = 0; l < COOP_MAX_PLAYERS; l++)
	{
		if (!s_bGunSet[l] || (s_fGunAt[l] > 0 && fNow - s_fGunAt[l] < 0.3f && fNow >= s_fGunAt[l]))
			continue;
		s_fGunAt[l] = fNow;
		SCoopLocalAs as(l);                  // (the gun turns the local player's look)
		if (l > 0 && as.m_nSlot != l)
			continue;                        // no body here yet
		char sz[128];
		_snprintf(sz, sizeof(sz), "if (Coop_NW_Gun) then Coop_NW_Gun(%d, %d); end", (int)pGame->m_pClient->GetPlayerId(), (int)s_idGun[l]);
		sz[sizeof(sz) - 1] = 0;
		pSS->ExecuteBuffer(sz, strlen(sz));
		if (!s_idGun[l])
			s_bGunSet[l] = false;            // off it: said once
	}
}

//////////////////////////////////////////////////////////////////////
// The host.
//////////////////////////////////////////////////////////////////////
// Where the driver's vehicle was at a moment of the driver's clock.
static void PathAt(const SDrive &d, float t, SDrivePoint &out)
{
	const SDrivePoint &last = d.path[d.nPath - 1];
	if (t >= last.t)
	{
		float f = min(t - last.t, kPathAhead);
		out = last;
		out.vPos = last.vPos + last.vVel * f;
		out.vAng.z = last.vAng.z + last.vRot.z * f * 57.29578f;
		return;
	}
	out = d.path[0];
	for (int i = 1; i < d.nPath; i++)
	{
		const SDrivePoint &a = d.path[i - 1], &b = d.path[i];
		if (t > b.t || t < a.t)
			continue;
		float fGap = b.t - a.t, u = fGap > 0.0001f ? (t - a.t) / fGap : 1.0f;
		Vec3 vMove = b.vPos - a.vPos;
		out = b;
		if (vMove.Length() > 3.0f + (a.vVel.Length() + b.vVel.Length()) * fGap)
			return;                          // (it was put somewhere else)
		float u2 = u * u, u3 = u2 * u;
		if (fGap < 0.3f)
			out.vPos = a.vPos + vMove * (3.0f * u2 - 2.0f * u3) + a.vVel * ((u3 - 2.0f * u2 + u) * fGap) + b.vVel * ((u3 - u2) * fGap);
		else
			out.vPos = a.vPos + vMove * u;
		out.vAng.x = a.vAng.x + CoopAngle180(b.vAng.x - a.vAng.x) * u;
		out.vAng.y = a.vAng.y + CoopAngle180(b.vAng.y - a.vAng.y) * u;
		out.vAng.z = a.vAng.z + CoopAngle180(b.vAng.z - a.vAng.z) * u;
		out.vVel = a.vVel + (b.vVel - a.vVel) * u;
		out.vRot = a.vRot + (b.vRot - a.vRot) * u;
		return;
	}
}

// It was shown at a, it belongs to b now: the difference fades out, no jump.
static void AddOff(SDrive &d, const SDrivePoint &a, const SDrivePoint &b)
{
	d.vOff = d.vOff + (a.vPos - b.vPos);
	d.aOff.x = CoopAngle180(d.aOff.x + a.vAng.x - b.vAng.x);
	d.aOff.y = CoopAngle180(d.aOff.y + a.vAng.y - b.vAng.y);
	d.aOff.z = CoopAngle180(d.aOff.z + a.vAng.z - b.vAng.z);
	if (d.vOff.Length() > kDriveSnap)
	{
		d.vOff = d.aOff = Vec3(0, 0, 0);
		d.nSnaps++;
	}
}

void CoopNetDriveRead(int nSlot, CStream &stm, CXServerSlot *pSlot)
{
	SDrive &d = s_drive[nSlot];
	bool bOn = false;
	unsigned int id = 0;
	Vec3 vPos, vAng, vVel, vRot;
	if (!stm.Read(bOn) || !bOn)
	{
		d.id = d.idBegun = 0;
		d.ClearPath();
		return;
	}
	float t = 0;
	if (!stm.Read(id) || !stm.Read(t) || !stm.Read(vPos) || !stm.Read(vAng) || !stm.Read(vVel) || !stm.Read(vRot))
		return;
	if (!Sane(vPos, 10000.0f) || !Sane(vAng, 100000.0f) || !Sane(vVel, 300.0f) || !Sane(vRot, 300.0f))
		return;
	if (!(fabsf(t) < 1e8f))
		return;
	if (d.id != (EntityId)id || (d.nPath && (t < d.path[d.nPath - 1].t - 2.0f || t > d.path[d.nPath - 1].t + 2.0f)))
		d.ClearPath();
	float fClock = DriveClock();
	if (!d.nPath || t > d.path[d.nPath - 1].t)
	{
		SDrivePoint was, is;
		if (d.bOnPath)
		{
			PathAt(d, d.fPlay, was);
			d.fMaxGap = max(d.fMaxGap, fClock - d.fNewestAt);
		}
		if (d.nPath == kPathPoints)
		{
			for (int i = 1; i < kPathPoints; i++)
				d.path[i - 1] = d.path[i];
			d.nPath--;
		}
		SDrivePoint &n = d.path[d.nPath++];
		n.t = t;
		n.vPos = vPos;
		n.vAng = vAng;
		n.vVel = vVel;
		n.vRot = vRot;
		d.fNewestAt = fClock;
		if (d.bOnPath)
		{
			PathAt(d, d.fPlay, is);
			AddOff(d, was, is);
		}
	}
	d.id = (EntityId)id;
	d.vPos = vPos;
	d.vAng = vAng;
	d.vVel = vVel;
	d.vRot = vRot;
	d.fAt = CoopSeconds();
}

static void SendPlace(int nSlot, IEntity *pVeh)
{
	CStream stm;
	stm.Write((unsigned char)eWPlace);
	stm.Write((unsigned int)pVeh->GetId());
	stm.Write(Vec3(pVeh->GetPos()));
	stm.Write(Vec3(pVeh->GetAngles()));
	CoopNetSend(nSlot, eNetWorld, stm);
}

// The host has put a vehicle somewhere else: its driver goes on from there. Until their
// PC has heard of it, what it says is still about the old place (4 to 10 m away it was
// taken for the new one before, and the vehicle went straight back).
static void TellPlace(SDrive &d, int nSlot, IEntity *pVeh)
{
	d.fWait = CoopSeconds() + 3.0f;
	d.vTold = pVeh->GetPos();
	d.fNear = max(1.0f, 0.5f * (d.vPos - d.vTold).Length());
	d.bOnPath = false;
	SendPlace(nSlot, pVeh);
}

void CoopNetDriveApply(int nSlot, CPlayer *pPlayer, CXServerSlot *pSlot)
{
	SDrive &d = s_drive[nSlot];
	IEntity *pVeh = Drives(pPlayer) ? pPlayer->GetVehicle()->GetEntity() : 0;
	float fNow = CoopSeconds();
	float fAge = fNow - d.fAt;
	if (!pVeh || pVeh->GetId() != d.id || pVeh->IsHidden() || !pVeh->GetPhysics() || !d.nPath || fAge < 0 || fAge > kDriveOld)
	{
		d.idMine = 0;
		d.bOnPath = false;
		if (pSlot)
			pSlot->CoopDrives(0, nSlot);
		return;                              // (rolls on here with nobody's keys, or stands)
	}
	float fStep = max(0.001f, min(0.2f, CoopNetGame()->GetSystem()->GetITimer()->GetFrameTime()));
	Vec3 vNow = pVeh->GetPos();
	// Moved by the host's own level since the last frame?
	if (d.idMine == d.id && fNow - d.fMineAt < 0.5f)
	{
		pe_status_dynamics sd;
		float fSpeed = pVeh->GetPhysics()->GetStatus(&sd) ? Vec3(sd.v).Length() : 0.0f;
		if ((vNow - d.vMine).Length() > kHostMoved + (fSpeed + d.vVel.Length()) * (fNow - d.fMineAt + fStep) * 2.0f)
		{
			TellPlace(d, nSlot, pVeh);
			CoopTrack("online: %s was moved here by the level, P%d is told", pVeh->GetName(), nSlot + 1);
		}
	}
	// A glider is lifted by the host's script when somebody boards it, before the first
	// word of its pilot's PC: they start from up here, not from the ground.
	if (d.idBegun != d.id)
	{
		d.idBegun = d.id;
		// (its raft would hang on to it here as well: boatpull came back on a taut chain and
		// tipped over under the host, run 381)
		char szFree[80];
		_snprintf(szFree, sizeof(szFree), "if (Coop_NW_FreeChains) then Coop_NW_FreeChains(%d); end", (int)d.id);
		szFree[sizeof(szFree) - 1] = 0;
		CoopNetGame()->GetSystem()->GetIScriptSystem()->ExecuteBuffer(szFree, strlen(szFree));
		if (stricmp(pVeh->GetEntityClassName(), "Paraglider") == 0 && vNow.z - d.vPos.z > 1.5f)
		{
			TellPlace(d, nSlot, pVeh);
			CoopTrack("online: %s starts %.1f m from where P%d's PC has it, P%d is told", pVeh->GetName(), (vNow - d.vPos).Length(), nSlot + 1, nSlot + 1);
		}
	}
	if (pVeh->GetScriptObject() && stricmp(pVeh->GetEntityClassName(), "Paraglider") == 0)
		pVeh->GetScriptObject()->SetValue("NWDrivenAt", CoopNetGame()->GetSystem()->GetITimer()->GetCurrTime());
	d.idMine = d.id;
	d.fMineAt = fNow;
	d.vMine = vNow;
	if (pSlot)
		pSlot->CoopDrives(d.id, nSlot);
	if (d.fWait > fNow && d.fWait - fNow < 4.0f)
	{
		if ((d.vPos - d.vTold).Length() > d.fNear)
			return;                          // not heard of it yet
		d.fWait = 0;
	}
	// Along the driver's own path, a tenth of a second behind it.
	float fClock = DriveClock(), fPassed = fClock - d.fClock;
	d.fClock = fClock;
	float fWant = d.path[d.nPath - 1].t + (fClock - d.fNewestAt) - kPathBehind;
	if (!d.bOnPath || fPassed < 0 || fPassed > 2.0f)
		d.fPlay = fWant;
	else
	{
		d.fMaxFrame = max(d.fMaxFrame, fPassed);
		d.fPlay += fPassed;
		float fLate = fWant - d.fPlay;
		if (fabsf(fLate) > 0.5f)
		{
			SDrivePoint a, b;
			PathAt(d, d.fPlay, a);
			d.fPlay = fWant;
			PathAt(d, d.fPlay, b);
			AddOff(d, a, b);
		}
		else
			d.fPlay += fLate * min(1.0f, fPassed * 1.5f);
	}
	SDrivePoint pt;
	PathAt(d, d.fPlay, pt);
	if (!d.bOnPath)
	{
		// (from where it is here onto the path, softly)
		SDrivePoint here;
		here.vPos = vNow;
		here.vAng = pVeh->GetAngles();
		d.vOff = d.aOff = Vec3(0, 0, 0);
		AddOff(d, here, pt);
		d.bOnPath = true;
	}
	d.fMaxOff = max(d.fMaxOff, d.vOff.Length());
	float k = expf(-8.0f * max(0.0f, min(0.5f, fPassed)));
	d.vOff = d.vOff * k;
	d.aOff = d.aOff * k;
	Vec3 vTo = pt.vPos + d.vOff, aTo = pt.vAng + d.aOff, aNow = pVeh->GetAngles();
	if ((vTo - vNow).Length() > 0.004f)
	{
		vNow = vTo;
		pVeh->SetPos(vNow);
	}
	if (fabsf(CoopAngle180(aTo.x - aNow.x)) > 0.03f || fabsf(CoopAngle180(aTo.y - aNow.y)) > 0.03f || fabsf(CoopAngle180(aTo.z - aNow.z)) > 0.03f)
		pVeh->SetAngles(aTo);
	pe_action_set_velocity sv;
	sv.v = vectorf(pt.vVel);
	sv.w = vectorf(pt.vRot);
	pVeh->GetPhysics()->Action(&sv);
	d.vMine = vNow;
}

// Whoever comes in is told of their gun once, also that there is none.
void CoopNetDriveJoined(int nSlot)
{
	s_drive[nSlot].idGun = (EntityId)~0u;
}

// The driver's PC is gone: the vehicle comes to a stop by itself. (A boat has nothing
// that slows it past the map's edge, it went on for ever.)
static void Brake(int nSlot, float fNow)
{
	EntityId idWheel = CoopNetSilence(nSlot) > kBrakeAfter ? g_pCoop->NetWheelOf(nSlot) : 0;
	EntityId &id = s_idBrake[nSlot];
	if (idWheel && idWheel != id)
	{
		id = idWheel;
		s_fBrakeAt[nSlot] = fNow;
	}
	if (!id)
		return;
	IEntity *pEnt = DriveEntity(id);
	CVehicle *pVeh = DriveVehicle(pEnt);
	pe_status_dynamics sd;
	if (!pVeh || (!idWheel && pVeh->HasDriver()) || fNow < s_fBrakeAt[nSlot] || fNow - s_fBrakeAt[nSlot] > kBrakeFor
		|| !pEnt->GetPhysics() || !pEnt->GetPhysics()->GetStatus(&sd))
	{
		id = 0;                              // (somebody drives it again, or it had its time)
		return;
	}
	Vec3 v(sd.v), w(sd.w);
	float fFlat = sqrtf(v.x * v.x + v.y * v.y);
	if (fFlat < 0.3f)
	{
		if (!idWheel)
		{
			Vec3 vAt = pEnt->GetPos();
			CoopTrack("online: %s stands still at %.1f %.1f %.1f, its driver's PC is gone", pEnt->GetName(), vAt.x, vAt.y, vAt.z);
			id = 0;
		}
		return;
	}
	pe_action_set_velocity sv;
	sv.v = vectorf(v.x * 0.8f, v.y * 0.8f, v.z);     // (ten times a second)
	sv.w = vectorf(w * 0.8f);
	pEnt->GetPhysics()->Action(&sv);
}

void CoopNetDriveHost()
{
	float fNow = CoopSeconds();
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		SDrive &d = s_drive[i];
		const SCoopPlayer &p = g_pCoop->GetSlot(i);
		if (!p.bActive || !p.bRemote)
		{
			if (d.id || d.idGun)
				d.Clear();
			s_idBrake[i] = 0;
			continue;
		}
		Brake(i, fNow);
		// The driver or gunner is gone: the wheel and the gun are for the others.
		if (CoopNetSilence(i) > kDriverGone)
		{
			d.id = 0;
			d.idGun = 0;
			// (not while the game waits for them: nobody can drive now, and after a load they
			// come back a moment later, to the seat they were saved in, run 405)
			if (!CoopNetWaiting())
				g_pCoop->NetDriverGone(i);
			s_seatBack[i].fSince = 0;
			continue;
		}
		if (s_seatBack[i].idVeh && !CoopNetWaiting())
			g_pCoop->NetDriverBack(i);
		CXServerSlot *pSlot = CoopNetSlot(i);
		if (!pSlot)
			continue;
		if (!d.idMine || fabsf(fNow - d.fMineAt) > 0.3f)
			pSlot->CoopDrives(0, i);         // (not at the wheel: they get its place again)
		EntityId idGun = g_pCoop->NetGunOf(i, false);
		pSlot->CoopGun(g_pCoop->NetGunOf(i, true), i);     // (they turn it themselves)
		if (idGun != d.idGun)
		{
			d.idGun = idGun;
			CStream stm;
			stm.Write((unsigned char)eWGun);
			stm.Write((unsigned int)idGun);
			CoopNetSend(i, eNetWorld, stm);
		}
		CVehicle *pVeh = d.id ? DriveVehicle(DriveEntity(d.id)) : 0;
		if (!pVeh)
		{
			d.fHealth = -1.0f;
			if (d.fMaxOff > 0)
				CoopTrack("online: P%d stopped driving: at most %.2f m off here, put right at once %d times; longest wait for its place %.0f ms, longest frame here %.0f ms",
					i + 1, d.fMaxOff, d.nSnaps, d.fMaxGap * 1000.0f, d.fMaxFrame * 1000.0f);
			d.fMaxOff = d.fMaxGap = d.fMaxFrame = 0;
			d.nSnaps = 0;
			continue;
		}
		if (pVeh->m_fEngineHealth != d.fHealth && (fNow - d.fHealthAt > 0.1f || fNow < d.fHealthAt))
		{
			d.fHealth = pVeh->m_fEngineHealth;
			d.fHealthAt = fNow;
			CStream stm;
			stm.Write((unsigned char)eWHealth);
			stm.Write((unsigned int)d.id);
			stm.Write(d.fHealth);
			CoopNetSend(i, eNetWorld, stm);
		}
	}
}

// The gun a player stands at; bAny = also one on a vehicle (the vehicle's seat gives that one).
EntityId CCoopManager::NetGunOf(int nSlot, bool bAny)
{
	CPlayer *pPlayer = m_players[nSlot].bActive ? GetPlayer(m_players[nSlot].id) : 0;
	if (!pPlayer || !pPlayer->m_pMountedWeapon || (pPlayer->m_pVehicle && !bAny))
		return 0;
	return pPlayer->m_pMountedWeapon->GetId();
}

EntityId CCoopManager::NetWheelOf(int nSlot)
{
	CPlayer *pPlayer = m_players[nSlot].bActive ? GetPlayer(m_players[nSlot].id) : 0;
	if (!pPlayer || !pPlayer->m_pVehicle || !pPlayer->m_pVehicle->GetEntity() || pPlayer->m_stats.inVehicleState != CPlayer::PVS_DRIVER)
		return 0;
	IEntity *pVeh = pPlayer->m_pVehicle->GetEntity();
	return stricmp(pVeh->GetEntityClassName(), "Paraglider") == 0 ? 0 : pVeh->GetId();
}

// (as in CoopManager.cpp: not yet put on a place)
static bool CoopNowhere(IEntity *pE)
{
	return !pE || (fabsf(pE->GetPos().x) < 1.0f && fabsf(pE->GetPos().y) < 1.0f);
}

bool CCoopManager::NetP1Lives()
{
	CPlayer *pP1 = GetPlayer(GetP1Id());
	return pP1 && pP1->IsAlive();
}

// Back after a lost connection: the body stood where it was, the others went on.
void CCoopManager::NetRegroup(int nSlot)
{
	SCoopPlayer &p = m_players[nSlot];
	CPlayer *pMe = p.bActive ? GetPlayer(p.id) : 0;
	if (!pMe || !pMe->IsAlive() || p.bDowned || p.idRide || pMe->m_pVehicle)
		return;                              // (in a seat they went along)
	Vec3 vMe = pMe->GetEntity()->GetPos();
	int nTo = -1;
	float fBest = 1e9f;
	IEntity *pTo = 0, *pVeh = 0;
	for (int j = 0; j < COOP_MAX_PLAYERS; j++)
	{
		CPlayer *pj = j != nSlot && m_players[j].bActive && !m_players[j].bDowned ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
		if (!pj || !pj->IsAlive() || CoopNowhere(pj->GetEntity()))
			continue;
		IEntity *pV = pj->m_pVehicle ? pj->m_pVehicle->GetEntity() : GetEntity(m_players[j].idRide);
		if (pV && stricmp(pV->GetEntityClassName(), "Paraglider") == 0)
			continue;
		float f = (pj->GetEntity()->GetPos() - vMe).Length();
		if (f < fBest)
		{
			fBest = f;
			nTo = j;
			pTo = pj->GetEntity();
			pVeh = pV;
		}
	}
	if (nTo < 0 || fBest < (pVeh ? 15.0f : 40.0f))
		return;
	Vec3 vTo;
	bool bIn = pVeh && StartRide(nSlot, pMe, pVeh, "back, the team drove on");
	if (!bIn)
	{
		if (IsHighUp(GetPlayer(pTo->GetId())))
			return;
		PlaceNextTo(pMe, pTo, vTo);
		CoopNetTellPlace(nSlot);
	}
	CoopTrack("online: P%d is back %.0f m from P%d: %s", nSlot + 1, fBest, nTo + 1, bIn ? "into their vehicle" : "put next to them");
}

//////////////////////////////////////////////////////////////////////
// The game waits: vehicles somebody sits in, or that still roll, stand where they are
// and go on with the same speed after it. A joined player's own PC holds the one they drive.
//////////////////////////////////////////////////////////////////////
struct SFrozen { EntityId id; Vec3 vPos, vAng, vVel, vRot; };
static std::vector<SFrozen> s_frozen;
static float s_fFreezeLook = 0;

static bool FreezeHere(CVehicle *pVeh)
{
	int nSlot = pVeh->m_DriverID ? g_pCoop->GetSlotOfEntity((EntityId)pVeh->m_DriverID) : -1;
	if (CoopNetClient())
		return nSlot >= 0 && (nSlot == 0 || g_pCoop->IsLocalPlayer((EntityId)pVeh->m_DriverID));
	return nSlot < 1 || !g_pCoop->GetSlot(nSlot).bRemote || CoopNetSilence(nSlot) > 1.0f;
}

void CoopNetFreeze(bool bOn)
{
	CXGame *pGame = CoopNetGame();
	if (!bOn)
	{
		for (size_t i = 0; i < s_frozen.size(); i++)
		{
			IEntity *pEnt = pGame->m_pClient ? DriveEntity(s_frozen[i].id) : 0;
			if (!DriveVehicle(pEnt) || !pEnt->GetPhysics() || s_frozen[i].vVel.Length() < 0.3f)
				continue;
			pe_action_set_velocity sv;
			sv.v = vectorf(s_frozen[i].vVel);
			sv.w = vectorf(s_frozen[i].vRot);
			pEnt->GetPhysics()->Action(&sv);
		}
		s_frozen.clear();
		s_fFreezeLook = 0;
		return;
	}
	if (!g_pCoop)
		return;
	float fNow = CoopSeconds();
	if (s_fFreezeLook <= 0 || fabsf(fNow - s_fFreezeLook) > 0.5f)
	{
		s_fFreezeLook = max(fNow, 0.001f);
		IEntityItPtr pIt = pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
		IEntity *pE;
		while (pIt && (pE = pIt->Next()) != 0)
		{
			CVehicle *pVeh = DriveVehicle(pE);
			pe_status_dynamics sd;
			if (!pVeh || pE->IsGarbage() || !pE->GetPhysics() || !FreezeHere(pVeh) || !pE->GetPhysics()->GetStatus(&sd))
				continue;
			if (!pVeh->HasDriver() && Vec3(sd.v).Length() < 1.0f)
				continue;
			bool bHave = false;
			for (size_t i = 0; i < s_frozen.size() && !bHave; i++)
				bHave = s_frozen[i].id == pE->GetId();
			if (bHave)
				continue;
			SFrozen f;
			f.id = pE->GetId();
			f.vPos = pE->GetPos();
			f.vAng = pE->GetAngles();
			f.vVel = sd.v;
			f.vRot = sd.w;
			s_frozen.push_back(f);
			CoopTrack("online: %s stands during the wait (%.1f m/s)", pE->GetName(), f.vVel.Length());
		}
	}
	for (size_t i = 0; i < s_frozen.size(); )
	{
		IEntity *pEnt = DriveEntity(s_frozen[i].id);
		CVehicle *pVeh = DriveVehicle(pEnt);
		if (!pVeh || !pEnt->GetPhysics() || !FreezeHere(pVeh))
		{
			s_frozen.erase(s_frozen.begin() + i);
			continue;
		}
		if ((Vec3(pEnt->GetPos()) - s_frozen[i].vPos).Length() > 0.002f)
			pEnt->SetPos(s_frozen[i].vPos);
		Vec3 a = pEnt->GetAngles();
		if (fabsf(CoopAngle180(a.x - s_frozen[i].vAng.x)) > 0.05f || fabsf(CoopAngle180(a.y - s_frozen[i].vAng.y)) > 0.05f || fabsf(CoopAngle180(a.z - s_frozen[i].vAng.z)) > 0.05f)
			pEnt->SetAngles(s_frozen[i].vAng);
		pe_action_set_velocity sv;
		sv.v = vectorf(0, 0, 0);
		sv.w = vectorf(0, 0, 0);
		pEnt->GetPhysics()->Action(&sv);
		i++;
	}
}

static const int kSolid = ent_terrain | ent_static;
// (leaves and other things a player walks through do not count)
static const int kSolidRay = rwi_stop_at_pierceable | rwi_ignore_noncolliding;

// Inside the scenery, below the ground, or with a wall between them and the vehicle?
bool CCoopManager::NetBadSpot(int nSlot, IEntity *pMe, IEntity *pVeh, const char *&szWhy)
{
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
	if (!p3D || !pWorld)
		return false;
	Vec3 v = pMe->GetPos(), vLo, vHi;
	pVeh->GetBBox(vLo, vHi);
	Vec3 vMid = (vLo + vHi) * 0.5f, vChest = v + Vec3(0, 0, 1.0f);
	p3D->CheckPhysicalized(v - Vec3(2, 2, 2), v + Vec3(2, 2, 2));
	ray_hit hit;
	IPhysicalEntity *pSkip1 = pVeh->GetPhysics(), *pSkip2 = pMe->GetPhysics();
	if (!p3D->GetVisAreaFromPos(vChest) && v.z < p3D->GetTerrainElevation(v.x, v.y) - 0.3f)
	{
		szWhy = "below the ground";
		return true;
	}
	// (a vehicle that has driven on meanwhile says nothing: hills lie between. A wall is in
	// the way from its middle and from its top, a bump in the ground only from its middle:
	// three false alarms in Training, run 351)
	Vec3 vTop(vMid.x, vMid.y, vHi.z);
	float fNear = 0.5f * max(vHi.x - vLo.x, vHi.y - vLo.y) + 3.5f;
	Vec3 vHead = v + Vec3(0, 0, 1.6f);
	if ((vChest - vMid).Length() < fNear
		&& pWorld->RayWorldIntersection(vectorf(vMid), vectorf(vChest - vMid), kSolid, kSolidRay, &hit, 1, pSkip1, pSkip2)
		&& pWorld->RayWorldIntersection(vectorf(vTop), vectorf(vHead - vTop), kSolid, kSolidRay, &hit, 1, pSkip1, pSkip2))
	{
		static char s_szHit[96];
		_snprintf(s_szHit, sizeof(s_szHit), "behind something solid (%s, %.1f of %.1f m on the way)", hit.bTerrain ? "the ground" : "scenery", hit.dist, (vHead - vTop).Length());
		s_szHit[sizeof(s_szHit) - 1] = 0;
		szWhy = s_szHit;
		return true;
	}
	// (leaning on a rock is fine, solid on two sides facing each other or in the body is not)
	int nSides = 0;
	bool bIn = false;
	for (int k = 0; k < 8; k++)
	{
		float a = (k & 3) * gf_PI * 0.5f;
		if (pWorld->RayWorldIntersection(vectorf(v + Vec3(0, 0, k < 4 ? 0.7f : 1.5f)), vectorf(Vec3(0.3f * cry_cosf(a), 0.3f * cry_sinf(a), 0)), kSolid, kSolidRay, &hit, 1, pSkip1, pSkip2))
		{
			nSides |= 1 << (k & 3);
			bIn = bIn || hit.dist < 0.12f;
		}
	}
	if (nSides)
	{
		szWhy = (bIn || (nSides & 5) == 5 || (nSides & 10) == 10) ? "stuck in something solid" : "against something solid";
		return true;
	}
	for (int j = 0; j < COOP_MAX_PLAYERS; j++)
	{
		CPlayer *pj = m_players[j].bActive && j != nSlot ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
		if (!pj || !pj->GetEntity() || pj->m_pVehicle || m_players[j].idRide)
			continue;
		Vec3 d = pj->GetEntity()->GetPos() - v;
		if (fabsf(d.z) < 1.5f && d.x * d.x + d.y * d.y < 0.5f * 0.5f)
		{
			szWhy = "inside another player";
			return true;
		}
	}
	return false;
}

// A vehicle on its side or roof puts everybody out at its seats' exits, which can then
// be in the ground or a rock. The host looks at the place right after, moves them beside
// the vehicle if it is bad, and their own PC is told (run 325, Fort: the joiner's camera
// stood in the scenery).
void CCoopManager::NetCheckOut()
{
	static EntityId s_idIn[COOP_MAX_PLAYERS] = { 0 };
	if (!CoopNetHosting())
	{
		memset(s_idIn, 0, sizeof(s_idIn));
		return;
	}
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &p = m_players[i];
		CPlayer *pMe = p.bActive ? GetPlayer(i == 0 ? GetP1Id() : p.id) : 0;
		IEntity *pEnt = pMe ? pMe->GetEntity() : 0;
		EntityId idWas = s_idIn[i];
		s_idIn[i] = !pEnt ? 0 : p.idRide ? p.idRide : (pMe->m_pVehicle && pMe->m_pVehicle->GetEntity()) ? pMe->m_pVehicle->GetEntity()->GetId() : 0;
		if (!idWas || s_idIn[i] || !pEnt || !pMe->IsAlive() || p.bDowned || IsCutscene())
			continue;
		IEntity *pVeh = GetEntity(idWas);
		if (!pVeh || pVeh->IsGarbage() || stricmp(pVeh->GetEntityClassName(), "Paraglider") == 0)
			continue;
		Vec3 vWas = pEnt->GetPos();
		float fSurface = 0;
		if ((vWas - pVeh->GetPos()).Length() > 12.0f || OverWater(vWas, pEnt, fSurface))
			continue;                        // (moved by the level, or swimming)
		const char *szWhy = "";
		if (!NetBadSpot(i, pEnt, pVeh, szWhy))
			continue;
		Vec3 vLo, vHi, vOut;
		pVeh->GetBBox(vLo, vHi);
		float fHalf = 0.5f * max(vHi.x - vLo.x, vHi.y - vLo.y);
		static const float kDeg[8] = { 90.0f, -90.0f, 135.0f, -135.0f, 45.0f, -45.0f, 180.0f, 0.0f };
		bool bFound = false;
		bool bOnly = m_bSpotOnlyPreferred;
		m_bSpotOnlyPreferred = true;
		// (the first one with nothing between it and the vehicle, else the first one)
		Vec3 vAny;
		bool bAny = false;
		for (int k = 0; k < 16 && !bFound; k++)
		{
			if (FindFreeSpot(pVeh, pEnt, kDeg[k & 7], min(fHalf, 5.0f) + (k < 8 ? 0.8f : 2.2f), vOut) < 0)
				continue;
			if (!bAny)
				vAny = vOut;
			bAny = true;
			const char *szNo = "";
			pEnt->SetPos(vOut);
			bFound = !NetBadSpot(i, pEnt, pVeh, szNo);
		}
		pEnt->SetPos(vWas);
		if (!bFound && bAny)
		{
			vOut = vAny;
			bFound = true;
		}
		m_bSpotOnlyPreferred = bOnly;
		if (!bFound)
			bFound = FindFloorNear((vLo + vHi) * 0.5f, i, vOut);
		if (bFound)
		{
			pEnt->SetPos(vOut);
			CoopNetTellPlace(i);
			CoopTrack("online: P%d got out of %s %s at %.1f %.1f %.1f, put at %.1f %.1f %.1f", i + 1, pVeh->GetName(), szWhy, vWas.x, vWas.y, vWas.z, vOut.x, vOut.y, vOut.z);
		}
		else
			CoopTrack("online: P%d got out of %s %s at %.1f %.1f %.1f, no free place found", i + 1, pVeh->GetName(), szWhy, vWas.x, vWas.y, vWas.z);
	}
}

// Nothing heard from the driver or gunner: they ride along till they are back, so the
// wheel or gun is free (also with nobody else in it: somebody beside it could not take it).
void CCoopManager::NetDriverGone(int nSlot)
{
	CPlayer *pPlayer = GetPlayer(m_players[nSlot].id);
	if (!pPlayer || !pPlayer->IsAlive() || m_players[nSlot].bDowned)
		return;
	if (!pPlayer->m_pVehicle)
	{
		if (pPlayer->m_pMountedWeapon)
			LeaveMountedGun(nSlot, pPlayer, "their PC is gone");
		return;
	}
	if (pPlayer->m_stats.inVehicleState != CPlayer::PVS_DRIVER && pPlayer->m_stats.inVehicleState != CPlayer::PVS_GUNNER)
		return;
	IEntity *pVeh = pPlayer->m_pVehicle->GetEntity();
	bool bGlider = pVeh && stricmp(pVeh->GetEntityClassName(), "Paraglider") == 0;
	if (bGlider || !pVeh)
		return;                              // (they stay where they are)
	char sz[160];
	int nBody = (int)pPlayer->GetEntity()->GetId();
	_snprintf(sz, sizeof(sz), "if (Coop_NoteSeat) then Coop_NoteSeat(%d); end if (Coop_LeaveVehicle) then Coop_LeaveVehicle(%d); end", nBody, nBody);
	sz[sizeof(sz) - 1] = 0;
	RunScript(sz);
	bool bOut = !pPlayer->m_pVehicle;
	bool bRides = bOut && StartRide(nSlot, pPlayer, pVeh, "their PC is gone, the seat is free", true);
	CoopTrack("online: P%d is gone at the wheel or gun of %s: %s", nSlot + 1, pVeh->GetName(), !bOut ? "could not get them out" : bRides ? "rides along" : "beside it");
	SSeatBack &s = s_seatBack[nSlot];
	s.idVeh = bRides ? pVeh->GetId() : 0;
	s.idBody = (EntityId)nBody;
	s.nLevel = m_nLevelCounter;
	s.fSince = 0;
}

// Their PC answers again after a standstill (run 416: they stayed a passenger of the car they
// had driven, with nobody at the wheel). A second later, so that their PC has the car where it
// is here before it says where the car is.
void CCoopManager::NetDriverBack(int nSlot)
{
	SSeatBack &s = s_seatBack[nSlot];
	SCoopPlayer &p = m_players[nSlot];
	CPlayer *pPlayer = GetPlayer(p.id);
	IEntity *pVeh = GetEntity(s.idVeh);
	if (!pPlayer || !pVeh || s.nLevel != m_nLevelCounter || p.id != s.idBody || p.idRide != s.idVeh || p.bDowned || !pPlayer->IsAlive())
	{
		s.idVeh = 0;                         // (out, down or another level: over)
		return;
	}
	float fNow = CoopSeconds();
	if (CoopNetSilence(nSlot) > 0.5f || s.fSince <= 0 || s.fSince > fNow)
	{
		s.fSince = fNow;
		return;
	}
	if (fNow - s.fSince < 1.0f)
		return;
	s.idVeh = 0;
	EndRide(nSlot, pPlayer, "their PC is back", false);
	int nSeat = TakeGameSeat(nSlot, pPlayer, pVeh, "their PC is back", false);
	if (!nSeat)
		StartRide(nSlot, pPlayer, pVeh, "no free seat", true);
	CoopTrack("online: P%d's PC is back: %s", nSlot + 1, nSeat == 4 ? "has the seat from before again" : nSeat ? "the seat is taken, has another one" : "rides along");
}

#endif // FC_LOCAL_COOP
