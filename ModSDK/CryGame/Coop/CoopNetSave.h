//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, saves and loads for the whole group (CoopNetSave.cpp).
//////////////////////////////////////////////////////////////////////
#ifndef COOP_NET_SAVE_H
#define COOP_NET_SAVE_H

#ifdef FC_LOCAL_COOP

void CoopNetSaveCollect(bool bCoopSaves);          // a game was written to the save's stream: who plays, before FinishSave
void CoopNetSaveWrite(const char *szSavFile);      // the save is on the disk: the file beside it
void CoopNetSaveLoading(const char *szSavFile, bool bCoopSaves);   // before a save loads
bool CoopNetReopen();                              // this load needs a new server: the running one is not open to others
bool CoopNetSaveOnline(const char *szSavFile);     // the save is one of an online game

void CoopNetWaitFor(int nSlot);                    // host: a load or level change sent this player off
bool CoopNetWaiting();                             // the game waits for somebody now (also on a joined PC)
void CoopNetWaitFrame();
void CoopNetReadyMsg(int nFrom, CStream &stm);     // host: a joined player in the lobby is ready, or not
void CoopNetWaitMsg(CStream &stm);                // joined PC: the host's game stands, or goes on
void CoopNetLobby();                               // host: a new online game waits until the host starts it
void CoopNetLobbySkip();                           // (tests)

#endif // FC_LOCAL_COOP
#endif
