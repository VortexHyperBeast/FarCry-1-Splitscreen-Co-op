//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, the level's world and story (CoopNetWorld.cpp).
//////////////////////////////////////////////////////////////////////
#ifndef COOP_NET_WORLD_H
#define COOP_NET_WORLD_H

#ifdef FC_LOCAL_COOP

class CPlayer;

void CoopNetWorldInit();
void CoopNetWorldRole();                    // hosting, playing along or neither: tells the scripts
void CoopNetWorldFrame();                   // every frame, before the game's own update
void CoopNetWorldLate();                    // every frame, after the game moved everybody
void CoopNetTestView();                     // tester: F1
void CoopNetEndMyRide(EntityId idBody);
void CoopNetLeftSeat(EntityId idVehicle, EntityId idBody);   // client: the host took them out
void CoopNetUntie(struct IEntity *pEnt);        // this PC only: the body hangs on nothing any more
IEntity *CoopNetRideOf(EntityId idBody);    // the vehicle this player rides along in (0 = none)
void CoopRideLock(IEntity *pEnt, bool bLock);   // a seated body keeps its pose (CoopRide.cpp)
bool CoopNetP1Rides();                      // host: player 1 rides along (a joined player drives), CoopRide.cpp
void CoopNetRideEye(CPlayer *pPlayer, IEntity *pVeh, const Vec3 &vLook, Vec3 &vEye);
void CoopNetP1Camera();                     // host: player 1's camera while riding along
float CoopNetCutLeft();                     // host: seconds left of the cutscene that plays (-1 = none)
int  CoopNetCutHolds();                     // host: times the end of a cutscene waited for a slower PC
int  CoopNetCutGaveUp();                    // host: times it gave up waiting
void CoopNetWorldNewLevel();                // host: start or load
void CoopNetWorldGone();                    // client: the connection ended
void CoopNetWorldClass(const char *szClass);   // an entity class's script was loaded

// The level file's entities, in its order (the same on every PC).
void CoopNetLevelClear();
int  CoopNetLevelCount();
struct SCoopLevelLook                       // for the tests (CoopNetTest.cpp)
{
	const char *szClass;                    // 0 = not to be compared (no such thing, or a cutscene moves it)
	const char *szName, *szState;
	bool bGone, bHidden, bPlaced, bPickup, bDoor, bPerson;
	Vec3 v;
};
void CoopNetLevelLook(const unsigned short *pIdx, int n, SCoopLevelLook *pOut);
void CoopNetLevelEntity(EntityId id, const char *szClass, const Vec3 &vPos, const Vec3 &vAng);

#endif // FC_LOCAL_COOP
#endif
