//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play (see CoopOnline.cpp, docs/coop/ONLINE.md).
//////////////////////////////////////////////////////////////////////
#ifndef COOP_ONLINE_H
#define COOP_ONLINE_H

#ifdef FC_LOCAL_COOP

class CXGame;
class CXServerSlot;
class CXEntityProcessingCmd;
class CPlayer;
class CStream;

// Which copy of the game this is, when two run on one PC ("" = the first or only one).
const char *CoopInstanceTag();
const char *CoopFileName(const char *szBase, const char *szExt);   // coop_settings + .cfg, second copy: coop_settings_2.cfg

bool CoopNetHosting();        // this game can be joined (a co-op game with online on)
bool CoopNetClient();         // this game plays along in somebody else's
inline bool CoopNetOn() { return CoopNetHosting() || CoopNetClient(); }
int  CoopNetRemoteCount();    // host: players from other PCs who are connected now

void CoopNetInit(CXGame *pGame);
void CoopNetFrame();                               // every frame, also in menus

// Host.
bool CoopNetServerStarting(bool bListen);          // a server is being made: does it listen?
void CoopNetServerGone();
void CoopNetLevelChange();                         // start or load: clients are sent off and come back
bool CoopNetSlotReady(CXServerSlot *pSlot, const char *szColor, const char *szModel);   // a client has the level
void CoopNetSlotGone(CXServerSlot *pSlot);
void CoopNetReadCmd(CXServerSlot *pSlot, CStream &stm);
const char *CoopNetModel(int nSlot);               // skin of a player from another PC, 0 = a local player
void CoopNetHostFrame();                           // players' bodies to their connections
bool CoopNetBuildCmd(int nSlot, CXEntityProcessingCmd &cmd, bool &bAiming);
void CoopNetAfterMove(int nSlot, CPlayer *pPlayer, bool bFree);
void CoopNetForget(int nSlot);                     // they left the co-op game

// Client.
void CoopNetWriteCmd(CStream &stm, CXEntityProcessingCmd &cmd, CPlayer *pPlayer);
bool CoopNetCommand(const char *szCmd);            // a server command of ours: handled
const char *CoopNetHello();                        // what the client says about itself
void CoopNetDisconnected(const char *szCause);
void CoopNetUserLeft();                            // the player ended it: no reconnecting

#endif // FC_LOCAL_COOP
#endif
