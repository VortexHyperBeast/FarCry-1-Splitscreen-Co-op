// Stand-ins until CoopNetRoster.cpp (claude/project-thread-jnxy03) is merged: remove this file then.
#include "stdafx.h"
#ifdef FC_LOCAL_COOP
#include "CoopOnline.h"
void CoopNetRosterSave(string &szOut) { szOut = ""; }
void CoopNetRosterLoad(const char *szText) {}
#endif
