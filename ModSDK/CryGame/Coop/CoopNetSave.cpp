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

#include "CoopManager.h"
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
	SWait() { memset(bFor, 0, sizeof(bFor)); bOn = bAsked = bLobby = false; fStart = 0; nLeft = 0; }
};
static SWait s_w;

// What is on the screen (the host fills it, a joined PC is sent it).
struct SWaitShow
{
	std::vector<string> lines;
	bool  bLobby;
	int   nLeft;           // seconds, -1 = no end
	SWaitShow() : bLobby(false), nLeft(-1) {}
};
static SWaitShow s_show;
static bool  s_bHeld = false;        // joined PC: the host's game stands
static float s_fHeldAt = 0;

// Connections the host did not want to wait for.
static std::vector<unsigned int> s_gone;
static int   s_nOwed = 0;            // ... and players sent off who have none yet
static float s_fOwedTill = 0;
static ICVar *coop_online_lobby = 0;

static ICVar *WaitVar(const char *szName)
{
	return CoopNetGame()->GetSystem()->GetIConsole()->GetCVar(szName);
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

// The keys as the game had them: at the wheel or a vehicle's gun the vehicle's (VC.AddUserT).
static void KeysBack()
{
	CXGame *pGame = CoopNetGame();
	if (!pGame->m_pIActionMapManager || !pGame->m_pClient || CutsceneUp())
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
		stm.Write((unsigned char)s_show.lines.size());
		for (size_t i = 0; i < s_show.lines.size(); i++)
			stm.Write(s_show.lines[i]);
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
		TellWait(false);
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
		unsigned char n = 0;
		if (!stm.Read(show.bLobby) || !stm.Read(nLeft) || !stm.Read(n))
			return;
		show.nLeft = nLeft;
		for (int i = 0; i < n && i < 8; i++)
		{
			string sz;
			if (!stm.Read(sz))
				return;
			show.lines.push_back(sz);
		}
	}
	s_show = show;
	s_fHeldAt = CoopSeconds();
	if (bOn == s_bHeld)
		return;
	s_bHeld = bOn;
	CoopTrack(bOn ? "online: the host's game waits" : "online: the host's game goes on");
	if (!bOn)
	{
		CoopNetFreeze(false);
		KeysBack();
	}
}

static void HeldFrame()
{
	CXGame *pGame = CoopNetGame();
	if (!s_bHeld)
		return;
	// (told again every second: silence means the host is gone or loads)
	if (!CoopNetClient() || !pGame->m_pClient || !pGame->m_pClient->IsConnected() || fabsf(CoopSeconds() - s_fHeldAt) > 5.0f)
	{
		s_bHeld = false;
		s_show = SWaitShow();
		CoopNetFreeze(false);
		KeysBack();
		CoopTrack("online: nothing more about the host's wait, it is over here");
		return;
	}
	if (pGame->m_pIActionMapManager)
		pGame->m_pIActionMapManager->SetActionMap("player_dead");
	CoopNetFreeze(true);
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
		return;
	}
	// Who is missing: sent off by a load ...
	std::vector<string> names;
	string szName;
	char sz[128];
	bool bCounted[COOP_MAX_PLAYERS] = { false };
	int nNoLink = 0;
	// (no bodies are made while a cutscene shows: there, having the level is enough)
	bool bCut = CutsceneUp();
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (s_w.bFor[i] && CoopNetMissing(i, szName) && !(bCut && CoopNetSlot(i)))
		{
			_snprintf(sz, sizeof(sz), "P%d  %.40s: loading ...", i + 1, szName.c_str());
			sz[sizeof(sz) - 1] = 0;
			names.push_back(sz);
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
		_snprintf(sz, sizeof(sz), "%.40s is joining ...", theirs[k].empty() ? "A player" : theirs[k].c_str());
		sz[sizeof(sz) - 1] = 0;
		names.push_back(sz);
	}
	for (int j = 1; j < COOP_MAX_PLAYERS; j++)
		if (!bCounted[j] && !(bCut && CoopNetSlot(j)) && CoopNetComing(j, szName) && CoopNetRosterMaySpawn(j))
		{
			unsigned int id = CoopNetSlotId(j);
			if (std::find(s_gone.begin(), s_gone.end(), id) != s_gone.end())
				continue;
			_snprintf(sz, sizeof(sz), "P%d  %.40s is joining ...", j + 1, szName.c_str());
			sz[sizeof(sz) - 1] = 0;
			names.push_back(sz);
			bCounted[j] = true;
		}
	s_w.nLeft = (int)names.size();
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
		if (pMovie)
			pMovie->Pause();
		CoopTrack("online: the game waits: %s%s", s_w.bLobby ? "till the host starts it; " : "", names.empty() ? "nobody is loading" : names[0].c_str());
	}
	// (a cutscene that begins or ends sets these too)
	if (pAI && pAI->GetIVal())
		pAI->Set(0);
	if (pGame->m_pIActionMapManager)
		pGame->m_pIActionMapManager->SetActionMap("player_dead");
	CoopNetFreeze(true);
	float fFor = CoopSeconds() - s_w.fStart;
	// The screen: who is in first.
	SWaitShow show;
	show.bLobby = s_w.bLobby;
	show.nLeft = s_w.bLobby ? -1 : max(0, (int)(kWaitMost - fFor) + 1);
	for (int m = 0; m < COOP_MAX_PLAYERS; m++)
		if (g_pCoop->GetSlot(m).bActive && !bCounted[m] && (m == 0 || !g_pCoop->GetSlot(m).bRemote || CoopNetIsIn(m) || (bCut && CoopNetSlot(m))))
		{
			szName = "";
			CoopNetMissing(m, szName);
			_snprintf(sz, sizeof(sz), "P%d  %.40s: ready", m + 1, m == 0 ? "Host" : szName.empty() ? "Player" : szName.c_str());
			sz[sizeof(sz) - 1] = 0;
			show.lines.push_back(sz);
		}
	for (k = 0; k < names.size() && show.lines.size() < 6; k++)
		show.lines.push_back(names[k]);
	static float s_fTold = 0;
	bool bNew = show.lines != s_show.lines || show.bLobby != s_show.bLobby;
	s_show = show;
	if (bNew || fabsf(CoopSeconds() - s_fTold) > 1.0f)
	{
		s_fTold = CoopSeconds();
		TellWait(true);
	}
	const char *szGo = 0;
	if (!s_w.bLobby && fFor > kWaitMost)
		szGo = "somebody is still missing, they can come in later";
	else if (!pGame->m_bMenuOverlay && !g_pCoop->IsMenuOpen() && fFor > 1.0f)
	{
		IInput *pInput = pGame->GetSystem()->GetIInput();
		bool bGo = pInput && !pGame->GetSystem()->GetIConsole()->IsOpened() && pInput->KeyPressed(XKEY_RETURN);
		// (a controller nobody has yet: its START brings in another player)
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
		{
			const SCoopPlayer &p = g_pCoop->GetSlot(j);
			if (p.bActive && p.nPad >= 0 && g_pCoop->GetInput().GetPad(p.nPad).connected && g_pCoop->GetInput().GetPad(p.nPad).Pressed(COOP_PAD_START))
				bGo = true;
		}
		if (bGo)
			szGo = s_w.bLobby ? "the host starts it" : "the host does not want to wait";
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
	MenuRect(0, 0, 800, 600, 0, 0, 0, 0.7f);
	MenuRect(200, 170, 400, 2, 0.4f, 0.8f, 0.6f, 0.9f);
	MenuText(100, 130, 600, 36, "WAITING FOR OTHERS TO JOIN", 22, 1, 1, 1, 1, 1);
	float y = 190;
	for (size_t i = 0; i < s_show.lines.size(); i++, y += 28)
	{
		bool bIn = strstr(s_show.lines[i].c_str(), ": ready") != 0;
		MenuText(100, y, 600, 26, s_show.lines[i].c_str(), 15, bIn ? 0.6f : 1.0f, 1.0f, bIn ? 0.7f : 1.0f, 1, 1);
	}
	char sz[96];
	if (CoopNetClient())
		_snprintf(sz, sizeof(sz), s_show.bLobby ? "The host starts the game" : "The game goes on when everybody is in");
	else if (s_show.bLobby)
		_snprintf(sz, sizeof(sz), "Press START or ENTER to start the game");
	else
		_snprintf(sz, sizeof(sz), "START or ENTER: go on without them (%d s)", s_show.nLeft);
	sz[sizeof(sz) - 1] = 0;
	MenuText(100, y + 24, 600, 26, sz, 14, 0.8f, 0.8f, 0.8f, 1, 1);
	pRenderer->Set2DMode(0, 0, 0);
}

#endif // FC_LOCAL_COOP
