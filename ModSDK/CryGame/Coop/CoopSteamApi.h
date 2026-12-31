//////////////////////////////////////////////////////////////////////
// Far Cry co-op: Steam's public functions, asked from steam_api.dll at run time.
// No file of Valve's SDK is needed to build. Without the DLL, or when the game was
// not started by Steam, everything else works as before.
//////////////////////////////////////////////////////////////////////
#ifndef COOP_STEAM_API_H
#define COOP_STEAM_API_H

#include "CoopSteamBridge.h"

enum ECoopSteamInit { eSteamOk = 0, eSteamNoDll, eSteamNotStartedBySteam, eSteamOldDll, eSteamRefused };

struct ICoopSteamEvents
{
	virtual void OnLobbyMade(bool bOk, int nResult, CoopPeer lobby) = 0;
	virtual void OnLobbyEntered(bool bOk, int nResponse, CoopPeer lobby) = 0;
	virtual void OnInviteAccepted(CoopPeer lobby, CoopPeer from) = 0;      // the player said yes in Steam
	virtual void OnMember(CoopPeer lobby, CoopPeer who, bool bIn) = 0;
	virtual bool OnWantsToTalk(CoopPeer who) = 0;                          // true = let them
	virtual void OnTalkFailed() = 0;
	virtual void OnOverlay(bool bOpen) = 0;
};

ECoopSteamInit CoopSteamApiInit(char *szError, int nSize);    // szError: Steam's own words
void CoopSteamApiShutdown();
void CoopSteamApiFrame(ICoopSteamEvents *pEvents);            // the game's thread, every frame
bool CoopSteamApiMakeLobby(int nPlaces);                      // friends only; answer: OnLobbyMade
bool CoopSteamApiJoinLobby(CoopPeer lobby);                   // answer: OnLobbyEntered
void CoopSteamApiLeaveLobby(CoopPeer lobby);
void CoopSteamApiSetData(CoopPeer lobby, const char *szKey, const char *szValue);
const char *CoopSteamApiGetData(CoopPeer lobby, const char *szKey);
bool CoopSteamApiInviteWindow(CoopPeer lobby);                // false: Steam's overlay is off
bool CoopSteamApiIsFriend(CoopPeer who);
const char *CoopSteamApiName(CoopPeer who);
CoopPeer CoopSteamApiMe();
void CoopSteamApiHangUp(CoopPeer who);
ICoopPipe *CoopSteamApiPipe();

#endif
