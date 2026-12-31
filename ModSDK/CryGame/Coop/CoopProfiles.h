// Far Cry co-op: players' names and profiles (CoopProfiles.cpp).
#ifndef COOP_PROFILES_H
#define COOP_PROFILES_H
#ifdef FC_LOCAL_COOP

struct SCoopProfile
{
	string szName, szModel, szBinds;
	int    nLook, nInvert, nRumble, nPadType;
	SCoopProfile() : nLook(160), nInvert(0), nRumble(1), nPadType(-1) {}
};

// Letters, digits, space and - _ . ! are left of a name, 16 at most; bShown: as another PC
// shows it, "Bob (P2)", up to 24.
string CoopCleanName(const char *szName, bool bShown = false);
string CoopNameFromNet(const char *szName);     // clean; "" for the name the game gives everybody
string CoopNetMyName(int c);                    // joining PC: what its player c (0-3) is called there, may be ""
void   CoopNamesNetInit();
void   CoopNamesGuestReset();

#endif // FC_LOCAL_COOP
#endif
