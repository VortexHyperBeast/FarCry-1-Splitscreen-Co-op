// Self-test coop_selftest=saves (included by CoopNetTest.cpp): plain splitscreen, 2 to 4 players, level with a free car.
// Saves in moments nobody can hit by hand (save, load, then everybody's body, seat and weapon, and is the level complete):
//   0 in the same frame in which everybody gets into a car      1 ... in which everybody gets out of it
//   2 while the seats stand on "climbing out" (the game's crews do that for 2 s; a player is put into that state here, as
//     their number changes with the load, like that of somebody who is gone: up to v2.04 the rest of the save was lost)
//   3 player 2 down: the checkpoint gets them up                4 player 2 limp, but not down: left out of the save
// Everybody holds the second of their two weapons before. Own save, checkpoint number 97.

static struct SSaveTest
{
	bool  bOn, bAsked;
	int   nCase, nStep, nLevel, nGod, nErrors, nRes[3], nAi, nVeh, nLeft, nHold[COOP_MAX_PLAYERS];
	float fAt, fUp;
	EntityId idCar;
	char szCar[64];
} s_sv;

static const char *s_szSaveCase[] = { "getting into the car", "getting out of the car", "seats on 'climbing out'", "player 2 down", "player 2 limp" };
static const int kSaveCases = sizeof(s_szSaveCase) / sizeof(s_szSaveCase[0]);

static void SaveSay(int nKind, const char *szFmt, ...)
{
	char sz[500];
	va_list va;
	va_start(va, szFmt);
	_vsnprintf(sz, sizeof(sz), szFmt, va);
	va_end(va);
	sz[sizeof(sz) - 1] = 0;
	s_sv.nRes[nKind]++;
	CoopTrack("SELFTEST saves: %s - %dP, saved while %s: %s", nKind == 0 ? "PASS" : nKind == 1 ? "FAIL" : "SKIPPED", g_pCoop->GetPlayerCount(),
		s_sv.nCase < kSaveCases ? s_szSaveCase[s_sv.nCase] : "-", sz);
}

// The level's people who are alive (and not limp) and its vehicles: fewer after a load = the save was not read to its end.
static void SaveCount(int &nAi, int &nVeh)
{
	nAi = nVeh = 0;
	IEntityItPtr pIt = TGame()->GetSystem()->GetIEntitySystem()->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		if (pE->IsGarbage() || !pE->GetContainer())
			continue;
		CPlayer *pP = TPlayer(pE);
		CVehicle *pV = 0;
		if (pP && pP->IsAI() && pP->IsAlive() && pE->IsSaveEnabled() && pE->GetPhysics() && pE->GetPhysics()->GetType() == PE_LIVING)
			nAi++;
		else if (!pP && pE->IsSaveEnabled() && pE->GetContainer()->QueryContainerInterface(CIT_IVEHICLE, (void **)&pV) && pV)
			nVeh++;
	}
}

static int SaveLeft()
{
	int n = 0;
	CoopGetNumber(TGame()->GetSystem()->GetIScriptSystem(), "g_CoopSeatsLeft", n);
	return n;
}

void CCoopManager::SaveTestStart()
{
	if (s_sv.bOn)
		return;                              // (the settings file is read again after every load)
	s_sv.nRes[0] = s_sv.nRes[1] = s_sv.nRes[2] = 0;
	s_sv.nCase = 0;
	if (!IsGameRunning() || CoopNetOn() || m_bGuest || GetPlayerCount() < 2 || !m_players[1].bActive)
	{
		SaveSay(2, "needs a running splitscreen game (not online) with two players or more");
		return;
	}
	s_sv.bOn = true;
	s_sv.nStep = 0;
	s_sv.nGod = coop_god->GetIVal();
	s_sv.nErrors = g_nCoopBodyErrors;
	s_sv.fAt = CoopSeconds();
	s_sv.fUp = 0;
	CoopTrack("SELFTEST saves: started (%d players)", GetPlayerCount());
}

void CCoopManager::SaveTest()
{
	if (!s_sv.bOn)
		return;
	float fNow = CoopSeconds(), fIn = fNow - s_sv.fAt;
	#define SV_GO(k) { s_sv.nStep = (k); s_sv.fAt = fNow; s_sv.fUp = 0; return; }
	#define SV_END { coop_god->Set(s_sv.nGod); s_sv.bOn = false; \
		CoopTrack("SELFTEST saves: DONE - %d PASS, %d FAIL, %d SKIPPED", s_sv.nRes[0], s_sv.nRes[1], s_sv.nRes[2]); return; }
	#define SV_NEXT { s_sv.nCase++; SV_GO(0) }
	coop_god->Set(1);

	CPlayer *pq[COOP_MAX_PLAYERS];
	bool bUp = IsGameRunning() && CoopGameRunning() && !IsVideoUp() && !IsCutscene() && CanSpawnNow() && m_fRestartAt <= 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		pq[i] = bUp && m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		if (bUp && m_players[i].bActive && (!pq[i] || !pq[i]->GetEntity() || !pq[i]->IsAlive() || (m_players[i].bDowned && s_sv.nStep != 4)))
			bUp = false;
	}
	if (!bUp)
		s_sv.fUp = 0;
	else if (!s_sv.fUp)
		s_sv.fUp = fNow;
	float fUp = bUp ? fNow - s_sv.fUp : 0;
	if (!bUp && fIn > 120.0f)
	{
		SaveSay(1, "not everybody has a living body after 120 s (step %d)", s_sv.nStep);
		SV_END
	}
	if (!bUp && s_sv.nStep != 5)
		return;
	char sz[300];
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	IEntity *pCar = s_sv.nStep > 1 && s_sv.nStep < 8 ? GetEntity(s_sv.idCar) : 0;

	switch (s_sv.nStep)
	{
	case 0:
		if (fUp < 2.0f)
			return;
		if (s_sv.nCase >= kSaveCases)
			SV_END
		SeatsEverybodyOut();
		SV_GO(1)
	case 1:
	{
		// Beside a free car, two weapons each, the second one in hand (not the same for two neighbours).
		if (fUp < 1.5f)
			return;
		int nId = 0;
		pSS->SetGlobalValue("g_CoopTestVeh", 0);
		_snprintf(sz, sizeof(sz), "Coop_TestVehicle(%d, 0);", (int)pq[0]->GetEntity()->GetId());
		RunScript(sz);
		CoopGetNumber(pSS, "g_CoopTestVeh", nId);
		pCar = nId > 0 ? GetEntity((EntityId)nId) : 0;
		if (!pCar)
		{
			SaveSay(2, "no free car in this level now");
			SV_END
		}
		s_sv.idCar = (EntityId)nId;
		strncpy(s_sv.szCar, pCar->GetName(), sizeof(s_sv.szCar) - 1);   // (its number may change with the load)
		static const float s_deg[4] = { 90.0f, -90.0f, 90.0f, -90.0f };
		static const float s_dist[4] = { 2.6f, 2.6f, 4.2f, 4.2f };
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			if (!pq[i])
				continue;
			Vec3 v;
			if (FindFreeSpot(pCar, pq[i]->GetEntity(), s_deg[i & 3], s_dist[i & 3], v) < 0)
				v = pCar->GetPos() + Vec3(i & 1 ? -3.5f : 3.5f, i & 2 ? 1.5f : 0.0f, 1.0f);
			pq[i]->GetEntity()->SetPos(v);
			pq[i]->DeselectWeapon();
			pq[i]->RemoveAllWeapons();
			for (int k = 0; k < PLAYER_MAX_WEAPONS; k++)
				pq[i]->m_vWeaponSlots[k] = 0;
			TestGive(i + 1, i & 1 ? "M4" : "MP5");
			TestGive(i + 1, i & 1 ? "MP5" : "M4");
			if (i > 0)
				m_players[i].fWeaponRefreshAt = Now() + 0.2f;
		}
		SV_GO(2)
	}
	case 2:
	{
		if (fUp < 2.0f)
			return;
		string szBad;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			s_sv.nHold[i] = pq[i] ? pq[i]->GetSelectedWeaponId() : -1;
			if (pq[i] && (!IsHandWeapon(s_sv.nHold[i]) || CountHandWeapons(pq[i]) != 2 || s_sv.nHold[i] == pq[i]->m_vWeaponSlots[0]))
			{
				sprintf(sz, " P%d holds %d of %d, first slot %d;", i + 1, s_sv.nHold[i], CountHandWeapons(pq[i]), pq[i]->m_vWeaponSlots[0]);
				szBad += sz;
			}
		}
		if (!szBad.empty())
			CoopTrack("SELFTEST saves: not as meant before the save, the weapon says less:%s", szBad.c_str());
		if (s_sv.nCase == 1 || s_sv.nCase == 2)
		{
			SaveTestInto(pq, pCar);
			SV_GO(3)
		}
		if (s_sv.nCase == 3)
			GoDown(1, pq[1]);
		SV_GO(s_sv.nCase == 3 ? 4 : 3)
	}
	case 4:                                      // (they lie for a moment)
	case 3:
	{
		if (fIn < (s_sv.nCase == 0 || s_sv.nCase == 4 ? 0.3f : 2.5f))
			return;
		if (!pCar)
		{
			SaveSay(2, "the car is gone");
			SV_NEXT
		}
		if (s_sv.nCase == 3 && !m_players[1].bDowned)
		{
			SaveSay(2, "player 2 is not down");
			SV_NEXT
		}
		if (s_sv.nCase == 1 || s_sv.nCase == 2)
			for (int i = 0; i < COOP_MAX_PLAYERS; i++)
				if (pq[i] && !pq[i]->m_pVehicle && !m_players[i].idRide)
				{
					SaveSay(2, "P%d did not get into the car before", i + 1);
					SV_NEXT
				}
		// The moment itself and the save, in one frame.
		if (s_sv.nCase == 0)
			SaveTestInto(pq, pCar);
		else if (s_sv.nCase == 1)
			SeatsEverybodyOut();
		else if (s_sv.nCase == 2)
		{
			_snprintf(sz, sizeof(sz), "Coop_TestSeatStates(%d, 4);", (int)s_sv.idCar);
			RunScript(sz);
		}
		else if (s_sv.nCase == 4)
			MakeLimp(pq[1]->GetEntity(), false);
		if (s_sv.nCase >= 3 && (!pq[1]->GetEntity()->GetPhysics() || pq[1]->GetEntity()->GetPhysics()->GetType() == PE_LIVING))
		{
			SaveSay(2, "player 2's body is not limp, nothing to test");
			SV_NEXT
		}
		SaveCount(s_sv.nAi, s_sv.nVeh);
		s_sv.nLeft = SaveLeft();
		RunScript("local p = _localplayer; if (p) then local v, a = p:GetPos(), nil; local q = { x = v.x, y = v.y, z = v.z }; a = p:GetAngles(1);"
			" local b = { x = a.x, y = a.y, z = a.z }; Game:TouchCheckPoint(97, q, b); end");
		if (s_sv.nCase == 2)
		{
			_snprintf(sz, sizeof(sz), "Coop_TestSeatStates(%d, 2);", (int)s_sv.idCar);
			RunScript(sz);
		}
		s_sv.nLevel = m_nLevelCounter;
		s_sv.bAsked = false;
		SV_GO(5)
	}
	case 5:
		if (fIn >= 2.0f && !s_sv.bAsked)
		{
			_snprintf(sz, sizeof(sz), "load:checkpoint_%s_%s_97", m_pGame->g_LevelName->GetString(), m_pGame->m_pServer ? m_pGame->m_pServer->m_GameContext.strMission.c_str() : "");
			sz[sizeof(sz) - 1] = 0;
			s_sv.bAsked = true;
			g_coopEvents.push_back(sz);
			return;
		}
		if (m_nLevelCounter == s_sv.nLevel)
		{
			if (fIn > 40.0f)
			{
				SaveSay(1, "the save was not loaded in 40 s");
				SV_END
			}
			return;
		}
		SV_GO(6)
	case 6:
	{
		// (soon: later somebody could have been killed or blown up)
		if (fUp < 1.0f)
			return;
		int nAi, nVeh;
		SaveCount(nAi, nVeh);
		SaveSay(nAi < s_sv.nAi || nVeh < s_sv.nVeh ? 1 : 0, "the level has %d people alive and %d vehicles, %d and %d when it was saved", nAi, nVeh, s_sv.nAi, s_sv.nVeh);
		if (s_sv.nCase == 2)
			SaveSay(SaveLeft() > s_sv.nLeft ? 0 : 2, "%d seats left alone by the load%s", SaveLeft() - s_sv.nLeft, SaveLeft() > s_sv.nLeft ? "" : ", the case was not hit");
		SV_GO(7)
	}
	case 7:
	{
		if (fUp < 8.0f)                          // (the settings file is read again 6 s after a load)
			return;
		string szBad;
		bool bSeats = s_sv.nCase == 0 || s_sv.nCase == 2;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			if (!pq[i])
				continue;
			IEntity *pE = pq[i]->GetEntity();
			char szName[32];
			sprintf(szName, "CoopPlayer%d", i + 1);
			if (i == 0 ? strnicmp(pE->GetName(), "CoopPlayer", 10) == 0 : stricmp(pE->GetName(), szName) != 0)
			{
				_snprintf(sz, sizeof(sz), " P%d has the body '%s';", i + 1, pE->GetName());
				sz[sizeof(sz) - 1] = 0;
				szBad += sz;
			}
			if (!pE->GetPhysics() || pE->GetPhysics()->GetType() != PE_LIVING)
			{
				sprintf(sz, " P%d's body is limp;", i + 1);
				szBad += sz;
			}
			IEntity *pIn = pq[i]->m_pVehicle ? pq[i]->m_pVehicle->GetEntity() : m_players[i].idRide ? GetEntity(m_players[i].idRide) : 0;
			if (bSeats ? !pIn || strncmp(pIn->GetName(), s_sv.szCar, sizeof(s_sv.szCar) - 1) != 0 : pIn != 0)
			{
				_snprintf(sz, sizeof(sz), " P%d is %s;", i + 1, pIn ? pIn->GetName() : "on foot");
				sz[sizeof(sz) - 1] = 0;
				szBad += sz;
			}
			float d = (pE->GetPos() - pq[0]->GetEntity()->GetPos()).Length();
			if (d > 15.0f)
			{
				sprintf(sz, " P%d is %.0f m from player 1;", i + 1, d);
				szBad += sz;
			}
		}
		if (g_nCoopBodyErrors != s_sv.nErrors)
			szBad += " player 1 had lost their body and was given it back;";
		s_sv.nErrors = g_nCoopBodyErrors;
		SaveSay(szBad.empty() ? 0 : 1, "bodies and seats:%s", szBad.empty() ? (bSeats ? " everybody has their own, in the car" : " everybody has their own, on foot") : szBad.c_str());
		SeatsEverybodyOut();
		SV_GO(8)
	}
	case 8:
	{
		if (fUp < 2.5f)
			return;
		string szBad, szAll;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			if (!pq[i])
				continue;
			int w = pq[i]->GetSelectedWeaponId();
			sprintf(sz, " P%d %d (%d + %d rounds)", i + 1, w, (int)pq[i]->m_stats.ammo_in_clip, (int)pq[i]->m_stats.ammo);
			szAll += sz;
			// (limp: not in the save, they come as somebody new with a teammate's weapons)
			bool bNew = s_sv.nCase == 4 && i == 1;
			if (pq[i]->m_pVehicle || m_players[i].idRide)
				sprintf(sz, " P%d did not get out;", i + 1);
			else if (bNew ? !IsHandWeapon(w) : w != s_sv.nHold[i])
				sprintf(sz, " P%d had %d in hand before;", i + 1, s_sv.nHold[i]);
			else if (pq[i]->m_stats.ammo_in_clip + pq[i]->m_stats.ammo <= 0)
				sprintf(sz, " P%d has no rounds;", i + 1);
			else
				continue;
			szBad += sz;
		}
		SaveSay(szBad.empty() ? 0 : 1, "weapon in hand on foot:%s%s%s", szAll.c_str(), szBad.empty() ? "" : " -", szBad.c_str());
		SV_NEXT
	}
	}
	#undef SV_GO
	#undef SV_END
	#undef SV_NEXT
}

// Player 1 at the wheel, the others as they get in by themselves (a seat of the game, else riding along).
void CCoopManager::SaveTestInto(CPlayer **pq, IEntity *pCar)
{
	char sz[96];
	_snprintf(sz, sizeof(sz), "Coop_TestDrive(%d, %d);", (int)pCar->GetId(), (int)pq[0]->GetEntity()->GetId());
	RunScript(sz);
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (pq[i])
			StartRide(i, pq[i], pCar, "self-test");
}
