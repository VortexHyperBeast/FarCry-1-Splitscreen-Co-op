//////////////////////////////////////////////////////////////////////
// Far Cry co-op: Steam invites for online co-op, see CoopSteam.cpp.
//////////////////////////////////////////////////////////////////////
#ifndef COOP_STEAM_H
#define COOP_STEAM_H

#ifdef FC_LOCAL_COOP

void CoopSteamInit();                          // after CoopNetInit
void CoopSteamFrame();                         // every frame, after CoopNetFrame
void CoopSteamStop();                          // the game ends
bool CoopSteamInvite();                        // the button; the answer is in CoopSteamText
const char *CoopSteamText();                   // one line for the ONLINE CO-OP page, "" = nothing to say
const char *CoopSteamBanner();                 // over the game: an accepted invitation waits, 0 = none
const char *CoopSteamHost(const char *szIP);   // the friend behind the address joined, 0 = a real address

#endif
#endif
