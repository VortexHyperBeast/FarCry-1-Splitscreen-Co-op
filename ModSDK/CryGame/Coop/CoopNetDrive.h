//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, vehicles a joined player drives (CoopNetDrive.cpp).
//////////////////////////////////////////////////////////////////////
#ifndef COOP_NET_DRIVE_H
#define COOP_NET_DRIVE_H

#ifdef FC_LOCAL_COOP

void CoopNetDriveWrite(CStream &stm, CPlayer *pPlayer);                       // client, end of every command: where my vehicle is
void CoopNetDriveRead(int nSlot, CStream &stm, CXServerSlot *pSlot);          // host
void CoopNetDriveApply(int nSlot, CPlayer *pPlayer, CXServerSlot *pSlot);     // host, every frame, before anybody is seated or drawn
void CoopNetDriveHost();                                                      // host, ten times a second
bool CoopNetDriveMsg(int nWhat, CStream &stm);                                // client: a message for this part
void CoopNetDriveClient();                                                    // client, every frame
void CoopNetDriveClear();
void CoopNetDriveJoined(int nSlot);                 // host: this player's PC has the level                                                     // another level, a load, the end

// Messages on eNetWorld (after EWorldMsg's own).
enum { eWGun = 20, eWHealth, eWPlace, eWWait, eWReady, eWRest, eWBinds, eWSeen, eWVote, eWVoteInfo, eWCutAt };

void CoopVoteNet(int nFrom);             // host: the main player of a joined PC voted to skip the scene
void CoopVoteNetMsg(int nFrom, CStream &stm);   // host: a joined PC's vote list (each player of it)
void CoopVoteInfoMsg(CStream &stm);      // client: the host says how the vote stands

void CoopNetFreeze(bool bOn);     // every frame while the game waits: driven vehicles stand; false: they go on as before

#endif // FC_LOCAL_COOP
#endif
