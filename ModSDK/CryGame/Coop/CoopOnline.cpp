//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play.
//
// The host plays its normal co-op game (single-player rules, everything the
// splitscreen mode has). A player from another PC is one of players 2-4 there:
// their body is the same "CoopPlayerN", only its command comes from the network
// instead of a controller. The other PC runs the game's own multiplayer client:
// it loads the level, gets every body and enemy from the host in snapshots and
// moves its own player itself.
//
// - Client to host, with every command: the last three commands' buttons (a lost
//   packet loses no press), the look, the place and speed of the player.
// - The host moves the body with those buttons and puts it right where it drifts
//   from the client's place. When the host itself moves a player (spawn, teleport,
//   cutscene, out of a vehicle) it sends "COOP TP" and ignores the client's place
//   until the client says it is there.
// - A level change or checkpoint load sends the clients off; they connect again
//   by themselves and get their player back (known by the key of their copy of
//   the game, CoopNetHello; what they had: CoopNetRoster.cpp).
//
// Settings: coop_online 1 = others can join my co-op games; coop_online_join IP =
// join; coop_online_start LEVEL = tester: start a co-op game from the main menu.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopOnline.h"
#include "CoopNetDrive.h"
#include "CoopNetCouch.h"
#include "CoopNetTest.h"
#include "CoopNetExtra.h"
#include "CoopNetWorld.h"
#include "CoopNetSave.h"
#include "CoopNetPlayers.h"
#include "CoopSkin.h"
#include "CoopProfiles.h"
#include "CoopNetRoster.h"
#include "Game.h"
#include "GameShared.h"
#include "XServer.h"
#include "XServerSlot.h"
#include "XClient.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include <IEntitySystem.h>
#include <IScriptSystem.h>
#include <IPhysics.h>
#include <I3DEngine.h>
#include <windows.h>
#include <time.h>

void CoopTrack(const char *szFormat, ...);

static const int   kProtocol     = 12;      // both PCs need the same
static const BYTE  kCmdMagic     = 0xC5;
static const float kComeBackLoad = 150.0f;  // seconds a player's place is kept over a level load
static const float kHostLoads = 90.0f;      // the host's game ended while I came in: a load, or for good after this long
static const float kHostAway = 300.0f;      // ... and how long a client waits for a host who quit
static const float kComeBackLost = 45.0f;   // ... and after a lost connection
static const float kSilent       = 45.0f;   // seconds without a word: the other PC is gone (ALT+TAB in fullscreen stops a game)
static const float kQuiet        = 3.0f;    // ... they are away: nothing hurts them
static const float kStall        = 2.0f;    // a frame of this length: this game stood still, nobody else was silent
static const float kNoStart      = 25.0f;   // seconds from "connecting" to the host's "load this level" (the engine waits for ever)
static const float kHalfIn       = 180.0f;  // seconds a connection may take to load the level
static const float kMaxDrift     = 0.15f;   // metres the host's body may be off
static const float kJump         = 3.0f;    // metres in a frame: somebody moved them (less in a short frame, see CoopNetAfterMove)

static CXGame *s_pGame = 0;
static ICVar *coop_online = 0, *coop_online_join = 0, *coop_online_start = 0;
static int s_nMode = 0;                      // 0 off, 1 host, 2 client
bool g_bCoopNetFormat = false;

static float NetNow()
{
	volatile float f = s_pGame ? s_pGame->GetSystem()->GetITimer()->GetAsyncCurTime() : 0;     // (volatile: see CoopSeconds)
	return f;
}

static IEntity *NetEntity(EntityId id)
{
	return (s_pGame && id != INVALID_WID && id != 0) ? s_pGame->GetSystem()->GetIEntitySystem()->GetEntity(id) : 0;
}

static CPlayer *NetPlayer(IEntity *pEnt)
{
	CPlayer *pPlayer = 0;
	if (pEnt && !pEnt->IsGarbage() && pEnt->GetContainer())
		pEnt->GetContainer()->QueryContainerInterface(CIT_IPLAYER, (void **)&pPlayer);
	return pPlayer;
}

static void NetScript(const char *szCode)
{
	s_pGame->GetSystem()->GetIScriptSystem()->ExecuteBuffer(szCode, strlen(szCode));
}

//////////////////////////////////////////////////////////////////////
// Two copies of the game on one PC: the second one has its own settings and logs.
//////////////////////////////////////////////////////////////////////
const char *CoopInstanceTag()
{
	static char s_szTag[8];
	static bool s_bDone = false;
	if (!s_bDone)
	{
		s_bDone = true;
		s_szTag[0] = 0;
		for (int i = 1; i <= 4; i++)
		{
			char szName[48];
			_snprintf(szName, sizeof(szName), "FarCryCoopModCopy%d", i);
			HANDLE h = CreateMutexA(0, FALSE, szName);   // (kept until the game ends)
			if (h && GetLastError() == ERROR_ALREADY_EXISTS)
			{
				CloseHandle(h);
				continue;
			}
			if (i > 1)
				_snprintf(s_szTag, sizeof(s_szTag), "%d", i);
			break;
		}
	}
	return s_szTag;
}

const char *CoopFileName(const char *szBase, const char *szExt)
{
	static char s_szName[4][64];
	static int s_n = 0;
	s_n = (s_n + 1) & 3;
	const char *szTag = CoopInstanceTag();
	_snprintf(s_szName[s_n], sizeof(s_szName[0]), "%s%s%s%s", szBase, szTag[0] ? "_" : "", szTag, szExt);
	s_szName[s_n][sizeof(s_szName[0]) - 1] = 0;
	return s_szName[s_n];
}

//////////////////////////////////////////////////////////////////////
// State.
//////////////////////////////////////////////////////////////////////
struct SRemote
{
	bool          bUsed;
	CXServerSlot *pSlot;          // 0 = not connected now, their place is kept
	int           nMain, nCouch;  // plays on this player's PC too, as its player nCouch + 1 (0 = has their own)
	float         fAgain;         // their PC has a new body for them: told everything again at this time
	string        szKey, szModel, szName;
	float         fGoneAt, fKeep;
	float         fReady;         // when they had the level
	float         fHeard;         // the last message of any kind (commands only come from a body)
	EntityId      idSent;         // the body their game was told is theirs
	// their command
	unsigned int  nSeq;
	unsigned int  nHeld[2], nPend[2];
	bool          bCmd, bAim;
	Vec3          vAng;
	float         fLean;
	bool          bPos;
	Vec3          vPos, vVel;
	float         fRecv;
	int           nGot;
	// places given by the host
	BYTE          nTpSeq, nTpAck;
	bool          bLast, bFirstTp;
	bool          bRegroup;       // was away while the others played on
	Vec3          vLast;
	float         fLastAt;        // when vLast was taken
	float         fLate;          // the longest wait for a command since then: they catch up in one frame
	float         fMaxDrift;
	int           nPutRight;
	bool          bQuiet;         // said: not answering

	SRemote() { Clear(); }
	void NewLink()
	{
		fAgain = 0;
		idSent = INVALID_WID;
		nSeq = 0;
		nHeld[0] = nHeld[1] = nPend[0] = nPend[1] = 0;
		bCmd = bAim = bPos = bLast = false;
		bFirstTp = true;
		bRegroup = false;
		vAng = vPos = vVel = vLast = Vec3(0, 0, 0);
		fLean = fRecv = fHeard = 0;
		nGot = 0;
		nTpSeq = nTpAck = 0;
		fLastAt = 0;
		fLate = 0;
		fMaxDrift = 0;
		nPutRight = 0;
		bQuiet = false;
	}
	void Clear()
	{
		bUsed = false;
		pSlot = 0;
		nMain = nCouch = 0;
		szKey = szModel = szName = "";
		fGoneAt = fKeep = fReady = 0;
		NewLink();
	}
};
static SRemote s_remote[COOP_MAX_PLAYERS];   // by co-op slot
static DWORD s_nOldLink[COOP_MAX_PLAYERS];    // host: a connection nobody uses any more, by its number (closed in HostFrame)
static bool  s_bOldLink[COOP_MAX_PLAYERS];
static string s_szFixedStep;                 // g_MP_fixed_timestep before hosting
static string s_szPassword;                  // sv_password before hosting
static string s_szServerType;                // sv_ServerType before hosting
static int    s_nMaxPlayers = 0;             // sv_maxplayers before hosting
static int    s_nPort = 0;                   // sv_port before hosting (the game takes the next one when it is busy, and stays there)

static struct SClientState
{
	string szIP;
	bool   bWant;
	float  fNextTry;
	int    nTries;
	float  fWaitUntil;                       // the host is gone: tried for till then
	SCoopNetHist hist;
	bool   bTp, bTpYaw;
	BYTE   nTpSeq, nTpAck;
	Vec3   vTp;
	float  fTpYaw;
	string szAI;                             // ai_systemupdate before
	bool   bAI;
	string szStop;                           // why it ended
	bool   bIn, bWasIn;                      // my body is there now / was there before
	int    nSlot;                            // which player I am
	float  fHeard;                           // last message from the host
	float  fNoBody;                          // connected since then, not in the game yet (0 = no)
	int    nMsgs, nBad, nLastMsg;
	float  fHostGone;                        // ended while I came in: given up at this time, 0 = no
	float  fTryAt;                           // this try began, 0 = the host answered
	bool   bNextPort, bPortOk;                // this try went to the next port; that is where the host was
} s_cl;

bool CoopNetHosting() { return s_nMode == 1; }
void CoopNetAnswered() { s_cl.fTryAt = 0; s_cl.fHostGone = 0; }
bool CoopNetClient()  { return s_nMode == 2; }

int CoopNetRemoteCount()
{
	int n = 0;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (s_nMode == 1 && s_remote[i].bUsed && s_remote[i].pSlot)
			n++;
	return n;
}

bool CoopNetSomebodyThere()
{
	if (s_nMode != 1)
		return false;
	if (CoopNetRemoteCount() > 0)
		return true;
	if (!s_pGame->m_pServer)
		return false;
	CXServer::XSlotMap &slots = s_pGame->m_pServer->GetSlotsMap();
	for (CXServer::XSlotMap::iterator it = slots.begin(); it != slots.end(); ++it)
		if (it->second && !it->second->IsLocalHost() && !it->second->IsXServerSlotGarbage())
			return true;
	return false;
}

void CoopNetGoesOn() { CoopTrack("online: somebody comes in while the menu is open here: the game goes on"); }

static ICVar *NetVar(const char *szName)
{
	return s_pGame->GetSystem()->GetIConsole()->GetCVar(szName);
}

static void OnCouch(int nFrom, CStream &stm);
static void OnAlive(int nFrom, CStream &stm);

void CoopNetInit(CXGame *pGame)
{
	s_pGame = pGame;
	IConsole *pConsole = pGame->GetSystem()->GetIConsole();
	coop_online       = pConsole->CreateVariable("coop_online", "0", 0, "1: players on other PCs can join the co-op game started here, until it ends (UDP port: sv_port, 49001)");
	CoopNetLinkInit(pConsole);
	coop_online_join  = pConsole->CreateVariable("coop_online_join", "", 0, "IP address of a PC that plays an online co-op game: join it; \"leave\" ends it; cleared after");
	CoopNetMsgInit();
	CoopNetWorldInit();
	CoopNetPlayersInit();
	CoopSkinNetInit();
	CoopNamesNetInit();
	CoopNetHandle(eNetCouch, OnCouch);
	CoopNetHandle(eNetAlive, OnAlive);
	CoopNetTestInit();
	CoopNetExtraInit();
	coop_online_start = pConsole->CreateVariable("coop_online_start", "", 0, "Test: level name: starts a co-op game there from the main menu that others can join; cleared after");
}

static int RemoteOf(CXServerSlot *pSlot)
{
	for (int i = 1; i < COOP_MAX_PLAYERS && pSlot; i++)
		if (s_remote[i].bUsed && !s_remote[i].nMain && s_remote[i].pSlot == pSlot)
			return i;
	return -1;
}

// A further player of a joined PC is off its connection. The connection may go on
// for the others there: it must get the places of the vehicle and the gun again.
static void CutCouch(int nSlot, float fKeep)
{
	SRemote &r = s_remote[nSlot];
	if (r.pSlot)
	{
		r.pSlot->CoopDrives(0, nSlot);
		r.pSlot->CoopGun(0, nSlot);
	}
	r.pSlot = 0;
	r.fGoneAt = NetNow();
	r.fKeep = fKeep;
}

// All of them, before their PC's connection goes: nobody keeps a pointer to it.
static void CutCouchOf(int nMain, float fKeep)
{
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (s_remote[i].bUsed && s_remote[i].nMain == nMain && s_remote[i].pSlot)
		{
			CutCouch(i, fKeep);
			s_remote[i].NewLink();
		}
}

CXGame *CoopNetGame() { return s_pGame; }
int CoopNetCouchMain(int nSlot) { return s_nMode == 1 && nSlot > 0 && nSlot < COOP_MAX_PLAYERS && s_remote[nSlot].bUsed ? s_remote[nSlot].nMain : 0; }
int CoopNetFromSlot(CXServerSlot *pSlot) { return RemoteOf(pSlot); }
int CoopNetMySlot() { return s_nMode == 2 ? s_cl.nSlot : (s_nMode == 1 ? 0 : -1); }

bool CoopNetWho(int nSlot, string *pKey, string *pName, string *pModel)
{
	if (s_nMode != 1 || nSlot < 1 || nSlot >= COOP_MAX_PLAYERS || !s_remote[nSlot].bUsed)
		return false;
	if (pKey)
		*pKey = s_remote[nSlot].szKey;
	if (pName)
		*pName = s_remote[nSlot].szName;
	if (pModel)
		*pModel = s_remote[nSlot].szModel;
	return true;
}

bool CoopNetAway(int nSlot)
{
	return s_nMode == 1 && nSlot >= 1 && nSlot < COOP_MAX_PLAYERS && s_remote[nSlot].bUsed &&
		(!s_remote[nSlot].pSlot || !s_remote[nSlot].bCmd || CoopNetSilence(nSlot) > kQuiet);
}

// What the others read: their name, or their number.
static string ShownName(int nSlot)
{
	if (!s_remote[nSlot].szName.empty())
		return s_remote[nSlot].szName;
	char sz[16];
	_snprintf(sz, sizeof(sz), "Player %d", nSlot + 1);
	return sz;
}

bool CoopNetMissing(int nSlot, string &szName)
{
	if (s_nMode != 1 || nSlot < 1 || nSlot >= COOP_MAX_PLAYERS || !s_remote[nSlot].bUsed)
		return false;
	szName = ShownName(nSlot);
	return !CoopNetSlot(nSlot) || s_remote[nSlot].idSent == INVALID_WID;
}

void CoopNetLoading(std::vector<unsigned int> &ids, std::vector<string> &names)
{
	if (s_nMode != 1 || !s_pGame->m_pServer || !g_pCoop)
		return;
	// (four players are in: they will be refused)
	bool bRoom = false;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (!g_pCoop->GetSlot(i).bActive || (s_remote[i].bUsed && !s_remote[i].pSlot))
			bRoom = true;
	CXServer::XSlotMap &slots = s_pGame->m_pServer->GetSlotsMap();
	for (CXServer::XSlotMap::iterator it = slots.begin(); bRoom && it != slots.end(); ++it)
	{
		CXServerSlot *p = it->second;
		if (!p || p->IsLocalHost() || p->IsXServerSlotGarbage() || RemoteOf(p) >= 0)
			continue;
		bool bOld = false;
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			bOld = bOld || (s_bOldLink[i] && s_nOldLink[i] == p->GetID());
		if (bOld)
			continue;
		ids.push_back((unsigned int)p->GetID());
		names.push_back(CoopNameFromNet(p->GetName()));
	}
}

bool CoopNetIsIn(int nSlot)
{
	if (s_nMode != 1 || nSlot < 1 || nSlot >= COOP_MAX_PLAYERS)
		return false;
	const SRemote &r = s_remote[nSlot];
	return r.bUsed && r.pSlot && r.idSent != INVALID_WID && r.bCmd;
}

bool CoopNetComing(int nSlot, string &szName)
{
	if (s_nMode != 1 || nSlot < 1 || nSlot >= COOP_MAX_PLAYERS)
		return false;
	const SRemote &r = s_remote[nSlot];
	szName = ShownName(nSlot);
	return r.bUsed && r.pSlot && !r.nMain && !CoopNetIsIn(nSlot);
}

unsigned int CoopNetSlotId(int nSlot)
{
	return nSlot >= 1 && nSlot < COOP_MAX_PLAYERS && s_remote[nSlot].pSlot ? (unsigned int)s_remote[nSlot].pSlot->GetID() : 0;
}

float CoopNetSilence(int nSlot)
{
	string szName;
	if (CoopNetMissing(nSlot, szName))
		return 1000.0f;
	const SRemote &r = s_remote[nSlot];
	float f = r.fRecv > 0 ? NetNow() - r.fRecv : 0.0f;
	return f > 0 ? f : 0.0f;
}

CXServerSlot *CoopNetSlot(int nSlot)
{
	if (s_nMode != 1 || nSlot < 1 || nSlot >= COOP_MAX_PLAYERS || !s_remote[nSlot].bUsed || !s_remote[nSlot].pSlot || !s_remote[nSlot].pSlot->IsContextReady())
		return 0;
	return s_remote[nSlot].pSlot;
}

void CoopNetGetStatus(SCoopNetStatus &s)
{
	memset(&s, 0, sizeof(s));
	strncpy(s.szReason, s_cl.szStop.c_str(), sizeof(s.szReason) - 1);
	strncpy(s.szHost, s_cl.szIP.c_str(), sizeof(s.szHost) - 1);
	s.nTries = s_cl.nTries;
	s.nPlayers = CoopNetRemoteCount();
	if (s_nMode == 1)
		s.nState = 1;
	else if (s_nMode == 2)
	{
		s.nState = s_cl.bIn ? 3 : (s_cl.bWasIn ? 4 : 2);
		s.fSilent = s_cl.bIn && s_cl.fHeard > 0 ? NetNow() - s_cl.fHeard : 0.0f;
		s.bNoBody = !s_cl.bIn && s_cl.fNoBody > 0 && NetNow() - s_cl.fNoBody > 8.0f;
	}
}

// The player's own multiplayer settings: how they were before hosting, and 3 s after it
// whether they are so again (in the log; a password only by its length).
static string s_szBack;                      // as they should be again
static float  s_fBackAt = 0;                 // looked at then (0 = no)

static string OwnSettings(const char *szPass, int nMax, const char *szType, int nPort, const char *szStep)
{
	char sz[160];
	_snprintf(sz, sizeof(sz), "password of %d letters, %d players, type %s, port %d, step %s", (int)strlen(szPass), nMax, szType[0] ? szType : "none", nPort, szStep);
	sz[sizeof(sz) - 1] = 0;
	return sz;
}

static string OwnSettingsNow()
{
	ICVar *pPass = NetVar("sv_password"), *pMax = NetVar("sv_maxplayers"), *pType = NetVar("sv_ServerType"), *pPort = NetVar("sv_port"), *pStep = NetVar("g_MP_fixed_timestep");
	return OwnSettings(pPass && pPass->GetString() ? pPass->GetString() : "", pMax ? pMax->GetIVal() : 0,
		pType && pType->GetString() ? pType->GetString() : "", pPort ? pPort->GetIVal() : 0, pStep && pStep->GetString() ? pStep->GetString() : "");
}

static void CheckBack()
{
	if (s_fBackAt <= 0 || NetNow() < s_fBackAt)
		return;
	s_fBackAt = 0;
	if (s_nMode == 1)
		return;     // (hosting again already)
	string szNow = OwnSettingsNow();
	CoopTrack("SELFTEST online settings: %s - after hosting: %s (before: %s)", szNow == s_szBack ? "PASS" : "FAIL", szNow.c_str(), s_szBack.c_str());
}

// The hosted game is over: later co-op games are not open to others by themselves.
static void HostOff()
{
	s_nMode = 0;
	CoopTrack("online: settings while hosting: %s", OwnSettingsNow().c_str());
	s_szBack = OwnSettings(s_szPassword.c_str(), s_nMaxPlayers, s_szServerType.c_str(), s_nPort, s_szFixedStep.c_str());
	s_fBackAt = NetNow() + 3.0f;
	ICVar *pStep = NetVar("g_MP_fixed_timestep");
	if (pStep && !s_szFixedStep.empty())
		pStep->ForceSet(s_szFixedStep.c_str());
	if (NetVar("sv_password"))
		NetVar("sv_password")->ForceSet(s_szPassword.c_str());
	if (NetVar("sv_ServerType") && !s_szServerType.empty())
		NetVar("sv_ServerType")->ForceSet(s_szServerType.c_str());
	if (NetVar("sv_maxplayers") && s_nMaxPlayers > 0)
		NetVar("sv_maxplayers")->Set(s_nMaxPlayers);
	if (NetVar("sv_port") && s_nPort)
		NetVar("sv_port")->Set(s_nPort);
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		s_remote[i].Clear();
	CoopNetRosterClear();
	coop_online->Set("0");
}

//////////////////////////////////////////////////////////////////////
// Host: the server and its connections.
//////////////////////////////////////////////////////////////////////
// Left over from the game's own multiplayer: a password nobody is asked for here, a
// number of players that has no room for four and their old connections, a server that
// asks for an Ubi.com login. Checked all the time: coop_settings.cfg is read again after
// a level start and whenever it is saved, and set them again (344: nobody got in).
void CoopNetHostVars()
{
	if (s_nMode != 1)
		return;
	ICVar *pPass = NetVar("sv_password"), *pMax = NetVar("sv_maxplayers"), *pType = NetVar("sv_ServerType");
	bool bSet = false;
	if (pPass && pPass->GetString() && pPass->GetString()[0])
	{
		s_szPassword = pPass->GetString();
		pPass->ForceSet("");
		bSet = true;
	}
	if (pMax && pMax->GetIVal() < 8)
	{
		s_nMaxPlayers = pMax->GetIVal();
		pMax->ForceSet("8");
		bSet = true;
	}
	if (pType && pType->GetString() && stricmp(pType->GetString(), "LAN") != 0)
	{
		s_szServerType = pType->GetString();
		pType->ForceSet("LAN");
		bSet = true;
	}
	if (bSet)
		CoopTrack("online: multiplayer settings that keep others out are off while this game can be joined");
}

bool CoopNetServerStarting(bool bListen)
{
	if (s_nMode == 2)
		CoopNetUserLeft();     // a game of their own now
	bool bHost = s_pGame && !s_pGame->m_bEditor && g_pCoop && g_pCoop->IsCoopSession() && coop_online && coop_online->GetIVal();
	ICVar *pStep = NetVar("g_MP_fixed_timestep");
	if (bHost)
	{
		if (s_nMode != 1 && pStep)
			s_szFixedStep = pStep->GetString();
		ICVar *pPass = NetVar("sv_password"), *pMax = NetVar("sv_maxplayers"), *pPort = NetVar("sv_port"), *pType = NetVar("sv_ServerType");
		if (s_nMode != 1)
		{
			s_szPassword = pPass && pPass->GetString() ? pPass->GetString() : "";
			s_nPort = pPort ? pPort->GetIVal() : 0;
			s_nMaxPlayers = pMax ? pMax->GetIVal() : 0;
			s_szServerType = pType && pType->GetString() ? pType->GetString() : "";
			CoopTrack("online: settings before hosting: %s", OwnSettings(s_szPassword.c_str(), s_nMaxPlayers, s_szServerType.c_str(), s_nPort, s_szFixedStep.c_str()).c_str());
		}
		else if (pPort && s_nPort)
			pPort->Set(s_nPort);
		// (the whole team runs on the host's clock: no scheduled physics steps)
		if (pStep)
			pStep->ForceSet("0");
		if (s_nMode != 1)
			CoopNetLobby();
		s_nMode = 1;
		CoopNetHostVars();
		CoopNetLinkHook();       // (before the first packet)
		CoopNetWorldRole();      // (before the level's scripts load)
		s_cl.szStop = "";
		return true;
	}
	if (s_nMode == 1)
		HostOff();
	return bListen;
}

static int s_nOddPort = 0;       // the port this game got when the usual one was busy

void CoopNetServerUp(int nPort)
{
	s_nOddPort = 0;
	if (s_nMode != 1)
		return;
	if (s_nPort && nPort != s_nPort)
	{
		s_nOddPort = nPort;
		CoopTrack("online: port %d is busy on this PC (another copy of the game?), this game is on port %d", s_nPort, nPort);
	}
	CoopTrack("online: this co-op game can be joined (port %d)", nPort);
}

int CoopNetOddPort() { return s_nMode == 1 ? s_nOddPort : 0; }

void CoopNetServerGone()
{
	// (over a level change the new server comes at once: the mode stays)
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		if (s_remote[i].bUsed && s_remote[i].pSlot)
		{
			s_remote[i].fGoneAt = NetNow();
			s_remote[i].fKeep = kComeBackLoad;
		}
		s_remote[i].pSlot = 0;
	}
}

void CoopNetLevelChange()
{
	if (s_nMode != 1)
		return;
	CoopNetWorldNewLevel();
	CoopNetPlayersNewLevel();
	float fNow = NetNow();
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		SRemote &r = s_remote[i];
		if (!r.bUsed)
			continue;
		CXServerSlot *pSlot = r.pSlot;
		// (a load from the menu ended the server a moment ago)
		if (pSlot || fNow - r.fGoneAt < 5.0f)
			CoopNetWaitFor(i);
		r.pSlot = 0;
		r.fGoneAt = fNow;
		r.fKeep = kComeBackLoad;
		r.NewLink();
		if (pSlot && !r.nMain)
		{
			CoopTrack("online: P%d waits for the next level", i + 1);
			pSlot->Disconnect("@CoopLevel");
		}
	}
	if (s_pGame->m_pServer)
		s_pGame->m_pServer->UpdateXServerNetwork();
}

// "FCCOOP|protocol|key" in the place of the player's colour.
static void NetStall();

static bool ParseHello(const char *szColor, int &nProto, string &szKey)
{
	if (!szColor || strncmp(szColor, "FCCOOP|", 7) != 0)
		return false;
	nProto = atoi(szColor + 7);
	const char *sz = strchr(szColor + 7, '|');
	szKey = sz ? sz + 1 : "";
	return !szKey.empty();
}

bool CoopNetSlotReady(CXServerSlot *pSlot, const char *szColor, const char *szModel)
{
	if (s_nMode != 1 || !pSlot || !g_pCoop)
		return false;
	int nProto = 0;
	string szKey;
	if (!ParseHello(szColor, nProto, szKey) || nProto != kProtocol)
	{
		CoopTrack("online: %s refused, %s", pSlot->GetName(), szKey.empty() ? "the game there has no co-op mod" : "another version of the mod");
		pSlot->Disconnect("@CoopVersion");
		return true;
	}
	int n = -1;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		if (!s_remote[i].bUsed || s_remote[i].szKey != szKey)
			continue;
		// (somebody who plays at this moment has the same key: a copied game folder)
		if (s_remote[i].pSlot && s_remote[i].pSlot != pSlot && s_remote[i].fRecv > 0 && NetNow() - s_remote[i].fRecv < 1.5f)
		{
			CoopTrack("online: %s has the same key as P%d, who is playing", pSlot->GetName(), i + 1);
			szKey += "+";
			i = 0;
			continue;
		}
		n = i;
		break;
	}
	bool bBack = n >= 0;
	bool bKnown = CoopNetRosterSlot(szKey.c_str()) >= 0;
	if (!bBack)
		n = g_pCoop->JoinRemote(CoopNetRosterSlot(szKey.c_str()));
	if (n < 1)
	{
		CoopTrack("online: %s refused, four players are in", pSlot->GetName());
		pSlot->Disconnect("@CoopFull");
		return true;
	}
	SRemote &r = s_remote[n];
	bool bLost = bBack && r.fKeep == kComeBackLost;
	// (back before the old connection was given up here: it and all who share it go)
	CXServerSlot *pOld = bBack && r.pSlot != pSlot ? r.pSlot : 0;
	if (pOld)
		CutCouchOf(n, kComeBackLost);
	if (!bBack)
		r.Clear();
	r.fKeep = 0;
	r.NewLink();
	r.bRegroup = bLost;
	r.bUsed = true;
	r.pSlot = pSlot;
	r.szKey = szKey;
	r.fReady = NetNow();
	r.szModel = szModel && szModel[0] ? szModel : CoopNetRosterModel(szKey.c_str());
	r.szName = CoopNameFromNet(pSlot->GetName());
	CoopNetRosterJoined(n);
	pSlot->SetGameState(CGS_INPROGRESS);
	pSlot->m_Snapshot.SetSendPerSecond(30);
	pSlot->m_Snapshot.SetClientBitsPerSecond(8000000);
	CoopTrack("online: P%d (%s) %s, ping %d", n + 1, r.szName.c_str(), bBack ? "is back" : bKnown ? "is back, known from before" : "joined from another PC", (int)pSlot->GetPing());
	if (!bBack || bLost)
		g_pCoop->NetNotice(bKnown ? "is back" : "joined", n, r.szName.c_str());
	if (pOld)
	{
		s_nOldLink[n] = pOld->GetID();       // (not here, in the middle of a network call)
		s_bOldLink[n] = true;
	}
	return true;
}

// 0 = not in the game, -1 = there is no place, else the player's number.
static void CouchTell(CXServerSlot *pSlot, int nCouch, int nNumber)
{
	char sz[40];
	_snprintf(sz, sizeof(sz), "COOP COUCH %d %d", nCouch, nNumber);
	pSlot->SendCommand(sz);
}

// Somebody on a joined player's PC wants to play too, or stops.
static void OnCouch(int nFrom, CStream &stm)
{
	unsigned char nWhat = 0, nCouch = 0;
	string szModel;
	if (s_nMode != 1 || !g_pCoop || !stm.Read(nWhat) || !stm.Read(nCouch) || !stm.Read(szModel) || nCouch < 1 || nCouch >= COOP_MAX_PLAYERS)
		return;
	if (nFrom < 1 || nFrom >= COOP_MAX_PLAYERS || !s_remote[nFrom].bUsed || s_remote[nFrom].nMain || !s_remote[nFrom].pSlot)
		return;
	SRemote &m = s_remote[nFrom];
	char szNum[8];
	_snprintf(szNum, sizeof(szNum), "#%d", (int)nCouch + 1);
	string szKey = m.szKey + szNum, szName;
	if (!stm.Read(szName))
		szName = "";
	int n = -1;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (s_remote[i].bUsed && s_remote[i].szKey == szKey)
			n = i;
	if (nWhat == 2)
	{
		if (n > 0)
			CutCouch(n, -1.0f);          // (HostFrame takes them out)
		return;
	}
	bool bBack = n > 0;
	if (bBack && s_remote[n].fKeep < 0)
		return;                          // (left a moment ago: asked again in 2 s)
	if (bBack && s_remote[n].pSlot == m.pSlot && s_remote[n].nMain == nFrom)
	{
		CouchTell(m.pSlot, nCouch, n + 1);
		return;
	}
	bool bKnown = CoopNetRosterSlot(szKey.c_str()) >= 0;
	if (!bBack)
	{
		if (g_pCoop->NetSceneUp())
			return;                      // (they ask again)
		n = g_pCoop->JoinRemote(CoopNetRosterSlot(szKey.c_str()));
		if (n < 1)
		{
			CouchTell(m.pSlot, nCouch, -1);
			return;
		}
		s_remote[n].Clear();
	}
	SRemote &r = s_remote[n];
	r.fKeep = 0;
	r.NewLink();
	r.bUsed = true;
	r.pSlot = m.pSlot;
	r.nMain = nFrom;
	r.nCouch = nCouch;
	r.szKey = szKey;
	r.fReady = NetNow();
	r.szModel = !szModel.empty() ? szModel : string(CoopNetRosterModel(szKey.c_str()));
	r.szName = CoopNameFromNet(szName.c_str());
	CoopNetRosterJoined(n);
	CoopNetTextClear(n);
	CouchTell(r.pSlot, nCouch, n + 1);
	CoopTrack("online: P%d %s on P%d's PC", n + 1, bBack ? "is back" : "joined", nFrom + 1);
	if (!bBack)
		g_pCoop->NetNotice(bKnown ? "is back" : "joined", n, r.szName.c_str());
}

void CoopNetSlotGone(CXServerSlot *pSlot, const char *szCause)
{
	int n = RemoteOf(pSlot);
	if (n < 0)
		return;
	SRemote &r = s_remote[n];
	bool bQuit = szCause && (strstr(szCause, "UserDisconnected") || strstr(szCause, "ClientHasQuit"));
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)      // (with them the others who play on their PC)
	{
		SRemote &c = s_remote[i];
		if (i != n && (!c.bUsed || c.nMain != n))
			continue;
		c.pSlot = 0;
		c.fGoneAt = NetNow();
		c.fKeep = bQuit ? -1.0f : kComeBackLost;
		c.NewLink();
	}
	// They ended it themselves: their body goes at once (HostFrame, not in the
	// middle of a network call). Else it stands there, unhurt, until they are back.
	if (bQuit)
	{
		CoopTrack("online: P%d (%s) leaves (%s)", n + 1, r.szName.c_str(), szCause);
		return;
	}
	CoopTrack("online: P%d (%s) lost the connection (%s), their place is kept for %.0f s", n + 1, r.szName.c_str(), szCause ? szCause : "", r.fKeep);
	if (g_pCoop)
		g_pCoop->NetNotice("lost the connection", n, r.szName.c_str());
}

static bool s_bOver = false;                 // the host ends the game: that is what the others read
void CoopNetHostEnds(bool bEnds) { s_bOver = bEnds; }

void CoopNetForget(int nSlot)
{
	if (nSlot < 1 || nSlot >= COOP_MAX_PLAYERS || !s_remote[nSlot].bUsed)
		return;
	CXServerSlot *pSlot = s_remote[nSlot].pSlot;
	int nCouch = s_remote[nSlot].nMain ? s_remote[nSlot].nCouch : 0;
	if (!nCouch)
		CutCouchOf(nSlot, -1.0f);            // (the others there go with them)
	s_remote[nSlot].Clear();
	if (pSlot && nCouch)
	{
		CouchTell(pSlot, nCouch, 0);
		pSlot->CoopDrives(0, nSlot);
		pSlot->CoopGun(0, nSlot);
	}
	else if (pSlot)
		pSlot->Disconnect(CoopNetEnding() ? "@CoopEnd" : s_bOver ? "@CoopOver" : "@CoopLeft");
}

const char *CoopNetModel(int nSlot)
{
	if (nSlot < 1 || nSlot >= COOP_MAX_PLAYERS || !s_remote[nSlot].bUsed || s_remote[nSlot].szModel.empty())
		return 0;
	return s_remote[nSlot].szModel.c_str();
}

void CoopNetSetModel(int nSlot, const char *szModel)
{
	if (s_nMode != 1 || nSlot < 1 || nSlot >= COOP_MAX_PLAYERS || !s_remote[nSlot].bUsed)
		return;
	s_remote[nSlot].szModel = szModel;
	CoopNetRosterJoined(nSlot);      // (kept with the player, also in the save)
}

void CoopNetSetName(int nSlot, const char *szName)
{
	if (s_nMode != 1 || nSlot < 1 || nSlot >= COOP_MAX_PLAYERS || !s_remote[nSlot].bUsed || s_remote[nSlot].szName == szName)
		return;
	s_remote[nSlot].szName = szName;
	CoopNetRosterJoined(nSlot);      // (as the skin)
}

// Two seconds after somebody was put somewhere, on both PCs: do they swim, stand or hang in the air?
static float s_fWaterSaid[COOP_MAX_PLAYERS];

static void WaterReport(int nSlot, CPlayer *pPlayer)
{
	if (!s_fWaterSaid[nSlot] || NetNow() < s_fWaterSaid[nSlot] || !pPlayer || !pPlayer->GetEntity())
		return;
	s_fWaterSaid[nSlot] = 0;
	IEntity *pEnt = pPlayer->GetEntity();
	Vec3 v = pEnt->GetPos();
	pe_status_living sl;
	bool bLiving = pEnt->GetPhysics() && pEnt->GetPhysics()->GetStatus(&sl);
	float fWater = s_pGame->GetSystem()->GetI3DEngine()->GetWaterLevel(&v);
	CoopTrack("online: %s 2 s later at %.1f %.1f %.1f, %s, %.2f m of water%s", s_nMode == 1 ? "their body" : "my body", v.x, v.y, v.z,
		pPlayer->IsSwimming() ? "swims" : !bLiving ? "no physics" : sl.bFlying ? "in the air" : "stands", fWater > -1000.0f ? fWater - v.z : 0.0f,
		bLiving && sl.pGroundCollider ? ", on something solid" : "");
}

static void NewPlace(int nSlot, IEntity *pEnt)
{
	SRemote &r = s_remote[nSlot];
	if (!r.pSlot)
		return;
	if (++r.nTpSeq == 0)
		r.nTpSeq = 1;
	Vec3 v = pEnt->GetPos();
	char sz[128];
	char szTo[24] = "TP";
	if (r.nMain)
		_snprintf(szTo, sizeof(szTo), "CTP %d", r.nCouch);
	_snprintf(sz, sizeof(sz), "COOP %s %d %.3f %.3f %.3f %.1f", szTo, (int)r.nTpSeq, v.x, v.y, v.z, r.bFirstTp ? pEnt->GetAngles().z : -1000.0f);
	r.bFirstTp = false;
	r.pSlot->SendCommand(sz);
	s_fWaterSaid[nSlot] = NetNow() + 2.0f;
	CoopTrack("online: P%d is put at %.1f %.1f %.1f", nSlot + 1, v.x, v.y, v.z);
}

// Their bodies: a new one (spawn, load, revive) is told to their game.
void CoopNetHostFrame()
{
	if (s_nMode != 1 || !s_pGame->m_pServer || !g_pCoop)
		return;
	NetStall();                  // (first: 416 said "P2 is not answering" after its own standstill)
	CoopNetHostVars();
	float fNow = NetNow();
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		if (!s_bOldLink[i])
			continue;
		s_bOldLink[i] = false;
		CXServer::XSlotMap &slots = s_pGame->m_pServer->GetSlotsMap();
		for (CXServer::XSlotMap::iterator it = slots.begin(); it != slots.end(); ++it)
			if (it->second && it->second->GetID() == s_nOldLink[i] && !it->second->IsLocalHost() && !it->second->IsXServerSlotGarbage() && RemoteOf(it->second) < 0)
			{
				CoopTrack("online: P%d's old connection is closed", i + 1);
				it->second->Disconnect("@CoopLevel");
				break;
			}
	}
	// A game that was closed while it still loaded the level: its connection stays for ever.
	static float s_fHalfNext = 0, s_fHalf[256];
	if (fNow >= s_fHalfNext || s_fHalfNext - fNow > 5.0f)
	{
		s_fHalfNext = fNow + 1.0f;
		bool bHalf[256];
		memset(bHalf, 0, sizeof(bHalf));
		CXServerSlot *pStale = 0;
		CXServer::XSlotMap &slots = s_pGame->m_pServer->GetSlotsMap();
		for (CXServer::XSlotMap::iterator it = slots.begin(); it != slots.end(); ++it)
		{
			CXServerSlot *p = it->second;
			if (!p || p->IsLocalHost() || p->IsXServerSlotGarbage() || RemoteOf(p) >= 0)
				continue;
			int id = p->GetID();
			bHalf[id] = true;
			if (s_fHalf[id] <= 0 || s_fHalf[id] > fNow)
			{
				s_fHalf[id] = max(fNow, 0.001f);
				CoopTrack("online: connection %d is there and loads the level", id);
			}
			else if (fNow - s_fHalf[id] > kHalfIn)
				pStale = p;
		}
		for (int k = 0; k < 256; k++)
			if (!bHalf[k])
			{
				if (s_fHalf[k] > 0)
					CoopTrack("online: connection %d is in the game or gone, after %.0f s", k, fNow - s_fHalf[k]);
				s_fHalf[k] = 0;
			}
		if (pStale)
		{
			CoopTrack("online: connection %d never got into the game in %.0f s: closed", (int)pStale->GetID(), kHalfIn);
			pStale->Disconnect("@ClientTimeout");
		}
	}
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		SRemote &r = s_remote[i];
		if (!r.bUsed)
			continue;
		if (r.nMain && !s_remote[r.nMain].bUsed)
		{
			r.pSlot = 0;                 // (the PC they played on is out of the game)
			r.fKeep = -1.0f;
			r.fGoneAt = fNow;
		}
		if (!r.pSlot)
		{
			if (fNow - r.fGoneAt > r.fKeep)
			{
				if (r.fKeep > 0)
					CoopTrack("online: P%d (%s) did not come back", i + 1, r.szName.c_str());
				string szName = r.szName;
				g_pCoop->Leave(i);
				g_pCoop->NetNotice("left", i, szName.c_str());
			}
			continue;
		}
		// (the game's own check for this is for multiplayer games only)
		float fSilent = fNow - max(max(r.fRecv, r.fReady), r.fHeard);
		if (fSilent > kSilent)
		{
			CoopTrack("online: nothing from P%d for %.0f s", i + 1, fSilent);
			if (r.nMain)
			{
				if (fNow - s_remote[r.nMain].fRecv < 2.0f)   // (else the whole PC is silent: its first player's turn)
				{
					CXServerSlot *pTheirs = r.pSlot;
					CutCouch(i, -1.0f);
					CouchTell(pTheirs, r.nCouch, 0);
				}
				continue;
			}
			r.pSlot->Disconnect("@ClientTimeout");
			if (r.pSlot)
				CoopNetSlotGone(r.pSlot, "silent");
			continue;
		}
		if (!r.nMain && r.fRecv > 0)
		{
			if (!r.bQuiet && fSilent > 8.0f)
			{
				r.bQuiet = true;
				CoopTrack("online: P%d's game is not answering", i + 1);
				g_pCoop->NetNotice("is not answering", i, r.szName.c_str());
			}
			else if (r.bQuiet && fSilent < 1.0f)
			{
				r.bQuiet = false;
				CoopTrack("online: P%d's game answers again", i + 1);
			}
		}
		EntityId id = g_pCoop->GetSlot(i).id;
		if (id != INVALID_WID && id != r.idSent && NetPlayer(NetEntity(id)))
		{
			r.idSent = id;
			r.bLast = false;
			if (r.nMain)
			{
				r.fAgain = fNow + 1.5f;
				CouchTell(r.pSlot, r.nCouch, i + 1);
				CoopTrack("online: P%d's body is entity %d", i + 1, (int)id);
				g_pCoop->NetTeamDirty();
				continue;
			}
			r.pSlot->SetPlayerID(id);
			char szYou[32];
			_snprintf(szYou, sizeof(szYou), "COOP YOU %d", i + 1);
			r.pSlot->SendCommand(szYou);
			CoopTrack("online: P%d's body is entity %d", i + 1, (int)id);
			CoopNetTellJoined(i);
			if (r.bRegroup)
				g_pCoop->NetRegroup(i);
			r.bRegroup = false;
		}
		if (r.fAgain > 0 && (fNow >= r.fAgain || r.fAgain - fNow > 5.0f))
		{
			r.fAgain = 0;
			CoopNetPlayersCouch(i);
			CoopNetWorldCouch(i);
		}
	}
	// Everybody and every vehicle goes into the snapshots. (Level entities are
	// left out by the game: in its multiplayer levels nothing of them moves.)
	static float s_fNext = 0;
	if (fNow < s_fNext && s_fNext - fNow < 2.0f)
		return;
	s_fNext = fNow + 1.0f;
	IEntityItPtr pIt = s_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		if (pE->IsGarbage())
			continue;
		if (!pE->GetContainer())
		{
			// (the loader of a checkpoint makes them all present: they took the enemies'
			// place in the packets, and CoopNetWorld.cpp left them alone)
			if (pE->GetNetPresence() && s_pGame->m_pServer->m_pISystem->IsLevelEntity(pE->GetId()))
				pE->SetNetPresence(false);
			continue;
		}
		if (pE->GetNetPresence())
			continue;
		CVehicle *pVeh = 0;
		CPlayer *pPlayer = NetPlayer(pE);
		if (pPlayer ? g_pCoop->NetBodyMaySend(pE, pPlayer) : (pE->GetContainer()->QueryContainerInterface(CIT_IVEHICLE, (void **)&pVeh) && pVeh))
			pE->SetNetPresence(true);
	}
}

//////////////////////////////////////////////////////////////////////
// Commands.
//////////////////////////////////////////////////////////////////////
static const int s_heldActions[] = { ACTION_MOVE_LEFT, ACTION_MOVE_RIGHT, ACTION_MOVE_FORWARD, ACTION_MOVE_BACKWARD, ACTION_MOVEMODE,
	ACTION_FIRE0, ACTION_TURNLR, ACTION_TURNUD, ACTION_WALK, ACTION_LEANRIGHT, ACTION_LEANLEFT, ACTION_HOLDBREATH, ACTION_CONCENTRATION,
	ACTION_RUNSPRINT };

static void HeldMask(unsigned int nMask[2])
{
	CXEntityProcessingCmd c;
	for (int i = 0; i < (int)(sizeof(s_heldActions) / sizeof(s_heldActions[0])); i++)
		c.AddAction(s_heldActions[i]);
	nMask[0] = c.m_nActionFlags[0];
	nMask[1] = c.m_nActionFlags[1];
}

void CoopNetWritePlayer(CStream &stm, SCoopNetHist &h, CXEntityProcessingCmd &cmd, CPlayer *pPlayer, unsigned char nTpAck, bool bUse)
{
	CXEntityProcessingCmd c = cmd;
	c.RemoveAction(ACTION_ZOOM_TOGGLE);      // (said by the aim bit)
	c.RemoveAction(ACTION_SCORE_BOARD);
	c.RemoveAction(ACTION_CHANGE_VIEW);      // (F1 changes the picture on this PC only)
	for (int k = 2; k > 0; k--)
	{
		h.nHist[k][0] = h.nHist[k - 1][0];
		h.nHist[k][1] = h.nHist[k - 1][1];
	}
	h.nHist[0][0] = c.m_nActionFlags[0];
	h.nHist[0][1] = c.m_nActionFlags[1];
	h.nSeq++;
	IEntity *pEnt = pPlayer->GetEntity();
	pe_status_dynamics sd;
	Vec3 vVel(0, 0, 0);
	if (pEnt->GetPhysics() && pEnt->GetPhysics()->GetStatus(&sd))
		vVel = sd.v;
	stm.Write((unsigned char)kCmdMagic);
	stm.Write(h.nSeq);
	for (int k = 0; k < 3; k++)
	{
		stm.Write(h.nHist[k][0]);
		stm.Write(h.nHist[k][1]);
	}
	Vec3 vAng = cmd.GetDeltaAngles();
	stm.Write(vAng);
	stm.Write(pPlayer->GetWalkParams().fCurrLean);
	stm.Write(Vec3(pEnt->GetPos()));
	stm.Write(vVel);
	stm.Write(nTpAck);
	stm.Write((bool)(pPlayer->m_stats.aiming != 0));
	stm.Write(bUse);
}

void CoopNetWriteCmd(CStream &stm, CXEntityProcessingCmd &cmd, CPlayer *pPlayer)
{
	if (s_nMode != 2 || !pPlayer || !pPlayer->GetEntity())
		return;
	stm.Write(CoopNetTeamSeq());
	stm.Write((unsigned char)(g_pCoop ? g_pCoop->NetLimpMask() : 0));
	CoopNetWritePlayer(stm, s_cl.hist, cmd, pPlayer, s_cl.nTpAck, g_pCoop && g_pCoop->NetUseHeld());
	CoopNetDriveWrite(stm, pPlayer);
	CoopNetCouchWrite(stm);
}

// One player's part of a packet. False: not to be understood.
static bool ReadPlayer(int n, CStream &stm, unsigned int nTeam, unsigned char nLimp, bool &bNew)
{
	bNew = false;
	unsigned char nMagic = 0, nAck = 0;
	if (!stm.Read(nMagic) || nMagic != kCmdMagic)
		return false;
	unsigned int nSeq = 0, h[3][2];
	Vec3 vAng, vPos, vVel;
	float fLean = 0;
	bool bAim = false;
	stm.Read(nSeq);
	for (int k = 0; k < 3; k++)
	{
		stm.Read(h[k][0]);
		stm.Read(h[k][1]);
	}
	stm.Read(vAng);
	stm.Read(fLean);
	stm.Read(vPos);
	stm.Read(vVel);
	stm.Read(nAck);
	stm.Read(bAim);
	bool bUse = false;
	if (!stm.Read(bUse))
		return false;
	SRemote &r = s_remote[n];
	if (r.bCmd && nSeq <= r.nSeq)
		return true;                         // late or twice
	bNew = true;
	if (!r.bCmd && r.nMain)
		r.fAgain = NetNow() + 0.2f;          // (their PC has the body now)
	unsigned int nNew = r.bCmd ? nSeq - r.nSeq : 1;
	for (unsigned int k = 0; k < 3 && k < nNew; k++)
	{
		r.nPend[0] |= h[k][0];
		r.nPend[1] |= h[k][1];
	}
	r.nSeq = nSeq;
	r.bCmd = true;
	r.nHeld[0] = h[0][0];
	r.nHeld[1] = h[0][1];
	r.vAng = vAng;
	r.fLean = fLean;
	r.vPos = vPos;
	r.vVel = vVel;
	r.bPos = true;
	r.bAim = bAim;
	r.nTpAck = nAck;
	if (r.fRecv > 0)
		r.fLate = max(r.fLate, NetNow() - r.fRecv);
	r.fRecv = NetNow();
	r.nGot++;
	CoopNetGuestState(n, nTeam, nLimp, bUse);
	return true;
}

// Host: any message came from that player's PC.
void CoopNetHeardFrom(int nSlot)
{
	if (nSlot > 0 && nSlot < COOP_MAX_PLAYERS)
		s_remote[nSlot].fHeard = NetNow();
}

void CoopNetReadCmd(CXServerSlot *pSlot, CStream &stm)
{
	int n = RemoteOf(pSlot);
	if (n < 0)
		return;
	unsigned int nTeam = 0;
	unsigned char nLimp = 0, nCouch = 0;
	bool bNew = false;
	stm.Read(nTeam);
	if (!stm.Read(nLimp) || !ReadPlayer(n, stm, nTeam, nLimp, bNew) || !bNew)
		return;
	CoopNetDriveRead(n, stm, pSlot);
	// The others who play on that PC.
	if (!stm.Read(nCouch))
		return;
	for (int k = 0; k < nCouch && k < COOP_MAX_PLAYERS; k++)
	{
		unsigned char i = 0;
		bool bBody = false;
		if (!stm.Read(i) || !stm.Read(bBody) || i < 1 || i >= COOP_MAX_PLAYERS)
			return;
		if (!s_remote[i].bUsed || s_remote[i].nMain != n || s_remote[i].pSlot != pSlot)
			return;                          // (out by now, they do not know it yet)
		if (!bBody)
		{
			s_remote[i].fRecv = NetNow();
			CoopNetGuestState(i, nTeam, nLimp, false);
			continue;
		}
		if (!ReadPlayer(i, stm, nTeam, nLimp, bNew) || !bNew)
			return;
		CoopNetDriveRead(i, stm, pSlot);
	}
}

bool CoopNetBuildCmd(int nSlot, CXEntityProcessingCmd &cmd, bool &bAiming)
{
	SRemote &r = s_remote[nSlot];
	bAiming = false;
	if (!r.bUsed || !r.bCmd)
		return false;
	unsigned int nMask[2];
	HeldMask(nMask);
	bool bFresh = NetNow() - r.fRecv < 0.5f;     // nothing heard: they let go of everything
	for (int k = 0; k < 2; k++)
	{
		cmd.m_nActionFlags[k] = r.nPend[k] | (bFresh ? (r.nHeld[k] & nMask[k]) : 0);
		r.nPend[k] = 0;
	}
	cmd.GetDeltaAngles() = r.vAng;
	cmd.SetLeaning(r.fLean);
	bAiming = bFresh && r.bAim;
	return true;
}

// Before the players are moved: whoever rides along, and their camera, is on the
// vehicle where it is in this frame.
void CoopNetBeforeMove(int nSlot, CPlayer *pPlayer)
{
	SRemote &r = s_remote[nSlot];
	IEntity *pEnt = pPlayer ? pPlayer->GetEntity() : 0;
	if (pEnt && r.bUsed && r.pSlot && r.idSent == pEnt->GetId())
		CoopNetDriveApply(nSlot, pPlayer, r.pSlot);
}

void CoopNetTellPlace(int nSlot)
{
	s_remote[nSlot].bLast = false;
}

void CoopNetAfterMove(int nSlot, CPlayer *pPlayer, bool bFree)
{
	SRemote &r = s_remote[nSlot];
	IEntity *pEnt = pPlayer ? pPlayer->GetEntity() : 0;
	if (!pEnt || !r.bUsed || !r.pSlot || r.idSent != pEnt->GetId())
		return;
	if (!bFree)
	{
		r.bLast = false;         // (they are told their place when they are free again)
		return;
	}
	Vec3 vNow = pEnt->GetPos();
	// Moved by the host (beside a vehicle, out of the scenery: often only 1 to 2 m), not by
	// walking or falling: told, or their next command puts them back (run 366, Humvee14).
	// (after a hole in the connection they walk its whole length in one frame: that is no move by the host)
	float fStep = min(max(max(NetNow() - r.fLastAt, 0.0f), r.fLate), 1.0f);
	r.fLate = 0;
	if (!r.bLast || (vNow - r.vLast).Length() > min(kJump, 0.8f + 25.0f * fStep))
		NewPlace(nSlot, pEnt);
	r.bLast = true;
	r.fLastAt = NetNow();
	float fAge = NetNow() - r.fRecv;
	if (r.bPos && r.nTpAck == r.nTpSeq && fAge >= 0 && fAge < 1.0f)
	{
		Vec3 vWant = r.vPos + r.vVel * min(fAge, 0.15f);
		float fOff = (vWant - vNow).Length();
		if (fOff > r.fMaxDrift)
			r.fMaxDrift = fOff;
		// (no way there on foot: their PC has lost its body's place, 429. Followed, the host's own body was
		// gone too, outside the map, and the level killed the team. They are told their place again.)
		static float s_fFarSaid[COOP_MAX_PLAYERS];
		if (!CoopNetRealPlace(vWant) || fOff > 100.0f)
		{
			if (NetNow() - s_fFarSaid[nSlot] > 1.0f || NetNow() < s_fFarSaid[nSlot])
			{
				s_fFarSaid[nSlot] = NetNow();
				CoopTrack("online: P%d's PC has them at %.1f %.1f %.1f, %.0f m from here: not followed", nSlot + 1, vWant.x, vWant.y, vWant.z, fOff);
				NewPlace(nSlot, pEnt);
			}
		}
		else if (fOff > kMaxDrift)
		{
			pEnt->SetPos(vWant);
			vNow = vWant;
			r.nPutRight++;
		}
	}
	r.vLast = vNow;
	WaterReport(nSlot, pPlayer);
}

//////////////////////////////////////////////////////////////////////
// Client.
//////////////////////////////////////////////////////////////////////
// Who this copy of the game is, the same every time (coop_player.id): the host
// gives them their player back. A folder copied to another PC is somebody else,
// so the PC's name is mixed in (only a number made from it is sent).
const char *CoopNetHello()
{
	static char s_sz[64];
	if (!s_sz[0])
	{
		unsigned a = 0, b = 0;
		FILE *f = fopen(CoopFileName("coop_player", ".id"), "rt");
		bool bRead = f && fscanf(f, "%8x%8x", &a, &b) == 2;
		if (f)
			fclose(f);
		if (!bRead)
		{
			LARGE_INTEGER li;
			QueryPerformanceCounter(&li);
			a = (unsigned)li.LowPart ^ (unsigned)time(0) * 2654435761u;
			b = (unsigned)GetTickCount() * 2654435761u ^ (unsigned)GetCurrentProcessId() * 40503u;
			f = fopen(CoopFileName("coop_player", ".id"), "wt");
			if (f)
			{
				fprintf(f, "%08x%08x\n", a, b);
				fclose(f);
			}
			else
				CoopTrack("error: online: coop_player.id cannot be written, the host will not know this player next time");
		}
		char szPC[64] = "";
		DWORD nLen = sizeof(szPC);
		GetComputerNameA(szPC, &nLen);
		unsigned h = 2166136261u;
		for (const char *p = szPC; *p; p++)
			h = (h ^ (unsigned char)*p) * 16777619u;
		_snprintf(s_sz, sizeof(s_sz), "FCCOOP|%d|%08x%08x%08x", kProtocol, a, b, h);
		s_sz[sizeof(s_sz) - 1] = 0;
	}
	return s_sz;
}

// While the host does not answer: the game's own "Connecting to ..." window says what is going
// on, how long we still wait, and that CANCEL leads back to the menu. (405: only "Connecting to
// Server" for minutes after the host's game was killed.)
static bool  s_bHostBox = false;
static float s_fHostBoxAt = 0;

static void HostBoxDone()
{
	if (s_bHostBox)
		NetScript("if (UI and UI.ProgressBoxDone) then UI.ProgressBoxDone(); UI.bConnectingProgress = nil; end");
	s_bHostBox = false;
}

static void HostBox()
{
	float fNow = NetNow();
	bool bShow = s_pGame->m_bMenuOverlay && !s_cl.bIn && (!s_pGame->m_pClient || s_cl.fTryAt > 0) && (s_cl.bWasIn || s_cl.nTries >= 2) &&
		!s_pGame->IsLoadingLevelFromFile() && !(g_pCoop && g_pCoop->IsMenuOpen());
	if (!bShow)
	{
		// (answered: the game closes the window itself)
		if (s_bHostBox && s_pGame->m_pClient && s_cl.fTryAt > 0)
			HostBoxDone();
		s_bHostBox = false;
		return;
	}
	if (s_bHostBox && fNow >= s_fHostBoxAt && fNow - s_fHostBoxAt < 1.0f)
		return;
	if (!s_bHostBox)
		CoopTrack("online: told the player that the host does not answer (%s, try %d)", s_cl.bWasIn ? "was in the game" : "never in", s_cl.nTries);
	s_bHostBox = true;
	s_fHostBoxAt = fNow;
	char szText[400], sz[900];
	if (!s_cl.bWasIn)
		_snprintf(szText, sizeof(szText), "No answer from the host yet (try %d).\\n\\nIs the address right, and does the host's game run?\\n\\nCANCEL: back to the menu.", s_cl.nTries);
	else if (s_cl.fWaitUntil > 0)
		_snprintf(szText, sizeof(szText), "The connection to the host was lost, or the host's game has ended.\\n\\nYou are back in by yourself when it runs again (waiting %d s more).\\n\\nCANCEL: back to the menu.",
			(int)max(0.0f, s_cl.fWaitUntil - fNow));
	else
		_snprintf(szText, sizeof(szText), "The host's game loads.\\n\\nYou are back in by yourself.\\n\\nCANCEL: back to the menu.");
	szText[sizeof(szText) - 1] = 0;
	_snprintf(sz, sizeof(sz), "if (UI and UI.ProgressBox and CancelConnectProc) then local t = \"%s\"; local g = UI.PageProgressDialog.GUI; "
		"if (UI:IsScreenActive(\"ProgressDialog\") == 1 and g.border01 and g.border01.Label) then g.border01.Title:SetText(\"Waiting for the host\"); g.border01.Label:SetText(t); UI.PageProgressDialog.OnCancel = CancelConnectProc; "
		"else UI:DeactivateScreen(\"MessageDialog\"); UI.ProgressBox(\"Waiting for the host\", t, CancelConnectProc); end; UI.bConnectingProgress = 1; end", szText);
	sz[sizeof(sz) - 1] = 0;
	NetScript(sz);
}

static void ClientOff(const char *szWhy)
{
	if (s_nMode != 2)
		return;
	// (leaving on purpose comes here first: CoopNetDisconnected has nothing left to do then.
	// The gun they had stood at held them again when they came back.)
	CoopNetWorldGone();
	s_nMode = 0;
	s_cl.bWant = false;
	s_cl.bTp = false;
	s_cl.bIn = s_cl.bWasIn = false;
	s_cl.fHostGone = 0;
	s_cl.nSlot = -1;
	CoopNetCouchClear();
	s_cl.szStop = szWhy;
	ICVar *pAI = NetVar("ai_systemupdate");
	if (s_cl.bAI && pAI)
		pAI->ForceSet(s_cl.szAI.c_str());
	s_cl.bAI = false;
	HostBoxDone();
	CoopTrack("online: not in the other game any more (%s)", szWhy);
}

void CoopNetUserLeft()
{
	ClientOff("left");
}

void CoopNetDisconnected(const char *szCause)
{
	if (s_nMode != 2)
		return;
	if (!szCause)
		szCause = "";
	CoopTrack("online: connection ended: %s", szCause);
	CoopNetWorldGone();
	CoopNetCouchLost();
	s_cl.bTp = false;
	s_cl.bIn = false;
	if (CoopNetCampaignOver(szCause))
	{
		ClientOff("left");                   // (no failure: the credits)
		return;
	}
	// The host quit, crashed or picks another save: we wait for them, till the player here
	// has enough of it (LEAVE THE GAME on the online page).
	if (s_cl.bWasIn && !strstr(szCause, "CoopLevel"))
	{
		// (each try that fails comes here too: the time counts from the first)
		if (s_cl.fWaitUntil <= 0)
		{
			s_cl.nTries = 0;
			s_cl.fWaitUntil = NetNow() + kHostAway;
		}
	}
	bool bEnd = strstr(szCause, "CoopVersion") || strstr(szCause, "CoopFull") || strstr(szCause, "CoopLeft") || strstr(szCause, "CoopOver") ||
		strstr(szCause, "Kicked") || strstr(szCause, "VersionError");
	if (bEnd)
	{
		ClientOff(szCause);
		return;
	}
	// (the server says the same for a checkpoint load, a new level and the end of the game)
	if (strstr(szCause, "ServerShutdown") && !s_cl.bWasIn)
	{
		s_cl.nTries = 0;
		s_cl.fHostGone = NetNow() + kHostLoads;
		CoopTrack("online: the host's game ended while I came in: a load, or for good? Trying again for %.0f s", kHostLoads);
	}
	if (strstr(szCause, "CoopLevel"))
		s_cl.nTries = 0;                     // the host changes the level: wait for it
	s_cl.fNextTry = NetNow() + 3.0f;
}

bool CoopNetCommand(const char *szCmd)
{
	if (!szCmd || strncmp(szCmd, "COOP ", 5) != 0)
		return false;
	if (s_nMode != 2 || CoopNetCouchCommand(szCmd))
		return true;
	int nSeq = 0;
	float x, y, z, yaw;
	if (sscanf(szCmd, "COOP YOU %d", &nSeq) == 1)
	{
		s_cl.nSlot = nSeq - 1;
		CoopTrack("online: I am player %d", nSeq);
		return true;
	}
	if (sscanf(szCmd, "COOP TP %d %f %f %f %f", &nSeq, &x, &y, &z, &yaw) == 5)
	{
		s_cl.bTp = true;
		s_cl.nTpSeq = (BYTE)nSeq;
		s_cl.vTp = Vec3(x, y, z);
		s_cl.bTpYaw = yaw > -999.0f;
		s_cl.fTpYaw = yaw;
		if (s_pGame->m_pClient)
			CoopNetEndMyRide(s_pGame->m_pClient->GetPlayerId());   // (now: a new ride may follow at once)
	}
	return true;
}

void CoopNetHeard(int nMsg, bool bOk)
{
	if (s_nMode != 2)
		return;
	s_cl.fHeard = NetNow();
	s_cl.nMsgs++;
	if (!bOk && s_cl.nBad++ < 20)
		CoopTrack("error: message %d from the host cannot be read (after %d)", nMsg, s_cl.nLastMsg);
	s_cl.nLastMsg = nMsg;
}

// A client without a body asks: the host is there too. (Nothing else may be sent then.)
static void OnAlive(int nFrom, CStream &stm)
{
	if (s_nMode != 1)
		return;
	CStream out;
	out.Write(true);
	CoopNetSend(nFrom, eNetAlive, out);
}

float CoopNetHostQuiet()
{
	return s_cl.fHeard > 0 ? max(0.0f, NetNow() - s_cl.fHeard) : 1000.0f;
}

// This game stood still (ALT+TAB in fullscreen, the PC slept, a long load). What the
// others sent meanwhile is not read yet: that time does not count as their silence.
static void NetStall()
{
	static float s_fLast = 0;
	float fNow = NetNow(), fGap = fNow - s_fLast;
	s_fLast = fNow;
	if (fGap < kStall || !s_nMode)
		return;
	CoopTrack("online: this game stood still for %.1f s", fGap);
	for (int i = 1; i < COOP_MAX_PLAYERS && s_nMode == 1; i++)
	{
		SRemote &r = s_remote[i];
		if (r.fRecv > 0)
			r.fRecv += fGap;
		if (r.fHeard > 0)
			r.fHeard += fGap;
		r.fReady += fGap;
		r.fGoneAt += fGap;
	}
	if (s_nMode == 2)
	{
		if (s_cl.fHeard > 0)
			s_cl.fHeard += fGap;
		if (s_cl.fNoBody > 0)
			s_cl.fNoBody += fGap;
		if (s_cl.fTryAt > 0)
			s_cl.fTryAt += fGap;
		if (s_cl.fHostGone > 0)
			s_cl.fHostGone += fGap;
	}
}

static void ClientConnect()
{
	s_cl.fHeard = s_cl.fNoBody = 0;
	s_cl.nMsgs = s_cl.nBad = 0;
	s_cl.nLastMsg = -1;
	s_cl.nTries++;
	s_cl.fTryAt = max(NetNow(), 0.001f);
	s_cl.hist.Clear();
	CoopNetTextClear(-1);
	CoopNetLinkNew();
	s_cl.bTp = false;
	s_cl.nTpSeq = s_cl.nTpAck = 0;
	// (the host's game takes the next port when the usual one is busy: every third try goes there)
	bool bPort = s_cl.szIP.find(':') != string::npos;
	s_cl.bNextPort = !bPort && (s_cl.nTries % 3 == 0) != s_cl.bPortOk;
	CoopTrack("online: connecting to the host, try %d%s", s_cl.nTries, s_cl.bNextPort ? ", the next port" : "");
	char sz[160];
	_snprintf(sz, sizeof(sz), "Game:Connect(\"%s%s\", 0, 0);", s_cl.szIP.c_str(), s_cl.bNextPort ? ":49002" : "");
	sz[sizeof(sz) - 1] = 0;
	NetScript(sz);
}

static void ClientFrame()
{
	float fNow = NetNow();
	if (s_pGame->m_pServer)
		return;
	HostBox();
	if (!s_pGame->m_pClient)
	{
		if (!s_cl.bWant || fNow < s_cl.fNextTry)
			return;
		if (s_cl.fHostGone > 0 && fNow > s_cl.fHostGone)
		{
			ClientOff("@ServerShutdown");
			return;
		}
		if (s_cl.fWaitUntil > 0 ? fNow > s_cl.fWaitUntil : s_cl.nTries >= 40)
		{
			ClientOff(s_cl.bWasIn ? "@ServerTimeout" : "no answer from the host");
			return;
		}
		s_cl.fNextTry = fNow + 5.0f;
		ClientConnect();
		return;
	}
	if (s_cl.fTryAt > fNow)
		s_cl.fTryAt = max(fNow, 0.001f);
	if (s_cl.fTryAt > 0 && fNow - s_cl.fTryAt > kNoStart && !s_pGame->IsLoadingLevelFromFile())
	{
		CoopTrack("online: the connection start hangs, once more");
		s_cl.fTryAt = 0;
		s_pGame->m_pClient->XDisconnect("@ConnectionTimeout");
		return;
	}
	// The enemies think on the host only.
	ICVar *pAI = NetVar("ai_systemupdate");
	if (pAI && !s_cl.bAI)
	{
		s_cl.szAI = pAI->GetString();
		s_cl.bAI = true;
		pAI->ForceSet("0");
	}
	IEntity *pMe = s_pGame->m_pClient->IsConnected() ? NetEntity(s_pGame->m_pClient->GetPlayerId()) : 0;
	bool bWasIn = s_cl.bIn;
	s_cl.bIn = pMe && NetPlayer(pMe);
	if (s_cl.bIn || !s_pGame->m_pClient->IsConnected() || s_pGame->IsLoadingLevelFromFile())
		s_cl.fNoBody = 0;
	else if (s_cl.fNoBody <= 0 || s_cl.fNoBody > fNow)
		s_cl.fNoBody = max(fNow, 0.001f);
	if (s_cl.fHeard > 0 && fNow - s_cl.fHeard > kSilent && s_pGame->m_pClient->IsConnected())
	{
		CoopTrack("online: nothing from the host for %.0f s", fNow - s_cl.fHeard);
		s_cl.fHeard = 0;
		s_pGame->m_pClient->XDisconnect("@ServerTimeout");
		return;
	}
	// (the host's game ended while the level loaded here)
	if (s_cl.fHeard <= 0 && s_cl.fNoBody > 0 && fNow - s_cl.fNoBody > kSilent)
	{
		CoopTrack("online: connected, but never a word from the host");
		s_cl.fNoBody = 0;
		s_pGame->m_pClient->XDisconnect("@ServerTimeout");
		return;
	}
	// Without a body (a cutscene runs there, everybody is down) no commands go out:
	// the host hears that this PC is still there.
	static float s_fAlive = 0;
	if (!s_cl.bIn && s_pGame->m_pClient->IsConnected() && (fNow > s_fAlive + 5.0f || fNow < s_fAlive))
	{
		s_fAlive = fNow;
		CStream stm;
		stm.Write(true);
		CoopNetSend(0, eNetAlive, stm);
	}
	if (s_cl.bIn && !bWasIn && s_pGame->m_bMenuOverlay)
	{
		// (a multiplayer client waits in the menu; here the game begins)
		CoopTrack("online: my body is here, the menu closes");
		NetScript("if (UI and UI.EnableSwitch) then UI:EnableSwitch(1); end");
		s_pGame->MenuOff();
	}
	if (s_cl.bIn)
	{
		s_cl.nTries = 0;
		s_cl.bPortOk = s_cl.bNextPort;
		s_cl.fWaitUntil = 0;
		s_cl.bWasIn = true;
		// (told while still in the seat here: getting out would move them again)
		static float s_fTpSeat = 0;
		CPlayer *pSeat = s_cl.bTp ? NetPlayer(pMe) : 0;
		if (!pSeat || !pSeat->GetVehicle())
			s_fTpSeat = 0;
		else if (s_fTpSeat <= 0 || s_fTpSeat > fNow)
			s_fTpSeat = max(fNow, 0.001f);
		if (s_cl.bTp && (s_fTpSeat <= 0 || fNow - s_fTpSeat > 1.0f))
		{
			s_cl.bTp = false;
			// (tied to a vehicle without a seat in it: no place they are put at would hold, run 405)
			static EntityId s_idCorner = 0;
			if (pMe->IsBound() && NetPlayer(pMe) && !NetPlayer(pMe)->GetVehicle())
			{
				CoopNetUntie(pMe);
				CoopTrack("online: my body was tied to something without a seat: %s", pMe->IsBound() ? "STILL tied" : "free");
			}
			Vec3 vBefore = pMe->GetPos();
			if (vBefore.Length() < 1.0f && s_idCorner != pMe->GetId())
			{
				s_idCorner = pMe->GetId();
				CoopTrack("online: my body stands at the map's corner, tied %d, physics %d", pMe->IsBound() ? 1 : 0, pMe->GetPhysics() ? (int)pMe->GetPhysics()->GetType() : -1);
				pMe->ActivatePhysics(true);
			}
			pMe->SetPos(s_cl.vTp);
			s_fWaterSaid[0] = NetNow() + 2.0f;
			if (s_cl.bTpYaw)
				s_pGame->m_pClient->m_PlayerProcessingCmd.GetDeltaAngles() = Vec3(0, 0, s_cl.fTpYaw);
			s_cl.nTpAck = s_cl.nTpSeq;
			CoopTrack("online: the host puts me at %.1f %.1f %.1f", s_cl.vTp.x, s_cl.vTp.y, s_cl.vTp.z);
		}
		WaterReport(0, NetPlayer(pMe));
		CoopNetCouchFrame();
	}
}

//////////////////////////////////////////////////////////////////////
// Every frame.
//////////////////////////////////////////////////////////////////////
static bool InMainMenu()
{
	return s_pGame->m_bMenuOverlay && !s_pGame->m_pServer && !s_pGame->m_pClient && !s_pGame->IsLoadingLevelFromFile();
}

// Both games write where everybody is, with the PC's clock, so the two logs can be compared.
static int s_nSnaps = 0, s_nSnapBodies = 0, s_nSnapSent = 0, s_nSnapBits = 0;
static float s_fSnapWait = 0, s_fSnapStill = 0;

void CoopNetSnapshotSent(int nBodies, int nSent, int nBits, float fWaited, float fStill)
{
	s_nSnaps++;
	s_nSnapBodies = max(s_nSnapBodies, nBodies);
	s_nSnapSent += nSent;
	s_nSnapBits = max(s_nSnapBits, nBits);
	s_fSnapWait = max(s_fSnapWait, fWaited);
	s_fSnapStill = max(s_fSnapStill, fStill);
}

static void NetReport()
{
	static float s_fNext = 0;
	float fNow = NetNow();
	if (fNow < s_fNext && s_fNext - fNow < 5.0f)
		return;
	s_fNext = fNow + 2.0f;
	if (!s_pGame->m_pClient || (s_nMode == 1 && CoopNetRemoteCount() == 0))
		return;
	IEntity *pMe = NetEntity(s_pGame->m_pClient->GetPlayerId());
	Vec3 vMe = pMe ? pMe->GetPos() : Vec3(0, 0, 0);
	int nAll = 0, nAI = 0;
	string szTeam, szNear;
	IEntityItPtr pIt = s_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		nAll++;
		CPlayer *pP = NetPlayer(pE);
		if (!pP)
			continue;
		Vec3 v = pE->GetPos();
		char sz[160];
		_snprintf(sz, sizeof(sz), " | %d %s %.1f %.1f %.1f yaw %.0f hp %d wpn %d%s%s", (int)pE->GetId(), pE->GetName(), v.x, v.y, v.z, pE->GetAngles().z,
			pP->m_stats.health, pP->GetSelectedWeaponId(), pP->m_stats.firing ? " FIRING" : "", pE == pMe ? " (me)" : "");
		sz[sizeof(sz) - 1] = 0;
		if (!pP->IsAI())
			szTeam += sz;
		else
		{
			if (nAI < 200 && szNear.size() < 420 && (v - vMe).Length() < 60.0f)
				szNear += sz;
			nAI++;
		}
	}
	CoopTrack("net %s: %d entities, %d enemies/friends%s", s_nMode == 1 ? "host" : "client", nAll, nAI, szTeam.c_str());
	if (s_nMode == 2)
		CoopTrack("net client: connected %d, ready %d, menu %d, my body %d, %d messages from the host (%d unreadable), last %d, %.1f s ago",
			(int)s_pGame->m_pClient->IsConnected(), (int)s_pGame->m_pClient->IsReady(), (int)s_pGame->m_bMenuOverlay, (int)s_pGame->m_pClient->GetPlayerId(),
			s_cl.nMsgs, s_cl.nBad, s_cl.nLastMsg, s_cl.fHeard > 0 ? fNow - s_cl.fHeard : -1.0f);
	if (s_nMode == 1 && s_nSnaps)
	{
		CoopTrack("net host: %d snapshots in 2 s, %d bodies in all, %.1f sent each time, largest %d bytes, longest wait %.2f s (one standing still %.1f s)", s_nSnaps, s_nSnapBodies,
			(float)s_nSnapSent / s_nSnaps, s_nSnapBits / 8, s_fSnapWait, s_fSnapStill);
		s_nSnaps = s_nSnapBodies = s_nSnapSent = s_nSnapBits = 0;
		s_fSnapWait = s_fSnapStill = 0;
	}
	if (!szNear.empty())
		CoopTrack("net %s near me%s", s_nMode == 1 ? "host" : "client", szNear.c_str());
	for (int i = 1; i < COOP_MAX_PLAYERS && s_nMode == 1; i++)
	{
		SRemote &r = s_remote[i];
		if (!r.bUsed || !r.pSlot)
			continue;
		CoopTrack("net host: P%d ping %d ms, %d commands in 2 s, most off %.2f m, put right %d times, place %d/%d", i + 1,
			(int)r.pSlot->GetPing(), r.nGot, r.fMaxDrift, r.nPutRight, (int)r.nTpAck, (int)r.nTpSeq);
		r.nGot = r.nPutRight = 0;
		r.fMaxDrift = 0;
	}
}

// The engine sleeps 50 ms a frame while its window is not the active one, by the
// window's title: the others would play at 16 frames a second then.
static void NetTitle()
{
	static string s_szOld;
	static bool s_bOnline = false;
	bool bOnline = s_nMode != 0;
	if (bOnline == s_bOnline)
		return;
	HWND hWnd = (HWND)s_pGame->GetSystem()->GetIRenderer()->GetHWND();
	if (!hWnd)
		return;
	s_bOnline = bOnline;
	if (bOnline)
	{
		char sz[128] = "";
		GetWindowTextA(hWnd, sz, sizeof(sz));
		s_szOld = sz;
		SetWindowTextA(hWnd, "Far Cry online co-op");
	}
	else
		SetWindowTextA(hWnd, s_szOld.c_str());
}

void CoopNetFrame()
{
	if (!s_pGame || !coop_online_join)
		return;
	NetTitle();
	NetStall();
	CheckBack();
	static int s_nMenuFrames = 0;
	s_nMenuFrames = InMainMenu() ? s_nMenuFrames + 1 : 0;

	const char *szJoin = coop_online_join->GetString();
	if (szJoin && szJoin[0])
	{
		if (stricmp(szJoin, "leave") == 0)
		{
			coop_online_join->Set("");
			if (s_nMode == 2)
				NetScript("Game:Disconnect();");
		}
		else if (s_nMenuFrames > 120 || (s_nMode == 2 && !s_pGame->m_pClient))
		{
			string szIP;
			for (const char *p = szJoin; *p && szIP.size() < 63; p++)
				if (isalnum((unsigned char)*p) || *p == '.' || *p == ':' || *p == '-')
					szIP += *p;
			coop_online_join->Set("");
			// (the address of the host we wait for anyway, e.g. from a settings file read again at
			// a level start: 416 forgot that we had been in, and asked whether the address is right)
			bool bSame = s_nMode == 2 && s_cl.bWasIn && s_cl.bWant && szIP == s_cl.szIP;
			if (bSame)
				CoopTrack("online: the same host again, still waiting for them");
			else
			{
			s_cl.szIP = szIP;
			s_nMode = 2;
			s_cl.bWant = true;
			s_cl.nTries = 0;
			s_cl.fWaitUntil = 0;
			s_cl.fNextTry = 0;
			s_cl.bIn = s_cl.bWasIn = false;
			s_cl.nSlot = -1;
			s_cl.bPortOk = false;
			CoopNetCouchClear();
			s_cl.szStop = "";
			}
		}
	}
	const char *szStart = coop_online_start->GetString();
	if (szStart && szStart[0] && s_nMenuFrames > 120 && g_pCoop && s_nMode == 0)
	{
		string szLevel = szStart;
		coop_online_start->Set("");
		coop_online->Set(1);
		g_pCoop->StartOnlineLevel(szLevel.c_str());
	}

	CoopNetLinkFrame();
	if (s_nMode == 2)
		ClientFrame();
	else if (s_nMode == 1 && s_nMenuFrames > 60)
	{
		// The host went back to the main menu.
		HostOff();
		CoopTrack("online: the game ended, nobody can join any more");
	}
	CoopNetWorldFrame();
	CoopNetWaitFrame();
	CoopNetPlayersFrame();
	CoopNetTestFrame();
	CoopNetExtraFrame();
	if (s_nMode)
		NetReport();
}

//////////////////////////////////////////////////////////////////////
// Players from other PCs in the co-op game.
//////////////////////////////////////////////////////////////////////
int CCoopManager::JoinRemote(int nWant)
{
	// (somebody who was in before: the same number again when it is free)
	for (int k = 0; k < COOP_MAX_PLAYERS; k++)
	{
		int i = k == 0 ? nWant : k;
		if (i < 1 || i >= COOP_MAX_PLAYERS)
			continue;
		SCoopPlayer &p = m_players[i];
		if (p.bActive || p.bJoinWaits)
			continue;
		p.bRemote = true;
		Join(i);
		return i;
	}
	return -1;
}

void CCoopManager::StartOnlineLevel(const char *szLevel)
{
	m_nPendingSession = 1;
	char szCode[640];
	_snprintf(szCode, sizeof(szCode),
		"setglobal(\"g_LevelStated\", 0);"
		"setglobal(\"g_GameType\", \"Default\");"
		"local szL = \"%s\"; local szS = szL;"
		"if (DEFIANT) then for i, t in DEFIANT do if (strlower(t[1]) == strlower(szL)) then szS = t[1]..\" \"..t[2]; end; end; end;"
		"Game:SendMessage(\"StartLevel \"..szS);", szLevel);
	szCode[sizeof(szCode) - 1] = 0;
	CoopTrack("online: starting %s", szLevel);
	RunScript(szCode);
}

#endif // FC_LOCAL_COOP
