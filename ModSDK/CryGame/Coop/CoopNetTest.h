//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, tests with two PCs (CoopNetTest.cpp).
//////////////////////////////////////////////////////////////////////
#ifndef COOP_NET_TEST_H
#define COOP_NET_TEST_H
#ifdef FC_LOCAL_COOP

void CoopNetTestInit();
void CoopNetTestFrame();                      // every frame, also in menus
// Host: buttons, sticks and view of a player on another PC, whose game has coop_net_test 1.
// False: this player is not one of those.
bool CoopNetTestRemote(int nSlot);
bool CoopNetTestPad(int nSlot, unsigned int nActions, unsigned int nButtons, float fSec, const float *pSticks);
bool CoopNetTestLook(int nSlot, const Vec3 &vAng);
// Host: what that player's own PC shows. False / -1: not known.
bool CoopNetTestText(int nSlot, string &szRaw, string &szShown, string &szButton);
void CoopNetTestOwn();                        // coop_selftest=own
int  CoopNetTestBinoc(int nSlot);             // 1 = their binoculars are up
void CoopNetTestSum(const char *szWhat);      // log: what was different on the other PCs so far

#endif // FC_LOCAL_COOP
#endif
