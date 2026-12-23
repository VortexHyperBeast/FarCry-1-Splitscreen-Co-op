//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: the screen's gamma is set beside the game's main
// thread.
//
// The renderer (XRenderD3D9.dll) sets gamma, brightness and contrast with Windows'
// SetDeviceGammaRamp, on the main thread. Build 233 stood still in there for good
// (Pier, 23 Dec 2026): Windows' colour management asked a service that never
// answered. That call now goes to a thread of its own: the game waits for it only
// a moment, the newest setting wins, and the same setting again and again is sent
// once a second at most. If Windows hangs, the brightness stays as it is and the
// game goes on.
//
// Only the renderer's own entry for that one function is changed, in memory.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include <windows.h>
#include <process.h>
#include <stddef.h>
#include "CoopWatchdog.h"

void CoopTrack(const char *szFormat, ...);   // CoopTracker.cpp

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

// What the renderer calls now instead of SetDeviceGammaRamp.
static BOOL WINAPI CoopSetGammaRamp(HDC hDC, LPVOID pRamp)
{
	if (!pRamp)
		return FALSE;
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

// The renderer's import entry of gdi32's SetDeviceGammaRamp (0 when there is none).
static DWORD_PTR *FindGammaEntry(HMODULE hMod)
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
		if (_stricmp((const char *)(pBase + pImp->Name), "gdi32.dll") || !pImp->OriginalFirstThunk)
			continue;
		IMAGE_THUNK_DATA *pName = (IMAGE_THUNK_DATA *)(pBase + pImp->OriginalFirstThunk);
		IMAGE_THUNK_DATA *pFunc = (IMAGE_THUNK_DATA *)(pBase + pImp->FirstThunk);
		for (; pName->u1.AddressOfData; pName++, pFunc++)
		{
			if (IMAGE_SNAP_BY_ORDINAL(pName->u1.Ordinal))
				continue;
			IMAGE_IMPORT_BY_NAME *pBy = (IMAGE_IMPORT_BY_NAME *)(pBase + pName->u1.AddressOfData);
			if (!strcmp((const char *)pBy->Name, "SetDeviceGammaRamp"))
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
	DWORD_PTR *pEntry = FindGammaEntry(hRender);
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

void CoopGammaFrame()
{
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
