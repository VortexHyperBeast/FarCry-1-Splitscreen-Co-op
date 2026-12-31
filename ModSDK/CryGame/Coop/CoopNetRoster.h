// Far Cry co-op online: the players of this game, also while they are away (CoopNetRoster.cpp). Host only.
#ifndef COOP_NET_ROSTER_H
#define COOP_NET_ROSTER_H
#ifdef FC_LOCAL_COOP

int  CoopNetRosterSlot(const char *szKey);         // the player (1-3) somebody was before, -1 = new
const char *CoopNetRosterModel(const char *szKey);
void CoopNetRosterJoined(int nSlot);
void CoopNetRosterLeft(int nSlot);                 // before their body goes: what they have is kept
bool CoopNetRosterMaySpawn(int nSlot);             // false: left while down, a moment more
bool CoopNetRosterGive(int nSlot, bool bBodyFromSave, bool bCarried);   // they have a new body: true = they have their own things
void CoopNetRosterClear();                         // a new game

#endif // FC_LOCAL_COOP
#endif
