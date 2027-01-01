//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: development tracker log.
//
// coop_tracker.log in the game folder (next to log.txt), started fresh each
// time the game runs. One line per event: players going down and back up,
// health and armor changes, damage and who did it, use presses, vehicles,
// flashlight, stance, loads and what enemies aim at. On while coop_tracker
// is 1 (the default for test builds).
//////////////////////////////////////////////////////////////////////
#include "StdAfx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopOnline.h"
#include <stdarg.h>

#ifdef _WIN32
#include <windows.h>
#endif

static bool  s_bTrackerOpened = false;
bool         g_bCoopTracker   = true;   // follows the coop_tracker cvar

void CoopTrack(const char *szFormat, ...)
{
	if (!g_bCoopTracker || !szFormat)
		return;
	char szText[1024];
	va_list args;
	va_start(args, szFormat);
	int nLen = _vsnprintf(szText, sizeof(szText) - 1, szFormat, args);
	va_end(args);
	if (nLen < 0)
		nLen = sizeof(szText) - 1;
	szText[nLen] = 0;
	CoopRouteSeen(szText);

#ifdef _WIN32
	// The main thread keeps the file open for 2 s: in a fight there are several lines a frame,
	// and virus scanners look at a file each time it is closed (a stutter). Nothing is
	// buffered here: what was written is in the file also after a crash.
	static HANDLE s_hKept = INVALID_HANDLE_VALUE;
	static DWORD  s_nKeptAt = 0, s_nThread = GetCurrentThreadId();
	bool bKeep = s_bTrackerOpened && GetCurrentThreadId() == s_nThread;
	if (bKeep && s_hKept != INVALID_HANDLE_VALUE && GetTickCount() - s_nKeptAt > 2000)
	{
		CloseHandle(s_hKept);
		s_hKept = INVALID_HANDLE_VALUE;
	}
	HANDLE h = bKeep ? s_hKept : INVALID_HANDLE_VALUE;
	if (h == INVALID_HANDLE_VALUE)
	{
		h = CreateFileA(CoopFileName("coop_tracker", ".log"), s_bTrackerOpened ? FILE_APPEND_DATA : GENERIC_WRITE,
			FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, s_bTrackerOpened ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
		if (bKeep)
		{
			s_hKept = h;
			s_nKeptAt = GetTickCount();
		}
	}
	if (h == INVALID_HANDLE_VALUE)
		return;
	if (!s_bTrackerOpened)
	{
		s_bTrackerOpened = true;
		const char *szHead = "Far Cry splitscreen co-op tracker (coop_tracker 0 turns it off)\r\n";
		DWORD dw0;
		WriteFile(h, szHead, (DWORD)strlen(szHead), &dw0, NULL);
	}
	char szLine[1200];
	SYSTEMTIME st;
	GetLocalTime(&st);
	float fGame = 0;
	if (GetISystem() && GetISystem()->GetITimer())
		fGame = GetISystem()->GetITimer()->GetCurrTime();
	int n = _snprintf(szLine, sizeof(szLine) - 3, "%02d:%02d:%02d.%03d [%8.2f] %s", st.wHour, st.wMinute, st.wSecond,
		st.wMilliseconds, fGame, szText);
	if (n < 0)
		n = sizeof(szLine) - 3;
	szLine[n++] = '\r';
	szLine[n++] = '\n';
	DWORD dw;
	WriteFile(h, szLine, (DWORD)n, &dw, NULL);
	if (!bKeep)
		CloseHandle(h);
#endif
}

#endif // FC_LOCAL_COOP
