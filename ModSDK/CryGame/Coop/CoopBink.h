//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: the game's story videos (.bik).
//
// The MOD SDK is built without video playback (NOT_USE_BINK_SDK), so with a
// mod's CryGame.dll every story video "ended" the moment it started. The game
// ships the player itself (Bin32\binkw32.dll): this file finds its functions at
// run time, by their exported names, under the names UIVideoPanel.cpp calls.
// No header or library of the video SDK is used. An exported name carries the
// size of its arguments (@8, @12), so a function of another shape is not found
// instead of called wrongly; without the DLL videos are left out as before.
//////////////////////////////////////////////////////////////////////
#ifndef COOP_BINK_H
#define COOP_BINK_H

struct SCoopBink          // the start of the player's own structure
{
	unsigned int Width;
	unsigned int Height;
	unsigned int Frames;
	unsigned int FrameNum;    // from 1
};
typedef SCoopBink *HBINK;

#define BINKSNDTRACK     0x00004000u
#define BINKFROMMEMORY   0x04000000u
#define BINKCOPYALL      0x80000000u
#define BINKSURFACE32    3u

bool CoopBinkReady();                    // the player was found
bool CoopBinkCanPlay(const char *szFile); // and opens this file

HBINK BinkOpen(const char *szFile, unsigned int nFlags);
void  BinkClose(HBINK h);
int   BinkPause(HBINK h, int bPause);
int   BinkWait(HBINK h);
int   BinkDoFrame(HBINK h);
void  BinkNextFrame(HBINK h);
int   BinkCopyToBuffer(HBINK h, void *pDest, int nPitch, unsigned int nHeight, unsigned int x, unsigned int y, unsigned int nFlags);
char *BinkGetError();
int   BinkSoundUseDirectSound(unsigned int nParam);
int   BinkSoundUseWaveOut();
void  BinkSetSoundTrack(unsigned int nTotal, unsigned long *pTracks);
void  BinkSetVolume(HBINK h, unsigned int nTrack, int nVolume);
void  BinkSetPan(HBINK h, unsigned int nTrack, int nPan);
void  BinkSetFrameRate(unsigned int nRate, unsigned int nDiv);
int   BinkSetVideoOnOff(HBINK h, int bOn);
int   BinkSetSoundOnOff(HBINK h, int bOn);
inline void *BinkLogoAddress() { return 0; }

#endif
