//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: freeze and crash notes in coop_tracker.log.
//
// Build 200 stopped in Swamp with no crash file: the window still answered, the
// picture stood still, and nothing said where. A thread of its own looks at the
// frame count; when no frame starts for a while it writes down the part of the
// frame, the last co-op script, the game's windows (an error box can sit behind a
// borderless window) and the main thread's call stack, twice, so a loop and a
// wait can be told apart. Addresses are "module+offset": CryGame.dll's are looked
// up with the build's CryGame.pdb. It only reads, the game is left alone.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include <windows.h>
#include <process.h>
#include <IScriptSystem.h>
#include "CoopWatchdog.h"

void CoopTrack(const char *szFormat, ...);   // CoopTracker.cpp

const char * volatile g_szCoopStep = "start";

static const DWORD kFrozenMs  = 10000;    // no new frame for this long
static const DWORD kLoadingMs = 180000;   // while a level or save loads

static volatile LONG  s_nFrames = 0;
static volatile LONG  s_bLoading = 0;
static volatile LONG  s_bStop = 0;
static HANDLE         s_hMain = 0;        // the game's main thread
static HANDLE         s_hThread = 0;
static void          *s_pHandler = 0;
static bool           s_bStarted = false;
static DWORD          s_nMain = 0;
static char           s_szScript[200] = "";

typedef DWORD (WINAPI *PFN_GetMappedFileNameA)(HANDLE hProcess, LPVOID pv, LPSTR szName, DWORD nSize);
static PFN_GetMappedFileNameA s_pfnMappedName = 0;

// Code address as "module+offset"; false when it is not in a loaded module's code.
// (Asks Windows' memory manager, not its loader: the frozen thread may hold the
// loader's lock.)
static bool CodePlace(DWORD_PTR nAddr, char *szOut, int nOut)
{
	MEMORY_BASIC_INFORMATION mbi;
	if (!nAddr || !VirtualQuery((void *)nAddr, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT || mbi.Type != MEM_IMAGE)
		return false;
	if (!(mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) || (mbi.Protect & PAGE_GUARD))
		return false;
	char szPath[MAX_PATH] = "";
	DWORD n = s_pfnMappedName ? s_pfnMappedName(GetCurrentProcess(), (void *)nAddr, szPath, sizeof(szPath) - 1) : 0;
	szPath[n < sizeof(szPath) ? n : sizeof(szPath) - 1] = 0;
	const char *szName = strrchr(szPath, '\\');
	_snprintf(szOut, nOut, "%s+%X", szName ? szName + 1 : "?", (unsigned)(nAddr - (DWORD_PTR)mbi.AllocationBase));
	szOut[nOut - 1] = 0;
	return true;
}

// A return address has a call instruction right before it.
static bool AfterCall(DWORD_PTR nAddr)
{
	unsigned char b[7];
	SIZE_T nRead = 0;
	if (!ReadProcessMemory(GetCurrentProcess(), (void *)(nAddr - 7), b, sizeof(b), &nRead) || nRead != sizeof(b))
		return false;
	if (b[2] == 0xE8)
		return true;                                   // call rel32
	if (b[1] == 0xFF && (b[2] & 0x38) == 0x10)
		return true;                                   // call [mem32], call [reg+disp32]
	if (b[5] == 0xFF && (b[6] & 0x38) == 0x10)
		return true;                                   // call reg, call [reg]
	if (b[4] == 0xFF && (b[5] & 0x38) == 0x10)
		return true;                                   // call [reg+disp8]
	return b[3] == 0xFF && (b[4] & 0x38) == 0x10;      // call [reg+reg+disp8]
}

// One line with the code address and what looks like return addresses on the stack.
static void WriteStack(const char *szWhat, DWORD_PTR nIp, const DWORD_PTR *pStack, int nStack)
{
	char szLine[900], sz[MAX_PATH];
	if (!CodePlace(nIp, sz, sizeof(sz)))
		_snprintf(sz, sizeof(sz), "%08X", (unsigned)nIp);
	sz[sizeof(sz) - 1] = 0;
	_snprintf(szLine, sizeof(szLine), "%s: at %s, called from", szWhat, sz);
	szLine[sizeof(szLine) - 1] = 0;
	int nFound = 0;
	for (int i = 0; i < nStack && nFound < 28; i++)
	{
		if (!CodePlace(pStack[i], sz, sizeof(sz)) || !AfterCall(pStack[i]))
			continue;
		if (strlen(szLine) + strlen(sz) + 2 >= sizeof(szLine))
			break;
		strcat(szLine, " ");
		strcat(szLine, sz);
		nFound++;
	}
	CoopTrack("%s", szLine);
}

static void WriteMainStack(const char *szWhat)
{
#ifdef _M_IX86
	static DWORD_PTR s_stack[4096];
	CONTEXT ctx;
	memset(&ctx, 0, sizeof(ctx));
	ctx.ContextFlags = CONTEXT_CONTROL;
	// Nothing but reading while it stands still: it may hold any lock.
	if (SuspendThread(s_hMain) == (DWORD)-1)
		return;
	SIZE_T nRead = 0;
	BOOL bOk = GetThreadContext(s_hMain, &ctx);
	if (bOk)
	{
		// (less than asked for near the end of the stack: in pages)
		for (int k = 0; k < 4; k++)
		{
			SIZE_T n = 0;
			if (!ReadProcessMemory(GetCurrentProcess(), (void *)(ctx.Esp + k * 4096), (char *)s_stack + k * 4096, 4096, &n) || n != 4096)
				break;
			nRead += n;
		}
	}
	ResumeThread(s_hMain);
	if (bOk)
		WriteStack(szWhat, ctx.Eip, s_stack, (int)(nRead / sizeof(DWORD_PTR)));
#endif
}

static BOOL CALLBACK ListChild(HWND hWnd, LPARAM)
{
	WCHAR w[160] = L"";
	char sz[200] = "";
	if (InternalGetWindowText(hWnd, w, 159) > 0 && WideCharToMultiByte(CP_ACP, 0, w, -1, sz, sizeof(sz) - 1, 0, 0) > 0)
		CoopTrack("freeze:   it says \"%s\"", sz);
	return TRUE;
}

static BOOL CALLBACK ListWindow(HWND hWnd, LPARAM)
{
	DWORD nPid = 0, nThread = GetWindowThreadProcessId(hWnd, &nPid);
	if (nPid != GetCurrentProcessId() || !IsWindowVisible(hWnd))
		return TRUE;
	WCHAR w[160] = L"";
	char szTitle[200] = "", szClass[80] = "";
	if (InternalGetWindowText(hWnd, w, 159) > 0)
		WideCharToMultiByte(CP_ACP, 0, w, -1, szTitle, sizeof(szTitle) - 1, 0, 0);
	GetClassNameA(hWnd, szClass, sizeof(szClass));
	CoopTrack("freeze: window \"%s\" (class %s)%s%s%s", szTitle, szClass, nThread == s_nMain ? ", the game's thread" : "",
		GetForegroundWindow() == hWnd ? ", in front" : "", IsWindowEnabled(hWnd) ? "" : ", switched off by a dialog");
	if (strcmp(szClass, "#32770") == 0)   // a dialog or message box: its text
		EnumChildWindows(hWnd, ListChild, 0);
	return TRUE;
}

// While something short but too slow runs (CoopWatchdogClose): what the main thread does, every 0.4 s.
static volatile LONG s_nCloseAt = 0;           // GetTickCount() of its start, 0 = nothing
static void WatchClose()
{
	static LONG s_nOf = 0;
	static int  s_nWritten = 0;
	LONG nAt = s_nCloseAt;
	if (!nAt)
		return;
	if (nAt != s_nOf)
	{
		s_nOf = nAt;
		s_nWritten = 0;
	}
	DWORD nMs = GetTickCount() - (DWORD)nAt;
	if ((LONG)nMs < 0)                          // (its start has the lowest bit set: up to 1 ms ahead of the clock)
		return;
	if (s_nWritten >= 6 || nMs < 200 + (DWORD)s_nWritten * 400)
		return;
	s_nWritten++;
	char sz[80];
	_snprintf(sz, sizeof(sz), "slow: main thread after %u ms", (unsigned)nMs);
	sz[sizeof(sz) - 1] = 0;
	WriteMainStack(sz);
}

void CoopWatchdogClose(bool bOn)
{
	InterlockedExchange(&s_nCloseAt, bOn ? (LONG)(GetTickCount() | 1) : 0);
}

static unsigned __stdcall WatchdogThread(void *)
{
	LONG nLast = s_nFrames;
	DWORD nSince = GetTickCount(), nPrev = nSince;
	int nNotes = 0;
	while (!s_bStop)
	{
		for (int k = 0; k < 10 && !s_bStop; k++)
		{
			Sleep(50);
			WatchClose();
		}
		DWORD nNow = GetTickCount();
		if (nNow - nPrev > 4000)
		{
			// this thread did not run either (the PC slept): not the game's fault
			nSince = nNow;
		}
		nPrev = nNow;
		LONG nFrame = s_nFrames;
		if (nFrame != nLast)
		{
			if (nNotes)
				CoopTrack("freeze: over, frames again after %u s", (unsigned)((nNow - nSince) / 1000));
			nLast = nFrame;
			nSince = nNow;
			nNotes = 0;
			continue;
		}
		DWORD nStill = nNow - nSince, nLimit = s_bLoading ? kLoadingMs : kFrozenMs;
		// at once, a second later (same place = a wait), and once more after a minute
		if ((nNotes == 0 && nStill > nLimit) || (nNotes == 1 && nStill > nLimit + 1000) || (nNotes == 2 && nStill > nLimit + 60000))
		{
			nNotes++;
			if (nNotes != 2)
			{
				char szScript[200];
				memcpy(szScript, s_szScript, sizeof(szScript));
				szScript[sizeof(szScript) - 1] = 0;
				CoopTrack("freeze: no new frame for %u s, frame %d, doing: %s%s", (unsigned)(nStill / 1000), (int)nFrame, g_szCoopStep,
					CoopDisplayWaits() ? " - only waiting for its lost display (fullscreen, another program took the screen)" : "");
				CoopTrack("freeze: last co-op script: %s", szScript);
				EnumWindows(ListWindow, 0);
			}
			WriteMainStack(nNotes == 1 ? "freeze: main thread" : (nNotes == 2 ? "freeze: main thread, 1 s later" : "freeze: main thread, 1 min later"));
		}
	}
	return 0;
}

// Errors as they happen. Windows calls this before anything else, also for errors
// the game or a driver then takes care of: noted, never stopped.
static LONG CALLBACK NoteException(EXCEPTION_POINTERS *pEx)
{
	static volatile LONG s_nNoted = 0, s_bBusy = 0;
	static DWORD_PTR s_nSeen[8];
	DWORD nCode = pEx->ExceptionRecord->ExceptionCode;
	if (nCode != EXCEPTION_ACCESS_VIOLATION && nCode != EXCEPTION_ILLEGAL_INSTRUCTION && nCode != EXCEPTION_INT_DIVIDE_BY_ZERO &&
		nCode != EXCEPTION_PRIV_INSTRUCTION && nCode != EXCEPTION_STACK_OVERFLOW && nCode != 0xC0000374)
		return EXCEPTION_CONTINUE_SEARCH;
	if (s_nNoted >= 8 || InterlockedExchange(&s_bBusy, 1))
		return EXCEPTION_CONTINUE_SEARCH;
	DWORD_PTR nAt = (DWORD_PTR)pEx->ExceptionRecord->ExceptionAddress;
	bool bSeen = false;
	for (int i = 0; i < s_nNoted; i++)
		if (s_nSeen[i] == nAt)
			bSeen = true;
	if (!bSeen)
	{
		s_nSeen[s_nNoted] = nAt;
		InterlockedIncrement(&s_nNoted);
		if (nCode == EXCEPTION_STACK_OVERFLOW)
		{
			// (hardly any stack left to write with)
			OutputDebugStringA("[Coop] stack overflow\n");
		}
		else
		{
			CoopTrack("error %08X (%s thread), doing: %s; last co-op script: %.150s", (unsigned)nCode,
				GetCurrentThreadId() == s_nMain ? "main" : "another", g_szCoopStep, s_szScript);
#ifdef _M_IX86
			static DWORD_PTR s_stack[2048];
			SIZE_T nRead = 0;
			for (int k = 0; k < 2; k++)
			{
				SIZE_T n = 0;
				if (!ReadProcessMemory(GetCurrentProcess(), (void *)(pEx->ContextRecord->Esp + k * 4096), (char *)s_stack + k * 4096, 4096, &n) || n != 4096)
					break;
				nRead += n;
			}
			WriteStack("error", nAt, s_stack, (int)(nRead / sizeof(DWORD_PTR)));
#endif
		}
	}
	InterlockedExchange(&s_bBusy, 0);
	return EXCEPTION_CONTINUE_SEARCH;
}

// Stutter: which part of a slow frame took the time. Lines "stutter:" in the tracker.
static __int64     s_nPerf = 0, s_nStepAt = 0, s_nFrameAt = 0, s_nSlowest = 0;
static const char *s_szSlowest = "";

static __int64 PerfNow()
{
	LARGE_INTEGER n;
	QueryPerformanceCounter(&n);
	return n.QuadPart;
}

void CoopStepTime()
{
	if (GetCurrentThreadId() != s_nMain || !s_nPerf)
		return;
	__int64 nNow = PerfNow();
	if (s_nStepAt && nNow - s_nStepAt > s_nSlowest)
	{
		s_nSlowest = nNow - s_nStepAt;
		s_szSlowest = g_szCoopStep;
	}
	s_nStepAt = nNow;
}

static void StutterFrame()
{
	static DWORD s_nSaidAt = 0, s_nLoadedAt = 0;
	static int   s_nSaid = 0, s_nQuiet = 0;
	if (!s_nPerf)
	{
		LARGE_INTEGER f;
		s_nPerf = QueryPerformanceFrequency(&f) ? f.QuadPart : 0;
		return;
	}
	CoopStepTime();
	__int64 nNow = s_nStepAt;
	int nMs = s_nFrameAt ? (int)((nNow - s_nFrameAt) * 1000 / s_nPerf) : 0;
	s_nFrameAt = nNow;
	if (s_bLoading)
		s_nLoadedAt = GetTickCount();
	else if (nMs >= 80)
	{
		// (five seconds apart, 300 a run: the log must not be what makes the game slow)
		if (s_nSaid >= 300 || (s_nSaid && GetTickCount() - s_nSaidAt < 5000))
			s_nQuiet++;
		else
		{
			s_nSaid++;
			s_nSaidAt = GetTickCount();
			CoopTrack("stutter: a frame of %d ms, %d ms of it during: %s%s (%d more not written)", nMs, (int)(s_nSlowest * 1000 / s_nPerf), s_szSlowest,
				s_nLoadedAt && GetTickCount() - s_nLoadedAt < 5000 ? " [just loaded]" : "", s_nQuiet);
			s_nQuiet = 0;
		}
	}
	s_nSlowest = 0;
}

void CoopWatchdogFrame()
{
	InterlockedIncrement(&s_nFrames);
	if (s_bStarted)
		StutterFrame();
	s_bLoading = 0;
	COOP_STEP("co-op: start of the frame");
	if (s_bStarted)
		return;
	s_bStarted = true;
	s_nMain = GetCurrentThreadId();
	HMODULE hKernel = GetModuleHandleA("kernel32.dll");
	if (hKernel)
		s_pfnMappedName = (PFN_GetMappedFileNameA)GetProcAddress(hKernel, "K32GetMappedFileNameA");
	s_bStop = 0;
	s_pHandler = AddVectoredExceptionHandler(0, NoteException);
	if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &s_hMain, 0, FALSE, DUPLICATE_SAME_ACCESS))
		return;
	s_hThread = (HANDLE)_beginthreadex(0, 0, WatchdogThread, 0, 0, 0);
}

void CoopWatchdogLoading()
{
	s_bLoading = 1;
	COOP_STEP("loading a level or save");
}

void CoopWatchdogScript(const char *szCode)
{
	int i = 0;
	for (; szCode && szCode[i] && i < (int)sizeof(s_szScript) - 1; i++)
		s_szScript[i] = szCode[i];
	s_szScript[i] = 0;
}

void CoopWatchdogStop()
{
	// Before the DLL can be unloaded: neither may run any more.
	if (!s_bStarted)
		return;
	s_bStarted = false;
	s_bStop = 1;
	if (s_pHandler)
		RemoveVectoredExceptionHandler(s_pHandler);
	s_pHandler = 0;
	if (s_hThread)
	{
		WaitForSingleObject(s_hThread, 3000);
		CloseHandle(s_hThread);
	}
	s_hThread = 0;
	if (s_hMain)
		CloseHandle(s_hMain);
	s_hMain = 0;
}

//////////////////////////////////////////////////////////////////////
// The script stack.
//
// The engine gives the scripts one stack of 1024 places. Code that leaves something on
// it outside a script call takes a place for good; when they are used up every deeper
// script stops with "stack overflow", and soon the engine writes past the end (a joined
// PC in Dam after 64 minutes, build 381). Here every frame begins with a look: a number
// read through the engine's GetGlobalValue(int) comes from the first place of the stack,
// so it is only right while the stack is empty. Not for ten frames: taken off, back to
// the height an unfinished table walk (begun on the empty stack) remembers.
//////////////////////////////////////////////////////////////////////
static IScriptSystem *s_pStackSS = 0;
static IScriptObject *s_pStackMark = 0;
static bool           s_bStackBase = false;    // the mark was made on an empty stack
static int            s_nStackDirty = 0, s_nStackCleaned = 0, s_nStackLevel = 0, s_nStackSayIn = 0;
static const char    *s_szStackStep = 0;
static char           s_szStackScript[160] = "";
static char           s_szStackLevel[64] = "";
static const int      kStackProbe = 7391;

static bool StackEmpty()
{
	int n = 0;
	return s_pStackSS->GetGlobalValue("g_CoopStackProbe", n) && n == kStackProbe;
}

static void StackMark()
{
	// Begun, and its two places taken off again: the walk over an empty table ends at once
	// and leaves only the table.
	if (!s_pStackMark->BeginIteration())
		return;
	s_pStackMark->MoveNext();
	s_pStackMark->EndSetGetChain();
}

void CoopStackLook()
{
	if (!s_pStackMark || !s_bStackBase || s_szStackStep || s_nStackDirty || GetCurrentThreadId() != s_nMain || StackEmpty())
		return;
	s_szStackStep = g_szCoopStep;
	strncpy(s_szStackScript, s_szScript, sizeof(s_szStackScript) - 1);
}

void CoopStackFrame(IScriptSystem *pSS, const char *szLevel)
{
	if (!pSS)
		return;
	if (pSS != s_pStackSS || !s_pStackMark)
	{
		s_pStackSS = pSS;
		pSS->SetGlobalValue("g_CoopStackProbe", kStackProbe);
		s_pStackMark = pSS->CreateObject();
		if (!s_pStackMark)
			return;
		s_bStackBase = StackEmpty();
		StackMark();
		CoopTrack("script stack: %s at the start", s_bStackBase ? "empty" : "NOT empty");
	}
	if (!s_bStackBase)
		return;
	if (StackEmpty())
	{
		s_nStackDirty = 0;
		s_szStackStep = 0;
	}
	else if (++s_nStackDirty >= 10)
	{
		s_pStackMark->EndIteration();
		StackMark();
		pSS->SetGlobalValue("g_CoopStackProbe", kStackProbe);
		s_nStackDirty = 0;
		s_nStackCleaned++;
		s_nStackLevel++;
		bool bOk = StackEmpty();
		if (s_nStackCleaned <= 20 || s_nStackCleaned % 100 == 0 || !bOk)
			CoopTrack("script stack: something was left on it, %s (number %d; during: %s; last co-op script: %s)", bOk ? "taken off" : "could NOT be taken off", s_nStackCleaned,
				s_szStackStep ? s_szStackStep : "?", s_szStackScript);
		s_szStackStep = 0;
		if (!bOk)
		{
			// (nothing that can be helped here: looking on would only fill the log)
			s_bStackBase = false;
			return;
		}
	}
	// A new level: how things stand, five seconds in.
	if (szLevel && szLevel[0] && stricmp(szLevel, s_szStackLevel) != 0)
	{
		strncpy(s_szStackLevel, szLevel, sizeof(s_szStackLevel) - 1);
		s_nStackSayIn = 300;
	}
	if (s_nStackSayIn > 0 && --s_nStackSayIn == 0)
	{
		char sz[160];
		_snprintf(sz, sizeof(sz), "if (Coop_WrapReport) then Coop_WrapReport(\"script stack %s, cleaned %d times since the last level, %d in all\"); end", StackEmpty() ? "empty" : "NOT empty", s_nStackLevel, s_nStackCleaned);
		sz[sizeof(sz) - 1] = 0;
		pSS->ExecuteBuffer(sz, strlen(sz));
		s_nStackLevel = 0;
	}
}

//////////////////////////////////////////////////////////////////////
// Memory (run 499: each copy kept about 200 MB over 19 level changes). What the
// process holds, and the largest hole left in its address space: a 32-bit game
// stops when no hole is big enough, long before the PC's memory is full.
//////////////////////////////////////////////////////////////////////
static int s_nVoice[COOP_VOICE_KINDS], s_nVoiceSaid[COOP_VOICE_KINDS];

bool g_bCoopKeepPacks = false;

void CoopGestureAsked(const char *szWho, bool bPack, bool bEntry)
{
	CoopTrack("gesture: the request reached %s: gesture pack %s, this gesture %s", szWho ? szWho : "?", bPack ? "there" : "NOT there", bEntry ? "in it" : "NOT in it");
}

void CoopVoiceNote(int nKind, const char *szWho, const char *szWhat)
{
	static const char *s_szKind[COOP_VOICE_KINDS] = { 0, 0, 0, "says", "voice is playing", "voice FAILED", "gesture", "gesture FAILED" };
	if (nKind < 0 || nKind >= COOP_VOICE_KINDS)
		return;
	s_nVoice[nKind]++;
	if (s_szKind[nKind] && s_nVoiceSaid[nKind] < 4)
	{
		s_nVoiceSaid[nKind]++;
		CoopTrack("voices: %s: %s %s", szWho ? szWho : "", s_szKind[nKind], szWhat ? szWhat : "");
	}
}

void CoopVoiceSay(const char *szWhen, bool bNew)
{
	CoopTrack("voices: %s, since the game was started: people with a voice pack %d, without %d, with a gesture pack %d; lines said %d, playing %d, failed %d; gestures %d, failed %d",
		szWhen, s_nVoice[COOP_VOICE_PACK], s_nVoice[COOP_VOICE_NO_PACK], s_nVoice[COOP_GESTURE_PACK], s_nVoice[COOP_VOICE], s_nVoice[COOP_VOICE_PLAYED],
		s_nVoice[COOP_VOICE_FAILED], s_nVoice[COOP_GESTURE], s_nVoice[COOP_GESTURE_FAILED]);
	if (bNew)
		memset(s_nVoiceSaid, 0, sizeof(s_nVoiceSaid));
}

void CoopMemorySay(IScriptSystem *pSS, bool bFull)
{
	CoopVoiceSay("now", false);
	const DWORD nStart = GetTickCount();
	SYSTEM_INFO si;
	GetSystemInfo(&si);
	SIZE_T nPrivate = 0, nImage = 0, nMapped = 0, nReserved = 0, nFree = 0, nHole = 0;
	MEMORY_BASIC_INFORMATION mbi;
	for (char *p = (char *)si.lpMinimumApplicationAddress; p < (char *)si.lpMaximumApplicationAddress && VirtualQuery(p, &mbi, sizeof(mbi)); )
	{
		if (mbi.State == MEM_FREE)
		{
			nFree += mbi.RegionSize;
			if (mbi.RegionSize > nHole)
				nHole = mbi.RegionSize;
		}
		else if (mbi.State == MEM_RESERVE)
			nReserved += mbi.RegionSize;
		else if (mbi.Type == MEM_IMAGE)
			nImage += mbi.RegionSize;
		else if (mbi.Type == MEM_MAPPED)
			nMapped += mbi.RegionSize;
		else
			nPrivate += mbi.RegionSize;
		char *pNext = (char *)mbi.BaseAddress + mbi.RegionSize;
		if (pNext <= p)
			break;
		p = pNext;
	}
	CoopTrack("memory: %u MB own, %u programs, %u mapped, %u only reserved; %u MB of addresses free, largest hole %u MB (%u ms)", (unsigned)(nPrivate >> 20), (unsigned)(nImage >> 20),
		(unsigned)(nMapped >> 20), (unsigned)(nReserved >> 20), (unsigned)(nFree >> 20), (unsigned)(nHole >> 20), (unsigned)(GetTickCount() - nStart));
	const char *szLua = "if (gcinfo and Game and Game.CoopTrack) then Game:CoopTrack(\"memory: scripts \"..gcinfo()..\" KB\"); end";
	if (pSS)
		pSS->ExecuteBuffer(szLua, strlen(szLua));
	// (The engine numbers every look-up of a script function, never reusing a number, and the
	// script's numbers are exact up to 16.7 million only.)
	HSCRIPTFUNCTION hF = pSS ? pSS->GetFunctionPtr("tostring") : 0;
	if (hF)
	{
		CoopTrack("memory: %u script function handles given out so far", (unsigned)hF);
		pSS->ReleaseFunc(hF);
	}
	if (!bFull)
		return;
	// How many script objects the C++ side holds: the highest number among 4000 new ones, less those.
	if (pSS)
	{
		const int kTry = 4000;
		static IScriptObject *s_try[kTry];
		int nMost = 0;
		for (int i = 0; i < kTry; i++)
		{
			s_try[i] = pSS->CreateEmptyObject();
			if (s_try[i] && s_try[i]->GetRef() > nMost)
				nMost = s_try[i]->GetRef();
		}
		for (int i = kTry - 1; i >= 0; i--)
			if (s_try[i])
				s_try[i]->Release();
		CoopTrack("memory: about %d script objects held by the game's own code", nMost - kTry);
	}
	// In use, or given back and only kept by the heap?
	HANDLE heaps[64];
	DWORD nHeaps = GetProcessHeaps(64, heaps);
	for (DWORD h = 0; h < nHeaps && h < 64; h++)
	{
		if (!HeapLock(heaps[h]))
			continue;
		SIZE_T nBusy = 0, nOpen = 0;
		unsigned int nBlocks = 0;
		PROCESS_HEAP_ENTRY e;
		e.lpData = 0;
		while (HeapWalk(heaps[h], &e))
		{
			if (e.wFlags & PROCESS_HEAP_ENTRY_BUSY)
			{
				nBusy += e.cbData;
				nBlocks++;
			}
			else if (!(e.wFlags & (PROCESS_HEAP_REGION | PROCESS_HEAP_UNCOMMITTED_RANGE)))
				nOpen += e.cbData;
		}
		HeapUnlock(heaps[h]);
		if (nBusy + nOpen >= (1 << 20))
			CoopTrack("memory: heap %u: %u MB in use in %u blocks, %u MB free inside it", (unsigned)h, (unsigned)(nBusy >> 20), nBlocks, (unsigned)(nOpen >> 20));
	}
	const char *szDump = "if (Coop_Census) then Coop_Census(); end; if (System and System.DumpMemStats) then System:DumpMemStats(); end";
	if (pSS)
		pSS->ExecuteBuffer(szDump, strlen(szDump));
	CoopTrack("memory: looked at everything in %u ms, the engine's own list is in log.txt", (unsigned)(GetTickCount() - nStart));
}

void CoopMemoryFrame(IScriptSystem *pSS, int nLevelCount)
{
	static int s_nLevel = -1, s_nSayIn = 0;
	if (nLevelCount != s_nLevel)
	{
		s_nLevel = nLevelCount;
		s_nSayIn = 300;
	}
	if (s_nSayIn > 0 && --s_nSayIn == 0)
		CoopMemorySay(pSS, false);
}

void CoopStackTestLeak(int nSlots)
{
	if (!s_pStackSS)
		return;
	nSlots = nSlots < 1 ? 1 : (nSlots > 900 ? 900 : nSlots);
	CoopTrack("event 'stackleak': %d places of the script stack are left taken", nSlots);
	static IScriptObject *s_pLeak = 0;
	if (!s_pLeak)
		s_pLeak = s_pStackSS->CreateObject();
	for (int i = 0; i < nSlots && s_pLeak; i++)
		s_pLeak->BeginSetGetChain();
}

#endif // FC_LOCAL_COOP
