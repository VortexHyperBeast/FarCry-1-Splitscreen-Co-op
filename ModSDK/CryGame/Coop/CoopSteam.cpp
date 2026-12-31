//////////////////////////////////////////////////////////////////////
// Far Cry co-op: Steam invites for online co-op.
//
// Host: INVITE on the ONLINE CO-OP page makes a Steam lobby (four places, friends
//   only) and opens Steam's own invite window. Nothing is sent to anybody by the mod.
// Friend: accepts in Steam. If their game runs, Steam tells it; if not, Steam starts
//   it with "+connect_lobby N". From the main menu it enters the lobby, reads who the
//   host is and joins as if an address had been typed (coop_online_join), only that
//   the address is the bridge on this PC (CoopSteamBridge.cpp). So level changes,
//   reconnecting, saves and leaving are the same as by IP.
// A friend in the middle of a game is told, and joins when they are in the main menu.
//
// The host lets in who is in the lobby, and Steam friends (a friend whose host
// crashed or loaded a save later comes back by themselves, without a new invitation).
//
// Without steam_api.dll or Steam nothing of this runs; joining by IP never needs it.
//
// Settings: coop_steam 0 = off. Tester: coop_steam_test = status | lobby (makes one, no
// window) | invite (with the window) | leave | fakehost | fakejoin (two copies on one
// PC: the bridge with plain UDP in place of Steam).
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopOnline.h"
#include "CoopSteam.h"
#include "CoopSteamApi.h"
#include "Game.h"
#include <windows.h>
#include <set>

void CoopTrack(const char *szFormat, ...);

static const float kInviteWaits = 600.0f;      // seconds an accepted invitation waits for the main menu
static const int   kFakePort = 49210;

static ICVar *coop_steam = 0, *coop_steam_test = 0;

static struct SSteamCoop
{
	bool bTried, bFake;
	ECoopSteamInit eInit;
	string szText;
	// host
	CoopPeer lobby;                            // hosted or entered, 0 = none
	bool bMaking, bWindow;                     // the lobby is being made; then open the window
	bool bHosting;                             // the bridge is there for my game
	std::set<CoopPeer> members, talked;
	// friend
	CoopPeer invite, inviteFrom;
	float fInvite;
	bool bEntering;
	CoopPeer host;
	string szAddress, szHost;
	bool bJoining;                             // the bridge is there for the host's game
	float fSaid;
	float fIdle;                               // since when it is not needed
	int nMenuFrames;
	string szBanner;
	SSteamCoop() : bTried(false), bFake(false), eInit(eSteamOk), lobby(0), bMaking(false), bWindow(false), bHosting(false), invite(0),
		inviteFrom(0), fInvite(0), bEntering(false), host(0), bJoining(false), fSaid(0), fIdle(-1), nMenuFrames(0) {}
} s_sc;

static float SteamNow()
{
	return CoopNetGame()->GetSystem()->GetITimer()->GetAsyncCurTime();
}

static void Say(const char *sz)
{
	s_sc.szText = sz;
	s_sc.fSaid = SteamNow();
}

// Seconds since t; the engine's clock may start again.
static float Since(float t)
{
	float f = SteamNow() - t;
	return f < 0 ? 0 : f;
}

//////////////////////////////////////////////////////////////////////
// Tester: plain UDP on this PC in place of Steam.
//////////////////////////////////////////////////////////////////////
static struct SFakePipe : public ICoopPipe
{
	SOCKET s;
	bool bHost;
	SFakePipe() : s(INVALID_SOCKET), bHost(false) {}
	bool Open(bool bHost_)
	{
		CloseIt();
		bHost = bHost_;
		WSADATA wsa;
		WSAStartup(MAKEWORD(2, 2), &wsa);
		s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		sockaddr_in a = Address(bHost ? kFakePort : 0);
		u_long nOn = 1;
		return s != INVALID_SOCKET && bind(s, (sockaddr *)&a, sizeof(a)) == 0 && ioctlsocket(s, FIONBIO, &nOn) == 0;
	}
	void CloseIt()
	{
		if (s == INVALID_SOCKET)
			return;
		closesocket(s);
		s = INVALID_SOCKET;
		WSACleanup();
	}
	static sockaddr_in Address(int nPort)
	{
		sockaddr_in a;
		memset(&a, 0, sizeof(a));
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		a.sin_port = htons((u_short)nPort);
		return a;
	}
	bool Send(CoopPeer to, const void *pData, int nBytes, bool)
	{
		sockaddr_in a = Address((int)to);
		return sendto(s, (const char *)pData, nBytes, 0, (sockaddr *)&a, sizeof(a)) == nBytes;
	}
	int Receive(CoopPeer &from, void *pData, int nMax)
	{
		sockaddr_in a;
		int nLen = sizeof(a);
		int n = recvfrom(s, (char *)pData, nMax, 0, (sockaddr *)&a, &nLen);
		from = ntohs(a.sin_port);
		return n > 0 ? n : 0;
	}
} s_fake;

//////////////////////////////////////////////////////////////////////
static const char *InitText(ECoopSteamInit e)
{
	switch (e)
	{
	case eSteamOk: return "";
	case eSteamNoDll: return "Steam invites are off: steam_api.dll is not in Bin32. Joining by IP works.";
	case eSteamNotStartedBySteam: return "Start Far Cry from Steam to invite friends. Joining by IP works.";
	case eSteamOldDll: return "Steam invites are off: this steam_api.dll is too old. Joining by IP works.";
	default: return "Steam does not answer. Is it running and signed in? Joining by IP works.";
	}
}

static bool SteamReady(bool bAgain)
{
	if (!coop_steam || !coop_steam->GetIVal())
		return false;
	if (s_sc.bTried && (s_sc.eInit == eSteamOk || !bAgain))
		return s_sc.eInit == eSteamOk;
	s_sc.bTried = true;
	char szError[256];
	s_sc.eInit = CoopSteamApiInit(szError, sizeof(szError));
	static const char *s_names[] = { "ready", "no steam_api.dll in Bin32", "the game was not started by Steam", "this steam_api.dll lacks functions", "Steam refused" };
	CoopTrack("steam: %s %s", s_names[s_sc.eInit], szError);
	return s_sc.eInit == eSteamOk;
}

static int GamePort()
{
	ICVar *p = CoopNetGame()->GetSystem()->GetIConsole()->GetCVar("sv_port");
	return p && p->GetIVal() ? p->GetIVal() : 49001;
}

static void LeaveLobby()
{
	if (s_sc.lobby)
		CoopSteamApiLeaveLobby(s_sc.lobby);
	s_sc.lobby = 0;
	s_sc.members.clear();
}

// The bridge goes, and Steam's connections with it.
static void BridgeOff()
{
	if (CoopBridgeRunning())
		CoopTrack("steam: the bridge is closed");
	CoopBridgeStop();
	if (!s_sc.bFake)
	{
		for (std::set<CoopPeer>::iterator it = s_sc.talked.begin(); it != s_sc.talked.end(); ++it)
			CoopSteamApiHangUp(*it);
		if (s_sc.bJoining && s_sc.host)
			CoopSteamApiHangUp(s_sc.host);
	}
	s_fake.CloseIt();
	s_sc.talked.clear();
	s_sc.bHosting = s_sc.bJoining = s_sc.bFake = false;
	s_sc.host = 0;
	s_sc.fIdle = -1;
}

static bool HostBridge()
{
	if (s_sc.bHosting)
		return true;
	BridgeOff();
	s_sc.bHosting = CoopBridgeStartHost(CoopSteamApiPipe(), GamePort());
	CoopTrack(s_sc.bHosting ? "steam: friends can reach this game (port %d)" : "error: steam: the bridge does not start (port %d)", GamePort());
	return s_sc.bHosting;
}

static void OpenWindow()
{
	bool bOk = CoopSteamApiInviteWindow(s_sc.lobby);
	CoopTrack("steam: invite window %s", bOk ? "asked for" : "not possible, Steam's overlay is off");
	Say(bOk ? "Pick friends in Steam's window. They accept and are in."
		: "Steam's overlay is off. Friends can still join: Steam friends list, your name, Join Game.");
}

static void JoinThroughBridge(ICoopPipe *pPipe, CoopPeer host, const char *szName)
{
	int nPort = CoopBridgeStartClient(pPipe, host);
	if (!nPort)
	{
		CoopTrack("error: steam: the bridge does not start");
		Say("Joining through Steam failed on this PC. Try again, or join by IP.");
		BridgeOff();
		return;
	}
	char sz[32];
	_snprintf(sz, sizeof(sz), "127.0.0.2:%d", nPort);
	s_sc.bJoining = true;
	s_sc.host = host;
	s_sc.fIdle = -1;
	s_sc.szAddress = sz;
	s_sc.szHost = szName[0] ? szName : "your friend";
	Say("");
	CoopTrack("steam: joining %s through %s", s_sc.szHost.c_str(), sz);
	IConsole *pConsole = CoopNetGame()->GetSystem()->GetIConsole();
	pConsole->GetCVar("coop_online_join")->Set(sz);
	pConsole->GetCVar("coop_online_menu")->Set(1);      // shows how it goes
}

//////////////////////////////////////////////////////////////////////
// What Steam says.
//////////////////////////////////////////////////////////////////////
static struct SSteamEvents : public ICoopSteamEvents
{
	void OnLobbyMade(bool bOk, int nResult, CoopPeer lobby)
	{
		s_sc.bMaking = false;
		CoopTrack("steam: lobby %s (result %d)", bOk ? "made" : "NOT made", nResult);
		if (!bOk)
		{
			Say("Steam could not open the game to friends. Is Steam online? Joining by IP works.");
			return;
		}
		if (!CoopNetHosting())
		{
			CoopSteamApiLeaveLobby(lobby);           // the game ended meanwhile
			return;
		}
		s_sc.lobby = lobby;
		char sz[32];
		_snprintf(sz, sizeof(sz), "%I64u", CoopSteamApiMe());
		CoopSteamApiSetData(lobby, "coop_host", sz);
		_snprintf(sz, sizeof(sz), "%d", CoopNetProtocol());
		CoopSteamApiSetData(lobby, "coop_protocol", sz);
		if (HostBridge() && s_sc.bWindow)
			OpenWindow();
	}

	void OnLobbyEntered(bool bOk, int nResponse, CoopPeer lobby)
	{
		if (!s_sc.bEntering)
		{
			if (bOk && lobby != s_sc.lobby)
				CoopSteamApiLeaveLobby(lobby);       // (called off meanwhile)
			return;
		}
		s_sc.bEntering = false;
		CoopPeer host = 0;
		int nProtocol = 0;
		if (bOk)
		{
			sscanf(CoopSteamApiGetData(lobby, "coop_host"), "%I64u", &host);
			nProtocol = atoi(CoopSteamApiGetData(lobby, "coop_protocol"));
		}
		CoopTrack("steam: the host's lobby: response %d, protocol %d (mine %d), host %s", nResponse, nProtocol, CoopNetProtocol(), host ? "known" : "NOT known");
		const char *szWhy = 0;
		if (!bOk)
			szWhy = nResponse == 4 ? "That game is full." : "That game is over, or you cannot join it. Ask for a new invitation.";
		else if (!host || host == CoopSteamApiMe())
			szWhy = "That game is over. Ask for a new invitation.";
		else if (nProtocol != CoopNetProtocol())
			szWhy = "The two PCs have different versions of the mod.";
		if (szWhy)
		{
			if (bOk)
				CoopSteamApiLeaveLobby(lobby);
			Say(szWhy);
			CoopNetGame()->GetSystem()->GetIConsole()->GetCVar("coop_online_menu")->Set(1);
			return;
		}
		s_sc.lobby = lobby;
		JoinThroughBridge(CoopSteamApiPipe(), host, CoopSteamApiName(host));
	}

	void OnInviteAccepted(CoopPeer lobby, CoopPeer from)
	{
		if (lobby == s_sc.lobby && (s_sc.bHosting || s_sc.bJoining))
			return;                                  // in there already
		s_sc.invite = lobby;
		s_sc.inviteFrom = from;
		s_sc.fInvite = SteamNow();
		CoopTrack("steam: an invitation was accepted");
	}

	void OnMember(CoopPeer lobby, CoopPeer who, bool bIn)
	{
		if (lobby != s_sc.lobby)
			return;
		if (bIn)
			s_sc.members.insert(who);
		else
			s_sc.members.erase(who);
		CoopTrack("steam: somebody %s the lobby", bIn ? "entered" : "left");
		// Without the host the lobby would become ours, and lead friends nowhere.
		if (!bIn && s_sc.bJoining && who == s_sc.host)
			LeaveLobby();
	}

	bool OnWantsToTalk(CoopPeer who)
	{
		bool bYes = false;
		if (s_sc.bJoining)
			bYes = who == s_sc.host;
		else if (CoopNetHosting() && !s_sc.bFake)
			bYes = (s_sc.members.count(who) || CoopSteamApiIsFriend(who)) && HostBridge();
		if (bYes)
			s_sc.talked.insert(who);
		CoopTrack("steam: a player's PC calls: %s", bYes ? "let in" : "refused");
		return bYes;
	}

	void OnTalkFailed()
	{
		CoopTrack("steam: a connection failed or timed out");
	}

	void OnOverlay(bool bOpen)
	{
		CoopTrack("steam: overlay %s", bOpen ? "open" : "closed");
	}
} s_events;

//////////////////////////////////////////////////////////////////////
void CoopSteamInit()
{
	IConsole *pConsole = CoopNetGame()->GetSystem()->GetIConsole();
	coop_steam      = pConsole->CreateVariable("coop_steam", "1", 0, "Steam invites for online co-op (needs steam_api.dll in Bin32): 1 on, 0 off");
	coop_steam_test = pConsole->CreateVariable("coop_steam_test", "", 0, "Test: status, lobby, invite, leave, fakehost, fakejoin; cleared after");
	// Started by Steam because an invitation was accepted.
	const char *sz = strstr(GetCommandLineA(), "+connect_lobby");
	CoopPeer lobby = 0;
	if (sz && sscanf(sz + 14, " %I64u", &lobby) == 1 && lobby)
	{
		s_sc.invite = lobby;
		s_sc.fInvite = SteamNow();
		CoopTrack("steam: the game was started by an invitation");
	}
}

void CoopSteamStop()
{
	LeaveLobby();
	BridgeOff();
	CoopSteamApiShutdown();
	s_sc.eInit = eSteamRefused;
}

bool CoopSteamInvite()
{
	Say("");
	if (!coop_steam || !coop_steam->GetIVal())
		Say("Steam invites are switched off (coop_steam 0).");
	else if (!SteamReady(true))
		Say(InitText(s_sc.eInit));
	else if (!CoopNetHosting())
		Say("Host a game first, then invite.");
	else if (s_sc.bFake)
		Say("Test mode without Steam.");
	else
	{
		s_sc.bWindow = true;
		if (s_sc.lobby)
			OpenWindow();
		else if (s_sc.bMaking || CoopSteamApiMakeLobby(COOP_MAX_PLAYERS))
		{
			s_sc.bMaking = true;
			Say("Asking Steam ...");
		}
		else
			Say(InitText(eSteamRefused));
		return true;
	}
	CoopTrack("steam: no invitation: %s", s_sc.szText.c_str());
	return false;
}

const char *CoopSteamText()
{
	return Since(s_sc.fSaid) < 15.0f ? s_sc.szText.c_str() : "";
}

const char *CoopSteamBanner()
{
	if (!s_sc.invite || !CoopNetGame()->m_pClient)
		return 0;
	const char *szName = CoopSteamApiName(s_sc.inviteFrom);
	s_sc.szBanner = string(szName[0] ? szName : "A friend") + " waits for you: go to the main menu to join";
	return s_sc.szBanner.c_str();
}

const char *CoopSteamHost(const char *szIP)
{
	return s_sc.bJoining && s_sc.szAddress == szIP ? s_sc.szHost.c_str() : 0;
}

static void Test(const char *sz)
{
	CoopTrack("steam test: %s", sz);
	if (stricmp(sz, "status") == 0)
		CoopTrack("steam test: %s, lobby %s, %d others in it, bridge %s, hosting %d, joining %d", SteamReady(true) ? "Steam is ready" : InitText(s_sc.eInit),
			s_sc.lobby ? "yes" : "no", (int)s_sc.members.size(), CoopBridgeRunning() ? "runs" : "off", (int)s_sc.bHosting, (int)s_sc.bJoining);
	else if (stricmp(sz, "invite") == 0 || stricmp(sz, "lobby") == 0)
	{
		if (stricmp(sz, "invite") == 0)
			CoopSteamInvite();
		else if (SteamReady(true) && CoopNetHosting() && !s_sc.lobby && !s_sc.bMaking)
		{
			s_sc.bWindow = false;
			s_sc.bMaking = CoopSteamApiMakeLobby(COOP_MAX_PLAYERS);
		}
		else
			CoopTrack("steam test: no lobby made (Steam ready %d, hosting %d, lobby there %d)", (int)(s_sc.eInit == eSteamOk), (int)CoopNetHosting(), (int)(s_sc.lobby != 0));
	}
	else if (stricmp(sz, "leave") == 0)
	{
		LeaveLobby();
		BridgeOff();
	}
	else if (stricmp(sz, "fakehost") == 0)
	{
		BridgeOff();
		s_sc.bFake = true;
		s_sc.bHosting = s_fake.Open(true) && CoopBridgeStartHost(&s_fake, GamePort());
		CoopTrack("steam test: fakehost %s", s_sc.bHosting ? "runs" : "FAILED");
	}
	else if (stricmp(sz, "fakejoin") == 0)
	{
		BridgeOff();
		s_sc.bFake = true;
		if (s_fake.Open(false))
			JoinThroughBridge(&s_fake, kFakePort, "the test's host");
	}
}

void CoopSteamFrame()
{
	CXGame *pGame = CoopNetGame();
	if (!pGame || !coop_steam)
		return;
	if (!s_sc.bTried)
		SteamReady(false);
	if (s_sc.eInit == eSteamOk && s_sc.bTried)
		CoopSteamApiFrame(&s_events);
	const char *szTest = coop_steam_test->GetString();
	if (szTest && szTest[0])
	{
		string sz = szTest;
		coop_steam_test->Set("");
		Test(sz.c_str());
	}

	SCoopNetStatus st;
	CoopNetGetStatus(st);
	bool bMenu = pGame->m_bMenuOverlay && !pGame->m_pServer && !pGame->m_pClient && !pGame->IsLoadingLevelFromFile();
	s_sc.nMenuFrames = bMenu ? s_sc.nMenuFrames + 1 : 0;

	// An accepted invitation: as soon as the main menu is there.
	if (s_sc.invite && Since(s_sc.fInvite) > kInviteWaits)
	{
		CoopTrack("steam: the invitation waited too long");
		s_sc.invite = 0;
	}
	if (s_sc.invite && s_sc.nMenuFrames > 130)
	{
		CoopPeer lobby = s_sc.invite;
		s_sc.invite = 0;
		LeaveLobby();
		BridgeOff();
		if (!SteamReady(true))
			Say(InitText(s_sc.eInit));
		else
		{
			s_sc.bEntering = CoopSteamApiJoinLobby(lobby);
			Say(s_sc.bEntering ? "Asking Steam ..." : InitText(eSteamRefused));
		}
		pGame->GetSystem()->GetIConsole()->GetCVar("coop_online_menu")->Set(1);
	}

	// The bridge ends a moment after the game it was for, so that goodbyes get through.
	if (s_sc.bHosting)
		CoopBridgeSetPort(GamePort());
	bool bAsked = pGame->GetSystem()->GetIConsole()->GetCVar("coop_online_join")->GetString()[0] != 0;
	bool bNeeded = s_sc.bHosting ? st.nState == 1 : (bAsked || (st.nState >= 2 && s_sc.szAddress == st.szHost));
	if ((s_sc.bHosting || s_sc.bJoining) && !bNeeded)
	{
		if (s_sc.fIdle < 0 || s_sc.fIdle > SteamNow())
			s_sc.fIdle = SteamNow();
		if (Since(s_sc.fIdle) > 3.0f)
		{
			LeaveLobby();
			BridgeOff();
			Say("");
		}
	}
	else
		s_sc.fIdle = -1;
	if (s_sc.lobby && !s_sc.bHosting && !s_sc.bJoining)
		LeaveLobby();

	// How much goes through.
	static float s_fReport = 0;
	if (CoopBridgeRunning() && (Since(s_fReport) >= 2.0f || SteamNow() < s_fReport))
	{
		float fTime = Since(s_fReport);
		s_fReport = SteamNow();
		SCoopBridgeStats b;
		CoopBridgeGetStats(b);
		if ((b.nToPipe || b.nFromPipe || b.nDropped) && fTime < 30.0f && fTime > 0)
			CoopTrack("steam: out %d packets %.0f bytes/s, in %d packets %.0f bytes/s, largest %d, dropped %d, connections %d", b.nToPipe, b.nBytesToPipe / fTime,
				b.nFromPipe, b.nBytesFromPipe / fTime, b.nLargest, b.nDropped, b.nLinks);
	}
}

#endif // FC_LOCAL_COOP
