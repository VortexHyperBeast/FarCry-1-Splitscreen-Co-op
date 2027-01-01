//////////////////////////////////////////////////////////////////////
// Part of CoopNetTest.cpp: the situations nobody had tried ("coop_selftest=online:rare"):
// games that stand still, joining while the host loads, the host in the main menu while
// somebody loads, both at the same thing, slow and fast PCs, many loads in a row, a game
// of one's own afterwards, three PCs. "coop_selftest=own" alone (main menu, any copy):
// an own splitscreen game, whether everything works in it.
//////////////////////////////////////////////////////////////////////
static struct SRare
{
	int   n2;                                 // the second joined PC
	unsigned int nLink;
	int   nCount, nMem[2], nMem0[2], nBase[3], nHealth;
	int   nWeapons, nClip;
	float fBase, fUp;
	unsigned int nWeapon;
	string szLevel, szFps;
	bool  bFps, bVars;
	SRare() : n2(0), nLink(0), nCount(0), nHealth(0), nWeapons(0), nClip(0), fBase(0), fUp(0), nWeapon(0), bFps(false), bVars(false) { memset(nMem, 0, sizeof(nMem)); memset(nMem0, 0, sizeof(nMem0)); memset(nBase, 0, sizeof(nBase)); }
} s_ra;

// ---- what a joined PC found out while it was not in the game: told when it is back ----
struct SNote { unsigned char nKind; string sz; };    // 0 PASS, 1 FAIL, 2 SKIPPED, 9 = that was all
static std::vector<SNote> s_notes;               // joined PC: to be sent
static std::vector<SNote> s_notesIn;             // host
static bool s_bNotesAll = false;                 // host: the last one is here

static void NotesSend()
{
	if (s_notes.empty())
		return;
	SNote end;
	end.nKind = 9;
	s_notes.push_back(end);
	for (size_t i = 0; i < s_notes.size(); i++)
	{
		SOut out;
		unsigned char nKind = eTNote;
		char sz[320];
		memset(sz, 0, sizeof(sz));
		strncpy(sz, s_notes[i].sz.c_str(), sizeof(sz) - 1);
		out.Put(&nKind, 1);
		out.Put(&s_notes[i].nKind, 1);
		out.Put(sz, (int)strlen(sz) + 1);
		out.Send(0);
	}
	s_notes.clear();
}

static void OnNote(SIn &in)
{
	SNote n;
	if (!in.Get(&n.nKind, 1))
		return;
	in.buf[min(in.n, (int)sizeof(in.buf) - 1)] = 0;
	n.sz = (const char *)in.buf + in.nAt;
	if (n.nKind == 9)
		s_bNotesAll = true;
	else if (n.nKind == 3)
		s_szKept = n.sz;
	else if (n.nKind > 2)
		return;
	else
		s_notesIn.push_back(n);
}

static int MemUsed()                            // MB of this process's address space (a 32 bit game has 2000 or 4000)
{
	MEMORYSTATUS ms;
	memset(&ms, 0, sizeof(ms));
	ms.dwLength = sizeof(ms);
	GlobalMemoryStatus(&ms);
	return (int)((ms.dwTotalVirtual - ms.dwAvailVirtual) >> 20);
}

// ---- settings the host's test may change on a joined PC (-1 = as it was) ----
static const char *s_rareVars[] = { "g_maxfps", "coop_god", "coop_test_ammo", "coop_friendly_fire" };
static const int kRareVars = sizeof(s_rareVars) / sizeof(s_rareVars[0]);
static string s_szVarWas[kRareVars];
static bool s_bVarSet[kRareVars];

static void RareVarHere(int i, float f)
{
	ICVar *pVar = i >= 0 && i < kRareVars ? TVar(s_rareVars[i]) : 0;
	if (!pVar)
		return;
	if (f < 0)
	{
		if (s_bVarSet[i])
			pVar->ForceSet(s_szVarWas[i].c_str());
		s_bVarSet[i] = false;
	}
	else
	{
		if (!s_bVarSet[i])
			s_szVarWas[i] = pVar->GetString();
		s_bVarSet[i] = true;
		char sz[32];
		_snprintf(sz, sizeof(sz), "%g", f);
		pVar->ForceSet(sz);
	}
	CoopTrack("net test: %s is %s now", s_rareVars[i], pVar->GetString());
}

static void RareVarThere(int nSlot, int i, float f)
{
	float a[2] = { (float)i, f };
	SOut out;
	unsigned char nKind = eTVar;
	out.Put(&nKind, 1);
	out.Put(a, sizeof(a));
	out.Send(nSlot);
	s_ra.bVars = f >= 0 || s_ra.bVars;
}

static void RareRestore()
{
	if (s_ra.bVars && CoopNetHosting() && CoopNetSlot(s_nt.n))
		for (int i = 0; i < kRareVars; i++)
			RareVarThere(s_nt.n, i, -1.0f);
	s_ra.bVars = false;
	if (s_bVarSet[0] && CoopNetHosting())
		RareVarHere(0, -1.0f);
}

static bool RareInMenu()
{
	return TGame()->m_bMenuOverlay && !TGame()->m_pServer && !TGame()->m_pClient && !TGame()->IsLoadingLevelFromFile();
}

// ---- joined PC: the host ends the game while this PC loads the level ----
static float s_fWatchAt = 0, s_fWatchLeave = 0;

static void WatchStart(float f)
{
	s_fWatchAt = CoopSeconds() + f;
	s_fWatchLeave = 0;
}

// Out of the game for whatever reason while the host's test still runs: in again.
static void KeepFrame()
{
	static float s_fNext = 0, s_fIdle = 0;
	float fNow = CoopSeconds();
	SCoopNetStatus st;
	CoopNetGetStatus(st);
	if (s_fKeepUntil <= 0 || fNow > s_fKeepUntil || st.nState != 0 || !RareInMenu() || OwnRuns() || s_fWatchAt > 0 || s_fBackAt > 0 || s_fLeaveAt != 0 || s_szBackTo.empty())
	{
		s_fIdle = fNow;
		return;
	}
	ICVar *pJoin = TVar("coop_online_join");
	if (fNow - s_fIdle < 5.0f || fNow < s_fNext || !pJoin)
		return;
	s_fNext = fNow + 10.0f;
	CoopTrack("net test: out of the game (%s) while the host's test runs, joins %s again", st.szReason, s_szBackTo.c_str());
	pJoin->Set(s_szBackTo.c_str());
	// (told to the host: this must not pass for coming back by itself)
	SNote n;
	n.nKind = 3;
	n.sz = string("their PC was in the main menu (") + st.szReason + "), only the test joined again";
	s_notes.clear();
	s_notes.push_back(n);
}

static void WatchFrame()
{
	if (s_fWatchAt <= 0)
		return;
	float fNow = CoopSeconds();
	ICVar *pJoin = TVar("coop_online_join");
	SCoopNetStatus st;
	CoopNetGetStatus(st);
	bool bFree = st.nState == 0 && RareInMenu();
	if (s_fWatchLeave <= 0)
	{
		if (fNow < s_fWatchAt)
			return;
		static const char *s_sz[5] = { "not online", "hosting", "connecting", "in the game", "waiting for the host" };
		SNote n;
		char sz[300];
		n.nKind = 0;
		_snprintf(sz, sizeof(sz), "the host ended the game while this PC loaded it: this PC is %s%s%s%s", s_sz[CLAMP(st.nState, 0, 4)], TGame()->m_pClient ? ", a connection is open" : "",
			bFree ? ", in the main menu, reason " : "", bFree ? (st.szReason[0] ? st.szReason : "none") : "");
		sz[sizeof(sz) - 1] = 0;
		n.sz = sz;
		if (bFree)
		{
			CoopTrack("net test: %s", sz);
			s_notes.push_back(n);
			s_fWatchAt = 0;
			s_fBackAt = fNow + 5.0f;
			return;
		}
		// (waiting is fine as long as LEAVE THE GAME gets them out of it)
		CoopTrack("net test: %s; leaves now", sz);
		s_fWatchLeave = fNow;
		if (pJoin)
			pJoin->Set("leave");
		return;
	}
	if (!bFree && fNow - s_fWatchLeave < 12.0f)
		return;
	SNote n;
	char sz[300];
	n.nKind = bFree ? 0 : 1;
	_snprintf(sz, sizeof(sz), "the host ended the game while this PC loaded it: still %s, LEAVE THE GAME %s", st.nState == 4 ? "waiting" : "connecting", bFree ? "leads to the main menu" : "does NOT end it (12 s)");
	sz[sizeof(sz) - 1] = 0;
	n.sz = sz;
	CoopTrack("net test: %s", sz);
	s_notes.push_back(n);
	s_fWatchAt = s_fWatchLeave = 0;
	s_fBackAt = fNow + 5.0f;
}

//////////////////////////////////////////////////////////////////////
// A splitscreen game of one's own after an online game (or alone): do the enemies think
// and shoot, do both players work? Ends in the main menu again.
//////////////////////////////////////////////////////////////////////
static struct SOwn
{
	bool  bOn;
	int   nWho;                                // 0 alone, 1 a joined PC was asked, 2 the host's case
	int   nStep;
	float fAt, fDo;
	EntityId idFoe;
	Vec3  vFoe, v1;
	bool  bFired, bMoved, bWay;
	int   nClip[2], nGod, nPads[2], nPlace;
	float fYaw;
	SOwn() : bOn(false), nWho(0), nStep(0), fAt(0), fDo(0), idFoe(0), vFoe(0, 0, 0), v1(0, 0, 0), bFired(false), bMoved(false), bWay(false), nGod(0), nPlace(0), fYaw(0) { nClip[0] = nClip[1] = 0; nPads[0] = nPads[1] = -1; }
} s_own;
static int s_nOwnBad = 0;
static bool OwnRuns() { return s_own.bOn; }

static void OwnSay(int nKind, const char *szFmt, ...)
{
	char sz[300];
	va_list va;
	va_start(va, szFmt);
	_vsnprintf(sz, sizeof(sz), szFmt, va);
	va_end(va);
	sz[sizeof(sz) - 1] = 0;
	if (nKind == 1)
		s_nOwnBad++;
	if (s_own.nWho == 2)
	{
		NetResult(nKind, "own splitscreen game: %s", sz);
		return;
	}
	CoopTrack("SELFTEST own: %s - %s", nKind == 0 ? "PASS" : nKind == 1 ? "FAIL" : "SKIPPED", sz);
	if (s_own.nWho == 1)
	{
		SNote n;
		n.nKind = (unsigned char)nKind;
		n.sz = string("own splitscreen game on the joined PC: ") + sz;
		s_notes.push_back(n);
	}
}

static void OwnStart(int nWho)
{
	s_own = SOwn();
	s_own.bOn = true;
	s_own.nWho = nWho;
	s_own.nStep = 1;
	s_own.fAt = s_own.fDo = CoopSeconds();
	s_nOwnBad = 0;
	CoopTrack("SELFTEST own: waits for the main menu");
}

// What an online game sets and must set back. bGame: in the running own game.
static void OwnSettingsCheck(bool bGame)
{
	static const struct { const char *szVar; float f; } s_v[] = { { "ai_systemupdate", 1 }, { "es_UpdatePhysics", 1 }, { "cl_display_hud", 1 }, { "hud_panoramic", 0 } };
	string szBad;
	for (int i = 0; i < 4; i++)
	{
		ICVar *pVar = TVar(s_v[i].szVar);
		if (pVar && pVar->GetFVal() != s_v[i].f)
			szBad += string(" ") + s_v[i].szVar + " " + pVar->GetString();
	}
	OwnSay(szBad.empty() ? 0 : 1, "%s: %s%s", bGame ? "settings in the own game" : "settings in the main menu", szBad.empty() ? "enemies, physics and HUD are on" : "WRONG:", szBad.c_str());
}

void CCoopManager::NetTestOwn()
{
	if (!s_own.bOn)
		return;
	float fNow = CoopSeconds(), fIn = fNow - s_own.fAt;
	#define OWN_NEXT { s_own.nStep++; s_own.fAt = fNow; return; }
	#define OWN_END  { s_own.nStep = 20; s_own.fAt = fNow; return; }
	bool bUp = IsGameRunning() && CoopGameRunning() && !IsVideoUp() && !IsCutscene() && CanSpawnNow();
	CPlayer *p1 = bUp ? GetPlayer(GetP1Id()) : 0, *p2 = bUp && m_players[1].bActive ? GetPlayer(m_players[1].id) : 0;
	if (s_own.nStep >= 3 && s_own.nStep <= 9)
	{
		coop_god->Set(1);                        // (nobody goes down meanwhile)
		if (!p1 && fIn > 60.0f)
		{
			OwnSay(1, "the game is gone in step %d", s_own.nStep);
			OWN_END
		}
		if (!p1)
			return;
	}
	switch (s_own.nStep)
	{
	case 1:
		if (!RareInMenu() || CoopNetOn())
		{
			if (fIn > 60.0f)
			{
				OwnSay(1, "no main menu after 60 s");
				s_own.bOn = false;
			}
			else
				s_own.fDo = fNow;
			return;
		}
		if (fNow - s_own.fDo < 4.0f)
			return;
		OwnSettingsCheck(false);
		s_own.nGod = coop_god->GetIVal();
		if (TVar("coop_online") && TVar("coop_online")->GetIVal())
			TVar("coop_online")->Set("0");
		StartOnlineLevel("Fort");               // (with coop_online 0: a game of their own)
		OWN_NEXT
	case 2:
		if (!bUp || !p1 || !p1->IsAlive())
		{
			if ((IsVideoUp() || IsCutscene()) && fNow - s_own.fDo > 3.0f)
			{
				s_own.fDo = fNow;
				TestPad(0, max(m_players[0].nPad, 0), COOP_PAD_A, 1.4f, 0, false);
			}
			if (fIn > 180.0f)
			{
				OwnSay(1, "the level is not there after 180 s");
				OWN_END
			}
			s_own.v1.x = fIn;
			return;
		}
		if (fIn - s_own.v1.x < 8.0f)               // (the settings file is read again 6 s after the start)
			return;
		if (CoopNetOn() || m_bGuest)
			OwnSay(1, "the game still counts as an online game (%s)", m_bGuest ? "joined" : CoopNetHosting() ? "hosting" : "client");
		if (!m_players[1].bActive)
			Join(1, 1);
		OWN_NEXT
	case 3:
		if (!p2 || !p2->IsAlive() || fIn < 4.0f)
		{
			if (fIn < 30.0f)
				return;
			OwnSay(1, "player 2 has no body after 30 s");
			OWN_END
		}
		// Out of the boat Fort begins in and onto dry land: a rider's weapon is put away, no enemy and no way to walk there.
		if (s_own.nPlace < 2)
		{
			if (s_own.nPlace == 0)
				SeatsEverybodyOut();
			else if (!NetGround(1, 1) && !NetGround(1, 2))
				CoopTrack("SELFTEST own: no better ground found, they stay where they are");
			s_own.nPlace++;
			s_own.fAt = fNow - 2.0f;                 // (2 s more)
			return;
		}
		if (p1->m_pVehicle || p2->m_pVehicle || m_players[1].idRide)
			OwnSay(1, "still in the vehicle after getting out");
		for (int i = 0; i < 2; i++)
		{
			if (m_players[i].nPad < 0)
				m_players[i].nPad = i;
			TestGive(i + 1, "MP5");
		}
		OwnSettingsCheck(true);
		{
			ICVar *pIgnore = TVar("ai_ignoreplayer");
			if (pIgnore && pIgnore->GetIVal())
			{
				CoopTrack("SELFTEST own: ai_ignoreplayer is on (this copy's settings file?), off for the test");
				pIgnore->ForceSet("0");
			}
			TestFetchEnemy(1, "enemy", 0);
			int nH = 0;
			s_own.idFoe = CoopFetchedEnemy(0, nH);
			IEntity *pFoe = TEntity(s_own.idFoe);
			if (pFoe)
				s_own.vFoe = pFoe->GetPos();
		}
		OWN_NEXT
	case 4:
	{
		// Somebody of them fires, and the one that was put there does not stand for ever.
		IEntityItPtr pIt = m_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
		IEntity *pE;
		while ((pE = pIt->Next()) != 0)
		{
			CPlayer *pi = pE->IsGarbage() ? 0 : TPlayer(pE);
			if (pi && GetSlotOfEntity(pE->GetId()) < 0 && pE->GetId() != GetP1Id() && pi->IsAlive() && pi->m_stats.firing)
				s_own.bFired = true;
		}
		IEntity *pFoe = TEntity(s_own.idFoe);
		if (pFoe && fIn > 1.5f && (pFoe->GetPos() - s_own.vFoe).Length() > 1.0f)
			s_own.bMoved = true;
		if (!(s_own.bFired && s_own.bMoved) && fIn < 40.0f)
			return;
		if (!pFoe && !s_own.bFired)
			OwnSay(2, "no enemy could be put in front of player 1");
		else
			OwnSay(s_own.bFired ? 0 : 1, "an enemy in front of player 1: they %s, it %s (%.0f s)", s_own.bFired ? "fire" : "do NOT fire", s_own.bMoved ? "moves" : "does not move", fIn);
		OWN_NEXT
	}
	case 5:
		if (!p2)
			return;
		s_own.bWay = NetFreeWay(1, 4.0f, s_own.fYaw);
		if (s_own.bWay)
			m_players[1].cmd.SetDeltaAngles(Vec3(0, 0, s_own.fYaw));
		p1->m_stats.ammo_in_clip = p2->m_stats.ammo_in_clip = 30;
		OWN_NEXT
	case 6:
		if (fIn < 0.6f || !p2)
			return;
		s_own.v1 = p2->GetEntity()->GetPos();
		s_own.nClip[0] = p1->m_stats.ammo_in_clip;
		s_own.nClip[1] = p2->m_stats.ammo_in_clip;
		{
			float st[4] = { 0, 1, 0, 0 };
			TestPad(1, m_players[1].nPad, PadBind(1, COOP_ACT_FIRE), 1.0f, st, false);
			TestPad(0, m_players[0].nPad, PadBind(0, COOP_ACT_FIRE), 1.0f, 0, false);
		}
		OWN_NEXT
	case 7:
		if (fIn < 2.0f || !p2)
			return;
		{
			float d = (p2->GetEntity()->GetPos() - s_own.v1).Length();
			int a = s_own.nClip[0] - p1->m_stats.ammo_in_clip, b = s_own.nClip[1] - p2->m_stats.ammo_in_clip;
			bool bFree = coop_test_ammo && coop_test_ammo->GetIVal();      // (endless ammo is on)
			OwnSay((a > 0 && b > 0) || bFree ? 0 : 1, "fire for 1 s: player 1 %d rounds, player 2 %d rounds%s", a, b, bFree ? " (endless ammo is on, not judged)" : "");
			if (s_own.bWay)
				OwnSay(d > 1.2f ? 0 : 1, "player 2's stick forward for 1 s: %.1f m", d);
			else
				OwnSay(2, "walking not looked at, no free level ground around player 2");
		}
		s_own.nStep = 20;
		s_own.fAt = fNow;
		return;
	case 20:
		// Back to the main menu, as its button does.
		coop_god->Set(s_own.nGod);
		if (RareInMenu())
		{
			s_own.nStep = 22;
			s_own.fAt = fNow;
			return;
		}
		g_coopEvents.clear();
		g_coopEvents.push_back("mainmenu");
		s_own.nStep = 21;
		s_own.fAt = fNow;
		return;
	case 21:
		if (!RareInMenu())
		{
			if (fIn > 40.0f)
			{
				OwnSay(1, "MAIN MENU did not end the game in 40 s");
				s_own.bOn = false;
			}
			return;
		}
		OWN_NEXT
	case 22:
		if (fIn < 3.0f)
			return;
		s_own.bOn = false;
		CoopTrack("SELFTEST own: DONE - %d FAIL", s_nOwnBad);
		if (s_own.nWho == 1)
			s_fBackAt = fNow + 1.0f;
		return;
	}
	#undef OWN_NEXT
	#undef OWN_END
}

void CoopNetTestOwn() { OwnStart(0); }

//////////////////////////////////////////////////////////////////////
// The host's side.
//////////////////////////////////////////////////////////////////////
bool CCoopManager::RareCarries(CPlayer *pi, int nWeapon)
{
	for (int i = 0; pi && i < PLAYER_MAX_WEAPONS; i++)
		if (pi->m_vWeaponSlots[i] == nWeapon)
			return true;
	return false;
}

// Everybody in the game and up again? 0 not yet, 1 yes, 2 no (said). bAnyNumber: the host
// began a new game, they may be another player now.
int CCoopManager::RareUp(float fIn, float fLimit, const char *szWhat, bool bAnyNumber)
{
	float fNow = CoopSeconds();
	if (bAnyNumber && !Answers(s_nt.n))
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (i != s_nt.n && m_players[i].bRemote && CoopNetCouchMain(i) <= 0 && Answers(i))
			{
				s_nt.n = i;
				break;
			}
	int n = s_nt.n;
	SRepIn &r = s_rep[n];
	CPlayer *pMe = m_players[n].bActive ? GetPlayer(m_players[n].id) : 0, *pP1 = GetPlayer(GetP1Id());
	bool bIn = CoopNetSlot(n) && pMe && Answers(n) && fNow - r.fAt < 1.5f && (r.h.nFlags & RH_IN);
	bool bUp = bIn && IsGameRunning() && !CoopNetWaiting() && pP1 && !IsCutscene() && !IsVideoUp() && pMe->IsAlive() && pP1->IsAlive() && !m_players[n].bDowned && !m_players[0].bDowned &&
		!(r.players[n].nFlags & RP_DOWN) && m_fRestartAt <= 0;
	if (bUp)
		return 1;
	if ((IsCutscene() || IsVideoUp()) && fNow - s_nt.fDo > 3.0f)
	{
		s_nt.fDo = fNow;
		TestPad(0, max(m_players[0].nPad, 0), COOP_PAD_A, 1.4f, 0, false);
	}
	if (fIn > fLimit)
		FAILED("%s: not everybody up in the game after %.0f s (joined player %s, %s; player 1 %s)", szWhat, fLimit, bIn ? "in the game" : "NOT in the game", m_players[n].bDowned ? "down" : "not down",
			m_players[0].bDowned ? "down" : "not down");
	return 0;
}

// (5 s after that)
int CCoopManager::RareSound(const char *szWhat, float fTook)
{
	int n = s_nt.n;
	CPlayer *pMe = m_players[n].bActive ? GetPlayer(m_players[n].id) : 0, *pP1 = GetPlayer(GetP1Id());
	if (!pMe || !pP1)
		FAILED("%s: a player is gone again", szWhat);
	float d = (pMe->GetEntity()->GetPos() - pP1->GetEntity()->GetPos()).Length();
	// (riding along: the weapon is put away, known for when they get out; Fort starts in a boat)
	bool bArmed = pMe->m_pVehicle || (m_players[n].idRide && IsHandWeapon(m_players[n].nRideWeapon)) || (IsHandWeapon(pMe->GetSelectedWeaponId()) && s_rep[n].players[n].nWeapon) || !IsHandWeapon(pP1->GetSelectedWeaponId());
	NetResult(d < 30.0f && bArmed ? 0 : 1, "%s: everybody up after %.0f s, %.0f m apart, P%d has %s in hand (there %s)", szWhat, fTook, d, n + 1, TWeaponName(TWeapon(pMe)), TWeaponName(s_rep[n].players[n].nWeapon));
	return 1;
}

// The host's game is broken: to the main menu, host the same level again, wait for them.
void CCoopManager::NetTestFresh()
{
	float fNow = CoopSeconds(), fIn = fNow - s_nt.fFresh;
	#define FRESH_NEXT { s_nt.nFresh++; s_nt.fFresh = fNow; return; }
	if (fIn > (s_nt.nFresh == 4 ? 300.0f : 200.0f))
	{
		int nLeft = (int)s_nt.cases.size() - s_nt.nAt;
		NetResult(1, "no fresh online game (step %d, %.0f s): this case and the %d after it were NOT RUN", s_nt.nFresh, fIn, nLeft - 1);
		s_nt.nSkip += nLeft - 1;
		s_nt.nFresh = 0;
		NetTestEnd();
		return;
	}
	switch (s_nt.nFresh)
	{
	case 1:
		g_coopEvents.clear();                    // (of the case that broke)
		if (!RareInMenu())
		{
			// what MAIN MENU does (not through coop_event: that needs a running game)
			if (!m_pGame->m_bMenuOverlay)
				m_pGame->SendMessage("Switch");
			m_nEndGameFrame = m_nFrame + 60;
		}
		FRESH_NEXT
	case 2:
		if (!RareInMenu() || CoopNetHosting() || fIn < 4.0f)
			return;
		if (TVar("coop_online_start"))
			TVar("coop_online_start")->Set(s_nt.szFresh.c_str());
		s_nt.bSaved = s_nt.bSceneUsed = false;
		FRESH_NEXT
	case 3:
		CoopNetLobbySkip();
		if (!CoopNetHosting() || !IsGameRunning())
			return;
		FRESH_NEXT
	case 4:
	{
		CoopNetLobbySkip();
		if (!Answers(s_nt.n))
			for (int i = 1; i < COOP_MAX_PLAYERS; i++)
				if (m_players[i].bRemote && CoopNetCouchMain(i) <= 0 && Answers(i))
				{
					s_nt.n = i;                      // (a new game: maybe another number)
					break;
				}
		string szWhy;
		if (!NetTestReady(szWhy))
			return;
		CoopTrack("SELFTEST online: the fresh game runs, P%d is in, the cases go on", s_nt.n + 1);
		s_nt.nFresh = 0;
		s_nt.nStage = 0;
		s_nt.fStage = fNow;
		return;
	}
	}
	#undef FRESH_NEXT
}

#define RA_GO(k) { s_nt.nPhase = (k); s_nt.fPhase = fNow; return 0; }

int CCoopManager::NetTestRare(int c, int ph)
{
	float fNow = CoopSeconds(), fIn = fNow - s_nt.fPhase;
	int n = s_nt.n;
	SCoopPlayer &p = m_players[n];
	SRepIn &r = s_rep[n];
	SRepPlayer &rn = r.players[n];
	bool bAnswers = Answers(n) && fNow - r.fAt < 1.5f;
	CPlayer *pMe = p.bActive ? GetPlayer(p.id) : 0, *pP1 = GetPlayer(GetP1Id());
	IEntity *pEnt = pMe ? pMe->GetEntity() : 0, *pP1Ent = pP1 ? pP1->GetEntity() : 0;
	bool bBoth = pEnt && pP1Ent;
	static const float s_stFwd[4] = { 0, 1, 0, 0 };
	char sz[400];
	if (ph == 0)
	{
		if (!bBoth)
			FAILED("a player is gone");
		s_ra = SRare();
		s_ra.nLink = CoopNetSlotId(n);
		s_nt.i1 = m_nLevelCounter;
		s_notesIn.clear();
		s_bNotesAll = false;
		s_nOthers = OthersNow(n);
	}
	switch (c)
	{
	//------------------------------------------------------------------
	case NC_STILL15:
		if (ph == 0)
		{
			pMe->m_stats.health = max(pMe->m_stats.health, 80);
			Ask(n, eTStill, 15.0f);
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 9.0f)
				return 0;
			if (!pEnt)
				FAILED("the joined player is gone after 9 s");
			// Hit while nobody can do anything there: must not hurt.
			s_ra.nHealth = pMe->m_stats.health;
			_snprintf(sz, sizeof(sz), "local p = System:GetEntity(%d); if (p and p.cnt and GameRules) then local g = g_CoopGod; g_CoopGod = 0; GameRules:ApplyDamage(p, 20, \"normal\"); g_CoopGod = g; end", (int)pEnt->GetId());
			RunScript(sz);
			s_nt.f1 = CoopNetSilence(n);
			return 1;
		}
		if (ph == 2)
		{
			if (fIn < 1.0f)
				return 0;
			PASS_OR(s_nt.f1 > 7.0f && pMe && pMe->m_stats.health >= s_ra.nHealth, "silent for %.0f s: a hit of 20 took %d health", s_nt.f1, pMe ? s_ra.nHealth - pMe->m_stats.health : -1);
			return 1;
		}
		if (ph == 3)
		{
			if ((!bAnswers || CoopNetSilence(n) > 1.0f) && fIn < 20.0f)
				return 0;
			NetResult(bAnswers && CoopNetSlotId(n) == s_ra.nLink && m_nLevelCounter == s_nt.i1 ? 0 : 1, "their PC stood still for 15 s: %s, %s, %s", bAnswers ? "answers again" : "does NOT answer again",
				CoopNetSlotId(n) == s_ra.nLink ? "never off" : "the connection was LOST", m_nLevelCounter == s_nt.i1 ? "no load" : "the level was LOADED");
			return 1;
		}
		return NetTestWalk(ph - 4, "after their PC stood still for 15 s");

	case NC_STILLH15:
	case NC_STILLBOTH:
	{
		float f = c == NC_STILLH15 ? 15.0f : 30.0f;
		if (ph == 0)
		{
			if (c == NC_STILLBOTH)
				Ask(n, eTStill, f);
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < (c == NC_STILLBOTH ? 5.0f : 1.0f))
				return 0;
			CoopTrack("net test: this PC stands still for %.0f s", f);
			Sleep((DWORD)(f * 1000.0f));
			s_nt.f1 = CoopSeconds();
			return 1;
		}
		if (ph == 2)
		{
			// (the step's own time holds the standstill: 416 looked 10 ms after it, at a report from before)
			if (CoopSeconds() - s_nt.f1 < 4.0f || (!bAnswers && fIn < 30.0f))
				return 0;
			bool bSame = bAnswers && CoopNetSlotId(n) == s_ra.nLink && m_nLevelCounter == s_nt.i1;
			NetResult(bSame ? 0 : 1, "%s stood still for %.0f s: the joined player %s", c == NC_STILLBOTH ? "both PCs" : "the host's PC", f, bSame ? "was never off" : bAnswers ? "was thrown out or the level was loaded" : "is GONE");
			if (c == NC_STILLH15)
				NetResult(r.h.nFlags & RH_QUIET ? 0 : 1, "their PC %s that the host is not answering", r.h.nFlags & RH_QUIET ? "said" : "did NOT say");
			return bSame ? 1 : 2;
		}
		return NetTestWalk(ph - 3, "afterwards");
	}

	case NC_STILL80:
		if (ph == 0)
		{
			TestGive(n + 1, "AG36");
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 2.5f)
				return 0;
			s_ra.nWeapon = TWeapon(pMe);
			s_ra.nWeapons = pMe ? pMe->CountAvaliableWeapons() : 0;
			s_ra.nClip = pMe ? pMe->m_stats.ammo_in_clip : 0;
			Ask(n, eTStill, 80.0f);
			return 1;
		}
		if (ph == 2)
		{
			if (CoopNetSlot(n) && fIn < 70.0f)
				return 0;
			NetResult(!CoopNetSlot(n) ? 0 : 1, "silent for %.0f s: %s", fIn, CoopNetSlot(n) ? "STILL in the game" : "taken out of the game (45 s is the limit)");
			if (CoopNetSlot(n))
				return 2;
			s_nt.i1 = m_nLevelCounter;
			return 1;
		}
		if (ph == 3)
			return NetTestAway(false, "came back by itself after standing still for 80 s");
		if (ph == 4)
		{
			if (fIn < 4.0f || !pMe)
				return fIn > 15.0f ? 2 : 0;
			PASS_OR(TWeapon(pMe) == s_ra.nWeapon && pMe->CountAvaliableWeapons() == s_ra.nWeapons && abs(pMe->m_stats.ammo_in_clip - s_ra.nClip) < 2, "before: %s, %d weapons, %d rounds in it; now %s, %d, %d",
				TWeaponName(s_ra.nWeapon), s_ra.nWeapons, s_ra.nClip, TWeaponName(TWeapon(pMe)), pMe->CountAvaliableWeapons(), pMe->m_stats.ammo_in_clip);
			return 1;
		}
		return NetTestWalk(ph - 5, "after 80 s");

	case NC_STILLDRIVE:
	case NC_STILLRIDE:
	{
		IEntity *pV = GetEntity(s_nt.idVeh);
		int nDrv = c == NC_STILLDRIVE ? n : 0, nCo = c == NC_STILLDRIVE ? 0 : n;
		if (ph == 0)
		{
			if (!NetTestWheel(n))
				SKIP("no free vehicle in this level now");
			return 1;
		}
		if (!bBoth || !pV)
			FAILED("a player or the vehicle is gone");
		CPlayer *pDrv = nDrv ? pMe : pP1, *pCo = nCo ? pMe : pP1;
		bool bDrv = pDrv->m_pVehicle != 0, bCo = pCo->m_pVehicle || m_players[nCo].idRide;
		if (ph == 1)
		{
			if (fIn < 1.2f)
				return 0;
			_snprintf(sz, sizeof(sz), "Coop_TestDrive(%d, %d);", (int)s_nt.idVeh, (int)pDrv->GetEntity()->GetId());
			RunScript(sz);
			StartRide(nCo, pCo, pV, "self-test");
			return 1;
		}
		if (ph == 2)
		{
			bool bIn = bDrv && bCo && rn.idSeat == (unsigned short)s_nt.idVeh;
			if (!bIn && fIn < 5.0f)
				return 0;
			if (!bIn)
				FAILED("not in: driver %s, passenger %s, seat %d there (vehicle %d)", bDrv ? "in" : "NOT in", bCo ? "in" : "NOT in", rn.idSeat, (int)s_nt.idVeh);
			TestPad(nDrv, nDrv ? nDrv : m_players[0].nPad, 0, c == NC_STILLDRIVE ? 20.0f : 1.5f, s_stFwd, false);
			return 1;
		}
		if (ph == 3)
		{
			if (fIn < 1.0f)
				return 0;
			Ask(n, eTStill, 10.0f);
			return 1;
		}
		if (ph == 4)
		{
			if (fIn < 7.0f)
				return 0;
			s_nt.v1 = pV->GetPos();
			return 1;
		}
		if (ph == 5)
		{
			if (fIn < 1.5f)
				return 0;
			float d = (pV->GetPos() - s_nt.v1).Length();
			if (c == NC_STILLDRIVE)
				NetResult(d < 1.0f ? 0 : 1, "the driver's PC stands still for 7 s: the vehicle moved %.1f m in the next 1.5 s", d);
			TestPad(nDrv, nDrv ? nDrv : m_players[0].nPad, 0, 0.1f, 0, false);
			return 1;
		}
		if (!bAnswers && fIn < 15.0f)
			return 0;
		if (ph == 6)
			return 1;
		if (fIn < 2.5f)
			return 0;
		{
			float d = (pDrv->GetEntity()->GetPos() - pCo->GetEntity()->GetPos()).Length();
			bool bThere = rn.idSeat == (unsigned short)s_nt.idVeh;
			// (the driver's PC was away for 10 s: they rode along meanwhile, and have the wheel again)
			bool bWheel = bDrv && pDrv->m_stats.inVehicleState == CPlayer::PVS_DRIVER;
			PASS_OR(bAnswers && CoopNetSlotId(n) == s_ra.nLink && d < 10.0f && bWheel && bCo && bThere, "afterwards: driver %s, passenger %s, %.1f m apart; the joined player is %s on their PC",
				bWheel ? "at the wheel" : bDrv ? "in another seat" : m_players[nDrv].idRide ? "rides along, NOT at the wheel" : "on foot",
				bCo ? "aboard" : "on foot", d, bThere ? "aboard" : "on foot");
		}
		SeatsEverybodyOut();
		return 2;
	}

	//------------------------------------------------------------------
	case NC_LEAVEWATER:
		if (ph == 0)
		{
			I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
			Vec3 v0 = pP1Ent->GetPos();
			for (int k = 0; k < 16 * 24; k++)
			{
				float a = DEG2RAD(22.5f * (k % 16)), f = 8.0f + 8.0f * (k / 16), z = 0;
				Vec3 v = v0 + Vec3(sinf(a) * f, cosf(a) * f, 0);
				float w = p3D->GetWaterLevel(&v);
				if (w < v0.z - 60.0f || w > v0.z + 3.0f || !FloorUnder(Vec3(v.x, v.y, w), 20.0f, pEnt, z) || w - z < 2.5f)
					continue;
				NetPut(n, Vec3(v.x, v.y, w - 1.2f));
				return 1;
			}
			SKIP("no deep water within 200 m");
		}
		if (ph == 1)
		{
			if (fIn < 3.0f)
				return 0;
			if (!pMe || !pMe->IsSwimming())
				SKIP("they do not swim there");
			Ask(n, eTLeave, 3.0f);
			return 1;
		}
		if (ph == 2 || ph == 3)
			return NetTestAway(ph == 2, "left while swimming");
		return NetTestWalk(ph - 4, "left while swimming");

	case NC_LEAVEREVIVED:
		if (ph == 0)
		{
			BodyTestDown(n);
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 2.5f)
				return 0;
			if (!p.bDowned || !bBoth)
				FAILED("they did not go down");
			NetPut(0, TestSpotBeside(n, pEnt));
			return 1;
		}
		if (ph == 2)
		{
			if (fIn < 1.2f)
				return 0;
			NetAct(0, COOP_ACT_USE, coop_revive_time->GetFVal() + 1.0f);
			return 1;
		}
		if (ph == 3)
		{
			if (p.fReviveProgress < 0.25f && p.bDowned && fIn < 4.0f)
				return 0;
			NetResult(p.bDowned && p.nReviver == 0 ? 0 : 1, "the host revives them (%.0f%%), they leave now", p.fReviveProgress * 100.0f);
			Ask(n, eTLeave, 3.0f);
			return 1;
		}
		if (ph == 4 || ph == 5)
			return NetTestAway(ph == 4, "left while being revived");
		if (ph == 6)
		{
			if (fIn < 2.0f || !pMe)
				return fIn > 15.0f ? 2 : 0;
			NetResult(p.nReviver < 0 && p.fReviveProgress < 0.01f ? 0 : 1, "back, %s, nobody revives them (reviver %d, %.0f%%)", p.bDowned ? "down" : "up", p.nReviver + 1, p.fReviveProgress * 100.0f);
			if (p.bDowned)
				ReviveSlot(n, pMe, "self-test");
			return 1;
		}
		return NetTestWalk(ph - 7, "left while being revived");

	case NC_LEAVEHOSTDOWN:
		if (ph == 0)
		{
			NetTestSave();
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 3.0f)
				return 0;
			coop_death_restart->Set(1);
			coop_bleedout_time->Set(12.0f);
			BodyTestDown(0);
			return 1;
		}
		if (ph == 2)
		{
			if (fIn < 2.0f)
				return 0;
			if (!m_players[0].bDowned)
				FAILED("the host did not go down");
			Ask(n, eTLeave, 20.0f);
			return 1;
		}
		if (ph == 3)
		{
			if (m_nLevelCounter == s_nt.i1)
			{
				if (fIn > 50.0f)
					FAILED("nobody up, but no checkpoint was loaded in 50 s (host %s)", m_players[0].bDowned ? "down" : "up");
				return 0;
			}
			NetResult(0, "the host alone and down: back at the checkpoint after %.0f s", fIn);
			return 1;
		}
		if (ph == 4)
		{
			s_ra.fUp = fIn;
			return RareUp(fIn, 180.0f, "joined again after that", false);
		}
		if (fIn < 5.0f)
			return 0;
		RareSound("joined again after that", s_ra.fUp);
		return 2;

	//------------------------------------------------------------------
	case NC_SAMEITEM:
	{
		if (ph == 0)
		{
			TestPlace(n + 1);
			int nW = 0;
			s_nt.idFoe = CoopPlacedPickup(n, nW);
			s_ra.nWeapons = nW;
			IEntity *pE = TEntity(s_nt.idFoe);
			if (!pE)
				SKIP("no weapon pickup they do not have in this level");
			for (int k = 0; k < 2; k++)
			{
				CPlayer *pi = k ? pMe : pP1;
				if (RareCarries(pi, nW))
					pi->MakeWeaponAvailable(nW, false);
				for (int i = 0; i < PLAYER_MAX_WEAPONS && pi->CountAvaliableWeapons() >= 4; i++)
					if (pi->m_vWeaponSlots[i] && pi->m_vWeaponSlots[i] != pi->GetSelectedWeaponId())
						pi->MakeWeaponAvailable(pi->m_vWeaponSlots[i], false);
			}
			return 1;
		}
		IEntity *pE = TEntity(s_nt.idFoe);
		if (ph == 1)
		{
			if (fIn < 1.5f || !pE || !bBoth)
				return fIn > 5.0f ? 2 : 0;
			Vec3 v = pE->GetPos();
			NetPut(0, v + Vec3(0.25f, 0, 0));
			NetPut(n, v + Vec3(-0.25f, 0, 0));
			return 1;
		}
		int k0 = RareCarries(pP1, s_ra.nWeapons) ? 1 : 0, k1 = RareCarries(pMe, s_ra.nWeapons) ? 1 : 0;
		if (fIn < 3.0f || (k0 + k1 == 0 && fIn < 6.0f))
			return 0;
		PASS_OR(k0 + k1 == 1, "both on the same weapon at the same moment: %s", k0 + k1 == 1 ? (k0 ? "the host has it" : "the joined player has it") : k0 ? "BOTH have it" : "NOBODY has it");
		return 2;
	}
	case NC_SAMEKILL:
	{
		#define RA_KILLS(nOut) { RunScript("g_NTKills = 0; if (type(g_CoopStat) == \"table\") then for k = 1, 4 do local t = g_CoopStat[k]; if (type(t) == \"table\") then g_NTKills = g_NTKills + t.kill; end end end"); \
			CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_NTKills", nOut); }
		IEntity *pFoe = TEntity(s_nt.idFoe);
		CPlayer *pF = TPlayer(pFoe);
		if (ph == 0)
		{
			TestGive(1, "MP5");
			TestGive(n + 1, "MP5");
			TestFetchEnemy(n + 1, "enemy", 0);
			int nH = 0;
			s_nt.idFoe = CoopFetchedEnemy(n, nH);
			if (!TPlayer(TEntity(s_nt.idFoe)))
				SKIP("no enemy or no clear place in front of them (see the 'fetch:' line)");
			s_nt.i1 = 0;
			s_ra.nCount = 0;
			RA_KILLS(s_ra.nCount);
			// The host right beside them, both see it.
			Vec3 vTo = TEntity(s_nt.idFoe)->GetPos() - pEnt->GetPos();
			vTo.z = 0;
			vTo.Normalize();
			NetPut(0, pEnt->GetPos() + Vec3(vTo.y, -vTo.x, 0) * 1.1f + Vec3(0, 0, 0.1f));
			return 1;
		}
		if (ph == 1)
		{
			if (!pF || !pF->IsAlive())
				return 1;
			if (!bBoth)
				FAILED("a player is gone");
			if (fIn > 25.0f)
				FAILED("%s still has %d health after 25 s of shooting by both", pFoe->GetName(), pF->m_stats.health);
			if (fIn > 0.8f * s_nt.i1 + 0.8f)
			{
				s_nt.i1++;
				_snprintf(sz, sizeof(sz), "id:%d", (int)s_nt.idFoe);
				TestLookAt(1, sz);
				TestLookAt(n + 1, sz);
				if (s_nt.i1 > 1)
				{
					NetAct(n, COOP_ACT_FIRE, 0.5f);
					NetAct(0, COOP_ACT_FIRE, 0.5f);
				}
				pMe->m_stats.ammo_in_clip = max(pMe->m_stats.ammo_in_clip, 20);
				pP1->m_stats.ammo_in_clip = max(pP1->m_stats.ammo_in_clip, 20);
			}
			return 0;
		}
		if (fIn < 3.0f)
			return 0;
		int nKills = 0;
		RA_KILLS(nKills);
		bool bDead = false;
		for (size_t k = 0; k < r.people.size(); k++)
			if (r.people[k].id == (unsigned short)s_nt.idFoe)
				bDead = !(r.people[k].nFlags & RP_ALIVE);
		PASS_OR(nKills - s_ra.nCount == 1 && bDead, "both shot the same enemy: %d kill(s) counted, %s on their PC", nKills - s_ra.nCount, bDead ? "dead" : "NOT dead");
		return 2;
		#undef RA_KILLS
	}

	//------------------------------------------------------------------
	case NC_FPS:
	{
		// 0 as it is, 1 they have 15 frames/s, 2 as many as their PC can, 3 the host has 20
		static const struct { const char *sz; float fThere, fHere; } s_f[4] = { { "both PCs as they are", -1, -1 }, { "their PC at 15 frames/s", 15, -1 }, { "their PC as fast as it can", 1000, -1 }, { "the host's PC at 20 frames/s", -1, 20 } };
		int k = ph / 5, s = ph % 5;
		if (k > 3)
			return 2;
		if (!bBoth)
			FAILED("a player is gone");
		if (s == 0)
		{
			RareVarThere(n, 0, s_f[k].fThere);
			RareVarHere(0, s_f[k].fHere);
			TestGive(n + 1, "MP5");
			if (!NetFreeWay(n, 5.0f, s_nt.fYaw))
			{
				RareRestore();
				SKIP("no free level ground around them");
			}
			CoopNetTestLook(n, Vec3(0, 0, s_nt.fYaw));
			return 1;
		}
		if (s == 1)
		{
			if (fIn < 2.5f)
				return 0;
			pMe->m_stats.ammo_in_clip = 30;
			s_nt.v1 = pEnt->GetPos();
			s_ra.nClip = 30;
			TestPad(n, n, 0, 1.0f, s_stFwd, false);
			return 1;
		}
		if (s == 2)
		{
			if (fIn < 2.5f)
				return 0;
			s_nt.f1 = (pEnt->GetPos() - s_nt.v1).Length();
			s_ra.nClip = pMe->m_stats.ammo_in_clip;
			NetAct(n, COOP_ACT_FIRE, 1.2f);
			return 1;
		}
		if (s == 3)
		{
			if (fIn < 2.5f)
				return 0;
			int nShots = s_ra.nClip - pMe->m_stats.ammo_in_clip;
			float fOff = (pEnt->GetPos() - Vec3(rn.v[0], rn.v[1], rn.v[2])).Length();
			if (k == 0)
			{
				s_ra.nBase[0] = nShots;
				s_ra.fBase = s_nt.f1;
			}
			bool bFree = nShots <= 0 && k == 0;
			bool bOk = fabsf(s_nt.f1 - s_ra.fBase) < 0.35f * s_ra.fBase + 0.3f && fOff < 0.7f && abs(nShots - s_ra.nBase[0]) <= 3 + s_ra.nBase[0] / 4 && s_ra.fBase > 1.5f;
			NetResult(bFree ? 2 : bOk ? 0 : 1, "%s (%d there): stick for 1 s = %.1f m (%.1f), fire for 1.2 s = %d rounds (%d), %.2f m between the PCs, %d rounds in it here, %d there", s_f[k].sz, r.h.nFps, s_nt.f1, s_ra.fBase, nShots, s_ra.nBase[0], fOff,
				pMe->m_stats.ammo_in_clip, r.h.nClip);
			if (bFree)
			{
				RareRestore();
				return 2;
			}
			return 1;
		}
		return 1;
	}
	case NC_CHEATSJ:
		if (ph == 0)
		{
			RareVarThere(n, 1, 1);
			RareVarThere(n, 2, 1);
			RareVarThere(n, 3, coop_friendly_fire && coop_friendly_fire->GetIVal() ? 0.0f : 1.0f);
			TestGive(n + 1, "MP5");
			pMe->m_stats.health = max(pMe->m_stats.health, 80);
			pMe->m_stats.armor = 0;
			return 1;
		}
		if (!bBoth)
			FAILED("a player is gone");
		if (ph == 1)
		{
			if (fIn < 2.5f)
				return 0;
			s_ra.nHealth = pMe->m_stats.health;
			_snprintf(sz, sizeof(sz), "local p = System:GetEntity(%d); if (p and p.cnt and GameRules) then local g = g_CoopGod; g_CoopGod = 0; GameRules:ApplyDamage(p, 30, \"normal\"); g_CoopGod = g; end", (int)pEnt->GetId());
			RunScript(sz);
			return 1;
		}
		if (ph == 2)
		{
			if (fIn < 2.0f)
				return 0;
			int nLost = s_ra.nHealth - pMe->m_stats.health;
			NetResult(nLost > 10 && abs(r.h.nHealth - pMe->m_stats.health) < 3 ? 0 : 1, "god mode on THEIR PC: a hit of 30 took %d health, %d left here, %d there", nLost, pMe->m_stats.health, r.h.nHealth);
			pMe->m_stats.health = s_ra.nHealth;
			if (coop_test_ammo && coop_test_ammo->GetIVal())
			{
				NetResult(2, "endless ammo is on here, theirs is not looked at");
				return 2;
			}
			pMe->m_stats.ammo_in_clip = 30;
			NetAct(n, COOP_ACT_FIRE, 1.2f);
			return 1;
		}
		if (fIn < 2.5f)
			return 0;
		PASS_OR(pMe->m_stats.ammo_in_clip < 27 && abs(r.h.nClip - pMe->m_stats.ammo_in_clip) < 3, "endless ammo on THEIR PC: %d of 30 rounds left here after 1.2 s, %d there", pMe->m_stats.ammo_in_clip, r.h.nClip);
		return 2;

	//------------------------------------------------------------------
	case NC_NEXTSCREEN:
		if (ph == 0)
		{
			s_nt.szWas = m_pGame->GetLevelName() ? m_pGame->GetLevelName() : "";
			TestPad(n, n, COOP_PAD_BACK, 0.8f, 0, false);
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 0.3f)
				return 0;
			TestPad(n, n, COOP_PAD_BACK | COOP_PAD_START, 0.3f, 0, false);
			return 1;
		}
		if (ph == 2)
		{
			if (!(r.h.nFlags & RH_COOPMENU) && fIn < 5.0f)
				return 0;
			if (!(r.h.nFlags & RH_COOPMENU))
				FAILED("BACK + START: the co-op screen is NOT open on their PC");
			g_coopEvents.push_back("levelend");
			return 1;
		}
		if (ph == 3)
		{
			const char *szNow = m_pGame->GetLevelName();
			if (m_nLevelCounter == s_nt.i1 || !szNow || stricmp(szNow, s_nt.szWas.c_str()) == 0 || !IsGameRunning())
			{
				if (fIn > 200.0f)
					FAILED("the next level is not there after 200 s");
				return 0;
			}
			s_nt.bSaved = s_nt.bSceneUsed = false;
			return 1;
		}
		if (ph == 4)
		{
			s_ra.fUp = fIn;
			return RareUp(fIn, 180.0f, "the level ended with their co-op screen open", false);
		}
		if (ph == 5)
		{
			if (fIn < 5.0f)
				return 0;
			NetResult(0, "their co-op screen is %s in the new level", r.h.nFlags & RH_COOPMENU ? "still open" : "closed");
			if (r.h.nFlags & RH_COOPMENU)
				TestPad(n, n, COOP_PAD_B, 0.2f, 0, false);
			return RareSound("the level ended with their co-op screen open", s_ra.fUp);
		}
		if (ph == 6)
		{
			if ((r.h.nFlags & (RH_COOPMENU | RH_MENU)) && fIn < 4.0f)
				return 0;
			if (r.h.nFlags & (RH_COOPMENU | RH_MENU))
				FAILED("a menu stays open on their PC");
			return 1;
		}
		return NetTestWalk(ph - 7, "with the co-op screen open into the next level");

	case NC_JOINLEVEL:
	case NC_JOINLOAD:
	{
		const char *szWhat = c == NC_JOINLEVEL ? "joined while the host loads the next level" : "joined while the host loads a checkpoint";
		if (ph == 0)
		{
			if (c == NC_JOINLOAD)
				NetTestSave();
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 3.0f)
				return 0;
			s_nt.szWas = m_pGame->GetLevelName() ? m_pGame->GetLevelName() : "";
			Ask(n, eTLeave, 1.5f);
			return 1;
		}
		if (ph == 2)
		{
			if (CoopNetSlot(n))
			{
				if (fIn > 15.0f)
					FAILED("they did not leave");
				return 0;
			}
			return 1;
		}
		if (ph == 3)
		{
			// (their main menu takes 120 frames before it joins: into the host's load)
			if (fIn < 1.5f)
				return 0;
			s_nt.i1 = m_nLevelCounter;
			g_coopEvents.push_back(c == NC_JOINLEVEL ? "levelend" : "load");
			return 1;
		}
		if (ph == 4)
		{
			if (m_nLevelCounter == s_nt.i1 || !IsGameRunning())
			{
				if (fIn > 200.0f)
					FAILED("the host's load did not end in 200 s");
				return 0;
			}
			if (c == NC_JOINLEVEL)
				s_nt.bSaved = s_nt.bSceneUsed = false;
			return 1;
		}
		if (ph == 5)
		{
			s_ra.fUp = fIn;
			return RareUp(fIn, 150.0f, szWhat, false);
		}
		if (ph == 6)
			return fIn < 5.0f ? 0 : RareSound(szWhat, s_ra.fUp);
		return NetTestWalk(ph - 7, szWhat);
	}

	case NC_LOADFAST:
		if (ph == 0)
		{
			NetTestSave();
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 3.0f)
				return 0;
			g_coopEvents.push_back("load");
			return 1;
		}
		if (ph == 2 || ph == 3)
		{
			// The moment the host's game stands and waits for them: once more.
			if (m_nLevelCounter == s_nt.i1 || !IsGameRunning() || !CoopNetWaiting())
			{
				if (fIn > 60.0f)
					SKIP("the host's game did not wait for them (they were back too soon)");
				return 0;
			}
			s_nt.i1 = m_nLevelCounter;
			CoopTrack("SELFTEST online: load number %d, while the wait text is up", ph);
			g_coopEvents.push_back("load");
			return 1;
		}
		if (ph == 4)
		{
			if (m_nLevelCounter == s_nt.i1)
			{
				if (fIn > 60.0f)
					FAILED("the third load did not come");
				return 0;
			}
			return 1;
		}
		if (ph == 5)
		{
			s_ra.fUp = fIn;
			return RareUp(fIn, 180.0f, "three loads, two of them while the game waited", false);
		}
		if (ph == 6)
			return fIn < 5.0f ? 0 : RareSound("three loads, two of them while the game waited", s_ra.fUp);
		return NetTestWalk(ph - 7, "after three loads");

	//------------------------------------------------------------------
	case NC_TENLOADS:
	case NC_TENLEVELS:
	{
		bool bLevels = c == NC_TENLEVELS;
		if (ph == 0)
		{
			if (!bLevels)
				NetTestSave();
			return 1;
		}
		if (ph == 1)
		{
			if (fIn < 3.0f)
				return 0;
			s_nt.i1 = m_nLevelCounter;
			const char *szNow = m_pGame->GetLevelName();
			g_coopEvents.push_back(!bLevels ? "load" : szNow && stricmp(szNow, "Fort") == 0 ? "levelend:Training" : "levelend:Fort");
			return 1;
		}
		if (ph == 2)
		{
			if (m_nLevelCounter == s_nt.i1 || !IsGameRunning())
			{
				if (fIn > 200.0f)
					FAILED("number %d: no new level or load in 200 s", s_ra.nCount + 1);
				return 0;
			}
			if (bLevels)
				s_nt.bSaved = s_nt.bSceneUsed = false;
			return 1;
		}
		if (ph == 3)
		{
			sprintf(sz, "%s number %d", bLevels ? "level change" : "load", s_ra.nCount + 1);
			s_ra.fUp = max(s_ra.fUp, fIn);
			return RareUp(fIn, 180.0f, sz, false);
		}
		if (fIn < 6.0f)
			return 0;
		s_ra.nCount++;
		s_ra.nMem[0] = MemUsed();
		s_ra.nMem[1] = r.h.nMem;
		CoopTrack("SELFTEST online: %s %d of 10, %s: %d MB here, %d MB there", bLevels ? "level change" : "load", s_ra.nCount, m_pGame->GetLevelName() ? m_pGame->GetLevelName() : "?", s_ra.nMem[0], s_ra.nMem[1]);
		if (s_ra.nCount == 2)
		{
			s_ra.nMem0[0] = s_ra.nMem[0];
			s_ra.nMem0[1] = s_ra.nMem[1];
		}
		if (s_ra.nCount < 10)
			RA_GO(1)
		{
			// (number 2 and number 10 are in the same level)
			int a = (s_ra.nMem[0] - s_ra.nMem0[0]) / 8, b = (s_ra.nMem[1] - s_ra.nMem0[1]) / 8;
			NetResult(0, "ten %s: everybody in and up each time, the longest wait %.0f s", bLevels ? "level changes" : "checkpoint loads", s_ra.fUp);
			PASS_OR(a <= 8 && b <= 8, "memory from number 2 to number 10: %d to %d MB here (%d a time), %d to %d MB there (%d a time)", s_ra.nMem0[0], s_ra.nMem[0], a, s_ra.nMem0[1], s_ra.nMem[1], b);
		}
		return 2;
	}

	//------------------------------------------------------------------
	case NC_JOINQUIT:
	case NC_OWNH:
	{
		const char *szWhat = c == NC_JOINQUIT ? "a new game after that" : "hosting again after an own game";
		if (ph == 0)
		{
			s_ra.szLevel = m_pGame->GetLevelName() ? m_pGame->GetLevelName() : "Fort";
			if (c == NC_OWNH)
			{
				ICVar *pIgnore = TVar("ai_ignoreplayer");
				if (pIgnore)
					pIgnore->ForceSet(s_nt.szIgnore.c_str());
				coop_god->Set(s_nt.nGod);
				g_coopEvents.push_back("mainmenu");
				OwnStart(2);
				return 1;
			}
			Ask(n, eTWatch, 125.0f);
			return 1;
		}
		if (ph == 1)
		{
			if (c == NC_OWNH)
				return s_own.bOn ? 0 : 1;
			if (CoopNetSlot(n) && fIn < 15.0f)
				return 0;
			std::vector<unsigned int> ids;
			std::vector<string> names;
			CoopNetLoading(ids, names);
			if (ids.empty())
			{
				if (fIn > 60.0f)
					FAILED("they left and did not join again in 60 s");
				return 0;
			}
			if (fIn < 1.0f)
				return 0;
			CoopTrack("SELFTEST online: their PC loads the level, the host goes to the main menu");
			g_coopEvents.push_back("mainmenu");
			return 1;
		}
		if (ph == 2)
		{
			// (their PC looks at itself 125 s after it was asked)
			if (!RareInMenu() || CoopNetHosting() || (c == NC_JOINQUIT && fNow - s_nt.fCase < 140.0f))
			{
				if (fIn > 200.0f)
					FAILED("the host is not in the main menu after 200 s");
				return 0;
			}
			s_nt.bSaved = s_nt.bSceneUsed = false;
			if (TVar("coop_online_start"))
				TVar("coop_online_start")->Set(s_ra.szLevel.c_str());
			return 1;
		}
		if (ph == 3)
		{
			CoopNetLobbySkip();
			if (!CoopNetHosting() || !IsGameRunning())
			{
				if (fIn > 200.0f)
					FAILED("the host's new game is not there after 200 s");
				return 0;
			}
			return 1;
		}
		if (ph == 4)
		{
			CoopNetLobbySkip();
			s_ra.fUp = fIn;
			return RareUp(fIn, 240.0f, szWhat, true);
		}
		if (ph == 5)
		{
			if (fIn < 5.0f || (c == NC_JOINQUIT && !s_bNotesAll && fIn < 20.0f))
				return 0;
			for (size_t i = 0; i < s_notesIn.size(); i++)
				NetResult(s_notesIn[i].nKind, "%s", s_notesIn[i].sz.c_str());
			if (c == NC_JOINQUIT && s_notesIn.empty())
				NetResult(1, "their PC did not tell how it went there");
			return RareSound(szWhat, s_ra.fUp);
		}
		return NetTestWalk(ph - 6, szWhat);
	}
	case NC_OWNJ:
		if (ph == 0)
		{
			Ask(n, eTOwn, 0);
			return 1;
		}
		if (ph == 1)
			return NetTestAway(true, "left for an own game");
		if (ph == 2)
		{
			s_ra.fUp = fIn;
			return RareUp(fIn, 500.0f, "back from an own game", false);
		}
		if (ph == 3)
		{
			if (fIn < 5.0f || (!s_bNotesAll && fIn < 20.0f))
				return 0;
			for (size_t i = 0; i < s_notesIn.size(); i++)
				NetResult(s_notesIn[i].nKind, "%s", s_notesIn[i].sz.c_str());
			if (s_notesIn.empty())
				NetResult(1, "their PC did not tell how the own game went");
			return RareSound("back from an own game", s_ra.fUp);
		}
		return NetTestWalk(ph - 4, "back from an own game");

	case NC_THREE:
		return NetTestThree(ph);
	}
	FAILED("error in the test: phase %d", ph);
}

// Three PCs: the host and two joined ones (s_nt.n and s_ra.n2).
int CCoopManager::NetTestThree(int ph)
{
	float fNow = CoopSeconds(), fIn = fNow - s_nt.fPhase;
	int n = s_nt.n;
	char sz[300];
	if (ph == 0)
	{
		for (int i = 1; i < COOP_MAX_PLAYERS && !s_ra.n2; i++)
			if (i != n && m_players[i].bRemote && CoopNetCouchMain(i) <= 0 && Answers(i))
				s_ra.n2 = i;
		if (!s_ra.n2)
			SKIP("needs a third copy that has joined (with coop_net_test 1)");
		NetTestSave();
		return 1;
	}
	int n2 = s_ra.n2, q[2] = { n, n2 };
	CPlayer *pq[2], *pP1 = GetPlayer(GetP1Id());
	bool bIn[2], bUp = IsGameRunning() && !CoopNetWaiting() && pP1 && pP1->IsAlive() && !m_players[0].bDowned && m_fRestartAt <= 0;
	for (int k = 0; k < 2; k++)
	{
		pq[k] = m_players[q[k]].bActive ? GetPlayer(m_players[q[k]].id) : 0;
		bIn[k] = pq[k] && CoopNetSlot(q[k]) && Answers(q[k]) && fNow - s_rep[q[k]].fAt < 1.5f && (s_rep[q[k]].h.nFlags & RH_IN);
		bUp = bUp && bIn[k] && pq[k]->IsAlive() && !m_players[q[k]].bDowned;
	}
	#define BOTH_UP(fLimit, szWhat) { if (!bUp && fIn < (fLimit)) return 0; \
		NetResult(bUp ? 0 : 1, "%s: P%d %s, P%d %s, after %.0f s", szWhat, n + 1, bIn[0] ? "in" : "NOT in", n2 + 1, bIn[1] ? "in" : "NOT in", fIn); return bUp ? 1 : 2; }
	switch (ph)
	{
	case 1:
		if (fIn < 3.0f || (!bUp && fIn < 20.0f))
			return 0;
		if (!bUp)
			FAILED("not all three are in the game");
		if ((pq[1]->GetEntity()->GetPos() - pP1->GetEntity()->GetPos()).Length() > 15.0f)
		{
			m_players[n2].fNextTeleport = 0;
			TeleportToP1(n2);
		}
		return 1;
	case 2:
	{
		if (fIn < 10.0f)
			return 0;
		for (int k = 0; k < 2; k++)
		{
			string szBad;
			int nBad = DiffOpen(q[k], ~0u, &szBad), nSeen = 0;
			for (int i = 0; i < COOP_MAX_PLAYERS; i++)
				nSeen += s_rep[q[k]].players[i].nFlags & RP_THERE ? 1 : 0;
			NetResult(!nBad && nSeen >= 3 ? 0 : 1, "P%d's PC shows %d players, %d frames/s, %s%s", q[k] + 1, nSeen, s_rep[q[k]].h.nFps, nBad ? "different: " : "no differences", szBad.c_str());
		}
		Ask(n, eTLeave, 4.0f);
		return 1;
	}
	case 3:
		return NetTestAway(true, "three PCs, one leaves");
	case 4:
		// The other one plays on.
		if (fIn < 0.5f)
			return 0;
		if (!bIn[1])
			FAILED("P%d left and P%d is gone too", n + 1, n2 + 1);
		s_nt.b1 = NetFreeWay(n2, 4.0f, s_nt.fYaw);
		if (s_nt.b1)
			CoopNetTestLook(n2, Vec3(0, 0, s_nt.fYaw));
		return 1;
	case 5:
	{
		if (fIn < 0.6f || !pq[1])
			return 0;
		s_nt.v1 = pq[1]->GetEntity()->GetPos();
		float st[4] = { 0, 1, 0, 0 };
		if (s_nt.b1)
			TestPad(n2, n2, 0, 1.0f, st, false);
		return 1;
	}
	case 6:
		if (fIn < 2.5f || !pq[1])
			return fIn > 10.0f ? 2 : 0;
		if (s_nt.b1)
			NetResult((pq[1]->GetEntity()->GetPos() - s_nt.v1).Length() > 1.5f ? 0 : 1, "P%d is away, P%d walks %.1f m", n + 1, n2 + 1, (pq[1]->GetEntity()->GetPos() - s_nt.v1).Length());
		return 1;
	case 7:
		return NetTestAway(false, "three PCs, one left");
	case 8:
		if (fIn < 3.0f)
			return 0;
		if (!bUp)
			FAILED("not all three are up (P%d %s, P%d %s)", n + 1, bIn[0] ? "in" : "NOT in", n2 + 1, bIn[1] ? "in" : "NOT in");
		BodyTestDown(n);
		return 1;
	case 9:
		if (fIn < 2.5f)
			return 0;
		if (!m_players[n].bDowned || !pq[0] || !pq[1])
			FAILED("P%d did not go down", n + 1);
		NetPut(n2, TestSpotBeside(n, pq[0]->GetEntity()));
		return 1;
	case 10:
		if (fIn < 1.2f)
			return 0;
		NetAct(n2, COOP_ACT_USE, coop_revive_time->GetFVal() + 1.5f);
		return 1;
	case 11:
	{
		bool bUpSeen = !m_players[n].bDowned;
		for (int k = 0; k < 2; k++)
			bUpSeen = bUpSeen && !(s_rep[q[k]].players[n].nFlags & (RP_DOWN | RP_LIMP));
		if (!bUpSeen && fIn < coop_revive_time->GetFVal() + 7.0f)
			return 0;
		NetResult(bUpSeen ? 0 : 1, "P%d revives P%d: %s here, %s on their own PC, %s on the other", n2 + 1, n + 1, m_players[n].bDowned ? "STILL down" : "up",
			s_rep[n].players[n].nFlags & (RP_DOWN | RP_LIMP) ? "STILL down" : "up", s_rep[n2].players[n].nFlags & (RP_DOWN | RP_LIMP) ? "STILL down" : "up");
		if (!bUpSeen)
			return 2;
		// One drives, the host and the other ride along.
		if (!NetTestWheel(n))
		{
			NetResult(2, "no free vehicle in this level now");
			s_nt.nPhase = 15;
			s_nt.fPhase = fNow;
			return 0;
		}
		return 1;
	}
	case 12:
	{
		IEntity *pV = GetEntity(s_nt.idVeh);
		if (fIn < 1.2f)
			return 0;
		if (!pq[0] || !pq[1] || !pP1 || !pV)
			FAILED("a player or the vehicle is gone");
		_snprintf(sz, sizeof(sz), "Coop_TestDrive(%d, %d);", (int)s_nt.idVeh, (int)pq[0]->GetEntity()->GetId());
		RunScript(sz);
		StartRide(0, pP1, pV, "self-test");
		StartRide(n2, pq[1], pV, "self-test");
		return 1;
	}
	case 13:
	{
		// Each PC's own idea of who sits in it.
		int nBad = 0;
		for (int k = 0; k < 2; k++)
			for (int i = 0; i < 2; i++)
				nBad += s_rep[q[k]].players[q[i]].idSeat == (unsigned short)s_nt.idVeh ? 0 : 1;
		if (nBad && fIn < 6.0f)
			return 0;
		NetResult(nBad ? 1 : 0, "P%d drives, P%d and player 1 ride along: %s", n + 1, n2 + 1, nBad ? "NOT everybody sits in it on every PC" : "both sit in it on both PCs");
		float st[4] = { 0, 1, 0, 0 };
		TestPad(n, n, 0, 1.5f, st, false);
		return 1;
	}
	case 14:
		if (fIn < 3.0f)
			return 0;
		SeatsEverybodyOut();
		return 1;
	case 15:
		if (fIn < 3.0f)
			return 0;
		s_nt.i1 = m_nLevelCounter;
		g_coopEvents.push_back("load");
		return 1;
	case 16:
		if (m_nLevelCounter == s_nt.i1)
		{
			if (fIn > 30.0f)
				FAILED("no checkpoint was loaded in 30 s");
			return 0;
		}
		return 1;
	case 17:
		BOTH_UP(180.0f, "a checkpoint load with three PCs")
	case 18:
		if (fIn < 5.0f)
			return 0;
		// Both away, and back in the same second.
		Ask(n, eTLeave, 4.0f);
		Ask(n2, eTLeave, 4.0f);
		return 1;
	case 19:
		if (CoopNetSlot(n) || CoopNetSlot(n2))
		{
			if (fIn > 20.0f)
				FAILED("they did not leave");
			return 0;
		}
		return 1;
	case 20:
		BOTH_UP(150.0f, "both joined again in the same second, each as the player they were")
	}
	#undef BOTH_UP
	return NetTestWalk(ph - 21, "after all that with three PCs");
}
#undef RA_GO
