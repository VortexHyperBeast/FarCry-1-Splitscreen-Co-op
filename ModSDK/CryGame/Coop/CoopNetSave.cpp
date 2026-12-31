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
// not think, cutscenes stand still.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopInput.h"
#include "CoopOnline.h"
#include "CoopNetSave.h"
#include "Game.h"
#include "XServer.h"
#include "XClient.h"
#include <IInput.h>
#include <IMovieSystem.h>
#include <IRenderer.h>
#include <windows.h>
#include <stdio.h>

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
static struct SWait
{
	bool   bFor[COOP_MAX_PLAYERS];
	bool   bOn;            // the game stands
	bool   bAsked;         // somebody was sent off
	float  fStart;
	string szAI;
	bool   bCut;
	string szNames;
	int    nLeft;
	SWait() { memset(bFor, 0, sizeof(bFor)); bOn = bAsked = bCut = false; fStart = 0; nLeft = 0; }
} s_w;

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

bool CoopNetWaiting() { return s_w.bOn; }

static void WaitEnd(const char *szWhy)
{
	CXGame *pGame = CoopNetGame();
	if (s_w.bOn)
	{
		CoopTrack("online: the game goes on after %.1f s: %s", CoopSeconds() - s_w.fStart, szWhy);
		ICVar *pAI = WaitVar("ai_systemupdate");
		if (pAI)
			pAI->Set(s_w.szAI.c_str());
		if (pGame->GetSystem()->GetIMovieSystem())
			pGame->GetSystem()->GetIMovieSystem()->Resume();
		if (pGame->m_pIActionMapManager && !CutsceneUp())
		{
			pGame->m_pIActionMapManager->SetActionMap("default");
			// (at the wheel or a vehicle's gun since the load: its keys, as VC.AddUserT sets them)
			if (g_pCoop)
				g_pCoop->RunScript("local p = _localplayer; local v = nil; if (type(p) == \"table\") then v = p.theVehicle; end;"
					" if (type(v) == \"table\" and not v.CanShoot and ((type(v.driverT) == \"table\" and v.driverT.entity == p)"
					" or (type(v.gunnerT) == \"table\" and v.gunnerT.entity == p))) then Input:SetActionMap(\"vehicle\"); end");
		}
	}
	s_w = SWait();
}

void CoopNetWaitFrame()
{
	CXGame *pGame = CoopNetGame();
	if (!s_w.bAsked || !pGame || !g_pCoop)
		return;
	if (!CoopNetHosting())
	{
		WaitEnd("the online game ended");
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
			s_w.bAsked = true;
		}
		return;
	}
	s_w.nLeft = 0;
	s_w.szNames = "";
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		string szName;
		if (!s_w.bFor[i] || !CoopNetMissing(i, szName))
			continue;
		char sz[96];
		_snprintf(sz, sizeof(sz), "%sP%d %s", s_w.nLeft ? ", " : "", i + 1, szName.c_str());
		sz[sizeof(sz) - 1] = 0;
		s_w.szNames += sz;
		s_w.nLeft++;
	}
	if (s_w.nLeft == 0)
	{
		WaitEnd("everybody is there");
		return;
	}
	ICVar *pAI = WaitVar("ai_systemupdate");
	IMovieSystem *pMovie = pGame->GetSystem()->GetIMovieSystem();
	if (!s_w.bOn)
	{
		s_w.bOn = true;
		s_w.fStart = CoopSeconds();
		s_w.szAI = pAI ? pAI->GetString() : "1";
		if (pMovie)
			pMovie->Pause();
		CoopTrack("online: the game waits for %s", s_w.szNames.c_str());
	}
	// (a cutscene that begins or ends sets these too)
	if (pAI && pAI->GetIVal())
		pAI->Set(0);
	if (pGame->m_pIActionMapManager)
		pGame->m_pIActionMapManager->SetActionMap("player_dead");
	if (CoopSeconds() - s_w.fStart > kWaitMost)
	{
		WaitEnd("somebody is still missing, they can come in later");
		return;
	}
	if (pGame->m_bMenuOverlay || g_pCoop->IsMenuOpen())
		return;
	IInput *pInput = pGame->GetSystem()->GetIInput();
	bool bGo = pInput && !pGame->GetSystem()->GetIConsole()->IsOpened() && pInput->KeyPressed(XKEY_RETURN);
	for (int k = 0; k < COOP_MAX_PADS; k++)
		bGo = bGo || (g_pCoop->GetInput().GetPad(k).connected && g_pCoop->GetInput().GetPad(k).Pressed(COOP_PAD_START));
	if (bGo && CoopSeconds() - s_w.fStart > 1.0f)
		WaitEnd("player 1 does not want to wait");
}

void CCoopManager::DrawNetWait()
{
	if (!s_w.bOn)
		return;
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	int W = pRenderer->GetWidth(), H = pRenderer->GetHeight();
	SCoopRect rc;
	rc.x = rc.y = 0;
	rc.w = W;
	rc.h = H;
	float fUnit = (float)H / 600.0f;
	pRenderer->Set2DMode(1, W, H);
	pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
	MenuRect(150, 250, 500, 70, 0, 0, 0, 0.6f);
	pRenderer->Set2DMode(0, 0, 0);
	float fMain[4] = { 1, 1, 1, 1 }, fSmall[4] = { 0.8f, 0.8f, 0.8f, 1 };
	CoopLabel(rc, W * 0.5f, 262.0f * fUnit, 16.0f, fMain, true, "Waiting for %s", s_w.szNames.c_str());
	CoopLabel(rc, W * 0.5f, 292.0f * fUnit, 11.0f, fSmall, true, "START or ENTER: go on without them (%d s)", max(0, (int)(kWaitMost - (CoopSeconds() - s_w.fStart)) + 1));
}

#endif // FC_LOCAL_COOP
