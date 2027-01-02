//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, saves and loads for the whole group.
//
// The save itself (.sav) is the splitscreen co-op's: the level, the enemies, the
// objectives and the bodies of all players. Beside each save of an online game lies
// NAME.coop: who the players on other PCs were and what each had (CoopNetRoster.cpp
// writes and reads that part). Loading such a save opens the game to the others again.
//
// After a load or a level change the others need some seconds to load the level too.
// Until everybody is back the host's game waits: nobody can be hurt, the enemies do
// not think, cutscenes and driven vehicles stand still, on the joined PCs too.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopChat.h"
#include "CoopManager.h"
#include "CoopProfiles.h"
#include "CoopInput.h"
#include "CoopOnline.h"
#include "CoopNetSave.h"
#include "CoopNetCouch.h"
#include "CoopNetRoster.h"
#include "CoopNetDrive.h"
#include "Game.h"
#include "XServer.h"
#include "XClient.h"
#include <IInput.h>
#include <IMovieSystem.h>
#include <IRenderer.h>
#include <windows.h>
#include <stdio.h>
#include <vector>
#include <algorithm>

static const char *s_szMagic = "COOPSAVE 1\n";
static const float kCountdown = 3.0f;       // seconds from the host's START to the game
static const float kAskFor   = 6.0f;       // seconds a second START counts as "yes, without them"
static const float kWaitMost = 60.0f;      // seconds; START or ENTER goes on earlier

static string s_szRoster;
static bool   s_bRoster = false;
static bool   s_bReopen = false;

static string SideFile(const char *szSavFile)
{
	string sz = szSavFile;
	if (sz.size() > 4 && stricmp(sz.c_str() + sz.size() - 4, ".sav") == 0)
		sz = sz.substr(0, sz.size() - 4);
	return sz + ".coop";
}

static bool ReadSide(const char *szSavFile, string &szText)
{
	FILE *f = fopen(SideFile(szSavFile).c_str(), "rb");
	if (!f)
		return false;
	szText = "";
	char buf[1025];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf) - 1, f)) > 0 && szText.size() < 400000)
	{
		buf[n] = 0;
		szText += buf;
	}
	fclose(f);
	return strncmp(szText.c_str(), s_szMagic, strlen(s_szMagic)) == 0;
}

void CoopNetSaveCollect(bool bCoopSaves)
{
	s_szRoster = "";
	s_bRoster = bCoopSaves && CoopNetHosting();
	if (s_bRoster)
		CoopNetRosterSave(s_szRoster);
}

void CoopNetSaveWrite(const char *szSavFile)
{
	string szFile = SideFile(szSavFile);
	if (!s_bRoster)
	{
		// (an online game's save of the same name was there before)
		if (g_pCoop && g_pCoop->UseCoopSaves())
			remove(szFile.c_str());
		return;
	}
	// First beside it, then in its place: never half a file.
	string szNew = szFile + ".new";
	FILE *f = fopen(szNew.c_str(), "wb");
	bool bOk = f != 0;
	if (f)
	{
		bOk = fputs(s_szMagic, f) >= 0 && (s_szRoster.empty() || fwrite(s_szRoster.c_str(), 1, s_szRoster.size(), f) == s_szRoster.size());
		bOk = fclose(f) == 0 && bOk;
	}
	bOk = bOk && MoveFileExA(szNew.c_str(), szFile.c_str(), MOVEFILE_REPLACE_EXISTING);
	CoopTrack(bOk ? "online save: %s written (%d bytes)" : "error: online save: %s could not be written (%d bytes)", szFile.c_str(), (int)s_szRoster.size());
	s_szRoster = "";
	s_bRoster = false;
}

bool CoopNetSaveOnline(const char *szSavFile)
{
	string sz;
	return ReadSide(szSavFile, sz);
}

void CoopNetSaveLoading(const char *szSavFile, bool bCoopSaves)
{
	s_bReopen = false;
	if (!bCoopSaves || CoopNetClient())
		return;
	string szText;
	bool bThere = ReadSide(szSavFile, szText);
	ICVar *pOnline = CoopNetGame() ? CoopNetGame()->GetSystem()->GetIConsole()->GetCVar("coop_online") : 0;
	if (bThere && pOnline && !pOnline->GetIVal())
	{
		pOnline->Set(1);
		CoopTrack("online save: this was an online game, others can join again");
	}
	s_bReopen = pOnline && pOnline->GetIVal() && !CoopNetHosting();
	if (bThere)
		CoopNetRosterLoad(szText.c_str() + strlen(s_szMagic));
	else if (pOnline && pOnline->GetIVal())
		CoopNetRosterLoad(0);
	CoopTrack("online save: loading %s, players' file %s", szSavFile, bThere ? "there" : "none");
}

bool CoopNetReopen()
{
	bool b = s_bReopen;
	s_bReopen = false;
	return b;
}

//////////////////////////////////////////////////////////////////////
// Waiting for the others.
//////////////////////////////////////////////////////////////////////
// Three reasons: a load or level change sent players off; somebody is connecting (the
// first time, or back again); the host has just started or continued an online game and
// says when it begins (coop_online_lobby). Everybody sees the same screen.
const float *CoopPlayerColor(int nSlot);
void CoopNetSeqAgain();              // CoopNetWorld.cpp
string CoopNetAddresses();          // CoopOnlineMenu.cpp

struct SWait
{
	bool   bFor[COOP_MAX_PLAYERS];
	bool   bOn;            // the game stands
	bool   bAsked;         // somebody was sent off
	bool   bLobby;         // till the host starts it
	float  fStart;
	string szAI;
	string szNames;
	int    nLeft;
	bool   bReady[COOP_MAX_PLAYERS];   // the lobby: who pressed START
	float  fGoAt;          // the countdown began, 0 = not yet
	float  fAskAt;         // the host pressed START, somebody was not ready
	SWait() { memset(bFor, 0, sizeof(bFor)); memset(bReady, 0, sizeof(bReady)); bOn = bAsked = bLobby = false; fStart = fGoAt = fAskAt = 0; nLeft = 0; }
};
static SWait s_w;

// What is on the screen (the host fills it, a joined PC is sent it).
enum { eRowHost = 1, eRowReady, eRowNotReady, eRowIn, eRowLoading };
struct SWaitRow
{
	unsigned char nNum;    // 0-3, 255 = no number yet
	unsigned char nState;
	string szName;
	bool operator==(const SWaitRow &o) const { return nNum == o.nNum && nState == o.nState && szName == o.szName; }
};
struct SWaitShow
{
	std::vector<SWaitRow> rows;
	bool   bLobby;
	int    nLeft;          // seconds, -1 = no end
	int    nGo;            // the countdown, 0 = none
	string szAsk;          // host only
	SWaitShow() : bLobby(false), nLeft(-1), nGo(0) {}
	void Add(int nNum, int nState, const char *szName)
	{
		SWaitRow r;
		r.nNum = (unsigned char)nNum;
		r.nState = (unsigned char)nState;
		r.szName = string(szName).substr(0, 32);
		if (rows.size() < 6)
			rows.push_back(r);
	}
};
static SWaitShow s_show;
static bool  s_bHeld = false;        // joined PC: the host's game stands
static float s_fHeldQuiet = 0;       // ... seconds the host talked since without a word about it

// Connections the host did not want to wait for.
static std::vector<unsigned int> s_gone;
static int   s_nOwed = 0;            // ... and players sent off who have none yet
static float s_fOwedTill = 0;
static ICVar *coop_online_lobby = 0;

static ICVar *WaitVar(const char *szName)
{
	return CoopNetGame()->GetSystem()->GetIConsole()->GetCVar(szName);
}

// Host: the level's own timers and events stand still too, or its first texts, sounds and
// scenes were over before the others are in. nOn: 1 stop, 0 go on, -1 forget them.
static bool s_bHeldLevel = false, s_bMenuWas = false;
static void HoldLevel(int nOn)
{
	CXGame *pGame = CoopNetGame();
	IEntitySystem *pEnts = pGame->GetSystem()->GetIEntitySystem();
	bool bMenu = pGame->m_bMenuOverlay;
	// (closing the menu starts the timers)
	if (nOn > 0 && (!s_bHeldLevel || (s_bMenuWas && !bMenu)))
		pEnts->PauseTimers(true);
	s_bMenuWas = bMenu;
	if ((nOn > 0) == s_bHeldLevel)
		return;
	s_bHeldLevel = nOn > 0;
	if (nOn <= 0)
		pEnts->PauseTimers(false);
	if (g_pCoop)
		g_pCoop->RunScript(nOn > 0 ? "if (Coop_NW_Hold) then Coop_NW_Hold(1); end" : nOn == 0 ? "if (Coop_NW_Hold) then Coop_NW_Hold(0); end" : "if (Coop_NW_Hold) then Coop_NW_Hold(-1); end");
}

static bool CutsceneUp()
{
	CXClient *pClient = CoopNetGame()->m_pClient;
	return pClient && pClient->m_CameraParams && pClient->m_CameraParams->nCameraId;
}

void CoopNetWaitFor(int nSlot)
{
	if (nSlot < 1 || nSlot >= COOP_MAX_PLAYERS)
		return;
	s_w.bFor[nSlot] = true;
	s_w.bAsked = true;
}

bool CoopNetWaiting() { return s_w.bOn || (s_bHeld && CoopNetClient()); }

void CoopNetLobby()
{
	if (coop_online_lobby && coop_online_lobby->GetIVal())
		s_w.bLobby = true;
}

void CoopNetLobbySkip() { s_w.bLobby = false; }

// (one that was stopped at its very first frame has no camera yet: CutsceneUp says no)
static bool CutscenePlays()
{
	IMovieSystem *pMovie = CoopNetGame()->GetSystem()->GetIMovieSystem();
	ISequenceIt *pIt = pMovie ? pMovie->GetSequences() : 0;
	bool bPlays = false;
	for (IAnimSequence *p = pIt ? pIt->first() : 0; p && !bPlays; p = pIt->next())
		bPlays = (p->GetFlags() & IAnimSequence::CUT_SCENE) && pMovie->IsPlaying(p);
	if (pIt)
		pIt->Release();
	return bPlays;
}

// The keys as the game had them: at the wheel or a vehicle's gun the vehicle's (VC.AddUserT).
static void KeysBack()
{
	CXGame *pGame = CoopNetGame();
	if (!pGame->m_pIActionMapManager || !pGame->m_pClient || CutsceneUp() || CutscenePlays())
		return;
	pGame->m_pIActionMapManager->SetActionMap("default");
	if (g_pCoop)
		g_pCoop->RunScript("local p = _localplayer; local v = nil; if (type(p) == \"table\") then v = p.theVehicle; end;"
			" if (type(v) == \"table\" and not v.CanShoot and ((type(v.driverT) == \"table\" and v.driverT.entity == p)"
			" or (type(v.gunnerT) == \"table\" and v.gunnerT.entity == p))) then Input:SetActionMap(\"vehicle\"); end");
}

// Host to the joined PCs: what the screen says (nothing: the game goes on).
static void TellWait(bool bOn)
{
	CStream stm;
	stm.Write((unsigned char)eWWait);
	stm.Write(bOn);
	if (bOn)
	{
		stm.Write(s_show.bLobby);
		stm.Write((short)s_show.nLeft);
		stm.Write((unsigned char)s_show.nGo);
		stm.Write((unsigned char)s_show.rows.size());
		for (size_t i = 0; i < s_show.rows.size(); i++)
		{
			stm.Write(s_show.rows[i].nNum);
			stm.Write(s_show.rows[i].nState);
			stm.Write(s_show.rows[i].szName);
		}
	}
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (CoopNetCouchMain(i) <= 0 && CoopNetSlot(i))
			CoopNetSend(i, eNetWorld, stm);
}

static void WaitEnd(const char *szWhy)
{
	CXGame *pGame = CoopNetGame();
	bool bWas = s_w.bOn;
	if (bWas)
	{
		CoopTrack("online: the game goes on after %.1f s: %s", CoopSeconds() - s_w.fStart, szWhy);
		ICVar *pAI = WaitVar("ai_systemupdate");
		if (pAI)
			pAI->Set(s_w.szAI.c_str());
		if (pGame->GetSystem()->GetIMovieSystem())
			pGame->GetSystem()->GetIMovieSystem()->Resume();
		CoopNetFreeze(false);
		KeysBack();
	}
	s_w = SWait();
	s_show = SWaitShow();
	if (bWas && CoopNetHosting())
	{
		CoopNetSeqAgain();
		TellWait(false);
	}
	HoldLevel(pGame->IsLoadingLevelFromFile() || !pGame->m_pServer ? -1 : 0);
}

static void HeldEnd()
{
	IMovieSystem *pMovie = CoopNetGame()->GetSystem()->GetIMovieSystem();
	if (pMovie)
		pMovie->Resume();
	CoopNetFreeze(false);
	KeysBack();
}

// Joined PC: the host's game stands, or goes on.
void CoopNetWaitMsg(CStream &stm)
{
	bool bOn = false;
	if (!stm.Read(bOn))
		return;
	SWaitShow show;
	if (bOn)
	{
		short nLeft = -1;
		unsigned char n = 0, nGo = 0;
		if (!stm.Read(show.bLobby) || !stm.Read(nLeft) || !stm.Read(nGo) || !stm.Read(n))
			return;
		show.nLeft = nLeft;
		show.nGo = nGo;
		for (int i = 0; i < n && i < 8; i++)
		{
			SWaitRow row;
			if (!stm.Read(row.nNum) || !stm.Read(row.nState) || !stm.Read(row.szName))
				return;
			row.szName = CoopCleanName(row.szName.c_str(), true);
			show.rows.push_back(row);
		}
	}
	s_show = show;
	s_fHeldQuiet = 0;
	if (bOn == s_bHeld)
		return;
	s_bHeld = bOn;
	CoopTrack(bOn ? "online: the host's game waits" : "online: the host's game goes on");
	if (!bOn)
		HeldEnd();
}

// Which players of this PC tapped START (ENTER: player 1) while the game stands. Held, it
// opens the pause menu (CoopManager.cpp).
static bool Tapped(int nSlot)
{
	static float s_fDown[COOP_MAX_PLAYERS] = { 0 };
	CXGame *pGame = CoopNetGame();
	const SCoopPlayer &p = g_pCoop->GetSlot(nSlot);
	if (pGame->m_bMenuOverlay || g_pCoop->IsMenuOpen() || pGame->GetSystem()->GetIConsole()->IsOpened() || !p.bActive || p.bRemote)
	{
		s_fDown[nSlot] = 0;
		return false;
	}
	IInput *pInput = pGame->GetSystem()->GetIInput();
	if (nSlot == 0 && pInput && pInput->KeyPressed(XKEY_RETURN) && !CoopChatTyping())
		return true;
	if (p.nPad < 0 || !g_pCoop->GetInput().GetPad(p.nPad).connected)
		return false;
	const SCoopPadState &pad = g_pCoop->GetInput().GetPad(p.nPad);
	float fNow = CoopSeconds();
	if (pad.Pressed(COOP_PAD_START))
		s_fDown[nSlot] = max(fNow, 0.001f);
	if (pad.Held(COOP_PAD_START) || s_fDown[nSlot] <= 0)
		return false;
	float fHeld = fNow - s_fDown[nSlot];
	s_fDown[nSlot] = 0;
	return fHeld >= 0 && fHeld < 0.4f;
}

// Host: somebody in the lobby is ready, or not after all.
void CoopNetReadyMsg(int nFrom, CStream &stm)
{
	unsigned char n = 0;
	if (!stm.Read(n) || n < 1 || n >= COOP_MAX_PLAYERS || (n != nFrom && CoopNetCouchMain(n) != nFrom) || !s_w.bOn || !s_w.bLobby || s_w.fGoAt > 0)
		return;
	s_w.bReady[n] = !s_w.bReady[n];
	CoopTrack("online lobby: P%d is %s", n + 1, s_w.bReady[n] ? "ready" : "not ready");
}

static void HeldFrame()
{
	CXGame *pGame = CoopNetGame();
	if (!s_bHeld)
		return;
	// Told again every second. A host who talks but says no more of it plays on. One who says
	// nothing at all (ALT+TAB, a long load) still waits: CoopOnline.cpp ends that after kSilent.
	// Frames count 0.25 s at most: after a standstill here the host's words are still unread.
	static float s_fLast = 0;
	float fNow = CoopSeconds(), fStep = CLAMP(fNow - s_fLast, 0.0f, 0.25f);
	s_fLast = fNow;
	if (CoopNetHostQuiet() < 1.5f)
		s_fHeldQuiet += fStep;
	if (!CoopNetClient() || !pGame->m_pClient || !pGame->m_pClient->IsConnected() || s_fHeldQuiet > 5.0f)
	{
		s_bHeld = false;
		s_show = SWaitShow();
		HeldEnd();
		CoopTrack("online: nothing more about the host's wait, it is over here");
		return;
	}
	if (pGame->m_pIActionMapManager)
		pGame->m_pIActionMapManager->SetActionMap("player_dead");
	// (scenes too: the host's stands at the same place. Every frame: closing the menu starts them)
	if (pGame->GetSystem()->GetIMovieSystem())
		pGame->GetSystem()->GetIMovieSystem()->Pause();
	CoopNetFreeze(true);
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (Tapped(i) && s_show.bLobby && !s_show.nGo)
		{
			CStream stm;
			stm.Write((unsigned char)eWReady);
			stm.Write((unsigned char)(g_pCoop->NumOf(i) - 1));
			CoopNetSend(0, eNetWorld, stm);
		}
}

void CoopNetWaitFrame()
{
	CXGame *pGame = CoopNetGame();
	if (!pGame || !g_pCoop)
		return;
	if (!coop_online_lobby)
		coop_online_lobby = pGame->GetSystem()->GetIConsole()->CreateVariable("coop_online_lobby", "1", 0,
			"Online co-op: 1 = a game started or continued by the host waits on a screen until the host starts it");
	HeldFrame();
	if (!CoopNetHosting())
	{
		if (s_w.bAsked || s_w.bOn || s_w.bLobby)
			WaitEnd("the online game ended");
		s_gone.clear();
		s_nOwed = 0;
		return;
	}
	// (the level loads here too: it begins when player 1 stands in it)
	if (!pGame->m_pServer || !pGame->m_pClient || pGame->IsLoadingLevelFromFile() || !g_pCoop->GetP1Entity())
	{
		if (s_w.bOn)
		{
			SWait keep = s_w;
			WaitEnd("another level loads");
			memcpy(s_w.bFor, keep.bFor, sizeof(s_w.bFor));
			s_w.bAsked = keep.bAsked;
			s_w.bLobby = keep.bLobby;
		}
		HoldLevel(-1);
		return;
	}
	HoldLevel(s_w.bOn || ((s_w.bLobby || s_w.bAsked) && (!g_pCoop->NetSceneUp() || CutsceneUp())) ? 1 : 0);
	// Who is missing: sent off by a load ...
	SWaitShow show, late;            // who is in, who is not
	string szName;
	bool bCounted[COOP_MAX_PLAYERS] = { false };
	int nNoLink = 0;
	// (no bodies are made while a cutscene shows: there, having the level is enough)
	bool bCut = CutsceneUp();
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (s_w.bFor[i] && CoopNetMissing(i, szName) && !(bCut && CoopNetSlot(i)))
		{
			late.Add(i, eRowLoading, szName.c_str());
			bCounted[i] = true;
			if (CoopNetCouchMain(i) <= 0)    // (who shares a PC has no connection of their own)
				nNoLink++;
		}
	// ... or on the way in. (Players sent off have such a connection too: counted once.)
	std::vector<unsigned int> ids;
	std::vector<string> theirs;
	CoopNetLoading(ids, theirs);
	size_t k;
	for (k = 0; k < s_gone.size(); )           // (forget those that are in or gone)
		if (std::find(ids.begin(), ids.end(), s_gone[k]) == ids.end())
			s_gone.erase(s_gone.begin() + k);
		else
			k++;
	if (s_nOwed > 0 && (CoopSeconds() > s_fOwedTill || s_fOwedTill - CoopSeconds() > 2 * kWaitMost))
		s_nOwed = 0;
	int nDouble = nNoLink;
	for (k = 0; k < ids.size(); k++)
	{
		if (std::find(s_gone.begin(), s_gone.end(), ids[k]) != s_gone.end())
			continue;
		if (nDouble > 0)
		{
			nDouble--;
			continue;
		}
		if (s_nOwed > 0)
		{
			s_nOwed--;
			s_gone.push_back(ids[k]);
			continue;
		}
		late.Add(255, eRowLoading, theirs[k].empty() ? "A player" : theirs[k].c_str());
	}
	for (int j = 1; j < COOP_MAX_PLAYERS; j++)
		if (!bCounted[j] && !(bCut && CoopNetSlot(j)) && CoopNetComing(j, szName) && CoopNetRosterMaySpawn(j))
		{
			unsigned int id = CoopNetSlotId(j);
			if (std::find(s_gone.begin(), s_gone.end(), id) != s_gone.end())
				continue;
			late.Add(j, eRowLoading, szName.c_str());
			bCounted[j] = true;
		}
	s_w.nLeft = (int)late.rows.size();
	if (s_w.nLeft == 0 && !s_w.bLobby)
	{
		if (s_w.bOn || s_w.bAsked)
			WaitEnd("everybody is there");
		return;
	}
	ICVar *pAI = WaitVar("ai_systemupdate");
	IMovieSystem *pMovie = pGame->GetSystem()->GetIMovieSystem();
	if (!s_w.bOn)
	{
		// Not over a video or a dead host's checkpoint menu; a cutscene runs to its end
		// before the game waits for somebody new. (At the start of a level it stands.)
		if (g_pCoop->NetSceneUp() && (!CutsceneUp() || !(s_w.bLobby || s_w.bAsked)))
			return;
		if (!g_pCoop->NetP1Lives())
			return;
		s_w.bOn = true;
		s_w.fStart = CoopSeconds();
		s_w.szAI = pAI ? pAI->GetString() : "1";
		CoopTrack("online: the game waits: %s%s", s_w.bLobby ? "till the host starts it; " : "", late.rows.empty() ? "nobody is loading" : late.rows[0].szName.c_str());
	}
	// (a cutscene that begins or ends sets these too)
	if (pAI && pAI->GetIVal())
		pAI->Set(0);
	if (pGame->m_pIActionMapManager)
		pGame->m_pIActionMapManager->SetActionMap("player_dead");
	if (pMovie)
		pMovie->Pause();       // (again after the menu was closed)
	CoopNetFreeze(true);
	float fFor = CoopSeconds() - s_w.fStart;
	// The screen: who is in first.
	show.bLobby = s_w.bLobby;
	show.nLeft = s_w.bLobby ? -1 : max(0, (int)(kWaitMost - fFor) + 1);
	int nOthers = 0;
	string szNot;                    // the first who is not ready
	for (int m = 0; m < COOP_MAX_PLAYERS; m++)
	{
		const SCoopPlayer &p = g_pCoop->GetSlot(m);
		if (!p.bActive || bCounted[m] || (m > 0 && p.bRemote && !CoopNetIsIn(m) && !(bCut && CoopNetSlot(m))))
		{
			s_w.bReady[m] = false;
			continue;
		}
		szName = g_pCoop->PlayerName(m);
		int nState = m == 0 ? eRowHost : !s_w.bLobby ? eRowIn : s_w.bReady[m] ? eRowReady : eRowNotReady;
		show.Add(m, nState, szName.c_str());
		if (m > 0)
			nOthers++;
		if (nState == eRowNotReady && szNot.empty())
			szNot = szName + " is not ready";
	}
	if (!late.rows.empty())
		szNot = late.rows[0].szName + " is still loading";
	for (k = 0; k < late.rows.size(); k++)
		show.Add(late.rows[k].nNum, eRowLoading, late.rows[k].szName.c_str());
	const char *szGo = 0;
	bool bHostTap = false;
	for (int t = 0; t < COOP_MAX_PLAYERS; t++)
		if (Tapped(t))
		{
			// (another player of this PC says they are ready, as on the other PCs)
			if (t > 0 && s_w.bLobby)
			{
				if (s_w.fGoAt <= 0)
					s_w.bReady[t] = !s_w.bReady[t];
			}
			else
				bHostTap = true;
		}
	float fNow = max(CoopSeconds(), 0.001f);
	if (s_w.fAskAt > 0 && (szNot.empty() || fNow - s_w.fAskAt > kAskFor || fNow < s_w.fAskAt))
		s_w.fAskAt = 0;
	if (!s_w.bLobby)
	{
		if (fFor > kWaitMost)
			szGo = "somebody is still missing, they can come in later";
		else if (bHostTap && fFor > 1.0f)
			szGo = "the host does not want to wait";
	}
	else if (s_w.fGoAt > 0)
	{
		if (fNow - s_w.fGoAt >= kCountdown || fNow < s_w.fGoAt)
			szGo = "all start together";
	}
	else if (bHostTap && fFor > 1.0f)
	{
		if (!nOthers && late.rows.empty())
			szGo = "the host starts alone";
		else if (szNot.empty() || s_w.fAskAt > 0)
		{
			s_w.fGoAt = fNow;
			s_w.fAskAt = 0;
			CoopTrack("online lobby: the host starts, %s", szNot.empty() ? "everybody is ready" : szNot.c_str());
		}
		else
			s_w.fAskAt = fNow;
	}
	if (s_w.fAskAt > 0)
		show.szAsk = szNot;
	if (s_w.bLobby && s_w.fGoAt > 0)
		show.nGo = CLAMP((int)(kCountdown - (fNow - s_w.fGoAt)) + 1, 1, (int)kCountdown);
	static float s_fTold = 0;
	bool bNew = !(show.rows == s_show.rows) || show.bLobby != s_show.bLobby || show.nGo != s_show.nGo;
	s_show = show;
	if (bNew || fabsf(CoopSeconds() - s_fTold) > 1.0f)
	{
		s_fTold = CoopSeconds();
		TellWait(true);
	}
	if (szGo)
	{
		s_gone = ids;
		for (int j = 1; j < COOP_MAX_PLAYERS; j++)
			if (CoopNetComing(j, szName))
				s_gone.push_back(CoopNetSlotId(j));
		s_nOwed = max(0, nNoLink - (int)ids.size());
		s_fOwedTill = CoopSeconds() + kWaitMost;
		WaitEnd(szGo);
	}
}

void CCoopManager::DrawNetWait()
{
	if (!CoopNetWaiting())
		return;
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	int W = pRenderer->GetWidth(), H = pRenderer->GetHeight();
	pRenderer->Set2DMode(1, W, H);
	pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
	const bool bLobby = s_show.bLobby, bHost = !CoopNetClient();
	const int nMe = bHost ? 0 : NumOf(0) - 1;
	MenuRect(0, 0, 800, 600, 0, 0, 0, bLobby ? 0.8f : 0.7f);
	MenuText(100, 100, 600, 36, bLobby ? "CO-OP LOBBY" : "WAITING FOR OTHERS TO JOIN", 24, 1, 1, 1, 1, 1);
	MenuRect(180, 142, 440, 2, 0.4f, 0.8f, 0.6f, 0.9f);
	// Four places. Who has no number yet takes the next free line.
	int nLine[4] = { -1, -1, -1, -1 };
	size_t i;
	for (i = 0; i < s_show.rows.size(); i++)
		if (s_show.rows[i].nNum < 4)
			nLine[s_show.rows[i].nNum] = (int)i;
	for (i = 0; i < s_show.rows.size(); i++)
		if (s_show.rows[i].nNum >= 4)
			for (int f = 0; f < 4; f++)
				if (nLine[f] < 0)
				{
					nLine[f] = (int)i;
					break;
				}
	bool bAll = true, bMeReady = false;
	int nIn = 0;
	for (int n = 0; n < 4; n++)
	{
		float y = 160.0f + 46.0f * n;
		const float *c = CoopPlayerColor(n);
		char szNum[8];
		_snprintf(szNum, sizeof(szNum), "P%d", n + 1);
		MenuRect(180, y, 440, 40, 0.05f, 0.12f, 0.09f, nLine[n] < 0 ? 0.4f : 0.85f);
		if (nLine[n] < 0)
		{
			MenuText(190, y, 420, 40, bLobby ? "open place" : "", 13, 0.5f, 0.5f, 0.5f, 1, 1);
			continue;
		}
		const SWaitRow &row = s_show.rows[nLine[n]];
		bool bNumbered = row.nNum < 4;
		MenuRect(180, y, 6, 40, c[0], c[1], c[2], bNumbered ? 1.0f : 0.3f);
		if (bNumbered)
			MenuText(196, y, 40, 40, szNum, 17, c[0], c[1], c[2], 1, 0);
		char szName[64];
		_snprintf(szName, sizeof(szName), "%s%s", row.szName.c_str(), n == nMe && bNumbered ? "  (you)" : "");
		szName[sizeof(szName) - 1] = 0;
		MenuText(244, y, 230, 40, szName, strlen(szName) > 22 ? 12.0f : 15.0f, 1, 1, 1, 1, 0);
		const char *szState = row.nState == eRowHost ? "HOST" : row.nState == eRowReady ? "READY" : row.nState == eRowNotReady ? "NOT READY" : row.nState == eRowIn ? "IN THE GAME" : "LOADING ...";
		bool bGreen = row.nState == eRowHost || row.nState == eRowReady || row.nState == eRowIn;
		MenuText(474, y, 136, 40, szState, 14, bGreen ? 0.4f : 1.0f, bGreen ? 1.0f : 0.8f, bGreen ? 0.5f : 0.3f, 1, 1);
		nIn++;
		bAll = bAll && bGreen;
		if (n == nMe && bNumbered && row.nState == eRowReady)
			bMeReady = true;
	}
	char sz[160];
	if (s_show.nGo > 0)
	{
		_snprintf(sz, sizeof(sz), "STARTING IN %d", s_show.nGo);
		MenuText(100, 356, 600, 44, sz, 28, 1, 1, 1, 1, 1);
	}
	else
	{
		if (!bLobby)
		{
			if (bHost)
				_snprintf(sz, sizeof(sz), "START or ENTER: go on without them (%d s)", s_show.nLeft);
			else
				_snprintf(sz, sizeof(sz), "The game goes on when everybody is in");
		}
		else if (!bHost)
			_snprintf(sz, sizeof(sz), bMeReady ? "Ready. The host starts the game.  (START or ENTER: not ready)" : "Press START or ENTER when you are ready");
		else if (!s_show.szAsk.empty())
			_snprintf(sz, sizeof(sz), "%s. Press START or ENTER again to start without them", s_show.szAsk.c_str());
		else
			_snprintf(sz, sizeof(sz), nIn < 2 ? "START or ENTER: start the game alone" : bAll ? "Everybody is ready. START or ENTER: start the game" : "START or ENTER: start the game");
		sz[sizeof(sz) - 1] = 0;
		bool bAsk = bHost && !s_show.szAsk.empty();
		MenuText(60, 360, 680, 26, sz, 16, 1.0f, bAsk ? 0.8f : 1.0f, bAsk ? 0.3f : 1.0f, 1, 1);
		if (bLobby && bHost)
		{
			static string s_szAddr;
			static bool s_bAsked = false;
			if (!s_bAsked)
				s_szAddr = CoopNetAddresses();
			s_bAsked = true;
			if (CoopNetOddPort())
				MenuText(60, 380, 680, 18, "Another game on this PC uses the usual port, so others may not find this one. Close it and host again.", 12, 1.0f, 0.8f, 0.3f, 1, 1);
			_snprintf(sz, sizeof(sz), "Others join with ONLINE CO-OP > JOIN and your address: %s", s_szAddr.empty() ? "no network found" : s_szAddr.c_str());
			sz[sizeof(sz) - 1] = 0;
			MenuText(60, 396, 680, 20, sz, 12, 0.8f, 0.8f, 0.8f, 1, 1);
		}
	}
	MenuText(60, 420, 680, 18, "ESC or START held: menu", 11, 0.6f, 0.6f, 0.6f, 1, 1);
	pRenderer->Set2DMode(0, 0, 0);
}

#endif // FC_LOCAL_COOP
