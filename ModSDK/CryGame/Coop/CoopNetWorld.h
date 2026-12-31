//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, the level's world and story (CoopNetWorld.cpp).
//////////////////////////////////////////////////////////////////////
#ifndef COOP_NET_WORLD_H
#define COOP_NET_WORLD_H

#ifdef FC_LOCAL_COOP

void CoopNetWorldInit();
void CoopNetWorldRole();                    // hosting, playing along or neither: tells the scripts
void CoopNetWorldFrame();                   // every frame, before the game's own update
void CoopNetWorldLate();                    // every frame, after the game moved everybody
void CoopNetTestView();                     // tester: F1
void CoopNetEndMyRide(EntityId idBody);
IEntity *CoopNetRideOf(EntityId idBody);    // client: the vehicle this player rides along in (0 = none)
void CoopNetWorldNewLevel();                // host: start or load
void CoopNetWorldGone();                    // client: the connection ended
void CoopNetWorldClass(const char *szClass);   // an entity class's script was loaded

// The level file's entities, in its order (the same on every PC).
void CoopNetLevelClear();
void CoopNetLevelEntity(EntityId id, const char *szClass, const Vec3 &vPos, const Vec3 &vAng);

#endif // FC_LOCAL_COOP
#endif
