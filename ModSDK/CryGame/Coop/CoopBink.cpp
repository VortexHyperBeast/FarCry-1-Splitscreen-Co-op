//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: binkw32.dll of the game, see CoopBink.h.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopBink.h"

typedef HBINK (__stdcall *PFN_Open)(const char *, unsigned int);
typedef void  (__stdcall *PFN_H)(HBINK);
typedef int   (__stdcall *PFN_HRet)(HBINK);
typedef int   (__stdcall *PFN_HInt)(HBINK, int);
typedef int   (__stdcall *PFN_Copy)(HBINK, void *, int, unsigned int, unsigned int, unsigned int, unsigned int);
typedef char *(__stdcall *PFN_Error)();
typedef int   (__stdcall *PFN_SoundSystem)(void *, unsigned int);
typedef void  (__stdcall *PFN_Tracks)(unsigned int, unsigned int *);
typedef void  (__stdcall *PFN_Track)(unsigned int);
typedef void  (__stdcall *PFN_HTrackInt)(HBINK, unsigned int, int);
typedef void  (__stdcall *PFN_Two)(unsigned int, unsigned int);

static struct SBinkDll
{
	bool bTried, bReady;
	PFN_Open Open;
	PFN_H Close, NextFrame;
	PFN_HRet Wait, DoFrame;
	PFN_HInt Pause, VideoOnOff, SoundOnOff;
	PFN_Copy Copy;
	PFN_Error Error;
	PFN_SoundSystem SoundSystem;
	void *pDirectSound, *pWaveOut;
	PFN_Tracks Tracks;
	PFN_Track Track;            // older players: one track number
	PFN_HTrackInt Volume, Pan;
	PFN_HInt VolumeOld, PanOld; // older players: no track number
	PFN_Two FrameRate;
} s_bink;

bool CoopBinkReady()
{
	SBinkDll &b = s_bink;
	if (b.bTried)
		return b.bReady;
	b.bTried = true;
	HMODULE h = GetModuleHandleA("binkw32.dll");
	if (!h)
		h = LoadLibraryA("binkw32.dll");   // Bin32, next to the game's exe
	if (!h)
	{
		CoopTrack("videos: binkw32.dll not found (error %u), story videos are left out", (unsigned)GetLastError());
		return false;
	}
	b.Open        = (PFN_Open)GetProcAddress(h, "_BinkOpen@8");
	b.Close       = (PFN_H)GetProcAddress(h, "_BinkClose@4");
	b.NextFrame   = (PFN_H)GetProcAddress(h, "_BinkNextFrame@4");
	b.Wait        = (PFN_HRet)GetProcAddress(h, "_BinkWait@4");
	b.DoFrame     = (PFN_HRet)GetProcAddress(h, "_BinkDoFrame@4");
	b.Pause       = (PFN_HInt)GetProcAddress(h, "_BinkPause@8");
	b.VideoOnOff  = (PFN_HInt)GetProcAddress(h, "_BinkSetVideoOnOff@8");
	b.SoundOnOff  = (PFN_HInt)GetProcAddress(h, "_BinkSetSoundOnOff@8");
	b.Copy        = (PFN_Copy)GetProcAddress(h, "_BinkCopyToBuffer@28");
	b.Error       = (PFN_Error)GetProcAddress(h, "_BinkGetError@0");
	b.SoundSystem = (PFN_SoundSystem)GetProcAddress(h, "_BinkSetSoundSystem@8");
	b.pDirectSound = (void *)GetProcAddress(h, "_BinkOpenDirectSound@4");
	b.pWaveOut    = (void *)GetProcAddress(h, "_BinkOpenWaveOut@4");
	b.Tracks      = (PFN_Tracks)GetProcAddress(h, "_BinkSetSoundTrack@8");
	b.Track       = (PFN_Track)GetProcAddress(h, "_BinkSetSoundTrack@4");
	b.Volume      = (PFN_HTrackInt)GetProcAddress(h, "_BinkSetVolume@12");
	b.VolumeOld   = (PFN_HInt)GetProcAddress(h, "_BinkSetVolume@8");
	b.Pan         = (PFN_HTrackInt)GetProcAddress(h, "_BinkSetPan@12");
	b.PanOld      = (PFN_HInt)GetProcAddress(h, "_BinkSetPan@8");
	b.FrameRate   = (PFN_Two)GetProcAddress(h, "_BinkSetFrameRate@8");
	b.bReady = b.Open && b.Close && b.NextFrame && b.Wait && b.DoFrame && b.Pause && b.Copy;
	CoopTrack("videos: the game's player %s (sound %s, volume %s, tracks %s)", b.bReady ? "found" : "does not have the functions needed, story videos are left out",
		b.SoundSystem && b.pDirectSound ? "yes" : "no", b.Volume ? "per track" : (b.VolumeOld ? "one" : "no"), b.Tracks ? "list" : (b.Track ? "one" : "no"));
	return b.bReady;
}

bool CoopBinkCanPlay(const char *szFile)
{
	if (!szFile || !szFile[0] || !CoopBinkReady())
		return false;
	HBINK h = BinkOpen(szFile, 0);
	if (!h)
		return false;
	BinkClose(h);
	return true;
}

HBINK BinkOpen(const char *szFile, unsigned int nFlags)
{
	return szFile && CoopBinkReady() ? s_bink.Open(szFile, nFlags) : 0;
}

// (a handle exists only when the player was found)
void BinkClose(HBINK h)          { if (h) s_bink.Close(h); }
int  BinkPause(HBINK h, int b)   { return h ? s_bink.Pause(h, b) : 0; }
int  BinkWait(HBINK h)           { return h ? s_bink.Wait(h) : 1; }
int  BinkDoFrame(HBINK h)        { return h ? s_bink.DoFrame(h) : 0; }
void BinkNextFrame(HBINK h)      { if (h) s_bink.NextFrame(h); }

int BinkCopyToBuffer(HBINK h, void *pDest, int nPitch, unsigned int nHeight, unsigned int x, unsigned int y, unsigned int nFlags)
{
	return h ? s_bink.Copy(h, pDest, nPitch, nHeight, x, y, nFlags) : 0;
}

char *BinkGetError()
{
	static char s_szNone[] = "no video player";
	char *sz = CoopBinkReady() && s_bink.Error ? s_bink.Error() : 0;
	return sz ? sz : s_szNone;
}

int BinkSoundUseDirectSound(unsigned int nParam)
{
	return CoopBinkReady() && s_bink.SoundSystem && s_bink.pDirectSound ? s_bink.SoundSystem(s_bink.pDirectSound, nParam) : 0;
}

int BinkSoundUseWaveOut()
{
	return CoopBinkReady() && s_bink.SoundSystem && s_bink.pWaveOut ? s_bink.SoundSystem(s_bink.pWaveOut, 0) : 0;
}

void BinkSetSoundTrack(unsigned int nTotal, unsigned long *pTracks)
{
	if (!CoopBinkReady())
		return;
	unsigned int nTrack = pTracks ? (unsigned int)*pTracks : 0;   // (never more than one here)
	if (s_bink.Tracks)
		s_bink.Tracks(nTotal ? 1 : 0, &nTrack);
	else if (s_bink.Track && nTotal)
		s_bink.Track(nTrack);
}

void BinkSetVolume(HBINK h, unsigned int nTrack, int nVolume)
{
	if (h && s_bink.Volume)
		s_bink.Volume(h, nTrack, nVolume);
	else if (h && s_bink.VolumeOld)
		s_bink.VolumeOld(h, nVolume);
}

void BinkSetPan(HBINK h, unsigned int nTrack, int nPan)
{
	if (h && s_bink.Pan)
		s_bink.Pan(h, nTrack, nPan);
	else if (h && s_bink.PanOld)
		s_bink.PanOld(h, nPan);
}

void BinkSetFrameRate(unsigned int nRate, unsigned int nDiv)
{
	if (CoopBinkReady() && s_bink.FrameRate)
		s_bink.FrameRate(nRate, nDiv);
}

int BinkSetVideoOnOff(HBINK h, int bOn) { return h && s_bink.VideoOnOff ? s_bink.VideoOnOff(h, bOn) : 0; }
int BinkSetSoundOnOff(HBINK h, int bOn) { return h && s_bink.SoundOnOff ? s_bink.SoundOnOff(h, bOn) : 0; }

#endif // FC_LOCAL_COOP
