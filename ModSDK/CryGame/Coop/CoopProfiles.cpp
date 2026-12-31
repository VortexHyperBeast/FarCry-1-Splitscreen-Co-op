//////////////////////////////////////////////////////////////////////
// Far Cry co-op: players' names and profiles.
//
// A profile = a name and what belongs to that person: skin, buttons, controller
// picture, look speed, inverted look, rumble. All of them are in coop_profiles.cfg
// next to the game. coop_pN_profile = the name of the one player N uses, empty = none
// ("Player N" and the settings of that place, as before there were profiles).
//
// The settings the mod works with stay the coop_pN_... ones. Picking a profile copies
// it there; whatever changes them later (any screen, a file) goes into the profile
// (UpdateProfiles). So nothing else has to know about profiles, and they are apart
// from the game's own player profiles and from the saves.
//
// Names: NameOf / PlayerName / TagName, by slot. Online a joined PC tells its names
// (with the join, later on eNetName), the host tells everybody the four that are shown.
// A name from another PC is cleaned before anything else sees it.
//
// Tester: cvar.coop_p2_profile=Bob (a new name makes a new profile); coop_selftest=profiles,
// =results (the names on the level results).
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopOnline.h"
#include "CoopNetCouch.h"
#include "CoopProfiles.h"
#include "Game.h"
#include <IRenderer.h>
#include <IInput.h>
#include <Stream.h>
#include <windows.h>
#include <sys/types.h>
#include <sys/stat.h>

void CoopTrack(const char *szFormat, ...);

static const int kNameMax = 16, kShownMax = 24;
static const int kProfilesMax = 24;

//////////////////////////////////////////////////////////////////////
// Names.
//////////////////////////////////////////////////////////////////////
static bool NameChar(char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '!';
}

string CoopCleanName(const char *szName, bool bShown)
{
	string sz;
	int nMax = bShown ? kShownMax : kNameMax;
	bool bAny = false;
	for (int n = 0; szName && szName[n] && n < 256 && (int)sz.size() < nMax; n++)
	{
		char c = szName[n];
		if (c == ' ' ? (!sz.empty() && sz[sz.size() - 1] != ' ') : (NameChar(c) || (bShown && (c == '(' || c == ')'))))
			sz += c;
		bAny = bAny || (c != ' ' && c != '-' && c != '_' && c != '.' && c != '!' && NameChar(c));
	}
	while (!sz.empty() && sz[sz.size() - 1] == ' ')
		sz = sz.substr(0, sz.size() - 1);
	return bAny ? sz : string("");
}

string CoopNameFromNet(const char *szName)
{
	string sz = CoopCleanName(szName);
	return stricmp(sz.c_str(), "Jack Carver") == 0 || stricmp(sz.c_str(), "UnnamedPlayer") == 0 ? string("") : sz;
}

string CoopNetMyName(int c)
{
	char szVar[32];
	_snprintf(szVar, sizeof(szVar), "coop_p%d_profile", c + 1);
	ICVar *pVar = CoopNetGame()->GetSystem()->GetIConsole()->GetCVar(szVar);
	string sz = CoopCleanName(pVar ? pVar->GetString() : "");
	// (no profile: the name set in the game's own multiplayer options, if there is one)
	if (sz.empty() && c == 0 && CoopNetGame()->p_name)
		sz = CoopNameFromNet(CoopNetGame()->p_name->GetString());
	return sz;
}

// Host: what it told. Guest: what the host said, by the host's slots; what it was told of ours.
static string s_szTold[COOP_MAX_PLAYERS], s_szHost[COOP_MAX_PLAYERS], s_szSent[COOP_MAX_PLAYERS];
static bool   s_bTell = true, s_bSent[COOP_MAX_PLAYERS] = { false, false, false, false };

string CCoopManager::ProfileOf(int nSlot) const
{
	return nSlot >= 0 && nSlot < COOP_MAX_PLAYERS && coop_profile[nSlot] ? CoopCleanName(coop_profile[nSlot]->GetString()) : string("");
}

// Not on a joined PC. Two of the same name can be told apart.
void CCoopManager::NameTable(string *pOut) const
{
	string szBase[COOP_MAX_PLAYERS];
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (m_players[i].bRemote)
			CoopNetWho(i, 0, &szBase[i], 0);
		else
			szBase[i] = ProfileOf(i);
		pOut[i] = szBase[i];
		for (int j = 0; j < i; j++)
			if (m_players[j].bActive && !szBase[i].empty() && stricmp(szBase[j].c_str(), szBase[i].c_str()) == 0)
			{
				char sz[40];
				_snprintf(sz, sizeof(sz), "%s (P%d)", szBase[i].c_str(), i + 1);
				pOut[i] = sz;
				break;
			}
	}
}

string CCoopManager::NameOf(int nSlot) const
{
	if (nSlot < 0 || nSlot >= COOP_MAX_PLAYERS)
		return "";
	if (m_bGuest)
	{
		int h = NetSlot(nSlot);
		if (h >= 0 && h < COOP_MAX_PLAYERS && !s_szHost[h].empty())
			return s_szHost[h];
		int c = nSlot == 0 ? 0 : CoopNetCouchOf(nSlot);
		return nSlot == 0 || c > 0 ? ProfileOf(c) : string("");
	}
	string sz[COOP_MAX_PLAYERS];
	NameTable(sz);
	return sz[nSlot];
}

string CCoopManager::PlayerName(int nSlot, bool bMid) const
{
	string szName = NameOf(nSlot);
	if (!szName.empty())
		return szName;
	char sz[16];
	_snprintf(sz, sizeof(sz), "%slayer %d", bMid ? "p" : "P", NumOf(nSlot));
	return sz;
}

string CCoopManager::TagName(int nSlot) const
{
	string szName = NameOf(nSlot);
	if (!szName.empty())
		return szName;
	char sz[16];
	_snprintf(sz, sizeof(sz), "P%d", NumOf(nSlot));
	return sz;
}

// Every frame of a co-op game, with UpdateSkins.
void CCoopManager::UpdateNames()
{
	if (m_bGuest)
	{
		for (int c = 0; c < COOP_MAX_PLAYERS; c++)
		{
			int l = c == 0 ? 0 : CoopNetCouchSlot(c);
			if (l < 0)
			{
				s_bSent[c] = false;
				continue;
			}
			string sz = CoopNetMyName(c);
			if ((s_bSent[c] && s_szSent[c] == sz) || CoopNetMySlot() < 0)
				continue;
			SCoopNetAs as(l);
			CStream stm;
			stm.Write(sz.c_str());
			if (CoopNetSend(0, eNetName, stm))
			{
				s_bSent[c] = true;
				s_szSent[c] = sz;
			}
		}
		return;
	}
	if (!CoopNetHosting() || CoopNetRemoteCount() == 0)
		return;
	string sz[COOP_MAX_PLAYERS];
	NameTable(sz);
	int i;
	for (i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (!m_players[i].bActive)
			sz[i] = "";
		if (sz[i] != s_szTold[i])
			s_bTell = true;
	}
	if (!s_bTell)
		return;
	CStream stm;
	for (i = 0; i < COOP_MAX_PLAYERS; i++)
		stm.Write(sz[i].c_str());
	if (!CoopNetSend(-1, eNetName, stm))
		return;
	s_bTell = false;
	for (i = 0; i < COOP_MAX_PLAYERS; i++)
		s_szTold[i] = sz[i];
}

static void OnNames(int nFrom, CStream &stm)
{
	string sz[COOP_MAX_PLAYERS];
	if (CoopNetHosting())
	{
		if (nFrom < 1 || !stm.Read(sz[0]))
			return;
		string szName = CoopNameFromNet(sz[0].c_str());
		CoopTrack("online: P%d is called '%s'", nFrom + 1, szName.c_str());
		CoopNetSetName(nFrom, szName.c_str());
		return;
	}
	int i;
	for (i = 0; i < COOP_MAX_PLAYERS; i++)
		if (!stm.Read(sz[i]))
			return;
	for (i = 0; i < COOP_MAX_PLAYERS; i++)
		s_szHost[i] = CoopCleanName(sz[i].c_str(), true);
	CoopTrack("online: names of the players: '%s' '%s' '%s' '%s'", s_szHost[0].c_str(), s_szHost[1].c_str(), s_szHost[2].c_str(), s_szHost[3].c_str());
}

static void OnNamesJoined(int nSlot)
{
	s_bTell = true;
}

void CoopNamesNetInit()
{
	CoopNetHandle(eNetName, OnNames);
	CoopNetOnJoined(OnNamesJoined);
}

void CoopNamesGuestReset()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		s_szHost[i] = "";
		s_bSent[i] = false;
	}
}

//////////////////////////////////////////////////////////////////////
// The profiles and their file.
//////////////////////////////////////////////////////////////////////
static std::vector<SCoopProfile> s_prof;
static string s_szIs[COOP_MAX_PLAYERS];      // the profile whose settings are in coop_pN_... now
static bool   s_bRead = false;
static bool   s_bNoWrite = false;            // the file is there but cannot be read: left alone

static const char *ProfilesFile()
{
	static const string s_sz = CoopFileName("coop_profiles", ".cfg");
	return s_sz.c_str();
}

static int FindProfile(const std::vector<SCoopProfile> &list, const char *szName)
{
	for (size_t i = 0; szName && szName[0] && i < list.size(); i++)
		if (stricmp(list[i].szName.c_str(), szName) == 0)
			return (int)i;
	return -1;
}

static bool Same(const SCoopProfile &a, const SCoopProfile &b)
{
	return a.szModel == b.szModel && a.szBinds == b.szBinds && a.nLook == b.nLook && a.nInvert == b.nInvert && a.nRumble == b.nRumble && a.nPadType == b.nPadType;
}

// false: the file is there, but cannot be read.
static bool ReadProfiles(std::vector<SCoopProfile> &list)
{
	list.clear();
	struct _stat st;
	if (_stat(ProfilesFile(), &st) != 0)
		return true;
	FILE *f = fopen(ProfilesFile(), "rt");
	if (!f)
		return false;
	char szLine[512];
	bool bIn = false;
	while (fgets(szLine, sizeof(szLine), f))
	{
		size_t n = strlen(szLine);
		while (n && (unsigned char)szLine[n - 1] <= ' ')
			szLine[--n] = 0;
		if (szLine[0] == '[')
		{
			char *pEnd = strrchr(szLine, ']');
			if (pEnd)
				*pEnd = 0;
			SCoopProfile p;
			p.szName = CoopCleanName(szLine + 1);
			bIn = !p.szName.empty() && FindProfile(list, p.szName.c_str()) < 0 && (int)list.size() < kProfilesMax;
			if (bIn)
				list.push_back(p);
			continue;
		}
		char *pEq = strchr(szLine, '=');
		if (!bIn || !pEq)
			continue;
		*pEq = 0;
		const char *szVal = pEq + 1;
		SCoopProfile &p = list.back();
		if (strcmp(szLine, "skin") == 0)          p.szModel = string(szVal).substr(0, 200);
		else if (strcmp(szLine, "buttons") == 0)  p.szBinds = string(szVal).substr(0, 159);
		else if (strcmp(szLine, "pad") == 0)      p.nPadType = CLAMP(atoi(szVal), -1, COOP_PADTYPE_COUNT - 1);
		else if (strcmp(szLine, "look") == 0)     p.nLook = CLAMP(atoi(szVal), 40, 400);
		else if (strcmp(szLine, "invert") == 0)   p.nInvert = atoi(szVal) ? 1 : 0;
		else if (strcmp(szLine, "rumble") == 0)   p.nRumble = atoi(szVal) ? 1 : 0;
	}
	fclose(f);
	return true;
}

static void SaveProfiles()
{
	if (s_bNoWrite)
		return;
	// (into a second file first: a crash or a full disk must not cost anybody their profile)
	string szNew = string(ProfilesFile()) + ".new";
	FILE *f = fopen(szNew.c_str(), "wt");
	if (!f)
	{
		CoopTrack("error: profiles cannot be written to %s", szNew.c_str());
		return;
	}
	fprintf(f, "-- Far Cry co-op player profiles (written by the game: NAMES / PROFILES on the co-op screen)\n");
	for (size_t i = 0; i < s_prof.size(); i++)
	{
		const SCoopProfile &p = s_prof[i];
		fprintf(f, "\n[%s]\nskin=%s\nlook=%d\ninvert=%d\nrumble=%d\npad=%d\nbuttons=%s\n", p.szName.c_str(), p.szModel.c_str(), p.nLook, p.nInvert, p.nRumble, p.nPadType, p.szBinds.c_str());
	}
	bool bOk = !ferror(f);
	bOk = fclose(f) == 0 && bOk;
	if (!bOk || !MoveFileExA(szNew.c_str(), ProfilesFile(), MOVEFILE_REPLACE_EXISTING))
		CoopTrack("error: profiles could not be saved (%d)", (int)GetLastError());
}

SCoopProfile CCoopManager::ProfileNow(int i) const
{
	SCoopProfile p;
	p.szName = ProfileOf(i);
	p.szModel = coop_model[i] && coop_model[i]->GetString() ? coop_model[i]->GetString() : "";
	p.szBinds = coop_binds[i] && coop_binds[i]->GetString() ? coop_binds[i]->GetString() : "";
	p.nLook = coop_look[i] ? coop_look[i]->GetIVal() : 160;
	p.nInvert = coop_invert[i] && coop_invert[i]->GetIVal() ? 1 : 0;
	p.nRumble = coop_rumble[i] && !coop_rumble[i]->GetIVal() ? 0 : 1;
	p.nPadType = coop_padtype[i] ? coop_padtype[i]->GetIVal() : -1;
	return p;
}

// A profile's settings become player i's, also on an open co-op screen.
void CCoopManager::ProfileApply(int i, const SCoopProfile &p)
{
	size_t n = p.szModel.size();
	bool bModel = FindSkin(p.szModel.c_str()) >= 0 || (n > 4 && stricmp(p.szModel.c_str() + n - 4, ".cgf") == 0);
	if (coop_model[i])
		coop_model[i]->Set(bModel ? p.szModel.c_str() : CoopDefaultSkin(i));
	if (coop_binds[i])
	{
		unsigned int nBinds[COOP_ACT_COUNT];
		char szBinds[160];
		CoopParseBinds(p.szBinds.c_str(), nBinds);      // (what does not work = the defaults)
		CoopFormatBinds(nBinds, szBinds, sizeof(szBinds));
		coop_binds[i]->Set(szBinds);
	}
	if (coop_look[i])    coop_look[i]->Set(p.nLook);
	if (coop_invert[i])  coop_invert[i]->Set(p.nInvert);
	if (coop_rumble[i])  coop_rumble[i]->Set(p.nRumble);
	if (coop_padtype[i]) coop_padtype[i]->Set(p.nPadType);
	if (m_bMenuOpen)
		MenuReload(i);
}

// Every frame, right after the settings file was looked at.
void CCoopManager::UpdateProfiles()
{
	static float s_fNext = 0;
	float fNow = CoopSeconds();
	if (s_bRead && fNow < s_fNext && s_fNext - fNow < 2.0f)
		return;
	s_fNext = fNow + 0.25f;
	bool bSave = false, bSettings = false;
	int i, j;
	if (!s_bRead)
	{
		s_bRead = true;
		s_bNoWrite = !ReadProfiles(s_prof);
		if (s_bNoWrite)
			CoopTrack("error: %s cannot be read: profiles are not saved in this run", ProfilesFile());
		// Both files hold the settings in use. They only differ when somebody edited or
		// copied one of them: the newer one counts.
		struct _stat stP, stS;
		bool bFile = _stat(ProfilesFile(), &stP) == 0 && (_stat(CoopFileName("coop_settings", ".cfg"), &stS) != 0 || stP.st_mtime > stS.st_mtime);
		for (i = 0; i < COOP_MAX_PLAYERS; i++)
			s_szIs[i] = bFile ? string("") : (FindProfile(s_prof, ProfileOf(i).c_str()) >= 0 ? ProfileOf(i) : string(""));
		CoopTrack("profiles: %d read, in use: '%s' '%s' '%s' '%s'%s", (int)s_prof.size(), ProfileOf(0).c_str(), ProfileOf(1).c_str(), ProfileOf(2).c_str(), ProfileOf(3).c_str(),
			bFile ? " (their file is the newer one)" : "");
	}
	for (i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (!coop_profile[i])
			continue;
		string szWant = ProfileOf(i);
		if (szWant != (coop_profile[i]->GetString() ? coop_profile[i]->GetString() : ""))
			coop_profile[i]->Set(szWant.c_str());
		if (szWant.empty())
		{
			s_szIs[i] = "";
			continue;
		}
		int n = FindProfile(s_prof, szWant.c_str());
		if (stricmp(szWant.c_str(), s_szIs[i].c_str()) != 0 || n < 0)
		{
			// Another one than before (picked, or out of the settings file). It belongs
			// to one player of this PC at a time.
			for (j = 0; j < COOP_MAX_PLAYERS; j++)
				if (j != i && stricmp(ProfileOf(j).c_str(), szWant.c_str()) == 0)
				{
					coop_profile[j]->Set("");
					s_szIs[j] = "";
					CoopTrack("profile %s: now player %d's, player %d has none", szWant.c_str(), i + 1, j + 1);
				}
			if (n < 0 && (int)s_prof.size() >= kProfilesMax)
			{
				CoopTrack("profile %s: not made, there are %d already", szWant.c_str(), kProfilesMax);
				coop_profile[i]->Set("");
				continue;
			}
			if (n < 0)
			{
				s_prof.push_back(ProfileNow(i));
				bSave = true;
			}
			else
			{
				szWant = s_prof[n].szName;      // (as it was written there)
				coop_profile[i]->Set(szWant.c_str());
				ProfileApply(i, s_prof[n]);
			}
			s_szIs[i] = szWant;
			bSettings = true;
			CoopTrack("profile %s: %s, player %d", szWant.c_str(), n < 0 ? "new" : "in use", i + 1);
			continue;
		}
		SCoopProfile now = ProfileNow(i);
		if (!Same(now, s_prof[n]))
		{
			now.szName = s_prof[n].szName;
			s_prof[n] = now;
			bSave = true;
		}
	}
	if (bSave)
		SaveProfiles();
	if (bSettings)
		SaveCoopSettings();
}

//////////////////////////////////////////////////////////////////////
// The page: one box for each player of this PC, all at the same time. A list, and
// a keyboard for the name (controller, mouse or the real one).
//////////////////////////////////////////////////////////////////////
enum { BOX_LIST = 0, BOX_NEW, BOX_RENAME, BOX_DELETE };
enum { PR_USE = 0, PR_RENAME, PR_DELETE, PR_CASE, PR_SPACE, PR_DEL, PR_OK, PR_CANCEL, PR_YES, PR_NO };
static const char s_szKeys[41] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.!";
static const int kRows = 5;

static struct SProfBox
{
	int    nMode, nSel, nTop, cx, cy;
	bool   bUpper;
	string szText, szTarget, szMsg;
	float  fMsg;
	SProfBox() : nMode(BOX_LIST), nSel(0), nTop(0), cx(0), cy(0), bUpper(true), fMsg(0) {}
} s_box[COOP_MAX_PLAYERS];
static struct SPadDir { int dx, dy; float fNext; bool bWait; } s_dir[COOP_MAX_PADS];
static int s_nKbBox = -1;                 // clicked last: the real keyboard types there

static bool Typing(int i) { return s_box[i].nMode == BOX_NEW || s_box[i].nMode == BOX_RENAME; }
static int  RowCount() { return (int)s_prof.size() + 2; }      // NO PROFILE, the profiles, + NEW PROFILE

static void Say(int i, const char *sz)
{
	s_box[i].szMsg = sz;
	s_box[i].fMsg = CoopSeconds() + 4.0f;
}

static void ShowRow(int i)
{
	SProfBox &b = s_box[i];
	b.nSel = CLAMP(b.nSel, 0, RowCount() - 1);
	if (b.nTop > b.nSel) b.nTop = b.nSel;
	if (b.nTop < b.nSel - kRows + 1) b.nTop = b.nSel - kRows + 1;
	b.nTop = CLAMP(b.nTop, 0, max(0, RowCount() - kRows));
}

bool CCoopManager::ProfileHere(int i) const
{
	return m_nProfFrom == PAGE_ONLINE ? i == 0 : MenuHas(i) && !MenuRemote(i);
}

bool CCoopManager::ProfileInUse(int i) const
{
	if (ProfileHere(i))
		return true;
	return m_nProfFrom == PAGE_ONLINE && (m_bGuest ? CoopNetCouchSlot(i) > 0 : m_players[i].bActive && !m_players[i].bRemote);
}

int CCoopManager::ProfileSlotOfPad(int nPad) const
{
	int i = m_nProfFrom == PAGE_ONLINE ? 0 : MenuSlotOfPad(nPad);
	return i >= 0 && ProfileHere(i) ? i : -1;
}

void CCoopManager::ProfilesBegin()
{
	UpdateProfiles();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		s_box[i] = SProfBox();
		s_box[i].nSel = FindProfile(s_prof, ProfileOf(i).c_str()) + 1;
		if (s_prof.empty())
			s_box[i].nSel = 1;           // (the first thing to do here)
		ShowRow(i);
	}
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		s_dir[k].dx = s_dir[k].dy = 0;
		s_dir[k].fNext = 0;
		s_dir[k].bWait = true;           // (a stick has to come back to the middle first)
	}
	s_nKbBox = -1;
}

// Player i plays with this profile from now on, "" = with none.
void CCoopManager::ProfileUse(int i, const char *szName)
{
	string szNew = CoopCleanName(szName);
	MenuStore(i);                        // (what was changed on this screen belongs to the one before)
	int nOld = FindProfile(s_prof, s_szIs[i].c_str());
	if (nOld >= 0)
	{
		SCoopProfile now = ProfileNow(i);
		now.szName = s_prof[nOld].szName;
		s_prof[nOld] = now;
	}
	for (int j = 0; j < COOP_MAX_PLAYERS && !szNew.empty(); j++)
		if (j != i && stricmp(ProfileOf(j).c_str(), szNew.c_str()) == 0)
		{
			coop_profile[j]->Set("");
			s_szIs[j] = "";
		}
	if (coop_profile[i])
		coop_profile[i]->Set(szNew.c_str());
	int n = FindProfile(s_prof, szNew.c_str());
	if (n >= 0)
		ProfileApply(i, s_prof[n]);
	else if (!szNew.empty())
		s_prof.push_back(ProfileNow(i));
	s_szIs[i] = szNew;
	SaveProfiles();
	SaveCoopSettings();
	CoopTrack("profile of player %d: %s%s", i + 1, szNew.empty() ? "none" : szNew.c_str(), n < 0 && !szNew.empty() ? " (new)" : "");
}

void CCoopManager::ProfileTyped(int i)
{
	SProfBox &b = s_box[i];
	string szNew = CoopCleanName(b.szText.c_str());
	int nSame = FindProfile(s_prof, szNew.c_str());
	int nThis = b.nMode == BOX_RENAME ? FindProfile(s_prof, b.szTarget.c_str()) : -1;
	if (szNew.empty())
	{
		Say(i, "TYPE A NAME FIRST");
		return;
	}
	if (nSame >= 0 && nSame != nThis)
	{
		Say(i, "THERE IS A PROFILE WITH THAT NAME");
		return;
	}
	if (b.nMode == BOX_NEW)
	{
		if ((int)s_prof.size() >= kProfilesMax)
		{
			Say(i, "NO MORE ROOM: DELETE ONE FIRST");
			return;
		}
		ProfileUse(i, szNew.c_str());
	}
	else if (nThis >= 0)
	{
		string szOld = s_prof[nThis].szName;
		s_prof[nThis].szName = szNew;
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
			if (stricmp(ProfileOf(j).c_str(), szOld.c_str()) == 0)
			{
				coop_profile[j]->Set(szNew.c_str());
				s_szIs[j] = szNew;
			}
		SaveProfiles();
		SaveCoopSettings();
		CoopTrack("profile %s is now called %s", szOld.c_str(), szNew.c_str());
	}
	b.nMode = BOX_LIST;
	b.nSel = FindProfile(s_prof, szNew.c_str()) + 1;
	ShowRow(i);
	Say(i, "SAVED");
}

void CCoopManager::ProfileKey(int i, char c)
{
	SProfBox &b = s_box[i];
	if (!Typing(i))
		return;
	if ((int)b.szText.size() >= kNameMax)
	{
		Say(i, "16 CHARACTERS AT MOST");
		return;
	}
	if (c == ' ' ? b.szText.empty() || b.szText[b.szText.size() - 1] == ' ' : !NameChar(c))
		return;
	b.szText += c;
	b.bUpper = c == ' ';                 // (a capital letter begins each word, the next ones are small)
}

void CCoopManager::ProfilePress(int i, int nWhat)
{
	SProfBox &b = s_box[i];
	bool bNamed = b.nSel >= 1 && b.nSel <= (int)s_prof.size();
	string szSel = bNamed ? s_prof[b.nSel - 1].szName : string("");
	switch (nWhat)
	{
	case PR_USE:
		if (b.nSel == RowCount() - 1)
		{
			if ((int)s_prof.size() >= kProfilesMax)
			{
				Say(i, "NO MORE ROOM: DELETE ONE FIRST");
				break;
			}
			b.nMode = BOX_NEW;
			b.szText = "";
			b.bUpper = true;
			b.cx = b.cy = 0;
			break;
		}
		if (stricmp(szSel.c_str(), ProfileOf(i).c_str()) == 0)
			break;
		for (int j = 0; j < COOP_MAX_PLAYERS && bNamed; j++)
			if (j != i && ProfileInUse(j) && stricmp(ProfileOf(j).c_str(), szSel.c_str()) == 0)
			{
				Say(i, "ANOTHER PLAYER HERE PLAYS WITH IT");
				return;
			}
		ProfileUse(i, szSel.c_str());
		Say(i, bNamed ? "THIS IS YOU NOW" : "NO PROFILE: THE SETTINGS STAY AS THEY ARE");
		break;
	case PR_RENAME:
	case PR_DELETE:
		if (!bNamed)
		{
			Say(i, "PICK A PROFILE FIRST");
			break;
		}
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
			if (j != i && ProfileInUse(j) && stricmp(ProfileOf(j).c_str(), szSel.c_str()) == 0)
			{
				Say(i, "ANOTHER PLAYER HERE PLAYS WITH IT");
				return;
			}
		b.szTarget = szSel;
		b.nMode = nWhat == PR_RENAME ? BOX_RENAME : BOX_DELETE;
		b.szText = szSel;
		b.bUpper = false;
		b.cx = b.cy = 0;
		break;
	case PR_CASE:  b.bUpper = !b.bUpper; break;
	case PR_SPACE: ProfileKey(i, ' '); break;
	case PR_DEL:
		if (!b.szText.empty())
			b.szText = b.szText.substr(0, b.szText.size() - 1);
		if (b.szText.empty())
			b.bUpper = true;
		break;
	case PR_OK:    ProfileTyped(i); break;
	case PR_NO:
	case PR_CANCEL:
		b.nMode = BOX_LIST;
		ShowRow(i);
		break;
	case PR_YES:
	{
		int n = FindProfile(s_prof, b.szTarget.c_str());
		b.nMode = BOX_LIST;
		if (n >= 0)
		{
			for (int j = 0; j < COOP_MAX_PLAYERS; j++)
				if (stricmp(ProfileOf(j).c_str(), b.szTarget.c_str()) == 0)
				{
					coop_profile[j]->Set("");
					s_szIs[j] = "";
				}
			s_prof.erase(s_prof.begin() + n);
			SaveProfiles();
			SaveCoopSettings();
			CoopTrack("profile %s deleted", b.szTarget.c_str());
			Say(i, "DELETED");
		}
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
			ShowRow(j);
		break;
	}
	}
}

void CCoopManager::ProfileMove(int i, int dx, int dy)
{
	SProfBox &b = s_box[i];
	if (Typing(i))
	{
		b.cy = (b.cy + dy + 5) % 5;
		if (b.cy < 4)
			b.cx = (b.cx + dx + 10) % 10;
		else
			b.cx = (b.cx / 2 * 2 + dx * 2 + 10) % 10;       // (the last row's keys are two wide)
	}
	else if (b.nMode == BOX_LIST && dy)
	{
		b.nSel = (b.nSel + dy + RowCount()) % RowCount();
		ShowRow(i);
	}
}

void CCoopManager::ProfileBack()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (ProfileHere(i) && s_box[i].nMode != BOX_LIST)
		{
			Say(i, "OK OR CANCEL FIRST");
			return;
		}
	m_nMenuPage = m_nProfFrom;
}

// The game's key codes are places on an American keyboard: the letter there is asked
// from Windows (Y and Z on a German one, whose - is where the American / is).
static const BYTE s_scan[] = {
	0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32, 0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c,
	0x0b, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0c, 0x34, 0x35, 0x27, 0x33 };
static const int kTypeKeys = sizeof(s_scan) / sizeof(s_scan[0]);
static int TypeKey(int k)
{
	static const int s_rest[] = { XKEY_MINUS, XKEY_PERIOD, XKEY_SLASH, XKEY_SEMICOLON, XKEY_COMMA };
	return k < 26 ? XKEY_A + k : k < 36 ? XKEY_0 + (k - 26) : s_rest[k - 36];
}

// A key went down, or the self-test says so.
static int  s_nTestKey = 0;
static bool s_bTestShift = false;
static bool KeyHit(IInput *pInput, int nKey)
{
	return s_nTestKey ? nKey == s_nTestKey : pInput->KeyPressed(nKey);
}

// Controllers and the keyboard.
void CCoopManager::ProfilesUpdate()
{
	ISystem *pSystem = m_pGame->GetSystem();
	IInput *pInput = pSystem->GetIInput();
	float fNow = CoopSeconds();
	static const int s_nLast[5] = { PR_CASE, PR_SPACE, PR_DEL, PR_OK, PR_CANCEL };
	if (pInput && !pSystem->GetIConsole()->IsOpened())
	{
		int i = s_nKbBox;
		if (i < 0 || !ProfileHere(i) || s_box[i].nMode == BOX_LIST)
			for (i = 0; i < COOP_MAX_PLAYERS; i++)
				if (ProfileHere(i) && s_box[i].nMode != BOX_LIST)
					break;
		if (KeyHit(pInput, XKEY_ESCAPE))
		{
			if (i < COOP_MAX_PLAYERS)
				ProfilePress(i, PR_CANCEL);
			else
			{
				ProfileBack();
				return;
			}
		}
		else if (i < COOP_MAX_PLAYERS && Typing(i))
		{
			bool bShift = s_nTestKey ? s_bTestShift : (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
			for (int k = 0; k < kTypeKeys; k++)
			{
				if (!KeyHit(pInput, TypeKey(k)))
					continue;
				unsigned int vk = MapVirtualKeyA(s_scan[k], 1);
				if (vk >= 'A' && vk <= 'Z')
					ProfileKey(i, (char)(bShift ? vk : vk + 32));
				else if (vk == '1' && bShift)
					ProfileKey(i, '!');
				else if (vk >= '0' && vk <= '9')
					ProfileKey(i, (char)vk);
				else if (vk == 0xbd)
					ProfileKey(i, bShift ? '_' : '-');
				else if (vk == 0xbe)
					ProfileKey(i, '.');
			}
			for (int k = 0; k <= 9; k++)
				if (KeyHit(pInput, XKEY_NUMPAD0 + k))
					ProfileKey(i, (char)('0' + k));
			if (KeyHit(pInput, XKEY_SPACE))
				ProfileKey(i, ' ');
			if (KeyHit(pInput, XKEY_BACKSPACE))
				ProfilePress(i, PR_DEL);
			if (KeyHit(pInput, XKEY_RETURN))
				ProfilePress(i, PR_OK);
		}
	}
	s_nTestKey = 0;
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		const SCoopPadState &pad = m_input.GetPad(k);
		if (!pad.connected)
			continue;
		int i = ProfileSlotOfPad(k);
		if (i < 0)
		{
			if (pad.Pressed(COOP_PAD_B))
			{
				ProfileBack();
				return;
			}
			continue;
		}
		// D-pad or left stick; held, it goes on.
		SPadDir &d = s_dir[k];
		int dx = pad.Held(COOP_PAD_RIGHT) ? 1 : pad.Held(COOP_PAD_LEFT) ? -1 : 0;
		int dy = dx ? 0 : pad.Held(COOP_PAD_DOWN) ? 1 : pad.Held(COOP_PAD_UP) ? -1 : 0;
		if (!dx && !dy)
		{
			if (fabsf(pad.lx) > 0.6f && fabsf(pad.lx) >= fabsf(pad.ly))
				dx = pad.lx > 0 ? 1 : -1;
			else if (fabsf(pad.ly) > 0.6f)
				dy = pad.ly > 0 ? -1 : 1;
		}
		if (!dx && !dy)
			d.bWait = false;
		if (d.bWait)
			dx = dy = 0;
		if (dx != d.dx || dy != d.dy)
		{
			d.dx = dx;
			d.dy = dy;
			d.fNext = fNow + 0.4f;
			if (dx || dy)
				ProfileMove(i, dx, dy);
		}
		else if ((dx || dy) && fNow >= d.fNext)
		{
			d.fNext = fNow + 0.12f;
			ProfileMove(i, dx, dy);
		}
		SProfBox &b = s_box[i];
		if (Typing(i))
		{
			if (pad.Pressed(COOP_PAD_A))
			{
				if (b.cy < 4)
				{
					char c = s_szKeys[b.cy * 10 + b.cx];
					ProfileKey(i, !b.bUpper && c >= 'A' && c <= 'Z' ? (char)(c + 32) : c);
				}
				else
					ProfilePress(i, s_nLast[b.cx / 2]);
			}
			else if (pad.Pressed(COOP_PAD_X))     ProfilePress(i, PR_DEL);
			else if (pad.Pressed(COOP_PAD_Y))     ProfilePress(i, PR_CASE);
			else if (pad.Pressed(COOP_PAD_START)) ProfilePress(i, PR_OK);
			else if (pad.Pressed(COOP_PAD_B))     ProfilePress(i, PR_CANCEL);
		}
		else if (b.nMode == BOX_DELETE)
		{
			if (pad.Pressed(COOP_PAD_A))      ProfilePress(i, PR_YES);
			else if (pad.Pressed(COOP_PAD_B)) ProfilePress(i, PR_NO);
		}
		else if (pad.Pressed(COOP_PAD_A)) ProfilePress(i, PR_USE);
		else if (pad.Pressed(COOP_PAD_Y)) ProfilePress(i, PR_RENAME);
		else if (pad.Pressed(COOP_PAD_X)) ProfilePress(i, PR_DELETE);
		else if (pad.Pressed(COOP_PAD_B) || pad.Pressed(COOP_PAD_START))
		{
			ProfileBack();
			return;
		}
	}
}

//////////////////////////////////////////////////////////////////////
// Where things are in a box (800x600 units).
//////////////////////////////////////////////////////////////////////
static const float kBoxW = 356, kBoxH = 216;

static void BoxAt(int i, bool bOne, float &x, float &y)
{
	x = bOne ? 222.0f : 40.0f + (i & 1) * (kBoxW + 8.0f);
	y = bOne ? 160.0f : 70.0f + ((i & 2) ? kBoxH + 8.0f : 0.0f);
}

static bool Hit(float mx, float my, const float *r) { return mx >= r[0] && mx < r[0] + r[2] && my >= r[1] && my < r[1] + r[3]; }

struct SProfBtn { int nMode, nWhat; float x, y, w, h; const char *szText; };      // nMode: BOX_NEW = also BOX_RENAME
static const SProfBtn s_btn[] =
{
	{ BOX_LIST, PR_USE, 10, 140, 108, 22, "PLAY AS" }, { BOX_LIST, PR_RENAME, 124, 140, 108, 22, "RENAME" }, { BOX_LIST, PR_DELETE, 238, 140, 108, 22, "DELETE" },
	{ BOX_NEW, PR_CASE, 10, 152, 64, 22, "aA" }, { BOX_NEW, PR_SPACE, 78, 152, 64, 22, "SPACE" }, { BOX_NEW, PR_DEL, 146, 152, 64, 22, "DEL" },
	{ BOX_NEW, PR_OK, 214, 152, 64, 22, "OK" }, { BOX_NEW, PR_CANCEL, 282, 152, 64, 22, "CANCEL" },
	{ BOX_DELETE, PR_YES, 60, 120, 108, 26, "YES, DELETE" }, { BOX_DELETE, PR_NO, 188, 120, 108, 26, "NO" },
};
static const int kBtns = sizeof(s_btn) / sizeof(s_btn[0]);

static bool BtnShown(int i, const SProfBtn &b) { return b.nMode == s_box[i].nMode || (b.nMode == BOX_NEW && Typing(i)); }
static void BtnRect(float x, float y, const SProfBtn &b, float *r) { r[0] = x + b.x; r[1] = y + b.y; r[2] = b.w; r[3] = b.h; }
static void RowRect(float x, float y, int n, float *r) { r[0] = x + 10; r[1] = y + 28 + n * 21.0f; r[2] = kBoxW - 20; r[3] = 19; }
static void KeyRect(float x, float y, int n, float *r) { r[0] = x + 10 + (n % 10) * 33.8f; r[1] = y + 58 + (n / 10) * 23.0f; r[2] = 31.8f; r[3] = 21; }

void CCoopManager::ProfileMouse(bool bClick)
{
	if (!bClick)
		return;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (!ProfileHere(i))
			continue;
		float x, y, r[4];
		BoxAt(i, m_nProfFrom == PAGE_ONLINE, x, y);
		const float all[4] = { x, y, kBoxW, kBoxH };
		if (!Hit(m_fCursorX, m_fCursorY, all))
			continue;
		s_nKbBox = i;
		SProfBox &b = s_box[i];
		int n;
		for (n = 0; n < kBtns; n++)
		{
			BtnRect(x, y, s_btn[n], r);
			if (BtnShown(i, s_btn[n]) && Hit(m_fCursorX, m_fCursorY, r))
			{
				ProfilePress(i, s_btn[n].nWhat);
				return;
			}
		}
		for (n = 0; b.nMode == BOX_LIST && n < kRows && b.nTop + n < RowCount(); n++)
		{
			RowRect(x, y, n, r);
			if (!Hit(m_fCursorX, m_fCursorY, r))
				continue;
			// (a click on the picked line, or on NEW, is A)
			bool bGo = b.nSel == b.nTop + n || b.nTop + n == RowCount() - 1;
			b.nSel = b.nTop + n;
			if (bGo)
				ProfilePress(i, PR_USE);
			else
				ShowRow(i);
			return;
		}
		for (n = 0; Typing(i) && n < 40; n++)
		{
			KeyRect(x, y, n, r);
			if (!Hit(m_fCursorX, m_fCursorY, r))
				continue;
			b.cx = n % 10;
			b.cy = n / 10;
			char c = s_szKeys[n];
			ProfileKey(i, !b.bUpper && c >= 'A' && c <= 'Z' ? (char)(c + 32) : c);
			return;
		}
		return;
	}
	int nButton = MenuButtonAt(m_fCursorX, m_fCursorY);
	if (nButton >= 0)
		MenuPressButton(nButton);
}

void CCoopManager::ProfilesDraw()
{
	const float gold[3] = { 0.9f, 0.75f, 0.35f };
	float fNow = CoopSeconds();
	bool bBlink = (((int)(fNow * 2.5f)) & 1) == 0;
	bool bOne = m_nProfFrom == PAGE_ONLINE, bType = false;
	MenuText(40, 46, 720, 16, "A profile keeps your name, skin, buttons, look speed, inverted look and rumble.", 12, 0.85f, 0.9f, 0.87f, 1, 1);
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (!ProfileHere(i))
			continue;
		SProfBox &b = s_box[i];
		bType = bType || Typing(i);
		float x, y, r[4];
		BoxAt(i, bOne, x, y);
		const float *c = CoopPlayerColor(max(MenuNumber(i), 1) - 1);
		MenuRect(x, y, kBoxW, kBoxH, c[0] * 0.2f, c[1] * 0.2f, c[2] * 0.2f, 1);
		MenuOutline(x, y, kBoxW, kBoxH, 1.5f, c[0], c[1], c[2], 0.9f);
		MenuRect(x, y, kBoxW, 22, c[0] * 0.85f, c[1] * 0.85f, c[2] * 0.85f, 1);
		char sz[96];
		MenuTitle(i, sz, sizeof(sz));
		MenuText(x, y, kBoxW, 22, sz, 14, 0.05f, 0.05f, 0.05f, 1, 1);
		string szMine = ProfileOf(i);
		int n;
		if (b.nMode == BOX_LIST)
		{
			ShowRow(i);
			for (n = 0; n < kRows && b.nTop + n < RowCount(); n++)
			{
				int nRow = b.nTop + n;
				bool bNew = nRow == RowCount() - 1, bSel = nRow == b.nSel;
				string szRow = nRow == 0 ? string("NO PROFILE") : bNew ? string("+ NEW PROFILE") : s_prof[nRow - 1].szName;
				const char *szUse = "";
				float fDim = 1.0f;
				if (!bNew && stricmp(nRow == 0 ? "" : szRow.c_str(), szMine.c_str()) == 0)
					szUse = "THIS IS YOU";
				for (int j = 0; j < COOP_MAX_PLAYERS && nRow > 0 && !bNew; j++)
					if (j != i && ProfileInUse(j) && stricmp(ProfileOf(j).c_str(), szRow.c_str()) == 0)
						szUse = "ANOTHER PLAYER", fDim = 0.55f;
				RowRect(x, y, n, r);
				bool bHover = Hit(m_fCursorX, m_fCursorY, r);
				MenuRect(r[0], r[1], r[2], r[3], bSel ? 0.35f : 0.0f, bSel ? 0.28f : 0.0f, bSel ? 0.08f : 0.0f, bSel ? 0.95f : bHover ? 0.55f : 0.35f);
				if (bSel)
					MenuOutline(r[0], r[1], r[2], r[3], 1.5f, gold[0], gold[1], gold[2], 1);
				MenuText(r[0] + 8, r[1], r[2] - 110, r[3], szRow.c_str(), 13, fDim, fDim, bNew ? 0.5f : fDim, 1, 0);
				MenuText(r[0], r[1], r[2] - 8, r[3], szUse, 9, gold[0], gold[1], gold[2], 0.9f, 2);
			}
			if (RowCount() > kRows)
			{
				_snprintf(sz, sizeof(sz), "%d / %d", b.nSel + 1, RowCount());
				MenuText(x, y + 196, kBoxW - 10, 14, sz, 9, 0.7f, 0.7f, 0.7f, 1, 2);
			}
			if (b.nSel >= 1 && b.nSel <= (int)s_prof.size())
			{
				const SCoopProfile &p = s_prof[b.nSel - 1];
				int nSkin = FindSkin(p.szModel.c_str());
				_snprintf(sz, sizeof(sz), "SKIN %s    LOOK SPEED %d%s", nSkin >= 0 ? CoopSkinName(nSkin) : "OWN", p.nLook, p.nInvert ? "    INVERTED" : "");
				sz[sizeof(sz) - 1] = 0;
				MenuText(x + 10, y + 168, kBoxW - 20, 14, sz, 10, 0.8f, 0.85f, 0.8f, 1, 1);
			}
		}
		else if (b.nMode == BOX_DELETE)
		{
			_snprintf(sz, sizeof(sz), "DELETE %s?", b.szTarget.c_str());
			MenuText(x, y + 50, kBoxW, 26, sz, 18, 1, 1, 1, 1, 1);
			MenuText(x, y + 80, kBoxW, 18, "The settings of this profile are gone then.", 11, 0.85f, 0.85f, 0.85f, 1, 1);
		}
		else
		{
			MenuRect(x + 10, y + 28, kBoxW - 20, 24, 0.02f, 0.03f, 0.02f, 0.95f);
			MenuOutline(x + 10, y + 28, kBoxW - 20, 24, 1, gold[0], gold[1], gold[2], 0.7f);
			_snprintf(sz, sizeof(sz), "%s%s", b.szText.c_str(), bBlink ? "_" : "");
			MenuText(x + 18, y + 28, kBoxW - 90, 24, sz, 16, 1, 1, 1, 1, 0);
			MenuText(x + 10, y + 28, kBoxW - 28, 24, b.nMode == BOX_NEW ? "NEW NAME" : "RENAME", 9, 0.7f, 0.7f, 0.7f, 1, 2);
			for (n = 0; n < 40; n++)
			{
				KeyRect(x, y, n, r);
				bool bSel = b.cy < 4 && n == b.cy * 10 + b.cx;
				bool bHover = Hit(m_fCursorX, m_fCursorY, r);
				MenuRect(r[0], r[1], r[2], r[3], bSel ? 0.42f : 0.1f, bSel ? 0.32f : 0.1f, bSel ? 0.08f : 0.1f, bSel || bHover ? 1.0f : 0.8f);
				if (bSel || bHover)
					MenuOutline(r[0], r[1], r[2], r[3], bSel ? 2.0f : 1.0f, gold[0], gold[1], gold[2], 1);
				char k[2] = { s_szKeys[n], 0 };
				if (!b.bUpper && k[0] >= 'A' && k[0] <= 'Z')
					k[0] += 32;
				MenuText(r[0], r[1], r[2], r[3], k, 14, 1, 1, 1, 1, 1);
			}
		}
		for (n = 0; n < kBtns; n++)
		{
			if (!BtnShown(i, s_btn[n]))
				continue;
			BtnRect(x, y, s_btn[n], r);
			bool bSel = Typing(i) && b.cy == 4 && n - 3 == b.cx / 2;
			bool bHover = bSel || Hit(m_fCursorX, m_fCursorY, r);
			MenuRect(r[0], r[1], r[2], r[3], bSel ? 0.42f : 0.18f, bSel ? 0.32f : 0.16f, bSel ? 0.08f : 0.11f, bHover ? 1.0f : 0.88f);
			MenuOutline(r[0], r[1], r[2], r[3], bHover ? 2.0f : 1.0f, gold[0], gold[1], gold[2], bHover ? 1.0f : 0.55f);
			MenuText(r[0], r[1], r[2], r[3], s_btn[n].szText, 11, 1, 1, 1, 1, 1);
		}
		if (!b.szMsg.empty() && fNow < b.fMsg)
			MenuText(x + 10, y + 186, kBoxW - 20, 18, b.szMsg.c_str(), 12, 1, 0.85f, 0.45f, 1, 1);
	}
	MenuText(20, 516, 760, 14, "UP/DOWN: CHOOSE     A: PLAY AS / NEW     Y: RENAME     X: DELETE     B: BACK", 10, 0.85f, 0.85f, 0.85f, 1, 1);
	if (bType)
		MenuText(20, 532, 760, 14, "NAME:  A: TYPE     X: DELETE     Y: SMALL / CAPITAL     START: OK     B: CANCEL     (OR THE KEYBOARD: ENTER = OK)", 10, 1, 0.85f, 0.45f, 1, 1);
}

//////////////////////////////////////////////////////////////////////
// coop_selftest=profiles: main menu or a level, about a minute. Everything through
// player 1's (simulated) controller; the profiles and settings from before come back.
//////////////////////////////////////////////////////////////////////
static struct SProfTest
{
	bool  bOn, bResults;
	int   nLevel;
	int   nStep, nNext, nPad, nPresses;
	float fNext, fStart;
	int   nPass, nFail;
	string szType;                         // still to be typed
	string szOldName, szOldNames[COOP_MAX_PLAYERS], szWho[COOP_MAX_PLAYERS];
	SCoopProfile old;
	int   nOldPad, nLook;
	std::vector<SCoopProfile> oldProf;
	SProfTest() : bOn(false), bResults(false), nLevel(0), nStep(0), nNext(0), nPad(0), nPresses(0), fNext(0), fStart(0), nPass(0), nFail(0), nOldPad(-1), nLook(0) {}
} s_pt;

static void ProfResult(bool bOk, const char *szFormat, ...)
{
	char sz[240];
	va_list va;
	va_start(va, szFormat);
	_vsnprintf(sz, sizeof(sz), szFormat, va);
	va_end(va);
	sz[sizeof(sz) - 1] = 0;
	if (bOk) s_pt.nPass++; else s_pt.nFail++;
	CoopTrack("SELFTEST %s: %s - %s", s_pt.bResults ? "results" : "profiles", bOk ? "PASS" : "FAIL", sz);
}

// The profile as it is on the disk now.
static bool OnDisk(const char *szName, SCoopProfile &p)
{
	std::vector<SCoopProfile> list;
	int n = ReadProfiles(list) ? FindProfile(list, szName) : -1;
	if (n >= 0)
		p = list[n];
	return n >= 0;
}

void CCoopManager::ProfileTestStart(bool bResults)
{
	if (s_pt.bOn)
		return;
	s_pt = SProfTest();
	UpdateProfiles();
	s_pt.oldProf = s_prof;
	s_pt.old = ProfileNow(0);
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		s_pt.szOldNames[i] = ProfileOf(i);
	s_pt.bOn = true;
	s_pt.bResults = bResults;
	s_pt.fStart = CoopSeconds();
	CoopTrack("SELFTEST %s: started, %d profile(s) there", bResults ? "results" : "profiles", (int)s_prof.size());
	if (bResults)
		return;
	struct { const char *szIn, *szOut; } s_names[] = { { "  Bob  ", "Bob" }, { "a$%s\"\n[b]=c", "asbc" }, { "...", "" }, { "", "" }, { "12345678901234567890", "1234567890123456" }, { "Two  Words", "Two Words" } };
	for (int n = 0; n < (int)(sizeof(s_names) / sizeof(s_names[0])); n++)
	{
		string sz = CoopCleanName(s_names[n].szIn);
		if (sz != s_names[n].szOut)
			ProfResult(false, "name number %d cleaned to '%s', not '%s'", n + 1, sz.c_str(), s_names[n].szOut);
	}
	ProfResult(CoopNameFromNet("Jack Carver").empty() && CoopNameFromNet("Bob") == "Bob", "names from another PC: the game's own default is no name");
}

// coop_selftest=results: in a level with 2+ players. Everybody without a name gets one for
// the test, the level ends, and the next one has to show the results by name, long enough
// to be read, whatever scene or waiting it opens with. false: not done yet.
bool CCoopManager::ResultsTestTick()
{
	float fNow = CoopSeconds();
	char sz[96];
	int i;
	if (s_pt.nStep == 0)
	{
		if (m_bGuest || !InGameNow() || GetPlayerCount() < 2 || IsCutscene())
		{
			ProfResult(false, "needs a level with 2 or more players, on the host's PC, not during a scene");
			s_pt.nStep = 90;
			return true;
		}
		for (i = 0; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive && !m_players[i].bRemote && ProfileOf(i).empty() && coop_profile[i])
			{
				_snprintf(sz, sizeof(sz), "Tester %c", 'A' + i);
				coop_profile[i]->Set(sz);
			}
		s_pt.nStep = 1;
		s_pt.fNext = fNow + 1.0f;
		return false;
	}
	if (s_pt.nStep == 1)
	{
		for (i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			s_pt.szWho[i] = m_players[i].bActive ? PlayerName(i) : string("");
			if (m_players[i].bActive)
				CountStat(i, "revive");
		}
		s_pt.nLevel = m_nLevelCounter;
		s_pt.nStep = 2;
		RunScript("if (Coop_LevelEnd) then Coop_LevelEnd(\"next\"); end");
		return false;
	}
	bool bNew = m_nLevelCounter != s_pt.nLevel && !m_bStatsWait;
	bool bLate = fNow - s_pt.fStart > 240.0f;
	if (!bLate && (!bNew || m_fStatsShown < 10.0f))
		return false;
	ProfResult(bNew && m_fStatsShown >= 10.0f, "the results were on the screen for %.0f s%s", bNew ? m_fStatsShown : 0.0f, bNew ? "" : " (no new level came)");
	for (i = 0; i < COOP_MAX_PLAYERS && bNew; i++)
	{
		if (s_pt.szWho[i].empty())
			continue;
		string szBegin = s_pt.szWho[i] + ":";
		ProfResult(strncmp(m_szStats[i], szBegin.c_str(), szBegin.size()) == 0 && strstr(m_szStats[i], "revives") && !strstr(m_szStats[i], "  0 revives"),
			"player %d, %s: '%s'", i + 1, s_pt.szWho[i].c_str(), m_szStats[i]);
	}
	s_pt.nStep = 90;
	return true;
}

void CCoopManager::ProfileTestTick()
{
	if (!s_pt.bOn)
		return;
	float fNow = CoopSeconds();
	if (fNow < s_pt.fNext && s_pt.fNext - fNow < 10.0f)
		return;
	s_pt.fNext = fNow + 0.35f;
	SProfBox &b = s_box[0];
	SCoopProfile p;
	int nPad = s_pt.nPad;
	if (s_pt.bResults && s_pt.nStep < 90 && !ResultsTestTick())
		return;
	if (s_pt.nStep > 0 && s_pt.nStep < 90 && (!m_bMenuOpen || fNow - s_pt.fStart > 180.0f))
	{
		ProfResult(false, "%s (step %d)", m_bMenuOpen ? "took too long" : "the co-op screen closed by itself", s_pt.nStep);
		s_pt.nStep = 90;
	}
	switch (s_pt.nStep)
	{
	case 0:
		if (m_bMenuOpen)
			CloseMenu(false);
		OpenMenu();
		if (!m_bMenuOpen)
		{
			ProfResult(false, "the co-op screen could not be opened now");
			s_pt.nStep = 90;
			break;
		}
		if (m_menuPads[0] < 0)
			MenuPlacePad(0, 0);
		s_pt.nPad = CLAMP(m_menuPads[0], 0, COOP_MAX_PADS - 1);
		m_input.Simulate(s_pt.nPad, COOP_PAD_RT, 0.1f, 0);
		s_pt.nStep = 1;
		break;
	case 1:
		ProfResult(m_nMenuPage == PAGE_PROFILES, "RT opens the profiles (page %d)", m_nMenuPage);
		if (m_nMenuPage != PAGE_PROFILES)
		{
			s_pt.nStep = 90;
			break;
		}
		s_pt.nStep = 2;
		break;
	case 2:      // to + NEW PROFILE
		if (b.nSel != RowCount() - 1)
		{
			m_input.Simulate(nPad, COOP_PAD_DOWN, 0.1f, 0);
			break;
		}
		m_input.Simulate(nPad, COOP_PAD_A, 0.1f, 0);
		s_pt.szType = "Zed-9";
		s_pt.nStep = 3;
		s_pt.nNext = 4;
		break;
	case 3:      // the keyboard on the screen, key by key
	{
		if (!Typing(0))
		{
			ProfResult(false, "the keyboard for the name did not open");
			s_pt.nStep = 90;
			break;
		}
		if (s_pt.szType.empty())
		{
			m_input.Simulate(nPad, COOP_PAD_START, 0.1f, 0);
			s_pt.nStep = s_pt.nNext;
			break;
		}
		char c = s_pt.szType[0];
		const char *pKey = strchr(s_szKeys, c >= 'a' && c <= 'z' ? c - 32 : c);
		int n = pKey ? (int)(pKey - s_szKeys) : 0;
		if (b.cy != n / 10)
			m_input.Simulate(nPad, b.cy < n / 10 ? COOP_PAD_DOWN : COOP_PAD_UP, 0.1f, 0);
		else if (b.cx != n % 10)
			m_input.Simulate(nPad, b.cx < n % 10 ? COOP_PAD_RIGHT : COOP_PAD_LEFT, 0.1f, 0);
		else
		{
			m_input.Simulate(nPad, COOP_PAD_A, 0.1f, 0);
			s_pt.szType = s_pt.szType.substr(1);
		}
		break;
	}
	case 4:
		ProfResult(ProfileOf(0) == "Zed-9" && OnDisk("Zed-9", p), "typed with the controller: player 1 is '%s', %s", ProfileOf(0).c_str(), OnDisk("Zed-9", p) ? "in the file" : "NOT in the file");
		ProfResult(Same(p, ProfileNow(0)) && p.nLook == s_pt.old.nLook && p.nInvert == s_pt.old.nInvert && p.nRumble == s_pt.old.nRumble, "a new profile begins with the settings there were");
		ProfResult(m_bGuest || PlayerName(0) == "Zed-9", "the game calls player 1 '%s'", PlayerName(0).c_str());
		// a second one with the same name
		b.nSel = RowCount() - 1;
		m_input.Simulate(nPad, COOP_PAD_A, 0.1f, 0);
		s_pt.szType = "Zed-9";
		s_pt.nStep = 3;
		s_pt.nNext = 5;
		break;
	case 5:
		ProfResult(Typing(0) && FindProfile(s_prof, "Zed-9") >= 0 && s_prof.size() == s_pt.oldProf.size() + 1, "the same name again is refused");
		m_input.Simulate(nPad, COOP_PAD_B, 0.1f, 0);
		s_pt.nStep = 6;
		break;
	case 6:      // back to the players page, another skin and look speed
		m_input.Simulate(nPad, COOP_PAD_B, 0.1f, 0);
		s_pt.nStep = 7;
		break;
	case 7:
		ProfResult(m_nMenuPage == 0, "B: back to the players (page %d)", m_nMenuPage);
		if (m_nMenuPage != 0)
		{
			s_pt.nStep = 90;
			break;
		}
		m_input.Simulate(nPad, COOP_PAD_RIGHT, 0.1f, 0);
		s_pt.nStep = 8;
		break;
	case 8:
		MenuChangeSetting(0, 0 /* look speed */, m_menuLook[0] >= 400 ? -1 : 1);
		s_pt.nLook = m_menuLook[0];
		MenuStore(0);                    // (what APPLY & CLOSE does with it)
		s_pt.fNext = fNow + 0.8f;
		s_pt.nStep = 9;
		break;
	case 9:
		ProfResult(OnDisk("Zed-9", p) && p.nLook == s_pt.nLook && p.nLook != s_pt.old.nLook && p.szModel != s_pt.old.szModel, "a new skin and look speed (%d) are in the profile's file: %d, %s",
			s_pt.nLook, p.nLook, p.szModel.c_str());
		m_input.Simulate(nPad, COOP_PAD_RT, 0.1f, 0);
		s_pt.nStep = 10;
		break;
	case 10:     // without a profile other settings, then the profile again
		if (b.nSel != 0)
		{
			m_input.Simulate(nPad, COOP_PAD_UP, 0.1f, 0);
			break;
		}
		m_input.Simulate(nPad, COOP_PAD_A, 0.1f, 0);
		s_pt.nStep = 11;
		break;
	case 11:
		ProfResult(ProfileOf(0).empty() && ProfileNow(0).nLook == s_pt.nLook, "NO PROFILE: no name, the settings stay");
		ProfileApply(0, s_pt.old);
		s_pt.fNext = fNow + 0.8f;
		s_pt.nStep = 12;
		break;
	case 12:
		if (b.nSel != FindProfile(s_prof, "Zed-9") + 1)
		{
			m_input.Simulate(nPad, COOP_PAD_DOWN, 0.1f, 0);
			break;
		}
		m_input.Simulate(nPad, COOP_PAD_A, 0.1f, 0);
		s_pt.nStep = 13;
		break;
	case 13:
		p = ProfileNow(0);
		ProfResult(ProfileOf(0) == "Zed-9" && p.nLook == s_pt.nLook && p.szModel != s_pt.old.szModel && m_menuLook[0] == s_pt.nLook, "the profile again: its skin and look speed %d are back", p.nLook);
		m_input.Simulate(nPad, COOP_PAD_Y, 0.1f, 0);
		s_pt.nPresses = 0;
		s_pt.nStep = 14;
		break;
	case 14:     // rename: all letters away, a new one
		if (s_pt.nPresses++ < 5)
		{
			m_input.Simulate(nPad, COOP_PAD_X, 0.1f, 0);
			break;
		}
		s_pt.szType = "Qx";
		s_pt.nStep = 3;
		s_pt.nNext = 15;
		break;
	case 15:
		ProfResult(ProfileOf(0) == "Qx" && OnDisk("Qx", p) && p.nLook == s_pt.nLook && !OnDisk("Zed-9", p), "renamed: player 1 is '%s', the settings came along", ProfileOf(0).c_str());
		m_input.Simulate(nPad, COOP_PAD_X, 0.1f, 0);
		s_pt.nStep = 16;
		break;
	case 16:
		ProfResult(b.nMode == BOX_DELETE && FindProfile(s_prof, "Qx") >= 0, "X asks before it deletes");
		m_input.Simulate(nPad, COOP_PAD_A, 0.1f, 0);
		s_pt.nStep = 17;
		break;
	case 17:
		ProfResult(ProfileOf(0).empty() && !OnDisk("Qx", p) && s_prof.size() == s_pt.oldProf.size(), "deleted, %d profile(s) left", (int)s_prof.size());
		if (b.nSel != RowCount() - 1)
		{
			b.nSel = RowCount() - 1;
			ShowRow(0);
		}
		m_input.Simulate(nPad, COOP_PAD_A, 0.1f, 0);
		s_pt.szType = "Yz\b\byz Q7-_!.x\b\n";
		s_pt.nStep = 18;
		break;
	case 18:     // the real keyboard: which place a letter has is asked from Windows, as a person does by looking
	{
		if (s_pt.szType.empty())
		{
			ProfResult(ProfileOf(0) == "yz Q7-_!." && OnDisk("yz Q7-_!.", p), "typed with the keyboard: player 1 is '%s'", ProfileOf(0).c_str());
			s_pt.nStep = 90;
			break;
		}
		if (!Typing(0))
		{
			ProfResult(false, "the name could not be typed with the keyboard");
			s_pt.nStep = 90;
			break;
		}
		char c = s_pt.szType[0];
		s_pt.szType = s_pt.szType.substr(1);
		s_pt.fNext = fNow + 0.1f;
		s_bTestShift = (c >= 'A' && c <= 'Z') || c == '_' || c == '!';
		s_nTestKey = c == '\b' ? XKEY_BACKSPACE : c == '\n' ? XKEY_RETURN : c == ' ' ? XKEY_SPACE : 0;
		UINT vk = c == '-' || c == '_' ? 0xbd : c == '.' ? 0xbe : c == '!' ? '1' : c >= 'a' && c <= 'z' ? c - 32 : c;
		UINT nScan = s_nTestKey ? 0 : MapVirtualKeyA(vk, 0);
		for (int k = 0; k < kTypeKeys && !s_nTestKey; k++)
			if (s_scan[k] == nScan)
				s_nTestKey = TypeKey(k);
		if (!s_nTestKey)
			ProfResult(false, "no key of this keyboard gives '%c' (scan code %x)", c, nScan);
		break;
	}
	default:     // all as it was
	{
		s_prof = s_pt.oldProf;
		if (!s_pt.bResults)
			ProfileApply(0, s_pt.old);
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			s_szIs[i] = s_pt.szOldNames[i];
			if (coop_profile[i])
				coop_profile[i]->Set(s_szIs[i].c_str());
			s_box[i].nMode = BOX_LIST;
		}
		if (m_bMenuOpen && !s_pt.bResults)
			CloseMenu(false);
		SaveProfiles();
		SaveCoopSettings();
		CoopTrack("SELFTEST %s: DONE - %d PASS, %d FAIL, 0 SKIPPED", s_pt.bResults ? "results" : "profiles", s_pt.nPass, s_pt.nFail);
		s_pt.bOn = false;
		break;
	}
	}
}

#endif // FC_LOCAL_COOP
