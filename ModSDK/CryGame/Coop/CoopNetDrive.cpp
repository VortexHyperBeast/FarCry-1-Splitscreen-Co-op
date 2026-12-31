//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, vehicles a joined player drives, and guns they use.
//
// The driver's own PC moves the vehicle (the game's own physics there, no waiting
// for the host), and says with every command where it is. The host keeps the same
// vehicle rolling with the same keys and pulls it softly to that place, so its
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
static const float kBrakeAfter = 1.0f;    // seconds without a word: their vehicle is slowed down
static const float kBrakeFor   = 20.0f;   // seconds at most

struct SDrive                 // host, by co-op slot
{
	EntityId id;              // 0 = drives nothing
	Vec3     vPos, vAng, vVel, vRot;
	float    fAt;
	bool     bNew;
	EntityId idMine;          // the vehicle vMine belongs to
	Vec3     vMine;           // where we left it
	float    fMineAt;
	float    fWait;           // the host moved it: till then the driver's place does not count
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
		bNew = false;
		nSnaps = 0;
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
			CoopTrack(id ? "online: at a mounted gun (%d)" : "online: off the mounted gun", (int)id);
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

void CoopNetDriveClient()
{
	CXGame *pGame = CoopNetGame();
	IScriptSystem *pSS = pGame->GetSystem()->GetIScriptSystem();
	float fNow = CoopSeconds();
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
void CoopNetDriveRead(int nSlot, CStream &stm, CXServerSlot *pSlot)
{
	SDrive &d = s_drive[nSlot];
	bool bOn = false;
	unsigned int id = 0;
	Vec3 vPos, vAng, vVel, vRot;
	if (!stm.Read(bOn) || !bOn)
	{
		d.id = 0;
		return;
	}
	if (!stm.Read(id) || !stm.Read(vPos) || !stm.Read(vAng) || !stm.Read(vVel) || !stm.Read(vRot))
		return;
	if (!Sane(vPos, 10000.0f) || !Sane(vAng, 100000.0f) || !Sane(vVel, 300.0f) || !Sane(vRot, 300.0f))
		return;
	d.id = (EntityId)id;
	d.vPos = vPos;
	d.vAng = vAng;
	d.vVel = vVel;
	d.vRot = vRot;
	d.fAt = CoopSeconds();
	d.bNew = true;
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

void CoopNetDriveApply(int nSlot, CPlayer *pPlayer, CXServerSlot *pSlot)
{
	SDrive &d = s_drive[nSlot];
	IEntity *pVeh = Drives(pPlayer) ? pPlayer->GetVehicle()->GetEntity() : 0;
	float fNow = CoopSeconds();
	float fAge = fNow - d.fAt;
	if (!pVeh || pVeh->GetId() != d.id || pVeh->IsHidden() || !pVeh->GetPhysics() || fAge < 0 || fAge > kDriveOld)
	{
		d.idMine = 0;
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
			d.fWait = fNow + 3.0f;
			SendPlace(nSlot, pVeh);
			CoopTrack("online: %s was moved here by the level, P%d is told", pVeh->GetName(), nSlot + 1);
		}
	}
	d.idMine = d.id;
	d.fMineAt = fNow;
	d.vMine = vNow;
	if (pSlot)
		pSlot->CoopDrives(d.id, nSlot);
	if (d.fWait > fNow && d.fWait - fNow < 4.0f)
	{
		if ((d.vPos - vNow).Length() > 10.0f)
			return;                          // not heard of it yet
		d.fWait = 0;
	}
	float fAhead = min(fAge, 0.15f);
	Vec3 vWant = d.vPos + d.vVel * fAhead;
	Vec3 vOff = vWant - vNow;
	float fOff = vOff.Length();
	d.fMaxOff = max(d.fMaxOff, fOff);
	bool bSnap = fOff > kDriveSnap;
	if (bSnap)
		d.nSnaps++;
	float k = bSnap ? 1.0f : 1.0f - expf(-12.0f * fStep);
	if (fOff > 0.02f)
	{
		vNow = vNow + vOff * k;
		pVeh->SetPos(vNow);
	}
	Vec3 aNow = pVeh->GetAngles(), aOff;
	aOff.x = CoopAngle180(d.vAng.x - aNow.x);
	aOff.y = CoopAngle180(d.vAng.y - aNow.y);
	aOff.z = CoopAngle180(d.vAng.z + d.vRot.z * fAhead * 57.29578f - aNow.z);
	if (fabsf(aOff.x) > 0.3f || fabsf(aOff.y) > 0.3f || fabsf(aOff.z) > 0.3f)
		pVeh->SetAngles(aNow + aOff * k);
	if (d.bNew)
	{
		d.bNew = false;
		pe_action_set_velocity sv;
		sv.v = vectorf(d.vVel);
		sv.w = vectorf(d.vRot);
		pVeh->GetPhysics()->Action(&sv);
	}
	d.vMine = vNow;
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
			g_pCoop->NetDriverGone(i);
			continue;
		}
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
				CoopTrack("online: P%d stopped driving: at most %.2f m off here, put right at once %d times", i + 1, d.fMaxOff, d.nSnaps);
			d.fMaxOff = 0;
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
	char sz[96];
	_snprintf(sz, sizeof(sz), "if (Coop_LeaveVehicle) then Coop_LeaveVehicle(%d); end", (int)pPlayer->GetEntity()->GetId());
	sz[sizeof(sz) - 1] = 0;
	RunScript(sz);
	bool bOut = !pPlayer->m_pVehicle;
	bool bRides = bOut && StartRide(nSlot, pPlayer, pVeh, "their PC is gone, the seat is free", true);
	CoopTrack("online: P%d is gone at the wheel or gun of %s: %s", nSlot + 1, pVeh->GetName(), !bOut ? "could not get them out" : bRides ? "rides along" : "beside it");
}

#endif // FC_LOCAL_COOP
