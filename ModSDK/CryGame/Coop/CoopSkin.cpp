//////////////////////////////////////////////////////////////////////
// Far Cry co-op: a skin picked during the game shows at once.
//
// Nobody is made anew: only the model of the body is swapped (CoopChangeModel), so
// weapons, ammo, health, stance, seat and speed stay as they are. Every frame each
// player's body is compared with the skin they want (UpdateSkins), so all the ways a
// skin can differ end the same: picked on a co-op screen, an older look out of a save,
// somebody who comes back with another one, a pick from another PC.
// A body that is limp, dead or in a cutscene waits: it changes when that is over.
//
// Online: a joined PC tells the host its skin (one number), the host tells everybody
// what its bodies look like, and the joined PCs do the same swap on their copies.
//
// Tester: coop_event=skin:N (player N, next skin) or skin:N:K (skin K, 1-8);
//         coop_selftest=skins.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopOnline.h"
#include "CoopNetCouch.h"
#include "CoopSkin.h"
#include "Game.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include "WeaponClass.h"
#include "WeaponSystemEx.h"
#include <IEntitySystem.h>
#include <IScriptSystem.h>
#include <ICryAnimation.h>
#include <IPhysics.h>
#include <IConsole.h>
#include <windows.h>

void CoopTrack(const char *szFormat, ...);
float CoopSeconds();

//////////////////////////////////////////////////////////////////////
// The body.
//////////////////////////////////////////////////////////////////////

// The third-person weapon: 1 = it hangs on the body's hand, 0 = it does not, -1 = none in hand.
int CPlayer::CoopWeaponOnBody()
{
	ICryCharInstance *pChar = m_pEntity->GetCharInterface()->GetCharacter(PLAYER_MODEL_IDX);
	PlayerWeaponsItor it = m_mapPlayerWeapons.find(m_nSelectedWeaponID);
	if (!pChar || m_nSelectedWeaponID == -1 || it == m_mapPlayerWeapons.end())
		return -1;
	return it->second.hBindInfo && pChar->IsBindingValid(it->second.hBindInfo) ? 1 : 0;
}

bool CPlayer::CoopHands(Vec3 *pHands)
{
	m_pEntity->ForceCharacterUpdate(PLAYER_MODEL_IDX);
	ICryCharInstance *pChar = m_pEntity->GetCharInterface()->GetCharacter(PLAYER_MODEL_IDX);
	ICryBone *pL = pChar ? pChar->GetBoneByName("Bip01 L Hand") : 0;
	ICryBone *pR = pChar ? pChar->GetBoneByName("Bip01 R Hand") : 0;
	if (!pL || !pR)
		return false;
	pHands[0] = pL->GetBonePosition();
	pHands[1] = pR->GetBonePosition();
	return true;
}

bool CPlayer::CoopChangeModel(const string &model)
{
	IEntityCharacter *pIChar = m_pEntity->GetCharInterface();
	ICryCharInstance *pOld = pIChar ? pIChar->GetCharacter(PLAYER_MODEL_IDX) : 0;
	ICryCharManager *pManager = m_pGame->GetSystem()->GetIAnimationSystem();
	if (!pOld || !pManager)
		return false;
	// Loaded beside the old one first: when it cannot be, nothing has changed.
	ICryCharInstance *pTry = pManager->MakeCharacter(model.c_str());
	if (!pTry)
		return false;

	// Everything that points into the old model lets go of it.
	int nFlags = pOld->GetFlags();
	const char *szCur = pOld->GetCurAnimation();
	string szAnim = szCur ? szCur : "";
	// At a mounted gun the pose is an animation that has ended and holds its last frame:
	// the engine names none then, the player remembers it.
	bool bGun = m_pMountedWeapon && !m_pVehicle;
	if (bGun && szAnim.empty())
		szAnim = m_sPrevAniName.empty() ? string("mount_fwd") : m_sPrevAniName;
	bool bHeld = CoopWeaponOnBody() == 1;
	for (PlayerWeaponsItor it = m_mapPlayerWeapons.begin(); it != m_mapPlayerWeapons.end(); ++it)
		it->second.DetachBindingHandles(pOld);
	CWeaponSystemEx *pWS = m_pGame->GetWeaponSystemEx();
	unsigned int nClasses = pWS->GetNumWeaponClasses();
	for (unsigned int i = 0; i < nClasses; i++)
		if (pWS->GetWeaponClass(i))
			pWS->GetWeaponClass(i)->CoopBodyChanged(m_pEntity->GetId());

	bool bOk = pIChar->LoadCharacter(PLAYER_MODEL_IDX, model.c_str());
	pManager->RemoveCharacter(pTry);
	ICryCharInstance *pNew = pIChar->GetCharacter(PLAYER_MODEL_IDX);
	// (a new model can lie at the old one's address: the bones are looked up again whatever it is)
	m_pLastUsedCharacter = 0;
	m_pBoneHead = m_pBoneNeck = m_pBoneSpine = m_pBoneSpine1 = m_pBoneSpine2 = 0;
	if (!bOk || !pNew)
		return false;
	m_strModel = model;
	UpdateBonesPtrs();

	// As visible as the old one (hidden in the player's own view), in the same pose.
	const int nKeep = CS_FLAG_DRAW_MODEL | CS_FLAG_DRAW_NEAR | CS_FLAG_UPDATE;
	pNew->SetFlags((pNew->GetFlags() & ~nKeep) | (nFlags & nKeep));
	m_sPrevAniName.clear();
	m_sPrevAniNameLayer1.clear();
	m_sPrevAniNameLayer2.clear();
	pNew->EnableStartAnimation(true);
	if (!szAnim.empty())
	{
		bool bStarted = m_pEntity->StartAnimation(PLAYER_MODEL_IDX, szAnim.c_str(), 0, 0.0f);
		if (bGun && bStarted)
			m_sPrevAniName = szAnim;      // (not blended in once more)
		if (!bStarted)
			CoopTrack("error: skin %s has no animation %s", model.c_str(), szAnim.c_str());
	}

	if (bHeld)
	{
		EWeaponPositionState state = m_weaponPositionState;
		if (state == WEAPON_POS_UNDEFINED)
			DrawThirdPersonWeapon(true);
		else
		{
			m_weaponPositionState = WEAPON_POS_UNDEFINED;
			SetWeaponPositionState(state);
		}
	}
	return true;
}

//////////////////////////////////////////////////////////////////////
// Who wants which.
//////////////////////////////////////////////////////////////////////
static const int kNone = 255;

static struct SSkinSlot
{
	string szBad;        // could not be loaded: not tried again
	string szWaits;      // why the change waits, as logged
	string szCheck;      // the tester's look at the result
	float  fCheckAt;
	bool   bHands;       // sat or stood at a gun at the change: where the hands were
	Vec3   vHands[2];
	SSkinSlot() : fCheckAt(0), bHands(false) {}
} s_slot[COOP_MAX_PLAYERS];

// Host: what the joined PCs were told. Guest: what the host said, by the host's slots.
static int  s_nTold[COOP_MAX_PLAYERS]  = { kNone, kNone, kNone, kNone };
static bool s_bTell = true;
static int  s_nHost[COOP_MAX_PLAYERS] = { kNone, kNone, kNone, kNone };
static int  s_nAsked[COOP_MAX_PLAYERS] = { kNone, kNone, kNone, kNone };      // by player of this PC

const char *CCoopManager::SkinWanted(int nSlot)
{
	if (m_bGuest)
	{
		int h = NetSlot(nSlot);
		return h >= 0 && h < COOP_MAX_PLAYERS && s_nHost[h] < CoopSkinCount() ? CoopSkinModel(s_nHost[h]) : 0;
	}
	if (m_players[nSlot].bRemote)
		return CoopNetModel(nSlot);        // (0 for a moment while they leave: not the local player's)
	return GetSessionPlayerModel(nSlot);
}

const char *CCoopManager::SkinBlocked(int nSlot, CPlayer *pPlayer)
{
	const SCoopPlayer &p = m_players[nSlot];
	if (p.bDowned || p.bRagdoll)
		return "is down";
	if (!pPlayer->IsAlive())
		return "is dead";
	if (SceneUp())
		return "is in a cutscene";
	IPhysicalEntity *pPhys = pPlayer->GetEntity()->GetPhysics();
	if (!pPhys || pPhys->GetType() != PE_LIVING)
		return "has no living body";
	return 0;
}

void CCoopManager::ApplySkin(int nSlot, CPlayer *pPlayer, const char *szModel)
{
	SCoopPlayer &p = m_players[nSlot];
	IEntity *pEnt = pPlayer->GetEntity();
	const CPlayer::PlayerStats &st = pPlayer->m_stats;
	int nHealth = st.health, nArmor = st.armor, nClip = st.ammo_in_clip, nAmmo = st.ammo, nWeapon = pPlayer->GetSelectedWeaponId();
	string szWas = pPlayer->CoopModel();
	bool bPosed = pPlayer->m_pMountedWeapon || pPlayer->m_pVehicle || p.idRide;
	s_slot[nSlot].bHands = bPosed && pPlayer->CoopHands(s_slot[nSlot].vHands);
	DWORD nStart = GetTickCount();
	if (!pPlayer->CoopChangeModel(szModel))
	{
		s_slot[nSlot].szBad = szModel;
		CoopTrack("error: skin of P%d: %s could not be loaded, they keep %s", NumOf(nSlot), szModel, szWas.c_str());
		return;
	}
	// What the player's script does for a new body, for the model only: hit parts and
	// limp physics, footsteps, the living face, the effects of the goggles.
	char szCode[1024];
	_snprintf(szCode, sizeof(szCode),
		"local e = System:GetEntity(%d);"
		"if (e) then "
		" if (e.PhysParams and e.BulletImpactParams) then "
		"  local m = Game:GetMaterialIDByName(\"mat_flesh\");"
		"  e:PhysicalizeCharacter(e.PhysParams.mass, m, e.BulletImpactParams.stiffness_scale, 0);"
		"  e:SetCharacterPhysicParams(0, \"\", PHYSICPARAM_SIMULATION, e.BulletImpactParams);"
		" end;"
		" if (e.SoundEvents) then for i, ev in e.SoundEvents do e:SetAnimationKeyEvent(ev[1], ev[2], ev[3]); end; end;"
		" e.bUpdatePlayerEffectParams = 1;"
		" if (e.DoRandomExpressions) then e:DoRandomExpressions(\"Scripts/Expressions/DefaultRandomExpressions.lua\", 0); end;"
		"end;", (int)pEnt->GetId());
	szCode[sizeof(szCode) - 1] = 0;
	RunScript(szCode);

	// Seated: not every model has the pose of this seat.
	ICryCharInstance *pChar = pEnt->GetCharInterface()->GetCharacter(0);
	IEntity *pSeat = pPlayer->m_pVehicle ? pPlayer->m_pVehicle->GetEntity() : (p.idRide ? GetEntity(p.idRide) : 0);
	if (pSeat && !m_bGuest && pChar && !pChar->GetCurAnimation())
		StartRideAnim(nSlot, pPlayer, pSeat);

	CoopTrack("skin of P%d: %s -> %s in %d ms%s%s", NumOf(nSlot), CoopSkinName(FindSkin(szWas.c_str())), CoopSkinName(FindSkin(szModel)),
		(int)(GetTickCount() - nStart), pSeat ? ", seated" : "", pPlayer->m_pMountedWeapon ? ", at a mounted gun" : "");
	if (st.health != nHealth || st.armor != nArmor || st.ammo_in_clip != nClip || st.ammo != nAmmo || pPlayer->GetSelectedWeaponId() != nWeapon)
		CoopTrack("error: skin of P%d changed more than the look: health %d -> %d, armor %d -> %d, weapon %d -> %d, ammo %d + %d -> %d + %d", NumOf(nSlot),
			nHealth, st.health, nArmor, st.armor, nWeapon, pPlayer->GetSelectedWeaponId(), nClip, nAmmo, st.ammo_in_clip, st.ammo);
}

// What is wrong with a player's look, "" = nothing.
string CCoopManager::SkinProblem(int nSlot, const char *szModel)
{
	CPlayer *pPlayer = m_players[nSlot].bActive ? GetPlayer(nSlot == 0 ? GetP1Id() : m_players[nSlot].id) : 0;
	ICryCharInstance *pChar = pPlayer && pPlayer->GetEntity()->GetCharInterface() ? pPlayer->GetEntity()->GetCharInterface()->GetCharacter(0) : 0;
	if (!pChar)
		return "no body";
	if (stricmp(pPlayer->CoopModel().c_str(), szModel) != 0 || !pChar->IsModelFileEqual(szModel))
		return "still looks like " + pPlayer->CoopModel();
	bool bPosed = pPlayer->m_pMountedWeapon || pPlayer->m_pVehicle || m_players[nSlot].idRide;
	Vec3 vHands[2];
	if (bPosed && s_slot[nSlot].bHands && pPlayer->CoopHands(vHands))
	{
		// (a held pose is no running animation: the hands tell whether it is still there)
		float fL = (vHands[0] - s_slot[nSlot].vHands[0]).Length(), fR = (vHands[1] - s_slot[nSlot].vHands[1]).Length();
		CoopTrack("skin check P%d: hands %.2f m and %.2f m from where the old look had them", NumOf(nSlot), fL, fR);
		if (fL > 0.35f || fR > 0.35f)
			return "the pose at the gun or in the seat is lost";
	}
	else if (!pChar->GetCurAnimation())
		return "stands stiff, no animation";
	if (!pPlayer->m_pVehicle && !pPlayer->m_pMountedWeapon && !m_players[nSlot].idRide && pPlayer->CoopWeaponOnBody() == 0)
		return "the weapon is not in the body's hand";
	return "";
}

//////////////////////////////////////////////////////////////////////
// Every frame of a co-op game, after everybody moved.
//////////////////////////////////////////////////////////////////////
void CCoopManager::UpdateSkins()
{
	float fNow = CoopSeconds();
	bool bDone = false;       // (one a frame: loading a model can take a moment)
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SSkinSlot &s = s_slot[i];
		CPlayer *pPlayer = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		if (!pPlayer || !pPlayer->GetEntity() || pPlayer->GetEntity()->IsGarbage())
			continue;
		if (s.fCheckAt > 0 && fNow >= s.fCheckAt)
		{
			s.fCheckAt = 0;
			const char *szWhy = SkinBlocked(i, pPlayer);
			string sz = szWhy ? string("") : SkinProblem(i, s.szCheck.c_str());
			CoopTrack("skin check P%d: %s", NumOf(i), szWhy ? (string("waits, the player ") + szWhy).c_str() : sz.empty() ? "PASS" : ("FAIL, " + sz).c_str());
		}
		KeepSkin(pPlayer->CoopModel().c_str());
		const char *szWant = SkinWanted(i);
		if (!szWant || !szWant[0] || stricmp(szWant, pPlayer->CoopModel().c_str()) == 0 || stricmp(szWant, s.szBad.c_str()) == 0)
		{
			s.szWaits = "";
			continue;
		}
		const char *szWhy = SkinBlocked(i, pPlayer);
		if (szWhy)
		{
			if (s.szWaits != szWhy)
				CoopTrack("skin of P%d: the new one waits, the player %s", NumOf(i), szWhy);
			s.szWaits = szWhy;
			continue;
		}
		if (bDone)
			continue;
		bDone = true;
		s.szWaits = "";
		ApplySkin(i, pPlayer, szWant);
	}

	if (m_bGuest)
	{
		// My own pick, to the host.
		for (int c = 0; c < COOP_MAX_PLAYERS; c++)
		{
			int l = c == 0 ? 0 : CoopNetCouchSlot(c);
			int nMine = l >= 0 && coop_model[c] ? FindSkin(coop_model[c]->GetString()) : -1;
			if (l < 0)
				s_nAsked[c] = kNone;
			if (nMine >= 0 && nMine != s_nAsked[c] && CoopNetMySlot() >= 0)
			{
				SCoopNetAs as(l);
				CStream stm;
				stm.Write((unsigned char)nMine);
				if (CoopNetSend(0, eNetSkin, stm))
					s_nAsked[c] = nMine;
			}
		}
		return;
	}
	if (CoopNetHosting())
	{
		// How everybody looks here, to the joined PCs.
		int n[COOP_MAX_PLAYERS];
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			CPlayer *pPlayer = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
			int nSkin = pPlayer ? FindSkin(pPlayer->CoopModel().c_str()) : -1;
			n[i] = nSkin >= 0 ? nSkin : kNone;
			if (n[i] != s_nTold[i])
				s_bTell = true;
		}
		if (s_bTell && CoopNetRemoteCount() > 0)
		{
			CStream stm;
			for (int i = 0; i < COOP_MAX_PLAYERS; i++)
				stm.Write((unsigned char)n[i]);
			if (CoopNetSend(-1, eNetSkin, stm))
			{
				s_bTell = false;
				memcpy(s_nTold, n, sizeof(n));
			}
		}
	}
	SkinTestTick();
}

//////////////////////////////////////////////////////////////////////
// Network.
//////////////////////////////////////////////////////////////////////
static void OnSkinMessage(int nFrom, CStream &stm)
{
	if (CoopNetHosting())
	{
		unsigned char n = 0;
		if (nFrom < 1 || !stm.Read(n) || n >= CoopSkinCount())
			return;
		CoopTrack("online: P%d picks the skin %s", nFrom + 1, CoopSkinName(n));
		CoopNetSetModel(nFrom, CoopSkinModel(n));
		return;
	}
	unsigned char n[COOP_MAX_PLAYERS];
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (!stm.Read(n[i]))
			return;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		s_nHost[i] = n[i];
}

static void OnSkinJoined(int nSlot)
{
	s_bTell = true;
}

void CoopSkinNetInit()
{
	CoopNetHandle(eNetSkin, OnSkinMessage);
	CoopNetOnJoined(OnSkinJoined);
}

// The game we played along in is over or loads: the next one tells its own.
void CoopSkinGuestReset()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		s_nHost[i] = s_nAsked[i] = kNone;
}

//////////////////////////////////////////////////////////////////////
// Tester.
//////////////////////////////////////////////////////////////////////
void CCoopManager::TestSkin(const char *szArgs)
{
	int nPlayer = 0, nSkin = 0;
	int nRead = sscanf(szArgs, "%d:%d", &nPlayer, &nSkin);
	int i = nPlayer - 1;
	if (nRead < 1 || i < 0 || i >= COOP_MAX_PLAYERS || !m_players[i].bActive || !coop_model[i] || (nRead > 1 && (nSkin < 1 || nSkin > CoopSkinCount())))
	{
		CoopTrack("event 'skin:%s': no such player or skin (1-%d)", szArgs, CoopSkinCount());
		return;
	}
	if (m_players[i].bRemote || (m_bGuest && i > 0))
	{
		CoopTrack("event 'skin:%s': that player picks on their own PC (skin:1 there)", szArgs);
		return;
	}
	int n = nRead > 1 ? nSkin - 1 : (FindSkin(coop_model[i]->GetString()) + 1) % CoopSkinCount();
	coop_model[i]->Set(CoopSkinModel(n));
	s_slot[i].szBad = "";
	s_slot[i].szCheck = CoopSkinModel(n);
	s_slot[i].fCheckAt = CoopSeconds() + 1.5f;
	CoopTrack("event 'skin:%s': P%d picks %s", szArgs, NumOf(i), CoopSkinName(n));
}

static struct SSkinTest
{
	bool   bOn;
	int    nStep, nMan, nLevel;
	float  fNext;
	int    nPass, nFail, nSkip;
	string szOld[COOP_MAX_PLAYERS], szWant[COOP_MAX_PLAYERS];
	int    nWeapon[COOP_MAX_PLAYERS], nClip[COOP_MAX_PLAYERS], nAmmo[COOP_MAX_PLAYERS];
	SSkinTest() : bOn(false), nStep(0), nMan(0), nLevel(0), fNext(0), nPass(0), nFail(0), nSkip(0) {}
} s_kt;

static void SkinResult(int nKind, const char *szFormat, ...)      // 0 pass, 1 fail, 2 skipped
{
	char sz[400];
	va_list va;
	va_start(va, szFormat);
	_vsnprintf(sz, sizeof(sz), szFormat, va);
	va_end(va);
	sz[sizeof(sz) - 1] = 0;
	static const char *s_k[3] = { "PASS", "FAIL", "SKIPPED" };
	if (nKind == 0) s_kt.nPass++; else if (nKind == 1) s_kt.nFail++; else s_kt.nSkip++;
	CoopTrack("SELFTEST skins: %s - %s", s_k[nKind], sz);
}

void CCoopManager::SkinTestStart()
{
	if (s_kt.bOn)
	{
		CoopTrack("SELFTEST skins: is running already");
		return;
	}
	s_kt = SSkinTest();
	if (!IsCoopOn() || !InGameNow() || m_bGuest)
	{
		SkinResult(2, "needs a loaded level, on the PC that hosts it");
		return;
	}
	s_kt.bOn = true;
	s_kt.nLevel = m_nLevelCounter;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		s_kt.szOld[i] = coop_model[i] ? coop_model[i]->GetString() : "";
	CoopTrack("SELFTEST skins: started (%d player(s) in the game)", GetPlayerCount());
}

// Player i wants the skin that comes nAdd after the one they have.
void CCoopManager::SkinTestPick(int nSlot, int nAdd)
{
	CPlayer *pPlayer = GetPlayer(nSlot == 0 ? GetP1Id() : m_players[nSlot].id);
	if (!pPlayer)
		return;
	int n = (FindSkin(pPlayer->CoopModel().c_str()) + nAdd) % CoopSkinCount();
	s_kt.szWant[nSlot] = CoopSkinModel(n);
	s_kt.nWeapon[nSlot] = pPlayer->GetSelectedWeaponId();
	s_kt.nClip[nSlot] = pPlayer->m_stats.ammo_in_clip;
	s_kt.nAmmo[nSlot] = pPlayer->m_stats.ammo;
	coop_model[nSlot]->Set(s_kt.szWant[nSlot].c_str());
}

void CCoopManager::SkinTestLook(int nSlot, const char *szWhen, bool bWeapon)
{
	CPlayer *pPlayer = GetPlayer(nSlot == 0 ? GetP1Id() : m_players[nSlot].id);
	string sz = SkinProblem(nSlot, s_kt.szWant[nSlot].c_str());
	const char *szName = CoopSkinName(FindSkin(s_kt.szWant[nSlot].c_str()));
	if (sz.empty() && bWeapon && pPlayer && (pPlayer->GetSelectedWeaponId() != s_kt.nWeapon[nSlot] || pPlayer->m_stats.ammo_in_clip != s_kt.nClip[nSlot] || pPlayer->m_stats.ammo != s_kt.nAmmo[nSlot]))
	{
		char szBuf[128];
		_snprintf(szBuf, sizeof(szBuf), "weapon %d (%d + %d) became %d (%d + %d)", s_kt.nWeapon[nSlot], s_kt.nClip[nSlot], s_kt.nAmmo[nSlot],
			pPlayer->GetSelectedWeaponId(), pPlayer->m_stats.ammo_in_clip, pPlayer->m_stats.ammo);
		szBuf[sizeof(szBuf) - 1] = 0;
		sz = szBuf;
	}
	SkinResult(sz.empty() ? 0 : 1, "P%d %s: %s%s%s", nSlot + 1, szWhen, szName, sz.empty() ? "" : ", ", sz.c_str());
}

void CCoopManager::SkinTestTick()
{
	if (!s_kt.bOn || CoopSeconds() < s_kt.fNext)
		return;
	bool bEnd = false;
	float fWait = 0;
	int nLast = -1;
	bool bIn[COOP_MAX_PLAYERS];
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		bIn[i] = m_players[i].bActive && !m_players[i].bRemote && coop_model[i] && GetPlayer(i == 0 ? GetP1Id() : m_players[i].id);
		if (bIn[i])
			nLast = i;
	}
	if (s_kt.nLevel != m_nLevelCounter || nLast < 0)
	{
		SkinResult(2, "another level or a load in the middle of it");
		bEnd = true;
	}
	else switch (s_kt.nStep)
	{
	case 0:        // each skin there is, on player 1
		if (s_kt.nMan > 0)
			SkinTestLook(0, "every skin in turn", true);
		if (s_kt.nMan++ < CoopSkinCount())
		{
			SkinTestPick(0, 1);
			fWait = 1.2f;
			break;
		}
		s_kt.nMan = 0;
		s_kt.nStep = 1;
		break;
	case 1:        // everybody in the same frame
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (bIn[i])
				SkinTestPick(i, 1 + i);
		s_kt.nStep = 2;
		fWait = 1.5f;
		break;
	case 2:
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (bIn[i])
				SkinTestLook(i, "all at once", true);
		s_kt.nStep = 3;
		break;
	case 3:        // the last player goes down
		if (nLast < 1)
		{
			SkinResult(2, "a change while down: needs two players");
			s_kt.nStep = 7;
			break;
		}
		s_kt.nMan = nLast;
		{
			char szCode[512];
			_snprintf(szCode, sizeof(szCode), "local p = System:GetEntity(%d); if (p and p.cnt and GameRules and GameRules.ApplyDamage) then"
				" local g = g_CoopGod; g_CoopGod = 0; g_CoopTestHit = 1; GameRules:ApplyDamage(p, p.cnt.health + p.cnt.armor + 10, \"normal\"); g_CoopTestHit = 0; g_CoopGod = g; end", (int)m_players[nLast].id);
			szCode[sizeof(szCode) - 1] = 0;
			RunScript(szCode);
		}
		s_kt.nStep = 4;
		fWait = 1.5f;
		break;
	case 4:
		if (!bIn[s_kt.nMan] || !m_players[s_kt.nMan].bDowned)
		{
			SkinResult(2, "a change while down: P%d did not go down", s_kt.nMan + 1);
			s_kt.nStep = 7;
			break;
		}
		SkinTestPick(s_kt.nMan, 1);
		s_kt.nStep = 5;
		fWait = 1.5f;
		break;
	case 5:
		if (!bIn[s_kt.nMan] || !m_players[s_kt.nMan].bDowned)
		{
			SkinResult(2, "a change while down: P%d got up too early", s_kt.nMan + 1);
			s_kt.nStep = 7;
			break;
		}
		{
			CPlayer *pPlayer = GetPlayer(m_players[s_kt.nMan].id);
			bool bWaits = stricmp(pPlayer->CoopModel().c_str(), s_kt.szWant[s_kt.nMan].c_str()) != 0;
			SkinResult(bWaits ? 0 : 1, "P%d down: the limp body %s", s_kt.nMan + 1, bWaits ? "keeps its look" : "was swapped");
			ReviveSlot(s_kt.nMan, pPlayer, "test");
		}
		s_kt.nStep = 6;
		fWait = 2.0f;
		break;
	case 6:
		if (bIn[s_kt.nMan])
			SkinTestLook(s_kt.nMan, "back up after a change while down", false);
		s_kt.nStep = 7;
		break;
	case 7:        // back to what they had
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (coop_model[i])
			{
				coop_model[i]->Set(s_kt.szOld[i].c_str());
				s_kt.szWant[i] = s_kt.szOld[i];
			}
		s_kt.nStep = 8;
		fWait = 1.5f;
		break;
	default:
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (bIn[i] && !s_kt.szWant[i].empty())
				SkinTestLook(i, "own skin again", false);
		bEnd = true;
	}
	if (bEnd)
	{
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (coop_model[i])
				coop_model[i]->Set(s_kt.szOld[i].c_str());
		s_kt.bOn = false;
		CoopTrack("SELFTEST skins: DONE - %d PASS, %d FAIL, %d SKIPPED", s_kt.nPass, s_kt.nFail, s_kt.nSkip);
		return;
	}
	s_kt.fNext = CoopSeconds() + fWait;
}

#endif // FC_LOCAL_COOP
