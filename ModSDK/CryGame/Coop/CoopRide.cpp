//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: players 2-4 riding along in vehicles, the
// development tracker's per-player checks, per-player HUD bars and small
// repairs after a load (flashlight beam).
//
// Riding: a vehicle has room for the game's own driver and gunner only (the
// boat takes no passengers), so players 2-4 ride along: held in the vehicle
// as its own seats hold players (bound to it, their walking physics paused),
// sitting, looking around freely. USE gets in near a vehicle that player 1
// (or another player) is in and gets out again; at the start of a level or
// after a load they are put into player 1's vehicle.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include "WeaponClass.h"
#include "XClient.h"
#include "CoopOnline.h"
#include "CoopNetWorld.h"
#include "CoopNetSave.h"
#include <IEntitySystem.h>
#include <IAgent.h>
#include <ICryAnimation.h>
#include <IScriptSystem.h>

static const float kRideUseRange   = 5.0f;   // metres from the vehicle's centre
static const float kRideAutoWindow = 8.0f;   // seconds after a spawn or load
static const float kRideEyeHeight  = 1.05f;  // seated eyes above the seat point when the head bone is not known

// The vehicle's own space, turned as the engine turns models and helpers.
static void RideAxes(IEntity *pVehicle, Vec3 &ax, Vec3 &ay, Vec3 &az)
{
	Matrix44 mat = Matrix44::CreateRotationZYX(-pVehicle->GetAngles() * gf_DEGTORAD);
	ax = mat.TransformPointOLD(Vec3(1, 0, 0));
	ay = mat.TransformPointOLD(Vec3(0, 1, 0));
	az = mat.TransformPointOLD(Vec3(0, 0, 1));
}

static Vec3 VehicleToWorld(IEntity *pVehicle, const Vec3 &vLocal)
{
	Vec3 ax, ay, az;
	RideAxes(pVehicle, ax, ay, az);
	return pVehicle->GetPos() + ax * vLocal.x + ay * vLocal.y + az * vLocal.z;
}

static Vec3 WorldToVehicle(IEntity *pVehicle, const Vec3 &vWorld)
{
	Vec3 ax, ay, az;
	RideAxes(pVehicle, ax, ay, az);
	Vec3 d = vWorld - pVehicle->GetPos();
	return Vec3(d.Dot(ax), d.Dot(ay), d.Dot(az));
}

// Player 1 rides along only online, when a joined player drives (on one screen they
// have the game's own seats). Their command is the client's: no walking or shooting then.
bool CoopNetP1Rides()
{
	return g_pCoop && CoopNetHosting() && g_pCoop->GetSlot(0).idRide != 0;
}

// The view angles a player's own command holds.
Vec3 &CCoopManager::RideLook(int nSlot)
{
	return nSlot == 0 && m_pGame->m_pClient ? m_pGame->m_pClient->m_PlayerProcessingCmd.GetDeltaAngles() : m_players[nSlot].cmd.GetDeltaAngles();
}

bool CCoopManager::IsRiding(EntityId id) const
{
	if (!IsCoopOn() || id == INVALID_WID)
		return false;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive && m_players[i].idRide && m_players[i].id == id)
			return true;
	return false;
}

// Where a rider sits (world position). Riders sit at the driver's height, as the
// driver does: player 2 beside the driver, players 3 and 4 side by side in front
// of them, one on each side of the vehicle.
Vec3 CCoopManager::RideSeatPos(IEntity *pVehicle, int nSeat)
{
	// The driver's place: a co-op player driving it, else the vehicle's driver point.
	Vec3 vDriver(0, -1.2f, 0.3f);
	bool bFound = false;
	for (int j = 0; j < COOP_MAX_PLAYERS && !bFound; j++)
	{
		CPlayer *pj = m_players[j].bActive ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
		if (pj && pj->m_pVehicle && pj->m_pVehicle->GetEntity() == pVehicle && pj->m_stats.inVehicleState == CPlayer::PVS_DRIVER)
		{
			// Only where a seat can be: at the very start the driver can still be
			// where they were before the game put them in (hundreds of metres off).
			Vec3 vLocalDriver = WorldToVehicle(pVehicle, pj->GetEntity()->GetPos());
			if (fabsf(vLocalDriver.x) < 3.0f && fabsf(vLocalDriver.y) < 5.0f && fabsf(vLocalDriver.z) < 3.0f)
			{
				vDriver = vLocalDriver;
				bFound = true;
			}
		}
	}
	// The driver's seat is remembered per vehicle: with nobody driving, the
	// riders keep their places (the vehicle's "driver" point is not where the
	// driver sits: riders hung a metre above the boat when player 1 got out).
	static EntityId s_seatVehicle[8] = { 0 };
	static Vec3 s_seatDriver[8];
	static int s_seatLeft[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };   // driver's side (1 left, 0 right, -1 not known)
	int nCache = -1;
	for (int c = 0; c < 8 && nCache < 0; c++)
		if (s_seatVehicle[c] == pVehicle->GetId())
			nCache = c;
	if (bFound)
	{
		if (nCache < 0)
		{
			static int s_nNextCache = 0;
			nCache = s_nNextCache;
			s_nNextCache = (s_nNextCache + 1) % 8;
			s_seatVehicle[nCache] = pVehicle->GetId();
			s_seatLeft[nCache] = -1;
		}
		s_seatDriver[nCache] = vDriver;
	}
	else if (nCache >= 0)
		vDriver = s_seatDriver[nCache];
	else
		vDriver = Vec3(-0.19f, -0.68f, 0.38f);   // where player 1 sits in the inflatable boat
	// The driver sits at the back: the front is the other way along the vehicle.
	float fFront = (vDriver.y <= 0) ? 1.0f : -1.0f;
	// The vehicle's size in its own space keeps the places inside it.
	Vec3 vLo(0, 0, 0), vHi(0, 0, 0);
	pVehicle->GetLocalBBox(vLo, vHi);
	bool bBox = (vHi.x - vLo.x) > 1.0f && (vHi.y - vLo.y) > 1.5f;
	// Riders sit up on the boat's edge (its side tubes), facing the front:
	// seat 1 beside the driver on the other side; seat 2 in front of the driver
	// on their side; seat 3 in front of seat 1. The edges come from the boat's size.
	// coop_seat_edge / coop_seat_height / coop_seat_back tune all seats, and
	// coop_seat1..3 "x y z" (vehicle space) put one seat exactly.
	float fInset = coop_seat_edge ? coop_seat_edge->GetFVal() : 0.15f;
	float fUp = coop_seat_height ? coop_seat_height->GetFVal() : -0.15f;
	float fBack = coop_seat_back ? coop_seat_back->GetFVal() : 0.85f;
	float fEdgeR = bBox ? vHi.x - fInset : 0.75f;
	float fEdgeL = bBox ? vLo.x + fInset : -0.75f;
	// A driver in the middle (patrol boat) sways from side to side: the side
	// is kept until they are clearly on the other one.
	bool bDriverLeft = vDriver.x < 0.0f;
	if (nCache >= 0)
	{
		if (s_seatLeft[nCache] < 0 || fabsf(vDriver.x) > 0.25f)
			s_seatLeft[nCache] = bDriverLeft ? 1 : 0;
		bDriverLeft = s_seatLeft[nCache] == 1;
	}
	float fOther = bDriverLeft ? fEdgeR : fEdgeL;   // the side away from the driver
	float fOwn = bDriverLeft ? fEdgeL : fEdgeR;     // the driver's side
	Vec3 vLocal;
	// Cars, trucks and the forklift (not boats): the riders are on the back,
	// side by side across the rear (the front of a vehicle is its +y), a
	// little above the driver's seat; their real seats are taken first (see
	// StartRide), this is for a vehicle that is full.
	const char *szClass = pVehicle->GetEntityClassName();
	bool bBoat = szClass && (strstr(szClass, "Boat") || strstr(szClass, "boat") || strstr(szClass, "Zodiac"));
	bool bForklift = szClass && (strstr(szClass, "Forklift") || strstr(szClass, "forklift"));
	if (bForklift && bBox)
	{
		// The forklift is narrow: on its back the riders were in the driver's
		// head (b130, Archive: player 1's camera inside a rider). Two sit on the
		// forks in front, low (under the driver's eyes); the third on the
		// counterweight at the very back.
		float fFork = vHi.y - 0.45f;
		float fZ = vLo.z + 0.25f;
		if (nSeat == 0)      vLocal = Vec3(0.35f, fFork, fZ);
		else if (nSeat == 1) vLocal = Vec3(-0.35f, fFork, fZ);
		// (at the driver's seat height also with nobody driving: from the
		// default driver point it sat 0.8 m low, its camera in the forklift)
		else                 vLocal = Vec3((vLo.x + vHi.x) * 0.5f, vLo.y + 0.1f, vLo.z + 1.1f);
	}
	else if (!bBoat && bBox)
	{
		float fRear = vLo.y + 0.6f;
		float fZ = vDriver.z + 0.15f;
		if (nSeat == 0)      vLocal = Vec3(fEdgeR - 0.2f, fRear, fZ);
		else if (nSeat == 1) vLocal = Vec3(fEdgeL + 0.2f, fRear, fZ);
		else                 vLocal = Vec3((vLo.x + vHi.x) * 0.5f, fRear + 0.1f, fZ);
	}
	else switch (nSeat)
	{
	case 0:  vLocal = Vec3(fOther, vDriver.y, vDriver.z + fUp); break;
	// In front of the driver and of the first rider (behind them the riders hung
	// over the water at the stern and looked into the heads in front).
	case 1:  vLocal = Vec3(fOwn, vDriver.y + fFront * fBack, vDriver.z + fUp); break;
	default: vLocal = Vec3(fOther, vDriver.y + fFront * fBack, vDriver.z + fUp); break;
	}
	// The boat riders' sitting pose draws the body about half a metre towards
	// the boat's -x side of the seat point (b135/b136 Ally top-down shots: at
	// -0.80 the rider sat over the water, at -0.25 on the left tube, like the
	// +x riders at +0.73 on the right one): seats on that side move in.
	if (bBoat && vLocal.x < 0)
	{
		vLocal.x += 0.55f;
		if (vLocal.x > -0.1f)
			vLocal.x = -0.1f;
	}
	// The patrol boat (box about 2.8 m wide): the right-side rider at the box
	// edge hung their legs over the side (b136, Pier Boat4 at +1.23): in by
	// 0.4 m, on the deck.
	else if (bBoat && vLocal.x > 0 && bBox && (vHi.x - vLo.x) > 2.4f)
		vLocal.x -= 0.4f;
	ICVar *pExact = (nSeat >= 0 && nSeat < 3) ? coop_seat[nSeat] : 0;
	if (pExact && pExact->GetString() && pExact->GetString()[0])
	{
		float x, y, z;
		if (sscanf(pExact->GetString(), "%f %f %f", &x, &y, &z) == 3)
		{
			vLocal = Vec3(x, y, z);
			bBox = false;
		}
	}
	if (bBox)
	{
		// inside the boat, 30 cm from either end
		if (vLocal.y > vHi.y - 0.3f) vLocal.y = vHi.y - 0.3f;
		if (vLocal.y < vLo.y + 0.3f) vLocal.y = vLo.y + 0.3f;
		if (vLocal.z < vLo.z + 0.05f) vLocal.z = vLo.z + 0.05f;
	}
	// Logged whenever a seat's place changes (a new boat, or the settings
	// file was changed), with the values used now.
	static Vec3 s_vSeatLogged[3] = { Vec3(0, 0, 0), Vec3(0, 0, 0), Vec3(0, 0, 0) };
	static float s_fSeatLogTime[3] = { -100.0f, -100.0f, -100.0f };
	int nLog = CLAMP(nSeat, 0, 2);
	// (the driver's place moves a little all the time while driving: at most
	// one line per seat every 10 s, for a real change)
	if ((vLocal - s_vSeatLogged[nLog]).GetLength() > 0.1f && Now() - s_fSeatLogTime[nLog] > 10.0f)
	{
		s_vSeatLogged[nLog] = vLocal;
		s_fSeatLogTime[nLog] = Now();
		CoopTrack("seat %d: driver at %.2f %.2f %.2f, vehicle box %.2f %.2f %.2f - %.2f %.2f %.2f, place %.2f %.2f %.2f (vehicle space; edge %.2f height %.2f back %.2f)",
			nSeat + 1, vDriver.x, vDriver.y, vDriver.z, vLo.x, vLo.y, vLo.z, vHi.x, vHi.y, vHi.z, vLocal.x, vLocal.y, vLocal.z, fInset, fUp, fBack);
	}
	return VehicleToWorld(pVehicle, vLocal);
}

// Riders face the vehicle's front: the game seats its users turned round (180)
// in the vehicle's space, so the same here, in the world.
Vec3 CCoopManager::RideFacing(IEntity *pVehicle)
{
	return Vec3(0, 0, pVehicle->GetAngles().z + 180.0f);
}

// Online: a seated body takes no other animation (being hit played one, and everybody
// saw them jump up and sit down again).
void CoopRideLock(IEntity *pEnt, bool bLock)
{
	ICryCharInstance *pChar = pEnt && pEnt->GetCharInterface() ? pEnt->GetCharInterface()->GetCharacter(0) : 0;
	if (pChar)
		pChar->EnableStartAnimation(!bLock);
}

// The sitting pose: the vehicle's own seat animation (its driver's, which the
// game plays for player 1), then other seats' ones, then crouching. The first the
// character has is used.
bool CCoopManager::StartRideAnim(int nSlot, CPlayer *pPlayer, IEntity *pVehicle)
{
	SCoopPlayer &p = m_players[nSlot];
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	string szList[6];
	int n = 0;
	if (pSS)
	{
		char szCode[512];
		_snprintf(szCode, sizeof(szCode),
			"local v = System:GetEntity(%d); g_CoopSitA = nil; g_CoopSitB = nil; g_CoopSitC = nil;"
			"if (v) then "
			" if (v.driverT and v.driverT.sit_anim) then g_CoopSitA = v.driverT.sit_anim; end;"
			" if (v.gunnerT and v.gunnerT.sit_anim) then g_CoopSitB = v.gunnerT.sit_anim; end;"
			" if (v.passengersTT and v.passengersTT[1] and v.passengersTT[1].sit_anim) then g_CoopSitC = v.passengersTT[1].sit_anim; end;"
			"end;", (int)pVehicle->GetId());
		RunScript(szCode);
		const char *szNames[3] = { "g_CoopSitA", "g_CoopSitB", "g_CoopSitC" };
		for (int k = 0; k < 3; k++)
		{
			const char *sz = 0;
			if (pSS->GetGlobalValue(szNames[k], sz) && sz && sz[0])
				szList[n++] = sz;
		}
	}
	szList[n++] = "gunboat_driver_sit";
	szList[n++] = "buggy_passenger_sit";
	szList[n++] = "cidle";
	IEntity *pEnt = pPlayer->GetEntity();
	ICryCharInstance *pChar = pEnt->GetCharInterface() ? pEnt->GetCharInterface()->GetCharacter(0) : 0;
	if (pChar)
		pChar->EnableStartAnimation(true);
	for (int k = 0; k < n; k++)
	{
		if (pEnt->StartAnimation(0, szList[k].c_str(), 0, 0.15f))
		{
			if (p.szRideAnim != szList[k])
				CoopTrack("P%d vehicle: sitting animation '%s' (choice %d of %d)", nSlot + 1, szList[k].c_str(), k + 1, n);
			p.szRideAnim = szList[k];
			if (CoopNetOn())
				CoopRideLock(pEnt, true);
			return true;
		}
	}
	CoopTrack("P%d vehicle: no sitting animation could start (tried %s, ...)", nSlot + 1, szList[0].c_str());
	p.szRideAnim = "";
	return false;
}

// A vehicle a co-op player is in, close to this player.
IEntity *CCoopManager::FindRideVehicle(CPlayer *pPlayer, float fRange, bool bNeedCoopUser)
{
	IEntity *pBest = 0;
	float fBest = fRange;
	Vec3 vMe = pPlayer->GetEntity()->GetPos();
	for (int j = 0; j < COOP_MAX_PLAYERS; j++)
	{
		if (!m_players[j].bActive)
			continue;
		CPlayer *pj = GetPlayer(j == 0 ? GetP1Id() : m_players[j].id);
		if (!pj || pj == pPlayer || !pj->m_pVehicle || !pj->m_pVehicle->GetEntity())
			continue;
		IEntity *pV = pj->m_pVehicle->GetEntity();
		if (pV->IsGarbage())
			continue;
		float fDist = (pV->GetPos() - vMe).Length();
		if (fDist < fBest)
		{
			fBest = fDist;
			pBest = pV;
		}
	}
	return pBest;
}

// A free seat of the vehicle's own (gunner, then passengers; never the
// driver's): the game seats them as it seats player 1. 0 = none free.
int CCoopManager::TakeGameSeat(int nSlot, CPlayer *pPlayer, IEntity *pVehicle, const char *szWhy, bool bGun)
{
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	if (!pSS || !pVehicle || !pPlayer || pPlayer->m_pVehicle)
		return 0;
	pSS->SetGlobalValue("g_CoopSeatResult", 0);
	// Team members already in or riding this vehicle, and all active players:
	// a gun only the driver fires (Buggy) gets its own seat for the last one aboard.
	int nAboard = 0, nActive = 0;
	for (int j = 0; j < COOP_MAX_PLAYERS; j++)
	{
		if (!m_players[j].bActive)
			continue;
		nActive++;
		if (j == nSlot)
			continue;
		CPlayer *pj = GetPlayer(j == 0 ? GetP1Id() : m_players[j].id);
		if (m_players[j].idRide == pVehicle->GetId() || (pj && pj->m_pVehicle && pj->m_pVehicle->GetEntity() == pVehicle))
			nAboard++;
	}
	char szCode[240];
	_snprintf(szCode, sizeof(szCode), "if (Coop_TakeSeat) then g_CoopSeatResult = Coop_TakeSeat(%d, %d, %d, %d); end",
		(int)pVehicle->GetId(), (int)pPlayer->GetEntity()->GetId(), bGun ? 9 : nAboard, bGun ? 9 : nActive);
	RunScript(szCode);
	int nSeat = 0;
	CoopGetNumber(pSS, "g_CoopSeatResult", nSeat);
	if (nSeat > 0)
	{
		CryLogAlways("[Coop] P%d takes the %s seat of %s (%s)", nSlot + 1, nSeat == 1 ? "gunner" : (nSeat == 3 ? "gun" : nSeat == 4 ? "saved" : "passenger"), pVehicle->GetName(), szWhy);
		CoopTrack("P%d vehicle: took the game's %s seat of %s '%s' (%s)", nSlot + 1, nSeat == 1 ? "gunner" : (nSeat == 3 ? "gun" : nSeat == 4 ? "saved" : "passenger"),
			pVehicle->GetEntityClassName(), pVehicle->GetName(), szWhy);
	}
	return nSeat;
}

// Online the button arrives with the player's command (bit 0 = held, bit 1 = pressed just now).
static unsigned char s_nSeatKey[COOP_MAX_PLAYERS];

void CCoopManager::NoteSeatKey(EntityId id, bool bDown)
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive && (i == 0 ? GetP1Id() : m_players[i].id) == id)
		{
			if (!m_players[i].idRide)
				s_nSeatKey[i] = bDown ? 1 : 0;
			else if (bDown && !(s_nSeatKey[i] & 1))
				s_nSeatKey[i] = 3;
			else if (!bDown)
				s_nSeatKey[i] &= 2;
			return;
		}
}

// The seat change button for somebody riding along (no seat of the game's): a Buggy's free gun seat
// is one of the places, as for a player in a seat of the game (the game's own cycling).
bool CCoopManager::RideToGunSeat(int nSlot, CPlayer *pPlayer)
{
	SCoopPlayer &p = m_players[nSlot];
	IEntity *pVehicle = p.idRide ? GetEntity(p.idRide) : 0;
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	if (!pVehicle || !pSS || !pPlayer || p.bDowned)
		return false;
	pSS->SetGlobalValue("g_CoopSeatResult", 0);
	char szCode[160];
	_snprintf(szCode, sizeof(szCode), "if (Coop_GunSeatFree) then g_CoopSeatResult = Coop_GunSeatFree(%d); end", (int)pVehicle->GetId());
	RunScript(szCode);
	int nFree = 0;
	CoopGetNumber(pSS, "g_CoopSeatResult", nFree);
	if (!nFree)
		return false;
	EndRide(nSlot, pPlayer, "seat change to the gun", false);
	if (TakeGameSeat(nSlot, pPlayer, pVehicle, "seat change", true) == 3)
		return true;
	StartRide(nSlot, pPlayer, pVehicle, "no gun seat after all", true);   // back where they were
	return false;
}

bool CCoopManager::StartRide(int nSlot, CPlayer *pPlayer, IEntity *pVehicle, const char *szWhy, bool bAlong)
{
	if (VehicleWrecked(pVehicle))
		return false;
	SCoopPlayer &p = m_players[nSlot];
	if (nSlot < 0 || (nSlot == 0 && !CoopNetHosting()) || !pVehicle || pPlayer->m_pVehicle || p.idRide || p.bDowned || !pPlayer->IsAlive())
		return false;
	// Nobody rides along on a glider (each player has their own, see UpdateGliders).
	if (stricmp(pVehicle->GetEntityClassName(), "Paraglider") == 0)
		return false;
	LeaveMountedGun(nSlot, pPlayer, "into a vehicle");
	// The vehicle's own free seat first (a jeep has a gunner and 5 passengers,
	// the truck 9): riding along on it is for a full vehicle.
	if (!bAlong && TakeGameSeat(nSlot, pPlayer, pVehicle, szWhy) > 0)
	{
		p.fAutoRideUntil = 0;
		return true;
	}
	IEntity *pEnt = pPlayer->GetEntity();

	// Seats in the order players get on (Vortex, build 128): the first rider
	// beside the driver, the next ones in front of the driver and of the first
	// rider. Each keeps that seat while riding.
	int nSeat = 0;
	for (bool bTaken = true; bTaken && nSeat < 3; )
	{
		bTaken = false;
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
			if (j != nSlot && m_players[j].bActive && m_players[j].idRide == pVehicle->GetId() && m_players[j].nRideSeat == nSeat)
				bTaken = true;
		if (bTaken)
			nSeat++;
	}
	if (nSeat > 2)
		nSeat = max(0, nSlot - 1);

	// Hands free while riding (as the game's passengers); the weapon comes back on leaving.
	int nWeapon = pPlayer->GetSelectedWeaponId();
	p.nRideWeapon = nWeapon >= 0 ? nWeapon : p.nLastWeapon;
	if (nWeapon >= 0)
		pPlayer->SelectWeapon(-1, false);
	p.bAiming = false;
	p.bSprint = false;
	p.fZoom = 1.0f;
	pPlayer->m_bStayCrouch = false;

	// Held in the vehicle: walking physics paused, placed at their seat every
	// frame (UpdateRide), facing the front, sitting. Not bound to the vehicle:
	// the vehicle's scripts take anything bound to it for their driver.
	pPlayer->m_AnimationSystemEnabled = 0;
	pEnt->ActivatePhysics(false);
	pEnt->SetPos(RideSeatPos(pVehicle, nSeat));
	pEnt->SetAngles(RideFacing(pVehicle));
	pEnt->ResetAnimations(0);
	p.szRideAnim = "";
	p.nRideAnimTries = 0;
	StartRideAnim(nSlot, pPlayer, pVehicle);
	// The body does not twist after the look while seated (see
	// CPlayer::UpdateRotateHead): undo any twist it had.
	if (pPlayer->m_pBoneHead)   pPlayer->m_pBoneHead->ResetPlusRotation();
	if (pPlayer->m_pBoneNeck)   pPlayer->m_pBoneNeck->ResetPlusRotation();
	if (pPlayer->m_pBoneSpine)  pPlayer->m_pBoneSpine->ResetPlusRotation();
	if (pPlayer->m_pBoneSpine1) pPlayer->m_pBoneSpine1->ResetPlusRotation();
	if (pPlayer->m_pBoneSpine2) pPlayer->m_pBoneSpine2->ResetPlusRotation();
	pPlayer->m_LegRotation = false;
	// Looking to the front at first; the look then turns with the vehicle.
	RideLook(nSlot) = Vec3(0, 0, pVehicle->GetAngles().z + 180.0f);
	if (nSlot == 0)
	{
		pPlayer->m_stats.use_pressed = false;
		pPlayer->m_stats.firing = false;
		m_vP1Ride = pEnt->GetPos();
	}
	p.fRideYaw = pVehicle->GetAngles().z;

	p.idRide = pVehicle->GetId();
	p.nRideSeat = nSeat;
	p.fRideSince = Now();
	p.fAutoRideUntil = 0;
	p.fRideCheckAt = 0;
	// (The "Press USE to get out" prompt in the middle of their view says how to get out.)
	CryLogAlways("[Coop] P%d rides in %s (%s), seat %d", nSlot + 1, pVehicle->GetName(), szWhy, nSeat + 1);
	{
		Vec3 vSeat = RideSeatPos(pVehicle, nSeat), vLocal = WorldToVehicle(pVehicle, vSeat), vV = pVehicle->GetPos();
		CoopTrack("P%d vehicle: rides in %s '%s' (%s), seat %d, weapon %d put away; at %.2f %.2f %.2f (vehicle space %.2f %.2f %.2f), vehicle at %.2f %.2f %.2f yaw %.0f",
			nSlot + 1, pVehicle->GetEntityClassName(), pVehicle->GetName(), szWhy, nSeat + 1, p.nRideWeapon, vSeat.x, vSeat.y, vSeat.z,
			vLocal.x, vLocal.y, vLocal.z, vV.x, vV.y, vV.z, pVehicle->GetAngles().z);
	}
	return true;
}

void CCoopManager::EndRide(int nSlot, CPlayer *pPlayer, const char *szWhy, bool bPlaceOutside)
{
	SCoopPlayer &p = m_players[nSlot];
	if (!p.idRide)
		return;
	EntityId idVehicle = p.idRide;
	p.idRide = 0;
	p.fRideCheckAt = 0;
	IEntity *pVehicle = GetEntity(idVehicle);
	if (!pPlayer)
	{
		CoopTrack("P%d vehicle: ride ended (%s), player gone", nSlot + 1, szWhy);
		return;
	}
	IEntity *pEnt = pPlayer->GetEntity();

	// Out at the side with room (right, then left), else above the vehicle.
	Vec3 vOut = pEnt->GetPos() + Vec3(0, 0, 1.0f);
	if (pVehicle && !pVehicle->IsGarbage())
	{
		Vec3 vSeat = WorldToVehicle(pVehicle, RideSeatPos(pVehicle, p.nRideSeat));
		Vec3 vFrom = VehicleToWorld(pVehicle, vSeat + Vec3(0, 0, 1.0f));
		float fOut = vSeat.x >= 0 ? 2.2f : -2.2f;   // their own side first
		float s_side[2] = { fOut, -fOut };
		bool bFound = false;
		IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
		for (int k = 0; k < 2 && !bFound && bPlaceOutside; k++)
		{
			Vec3 vTo = VehicleToWorld(pVehicle, vSeat + Vec3(s_side[k], 0, 1.0f));
			ray_hit hit;
			IPhysicalEntity *pSkip = pVehicle->GetPhysics();
			if (!pWorld || !pWorld->RayWorldIntersection(vFrom, vTo - vFrom, ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable, &hit, 1, pSkip))
			{
				vOut = vTo;
				bFound = true;
			}
		}
		if (!bFound)
			vOut = VehicleToWorld(pVehicle, vSeat + Vec3(0, 0, 1.8f));
	}
	Vec3 vLook = RideLook(nSlot);
	pEnt->SetPos(vOut);
	pEnt->SetAngles(Vec3(0, 0, vLook.z));
	pEnt->ActivatePhysics(true);
	CoopRideLock(pEnt, false);
	pPlayer->m_AnimationSystemEnabled = 1;
	pEnt->ResetAnimations(0);
	pPlayer->CoopForceStand();
	if (p.nRideWeapon >= 0)
	{
		p.nLastWeapon = p.nRideWeapon;
		if (nSlot == 0)
			pPlayer->SelectWeapon(p.nRideWeapon);
		else
			p.fWeaponRefreshAt = Now();   // taken out in their own turn, as them
	}
	if (nSlot == 0 && !pPlayer->m_bFirstPerson)
		m_pGame->SetViewMode(false);
	p.nRideWeapon = -1;
	CryLogAlways("[Coop] P%d out of the vehicle (%s) at %.1f %.1f %.1f", nSlot + 1, szWhy, vOut.x, vOut.y, vOut.z);
	CoopTrack("P%d vehicle: out (%s) at %.1f %.1f %.1f", nSlot + 1, szWhy, vOut.x, vOut.y, vOut.z);
}

// A vehicle blown up (its script sets bExploded): riders jump off the wreck.
bool CCoopManager::VehicleWrecked(IEntity *pVehicle)
{
	IScriptObject *pSO = pVehicle ? pVehicle->GetScriptObject() : 0;
	if (!pSO)
		return false;
	int nExploded = 0;
	if (pSO->GetValue("bExploded", nExploded) && nExploded)
		return true;
	return false;
}

// A car or forklift in deep water (the game throws its driver and gunner out
// then): riders get off too. Boats are meant to be there.
bool CCoopManager::VehicleSunk(IEntity *pVehicle)
{
	const char *szClass = pVehicle ? pVehicle->GetEntityClassName() : 0;
	if (!szClass || strstr(szClass, "Boat") || strstr(szClass, "boat") || strstr(szClass, "Zodiac"))
		return false;
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	if (!p3D)
		return false;
	Vec3 v = pVehicle->GetPos();
	return v.z < p3D->GetWaterLevel(&v) - 0.6f;
}

// Each frame (player 1: online only): getting in on their own (after a spawn or load,
// into player 1's vehicle) and the vehicle going away under them.
void CCoopManager::UpdateRide(int nSlot, CPlayer *pPlayer)
{
	SCoopPlayer &p = m_players[nSlot];
	if (nSlot < 0 || (nSlot == 0 && !p.idRide))
		return;
	if (nSlot == 0 && !pPlayer->m_pVehicle && pPlayer->IsAlive())
	{
		// The level put player 1 somewhere else (nothing else moves a sitting body).
		Vec3 vNow = pPlayer->GetEntity()->GetPos();
		if ((vNow - m_vP1Ride).Length() > 3.0f)
		{
			EndRide(0, pPlayer, "the level moved player 1");
			pPlayer->GetEntity()->SetPos(vNow);
			return;
		}
		if (!CoopNetHosting())
		{
			EndRide(0, pPlayer, "not hosting any more");
			return;
		}
	}
	if (p.idRide && !pPlayer->m_pVehicle && (s_nSeatKey[nSlot] & 2))
	{
		s_nSeatKey[nSlot] &= 1;
		if (RideToGunSeat(nSlot, pPlayer))
			return;
	}
	if (p.idRide && pPlayer->m_pVehicle)
	{
		// A script put them into one of the game's own seats: that one counts. (Both at once
		// took the vehicle's gun away again on every frame and held them in the old seat.)
		CoopTrack("P%d vehicle: ride ended, they sit in the game's own seat now", nSlot + 1);
		p.idRide = 0;
		p.fRideCheckAt = 0;
		CoopRideLock(pPlayer->GetEntity(), false);
		pPlayer->m_AnimationSystemEnabled = 1;
		if (p.nRideWeapon >= 0)
			p.nLastWeapon = p.nRideWeapon;
		p.nRideWeapon = -1;
	}
	if (p.idRide)
	{
		IEntity *pVehicle = GetEntity(p.idRide);
		if (!pVehicle || pVehicle->IsGarbage())
			EndRide(nSlot, pPlayer, "vehicle gone");
		else if (!pPlayer->IsAlive() || p.bDowned)
			EndRide(nSlot, pPlayer, "down");
		else if (VehicleWrecked(pVehicle))
			EndRide(nSlot, pPlayer, "vehicle destroyed");
		else if (VehicleSunk(pVehicle))
			EndRide(nSlot, pPlayer, "vehicle in the water");
		else
		{
			// Keep sitting (the game's update may start other animations), in the
			// seat as the vehicle moves.
			pPlayer->m_AnimationSystemEnabled = 0;
			// Hands stay empty while riding: something (a load, the game's own
			// weapon logic) can take a gun out again; it is put away again and
			// given back on getting out.
			int nHeld = pPlayer->GetSelectedWeaponId();
			if (nHeld >= 0)
			{
				if (p.nRideWeapon < 0)
					p.nRideWeapon = nHeld;
				pPlayer->SelectWeapon(-1, false);
				static int s_nPutAway = 0;
				if (s_nPutAway++ < 30)
					CoopTrack("P%d vehicle: weapon %d was taken out while riding, put away again", nSlot + 1, nHeld);
			}
			IEntity *pEnt = pPlayer->GetEntity();
			pEnt->SetPos(RideSeatPos(pVehicle, p.nRideSeat));
			if (nSlot == 0)
			{
				// (without a word to the player: that would turn their look straight ahead)
				pEnt->SetAngles(RideFacing(pVehicle), false, false);
				m_vP1Ride = pEnt->GetPos();
			}
			else
				pEnt->SetAngles(RideFacing(pVehicle));
			// Still sitting? (Something can stop the pose; start it again, a few times.)
			ICryCharInstance *pChar = pEnt->GetCharInterface() ? pEnt->GetCharInterface()->GetCharacter(0) : 0;
			if (pChar && !p.szRideAnim.empty() && p.nRideAnimTries < 20)
			{
				const char *szCur = pChar->GetCurAnimation();
				if (!szCur || stricmp(szCur, p.szRideAnim.c_str()) != 0)
				{
					p.nRideAnimTries++;
					CoopTrack("P%d vehicle: pose was '%s', sitting again (%d)", nSlot + 1, szCur ? szCur : "none", p.nRideAnimTries);
					StartRideAnim(nSlot, pPlayer, pVehicle);
				}
			}
			// The look turns with the vehicle and is only the camera's (the body is not turned).
			Vec3 &a = RideLook(nSlot);
			float fYaw = pVehicle->GetAngles().z;
			float fTurn = fYaw - p.fRideYaw;
			fTurn = CoopAngle180(fTurn);
			a.z += fTurn;
			p.fRideYaw = fYaw;
			// The head turns, the seated body does not: the look stays within
			// what a seated person can see by turning their head (110 degrees
			// either side of the front, 70 up and down).
			float fRel = a.z - (fYaw + 180.0f);
			fRel = CoopAngle180(fRel);
			if (nSlot > 0 || pPlayer->m_bFirstPerson)     // (player 1's outside view goes all the way round)
			{
				if (fRel > 110.0f) fRel = 110.0f;
				if (fRel < -110.0f) fRel = -110.0f;
			}
			a.z = fYaw + 180.0f + fRel;
			a.x = CoopAngle180(a.x);
			if (a.x > 70.0f) a.x = 70.0f;
			if (a.x < -70.0f) a.x = -70.0f;
		}
		return;
	}
	if (p.fAutoRideUntil > 0)
	{
		// Online, while the game waits: the level event that puts player 1 into their boat (Fort, Boat)
		// is held until it goes on, so this counts from then. (The time ran out in the wait and the
		// newcomer stood on the bow.)
		if (CoopNetWaiting())
			p.fAutoRideUntil = Now() + 8.0f;
		if (Now() > p.fAutoRideUntil)
			p.fAutoRideUntil = 0;
		else
		{
			CPlayer *pP1 = GetPlayer(GetP1Id());
			if (CoopNetHosting())
			{
				// Player 1 rides along in a joined player's vehicle, or is down: into the team's.
				bool bUp = pP1 && pP1->IsAlive() && !m_players[0].bDowned;
				IEntity *pV = 0;
				for (int j = 0; j < COOP_MAX_PLAYERS && !pV && (j == 0 || !bUp); j++)
				{
					CPlayer *pj = j != nSlot && m_players[j].bActive && !m_players[j].bDowned ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
					if (pj && pj->IsAlive())
						pV = pj->m_pVehicle ? pj->m_pVehicle->GetEntity() : GetEntity(m_players[j].idRide);
				}
				if (pV && pPlayer->IsAlive() && !p.bDowned && !pPlayer->m_pVehicle)
					StartRide(nSlot, pPlayer, pV, "the team is in it");
			}
			else if (pP1 && pP1->m_pVehicle && pP1->m_pVehicle->GetEntity() && pPlayer->IsAlive() && !p.bDowned && !pPlayer->m_pVehicle)
				StartRide(nSlot, pPlayer, pP1->m_pVehicle->GetEntity(), "start with player 1");
		}
	}
}

//////////////////////////////////////////////////////////////////////
// Tracker: each player's state, logged when it changes.
//////////////////////////////////////////////////////////////////////
void CCoopManager::TrackPlayers()
{
	g_bCoopTracker = coop_tracker ? coop_tracker->GetIVal() != 0 : true;
	if (!g_bCoopTracker)
		return;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		if (!p.bActive)
			continue;
		CPlayer *pPlayer = GetPlayer(i == 0 ? GetP1Id() : p.id);
		if (!pPlayer)
			continue;
		int nHealth = pPlayer->m_stats.health, nArmor = pPlayer->m_stats.armor;
		if (nHealth != p.nTrkHealth || nArmor != p.nTrkArmor)
		{
			if (p.nTrkHealth != -999)
				CoopTrack("P%d health %d -> %d (max %d), armor %d -> %d%s", i + 1, p.nTrkHealth, nHealth, pPlayer->m_stats.maxHealth,
					p.nTrkArmor, nArmor, p.bDowned ? " [down]" : "");
			p.nTrkHealth = nHealth;
			p.nTrkArmor = nArmor;
		}
		int nAlive = pPlayer->IsAlive() ? 1 : 0;
		if (nAlive != p.nTrkAlive)
		{
			CoopTrack("P%d %s (entity %d '%s')", i + 1, nAlive ? "alive" : "DEAD", (int)pPlayer->GetEntity()->GetId(), pPlayer->GetEntity()->GetName());
			p.nTrkAlive = nAlive;
		}
		int nStance = (int)pPlayer->m_CurStance;
		if (nStance != p.nTrkStance)
		{
			static const char *s_names[] = { "none", "stand", "?", "stealth", "crouch", "prone", "relaxed", "swim", "?" };
			CoopTrack("P%d stance %s (%d), crouch %d prone %d stay-crouch %d", i + 1, (nStance >= 0 && nStance < 9) ? s_names[nStance] : "?",
				nStance, pPlayer->m_stats.crouch ? 1 : 0, pPlayer->m_stats.prone ? 1 : 0, pPlayer->m_bStayCrouch ? 1 : 0);
			p.nTrkStance = nStance;
		}
		int nLight = (pPlayer->m_bLightOn ? 1 : 0) | (pPlayer->m_pDynLight ? 2 : 0) | (pPlayer->m_stats.has_flashlight ? 4 : 0);
		if (nLight != p.nTrkLight)
		{
			CoopTrack("P%d flashlight: on %d, beam %s, has flashlight %d", i + 1, (nLight & 1) ? 1 : 0, (nLight & 2) ? "ready" : "MISSING",
				(nLight & 4) ? 1 : 0);
			p.nTrkLight = nLight;
		}
		int nVehicle = pPlayer->m_pVehicle ? (int)pPlayer->m_pVehicle->GetEntity()->GetId() : (p.idRide ? -(int)p.idRide : 0);
		if (nVehicle != p.nTrkVehicle)
		{
			if (pPlayer->m_pVehicle)
				CoopTrack("P%d vehicle: in the game's seat of %s (state %d)", i + 1, pPlayer->m_pVehicle->GetEntity()->GetName(),
					(int)pPlayer->m_stats.inVehicleState);
			else if (!p.idRide && p.nTrkVehicle != -999)
				CoopTrack("P%d vehicle: on foot", i + 1);
			p.nTrkVehicle = nVehicle;
		}
	}
}

void CCoopManager::ShotNearChain(IEntity *pShooter, const Vec3 &vFrom, const Vec3 &vDir, float fDist)
{
	if (m_bGuest)
		return;
	if (!pShooter || !IsCoopOn() || GetSlotOfEntity(pShooter->GetId()) < 0)
		return;
	char szCode[256];
	_snprintf(szCode, sizeof(szCode), "if (Coop_ShotNearChain) then Coop_ShotNearChain(%d, %.3f, %.3f, %.3f, %.5f, %.5f, %.5f, %.2f); end",
		(int)pShooter->GetId(), vFrom.x, vFrom.y, vFrom.z, vDir.x, vDir.y, vDir.z, fDist);
	szCode[sizeof(szCode) - 1] = 0;
	RunScript(szCode);
}

void CCoopManager::BlastNearChain(IEntity *pShooter, const Vec3 &vPos, float fRadius)
{
	if (m_bGuest)
		return;
	if (!pShooter || !IsCoopOn() || GetSlotOfEntity(pShooter->GetId()) < 0)
		return;
	char szCode[192];
	_snprintf(szCode, sizeof(szCode), "if (Coop_BlastNearChain) then Coop_BlastNearChain(%d, %.3f, %.3f, %.3f, %.2f); end",
		(int)pShooter->GetId(), vPos.x, vPos.y, vPos.z, fRadius);
	szCode[sizeof(szCode) - 1] = 0;
	RunScript(szCode);
}

void CCoopManager::TrackAIShot(IEntity *pShooter, IEntity *pHit, float fDist, int nHits)
{
	if (!g_bCoopTracker || !pShooter || !IsCoopOn() || GetPlayerCount() < 2)
		return;
	IAIObject *pAI = pShooter->GetAI();
	IPipeUser *pPipe = 0;
	IAIObject *pTarget = 0;
	if (pAI && pAI->CanBeConvertedTo(AIOBJECT_PIPEUSER, (void **)&pPipe) && pPipe)
		pTarget = pPipe->GetAttentionTarget();
	IEntity *pTargetEnt = (pTarget && pTarget->GetType() == AIOBJECT_PLAYER) ? (IEntity *)pTarget->GetAssociation() : 0;
	int nTargetSlot = pTargetEnt ? GetSlotOfEntity(pTargetEnt->GetId()) : -1;
	int nHitSlot = pHit ? GetSlotOfEntity(pHit->GetId()) : -1;
	if (nTargetSlot < 0 && nHitSlot < 0)
		return;
	// A line per shooter and second at most.
	static EntityId s_ids[32];
	static float s_times[32];
	static int s_n = 0;
	float fNow = Now();
	int k;
	for (k = 0; k < s_n; k++)
		if (s_ids[k] == pShooter->GetId())
			break;
	if (k == s_n)
	{
		if (s_n < 32)
			s_n++;
		else
			k = (int)(pShooter->GetId() % 32);
		s_ids[k] = pShooter->GetId();
		s_times[k] = -100.0f;
	}
	if (fNow - s_times[k] < 1.0f && fNow >= s_times[k])
		return;
	s_times[k] = fNow;
	CoopTrack("enemy %s fires at %s: ray hit %s%s (%.1f m, %d hits)", pShooter->GetName(),
		nTargetSlot >= 0 ? (nTargetSlot == 0 ? "P1" : (nTargetSlot == 1 ? "P2" : (nTargetSlot == 2 ? "P3" : "P4"))) : "not a player",
		pHit ? pHit->GetName() : "world/nothing", nHitSlot >= 0 ? " (a co-op player)" : "", fDist, nHits);
}

void CCoopManager::TrackHit(IEntity *pShooter, IEntity *pTarget, float fDamage)
{
	if (!g_bCoopTracker || !pTarget || !IsCoopOn())
		return;
	int nSlot = GetSlotOfEntity(pTarget->GetId());
	if (nSlot < 0)
		return;
	CPlayer *pPlayer = GetPlayer(pTarget->GetId());
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	string szState = "?";
	if (pSS && pTarget->GetScriptObject())
	{
		char szCode[256];
		_snprintf(szCode, sizeof(szCode), "local e = System:GetEntity(%d); g_CoopTrkState = (e and e.GetState and e:GetState()) or \"?\";",
			(int)pTarget->GetId());
		RunScript(szCode);
		const char *sz = 0;
		if (pSS->GetGlobalValue("g_CoopTrkState", sz) && sz)
			szState = sz;
	}
	CoopTrack("P%d hit by %s: %.1f damage (health %d, armor %d, state %s, riding %d, physics %s)", nSlot + 1,
		pShooter ? pShooter->GetName() : "?", fDamage, pPlayer ? pPlayer->m_stats.health : -1, pPlayer ? pPlayer->m_stats.armor : -1,
		szState.c_str(), IsRiding(pTarget->GetId()) ? 1 : 0, pTarget->GetPhysics() ? "yes" : "none");
}

//////////////////////////////////////////////////////////////////////
// Repairs for players 2-4 (and 1 where it applies).
//////////////////////////////////////////////////////////////////////
void CCoopManager::UpdatePlayerFixes(int nSlot, CPlayer *pPlayer)
{
	// Flashlight: the beam is made when the player's client side starts; a body
	// brought back by a checkpoint or save has none, so switching it on lit
	// nothing while the HUD said it was on. Make the beam the game makes.
	if (pPlayer->m_bLightOn && !pPlayer->m_pDynLight)
	{
		pPlayer->InitLight("Textures/Lights/gk_spotlight_lg.dds", "");
		CryLogAlways("[Coop] P%d flashlight beam made again", nSlot + 1);
		CoopTrack("P%d flashlight: beam was missing, made again", nSlot + 1);
	}
	// The HUD's flashlight icon follows the script's flag: keep it the same as the light.
	if (nSlot > 0)
	{
		IScriptObject *pSO = pPlayer->GetEntity()->GetScriptObject();
		if (pSO)
		{
			int nFlag = 0;
			int nWant = pPlayer->m_bLightOn ? 1 : 0;
			if (!pSO->GetValue("FlashLightActive", nFlag) || nFlag != nWant)
				pSO->SetValue("FlashLightActive", nWant);
		}
	}
}

//////////////////////////////////////////////////////////////////////
// HUD bars: the game's HUD eases its health, armor and stamina bars towards
// the player's values over time, keeping the eased values on the HUD itself.
// With a HUD per view these were one set for all players, pulled to each
// view's player in turn: bars half grey, never settling. Each player has their
// own set now.
//////////////////////////////////////////////////////////////////////
// (Coop_HudIn / Coop_HudOut in CoopLevel.lua.)

// Weapon each view's player had at its last HUD draw. The game opens the
// weapon strip from the weapon-select event, on the one shared HUD, for player
// 1 only: the strip then showed in every view with player 1's gun lit. Each
// view now opens its own strip when its own player's weapon changes.
static int s_nHudWeapon[COOP_MAX_PLAYERS] = { -2, -2, -2, -2 };

void CoopResetHudWeapons()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		s_nHudWeapon[i] = -2;
}

void CCoopManager::HudStateIn(int nSlot)
{
	bool bWeaponChanged = false;
	if (nSlot >= 0 && nSlot < COOP_MAX_PLAYERS)
	{
		CPlayer *pPlayer = GetPlayer((nSlot == 0) ? m_players[0].id : m_players[nSlot].id);
		int nWeapon = pPlayer ? pPlayer->GetSelectedWeaponId() : -2;
		if (s_nHudWeapon[nSlot] >= 0 && nWeapon >= 0 && nWeapon != s_nHudWeapon[nSlot])
		{
			bWeaponChanged = true;
			CoopTrack("P%d weapon %d -> %d (strip shown)", nSlot + 1, s_nHudWeapon[nSlot], nWeapon);
		}
		s_nHudWeapon[nSlot] = nWeapon;
	}

	// Stamina and breath bars: the game sets Hud.staminalevel / breathlevel from
	// player 1's script timer only, so every view showed player 1's stamina.
	CPlayer *pView = (nSlot >= 0 && nSlot < COOP_MAX_PLAYERS) ? GetPlayer((nSlot == 0) ? m_players[0].id : m_players[nSlot].id) : 0;
	// g_CoopHudSlot: whose view the HUD is drawing (player 1's screen layers only in view 1)
	char szCode[192];
	_snprintf(szCode, sizeof(szCode), "g_CoopHudSlot = %d; if (Coop_HudIn) then Coop_HudIn(%d, %d, %.3f, %.3f); end",
		nSlot + 1, nSlot + 1, bWeaponChanged ? 1 : 0, pView ? pView->m_StaminaTable.StaminaHUD : -1.0f, pView ? pView->m_StaminaTable.BreathHUD : -1.0f);
	szCode[sizeof(szCode) - 1] = 0;
	RunScript(szCode);
}

void CCoopManager::HudStateOut(int nSlot)
{
	char szCode[96];
	_snprintf(szCode, sizeof(szCode), "g_CoopHudSlot = nil; if (Coop_HudOut) then Coop_HudOut(%d); end", nSlot + 1);
	RunScript(szCode);
}

//////////////////////////////////////////////////////////////////////
// Grenades: thrown by whom, for the tracker. Whose blast it is comes from the
// grenade's own "shooterid" (CreateExplosion in ScriptObjectGame.cpp).
//////////////////////////////////////////////////////////////////////
void CCoopManager::OnGrenadeThrown(IEntity *pThrower)
{
	if (!pThrower || !IsCoopOn() || GetSlotOfEntity(pThrower->GetId()) < 0)
		return;
	static const char *s_kind[] = { "?", "rock", "hand grenade", "smoke grenade", "flare", "flashbang", "glow stick" };
	CPlayer *pPlayer = GetPlayer(pThrower->GetId());
	int nKind = pPlayer ? (int)pPlayer->m_stats.grenadetype : 0;
	CoopTrack("P%d threw a grenade (%s)", GetSlotOfEntity(pThrower->GetId()) + 1, s_kind[nKind > 0 && nKind < 7 ? nKind : 0]);
}

// What co-op players fire that flies (rockets, launched grenades): when it left,
// where it is a moment later, where it went off, or why nothing left.
struct SCoopShell { EntityId id; int nSlot; float fAt; int nSaid; Vec3 vFrom; };
static SCoopShell s_shells[8];
static int s_nShell = 0;

void CCoopManager::NoteLaunch(IEntity *pShooter, IEntity *pShell, const Vec3 &vDir)
{
	int n = pShooter && IsCoopOn() ? GetSlotOfEntity(pShooter->GetId()) : -1;
	if (n < 0 || !pShell)
		return;
	for (int i = 0; i < 8; i++)
		if (s_shells[i].id == pShell->GetId())
			s_shells[i].id = 0;     // (ids are used again)
	SCoopShell &s = s_shells[s_nShell];
	s_nShell = (s_nShell + 1) % 8;
	s.id = pShell->GetId();
	s.nSlot = n;
	s.fAt = Now();
	s.nSaid = 0;
	s.vFrom = pShell->GetPos();
	CoopTrack("shot: P%d launched a %s from %.1f %.1f %.1f, direction %.2f %.2f %.2f", n + 1, pShell->GetEntityClassName(),
		s.vFrom.x, s.vFrom.y, s.vFrom.z, vDir.x, vDir.y, vDir.z);
}

void CCoopManager::NoteNoLaunch(CPlayer *pPlayer, const WeaponInfo &wi, const WeaponParams &wp)
{
	static float s_fSaid[COOP_MAX_PLAYERS];
	int n = IsCoopOn() ? GetSlotOfEntity(pPlayer->GetEntity()->GetId()) : -1;
	float fNow = Now();
	if (n < 0 || (fNow >= s_fSaid[n] && fNow - s_fSaid[n] < 2.0f))
		return;
	const auto &t = pPlayer->m_stats;
	if (fNow >= wi.fireLastShot && fNow - wi.fireLastShot < wp.fFireRate)
		return;     // (between two shots)
	s_fSaid[n] = fNow;
	CoopTrack("shot: P%d holds fire, nothing launched: weapon %d, clip %d, spare %d, busy %.2f s, reloading %d, can fire %d, fire state %d (weapon wants %d), last shot %.1f s ago (rate %.2f / tap %.2f), swimming %d, shell '%s'",
		n + 1, (int)pPlayer->GetSelectedWeaponId(), (int)t.ammo_in_clip, (int)t.ammo, (float)t.weapon_busy, t.reloading ? 1 : 0, t.canfire ? 1 : 0,
		(int)t.FiringType, wp.fire_activation, fNow - wi.fireLastShot, wp.fFireRate, wp.fTapFireRate, pPlayer->IsSwimming() ? 1 : 0, wp.sProjectileClass.c_str());
}

void CCoopManager::NoteBlast(IEntity *pShooter, IEntity *pShell, const Vec3 &vPos)
{
	int n = pShooter && IsCoopOn() ? GetSlotOfEntity(pShooter->GetId()) : -1;
	if (n < 0)
		return;
	for (int i = 0; pShell && i < 8; i++)
		if (s_shells[i].id == pShell->GetId())
		{
			CoopTrack("shot: P%d's %s went off at %.1f %.1f %.1f, %.1f m from where it left, after %.2f s", n + 1, pShell->GetEntityClassName(),
				vPos.x, vPos.y, vPos.z, (vPos - s_shells[i].vFrom).Length(), Now() - s_shells[i].fAt);
			s_shells[i].id = 0;
			return;
		}
	CoopTrack("shot: a blast of P%d's at %.1f %.1f %.1f", n + 1, vPos.x, vPos.y, vPos.z);
}

void CCoopManager::UpdateShells()
{
	static const float s_when[] = { 0.3f, 1.5f, 4.0f };
	float fNow = Now();
	for (int i = 0; i < 8; i++)
	{
		SCoopShell &s = s_shells[i];
		if (!s.id)
			continue;
		if (fNow < s.fAt || s.nSaid >= 3)     // (another level, or told enough)
		{
			s.id = 0;
			continue;
		}
		if (fNow - s.fAt < s_when[s.nSaid])
			continue;
		s.nSaid++;
		IEntity *pE = GetEntity(s.id);
		if (!pE)
		{
			CoopTrack("shot: P%d's shell is gone after %.1f s without a blast", s.nSlot + 1, fNow - s.fAt);
			s.id = 0;
			continue;
		}
		Vec3 v = pE->GetPos();
		CoopTrack("shot: P%d's shell after %.1f s: at %.1f %.1f %.1f, %.1f m on its way", s.nSlot + 1, fNow - s.fAt, v.x, v.y, v.z, (v - s.vFrom).Length());
	}
}

#endif // FC_LOCAL_COOP
