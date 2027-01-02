//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: what the game was doing when it froze or crashed
// (CoopWatchdog.cpp writes it into coop_tracker.log).
//////////////////////////////////////////////////////////////////////
#ifndef COOP_WATCHDOG_H
#define COOP_WATCHDOG_H

#ifdef FC_LOCAL_COOP

// The part of the frame that runs now. Only string constants: the pointer is
// kept and read by another thread.
extern const char * volatile g_szCoopStep;
#define COOP_STEP(sz) (CoopStackLook(), CoopStepTime(), g_szCoopStep = (sz))

void CoopStepTime();                           // how long did the part that just ended take?
void CoopStackLook();                          // did the part that just ended leave something on the script stack?
void CoopStackFrame(struct IScriptSystem *pSS, const char *szLevel);   // start of a frame, outside every script
void CoopStackTestLeak(int nSlots);            // tester: leaves that much on it

void CoopMemoryFrame(struct IScriptSystem *pSS, int nLevelCount);   // one "memory:" line, five seconds into each level or load
// People's voices and gestures (AIHandler.cpp): counted, the first few after each load written.
enum { COOP_VOICE_PACK, COOP_VOICE_NO_PACK, COOP_GESTURE_PACK, COOP_VOICE, COOP_VOICE_PLAYED, COOP_VOICE_FAILED, COOP_GESTURE, COOP_GESTURE_FAILED, COOP_VOICE_KINDS };
void CoopVoiceNote(int nKind, const char *szWho, const char *szWhat);
extern bool g_bCoopKeepPacks;                  // tester (coop_event=keeppacks:1): packs are never let go of, as in the original game
void CoopGestureAsked(const char *szWho, bool bPack, bool bEntry);   // the tester's request reached AIHandler
void CoopVoiceSay(const char *szWhen, bool bNew);   // one line; new: after a load, the first few are written again
void CoopMemorySay(struct IScriptSystem *pSS, bool bFull);   // full: the heaps too, and the engine's own list in log.txt (slow)
void CoopWatchdogFrame();                      // a new frame starts (the first call starts the watchdog)
void CoopWatchdogLoading();                    // a level or save loads now: that may take long
void CoopWatchdogScript(const char *szCode);   // the co-op script that runs now
void CoopWatchdogClose(bool bOn);              // something that is too slow starts / ends: "slow:" lines say what the main thread does in it
void CoopWatchdogStop();                       // the game is shutting down

void CoopGammaFrame(void *hGameWnd);           // CoopGamma.cpp: a lost display, the gamma beside the main thread
void CoopDisplayTestLost(int nSeconds);
void CoopGammaTestHang(int nSeconds);
void CoopGammaStop();
bool CoopDisplayWaits();                       // the renderer waits for a lost display at this moment
extern struct ICVar *g_pCoopShaderKeep;
void CoopShaderKeepStart();                    // the results of the shader compiler the renderer starts are kept
extern int g_nCoopShaderRuns, g_nCoopShaderKept, g_nCoopShaderNone;   // how often it ran, how often the kept result was there

#else

#define COOP_STEP(sz)

#endif
#endif
