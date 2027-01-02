//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: a lost display, and the screen's gamma.
//
// In exclusive fullscreen Windows can take the display away (another window comes
// up, a mode change). The renderer (XRenderD3D9.dll) then waits in WaitForDevice, an
// endless loop: it asks Direct3D again and again and sets the desktop's gamma each
// time. Build 233 stood in there for good (Pier, 23 Dec 2026) with the game's window
// in front. Two of the renderer's Windows calls go through here:
// - PeekMessage: the loop only took the messages of the game's window, so those of
//   Direct3D's own window stayed lying. Now all of this thread's messages are taken.
//   While the display is lost and the game is in front, the window is made active
//   again, and if that does not help, minimized and brought back.
// - SetDeviceGammaRamp: on a thread of its own, the same setting once a second at
//   most (the loop sent it to Windows without a pause); a call that hangs does not
//   stop the game.
//
// Only the renderer's own entries for these two are changed, in memory.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include <windows.h>
#include <process.h>
#include <IConsole.h>
#include "CoopWatchdog.h"

void CoopTrack(const char *szFormat, ...);   // CoopTracker.cpp
void CoopActivateGame(HWND hWnd, bool bBothMessages);   // CoopDisplay.cpp

typedef BOOL (WINAPI *PFN_PeekMessage)(LPMSG pMsg, HWND hWnd, UINT nMin, UINT nMax, UINT nRemove);

typedef BOOL (WINAPI *PFN_SetDeviceGammaRamp)(HDC hDC, LPVOID pRamp);

static const DWORD kWaitMs   = 100;    // the main thread waits this long for the call
static const DWORD kRepeatMs = 1000;   // the same setting again: not sooner than this
static const DWORD kHungMs   = 5000;   // a call that takes this long counts as hung

struct SGammaRamp { WORD v[3][256]; };

static PFN_SetDeviceGammaRamp s_pfnSet = 0;     // Windows' own function
static DWORD_PTR             *s_pEntry = 0;     // where the renderer keeps its address
static HANDLE                 s_hGammaThread = 0;
static HANDLE                 s_hNew = 0;       // a setting waits
static HANDLE                 s_hDone = 0;      // nothing waits any more
static CRITICAL_SECTION       s_lock;           // for the lines below
static SGammaRamp             s_next, s_sent;
static bool                   s_bNext = false, s_bSent = false;
static DWORD                  s_nSentAt = 0;
static volatile LONG          s_bInCall = 0;
static volatile DWORD         s_nCallAt = 0;
static volatile LONG          s_bQuit = 0;
static bool                   s_bTried = false, s_bToldHung = false;
static volatile LONG          s_nTestHang = 0;  // tester: the next call takes this many seconds
static int                    s_nAsked = 0, s_nCalls = 0, s_nToldAsked = 0;
static DWORD                  s_nSlowest = 0;
static DWORD_PTR              s_nAskedFrom = 0; // the renderer's code that asked last

static bool GammaHung()
{
	return s_bInCall && GetTickCount() - s_nCallAt > kHungMs;
}

static unsigned __stdcall GammaThread(void *)
{
	while (!s_bQuit)
	{
		WaitForSingleObject(s_hNew, INFINITE);
		while (!s_bQuit)
		{
			SGammaRamp ramp;
			EnterCriticalSection(&s_lock);
			bool bAny = s_bNext;
			DWORD nWait = 0;
			if (bAny)
			{
				DWORD nAgo = GetTickCount() - s_nSentAt;
				if (s_bSent && nAgo < kRepeatMs && !memcmp(&s_next, &s_sent, sizeof(s_next)))
				{
					// on the screen already: once more later (a display reset can undo it)
					nWait = kRepeatMs - nAgo;
					SetEvent(s_hDone);
				}
				else
				{
					ramp = s_next;
					s_bNext = false;
				}
			}
			else
				SetEvent(s_hDone);
			LeaveCriticalSection(&s_lock);
			if (!bAny)
				break;
			if (nWait)
			{
				WaitForSingleObject(s_hNew, nWait);   // (or something newer comes)
				continue;
			}
			DWORD nStart = GetTickCount();
			s_nCallAt = nStart;
			InterlockedExchange(&s_bInCall, 1);
			if (s_nTestHang)
				Sleep((DWORD)InterlockedExchange(&s_nTestHang, 0) * 1000);
			HDC hDC = GetDC(0);
			BOOL bOK = hDC ? s_pfnSet(hDC, &ramp) : FALSE;
			if (hDC)
				ReleaseDC(0, hDC);
			InterlockedExchange(&s_bInCall, 0);
			DWORD nNow = GetTickCount();
			EnterCriticalSection(&s_lock);
			s_nCalls++;
			if (nNow - nStart > s_nSlowest)
				s_nSlowest = nNow - nStart;
			s_sent = ramp;
			s_bSent = bOK != FALSE;
			s_nSentAt = nNow;
			LeaveCriticalSection(&s_lock);
		}
	}
	return 0;
}

//////////////////////////////////////////////////////////////////////
// The display is lost: called over and over from the renderer's waiting loop.
//////////////////////////////////////////////////////////////////////
static PFN_PeekMessage s_pfnPeek = 0;
static DWORD_PTR      *s_pPeekEntry = 0;
static HWND            s_hGame = 0;
static DWORD           s_nLostSince = 0, s_nLostSeen = 0, s_nNextTry = 0;
static int             s_nTries = 0;
static bool            s_bInLost = false, s_bLost = false;

static void DescribeForeground(char *szOut, int nOut)
{
	HWND hFg = GetForegroundWindow();
	char szClass[80] = "none";
	DWORD nPid = 0;
	if (hFg)
	{
		GetClassNameA(hFg, szClass, sizeof(szClass));
		GetWindowThreadProcessId(hFg, &nPid);
	}
	_snprintf(szOut, nOut, "in front: %s (%s)%s", szClass, nPid == GetCurrentProcessId() ? "the game" : "another program",
		s_hGame && IsIconic(s_hGame) ? ", the game is minimized" : "");
	szOut[nOut - 1] = 0;
}

static void LostTick()
{
	if (s_bInLost)
		return;   // (from a message sent below)
	DWORD nNow = GetTickCount();
	if (!s_nLostSince || nNow - s_nLostSeen > 1500)
	{
		s_nLostSince = nNow ? nNow : 1;
		s_nNextTry = nNow + 3000;
		s_nTries = 0;
	}
	s_nLostSeen = nNow;
	if (nNow - s_nLostSince < 500)
		return;
	s_bInLost = true;
	char szFg[160];
	if (!s_bLost)
	{
		s_bLost = true;
		DescribeForeground(szFg, sizeof(szFg));
		CoopTrack("display: lost, the game waits for it (%s)", szFg);
	}
	Sleep(10);
	if ((int)(nNow - s_nNextTry) >= 0 && s_hGame && IsWindow(s_hGame))
	{
		HWND hFg = GetForegroundWindow();
		DWORD nPid = 0;
		if (hFg)
			GetWindowThreadProcessId(hFg, &nPid);
		// Another program in front: the player went there, the game waits.
		if (nPid == GetCurrentProcessId())
		{
			s_nTries++;
			DescribeForeground(szFg, sizeof(szFg));
			bool bMinimize = (s_nTries % 2) == 0;
			CoopTrack("display: still lost after %u s with the game in front, try %d: %s (%s)", (unsigned)((nNow - s_nLostSince) / 1000), s_nTries,
				bMinimize ? "minimize and bring back" : "make the window active again", szFg);
			if (bMinimize)
			{
				ShowWindow(s_hGame, SW_MINIMIZE);
				Sleep(300);
			}
			if (IsIconic(s_hGame))
				ShowWindow(s_hGame, SW_RESTORE);
			CoopActivateGame(s_hGame, bMinimize);
			s_nNextTry = GetTickCount() + (s_nTries < 6 ? 3000 : 15000);
		}
		else
			s_nNextTry = nNow + 1000;
	}
	s_nLostSeen = GetTickCount();
	s_bInLost = false;
}

// (from the watchdog's thread; the loop comes by all the time while it waits)
bool CoopDisplayWaits()
{
	return s_bLost && GetTickCount() - s_nLostSeen < 1500;
}

// What the renderer calls now instead of PeekMessage (only its waiting loop does).
static BOOL WINAPI CoopPeekMessage(LPMSG pMsg, HWND, UINT nMin, UINT nMax, UINT nRemove)
{
	LostTick();
	// every window of this thread, Direct3D's own too
	if (!s_pfnPeek(pMsg, 0, nMin, nMax, nRemove))
		return FALSE;
	if (pMsg->message == WM_QUIT)
	{
		PostQuitMessage((int)pMsg->wParam);   // for the game's own loop
		return FALSE;
	}
	return TRUE;
}

// Tester (coop_event=displaylost:N): the game is minimized (in fullscreen the display
// is lost then) and brought back after N seconds by another thread.
static unsigned __stdcall BringBackThread(void *pSeconds)
{
	Sleep((DWORD)(DWORD_PTR)pSeconds * 1000);
	CoopTrack("display: test, the window comes back");
	ShowWindow(s_hGame, SW_RESTORE);
	HWND hFg = GetForegroundWindow();
	DWORD nFg = hFg ? GetWindowThreadProcessId(hFg, 0) : 0, nMe = GetCurrentThreadId();
	bool bAttached = nFg && nFg != nMe && !IsHungAppWindow(hFg) && AttachThreadInput(nMe, nFg, TRUE);
	SetForegroundWindow(s_hGame);
	if (bAttached)
		AttachThreadInput(nMe, nFg, FALSE);
	return 0;
}

void CoopDisplayTestLost(int nSeconds)
{
	if (!s_hGame)
		return;
	nSeconds = nSeconds < 1 ? 1 : (nSeconds > 60 ? 60 : nSeconds);
	CoopTrack("display: test, minimized for %d s", nSeconds);
	HANDLE h = (HANDLE)_beginthreadex(0, 0, BringBackThread, (void *)(DWORD_PTR)nSeconds, 0, 0);
	if (!h)
		return;
	CloseHandle(h);
	ShowWindow(s_hGame, SW_MINIMIZE);
}

// What the renderer calls now instead of SetDeviceGammaRamp.
static BOOL WINAPI CoopSetGammaRamp(HDC hDC, LPVOID pRamp)
{
	if (!pRamp)
		return FALSE;
	// The plain desktop setting comes from the waiting loop too (or once, at a reset).
	const WORD *pw = (const WORD *)pRamp;
	if (pw[1] == 0x100 && pw[128] == 0x8000 && pw[255] == 0xFF00)
		LostTick();
	void *pFrom[1] = { 0 };
	CaptureStackBackTrace(1, 1, pFrom, 0);
	EnterCriticalSection(&s_lock);
	s_nAsked++;
	s_nAskedFrom = (DWORD_PTR)pFrom[0];
	memcpy(&s_next, pRamp, sizeof(s_next));
	s_bNext = true;
	ResetEvent(s_hDone);
	LeaveCriticalSection(&s_lock);
	SetEvent(s_hNew);
	if (!s_bInCall || GetTickCount() - s_nCallAt < kWaitMs)
		WaitForSingleObject(s_hDone, kWaitMs);
	return TRUE;
}

// Where a module keeps the address of a Windows function it uses (0: it doesn't).
static DWORD_PTR *FindEntry(HMODULE hMod, const char *szDll, const char *szFunc)
{
	BYTE *pBase = (BYTE *)hMod;
	IMAGE_DOS_HEADER *pDos = (IMAGE_DOS_HEADER *)pBase;
	if (pDos->e_magic != IMAGE_DOS_SIGNATURE)
		return 0;
	IMAGE_NT_HEADERS *pNT = (IMAGE_NT_HEADERS *)(pBase + pDos->e_lfanew);
	if (pNT->Signature != IMAGE_NT_SIGNATURE)
		return 0;
	const IMAGE_DATA_DIRECTORY &dir = pNT->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	if (!dir.VirtualAddress || !dir.Size)
		return 0;
	IMAGE_IMPORT_DESCRIPTOR *pImp = (IMAGE_IMPORT_DESCRIPTOR *)(pBase + dir.VirtualAddress);
	for (; pImp->Name; pImp++)
	{
		if (_stricmp((const char *)(pBase + pImp->Name), szDll) || !pImp->OriginalFirstThunk)
			continue;
		IMAGE_THUNK_DATA *pName = (IMAGE_THUNK_DATA *)(pBase + pImp->OriginalFirstThunk);
		IMAGE_THUNK_DATA *pFunc = (IMAGE_THUNK_DATA *)(pBase + pImp->FirstThunk);
		for (; pName->u1.AddressOfData; pName++, pFunc++)
		{
			if (IMAGE_SNAP_BY_ORDINAL(pName->u1.Ordinal))
				continue;
			IMAGE_IMPORT_BY_NAME *pBy = (IMAGE_IMPORT_BY_NAME *)(pBase + pName->u1.AddressOfData);
			if (!strcmp((const char *)pBy->Name, szFunc))
				return (DWORD_PTR *)&pFunc->u1.Function;
		}
	}
	return 0;
}

static bool WriteEntry(DWORD_PTR *pEntry, DWORD_PTR nValue)
{
	DWORD nOld = 0, nDummy = 0;
	if (!VirtualProtect(pEntry, sizeof(*pEntry), PAGE_READWRITE, &nOld))
		return false;
	*pEntry = nValue;
	VirtualProtect(pEntry, sizeof(*pEntry), nOld, &nDummy);
	return true;
}

static void StartGamma()
{
	HMODULE hRender = GetModuleHandleA("XRenderD3D9.dll");
	if (!hRender)
	{
		CoopTrack("gamma: XRenderD3D9.dll is not loaded, left alone");
		return;
	}
	DWORD_PTR *pPeek = FindEntry(hRender, "user32.dll", "PeekMessageA");
	if (pPeek)
	{
		s_pfnPeek = (PFN_PeekMessage)*pPeek;
		if (WriteEntry(pPeek, (DWORD_PTR)CoopPeekMessage))
			s_pPeekEntry = pPeek;
	}
	CoopTrack(s_pPeekEntry ? "display: a lost display is watched" : "display: the renderer's waiting loop was not found, left alone");
	DWORD_PTR *pEntry = FindEntry(hRender, "gdi32.dll", "SetDeviceGammaRamp");
	if (!pEntry)
	{
		CoopTrack("gamma: the renderer does not import SetDeviceGammaRamp, left alone");
		return;
	}
	s_pfnSet = (PFN_SetDeviceGammaRamp)*pEntry;
	InitializeCriticalSection(&s_lock);
	s_hNew = CreateEventA(0, FALSE, FALSE, 0);
	s_hDone = CreateEventA(0, TRUE, TRUE, 0);
	s_bQuit = 0;
	s_hGammaThread = (s_hNew && s_hDone) ? (HANDLE)_beginthreadex(0, 0, GammaThread, 0, 0, 0) : 0;
	if (!s_hGammaThread)
	{
		CoopTrack("gamma: no thread for it, left alone");
		return;
	}
	if (!WriteEntry(pEntry, (DWORD_PTR)CoopSetGammaRamp))
	{
		CoopTrack("gamma: the renderer's entry can't be changed, left alone");
		return;
	}
	s_pEntry = pEntry;
	CoopTrack("gamma: set beside the main thread from now on");
}

//////////////////////////////////////////////////////////////////////
// Shaders the game did not bring: the renderer writes the source to $$in.cg, starts cgc.exe
// or fxc.exe (Bin32), waits for it and reads $$out.cg. 451: 2.2 s for the first SCOUT at each
// start of the game, all of it waiting for such programs, and nothing new in Shaders/Cache.
// So the renderer's call goes through here: what came out (also "nothing", the renderer then
// tries the next kind) is kept in Shaders/Cache/Coop under the source and the command, and the
// same source with the same command does not start the program again.
// All copies of the game started from one folder share the two files and spoil each other's (three
// copies, exit code 1 at the same second); kept, such a shader was missing for good (55 of 300
// kept files on the test PC). So the program works on files of this copy's own, made from the source that the
// result is kept under, and "nothing came out" counts only when a second run says so too.
//////////////////////////////////////////////////////////////////////
int g_nCoopShaderRuns = 0, g_nCoopShaderKept = 0, g_nCoopShaderNone = 0;     // (None: kept ones in which nothing came out)
struct ICVar *g_pCoopShaderKeep = 0;          // coop_shader_keep
typedef BOOL (WINAPI *PFN_CreateProcessA)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR, LPSTARTUPINFOA, LPPROCESS_INFORMATION);
static PFN_CreateProcessA s_pfnProcess = 0;
static DWORD_PTR         *s_pProcessEntry = 0;
static const char        *s_szShaderIn = "$$in.cg", *s_szShaderOut = "$$out.cg", *s_szShaderDir = "Shaders\\Cache\\Coop";
static const DWORD        kShaderMost = 1024 * 1024;

// A whole file (0: not there, or too big to be one of these). delete [] by the caller.
static char *ReadWhole(const char *szFile, DWORD &nSize)
{
	nSize = 0;
	HANDLE h = CreateFileA(szFile, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
	if (h == INVALID_HANDLE_VALUE)
		return 0;
	DWORD n = GetFileSize(h, 0), nRead = 0;
	char *p = n <= kShaderMost ? new char[n + 1] : 0;
	if (p && (!ReadFile(h, p, n, &nRead, 0) || nRead != n))
	{
		delete [] p;
		p = 0;
	}
	CloseHandle(h);
	if (p)
	{
		p[n] = 0;
		nSize = n;
	}
	return p;
}

static bool WriteWhole(const char *szFile, const char *szHead, const char *p, DWORD nSize)
{
	HANDLE h = CreateFileA(szFile, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
	if (h == INVALID_HANDLE_VALUE)
		return false;
	DWORD nHead = (DWORD)strlen(szHead), n1 = 0, n2 = 0;
	bool bOk = (!nHead || (WriteFile(h, szHead, nHead, &n1, 0) && n1 == nHead)) && (!nSize || (WriteFile(h, p, nSize, &n2, 0) && n2 == nSize));
	CloseHandle(h);
	if (!bOk)
		DeleteFileA(szFile);
	return bOk;
}

static void ShaderHash(unsigned __int64 &n, const char *p, DWORD nSize)
{
	for (DWORD i = 0; i < nSize; i++)
		n = (n ^ (unsigned char)p[i]) * 1099511628211ui64;
}

// The renderer's two file names in the command, replaced by this copy's own.
static bool OwnShaderCmd(const char *szCmd, const char *szIn, const char *szOut, char *szTo, size_t nMost)
{
	size_t n = 0;
	bool bIn = false, bOut = false;
	while (*szCmd)
	{
		const char *szPut = 0;
		size_t nSkip = 1;
		if (strncmp(szCmd, s_szShaderIn, strlen(s_szShaderIn)) == 0)
			szPut = szIn, nSkip = strlen(s_szShaderIn), bIn = true;
		else if (strncmp(szCmd, s_szShaderOut, strlen(s_szShaderOut)) == 0)
			szPut = szOut, nSkip = strlen(s_szShaderOut), bOut = true;
		size_t nPut = szPut ? strlen(szPut) : 1;
		if (n + nPut + 1 > nMost)
			return false;
		memcpy(szTo + n, szPut ? szPut : szCmd, nPut);
		n += nPut;
		szCmd += nSkip;
	}
	szTo[n] = 0;
	return bIn && bOut;
}

static BOOL WINAPI CoopCreateProcess(LPCSTR szApp, LPSTR szCmd, LPSECURITY_ATTRIBUTES pA1, LPSECURITY_ATTRIBUTES pA2, BOOL bInherit, DWORD nFlags, LPVOID pEnv, LPCSTR szDir, LPSTARTUPINFOA pStart, LPPROCESS_INFORMATION pInfo)
{
	DWORD nIn = 0;
	char *pIn = ((!g_pCoopShaderKeep || g_pCoopShaderKeep->GetIVal()) && !szApp && szCmd && pInfo && strstr(szCmd, s_szShaderIn)) ? ReadWhole(s_szShaderIn, nIn) : 0;
	if (!pIn || !nIn)
	{
		delete [] pIn;
		return s_pfnProcess(szApp, szCmd, pA1, pA2, bInherit, nFlags, pEnv, szDir, pStart, pInfo);
	}
	// (two sums over the same text, the second from another start)
	unsigned __int64 n1 = 14695981039346656037ui64, n2 = 1469598103934665603ui64;
	ShaderHash(n1, szCmd, (DWORD)strlen(szCmd) + 1);
	ShaderHash(n1, pIn, nIn);
	ShaderHash(n2, pIn, nIn);
	ShaderHash(n2, szCmd, (DWORD)strlen(szCmd) + 1);
	char szFile[MAX_PATH], szNew[MAX_PATH], szWhat[200];
	_snprintf(szFile, sizeof(szFile), "%s\\%016I64x%016I64x.txt", s_szShaderDir, n1, n2);
	szFile[sizeof(szFile) - 1] = 0;
	_snprintf(szWhat, sizeof(szWhat), "%s", szCmd);
	szWhat[sizeof(szWhat) - 1] = 0;

	// Kept from before: first line "coop2 SIZE", then what came out (SIZE 0 = nothing did).
	// ("coop1", up to v2.22, can be spoiled: made again)
	DWORD nKept = 0;
	char *pKept = ReadWhole(szFile, nKept);
	char *pText = pKept ? strchr(pKept, '\n') : 0;
	if (pText)
	{
		pText++;
		DWORD nText = nKept - (DWORD)(pText - pKept), nSaid = 0;
		if (sscanf(pKept, "coop2 %u", &nSaid) == 1 && nSaid == nText)
		{
			DeleteFileA(s_szShaderOut);
			if (!nText || WriteWhole(s_szShaderOut, "", pText, nText))
			{
				// (two handles to wait for and to close, as of a program that has ended)
				HANDLE h1 = CreateEventA(0, TRUE, TRUE, 0), h2 = CreateEventA(0, TRUE, TRUE, 0);
				if (h1 && h2)
				{
					delete [] pKept;
					delete [] pIn;
					memset(pInfo, 0, sizeof(*pInfo));
					pInfo->hProcess = h1;
					pInfo->hThread = h2;
					g_nCoopShaderKept++;
					if (!nText)
						g_nCoopShaderNone++;
					return TRUE;
				}
				if (h1)
					CloseHandle(h1);
				if (h2)
					CloseHandle(h2);
				DeleteFileA(s_szShaderOut);
			}
		}
	}
	delete [] pKept;

	DeleteFileA(s_szShaderOut);              // (left over from another shader: would be taken for this one's)
	DWORD nAt = GetTickCount();
	char szMyIn[40], szMyOut[40], szMyCmd[1024];
	_snprintf(szMyIn, sizeof(szMyIn), "$$in%u.cg", (unsigned)GetCurrentProcessId());
	_snprintf(szMyOut, sizeof(szMyOut), "$$out%u.cg", (unsigned)GetCurrentProcessId());
	szMyIn[sizeof(szMyIn) - 1] = szMyOut[sizeof(szMyOut) - 1] = 0;
	const bool bOwn = OwnShaderCmd(szCmd, szMyIn, szMyOut, szMyCmd, sizeof(szMyCmd)) && WriteWhole(szMyIn, "", pIn, nIn);
	delete [] pIn;
	DWORD nExit = 0, nOut = 0;
	char *pOut = 0;
	bool bEnded = false, bHanded = true;
	int nRuns = 0;
	BOOL bOk = FALSE;
	for (; nRuns < 2 && !pOut; )
	{
		if (nRuns++)
		{
			CloseHandle(pInfo->hProcess);
			CloseHandle(pInfo->hThread);
		}
		if (bOwn)
			DeleteFileA(szMyOut);
		char szRun[1024];                    // (Windows may write into the command)
		_snprintf(szRun, sizeof(szRun), "%s", szMyCmd);
		szRun[sizeof(szRun) - 1] = 0;
		bOk = s_pfnProcess(szApp, bOwn ? szRun : szCmd, pA1, pA2, bInherit, nFlags, pEnv, szDir, pStart, pInfo);
		DWORD nError = bOk ? 0 : GetLastError();
		g_nCoopShaderRuns++;
		if (!bOk)
		{
			if (g_nCoopShaderRuns <= 400)
				CoopTrack("shader compiler: \"%s\" could not be started (Windows error %u)", szWhat, (unsigned)nError);
			if (bOwn)
				DeleteFileA(szMyIn);
			SetLastError(nError);
			return bOk;
		}
		// (to the end, as the renderer does: the result has to be handed over)
		bEnded = WaitForSingleObject(pInfo->hProcess, bOwn ? INFINITE : 20000) == WAIT_OBJECT_0 && GetExitCodeProcess(pInfo->hProcess, &nExit);
		pOut = bEnded ? ReadWhole(bOwn ? szMyOut : s_szShaderOut, nOut) : 0;
		if (!bEnded || !bOwn)
			break;
	}
	if (bOwn && pOut)
	{
		// to where the renderer looks for it (another copy may have it open for a moment)
		bHanded = false;
		for (int i = 0; i < 20 && !bHanded; i++)
		{
			bHanded = WriteWhole(s_szShaderOut, "", pOut, nOut);
			if (!bHanded)
				Sleep(5);
		}
	}
	else if (bOwn)
		DeleteFileA(s_szShaderOut);          // (one that another copy wrote meanwhile is not ours)
	if (bOwn && bEnded)
	{
		DeleteFileA(szMyIn);
		DeleteFileA(szMyOut);
	}
	// Nothing came out and the program says why (1 to 255), twice: the same next time. Any other
	// end (a missing DLL, closed from outside) is not kept.
	bool bKeep = bOwn && bEnded && ((pOut && nOut >= 20 && nExit == 0) || (!pOut && nRuns == 2 && nExit >= 1 && nExit <= 255)), bKept = false;
	if (bKeep)
	{
		char szHead[40];
		_snprintf(szHead, sizeof(szHead), "coop2 %u\n", (unsigned)nOut);
		szHead[sizeof(szHead) - 1] = 0;
		_snprintf(szNew, sizeof(szNew), "%s\\%u.tmp", s_szShaderDir, (unsigned)GetCurrentProcessId());
		szNew[sizeof(szNew) - 1] = 0;
		CreateDirectoryA("Shaders", 0);
		CreateDirectoryA("Shaders\\Cache", 0);
		CreateDirectoryA(s_szShaderDir, 0);
		bKept = WriteWhole(szNew, szHead, pOut ? pOut : "", nOut) && MoveFileExA(szNew, szFile, MOVEFILE_REPLACE_EXISTING);
	}
	delete [] pOut;
	if (g_nCoopShaderRuns <= 400)
		CoopTrack("shader compiler: \"%s\" ran %u ms%s, %s %u, %u bytes came out, %s%s", szWhat, (unsigned)(GetTickCount() - nAt), nRuns > 1 ? " (twice)" : "", bEnded ? "exit code" : "NOT ended,",
			(unsigned)nExit, (unsigned)nOut, bKept ? "kept" : (bKeep ? "could NOT be kept" : "not kept"), bHanded ? "" : ", NOT handed to the renderer");
	return bOk;
}

void CoopShaderKeepStart()
{
	HMODULE hRender = GetModuleHandleA("XRenderD3D9.dll");
	if (s_pProcessEntry || !hRender)
		return;
	DWORD_PTR *pEntry = FindEntry(hRender, "kernel32.dll", "CreateProcessA");
	if (pEntry)
	{
		s_pfnProcess = (PFN_CreateProcessA)*pEntry;
		if (WriteEntry(pEntry, (DWORD_PTR)CoopCreateProcess))
			s_pProcessEntry = pEntry;
	}
	CoopTrack(s_pProcessEntry ? "shader compiler: its results are kept" : "shader compiler: the renderer's call was not found, left alone");
}

static void ShaderKeepStop()
{
	if (s_pProcessEntry)
		WriteEntry(s_pProcessEntry, (DWORD_PTR)s_pfnProcess);
	s_pProcessEntry = 0;
}

void CoopGammaFrame(void *hGameWnd)
{
	s_hGame = (HWND)hGameWnd;
	if (s_bLost && GetTickCount() - s_nLostSeen > 1000)
	{
		s_bLost = false;
		CoopTrack("display: back after %u s, the game goes on", (unsigned)((s_nLostSeen - s_nLostSince) / 1000));
	}
	if (!s_bTried)
	{
		s_bTried = true;
		StartGamma();
	}
	if (!s_pEntry)
		return;
	if (!s_bToldHung && GammaHung())
	{
		s_bToldHung = true;
		CoopTrack("gamma: Windows does not answer (5 s now); the game goes on, brightness stays as it is");
	}
	else if (s_bToldHung && !s_bInCall)
	{
		s_bToldHung = false;
		CoopTrack("gamma: Windows answered after all");
	}
	// How often the renderer asks: at the first one, then each time the number doubled.
	if (s_nAsked && s_nAsked >= s_nToldAsked * 2 && !s_bInCall)
	{
		s_nToldAsked = s_nAsked;
		CoopTrack("gamma: asked %d times, sent to Windows %d times, slowest %u ms, last asked by XRenderD3D9.dll+%X",
			s_nAsked, s_nCalls, (unsigned)s_nSlowest, (unsigned)(s_nAskedFrom - (DWORD_PTR)GetModuleHandleA("XRenderD3D9.dll")));
	}
}

// Tester (coop_event=gammahang:N): as if Windows sat on the call for N seconds. The
// setting itself is changed with cvar.r_Gamma.
void CoopGammaTestHang(int nSeconds)
{
	InterlockedExchange(&s_nTestHang, nSeconds < 1 ? 1 : (nSeconds > 120 ? 120 : nSeconds));
	CoopTrack("gamma: test, the next change will take %d s%s", (int)s_nTestHang, s_pEntry ? "" : " (NOT set beside the main thread: nothing to test)");
}

// Before the DLL can be unloaded. The renderer sets the desktop's gamma back
// after this, with its own call again.
void CoopGammaStop()
{
	ShaderKeepStop();
	if (s_pPeekEntry)
		WriteEntry(s_pPeekEntry, (DWORD_PTR)s_pfnPeek);
	s_pPeekEntry = 0;
	if (!s_pEntry)
		return;
	if (s_bInCall && WaitForSingleObject(s_hDone, 1000) != WAIT_OBJECT_0)
	{
		// Windows still sits on a call: the thread can't be ended, and the renderer's
		// next call would hang the exit. Everything stays, with this DLL kept loaded.
		HMODULE hKeep = 0;
		GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCSTR)CoopSetGammaRamp, &hKeep);
		CoopTrack("gamma: Windows still does not answer at the end of the game");
		return;
	}
	WriteEntry(s_pEntry, (DWORD_PTR)s_pfnSet);
	s_pEntry = 0;
	InterlockedExchange(&s_bQuit, 1);
	SetEvent(s_hNew);
	if (WaitForSingleObject(s_hGammaThread, 3000) != WAIT_OBJECT_0)
	{
		HMODULE hKeep = 0;
		GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCSTR)CoopSetGammaRamp, &hKeep);
		return;
	}
	CloseHandle(s_hGammaThread);
	CloseHandle(s_hNew);
	CloseHandle(s_hDone);
	DeleteCriticalSection(&s_lock);
	s_hGammaThread = s_hNew = s_hDone = 0;
	s_bTried = false;
	s_bNext = s_bSent = false;
}

#endif // FC_LOCAL_COOP
