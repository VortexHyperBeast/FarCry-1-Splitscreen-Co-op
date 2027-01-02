//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, players, enemies and pickups (CoopNetPlayers.cpp).
//////////////////////////////////////////////////////////////////////
#ifndef COOP_NET_PLAYERS_H
#define COOP_NET_PLAYERS_H

#ifdef FC_LOCAL_COOP

struct IEntity;
class CPlayer;

void CoopNetPlayersInit();
void CoopNetPlayersFrame();                       // every frame, before the game's own update
void CoopNetPlayersLate();                        // every frame, after the game moved everybody
void CoopNetPlayersNewLevel();                    // host: start or load
void CoopNetPlayersClass(const char *szClass);    // an entity class's script was loaded

// Host: what a client says with every command.
void CoopNetGuestState(int nSlot, unsigned int nSeq, BYTE nLimp, bool bUse);
void CoopNetGuestForget(int nSlot);
bool CoopNetUseHeld(int nSlot);                   // the use button of a player on another PC is held
void CoopNetSpeech(IEntity *pEnt, const char *szFile, int nVolume, float fMin, float fMax);
void CoopNetRadio(const char *szFile, int nVolume);

// Client.
unsigned int CoopNetTeamSeq();
bool CoopNetTagAlert(EntityId id);
void CoopNetSendTag(EntityId id);
void CoopNetAskTeleport();
void CoopNetKnowWeapon(CPlayer *pPlayer, int nWeapon);

bool CoopNetRealPlace(const Vec3 &v);             // a place in a level, all numbers
void CoopNetPrimeBody(IEntity *pE);              // joined PC: before the first smoothed step of a new body
void CoopNetNewBody(IEntity *pE, const Vec3 &vTo); // new physics for a living body

int CoopVirtualSlot(void *pThunk);                // CoopManager.cpp: vtable slot of a virtual function

extern int g_nCoopInPlayerUpdate;
struct SCoopInPlayerUpdate
{
	SCoopInPlayerUpdate()  { g_nCoopInPlayerUpdate++; }
	~SCoopInPlayerUpdate() { g_nCoopInPlayerUpdate--; }
};

#endif // FC_LOCAL_COOP
#endif
