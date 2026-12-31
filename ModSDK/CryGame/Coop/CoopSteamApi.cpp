//////////////////////////////////////////////////////////////////////
// Far Cry co-op: Steam's public functions, asked from steam_api.dll at run time.
//
// Documentation: partner.steamgames.com/doc/api (ISteamMatchmaking, ISteamFriends,
// ISteamNetworkingMessages) and /doc/sdk/api ("flat" functions, manual dispatch).
// The game's own Steam page (app 13520) is used, and only when Steam itself started
// the game: Steam then says which game it is. No steam_appid.txt, nothing pretended.
//////////////////////////////////////////////////////////////////////
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdio.h>
#include <string.h>

#ifdef FC_LOCAL_COOP

#include "CoopSteamApi.h"

static const char *kAppId = "13520";           // Far Cry

typedef unsigned __int64 U64;

#pragma pack(push, 8)
struct SMsg          { int hUser; int nId; unsigned char *pData; int nBytes; };
struct SCallDone     { U64 hCall; int nId; unsigned int nBytes; };            // 703
struct SLobbyMade    { int nResult; U64 lobby; };                             // 513
struct SLobbyEntered { U64 lobby; unsigned int nUnused; bool bLocked; unsigned int nResponse; };   // 504
struct SLobbyMember  { U64 lobby, who, by; unsigned int nChange; };           // 506
struct SJoinAsked    { U64 lobby, from; };                                    // 333
#pragma pack(pop)
#pragma pack(push, 1)
struct SIdentity                                                             // SteamNetworkingIdentity
{
	int nType, nBytes;
	union { U64 steam; char raw[128]; };
	void Set(U64 id) { memset(this, 0, sizeof(*this)); nType = 16; nBytes = 8; steam = id; }
};
#pragma pack(pop)
struct SPacket { void *pData; int nBytes; unsigned int hConn; SIdentity from; };   // the start of SteamNetworkingMessage_t (32 bit)

typedef char check_identity[sizeof(SIdentity) == 136 ? 1 : -1];
typedef char check_made[sizeof(SLobbyMade) == 16 ? 1 : -1];
typedef char check_entered[sizeof(SLobbyEntered) == 24 ? 1 : -1];

enum { kSendNoNagle = 1, kSendNoDelay = 4, kSendRestart = 32 };

static struct SSteam
{
	HMODULE hDll;
	bool bUp;
	// the DLL
	int   (__cdecl *InitFlat)(char *szError);
	bool  (__cdecl *InitOld)();
	void  (__cdecl *Shutdown)();
	int   (__cdecl *GetPipe)();
	void  (__cdecl *DispatchInit)();
	void  (__cdecl *DispatchFrame)(int hPipe);
	bool  (__cdecl *DispatchNext)(int hPipe, SMsg *pMsg);
	void  (__cdecl *DispatchFree)(int hPipe);
	bool  (__cdecl *DispatchResult)(int hPipe, U64 hCall, void *pData, int nBytes, int nId, bool *pbFailed);
	// lobbies
	U64   (__cdecl *CreateLobby)(void *, int eType, int nMembers);
	U64   (__cdecl *JoinLobby)(void *, U64 lobby);
	void  (__cdecl *LeaveLobby)(void *, U64 lobby);
	bool  (__cdecl *SetLobbyData)(void *, U64 lobby, const char *szKey, const char *szValue);
	const char *(__cdecl *GetLobbyData)(void *, U64 lobby, const char *szKey);
	// friends, user, overlay
	void  (__cdecl *InviteDialog)(void *, U64 lobby);
	bool  (__cdecl *HasFriend)(void *, U64 who, int nFlags);
	const char *(__cdecl *GetName)(void *, U64 who);
	U64   (__cdecl *GetMe)(void *);
	bool  (__cdecl *OverlayOn)(void *);
	// packets
	int   (__cdecl *SendTo)(void *, const SIdentity *, const void *pData, unsigned int nBytes, int nFlags, int nChannel);
	int   (__cdecl *ReceiveOn)(void *, int nChannel, SPacket **ppOut, int nMax);
	bool  (__cdecl *Accept)(void *, const SIdentity *);
	bool  (__cdecl *Close)(void *, const SIdentity *);
	void  (__cdecl *ReleasePacket)(SPacket *);

	void *pMatch, *pFriends, *pUser, *pUtils, *pNet;
	int hPipe;
	U64 hMake, hJoin;                          // questions under way
} s_st;

template <class T> static bool Ask(T &fn, const char *szName)
{
	fn = (T)(void *)GetProcAddress(s_st.hDll, szName);
	return fn != 0;
}

// The DLL has one version of each part, with its number in the function's name.
static void *Part(const char *szName)
{
	for (int i = 60; i > 0; i--)
	{
		char sz[96];
		_snprintf(sz, sizeof(sz), "%s_v%03d", szName, i);
		void *(__cdecl *fn)() = (void *(__cdecl *)())GetProcAddress(s_st.hDll, sz);
		if (fn)
			return fn();
	}
	return 0;
}

ECoopSteamInit CoopSteamApiInit(char *szError, int nSize)
{
	szError[0] = 0;
	if (s_st.bUp)
		return eSteamOk;
	char szApp[32] = "";
	GetEnvironmentVariableA("SteamAppId", szApp, sizeof(szApp));
	if (strcmp(szApp, kAppId) != 0)
		return eSteamNotStartedBySteam;
	if (!s_st.hDll)
	{
		// Only the one beside the game's exe, never one found somewhere else.
		char szPath[MAX_PATH + 32];
		DWORD n = GetModuleFileNameA(0, szPath, MAX_PATH);
		while (n > 0 && szPath[n - 1] != '\\')
			n--;
		strcpy(szPath + n, "steam_api.dll");
		s_st.hDll = LoadLibraryA(szPath);
		if (!s_st.hDll)
			return eSteamNoDll;
	}
	SSteam &s = s_st;
	Ask(s.InitFlat, "SteamAPI_InitFlat");
	Ask(s.InitOld, "SteamAPI_Init");
	bool bAll = (s.InitFlat || s.InitOld);
	bAll &= Ask(s.Shutdown, "SteamAPI_Shutdown");
	bAll &= Ask(s.GetPipe, "SteamAPI_GetHSteamPipe");
	bAll &= Ask(s.DispatchInit, "SteamAPI_ManualDispatch_Init");
	bAll &= Ask(s.DispatchFrame, "SteamAPI_ManualDispatch_RunFrame");
	bAll &= Ask(s.DispatchNext, "SteamAPI_ManualDispatch_GetNextCallback");
	bAll &= Ask(s.DispatchFree, "SteamAPI_ManualDispatch_FreeLastCallback");
	bAll &= Ask(s.DispatchResult, "SteamAPI_ManualDispatch_GetAPICallResult");
	bAll &= Ask(s.CreateLobby, "SteamAPI_ISteamMatchmaking_CreateLobby");
	bAll &= Ask(s.JoinLobby, "SteamAPI_ISteamMatchmaking_JoinLobby");
	bAll &= Ask(s.LeaveLobby, "SteamAPI_ISteamMatchmaking_LeaveLobby");
	bAll &= Ask(s.SetLobbyData, "SteamAPI_ISteamMatchmaking_SetLobbyData");
	bAll &= Ask(s.GetLobbyData, "SteamAPI_ISteamMatchmaking_GetLobbyData");
	bAll &= Ask(s.InviteDialog, "SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog");
	bAll &= Ask(s.HasFriend, "SteamAPI_ISteamFriends_HasFriend");
	bAll &= Ask(s.GetName, "SteamAPI_ISteamFriends_GetFriendPersonaName");
	bAll &= Ask(s.GetMe, "SteamAPI_ISteamUser_GetSteamID");
	bAll &= Ask(s.OverlayOn, "SteamAPI_ISteamUtils_IsOverlayEnabled");
	bAll &= Ask(s.SendTo, "SteamAPI_ISteamNetworkingMessages_SendMessageToUser");
	bAll &= Ask(s.ReceiveOn, "SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel");
	bAll &= Ask(s.Accept, "SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser");
	bAll &= Ask(s.Close, "SteamAPI_ISteamNetworkingMessages_CloseSessionWithUser");
	bAll &= Ask(s.ReleasePacket, "SteamAPI_SteamNetworkingMessage_t_Release");
	if (!bAll)
		return eSteamOldDll;

	if (s.InitFlat)
	{
		char szMsg[1024] = "";
		int nResult = s.InitFlat(szMsg);
		if (nResult != 0)
		{
			_snprintf(szError, nSize, "%d %s", nResult, szMsg);
			szError[nSize - 1] = 0;
			return eSteamRefused;
		}
	}
	else if (!s.InitOld())
		return eSteamRefused;
	s.DispatchInit();
	s.hPipe    = s.GetPipe();
	s.pMatch   = Part("SteamAPI_SteamMatchmaking");
	s.pFriends = Part("SteamAPI_SteamFriends");
	s.pUser    = Part("SteamAPI_SteamUser");
	s.pUtils   = Part("SteamAPI_SteamUtils");
	s.pNet     = Part("SteamAPI_SteamNetworkingMessages_SteamAPI");
	if (!s.pMatch || !s.pFriends || !s.pUser || !s.pUtils || !s.pNet)
	{
		s.Shutdown();
		return eSteamOldDll;
	}
	s.bUp = true;
	return eSteamOk;
}

void CoopSteamApiShutdown()
{
	if (!s_st.bUp)
		return;
	s_st.bUp = false;
	s_st.Shutdown();
}

void CoopSteamApiFrame(ICoopSteamEvents *pEvents)
{
	SSteam &s = s_st;
	if (!s.bUp)
		return;
	s.DispatchFrame(s.hPipe);
	SMsg m;
	while (s.DispatchNext(s.hPipe, &m))
	{
		// (copied first: an answer may call Steam again)
		union { unsigned char raw[1024]; SCallDone done; SLobbyEntered entered; SLobbyMember member; SJoinAsked asked; SIdentity who; U64 align; } d;
		memset(&d, 0, sizeof(d));
		memcpy(d.raw, m.pData, m.nBytes < (int)sizeof(d) ? m.nBytes : (int)sizeof(d));
		int nId = m.nId;
		union { SLobbyMade made; SLobbyEntered entered; } r;
		memset(&r, 0, sizeof(r));
		bool bMade = false, bEntered = false, bOk = false;
		if (nId == 703 && d.done.hCall && (d.done.hCall == s.hMake || d.done.hCall == s.hJoin))
		{
			bMade = d.done.hCall == s.hMake;
			bEntered = !bMade;
			(bMade ? s.hMake : s.hJoin) = 0;
			bool bFailed = false;
			bOk = s.DispatchResult(s.hPipe, d.done.hCall, &r, bMade ? sizeof(SLobbyMade) : sizeof(SLobbyEntered), bMade ? 513 : 504, &bFailed) && !bFailed;
		}
		s.DispatchFree(s.hPipe);
		if (bMade)
			pEvents->OnLobbyMade(bOk && r.made.nResult == 1, bOk ? r.made.nResult : -1, r.made.lobby);
		else if (bEntered)
			pEvents->OnLobbyEntered(bOk && r.entered.nResponse == 1, bOk ? (int)r.entered.nResponse : -1, r.entered.lobby);
		else if (nId == 506)
			pEvents->OnMember(d.member.lobby, d.member.who, (d.member.nChange & 1) != 0);
		else if (nId == 333)
			pEvents->OnInviteAccepted(d.asked.lobby, d.asked.from);
		else if (nId == 331)
			pEvents->OnOverlay(d.raw[0] != 0);
		else if (nId == 1251 && d.who.nType == 16)
		{
			if (pEvents->OnWantsToTalk(d.who.steam))
				s.Accept(s.pNet, &d.who);
		}
		else if (nId == 1252)
			pEvents->OnTalkFailed();
		if (!s.bUp)
			return;
	}
}

bool CoopSteamApiMakeLobby(int nPlaces)
{
	if (s_st.bUp && !s_st.hMake)
		s_st.hMake = s_st.CreateLobby(s_st.pMatch, 1, nPlaces);   // 1 = friends only
	return s_st.bUp && s_st.hMake;
}

bool CoopSteamApiJoinLobby(CoopPeer lobby)
{
	if (s_st.bUp)
		s_st.hJoin = s_st.JoinLobby(s_st.pMatch, lobby);          // (an older question is forgotten)
	return s_st.bUp && s_st.hJoin;
}

void CoopSteamApiLeaveLobby(CoopPeer lobby)
{
	if (s_st.bUp && lobby)
		s_st.LeaveLobby(s_st.pMatch, lobby);
}

void CoopSteamApiSetData(CoopPeer lobby, const char *szKey, const char *szValue)
{
	if (s_st.bUp)
		s_st.SetLobbyData(s_st.pMatch, lobby, szKey, szValue);
}

const char *CoopSteamApiGetData(CoopPeer lobby, const char *szKey)
{
	const char *sz = s_st.bUp ? s_st.GetLobbyData(s_st.pMatch, lobby, szKey) : 0;
	return sz ? sz : "";
}

bool CoopSteamApiInviteWindow(CoopPeer lobby)
{
	if (!s_st.bUp || !s_st.OverlayOn(s_st.pUtils))
		return false;
	s_st.InviteDialog(s_st.pFriends, lobby);
	return true;
}

bool CoopSteamApiIsFriend(CoopPeer who)
{
	return s_st.bUp && s_st.HasFriend(s_st.pFriends, who, 4);     // 4 = a friend, no more and no less
}

const char *CoopSteamApiName(CoopPeer who)
{
	const char *sz = s_st.bUp && who ? s_st.GetName(s_st.pFriends, who) : 0;
	return sz ? sz : "";
}

CoopPeer CoopSteamApiMe()
{
	return s_st.bUp ? s_st.GetMe(s_st.pUser) : 0;
}

void CoopSteamApiHangUp(CoopPeer who)
{
	SIdentity id;
	id.Set(who);
	if (s_st.bUp)
		s_st.Close(s_st.pNet, &id);
}

// (Steam's networking functions may be called from any thread)
static struct SSteamPipe : public ICoopPipe
{
	bool Send(CoopPeer to, const void *pData, int nBytes, bool bQueue)
	{
		SIdentity id;
		id.Set(to);
		return s_st.bUp && s_st.SendTo(s_st.pNet, &id, pData, nBytes, kSendRestart | kSendNoNagle | (bQueue ? 0 : kSendNoDelay), 0) == 1;
	}
	int Receive(CoopPeer &from, void *pData, int nMax)
	{
		SPacket *p = 0;
		while (s_st.bUp && s_st.ReceiveOn(s_st.pNet, 0, &p, 1) == 1 && p)
		{
			int n = p->nBytes;
			bool bGood = n > 0 && n <= nMax && p->from.nType == 16;
			if (bGood)
			{
				from = p->from.steam;
				memcpy(pData, p->pData, n);
			}
			s_st.ReleasePacket(p);
			if (bGood)
				return n;
		}
		return 0;
	}
} s_pipe;

ICoopPipe *CoopSteamApiPipe()
{
	return &s_pipe;
}

#endif // FC_LOCAL_COOP
