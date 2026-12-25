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

static unsigned __stdcall WatchdogThread(void *)
{
	LONG nLast = s_nFrames;
	DWORD nSince = GetTickCount(), nPrev = nSince;
	int nNotes = 0;
	while (!s_bStop)
	{
		Sleep(500);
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
				CoopTrack("freeze: no new frame for %u s, frame %d, doing: %s", (unsigned)(nStill / 1000), (int)nFrame, g_szCoopStep);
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

void CoopWatchdogFrame()
{
	InterlockedIncrement(&s_nFrames);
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

#endif // FC_LOCAL_COOP
