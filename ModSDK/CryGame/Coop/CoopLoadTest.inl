// Self-test coop_selftest=loads (included by CoopNetTest.cpp): plain splitscreen, one new save loaded three times
// in the same level. After each load every player must have their own body, walk and look with their own controller,
// and only their own view may follow. (Up to v2.03 player 1 could get a partner's body after the second load.)
// First with the players in the game; if they are two, P3 and P4 join and all of it runs again.

bool CoopTestCam(int nSlot, Vec3 &vPos, Vec3 &vAng);   // CoopManager.cpp: the camera a view was last drawn with
extern int g_nCoopBodyErrors;

static struct SLoadTest
{
	bool  bOn, bFour;
	int   nStep, nRound, nPlayer, nLevel, nErrors, nGod, nRes[3];
	bool  bWay;
	float fAt, fUp, fYaw;
	Vec3  vSave, vBody[COOP_MAX_PLAYERS], vCam[COOP_MAX_PLAYERS], vAng[COOP_MAX_PLAYERS];
} s_ld;

static void LoadSay(int nKind, const char *szFmt, ...)
{
	char sz[400];
	va_list va;
	va_start(va, szFmt);
	_vsnprintf(sz, sizeof(sz), szFmt, va);
	va_end(va);
	sz[sizeof(sz) - 1] = 0;
	s_ld.nRes[nKind]++;
	CoopTrack("SELFTEST loads: %s - %dP, %s %d: %s", nKind == 0 ? "PASS" : nKind == 1 ? "FAIL" : "SKIPPED", g_pCoop->GetPlayerCount(), s_ld.nRound ? "after load" : "before any load,", s_ld.nRound, sz);
}

void CCoopManager::LoadTestStart()
{
	if (s_ld.bOn)
		return;                              // (the settings file is read again after every load)
	s_ld.nRes[0] = s_ld.nRes[1] = s_ld.nRes[2] = 0;
	s_ld.nRound = 0;
	if (!IsGameRunning() || CoopNetOn() || m_bGuest || GetPlayerCount() < 2)
	{
		LoadSay(2, "needs a running splitscreen game (not online) with two players or more");
		return;
	}
	s_ld.bOn = true;
	s_ld.bFour = GetPlayerCount() > 2;
	s_ld.nStep = 0;
	s_ld.nGod = coop_god->GetIVal();
	s_ld.nErrors = g_nCoopBodyErrors;
	s_ld.fAt = CoopSeconds();
	s_ld.fUp = 0;
	CoopTrack("SELFTEST loads: started (%d players)", GetPlayerCount());
}

void CCoopManager::LoadTest()
{
	if (!s_ld.bOn)
		return;
	float fNow = CoopSeconds(), fIn = fNow - s_ld.fAt;
	#define LD_GO(k) { s_ld.nStep = (k); s_ld.fAt = fNow; s_ld.fUp = 0; return; }
	#define LD_END { coop_god->Set(s_ld.nGod); s_ld.bOn = false; \
		CoopTrack("SELFTEST loads: DONE - %d PASS, %d FAIL, %d SKIPPED", s_ld.nRes[0], s_ld.nRes[1], s_ld.nRes[2]); return; }
	coop_god->Set(1);

	CPlayer *pq[COOP_MAX_PLAYERS];
	Vec3 vCam[COOP_MAX_PLAYERS], vAng[COOP_MAX_PLAYERS];
	bool bUp = IsGameRunning() && CoopGameRunning() && !IsVideoUp() && !IsCutscene() && CanSpawnNow() && m_fRestartAt <= 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		pq[i] = bUp && m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		if (bUp && m_players[i].bActive && (!pq[i] || !pq[i]->GetEntity() || !pq[i]->IsAlive() || m_players[i].bDowned || !CoopTestCam(i, vCam[i], vAng[i])))
			bUp = false;
	}
	if (!bUp)
		s_ld.fUp = 0;
	else if (!s_ld.fUp)
		s_ld.fUp = fNow;
	float fUp = bUp ? fNow - s_ld.fUp : 0;      // (everybody up for so long)
	if (!bUp && fIn > 180.0f)
	{
		LoadSay(1, "not everybody has a living body and a view after 180 s (step %d)", s_ld.nStep);
		LD_END
	}
	if (!bUp && s_ld.nStep != 4)
		return;

	switch (s_ld.nStep)
	{
	case 0:
		if (fUp < 4.0f)
			return;
		SeatsEverybodyOut();
		LD_GO(1)
	case 1:
		// Onto free ground, a few steps apart.
		if (fUp < 2.0f)
			return;
		if (!NetGround(1, 1) && !NetFreeWay(1, 4.0f, s_ld.fYaw))
			NetGround(1, 2);
		LD_GO(2)
	case 2:
		if (fUp < 2.0f)
			return;
		for (int i = 2; i < COOP_MAX_PLAYERS; i++)
			if (pq[i])
				NetPut(i, TestSpotBeside(i - 2, pq[i - 2]->GetEntity()));
		LD_GO(10)
	case 3:
		// The test's own save (number 96 is used by nothing else), then that one is loaded.
		if (fUp < 1.0f)
			return;
		if (s_ld.nRound == 0)
		{
			RunScript("local p = _localplayer; if (p) then local v, a = p:GetPos(), nil; local q = { x = v.x, y = v.y, z = v.z }; a = p:GetAngles(1);"
				" local b = { x = a.x, y = a.y, z = a.z }; Game:TouchCheckPoint(96, q, b); end");
			s_ld.vSave = pq[0]->GetEntity()->GetPos();
		}
		s_ld.nRound++;
		s_ld.nLevel = m_nLevelCounter;
		LD_GO(4)
	case 4:
		if (fIn >= 3.0f && fIn < 1000.0f && s_ld.nPlayer != -1)
		{
			char sz[200];
			_snprintf(sz, sizeof(sz), "load:checkpoint_%s_%s_96", m_pGame->g_LevelName->GetString(), m_pGame->m_pServer ? m_pGame->m_pServer->m_GameContext.strMission.c_str() : "");
			sz[sizeof(sz) - 1] = 0;
			s_ld.nPlayer = -1;                   // (asked for)
			g_coopEvents.push_back(sz);
			return;
		}
		if (m_nLevelCounter == s_ld.nLevel)
		{
			if (fIn > 40.0f)
			{
				LoadSay(1, "the save was not loaded in 40 s");
				LD_END
			}
			return;
		}
		LD_GO(5)
	case 5:
		if (fUp < 8.0f)                          // (the settings file is read again 6 s after a load)
			return;
		{
			float d = (pq[0]->GetEntity()->GetPos() - s_ld.vSave).Length();
			LoadSay(d < 8.0f ? 0 : 1, "player 1 is %.1f m from the place of the save", d);
		}
		LD_GO(10)

	case 10:
	{
		// Whose body is it?
		if (fUp < 2.0f)
			return;
		string szBad;
		char sz[120];
		int nBodies = 0, nPlayers = 0;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			if (!pq[i])
				continue;
			nPlayers++;
			IEntity *pE = pq[i]->GetEntity();
			char szName[32];
			sprintf(szName, "CoopPlayer%d", i + 1);
			if (i == 0 ? strnicmp(pE->GetName(), "CoopPlayer", 10) == 0 : stricmp(pE->GetName(), szName) != 0)
			{
				_snprintf(sz, sizeof(sz), " P%d has the body '%s';", i + 1, pE->GetName());
				sz[sizeof(sz) - 1] = 0;
				szBad += sz;
			}
			for (int j = 0; j < i; j++)
				if (pq[j] == pq[i])
				{
					sprintf(sz, " P%d and P%d share one body;", j + 1, i + 1);
					szBad += sz;
				}
		}
		IEntityItPtr pIt = m_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
		IEntity *pE;
		while ((pE = pIt->Next()) != 0)
			if (!pE->IsGarbage() && strnicmp(pE->GetName(), "CoopPlayer", 10) == 0 && TPlayer(pE))
				nBodies++;
		if (nBodies != nPlayers - 1)
		{
			sprintf(sz, " %d bodies for %d partners;", nBodies, nPlayers - 1);
			szBad += sz;
		}
		if (g_nCoopBodyErrors != s_ld.nErrors)
			szBad += " player 1 had lost their body and was given it back (\"error: player 1 lost their body\");";
		s_ld.nErrors = g_nCoopBodyErrors;
		LoadSay(szBad.empty() ? 0 : 1, "bodies:%s", szBad.empty() ? " everybody has their own" : szBad.c_str());
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			for (int k = 0; k < COOP_MAX_PLAYERS && pq[i] && m_players[i].nPad < 0; k++)
			{
				bool bTaken = false;
				for (int j = 0; j < COOP_MAX_PLAYERS; j++)
					bTaken = bTaken || (m_players[j].bActive && m_players[j].nPad == k);
				if (!bTaken)
					m_players[i].nPad = k;
			}
		s_ld.nPlayer = 0;
		LD_GO(11)
	}
	case 11:
	{
		// One player after the other: stick forward for 1 s, then look to the side.
		while (s_ld.nPlayer < COOP_MAX_PLAYERS && !pq[s_ld.nPlayer])
			s_ld.nPlayer++;
		if (s_ld.nPlayer >= COOP_MAX_PLAYERS)
		{
			s_ld.nPlayer = 0;
			if (s_ld.nRound < 3)
				LD_GO(3)
			if (s_ld.bFour)
				LD_END
			s_ld.bFour = true;
			s_ld.nRound = 0;
			CoopTrack("SELFTEST loads: P3 and P4 join, the same again with four");
			for (int i = 2; i < COOP_MAX_PLAYERS; i++)
				Join(i);
			LD_GO(20)
		}
		int p = s_ld.nPlayer;
		s_ld.bWay = NetFreeWay(p, 4.0f, s_ld.fYaw) || NetFreeWay(p, 2.5f, s_ld.fYaw);
		if (s_ld.bWay)
		{
			if (p == 0 && m_pGame->m_pClient)
				m_pGame->m_pClient->m_PlayerProcessingCmd.SetDeltaAngles(Vec3(0, 0, s_ld.fYaw));
			else if (p > 0)
				m_players[p].cmd.SetDeltaAngles(Vec3(0, 0, s_ld.fYaw));
		}
		LD_GO(12)
	}
	case 12:
	case 14:
	{
		if (fUp < 0.8f)
			return;
		int p = s_ld.nPlayer;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (pq[i])
			{
				s_ld.vBody[i] = pq[i]->GetEntity()->GetPos();
				s_ld.vCam[i] = vCam[i];
				s_ld.vAng[i] = vAng[i];
			}
		float stWalk[4] = { 0, 1, 0, 0 }, stLook[4] = { 0, 0, 1, 0 };
		if (s_ld.nStep == 14)
			TestPad(p, m_players[p].nPad, 0, 0.5f, stLook, false);
		else if (s_ld.bWay)
			TestPad(p, m_players[p].nPad, 0, 1.0f, stWalk, false);
		else
			LoadSay(2, "P%d walking not looked at, no free way around them", p + 1);
		LD_GO(s_ld.nStep == 14 ? 15 : s_ld.bWay ? 13 : 14)
	}
	case 13:
	{
		if (fUp < 1.8f)
			return;
		int p = s_ld.nPlayer;
		string szBad;
		char sz[120];
		Vec3 dMe = pq[p]->GetEntity()->GetPos() - s_ld.vBody[p], dCam = vCam[p] - s_ld.vCam[p];
		if (dMe.Length() < 1.2f)
			szBad += " they do NOT walk;";
		if ((dCam - dMe).Length() > 0.8f)
			szBad += " their view does NOT go with them;";
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			if (!pq[i])
				continue;
			Vec3 vEye = vCam[i] - pq[i]->GetEntity()->GetPos();
			if (pq[i]->m_bFirstPerson && (sqrtf(vEye.x * vEye.x + vEye.y * vEye.y) > 1.5f || vEye.z < 0.2f || vEye.z > 2.4f))
			{
				sprintf(sz, " P%d's view is %.1f m from P%d's body;", i + 1, vEye.Length(), i + 1);
				szBad += sz;
			}
			if (i == p)
				continue;
			float fB = (pq[i]->GetEntity()->GetPos() - s_ld.vBody[i]).Length(), fC = (vCam[i] - s_ld.vCam[i]).Length();
			if (fB > 0.5f || fC > 0.5f)
			{
				sprintf(sz, " P%d moves too (body %.1f m, view %.1f m);", i + 1, fB, fC);
				szBad += sz;
			}
		}
		LoadSay(szBad.empty() ? 0 : 1, "P%d's stick forward for 1 s: body %.1f m, view %.1f m;%s", p + 1, dMe.Length(), dCam.Length(), szBad.empty() ? " nobody else moves" : szBad.c_str());
		LD_GO(14)
	}
	case 15:
	{
		if (fUp < 1.0f)
			return;
		int p = s_ld.nPlayer;
		string szBad;
		char sz[120];
		float fMe = fabsf(CoopAngle180(vAng[p].z - s_ld.vAng[p].z));
		if (fMe < 10.0f)
			szBad += " their view does NOT turn;";
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			float f = pq[i] && i != p ? fabsf(CoopAngle180(vAng[i].z - s_ld.vAng[i].z)) : 0;
			if (f > 3.0f)
			{
				sprintf(sz, " P%d's view turns too (%.0f degrees);", i + 1, f);
				szBad += sz;
			}
		}
		LoadSay(szBad.empty() ? 0 : 1, "P%d's look stick for 0.5 s: view %.0f degrees;%s", p + 1, fMe, szBad.empty() ? " no other view turns" : szBad.c_str());
		s_ld.nPlayer++;
		LD_GO(11)
	}
	case 20:
		if (GetPlayerCount() < COOP_MAX_PLAYERS)
		{
			if (fIn > 30.0f)
			{
				LoadSay(1, "P3 and P4 did not join in 30 s");
				LD_END
			}
			return;
		}
		LD_GO(0)
	}
	#undef LD_GO
	#undef LD_END
}
