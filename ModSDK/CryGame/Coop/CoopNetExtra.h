//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, the small things (CoopNetExtra.cpp).
//////////////////////////////////////////////////////////////////////
#ifndef COOP_NET_EXTRA_H
#define COOP_NET_EXTRA_H
#ifdef FC_LOCAL_COOP

void  CoopNetExtraInit();
void  CoopNetExtraFrame();                 // every frame, also in menus
// End of the campaign. Host: true = the others are being told, end the game a moment later.
bool  CoopNetEndWait();
bool  CoopNetEnding();                     // host: the campaign ends, nobody is thrown out
bool  CoopNetCampaignOver(const char *szCause);   // joined PC: the connection ended because of that
float CoopNetStealth(int idPlayer);        // joined PC: how much the enemies see of this player

#endif // FC_LOCAL_COOP
#endif
