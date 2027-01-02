//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play (see CoopOnline.cpp, docs/coop/ONLINE.md).
//////////////////////////////////////////////////////////////////////
#ifndef COOP_ONLINE_H
#define COOP_ONLINE_H

#ifdef FC_LOCAL_COOP

extern bool g_bCoopNetFormat;                      // see CoopNetFormat (also declared in Game.h)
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
// The engine leaves the check bytes out of network data and packs positions when
// the game is "multiplayer". The host of a co-op game is not, a client is: while a
// client reads or writes network data it says "no" too, or nothing can be read.
struct CoopNetFormat
{
	bool m_bOld;
	CoopNetFormat(bool bOn) : m_bOld(g_bCoopNetFormat) { g_bCoopNetFormat = bOn && CoopNetClient(); }
	~CoopNetFormat() { g_bCoopNetFormat = m_bOld; }
};
int  CoopNetRemoteCount();    // host: players from other PCs who are connected now

// For the menu.
struct SCoopNetStatus
{
	int  nState;       // 0 idle, 1 hosting, 2 connecting, 3 joined (my body is there), 4 waiting for the host's level or reconnecting
	int  nTries;
	char szReason[64]; // why the last session ended, kept until the next join or host
	int  nPlayers;     // host: players from other PCs who are connected
	char szHost[64];   // the address joined
	float fSilent;     // joined: seconds since the host's last word
	bool bNoBody;      // connected for a while, but the host's game has not put us in yet
};
void CoopNetGetStatus(SCoopNetStatus &s);
void CoopNetAnswered();                            // client: the host said which level to load
void CoopNetSnapshotSent(int nBodies, int nSent, int nBits, float fWaited, float fStill);   // host, for the log

// Messages between the PCs (CoopNetMsg.cpp): reliable, in order, 900 bytes at most.
// Players are co-op slots 0-3 here (0 = the host's player 1); a client talks to the host only.
enum ENetChannel
{
	eNetText = 1,      // scripts: Game:CoopNetSend
	eNetPlayers,       // CoopNetPlayers.cpp: enemies, damage, pickups, downed and revive
	eNetWorld,         // vehicles, doors, objectives, cutscenes, levels
	eNetWorld2,
	eNetMenu,
	eNetSkin,          // CoopSkin.cpp
	eNetCouch,         // CoopNetCouch.cpp: another player on a joined PC
	eNetTest,          // CoopNetTest.cpp
	eNetExtra,         // CoopNetExtra.cpp
	eNetAlive,         // (10) still here: a client without a body, and the host's answer
	eNetName,          // CoopProfiles.cpp: players' names
	eNetChannels = 16
};
typedef void (*CoopNetHandler)(int nFrom, CStream &stm);
typedef void (*CoopNetJoined)(int nSlot);
void CoopNetHandle(int nChannel, CoopNetHandler pHandler);     // who gets a channel's messages (host and client)
bool CoopNetSend(int nTo, int nChannel, CStream &stm);         // host: to a slot, -1 = everybody; client: to the host
bool CoopNetSendText(int nTo, const char *szName, const char *szText);
void CoopNetOnJoined(CoopNetJoined pJoined);                   // host: this player's PC has the level and a body: send it everything
void CoopNetTellJoined(int nSlot);
void CoopNetTextClear(int nSlot);
struct IConsole;
void CoopNetLinkInit(IConsole *pConsole);         // CoopNetLink.cpp: lost packets, the tester's bad connection
void CoopNetLinkNew();
void CoopNetLinkHook();
void CoopNetHostEnds(bool bEnds);                // MAIN MENU: the others are sent off because the game is over
void CoopNetHostVars();                           // multiplayer settings that would keep joiners out
void CoopNetLinkFrame();
void CoopNetHeardFrom(int nSlot);
bool CoopNetReceive(int nFrom, CStream &stm);
void CoopNetMsgInit();
CXServerSlot *CoopNetSlot(int nSlot);              // host: the connection of a player, 0 = none ready
int  CoopNetFromSlot(CXServerSlot *pSlot);
bool CoopNetWho(int nSlot, string *pKey, string *pName, string *pModel);   // host: a player from another PC, also while they are away
float CoopNetHostQuiet();                          // joined PC: seconds since the host's last word, 1000 = none yet
bool CoopNetAway(int nSlot);                       // host: their place is kept, nobody plays it now
float CoopNetSilence(int nSlot);                   // host: seconds since this player's PC was heard
int  CoopNetMySlot();                              // client: which player I am (0-3), -1 = not known yet
CXGame *CoopNetGame();
bool CoopNetMissing(int nSlot, string &szName);    // host: a player from another PC who has no body on their PC now

void CoopNetInit(CXGame *pGame);
void CoopNetFrame();                               // every frame, also in menus

// Host.
bool CoopNetServerStarting(bool bListen);          // a server is being made: does it listen?
void CoopNetServerUp(int nPort);                    // the server runs, on this port
int  CoopNetOddPort();                             // host: the port when the usual one was busy, else 0
void CoopNetServerGone();
void CoopNetLevelChange();                         // start or load: clients are sent off and come back
bool CoopNetSlotReady(CXServerSlot *pSlot, const char *szColor, const char *szModel);   // a client has the level
void CoopNetSlotGone(CXServerSlot *pSlot, const char *szCause);
void CoopNetReadCmd(CXServerSlot *pSlot, CStream &stm);
const char *CoopNetModel(int nSlot);               // skin of a player from another PC, 0 = a local player
void CoopNetSetModel(int nSlot, const char *szModel);   // they picked another one
void CoopNetSetName(int nSlot, const char *szName);     // ... another name (clean, may be empty)
void CoopNetHostFrame();                           // players' bodies to their connections
void CoopNetLoading(std::vector<unsigned int> &ids, std::vector<string> &names);   // host: connections that load the level
bool CoopNetComing(int nSlot, string &szName);      // host: has the level, but not yet in the game
bool CoopNetIsIn(int nSlot);                        // host: plays, is heard
unsigned int CoopNetSlotId(int nSlot);
bool CoopNetSomebodyThere();                        // host: another PC is in, or its connection is being made
void CoopNetGoesOn();                              // host: the paused game runs again because of that (log)
bool CoopNetBuildCmd(int nSlot, CXEntityProcessingCmd &cmd, bool &bAiming);
void CoopNetBeforeMove(int nSlot, CPlayer *pPlayer);
void CoopNetTellPlace(int nSlot);              // host: this player was moved, their PC is told in this frame
void CoopNetAfterMove(int nSlot, CPlayer *pPlayer, bool bFree);
void CoopNetForget(int nSlot);                     // they left the co-op game

// Beside each save (CoopNetSave.cpp calls these, CoopNetRoster.cpp): who the players are and what they carry.
void CoopNetRosterSave(string &szOut);             // between PrepareSave and FinishSave
void CoopNetRosterLoad(const char *szText);        // after OnStartOrLoad, before the level loads; 0 = nothing known

// Client.
void CoopNetWriteCmd(CStream &stm, CXEntityProcessingCmd &cmd, CPlayer *pPlayer);
bool CoopNetCommand(const char *szCmd);            // a server command of ours: handled
void CoopNetHeard(int nMsg, bool bOk);             // a message from the host was read (or could not be)
const char *CoopNetHello();                        // what the client says about itself
void CoopNetDisconnected(const char *szCause);
void CoopNetUserLeft();                            // the player ended it: no reconnecting

#endif // FC_LOCAL_COOP
#endif
