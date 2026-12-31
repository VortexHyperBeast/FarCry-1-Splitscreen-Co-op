//////////////////////////////////////////////////////////////////////
// Far Cry co-op online: who the players on other PCs are, and what they had.
//
// Host only. Everybody who ever joined this co-op game is known by the key of
// their copy of the game (CoopNetHello, the same after a restart). What they
// carry is written down when they leave, and in the file beside each save
// (CoopNetSave.cpp): coming back later, in another level or on another day,
// they are the same player with the same number, weapons, ammo and armor.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopOnline.h"
#include "CoopNetRoster.h"
#include "Game.h"
#include "GameShared.h"
#include "XPlayer.h"
#include <IEntitySystem.h>

void CoopTrack(const char *szFormat, ...);

struct SKept
{
	string szKey, szName, szModel;
	int    nSlot;          // the player they were
	bool   bWaits;         // their things wait for them (not: they have them on)
	int    nBody;          // the player whose body in the loaded save is theirs, -1 = none
	bool   bState;         // the things below are known
	int    nLevel;         // level count when that was, -1 = a level before
	bool   bDown;
	int    nHealth;
	float  fBackAt;        // not before this (left while down), 0 = at once
	tPlayerPersistentData data;

	SKept() : nSlot(-1), bWaits(false), nBody(-1), bState(false), nLevel(-1), bDown(false), nHealth(0), fBackAt(0) { ClearData(); }
	void ClearData()
	{
		data.m_bDataSaved = false;
		data.m_nHealth = data.m_nArmor = 0;
		data.m_nSelectedWeaponID = -1;
		data.m_nAmmo = data.m_nAmmoInClip = -1;
		memset(data.m_vWeaponSlots, 0, sizeof(data.m_vWeaponSlots));
		data.m_mapWeapons.clear();
		data.m_mapAmmo.clear();
		data.m_lItems.clear();
	}
};
static std::vector<SKept> s_kept;
static const float kDownWait = 20.0f;   // out while down: no free revive (as with a controller)
static const size_t kMaxKept = 32;

static float RosterNow()
{
	return CoopNetGame()->GetSystem()->GetITimer()->GetAsyncCurTime();
}

static int FindKept(const string &szKey)
{
	for (size_t i = 0; i < s_kept.size(); i++)
		if (s_kept[i].szKey == szKey)
			return (int)i;
	return -1;
}

static SKept *KeptOfSlot(int nSlot)
{
	string szKey;
	if (!CoopNetWho(nSlot, &szKey, 0, 0))
		return 0;
	int n = FindKept(szKey);
	return n < 0 ? 0 : &s_kept[n];
}

// What a player with a body has right now.
static void WriteDown(SKept &k, int nSlot)
{
	if (g_pCoop->KeepPlayer(nSlot, k.data, k.nHealth, k.bDown))
	{
		k.bState = true;
		k.nLevel = g_pCoop->GetLevelCounter();
	}
}

int CoopNetRosterSlot(const char *szKey)
{
	int n = FindKept(szKey);
	return n < 0 ? -1 : s_kept[n].nSlot;
}

const char *CoopNetRosterModel(const char *szKey)
{
	int n = FindKept(szKey);
	return n < 0 ? "" : s_kept[n].szModel.c_str();
}

void CoopNetRosterJoined(int nSlot)
{
	string szKey, szName, szModel;
	if (!CoopNetWho(nSlot, &szKey, &szName, &szModel))
		return;
	int n = FindKept(szKey);
	if (n < 0)
	{
		if (s_kept.size() >= kMaxKept)   // (the longest known who is not here)
			for (size_t i = 0; i < s_kept.size(); i++)
				if (s_kept[i].bWaits)
				{
					s_kept.erase(s_kept.begin() + i);
					break;
				}
		SKept k;
		k.szKey = szKey;
		s_kept.push_back(k);
		n = (int)s_kept.size() - 1;
	}
	s_kept[n].szName = szName;
	s_kept[n].szModel = szModel;
	s_kept[n].nSlot = nSlot;
}

void CoopNetRosterLeft(int nSlot)
{
	SKept *k = KeptOfSlot(nSlot);
	if (!k)
		return;
	if (!k->bWaits)          // (else they never got them back: what is written stays)
		WriteDown(*k, nSlot);
	k->bWaits = true;
	k->nBody = -1;
	k->fBackAt = k->bDown && k->nLevel == g_pCoop->GetLevelCounter() ? RosterNow() + kDownWait : 0;
	CoopTrack("online: P%d (%s) left%s, kept for them: %d weapon(s), health %d, armor %d", nSlot + 1, k->szName.c_str(), k->bDown ? " while down" : "",
		k->bState ? (int)k->data.m_mapWeapons.size() : 0, k->nHealth, k->data.m_nArmor);
}

bool CoopNetRosterMaySpawn(int nSlot)
{
	SKept *k = KeptOfSlot(nSlot);
	if (!k || k->fBackAt <= 0)
		return true;
	float fLeft = k->fBackAt - RosterNow();
	if (fLeft > 0 && fLeft <= kDownWait)
		return false;
	k->fBackAt = 0;
	return true;
}

bool CoopNetRosterGive(int nSlot, bool bBodyFromSave, bool bCarried)
{
	SKept *k = KeptOfSlot(nSlot);
	if (!k || !k->bWaits)
		return false;
	k->bWaits = false;
	bool bOwnBody = bBodyFromSave && k->nBody == nSlot;
	k->nBody = -1;
	if (bCarried || bOwnBody || !k->bState || k->data.m_mapWeapons.empty())
	{
		CoopTrack("online: P%d (%s) is back: %s", nSlot + 1, k->szName.c_str(), bCarried ? "their weapons from the last level" : bOwnBody ? "their body from the save" : "nothing was kept");
		return bCarried || bOwnBody;
	}
	bool bSameLevel = k->nLevel == g_pCoop->GetLevelCounter();
	int nHealth = !bSameLevel ? 0 : k->bDown ? -1 : max(1, k->nHealth);
	g_pCoop->GiveKept(nSlot, k->data, nHealth);
	return true;
}

void CoopNetRosterClear()
{
	s_kept.clear();
}

//////////////////////////////////////////////////////////////////////
// Beside a save: one block of lines per player.
//////////////////////////////////////////////////////////////////////
static string OneLine(const string &sz)
{
	string szOut;
	for (size_t i = 0; i < sz.size() && i < 120; i++)
		szOut += (unsigned char)sz[i] < 32 ? ' ' : sz[i];
	return szOut;
}

void CoopNetRosterSave(string &szOut)
{
	szOut = "";
	if (!CoopNetHosting() || !g_pCoop)
		return;
	char sz[256];
	for (size_t i = 0; i < s_kept.size(); i++)
	{
		SKept &k = s_kept[i];
		bool bHere = KeptOfSlot(k.nSlot) == &k;
		bool bBody = bHere && !k.bWaits && g_pCoop->HasBody(k.nSlot);
		if (bBody)
			WriteDown(k, k.nSlot);
		_snprintf(sz, sizeof(sz), "player %d %d %s\n", k.nSlot + 1, bBody ? 1 : 0, k.szKey.c_str());
		sz[sizeof(sz) - 1] = 0;
		szOut += sz;
		szOut += "name " + OneLine(k.szName) + "\n";
		szOut += "model " + OneLine(k.szModel) + "\n";
		if (k.bState)
		{
			const tPlayerPersistentData &d = k.data;
			// (health 0 = from another level: full)
			_snprintf(sz, sizeof(sz), "state %d %d %d %d %d %d\n", k.nLevel == g_pCoop->GetLevelCounter() ? max(1, k.nHealth) : 0, k.bDown ? 1 : 0,
				d.m_nArmor, d.m_nSelectedWeaponID, d.m_nAmmo, d.m_nAmmoInClip);
			szOut += sz;
			szOut += "slots";
			for (int s = 0; s < PLAYER_MAX_WEAPONS; s++)
			{
				_snprintf(sz, sizeof(sz), " %d", d.m_vWeaponSlots[s]);
				szOut += sz;
			}
			szOut += "\n";
			std::map<int, tWeaponPersistentData>::const_iterator w;
			for (w = d.m_mapWeapons.begin(); w != d.m_mapWeapons.end(); ++w)
			{
				_snprintf(sz, sizeof(sz), "weapon %d %d", w->first, w->second.m_nFireMode);
				szOut += sz;
				for (size_t c = 0; c < w->second.m_nAmmoInClip.size(); c++)
				{
					_snprintf(sz, sizeof(sz), " %d", w->second.m_nAmmoInClip[c]);
					szOut += sz;
				}
				szOut += "\n";
			}
			std::map<string, int>::const_iterator a;
			for (a = d.m_mapAmmo.begin(); a != d.m_mapAmmo.end(); ++a)
			{
				_snprintf(sz, sizeof(sz), "ammo %d ", a->second);
				szOut += sz + OneLine(a->first) + "\n";
			}
			std::list<string>::const_iterator t;
			for (t = d.m_lItems.begin(); t != d.m_lItems.end(); ++t)
				szOut += "item " + OneLine(*t) + "\n";
		}
		szOut += "end\n";
	}
}

// All numbers of a line.
static void Numbers(const char *sz, std::vector<int> &v)
{
	v.clear();
	while (*sz && v.size() < 32)
	{
		char *pEnd = 0;
		long n = strtol(sz, &pEnd, 10);
		if (pEnd == sz)
			break;
		v.push_back((int)n);
		sz = pEnd;
	}
}

void CoopNetRosterLoad(const char *szText)
{
	s_kept.clear();
	if (g_pCoop && szText)
	{
		SKept k;
		bool bIn = false;
		std::vector<int> v;
		for (const char *p = szText; *p;)
		{
			const char *e = p;
			while (*e && *e != '\n')
				e++;
			string szLine;
			for (const char *q = p; q < e; q++)
				if (*q != '\r')
					szLine += *q;
			p = *e ? e + 1 : e;
			const char *sz = szLine.c_str();
			tPlayerPersistentData &d = k.data;
			int nSlot = 0, nBody = 0;
			char szKey[80];
			if (sscanf(sz, "player %d %d %79s", &nSlot, &nBody, szKey) == 3)
			{
				k = SKept();
				bIn = nSlot >= 2 && nSlot <= COOP_MAX_PLAYERS;
				k.szKey = szKey;
				k.nSlot = nSlot - 1;
				k.bWaits = true;
				k.nBody = nBody ? k.nSlot : -1;
			}
			else if (!bIn)
				continue;
			else if (strncmp(sz, "name ", 5) == 0)
				k.szName = sz + 5;
			else if (strncmp(sz, "model ", 6) == 0)
				k.szModel = sz + 6;
			else if (strncmp(sz, "state ", 6) == 0)
			{
				Numbers(sz + 6, v);
				if (v.size() < 6)
					continue;
				k.bState = true;
				k.nHealth = v[0];
				k.nLevel = v[0] > 0 ? g_pCoop->GetLevelCounter() : -1;
				k.bDown = v[1] != 0;
				d.m_nArmor = CLAMP(v[2], 0, 255);
				d.m_nSelectedWeaponID = v[3];
				d.m_nAmmo = v[4];
				d.m_nAmmoInClip = v[5];
			}
			else if (strncmp(sz, "slots ", 6) == 0)
			{
				Numbers(sz + 6, v);
				for (size_t s = 0; s < v.size() && s < PLAYER_MAX_WEAPONS; s++)
					d.m_vWeaponSlots[s] = v[s];
			}
			else if (strncmp(sz, "weapon ", 7) == 0)
			{
				Numbers(sz + 7, v);
				if (v.size() < 2 || v[0] <= 0)
					continue;
				tWeaponPersistentData w;
				w.m_nFireMode = v[1];
				for (size_t c = 2; c < v.size(); c++)
					w.m_nAmmoInClip.push_back(v[c]);
				d.m_mapWeapons[v[0]] = w;
			}
			else if (strncmp(sz, "ammo ", 5) == 0)
			{
				const char *szType = strchr(sz + 5, ' ');
				if (szType && szType[1])
					d.m_mapAmmo[string(szType + 1)] = atoi(sz + 5);
			}
			else if (strncmp(sz, "item ", 5) == 0 && sz[5])
				d.m_lItems.push_back(string(sz + 5));
			else if (strcmp(sz, "end") == 0)
			{
				if (s_kept.size() < kMaxKept && FindKept(k.szKey) < 0)
					s_kept.push_back(k);
				bIn = false;
			}
		}
	}
	for (size_t i = 0; i < s_kept.size(); i++)
		CoopTrack("online: the save knows P%d (%s), %d weapon(s)%s", s_kept[i].nSlot + 1, s_kept[i].szName.c_str(), (int)s_kept[i].data.m_mapWeapons.size(), s_kept[i].nBody >= 0 ? ", with their body" : "");
	// Who is in the game now but not in that save: known again from here on.
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (CoopNetWho(i, 0, 0, 0) && !KeptOfSlot(i))
			CoopNetRosterJoined(i);
}

#endif // FC_LOCAL_COOP
