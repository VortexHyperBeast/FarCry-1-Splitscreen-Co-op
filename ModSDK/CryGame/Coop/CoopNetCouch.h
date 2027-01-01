//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, more than one player on a joining PC (CoopNetCouch.cpp).
//////////////////////////////////////////////////////////////////////
#ifndef COOP_NET_COUCH_H
#define COOP_NET_COUCH_H

#ifdef FC_LOCAL_COOP

class CStream;
class CPlayer;
class CXEntityProcessingCmd;

// What goes to the host for one player (CoopOnline.cpp): the last three commands' buttons, the look, the place.
struct SCoopNetHist
{
	unsigned int nSeq;
	unsigned int nHist[3][2];
	void Clear() { nSeq = 0; memset(nHist, 0, sizeof(nHist)); }
	SCoopNetHist() { Clear(); }
};
void CoopNetWritePlayer(CStream &stm, SCoopNetHist &h, CXEntityProcessingCmd &cmd, CPlayer *pPlayer, unsigned char nTpAck, bool bUse);

// Client. "Local slot" = place in m_players here (0 = the one at the keyboard); c = 1-3: second, third, fourth player of this PC.
bool CoopNetCouchAsk(int nPad);               // somebody with this controller wants to play here too
void CoopNetCouchLeave(int nLocal);
int  CoopNetCouchHostOf(int nLocal);          // client: the host's slot of the player in this local slot (> 0), -1 = none
int  CoopNetCouchOf(int nLocal);              // c of the player in this local slot, 0 = plays on another PC (or is the first one here)
int  CoopNetCouchSlot(int c);                 // their local slot, -1 = not in
int  CoopNetCouchPad(int c);
bool CoopNetCouchHasPad(int nPad);            // in, or asked for and not answered yet
void CoopNetCouchSetPad(int nLocal, int nPad);
bool CoopNetCouchSent(int c);                 // their command went out: once per packet
void CoopNetCouchFrame();                     // every frame while my own body is there
void CoopNetCouchWrite(CStream &stm);         // end of every command packet
bool CoopNetCouchCommand(const char *szCmd);  // "COOP COUCH", "COOP CTP"
void CoopNetCouchLost();                      // the connection ended: they ask again when it is back
void CoopNetCouchClear();                     // not in that game any more

// Host.
int  CoopNetCouchMain(int nSlot);             // the player whose PC this one plays on too, 0 = has their own
void CoopNetPlayersCouch(int nSlot);          // their PC has (another) body for them: tell everything again
void CoopNetWorldCouch(int nSlot);

// Messages to and from one of several players of a PC (CoopNetMsg.cpp).
int  CoopNetForLocal();                       // client, in a handler: the local slot the message is for
struct SCoopNetAs                             // client: what is sent meanwhile comes from this local slot
{
	int m_nOld;
	SCoopNetAs(int nLocal);
	~SCoopNetAs();
};

#endif // FC_LOCAL_COOP
#endif
