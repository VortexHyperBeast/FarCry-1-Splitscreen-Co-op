// Self-tests "watercar" and "brokenbody" (coop_selftest=online:watercar,brokenbody; included by CoopNetTest.cpp).
// Run 429, Swamp: getting out of a car in the water left the joined player without a real place on their own PC.
// Both PCs look at every body on every frame: a report four times a second can miss a jump.

extern int g_nCoopBroken;                       // XPlayer.cpp: how often a body had to be put right

static struct SBodyWatch
{
	bool     bOn;
	EntityId idCar;                             // 0 = by the place where each began
	int      nBroken, nUnreal, nJump;
	float    fFar, fStep, fOut;                 // worst distance (for 0.3 s or longer), worst step on foot, farthest from the car when they got out
	string   szWho;
	struct { bool bStart, bOut; Vec3 v0, vLast; float fFarAt, fFootAt; } p[COOP_MAX_PLAYERS];
} s_bw;

static void BodyWatchStart(EntityId idCar)
{
	s_bw.bOn = true;
	s_bw.idCar = idCar;
	s_bw.nBroken = g_nCoopBroken;
	s_bw.nUnreal = s_bw.nJump = 0;
	s_bw.fFar = s_bw.fStep = s_bw.fOut = 0;
	s_bw.szWho = "";
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		s_bw.p[i].bStart = s_bw.p[i].bOut = false;
		s_bw.p[i].fFarAt = s_bw.p[i].fFootAt = -1.0f;
	}
}

void CCoopManager::BodyWatchFrame()
{
	if (!s_bw.bOn)
		return;
	float fNow = CoopSeconds();
	IEntity *pCar = s_bw.idCar ? GetEntity(s_bw.idCar) : 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *pi = i == 0 || m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		if (!pi || !pi->GetEntity())
			continue;
		Vec3 v = pi->GetEntity()->GetPos();
		if (!CoopNetRealPlace(v) || v.x == 0.0f || v.y == 0.0f)
		{
			if (!s_bw.nUnreal++)
				s_bw.szWho = pi->GetEntity()->GetName();
			continue;
		}
		bool bFoot = !pi->m_pVehicle && !m_players[i].idRide && !pi->GetEntity()->IsBound();
		if (!s_bw.p[i].bStart)
			s_bw.p[i].v0 = v;
		// (in the car and when they get out: from the car. After that from where they got out: without a driver the
		// game lets a car roll on for 3 s before it brakes, 443: 45 m.)
		bool bCar = pCar && !(bFoot && s_bw.p[i].bOut);
		float d = (v - (bCar ? pCar->GetPos() : s_bw.p[i].v0)).Length();
		if (!bFoot)
			s_bw.p[i].bOut = false;
		else if (bCar && d <= 25.0f)
		{
			s_bw.p[i].bOut = true;
			s_bw.p[i].v0 = v;
			s_bw.fOut = max(s_bw.fOut, d);
		}
		if (d <= 25.0f)
			s_bw.p[i].fFarAt = -1.0f;
		else if (s_bw.p[i].fFarAt < 0)
			s_bw.p[i].fFarAt = fNow;
		if ((d <= 25.0f || fNow - s_bw.p[i].fFarAt > 0.3f) && d > s_bw.fFar)
			s_bw.fFar = d;
		if (!bFoot)
			s_bw.p[i].fFootAt = -1.0f;
		else if (s_bw.p[i].fFootAt < 0)
			s_bw.p[i].fFootAt = fNow;            // (the way out of the seat is no jump)
		else if (s_bw.p[i].bStart)
		{
			float s = (v - s_bw.p[i].vLast).Length();
			s_bw.fStep = max(s_bw.fStep, s);
			if (s > 8.0f)
			{
				if (!s_bw.nJump++)
					s_bw.szWho = pi->GetEntity()->GetName();
			}
		}
		s_bw.p[i].vLast = v;
		s_bw.p[i].bStart = true;
	}
}

// True = nothing wrong. bAsked: the test broke a body itself.
static bool BodyWatchEnd(string &szOut, bool bAsked)
{
	int nBroken = g_nCoopBroken - s_bw.nBroken;
	char sz[260];
	bool bOk = s_bw.bOn && !s_bw.nUnreal && !s_bw.nJump && s_bw.fFar <= 25.0f && (bAsked ? nBroken > 0 : nBroken == 0);
	_snprintf(sz, sizeof(sz), "%s at most %.1f m off, got out %.1f m from the car, longest step on foot %.1f m%s%s, body broken %d times%s", s_bw.bOn ? "" : "NOT watched,", s_bw.fFar, s_bw.fOut, s_bw.fStep,
		s_bw.nUnreal ? ", NO real place: " : s_bw.nJump ? ", JUMPS: " : "", s_bw.szWho.c_str(), nBroken, bAsked && !nBroken ? " (the test's own break was NOT noticed)" : "");
	sz[sizeof(sz) - 1] = 0;
	s_bw.bOn = false;
	szOut = sz;
	return bOk;
}

// Joined PC: f > 0 watch by that vehicle, -1 by the places now, 0 over, -2 over (the break was the test's).
static void BodyWatchHere(float f)
{
	if (f > 0 || f == -1.0f)
	{
		BodyWatchStart(f > 0 ? (EntityId)(int)f : 0);
		return;
	}
	SNote nt;
	string sz;
	nt.nKind = BodyWatchEnd(sz, f == -2.0f) ? 0 : 1;
	nt.sz = "on the joined PC:" + sz;
	s_notes.push_back(nt);
	NotesSend();
}

void CCoopManager::BreakBody(int nSlot)
{
	CPlayer *pi = nSlot == 0 || m_players[nSlot].bActive ? GetPlayer(nSlot == 0 ? GetP1Id() : m_players[nSlot].id) : 0;
	if (pi)
		pi->CoopBreakBody();
	CoopTrack("tester: %s", pi ? "that player's speed is no number now" : "no such player");
}

// Open water of a depth, even ground, nothing standing there; the nearest to vFrom.
static bool WaterSpot(const Vec3 &vFrom, float fMin, float fMax, Vec3 &vBed, float &fTop)
{
	I3DEngine *p3D = TGame()->GetSystem()->GetI3DEngine();
	IPhysicalWorld *pW = TGame()->GetSystem()->GetIPhysicalWorld();
	float fSize = (float)p3D->GetTerrainSize() - 30.0f;
	for (int nR = 0; nR < 100; nR++)
		for (int nA = 0; nA < 24; nA++)
		{
			float a = DEG2RAD(15.0f * nA), fR = 10.0f + 4.0f * nR;
			Vec3 v(vFrom.x + sinf(a) * fR, vFrom.y + cosf(a) * fR, 0);
			if (v.x < 30.0f || v.y < 30.0f || v.x > fSize || v.y > fSize)
				continue;
			v.z = p3D->GetTerrainElevation(v.x, v.y);
			float w = p3D->GetWaterLevel(&v);
			if (w - v.z < fMin || w - v.z > fMax)
				continue;
			bool bOk = true;
			ray_hit hit;
			for (int k = 0; k < 8 && bOk; k++)
			{
				Vec3 vDir(sinf(DEG2RAD(45.0f * k)), cosf(DEG2RAD(45.0f * k)), 0);
				float z = p3D->GetTerrainElevation(v.x + vDir.x * 3.5f, v.y + vDir.y * 3.5f);
				bOk = fabsf(z - v.z) < (fMax > 3.0f ? 2.5f : 0.9f) && w - z > 0.2f &&
					!pW->RayWorldIntersection(vectorf(v + Vec3(0, 0, 1.6f)), vectorf(vDir * 6.0f), ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable, &hit, 1);
			}
			if (!bOk)
				continue;
			vBed = v;
			fTop = w;
			return true;
		}
	return false;
}

// (kinds of water; the last is a car that still drives when they jump out)
static const struct { float fMin, fMax; bool bDrive; const char *szName; } s_water[] =
{
	{ 0.5f, 0.9f, false, "shallow water" }, { 1.3f, 1.9f, false, "water up to the chest" }, { 2.5f, 9.0f, false, "deep water" }, { 0.5f, 0.9f, true, "shallow water, the car still moving" },
};
static struct SWater { Vec3 vHome, aHome, vP[2], vBed, vOut; float fTop; int nRound, nSkip; bool bWorks, bThrown; EntityId idCar; } s_wt;
enum { kWaterRounds = 16 };

int CCoopManager::NetTestWater(int c, int ph)
{
	float fNow = CoopSeconds(), fIn = fNow - s_nt.fPhase;
	int n = s_nt.n;
	SRepPlayer &rn = s_rep[n].players[n];
	CPlayer *pMe = m_players[n].bActive ? GetPlayer(m_players[n].id) : 0, *pP1 = GetPlayer(GetP1Id());
	if (!pMe || !pP1 || !pMe->GetEntity() || !pP1->GetEntity())
		FAILED("a player is gone");
	IEntity *pEnt = pMe->GetEntity(), *pP1Ent = pP1->GetEntity();
	static const float s_stFwd[4] = { 0, 1, 0, 0 };
	char sz[300];
	#define WT_GO(k) { s_nt.nPhase = (k); s_nt.fPhase = fNow; return 0; }

	if (c == NC_BROKENBODY)
	{
		// 0 the joined player on their own PC, 1 their body on the host's, 2 player 1
		static const char *s_szWho[] = { "the joined player on their own PC", "the joined player on the host's PC", "player 1" };
		if (ph == 0)
			s_wt.nRound = 0;
		if (ph == 0 || ph == 1)
		{
			if (fIn < 1.0f)
				return 0;
			s_wt.vP[0] = pP1Ent->GetPos();
			s_wt.vP[1] = pEnt->GetPos();
			s_notesIn.clear();
			s_bNotesAll = false;
			BodyWatchStart(0);
			Ask(n, eTBody, -1.0f);
			WT_GO(2)
		}
		if (ph == 2)
		{
			if (fIn < 1.0f)
				return 0;
			if (s_wt.nRound == 0)
				Ask(n, eTBreak, 0);
			else
				BreakBody(s_wt.nRound == 1 ? n : 0);
			WT_GO(3)
		}
		if (ph == 3)
		{
			if (fIn < 4.0f)
				return 0;
			Ask(n, eTBody, s_wt.nRound == 0 ? -2.0f : 0.0f);
			WT_GO(4)
		}
		if (ph == 4)
		{
			if (!s_bNotesAll && fIn < 6.0f)
				return 0;
			string szHost;
			bool bHost = BodyWatchEnd(szHost, s_wt.nRound > 0);
			float d1 = (pP1Ent->GetPos() - s_wt.vP[0]).Length(), d2 = (pEnt->GetPos() - s_wt.vP[1]).Length();
			float fOff = (pEnt->GetPos() - Vec3(rn.v[0], rn.v[1], rn.v[2])).Length();
			bool bThere = !s_notesIn.empty() && s_notesIn[0].nKind == 0;
			NetResult(bHost && bThere && d1 < 3.0f && d2 < 3.0f && fOff < 0.7f && !m_players[0].bDowned && !m_players[n].bDowned ? 0 : 1,
				"%s broken: P1 %.1f m and P%d %.1f m from before, %.2f m between the PCs; host:%s; %s", s_szWho[s_wt.nRound], d1, n + 1, d2, fOff, szHost.c_str(),
				s_notesIn.empty() ? "the joined PC said NOTHING" : s_notesIn[0].sz.c_str());
			if (++s_wt.nRound < 3)
				WT_GO(1)
			WT_GO(5)
		}
		return NetTestWalk(ph - 5, "after the broken bodies");
	}

	// "watercar": even rounds the joined player drives, odd ones player 1; each kind of water twice
	int nKind = (s_wt.nRound / 2) % 4, nDrv = (s_wt.nRound & 1) ? 0 : n, nCo = nDrv ? 0 : n;
	if (ph == 0)
	{
		if (fIn < 0.5f)
			return 0;
		s_wt.nRound = s_wt.nSkip = 0;
		IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
		int nId = 0;
		pSS->SetGlobalValue("g_CoopTestVeh", 0);
		_snprintf(sz, sizeof(sz), "Coop_TestVehicle(%d, 0);", (int)pEnt->GetId());
		RunScript(sz);
		CoopGetNumber(pSS, "g_CoopTestVeh", nId);
		IEntity *pV = nId > 0 ? GetEntity((EntityId)nId) : 0;
		if (!pV)
			SKIP("no free car in this level now");
		s_nt.idVeh = (EntityId)nId;
		s_wt.vHome = pV->GetPos();
		s_wt.aHome = pV->GetAngles();
		CoopTrack("SELFTEST online watercar: with %s", pV->GetName());
		WT_GO(1)
	}
	IEntity *pV = GetEntity(s_nt.idVeh);
	if (!pV)
		FAILED("the car is gone in round %d", s_wt.nRound + 1);
	CPlayer *pDrv = nDrv ? pMe : pP1, *pCo = nCo ? pMe : pP1;
	bool bDrv = pDrv->m_pVehicle != 0, bCo = pCo->m_pVehicle || m_players[nCo].idRide;
	switch (ph)
	{
	case 1:
		// The car at home again, both beside it.
		if (s_wt.nRound >= kWaterRounds)
		{
			pV->SetPos(s_wt.vHome);
			pV->SetAngles(s_wt.aHome);
			CarStop(pV);
			if (s_wt.nSkip)
				NetResult(2, "%d of %d rounds not run, no such water within 400 m of the car", s_wt.nSkip, (int)kWaterRounds);
			CarPlace(n, 0);
			CarPlace(0, 1);
			WT_GO(9)
		}
		if (!WaterSpot(s_wt.vHome, s_water[nKind].fMin, s_water[nKind].fMax, s_wt.vBed, s_wt.fTop))
		{
			s_wt.nSkip++;
			s_wt.nRound++;
			return 0;
		}
		pV->SetPos(s_wt.vHome + Vec3(0, 0, 0.2f));
		pV->SetAngles(s_wt.aHome);
		CarStop(pV);
		CarPlace(n, 0);
		CarPlace(0, 1);
		WT_GO(2)
	case 2:
		if (fIn < 2.0f)
			return 0;
		_snprintf(sz, sizeof(sz), "Coop_TestDrive(%d, %d);", (int)s_nt.idVeh, (int)pDrv->GetEntity()->GetId());
		RunScript(sz);
		StartRide(nCo, pCo, pV, "self-test");
		WT_GO(3)
	case 3:
	{
		bool bIn = bDrv && bCo && rn.idSeat == (unsigned short)s_nt.idVeh;
		if (fIn < 1.0f || (!bIn && fIn < 6.0f))
			return 0;
		if (!bIn)
		{
			NetResult(1, "round %d: not in the car on land: driver %s, passenger %s, seat %d there", s_wt.nRound + 1, bDrv ? "in" : "NOT in", bCo ? "in" : "NOT in", rn.idSeat);
			SeatsEverybodyOut();
			s_wt.nRound++;
			WT_GO(1)
		}
		// Into the water with both aboard.
		pV->SetAngles(Vec3(0, 0, s_wt.aHome.z));
		pV->SetPos(Vec3(s_wt.vBed.x, s_wt.vBed.y, max(s_wt.vBed.z + 1.2f, s_wt.fTop + 0.3f)));
		CarStop(pV);
		s_notesIn.clear();
		s_bNotesAll = false;
		BodyWatchStart(s_nt.idVeh);
		Ask(n, eTBody, (float)(int)s_nt.idVeh);
		s_wt.bThrown = false;
		WT_GO(4)
	}
	case 4:
		if (fIn < 2.5f)
		{
			if (!bDrv && !bCo)
				s_wt.bThrown = true;             // (the game puts everybody out of a sunk car)
			return 0;
		}
		if (s_water[nKind].bDrive && bDrv)
			TestPad(nDrv, m_players[nDrv].nPad >= 0 ? m_players[nDrv].nPad : nDrv, 0, 2.2f, s_stFwd, false);
		WT_GO(5)
	case 5:
		if (fIn < (s_water[nKind].bDrive ? 1.5f : 0.1f))
			return 0;
		if (bCo)
			NetAct(nCo, COOP_ACT_USE, 0.2f);
		WT_GO(6)
	case 6:
		if (fIn < 0.5f)
			return 0;
		if (bDrv)
			NetAct(nDrv, COOP_ACT_USE, 0.2f);
		s_wt.vOut = pV->GetPos();
		WT_GO(7)
	case 7:
	{
		if (fIn < 4.0f)
			return 0;
		s_wt.bWorks = !bDrv && !bCo && !rn.idSeat;
		s_wt.vP[0] = pV->GetPos();
		Ask(n, eTBody, 0);
		WT_GO(8)
	}
	case 8:
	{
		if (!s_bNotesAll && fIn < 6.0f)
			return 0;
		string szHost;
		bool bHost = BodyWatchEnd(szHost, false), bThere = !s_notesIn.empty() && s_notesIn[0].nKind == 0;
		float fOff = (pEnt->GetPos() - Vec3(rn.v[0], rn.v[1], rn.v[2])).Length();
		bool bUp = !m_players[0].bDowned && !m_players[n].bDowned && pP1->IsAlive() && pMe->IsAlive();
		NetResult(bHost && bThere && s_wt.bWorks && bUp && fOff < 1.5f ? 0 : 1, "round %d, %s, %s drives: %s%s, the car went on %.0f m, %.2f m between the PCs; host:%s; %s", s_wt.nRound + 1, s_water[nKind].szName,
			nDrv ? "the joined player" : "player 1", s_wt.bWorks ? (s_wt.bThrown ? "put out by the sunk car" : "both out with USE") : "NOT both out of the car", bUp ? "" : ", somebody is DOWN", (s_wt.vP[0] - s_wt.vOut).Length(), fOff, szHost.c_str(),
			s_notesIn.empty() ? "the joined PC said NOTHING" : s_notesIn[0].sz.c_str());
		SeatsEverybodyOut();
		s_wt.nRound++;
		WT_GO(1)
	}
	}
	return NetTestWalk(ph - 9, "after all the swimming");
	#undef WT_GO
}
