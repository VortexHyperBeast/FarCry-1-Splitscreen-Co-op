//////////////////////////////////////////////////////////////////////
//
//	Far Cry co-op: online play, the vehicle test (part of CoopNetTest.cpp).
//
//	coop_selftest=online:vehicles[:LEVEL|:NAME|:CLASS][:one][:full]
//	coop_selftest=online:vehicles:failed[:LEVEL][:one]   only what has FAIL as its last line in
//	coop_vehicles_results.txt (and the whole level where a run was stopped)
//	From this level (or LEVEL) on, every vehicle of every level that has some. The first of
//	each kind in a level gets the long test, the others the short one:
//	short  the joined player gets in with their USE button, drives, gets out;
//	long   also: the host gets in too, the gun, the button for another seat, every seat, the
//	       host drives, the joined player gets out while it moves, flipped over or blown up.
//	All the time both PCs are asked where the vehicle is, how it stands and who sits where.
//	Of each kind one picture from outside per PC: coop_pic_H_... (host), coop_pic_J_...
//	Results: "SELFTEST online" lines in coop_tracker.log, one line per vehicle in
//	coop_vehicles_results.txt.
//
//////////////////////////////////////////////////////////////////////
#include "CoopNetTestLua.inl"

static const char *s_carLevels[] =
{
	"training", "carrier", "fort", "pier", "research", "treehouse", "steam", "regulator", "rebellion", "archive", "boat", "catacombs", "river", "swamp", "dam"
};
static const int kCarLevels = sizeof(s_carLevels) / sizeof(s_carLevels[0]);

enum { CAR_THERE = 1, CAR_HIDDEN = 2, CAR_WRECK = 4 };

#pragma pack(push, 1)
struct SRepCar
{
	unsigned int id;
	unsigned char nFlags, nRide;            // nRide: these players ride along on it (one bit each)
	float v[3], vX[3], vZ[3], fSpeed;       // place, its right and its up
	char szSeats[64];
};
#pragma pack(pop)

struct SCar
{
	EntityId id;
	string szName, szClass, szWhy;
	bool bFull, bGlider, bBoat;
};

struct SCars
{
	bool   bOn, bOne, bAllFull, bFailed;
	std::map<string, int> again;             // bFailed: "level name" -> 1 short, 2 long; "level" -> 1 some, 2 all of it
	int    nStage;                          // 0 wait till ready, 1 a vehicle, 2 the way to the next level
	string szFilter, szGoTo;
	std::vector<SCar> list;
	std::map<string, bool> done, kinds, pics;
	int    nPic;                            // the picture: 0 none, 1 outside view, 2 taken, 3 done
	int    nAt, nLevel, nFail0, nFailLevel, nPassLevel;
	bool   bListed, bBoats, bCars;          // how the next ones are destroyed
	float  fStage, fOk, fDo, fFrame;
	Vec3   vHome[2], vCar, aCar;
	// one vehicle
	int    nDoor, nTries, nSeat, nSeats, nGun, nStart, nGood, nBadSeats;
	float  d1, fTop, fShot;
	bool   bScene, bBoom;
	bool   bBare;                           // the joined driver hardly moved it: does the host?
	float  dBare;
	Vec3   vFrom, vLast, vOut;              // vOut: where it was when they got out
	string szDone;
	// the two PCs
	float  fAsk, fSame, fBad, fMoveOff, fRestOff;
	bool   bLongSaid;
	string szBad, szLong;
	SCars() : bOn(false), bOne(false), bAllFull(false), bFailed(false), bBare(false), dBare(0), vOut(0, 0, 0), nStage(0), nPic(0), nAt(0), nLevel(-1), nFail0(0), nFailLevel(0), nPassLevel(0), bListed(false), bBoats(false), bCars(false), fStage(0), fOk(0), fDo(0),
		fFrame(0), vCar(0, 0, 0), aCar(0, 0, 0), nDoor(1), nTries(0), nSeat(0), nSeats(0), nGun(0), nStart(0), nGood(0), nBadSeats(0), d1(0), fTop(0), fShot(0), bScene(false), bBoom(false),
		vFrom(0, 0, 0), vLast(0, 0, 0), fAsk(0), fSame(0), fBad(0), fMoveOff(0), fRestOff(0), bLongSaid(false) {}
};
static SCars s_cars;

//////////////////////////////////////////////////////////////////////
// What a vehicle looks like on this PC.
//////////////////////////////////////////////////////////////////////
static void CarScripts()
{
	IScriptSystem *pSS = TGame()->GetSystem()->GetIScriptSystem();
	int nVersion = 0;
	if (CoopGetNumber(pSS, "Coop_NT_Version", nVersion) && nVersion == 1)
		return;
	string szAll;
	for (int i = 0; i < (int)(sizeof(s_coopNetTestLua) / sizeof(s_coopNetTestLua[0])); i++)
		szAll += s_coopNetTestLua[i];
	pSS->ExecuteBuffer(szAll.c_str(), szAll.size());
}

static float CarSpeed(IEntity *pV)
{
	pe_status_dynamics sd;
	return pV && pV->GetPhysics() && pV->GetPhysics()->GetStatus(&sd) ? Vec3(sd.v).Length() : 0.0f;
}

static void CarLook(EntityId id, SRepCar &c)
{
	memset(&c, 0, sizeof(c));
	c.id = id;
	IEntity *pV = TEntity(id);
	if (!pV || !g_pCoop)
		return;
	CarScripts();
	char sz[64];
	_snprintf(sz, sizeof(sz), "Coop_NT_Look(%d);", (int)id);
	g_pCoop->RunScript(sz);
	IScriptSystem *pSS = TGame()->GetSystem()->GetIScriptSystem();
	int nFlags = 0;
	const char *szSeats = 0;
	CoopGetNumber(pSS, "g_NTF", nFlags);
	if (pSS->GetGlobalValue("g_NTS", szSeats) && szSeats)
		strncpy(c.szSeats, szSeats, sizeof(c.szSeats) - 1);
	c.nFlags = (unsigned char)(nFlags | (pV->IsHidden() ? CAR_HIDDEN : 0));
	Vec3 v = pV->GetPos();
	Matrix44 mat = Matrix44::CreateRotationZYX(-pV->GetAngles() * gf_DEGTORAD);
	Vec3 x = mat.TransformPointOLD(Vec3(1, 0, 0)), z = mat.TransformPointOLD(Vec3(0, 0, 1));
	for (int k = 0; k < 3; k++)
	{
		c.v[k] = v[k];
		c.vX[k] = x[k];
		c.vZ[k] = z[k];
	}
	c.fSpeed = CarSpeed(pV);
	c.nRide = (unsigned char)g_pCoop->CarRiders(pV);
}

int CCoopManager::CarRiders(IEntity *pV)
{
	int nRide = 0;
	for (int l = 0; l < COOP_MAX_PLAYERS; l++)
	{
		SCoopPlayer &p = m_players[l];
		EntityId idBody = l == 0 ? GetP1Id() : (p.bActive ? p.id : 0);
		if (!idBody)
			continue;
		IEntity *pRide = CoopNetClient() ? CoopNetRideOf(idBody) : p.idRide ? TEntity(p.idRide) : 0;
		if (pRide == pV)
			nRide |= 1 << NetSlot(l);
	}
	return nRide;
}

// (joined PC)
static void CarAnswer(EntityId id)
{
	SRepCar c;
	CarLook(id, c);
	SOut out;
	unsigned char nKind = eTCarIs;
	out.Put(&nKind, 1);
	out.Put(&c, sizeof(c));
	out.Send(0);
}

//////////////////////////////////////////////////////////////////////
// Host: the two compared.
//////////////////////////////////////////////////////////////////////
static string CarWho(const SRepCar &c)
{
	string szOut;
	const char *p = c.szSeats;
	char sz[64];
	while (p && *p)
	{
		int k = 0, id = 0;
		if (sscanf(p, "%d=%d", &k, &id) != 2)
			break;
		int nSlot = g_pCoop->GetSlotOfEntity((EntityId)id);
		_snprintf(sz, sizeof(sz), nSlot >= 0 ? "%sP%d in seat %d" : "%s(%d) in seat %d", szOut.empty() ? "" : ", ", nSlot >= 0 ? nSlot + 1 : id, k);
		szOut += sz;
		p = strchr(p, ' ');
		if (p)
			p++;
	}
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (c.nRide & (1 << i))
		{
			_snprintf(sz, sizeof(sz), "%sP%d rides along", szOut.empty() ? "" : ", ", i + 1);
			szOut += sz;
		}
	return szOut.empty() ? string("nobody") : szOut;
}

static void OnCar(const SRepCar &there)
{
	if (!s_cars.bOn || there.id != (unsigned int)s_nt.idVeh)
		return;
	SRepCar here;
	CarLook(s_nt.idVeh, here);
	float fNow = CoopSeconds();
	char sz[400];
	sz[0] = 0;
	Vec3 a(here.v[0], here.v[1], here.v[2]), b(there.v[0], there.v[1], there.v[2]);
	float fOff = (a - b).Length(), fV = max(here.fSpeed, there.fSpeed);
	float fX = 0, fZ = 0;
	for (int k = 0; k < 3; k++)
	{
		fX += here.vX[k] * there.vX[k];
		fZ += here.vZ[k] * there.vZ[k];
	}
	float fTurn = RAD2DEG(acosf(CLAMP(min(fX, fZ), -1.0f, 1.0f)));
	bool bWreck = (here.nFlags & there.nFlags & CAR_WRECK) != 0;
	if (here.nFlags != there.nFlags)
		_snprintf(sz, sizeof(sz), "it is %s there, here %s", !(there.nFlags & CAR_THERE) ? "NOT there" : there.nFlags & CAR_WRECK ? "a wreck" : there.nFlags & CAR_HIDDEN ? "hidden" : "whole",
			!(here.nFlags & CAR_THERE) ? "gone" : here.nFlags & CAR_WRECK ? "a wreck" : here.nFlags & CAR_HIDDEN ? "hidden" : "whole");
	else if (strcmp(here.szSeats, there.szSeats) || here.nRide != there.nRide)
		_snprintf(sz, sizeof(sz), "there %s, here %s", CarWho(there).c_str(), CarWho(here).c_str());
	else if (!bWreck && fOff > 0.6f + 0.35f * fV)
		_snprintf(sz, sizeof(sz), "%.1f m apart at %.1f m/s (there %.1f %.1f %.1f, here %.1f %.1f %.1f)", fOff, fV, b.x, b.y, b.z, a.x, a.y, a.z);
	else if (!bWreck && fTurn > (fV > 1.0f ? 35.0f : 12.0f))
		_snprintf(sz, sizeof(sz), "turned %.0f degrees against each other at %.1f m/s", fTurn, fV);
	sz[sizeof(sz) - 1] = 0;
	if (!bWreck)
	{
		if (fV > 1.0f)
			s_cars.fMoveOff = max(s_cars.fMoveOff, fOff);
		else
			s_cars.fRestOff = fOff;
	}
	if (!sz[0])
	{
		s_cars.fSame = fNow;
		s_cars.fBad = 0;
		s_cars.szBad = "";
		return;
	}
	s_cars.szBad = sz;
	if (s_cars.fBad <= 0 || s_cars.fBad > fNow)
		s_cars.fBad = fNow;
	else if (fNow - s_cars.fBad > 2.5f && s_cars.szLong.empty())
		s_cars.szLong = sz;                  // (told with the next step's result)
}

// Both the same now? 1 = the step is over (said if not, or if it had not been the same for long before).
static int CarSame(const char *szStep, float fIn)
{
	float fBegin = s_nt.fPhase + 0.3f;
	bool bSame = s_cars.fSame > fBegin;
	if (!bSame && fIn < 5.0f)
		return 0;
	if (!bSame)
		NetResult(1, "%s: the two PCs do NOT agree: %s", szStep, s_cars.szBad.empty() ? "no answer from the joined PC" : s_cars.szBad.c_str());
	else if (!s_cars.szLong.empty())
		NetResult(1, "%s: the two PCs did not agree for over 2.5 s: %s (they do now)", szStep, s_cars.szLong.c_str());
	else
	{
		s_cars.nGood++;
		s_cars.szDone += (s_cars.szDone.empty() ? "" : ", ") + string(szStep);
	}
	s_cars.szLong = "";
	return 1;
}

// A picture is copied from the screen, so the game's window has to lie in front (both
// games run on one PC in the tests; the other window lay over the host's in run 351).
static void CarPicFront(bool bFront)
{
	IRenderer *pRenderer = TGame()->GetSystem()->GetIRenderer();
	HWND hWnd = pRenderer ? (HWND)pRenderer->GetHWND() : 0;
	if (hWnd && IsWindow(hWnd))
		SetWindowPos(hWnd, bFront ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

// Pictures from outside: 1 = view changed, host's window in front, 2 = host's picture,
// 4 = joined PC's window in front, 5 = its picture, 3 = view back. (Letters, digits and _ only.)
static void CarPicHere(int nStep, const char *szName)
{
	if (nStep != 2 && nStep != 5)
	{
		if (nStep != 4)
			CoopNetTestView();
		CarPicFront(nStep == (CoopNetClient() ? 4 : 1));
		return;
	}
	if (nStep != (CoopNetClient() ? 5 : 2))
		return;
	char szFile[96];
	_snprintf(szFile, sizeof(szFile), "coop_pic_%s_%s.jpg", CoopNetClient() ? "J" : "H", szName);
	szFile[sizeof(szFile) - 1] = 0;
	for (char *p = szFile + 9; *p; p++)
		if (!isalnum((unsigned char)*p) && *p != '_' && strcmp(p, ".jpg"))
			*p = '_';
	IRenderer *pRenderer = TGame()->GetSystem()->GetIRenderer();
	if (pRenderer)
		pRenderer->ScreenShot(szFile);
	CoopTrack("net test: picture %s", szFile);
}

static void CarPicBoth(int nStep)
{
	SCar &c = s_cars.list[s_cars.nAt];
	char szName[48];
	memset(szName, 0, sizeof(szName));
	_snprintf(szName, sizeof(szName) - 1, "%s_%s", c.szClass.c_str(), TGame()->GetLevelName());
	SOut out;
	unsigned char nKind = eTCarPic, n = (unsigned char)nStep;
	out.Put(&nKind, 1);
	out.Put(&n, 1);
	out.Put(szName, sizeof(szName));
	out.Send(s_nt.n);
	CarPicHere(nStep, szName);
	s_cars.nPic = nStep;
}

// Called every frame with the seconds since it began; true = over (one per kind in a run).
static bool CarPic(float f, bool bEnd)
{
	SCar &c = s_cars.list[s_cars.nAt];
	if (s_cars.nPic == 0 && (bEnd || s_cars.pics[c.szClass]))
		return true;
	if (s_cars.nPic == 0)
	{
		s_cars.pics[c.szClass] = true;
		CarPicBoth(1);
	}
	else if (bEnd && s_cars.nPic != 3)
		CarPicBoth(3);
	else if (s_cars.nPic == 1 && f > 1.8f)
		CarPicBoth(2);
	else if (s_cars.nPic == 2 && f > 2.2f)
		CarPicBoth(4);
	else if (s_cars.nPic == 4 && f > 3.0f)
		CarPicBoth(5);
	else if (s_cars.nPic == 5 && f > 3.6f)
		CarPicBoth(3);
	return s_cars.nPic == 3 && f > 4.2f;
}

static int CarGo(int nPhase)
{
	s_nt.nPhase = nPhase;
	s_nt.fPhase = CoopSeconds();
	return 0;
}

static void CarGood(const char *szFmt, ...)
{
	char sz[200];
	va_list va;
	va_start(va, szFmt);
	_vsnprintf(sz, sizeof(sz), szFmt, va);
	va_end(va);
	sz[sizeof(sz) - 1] = 0;
	s_cars.nGood++;
	s_cars.szDone += (s_cars.szDone.empty() ? "" : ", ") + string(sz);
}

//////////////////////////////////////////////////////////////////////
// Steps.
//////////////////////////////////////////////////////////////////////
bool CCoopManager::CarSits(CPlayer *pi, int nSlot, EntityId idVeh)
{
	return pi && ((pi->m_pVehicle && pi->m_pVehicle->GetEntity() && pi->m_pVehicle->GetEntity()->GetId() == idVeh) || m_players[nSlot].idRide == idVeh);
}

static void CarStop(IEntity *pV)
{
	pe_action_set_velocity sv;
	sv.v = vectorf(0, 0, 0);
	sv.w = vectorf(0, 0, 0);
	if (pV && pV->GetPhysics())
		pV->GetPhysics()->Action(&sv);
}

// (nobody at the wheel, or the host)
static void CarBack(IEntity *pV)
{
	if (!pV)
		return;
	pV->SetPos(s_cars.vCar);
	pV->SetAngles(s_cars.aCar);
	CarStop(pV);
}

void CCoopManager::CarPlace(int nSlot, int nDoor)
{
	char sz[48];
	_snprintf(sz, sizeof(sz), "id:%d", (int)s_nt.idVeh);
	WarpOne(nSlot, sz, nDoor);
	if (nSlot > 0)
		CoopNetTellPlace(nSlot);
}

// Player nSlot gets in with the USE button: 0 = busy, 1 = in, 2 = not with the button.
int CCoopManager::CarBoard(int nSlot, float fIn)
{
	CPlayer *pi = GetPlayer(nSlot == 0 ? GetP1Id() : m_players[nSlot].id);
	IEntity *pV = GetEntity(s_nt.idVeh);
	if (!pi || !pV)
		return 2;
	if (CarSits(pi, nSlot, s_nt.idVeh))
		return 1;
	// 0 to the door, 1 look, 2 press, 3 wait
	float fAt = fIn - 4.2f * s_cars.nTries;
	if (s_cars.nStart == 0)
	{
		CarPlace(nSlot, s_cars.nDoor);
		s_cars.nStart = 1;
	}
	else if (s_cars.nStart == 1 && fAt > 1.0f)
	{
		RouteFace(nSlot, pV->GetPos() + Vec3(0, 0, 0.8f), false);
		s_cars.nStart = 2;
	}
	else if (s_cars.nStart == 2 && fAt > 1.3f)
	{
		NetAct(nSlot, COOP_ACT_USE, 0.2f);
		s_cars.nStart = 3;
	}
	else if (fAt > 4.2f)
	{
		s_cars.nStart = 0;
		s_cars.nTries++;
		s_cars.nDoor++;
		if (s_cars.nTries >= 3)
		{
			char sz[96];
			_snprintf(sz, sizeof(sz), "Coop_VehicleEntryWhy(%d, \"SELFTEST online\");", (int)pi->GetEntity()->GetId());
			RunScript(sz);
			return 2;
		}
	}
	return 0;
}

enum
{
	CP_BEGIN = 0, CP_IN, CP_INSAME, CP_HOSTIN, CP_HOSTSAME, CP_DRIVE, CP_DRIVEN, CP_BACK, CP_TURN, CP_ROLL, CP_DROVE, CP_DGUN, CP_CYCLE, CP_CYCLED, CP_CYCLESAME,
	CP_OUT, CP_OUTSAME, CP_HWHEEL, CP_HWHEELIN, CP_JOINERIN, CP_BOTHSAME, CP_GUNSEAT, CP_GUN, CP_SEAT, CP_SEATSAME, CP_HDRIVE, CP_HDROVE, CP_JUMP, CP_JUMPED, CP_JUMPSAME,
	CP_END, CP_FLIP, CP_FLIPOUT, CP_WRECK, CP_WRECKSAME,
	CP_PIC, CP_FLY, CP_LAND, CP_LANDED, CP_HFLY, CP_HFLYING, CP_HFLYSAME, CP_HLAND
};

int CCoopManager::CarStep(SCar &c, int ph, float fIn)
{
	int n = s_nt.n;
	SCoopPlayer &p = m_players[n];
	SRepIn &r = s_rep[n];
	SRepPlayer &rn = r.players[n];
	CPlayer *pMe = p.bActive ? GetPlayer(p.id) : 0, *pP1 = GetPlayer(GetP1Id());
	IEntity *pEnt = pMe ? pMe->GetEntity() : 0, *pP1Ent = pP1 ? pP1->GetEntity() : 0, *pV = GetEntity(s_nt.idVeh);
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	char sz[256];
	if (!pEnt || !pP1Ent)
		FAILED("a player is gone in step %d", ph);
	if (!pV || pV->IsGarbage())
		FAILED("the vehicle is gone in step %d", ph);
	int nState = pMe->m_stats.inVehicleState;
	bool bSits = CarSits(pMe, n, s_nt.idVeh), bSitsThere = rn.idSeat == (unsigned short)s_nt.idVeh, bHostSits = CarSits(pP1, 0, s_nt.idVeh);
	#define SEATS_TR(player, k) (_snprintf(sz, sizeof(sz), "Coop_NT_Seat(%d, %d, %d);", (int)s_nt.idVeh, (int)(player)->GetId(), (k)), LuaTestResult("online", n + 1, sz, false))
	#define BOARD_AGAIN() (s_cars.nTries = 0, s_cars.nStart = 0, s_cars.nDoor = 1)
	float st[4] = { 0, 0, 0, 0 };
	switch (ph)
	{
	case CP_BEGIN:
		if (s_cars.nStart == 0)
		{
			_snprintf(sz, sizeof(sz), "Coop_NT_Clear(%d); Coop_NT_Seats(%d);", (int)s_nt.idVeh, (int)s_nt.idVeh);
			RunScript(sz);
			CoopGetNumber(pSS, "g_NTSeats", s_cars.nSeats);
			CoopGetNumber(pSS, "g_NTGun", s_cars.nGun);
			if (stricmp(c.szClass.c_str(), "Buggy") == 0 && s_cars.nGun != 3)
				s_cars.nGun = 2;
			s_cars.nStart = 1;
		}
		CarStop(pV);
		if (fIn < 0.8f)
			return 0;
		s_cars.vCar = pV->GetPos();
		s_cars.aCar = pV->GetAngles();
		// (the host beside it too: what is far from player 1 sleeps)
		CarPlace(0, 0);
		BOARD_AGAIN();
		return CarGo(CP_IN);

	// The joined player gets in and drives.
	case CP_IN:
	{
		int nR = CarBoard(n, fIn);
		if (nR == 0)
			return 0;
		if (nR == 2)
		{
			NetResult(1, "P%d does not get in with USE (see the lines before)", n + 1);
			if (c.bGlider || SEATS_TR(pEnt, 1) != 0)
				return 2;
		}
		else if (nState != CPlayer::PVS_DRIVER && !c.bGlider)
		{
			NetResult(1, "P%d pressed USE at the empty vehicle and got seat %d instead of the wheel", n + 1, nState);
			if (SEATS_TR(pEnt, 1) != 0)
				return 2;
		}
		else
			CarGood("P%d gets in with USE", n + 1);
		return CarGo(CP_INSAME);
	}
	case CP_INSAME:
		if (fIn < 1.0f || (!bSitsThere && fIn < 4.0f) || !CarSame("joined player at the wheel", fIn))
			return 0;
		if (c.bGlider)
			return CarGo(CP_FLY);
		BOARD_AGAIN();
		return CarGo(c.bFull ? CP_HOSTIN : CP_DRIVE);
	case CP_HOSTIN:
	{
		int nR = CarBoard(0, fIn);
		if (nR == 0)
			return 0;
		if (nR == 2)
		{
			bool bIn = StartRide(0, pP1, pV, "self-test");
			NetResult(1, "the host does not get in with USE beside a joined driver (by script: %s)", bIn ? "in" : "not either");
			if (!bIn)
				return CarGo(CP_DRIVE);
		}
		else
			CarGood("the host gets in with USE");
		return CarGo(CP_HOSTSAME);
	}
	case CP_HOSTSAME:
		if (fIn < 1.0f || !CarSame("both in it", fIn))
			return 0;
		return CarGo(CP_PIC);
	case CP_PIC:
		return CarPic(fIn, false) ? CarGo(CP_DRIVE) : 0;
	case CP_DRIVE:
		s_cars.vFrom = pV->GetPos();
		s_cars.fTop = s_cars.fMoveOff = 0;
		st[1] = 1.0f;
		TestPad(n, n, 0, c.bFull ? 3.0f : 2.5f, st, false);
		return CarGo(CP_DRIVEN);
	case CP_DRIVEN:
	case CP_BACK:
	{
		s_cars.fTop = max(s_cars.fTop, CarSpeed(pV));
		if (fIn < (c.bFull ? 3.0f : 2.5f))
			return 0;
		float d = (pV->GetPos() - s_cars.vFrom).Length();
		if (d < 1.5f && ph == CP_DRIVEN)
		{
			// (something in front of it: the other way)
			st[1] = -1.0f;
			TestPad(n, n, 0, 2.5f, st, false);
			return CarGo(CP_BACK);
		}
		if (d < 1.5f)
		{
			// (stuck where it is parked, or a fault? The host tries it from the same place)
			CoopTrack("SELFTEST online %s: P%d at the wheel, stick forwards and back: it only moved %.1f m, the host will try", c.szName.c_str(), n + 1, d);
			s_cars.bBare = true;
			s_cars.dBare = d;
		}
		s_cars.d1 = d;
		if (!c.bFull)
			return CarGo(CP_ROLL);
		st[0] = 0.8f;
		st[1] = ph == CP_BACK ? -0.8f : 0.6f;
		TestPad(n, n, 0, 1.6f, st, false);
		return CarGo(CP_TURN);
	}
	case CP_TURN:
		if (fIn < 1.7f)
			return 0;
		return CarGo(CP_ROLL);
	case CP_ROLL:
		// (rolls out; a hill or the sea may keep it going)
		if (CarSpeed(pV) > 1.0f && fIn < 5.0f)
			return 0;
		return CarGo(CP_DROVE);
	case CP_DROVE:
		if (!CarSame("joined player drives", fIn))
			return 0;
		if (!bSits)
		{
			float fSurface = 0;
			if ((c.bFull && !bHostSits) || pMe->IsSwimming() || OverWater(pV->GetPos(), pV, fSurface))
				SKIP("it was driven into the water, or the level put everybody out (the reason is in the \"seat:\" lines)");
			FAILED("P%d fell out of it while driving", n + 1);
		}
		if (c.bFull && !bHostSits)
			NetResult(1, "the host is not in it any more after the drive");
		CoopTrack("SELFTEST online %s: P%d drove %.1f m, %.1f m/s, at most %.2f m between the PCs while it moved, %.2f m after it", c.szName.c_str(), n + 1, s_cars.d1, s_cars.fTop, s_cars.fMoveOff, s_cars.fRestOff);
		if (!c.bFull)
			return CarGo(CP_OUT);
		s_cars.nTries = 0;
		if (s_cars.nGun >= 2)
		{
			s_cars.fShot = pMe->GetWeaponInfo().fireLastShot;
			NetAct(n, COOP_ACT_FIRE, 1.0f);
			return CarGo(CP_DGUN);
		}
		return CarGo(CP_CYCLE);
	case CP_DGUN:
		if (fIn < 1.8f)
			return 0;
		if (pMe->GetWeaponInfo().fireLastShot != s_cars.fShot)
			CarGood("the driver's gun fires");
		else
			NetResult(1, "P%d at the wheel holds FIRE for 1 s: the vehicle's gun does not fire", n + 1);
		return CarGo(CP_CYCLE);

	// The button for another seat (sprint), there and back.
	case CP_CYCLE:
	{
		if (s_cars.nSeats <= 2 && !(s_cars.nGun & 1))
			return CarGo(CP_OUT);
		// (free seats besides the wheel?)
		int nFree = s_cars.nSeats - 2 + ((s_cars.nGun & 1) ? 1 : 0) - (bHostSits && !m_players[0].idRide ? 1 : 0);
		if (nFree < 1)
			return CarGo(CP_OUT);
		s_cars.nSeat = nState;
		NetAct(n, COOP_ACT_SPRINT, 0.15f);
		return CarGo(CP_CYCLED);
	}
	case CP_CYCLED:
		if (fIn < 1.3f)
			return 0;
		if (!bSits)
			FAILED("P%d pressed the button for another seat and is out of the vehicle", n + 1);
		if (nState == s_cars.nSeat && s_cars.nTries < 2 && s_cars.nSeat == CPlayer::PVS_DRIVER)
		{
			s_cars.nTries++;
			return CarGo(CP_CYCLE);
		}
		if (nState == s_cars.nSeat && s_cars.nSeat == CPlayer::PVS_DRIVER)
		{
			NetResult(1, "P%d pressed the button for another seat three times and still sits at the wheel", n + 1);
			return CarGo(CP_OUT);
		}
		return CarGo(CP_CYCLESAME);
	case CP_CYCLESAME:
		if (!CarSame("another seat by button", fIn))
			return 0;
		if (nState != CPlayer::PVS_DRIVER && s_cars.nTries < 6)
		{
			s_cars.nTries++;
			s_cars.nSeat = nState;
			NetAct(n, COOP_ACT_SPRINT, 0.15f);
			return CarGo(CP_CYCLED);
		}
		if (nState != CPlayer::PVS_DRIVER)
			NetResult(1, "P%d pressed the button for another seat six times and never came back to the wheel", n + 1);
		return CarGo(CP_OUT);

	// Out with USE, standing.
	case CP_OUT:
		if (CarSpeed(pV) > 2.0f)
		{
			if (fIn < 3.0f)
				return 0;
		}
		s_cars.nTries = 0;
		NetAct(n, COOP_ACT_USE, 0.2f);
		return CarGo(CP_OUTSAME);
	case CP_OUTSAME:
		if (bSits)
			s_cars.vOut = pV->GetPos();
		if (bSits && fIn > 2.5f && s_cars.nTries < 2)
		{
			s_cars.nTries++;
			NetAct(n, COOP_ACT_USE, 0.2f);
			s_nt.fPhase = CoopSeconds();
			return 0;
		}
		if (fIn < 1.5f || (bSits && fIn < 2.6f))
			return 0;
		if (!CarSame("joined player out with USE", fIn))
			return 0;
		if (bSits || bSitsThere)
		{
			NetResult(1, "P%d pressed USE three times and is still in it (%s here, %s there)", n + 1, bSits ? "in" : "out", bSitsThere ? "in" : "out");
			SeatsEverybodyOut();
		}
		else
		{
			const char *szWhy = "";
			// (what lies between counts from where it was: it may have rolled on)
			if (!pMe->IsSwimming() && NetBadSpot(n, pEnt, pV, szWhy) && strncmp(szWhy, "against", 7) && (strncmp(szWhy, "behind", 6) || (pV->GetPos() - s_cars.vOut).Length() < 1.0f))
				NetResult(1, "P%d got out into a bad place: %s", n + 1, szWhy);
			float fOff = (pEnt->GetPos() - Vec3(rn.v[0], rn.v[1], rn.v[2])).Length();
			if (fOff > 1.5f)
				NetResult(1, "P%d got out, the two PCs have them %.1f m apart", n + 1, fOff);
		}
		if (!c.bFull && !s_cars.bBare)
			return CarGo(CP_END);
		SeatsEverybodyOut();
		return CarGo(CP_HWHEEL);

	// The host at the wheel.
	case CP_HWHEEL:
		if (fIn < 1.2f)
			return 0;
		CarBack(pV);
		BOARD_AGAIN();
		return CarGo(CP_HWHEELIN);
	case CP_HWHEELIN:
	{
		int nR = CarBoard(0, fIn);
		if (nR == 0)
			return 0;
		if (nR == 2 || pP1->m_stats.inVehicleState != CPlayer::PVS_DRIVER)
		{
			NetResult(1, "the host %s", nR == 2 ? "does not get in with USE" : "does not get the wheel of the empty vehicle");
			if (SEATS_TR(pP1Ent, 1) != 0)
				return 2;
		}
		BOARD_AGAIN();
		return CarGo(s_cars.bBare && !c.bFull ? CP_HDRIVE : CP_JOINERIN);
	}
	case CP_JOINERIN:
	{
		int nR = CarBoard(n, fIn);
		if (nR == 0)
			return 0;
		if (nR == 2)
		{
			bool bIn = StartRide(n, pMe, pV, "self-test");
			NetResult(1, "P%d does not get in with USE while the host is at the wheel (by script: %s)", n + 1, bIn ? "in" : "not either");
			if (!bIn)
				return CarGo(CP_END);
		}
		else
			CarGood("P%d gets in beside the host with USE", n + 1);
		return CarGo(CP_BOTHSAME);
	}
	case CP_BOTHSAME:
		if (fIn < 1.0f || !CarSame("host at the wheel, joined player with them", fIn))
			return 0;
		s_cars.nSeat = 1;
		s_cars.nBadSeats = 0;
		return CarGo((s_cars.nGun & 1) ? CP_GUNSEAT : CP_SEAT);
	case CP_GUNSEAT:
		if (SEATS_TR(pEnt, 2) != 0)
		{
			NetResult(1, "P%d does not get into the gunner's seat", n + 1);
			return CarGo(CP_SEAT);
		}
		s_cars.nTries = 0;
		return CarGo(CP_GUN);
	case CP_GUN:
		if (s_cars.nTries == 0)
		{
			if (fIn < 1.5f)
				return 0;
			s_cars.fShot = pMe->GetWeaponInfo().fireLastShot;
			s_cars.nTries = 1;
			NetAct(n, COOP_ACT_FIRE, 1.0f);
			return 0;
		}
		if (fIn < 3.5f)
			return 0;
		if (pMe->GetWeaponInfo().fireLastShot != s_cars.fShot)
			CarGood("the gunner fires");
		else
		{
			const CPlayer::PlayerStats &t = pMe->m_stats;
			const char *szLeft = 0;
			_snprintf(sz, sizeof(sz), "Coop_NT_Ammo(%d);", (int)s_nt.idVeh);
			RunScript(sz);
			if (!pSS->GetGlobalValue("g_NTAmmo", szLeft) || !szLeft)
				szLeft = "?";
			NetResult(1, "P%d in the gunner's seat holds FIRE for 1 s: the gun does not fire (weapon %d, clip %d, spare %d, %s; busy %.1f s, reloading %d, waits for the button up %d, allowed %d, swimming %d)", n + 1,
				pMe->GetSelectedWeaponId(), (int)t.ammo_in_clip, (int)t.ammo, szLeft, (float)t.weapon_busy, t.reloading ? 1 : 0,
				pMe->GetWaitForFireRelease() ? 1 : 0, t.crosshairOnScreen ? 1 : 0, pMe->IsSwimming() ? 1 : 0);
		}
		if (!CarSame("joined player at its gun", fIn - 3.2f))
			return 0;
		s_cars.nSeat = 2;
		return CarGo(CP_SEAT);
	case CP_SEAT:
	{
		// Every other seat.
		if (s_cars.nSeat < 2)
			s_cars.nSeat = 2;
		s_cars.nSeat++;
		if (s_cars.nSeat > s_cars.nSeats)
		{
			if (s_cars.nSeats > 2 && !s_cars.nBadSeats)
				CarGood("all %d passenger seats", s_cars.nSeats - 2);
			return CarGo(CP_HDRIVE);
		}
		int nR = SEATS_TR(pEnt, s_cars.nSeat);
		if (nR != 0)
		{
			NetResult(1, "P%d does not get into seat %d", n + 1, s_cars.nSeat);
			s_cars.nBadSeats++;
			return CarGo(CP_SEAT);
		}
		return CarGo(CP_SEATSAME);
	}
	case CP_SEATSAME:
	{
		if (fIn < 0.8f || (s_cars.fSame <= s_nt.fPhase + 0.6f && fIn < 5.0f))
			return 0;
		if (s_cars.fSame <= s_nt.fPhase + 0.6f)
		{
			NetResult(1, "P%d in seat %d: the two PCs do NOT agree: %s", n + 1, s_cars.nSeat, s_cars.szBad.c_str());
			s_cars.nBadSeats++;
		}
		// (where the body is seen on both)
		Vec3 vLo, vHi;
		pV->GetBBox(vLo, vHi);
		float fHere = (pEnt->GetPos() - pV->GetPos()).Length(), fOff = (pEnt->GetPos() - Vec3(rn.v[0], rn.v[1], rn.v[2])).Length(), fBox = 0.5f * (vHi - vLo).Length() + 1.5f;
		if (fHere > fBox || fOff > 1.5f)
		{
			NetResult(1, "P%d in seat %d: the body is %.1f m from the vehicle here, %.1f m between the two PCs", n + 1, s_cars.nSeat, fHere, fOff);
			s_cars.nBadSeats++;
		}
		s_cars.szLong = "";
		return CarGo(CP_SEAT);
	}

	// The host drives, the joined player gets out on the way.
	case CP_HDRIVE:
		if (pP1->m_stats.inVehicleState != CPlayer::PVS_DRIVER || !bHostSits)
		{
			NetResult(1, "the host is not at the wheel any more");
			return CarGo(CP_END);
		}
		s_cars.vFrom = pV->GetPos();
		s_cars.fTop = s_cars.fMoveOff = 0;
		st[1] = 1.0f;
		TestPad(0, m_players[0].nPad, 0, 3.5f, st, false);
		return CarGo(CP_HDROVE);
	case CP_HDROVE:
	{
		s_cars.fTop = max(s_cars.fTop, CarSpeed(pV));
		if (fIn < 2.8f)
			return 0;
		float d = (pV->GetPos() - s_cars.vFrom).Length();
		if (d < 1.5f)
		{
			if (s_cars.nStart != 77)
			{
				s_cars.nStart = 77;
				st[1] = -1.0f;
				TestPad(0, m_players[0].nPad, 0, 3.5f, st, false);
				s_nt.fPhase = CoopSeconds();
				return 0;
			}
			if (!s_cars.bBare)
				NetResult(1, "the host at the wheel, stick forwards and back: it only moved %.1f m", d);
		}
		if (s_cars.bBare)
		{
			s_cars.bBare = false;
			if (d < 1.5f)
				NetResult(2, "nobody gets it to move where it stands (P%d %.1f m, the host %.1f m)", n + 1, s_cars.dBare, d);
			else
				NetResult(1, "P%d at the wheel, stick forwards and back: it only moved %.1f m, with the host %.1f m from the same place", n + 1, s_cars.dBare, d);
			if (!c.bFull)
				return CarGo(CP_END);
		}
		if (!bSits)
			FAILED("P%d fell out of it while the host drove", n + 1);
		CoopTrack("SELFTEST online %s: the host drove %.1f m, %.1f m/s, at most %.2f m between the PCs while it moved", c.szName.c_str(), d, s_cars.fTop, s_cars.fMoveOff);
		s_cars.d1 = CarSpeed(pV);
		s_cars.nTries = 0;
		NetAct(n, COOP_ACT_USE, 0.2f);
		return CarGo(CP_JUMPED);
	}
	case CP_JUMPED:
		if (bSits)
			s_cars.vOut = pV->GetPos();
		if (bSits && fIn > 1.5f && s_cars.nTries < 2)
		{
			s_cars.nTries++;
			NetAct(n, COOP_ACT_USE, 0.2f);
			s_nt.fPhase = CoopSeconds();
			return 0;
		}
		if (fIn < 2.5f)
			return 0;
		if (bSits)
		{
			NetResult(1, "P%d does not get out with USE while it moves (%.1f m/s)", n + 1, s_cars.d1);
			return CarGo(CP_JUMPSAME);
		}
		{
			float fOff = (pEnt->GetPos() - Vec3(rn.v[0], rn.v[1], rn.v[2])).Length(), fSurface = 0;
			const char *szWhy = "";
			bool bBad = !pMe->IsSwimming() && !OverWater(pEnt->GetPos(), pEnt, fSurface) && NetBadSpot(n, pEnt, pV, szWhy) &&
				strncmp(szWhy, "against", 7) && (strncmp(szWhy, "behind", 6) || (pV->GetPos() - s_cars.vOut).Length() < 1.0f);
			bool bUp = pMe->IsAlive() && !p.bDowned && !(rn.nFlags & RP_DOWN);
			if (bBad || !bUp || fOff > 1.5f || bSitsThere)
				NetResult(1, "P%d got out at %.1f m/s: %s, %.1f m between the two PCs%s%s%s", n + 1, s_cars.d1, bUp ? "up" : "DOWN", fOff, bBad ? ", " : "", bBad ? szWhy : "", bSitsThere ? ", STILL seated there" : "");
			else
				CarGood("P%d gets out at %.1f m/s", n + 1, s_cars.d1);
		}
		return CarGo(CP_JUMPSAME);
	case CP_JUMPSAME:
		if (CarSpeed(pV) > 1.0f && fIn < 5.0f)
			return 0;
		if (!CarSame("host drives", fIn > 5.0f ? fIn - 5.0f : fIn))
			return 0;
		return CarGo(CP_END);

	// Destroyed at last: over on its roof, or blown up under the joined player.
	case CP_END:
	{
		const char *szLevel = m_pGame->GetLevelName();
		if (!c.bFull || (szLevel && stricmp(szLevel, "swamp") == 0))
			return 2;                        // (Swamp's only car is Valerie's)
		if (fIn < 0.3f)
		{
			SeatsEverybodyOut();
			return 0;
		}
		if (fIn < 1.8f)
			return 0;
		// (not beside one that is still to be tested: on 351 a Humvee took two buggies along)
		for (int k = s_cars.nAt + 1; k < (int)s_cars.list.size(); k++)
		{
			IEntity *pO = GetEntity(s_cars.list[k].id);
			float fO = pO && s_cars.list[k].szWhy.empty() ? (pO->GetPos() - s_cars.vCar).Length() : 1000.0f;
			if (fO < 40.0f)
			{
				CoopTrack("SELFTEST online %s: not destroyed at the end, %s is %.0f m away and still to be tested", c.szName.c_str(), s_cars.list[k].szName.c_str(), fO);
				return 2;
			}
		}
		{
			// (381, boatpull: it had tipped over and blown up by itself, the test put P2 into the wreck)
			int nWreck = 0;
			if (pV->GetScriptObject() && pV->GetScriptObject()->GetValue("bExploded", nWreck) && nWreck)
			{
				NetResult(1, "it blew up by itself during the test (on its side?)");
				return 2;
			}
		}
		CarBack(pV);
		// (a boat on its back turns over again by itself)
		s_cars.bBoom = c.bBoat || s_cars.bCars;
		if (!c.bBoat)
			s_cars.bCars = !s_cars.bCars;
		// (blown up: at the wheel, at the gun and in a passenger's seat in turn)
		static int s_nBoomSeat = 0;
		int nBoomSeat = s_cars.bBoom ? 1 + s_nBoomSeat++ % 3 : 1;
		if (nBoomSeat > 1 && SEATS_TR(pEnt, nBoomSeat) == 0)
			CoopTrack("SELFTEST online %s: P%d sits in seat %d for the blast", c.szName.c_str(), n + 1, nBoomSeat);
		else if (SEATS_TR(pEnt, 1) != 0)
		{
			NetResult(1, "P%d does not get back to the wheel", n + 1);
			return 2;
		}
		// (the host well away from the blast)
		NetPut(0, s_cars.vHome[0]);
		return CarGo(CP_FLIP);
	}
	case CP_FLIP:
		if (fIn < 2.0f)
			return 0;
		if (s_cars.bBoom)
		{
			_snprintf(sz, sizeof(sz), "Coop_NT_Boom(%d);", (int)s_nt.idVeh);
			RunScript(sz);
			return CarGo(CP_WRECK);
		}
		{
			// (by the host's own hand: more than 4 m up, so its driver's PC is told)
			Vec3 a = pV->GetAngles();
			a.y = CoopAngle180(a.y + 180.0f);
			pV->SetPos(pV->GetPos() + Vec3(0, 0, 5.0f));
			pV->SetAngles(a);
		}
		return CarGo(CP_FLIPOUT);
	case CP_FLIPOUT:
	{
		if (bSits && fIn < 8.0f)
			return 0;
		SRepCar look;
		CarLook(s_nt.idVeh, look);
		if (bSits && look.vZ[2] > 0.3f)
		{
			CoopTrack("SELFTEST online %s: landed on its wheels again, blown up instead", c.szName.c_str());
			s_cars.bBoom = true;
			_snprintf(sz, sizeof(sz), "Coop_NT_Boom(%d);", (int)s_nt.idVeh);
			RunScript(sz);
			return CarGo(CP_WRECK);
		}
		if (bSits)
			NetResult(1, "upside down for %.0f s, P%d still sits in it", fIn, n + 1);
		else
			CarGood("upside down: P%d is put out after %.1f s", n + 1, fIn);
		return CarGo(CP_WRECK);
	}
	case CP_WRECK:
	{
		SRepCar look;
		CarLook(s_nt.idVeh, look);
		if (!(look.nFlags & CAR_WRECK) && fIn < 8.0f)
			return 0;
		if (!(look.nFlags & CAR_WRECK))
		{
			NetResult(1, "%s, but no wreck after 8 s", s_cars.bBoom ? "blown up" : "upside down");
			return 2;
		}
		return CarGo(CP_WRECKSAME);
	}
	case CP_WRECKSAME:
	{
		if (fIn < 2.0f || ((bSits || bSitsThere) && fIn < 5.0f))
			return 0;
		if (!CarSame(s_cars.bBoom ? "blown up" : "upside down till it blew up", fIn - 1.0f))
			return 0;
		float fOff = (pEnt->GetPos() - Vec3(rn.v[0], rn.v[1], rn.v[2])).Length();
		bool bDownThere = (rn.nFlags & RP_DOWN) != 0;
		if (bSits || bSitsThere || fOff > 2.5f || bDownThere != p.bDowned)
			NetResult(1, "the wreck: P%d is %s and %s here, %s and %s there, %.1f m between the two PCs", n + 1, bSits ? "STILL in it" : "out", p.bDowned ? "down" : "up", bSitsThere ? "STILL in it" : "out",
				bDownThere ? "down" : "up", fOff);
		else
			CarGood("P%d is out of the wreck, %s on both", n + 1, p.bDowned ? "down" : "up");
		return 2;
	}

	// Gliders.
	case CP_FLY:
		s_cars.vFrom = s_cars.vLast = pV->GetPos();
		s_cars.fTop = s_cars.fMoveOff = 0;
		s_cars.szLong = "";
		st[1] = 1.0f;
		TestPad(n, n, 0, 25.0f, st, false);
		return CarGo(CP_LAND);
	case CP_LAND:
	{
		s_cars.fTop = max(s_cars.fTop, CarSpeed(pV));
		if (bSits)
			s_cars.vLast = pV->GetPos();
		CarPic(fIn - 0.5f, !(bSits && bSitsThere && fIn < 25.0f));
		float d = (s_cars.vLast - s_cars.vFrom).Length();
		if (bSits && bSitsThere && fIn < 25.0f)
			return 0;
		// (not down after 25 s: out in the air)
		TestPad(n, n, 0, 0.1f, st, false);
		if (fIn < 1.5f || d < 6.0f)
			NetResult(1, "the flight was over after %.1f s and %.1f m", fIn, d);
		else
			CarGood("P%d flew %.0f m in %.0f s", n + 1, d, fIn);
		if (!s_cars.szLong.empty())
			NetResult(1, "in the air: the two PCs did not agree for over 2.5 s: %s", s_cars.szLong.c_str());
		s_cars.szLong = "";
		CoopTrack("SELFTEST online %s: flight %.1f s, %.1f m/s, at most %.2f m between the PCs, %s", c.szName.c_str(), fIn, s_cars.fTop, s_cars.fMoveOff, bSits && bSitsThere ? "still in the air" : "landed");
		s_cars.nStart = bSits && bSitsThere ? 1 : 0;
		if (s_cars.nStart)
			NetAct(n, COOP_ACT_USE, 0.2f);
		return CarGo(CP_LANDED);
	}
	case CP_LANDED:
		if ((bSits || bSitsThere) && fIn < 4.0f)
			return 0;
		if (bSits || bSitsThere)
		{
			NetResult(1, "%s: P%d is %s here and %s there after 4 s", s_cars.nStart ? "USE in the air" : "landed", n + 1, bSits ? "STILL in it" : "out", bSitsThere ? "STILL in it" : "out");
			SeatsEverybodyOut();
		}
		else
			CarGood("%s: out on both PCs after %.1f s", s_cars.nStart ? "USE in the air" : "landed", fIn);
		NetPut(n, s_cars.vHome[1]);
		NetPut(0, s_cars.vHome[0]);
		if (!c.bFull)
			return 2;
		return CarGo(CP_HFLY);
	case CP_HFLY:
		if (fIn < 2.0f)
			return 0;
		CarBack(pV);
		BOARD_AGAIN();
		return CarGo(CP_HFLYING);
	case CP_HFLYING:
	{
		int nR = CarBoard(0, fIn);
		if (nR == 0)
			return 0;
		if (nR == 2)
			FAILED("the host does not get onto the glider with USE");
		s_cars.vFrom = pV->GetPos();
		s_cars.fMoveOff = 0;
		s_cars.szLong = "";
		st[1] = 1.0f;
		TestPad(0, m_players[0].nPad, 0, 4.0f, st, false);
		return CarGo(CP_HFLYSAME);
	}
	case CP_HFLYSAME:
		if (fIn < 3.0f && bHostSits)
			return 0;
		if (!CarSame("host flies", fIn > 3.0f ? fIn - 3.0f : fIn))
			return 0;
		CoopTrack("SELFTEST online %s: the host flew %.0f m, at most %.2f m between the PCs", c.szName.c_str(), (pV->GetPos() - s_cars.vFrom).Length(), s_cars.fMoveOff);
		SeatsEverybodyOut();
		NetPut(0, s_cars.vHome[0]);
		return CarGo(CP_HLAND);
	case CP_HLAND:
		if (fIn < 1.0f || !CarSame("host off the glider", fIn))
			return 0;
		return 2;
	}
	#undef SEATS_TR
	#undef BOARD_AGAIN
	FAILED("error in the test: step %d", ph);
}

//////////////////////////////////////////////////////////////////////
// The run.
//////////////////////////////////////////////////////////////////////
static void CarFile(const char *szFmt, ...)
{
	char sz[1200];
	va_list va;
	va_start(va, szFmt);
	_vsnprintf(sz, sizeof(sz), szFmt, va);
	va_end(va);
	sz[sizeof(sz) - 1] = 0;
	FILE *f = fopen("coop_vehicles_results.txt", "at");
	if (!f)
		return;
	fprintf(f, "%s\n", sz);
	fclose(f);
}

static string CarKey(const char *szLevel, const char *szName)
{
	string sz = string(szLevel) + (szName ? " " : "") + (szName ? szName : "");
	for (size_t i = 0; i < sz.size(); i++)
		sz[i] = (char)tolower((unsigned char)sz[i]);
	return sz;
}

// Which ones failed, by their last line in the results file.
static void CarsFailed()
{
	std::map<string, int> last, whole;
	FILE *f = fopen("coop_vehicles_results.txt", "rt");
	char sz[1400], szLevel[64], szName[128], szClass[64], szKind[32], szLong[32];
	while (f && fgets(sz, sizeof(sz), f))
	{
		szLevel[0] = szName[0] = szKind[0] = szLong[0] = 0;
		if (strstr(sz, ": stopped:"))
		{
			if (sscanf(sz, "%60[^:]", szLevel) == 1)
				whole[CarKey(szLevel, 0)] = 2;
			continue;
		}
		if (sscanf(sz, "%60s %120s %60s %30s %30s", szLevel, szName, szClass, szKind, szLong) < 4)
			continue;
		last[CarKey(szLevel, szName)] = strcmp(szKind, "FAIL") ? 0 : strncmp(szLong, "long", 4) ? 1 : 2;
	}
	if (f)
		fclose(f);
	int nAll = 0;
	for (std::map<string, int>::iterator it = last.begin(); it != last.end(); ++it)
		if (it->second)
		{
			nAll++;
			s_cars.again[it->first] = it->second;
			s_cars.again[it->first.substr(0, it->first.find(' '))] = 1;
		}
	for (std::map<string, int>::iterator iw = whole.begin(); iw != whole.end(); ++iw)
	{
		// (stopped before its first vehicle, and not done since)
		std::map<string, int>::iterator il = last.lower_bound(iw->first + " ");
		if (il == last.end() || strncmp(il->first.c_str(), (iw->first + " ").c_str(), iw->first.size() + 1))
			s_cars.again[iw->first] = 2;
	}
	CoopTrack("SELFTEST online vehicles: %d vehicles have FAIL as their last result%s", nAll, f ? "" : " (there is no coop_vehicles_results.txt)");
}

// The next level of the run behind the one at nAt - 1 (-1 = none).
static int CarsNextLevel(int nAt)
{
	for (; nAt < kCarLevels; nAt++)
		if (!s_cars.bFailed || s_cars.again.find(CarKey(s_carLevels[nAt], 0)) != s_cars.again.end())
			return nAt;
	return -1;
}

// On the joined PC: what its vehicle does while it drives (tests only).
static void CarPedals(float fNow)
{
	static float s_fAt = 0;
	if (!coop_net_test || !coop_net_test->GetIVal() || (fNow < s_fAt && s_fAt - fNow < 2.0f))
		return;
	s_fAt = fNow + 1.0f;
	CPlayer *pMe = TPlayer(TEntity(TGame()->m_pClient->GetPlayerId()));
	if (!pMe || !pMe->GetVehicle() || pMe->m_stats.inVehicleState != CPlayer::PVS_DRIVER)
		return;
	IEntity *pV = pMe->GetVehicle()->GetEntity();
	pe_status_vehicle sv;
	if (!pV || !pV->GetPhysics())
		return;
	Vec3 v = pV->GetPos();
	if (stricmp(pV->GetEntityClassName(), "Boat") == 0 || stricmp(pV->GetEntityClassName(), "InflatableBoat") == 0)
	{
		pe_status_dynamics sd;
		pe_status_awake sa;
		bool bDyn = pV->GetPhysics()->GetStatus(&sd) != 0;
		CoopTrack("net test: I drive %s at %.2f %.2f %.2f: water at %.2f, its engine %s, %s, %.1f m/s", pV->GetName(), v.x, v.y, v.z,
			TGame()->GetSystem()->GetI3DEngine()->GetWaterLevel(pV), pMe->GetVehicle()->m_btInWater ? "is in the water" : "is OUT of the water: does nothing",
			pV->GetPhysics()->GetStatus(&sa) ? "awake" : "asleep", bDyn ? Vec3(sd.v).Length() : 0.0f);
		return;
	}
	if (!pV->GetPhysics()->GetStatus(&sv))
		return;
	CoopTrack("net test: I drive %s at %.2f %.2f %.2f: pedal %.2f, handbrake %d, brake %.2f, gear %d, %.0f rpm, clutch %.2f, wheels on the ground %d, touches %d things, %.1f m/s, frame %.0f ms", pV->GetName(), v.x, v.y, v.z,
		sv.pedal, sv.bHandBrake, sv.footbrake, sv.iCurGear, sv.engineRPM, sv.clutch, sv.bWheelContact, sv.nActiveColliders, Vec3(sv.vel).Length(), TGame()->GetSystem()->GetITimer()->GetFrameTime() * 1000.0f);
}

static bool CarsStart(const string &szArg)
{
	s_cars = SCars();
	s_cars.bOn = true;
	string sz = szArg + ":";
	while (!sz.empty())
	{
		size_t k = sz.find(':');
		if (k == string::npos)
			break;
		string t = sz.substr(0, k);
		sz = sz.substr(k + 1);
		if (t.empty())
			continue;
		bool bLevel = false;
		for (int i = 0; i < kCarLevels; i++)
			if (stricmp(t.c_str(), s_carLevels[i]) == 0)
			{
				s_cars.szGoTo = s_carLevels[i];
				bLevel = true;
			}
		if (bLevel)
			continue;
		if (stricmp(t.c_str(), "one") == 0)
			s_cars.bOne = true;
		else if (stricmp(t.c_str(), "full") == 0)
			s_cars.bAllFull = true;
		else if (stricmp(t.c_str(), "failed") == 0)
			s_cars.bFailed = true;
		else
			s_cars.szFilter = t;
	}
	if (s_cars.bFailed)
	{
		CarsFailed();
		int nFirst = CarsNextLevel(0);
		if (s_cars.szGoTo.empty() && nFirst >= 0)
			s_cars.szGoTo = s_carLevels[nFirst];
		return nFirst >= 0;
	}
	return true;
}

// Everybody up and on foot (in the water is fine: boats).
bool CCoopManager::CarsReady(string &szWhy)
{
	float fNow = CoopSeconds();
	int n = s_nt.n;
	bool bDo = fNow - s_cars.fDo > 2.0f || fNow < s_cars.fDo;
	if (bDo)
		s_cars.fDo = fNow;
	#define NOT_YET(sz) { szWhy = sz; s_cars.fOk = 0; return false; }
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
	if (!CoopNetSlot(n) || !Answers(n) || fNow - s_rep[n].fAt > 1.5f || !(s_rep[n].h.nFlags & RH_IN))
		NOT_YET("the joined player is not in the game");
	if (m_players[0].nPad < 0)
		m_players[0].nPad = 0;
	bool bSeat = false;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *pi = m_players[i].bActive || i == 0 ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		if (!pi || !pi->GetEntity())
		{
			if (i == 0 || i == n)
				NOT_YET("a player has no body");
			continue;
		}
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
		if (pi->m_pMountedWeapon)
		{
			if (bDo)
				LeaveMountedGun(i, pi, "self-test");
			NOT_YET("somebody is at a mounted gun");
		}
	}
	if (bSeat)
	{
		if (bDo)
			SeatsEverybodyOut();
		NOT_YET("somebody sits in a vehicle");
	}
	#undef NOT_YET
	if (s_cars.fOk <= 0 || s_cars.fOk > fNow)
		s_cars.fOk = fNow;
	return fNow - s_cars.fOk > (s_cars.bListed ? 1.0f : 5.0f);
}

void CCoopManager::CarsList()
{
	CarScripts();
	RunScript("Coop_NT_List();");
	const char *sz = 0;
	if (!m_pGame->GetSystem()->GetIScriptSystem()->GetGlobalValue("g_NTList", sz) || !sz)
		sz = "";
	s_cars.list.clear();
	s_cars.kinds.clear();
	s_cars.nAt = 0;
	string szAll = sz;
	for (const char *q = szAll.c_str(); q && *q;)
	{
		int id = 0;
		char szWhy[64];
		szWhy[0] = 0;
		if (sscanf(q, "%d %63[^;];", &id, szWhy) < 2)
			break;
		q = strchr(q, ';');
		if (q)
			q++;
		IEntity *pV = TEntity((EntityId)id);
		if (!pV)
			continue;
		SCar c;
		c.id = (EntityId)id;
		c.szName = pV->GetName();
		c.szClass = pV->GetEntityClassName();
		c.szWhy = pV->IsHidden() ? "hidden until later in the level" : strcmp(szWhy, "-") == 0 ? "" : szWhy;
		c.bFull = false;
		c.bGlider = stricmp(c.szClass.c_str(), "Paraglider") == 0;
		c.bBoat = strstr(c.szClass.c_str(), "oat") != 0;
		if (strncmp(c.szName.c_str(), "CoopGlider", 10) == 0 || s_cars.done[c.szName])
			continue;
		if (!s_cars.szFilter.empty() && stricmp(s_cars.szFilter.c_str(), c.szName.c_str()) && stricmp(s_cars.szFilter.c_str(), c.szClass.c_str()))
			continue;
		int nAgain = 0;
		if (s_cars.bFailed)
		{
			const char *szLevel = m_pGame->GetLevelName();
			std::map<string, int>::iterator ia = s_cars.again.find(CarKey(szLevel, c.szName.c_str())), il = s_cars.again.find(CarKey(szLevel, 0));
			nAgain = ia != s_cars.again.end() ? ia->second : 0;
			if (!nAgain && (il == s_cars.again.end() || il->second != 2))
				continue;
			c.bFull = nAgain == 2;
			if (nAgain)
			{
				s_cars.list.push_back(c);
				continue;
			}
		}
		if (c.szWhy.empty() && (s_cars.bAllFull || !s_cars.kinds[c.szClass]))
		{
			c.bFull = true;
			s_cars.kinds[c.szClass] = true;
		}
		s_cars.list.push_back(c);
	}
	IEntity *p0 = GetEntity(GetP1Id()), *p1 = GetEntity(m_players[s_nt.n].id);
	if (p0)
		s_cars.vHome[0] = p0->GetPos();
	s_cars.vHome[1] = p1 ? p1->GetPos() : s_cars.vHome[0];
	s_cars.nLevel = m_nLevelCounter;
	CoopTrack("SELFTEST online vehicles %s: %d vehicles", m_pGame->GetLevelName(), (int)s_cars.list.size());
}

void CCoopManager::CarsTick()
{
	float fNow = CoopSeconds(), fFrame = CLAMP(fNow - s_cars.fFrame, 0.0f, 1.0f);
	s_cars.fFrame = fNow;
	if (coop_death_restart->GetIVal() != 0)
		coop_death_restart->Set(0);              // (one downed player never loads the checkpoint here)
	const char *szLevel = m_pGame->GetLevelName();
	string szHere = szLevel ? szLevel : "";
	if (s_cars.fStage <= 0)
		s_cars.fStage = fNow;

	if (s_cars.nStage == 0)
	{
		string szWhy;
		if (!CarsReady(szWhy))
		{
			if (fNow - s_cars.fStage > 240.0f)
			{
				s_szNetCase = "vehicles " + szHere;
				NetResult(1, "stopped: %s for 4 minutes", szWhy.c_str());
				CarFile("%s: stopped: %s", szHere.c_str(), szWhy.c_str());
				NetTestEnd();
			}
			return;
		}
		if (!s_cars.szGoTo.empty() && stricmp(s_cars.szGoTo.c_str(), szHere.c_str()) != 0)
		{
			s_cars.nLevel = m_nLevelCounter;
			g_coopEvents.push_back("levelend:" + s_cars.szGoTo);
			s_cars.nStage = 2;
			s_cars.fStage = fNow;
			return;
		}
		s_cars.szGoTo = "";
		if (!s_cars.bListed || s_cars.nLevel != m_nLevelCounter)
		{
			if (!s_cars.bListed)
				s_cars.done.clear();
			CarsList();
			if (!s_cars.bListed)
			{
				s_cars.nPassLevel = s_nt.nPass;
				s_cars.nFailLevel = s_nt.nFail;
			}
			s_cars.bListed = true;
		}
		if (s_cars.nAt >= (int)s_cars.list.size())
		{
			CoopTrack("SELFTEST online vehicles %s: all done here, %d PASS, %d FAIL", szHere.c_str(), s_nt.nPass - s_cars.nPassLevel, s_nt.nFail - s_cars.nFailLevel);
			int nNext = 0;
			for (int i = 0; i < kCarLevels; i++)
				if (stricmp(s_carLevels[i], szHere.c_str()) == 0)
					nNext = i + 1;
			nNext = CarsNextLevel(nNext);
			if (s_cars.bOne || nNext < 0)
			{
				NetTestEnd();
				return;
			}
			s_cars.szGoTo = s_carLevels[nNext];
			s_cars.fStage = fNow;
			return;
		}
		SCar &c = s_cars.list[s_cars.nAt];
		s_szNetCase = szHere + " " + c.szName;
		IEntity *pNext = GetEntity(c.id);
		int nWreck = 0;
		if (pNext && pNext->GetScriptObject() && pNext->GetScriptObject()->GetValue("bExploded", nWreck) && nWreck)
			c.szWhy = "a wreck already";
		if (!c.szWhy.empty() || !GetEntity(c.id))
		{
			NetResult(2, "%s: %s", c.szClass.c_str(), c.szWhy.empty() ? "gone" : c.szWhy.c_str());
			CarFile("%-10s %-32s %-14s SKIPPED %s", szHere.c_str(), c.szName.c_str(), c.szClass.c_str(), c.szWhy.empty() ? "gone" : c.szWhy.c_str());
			s_cars.done[c.szName] = true;
			s_cars.nAt++;
			return;
		}
		CoopTrack("SELFTEST online %s: begins (%s, %s test, %d of %d)", s_szNetCase.c_str(), c.szClass.c_str(), c.bFull ? "long" : "short", s_cars.nAt + 1, (int)s_cars.list.size());
		s_nt.idVeh = c.id;
		s_nt.nPhase = 0;
		s_nt.fPhase = s_nt.fCase = fNow;
		s_cars.nStart = s_cars.nTries = s_cars.nGood = 0;
		s_cars.nFail0 = s_nt.nFail;
		s_cars.fSame = s_cars.fBad = s_cars.fMoveOff = s_cars.fRestOff = 0;
		s_cars.szBad = s_cars.szLong = s_cars.szDone = s_szNetFails = "";
		s_cars.bScene = s_cars.bBare = false;
		s_cars.nPic = 0;
		s_cars.nStage = 1;
		return;
	}
	if (s_cars.nStage == 2)
	{
		// On the way to another level.
		if (m_nLevelCounter != s_cars.nLevel && IsGameRunning() && stricmp(szHere.c_str(), s_cars.szGoTo.c_str()) == 0)
		{
			s_cars.bListed = false;
			s_cars.nStage = 0;
			s_cars.fStage = fNow;
			s_cars.fOk = 0;
			return;
		}
		if ((IsVideoUp() || IsCutscene()) && (fNow - s_cars.fDo > 3.0f || fNow < s_cars.fDo))
		{
			s_cars.fDo = fNow;
			TestPad(0, 0, COOP_PAD_A, 1.4f, 0, false);
		}
		if (fNow - s_cars.fStage > 240.0f)
		{
			s_szNetCase = "vehicles " + s_cars.szGoTo;
			NetResult(1, "the level is not there after 4 minutes");
			NetTestEnd();
		}
		return;
	}

	SCar &c = s_cars.list[s_cars.nAt];
	int nR = 0;
	bool bGone = !IsGameRunning() || m_nLevelCounter != s_cars.nLevel;
	if (!bGone && (IsCutscene() || IsVideoUp() || CoopNetWaiting()))
	{
		// (a vehicle test drives through the level's triggers: the clock stands meanwhile)
		s_cars.bScene = true;
		s_nt.fPhase += fFrame;
		s_nt.fCase += fFrame;
		s_cars.fSame = 0;
		if (!CoopNetWaiting() && (fNow - s_cars.fDo > 3.0f || fNow < s_cars.fDo))
		{
			s_cars.fDo = fNow;
			TestPad(0, 0, COOP_PAD_A, 1.4f, 0, false);
		}
		return;
	}
	if (bGone)
	{
		NetResult(1, "the level was loaded again or left in step %d", s_nt.nPhase);
		nR = 2;
	}
	else if (!CoopNetSlot(s_nt.n) || !Answers(s_nt.n))
	{
		NetResult(1, "the joined PC does not answer any more in step %d", s_nt.nPhase);
		nR = 2;
	}
	else if (fNow - s_nt.fCase > 240.0f)
	{
		NetResult(1, "stopped after 4 minutes in step %d", s_nt.nPhase);
		nR = 2;
	}
	else
	{
		if (fNow - s_cars.fAsk > 0.25f || fNow < s_cars.fAsk)
		{
			s_cars.fAsk = fNow;
			SOut out;
			unsigned char nKind = eTCar;
			unsigned int id = s_nt.idVeh;
			out.Put(&nKind, 1);
			out.Put(&id, 4);
			out.Send(s_nt.n);
		}
		nR = CarStep(c, s_nt.nPhase, fNow - s_nt.fPhase);
	}
	if (nR != 2)
		return;
	if (s_cars.bBare)
	{
		s_cars.bBare = false;
		NetResult(1, "P%d at the wheel, stick forwards and back: it only moved %.1f m (the host did not get to try)", s_nt.n + 1, s_cars.dBare);
	}
	int nBad = s_nt.nFail - s_cars.nFail0;
	const char *szScene = s_cars.bScene ? " (a cutscene or a wait came in between)" : "";
	if (!nBad)
		NetResult(0, "%s, %s test, %d checks: %s%s", c.szClass.c_str(), c.bFull ? "long" : "short", s_cars.nGood, s_cars.szDone.c_str(), szScene);
	else
		CoopTrack("SELFTEST online %s: %d FAIL%s; fine: %s", s_szNetCase.c_str(), nBad, szScene, s_cars.szDone.c_str());
	CarFile("%-10s %-32s %-14s %s %s, %d checks fine%s%s", szHere.c_str(), c.szName.c_str(), c.szClass.c_str(), nBad ? "FAIL" : "PASS", c.bFull ? "long" : "short", s_cars.nGood, szScene, s_szNetFails.c_str());
	if (IsGameRunning() && m_nLevelCounter == s_cars.nLevel)
		SeatsEverybodyOut();
	s_cars.done[c.szName] = true;
	s_cars.nAt++;
	s_cars.nStage = 0;
	s_cars.fStage = fNow;
	s_cars.fOk = 0;
}
