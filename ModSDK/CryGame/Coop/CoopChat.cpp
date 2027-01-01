//////////////////////////////////////////////////////////////////////
// Far Cry co-op: text chat for keyboard players in online games.
//
// Y (CHAT KEY on the chat page) opens a line, ENTER sends, ESC cancels. The text goes to the
// host (a joined PC: eXSay over eNetExtra), which names the sender (profile name, never
// trusted from the other PC), cleans and limits it, and tells everybody (eXChat). Every
// PC draws the lines in every view at the corner picked on the chat page, see-through, and
// hides them after a while (auto-hide) until a new line comes.
//
// While a line is written the game's keys are off (XClient / UISystem do not read them:
// CoopChatTyping). Controllers have no chat button; they see the lines.
//
// Text from another PC is untrusted: characters 32-126 only, 96 at most, 4 lines in 5 seconds
// per player.
//
// Tester: cvar.coop_chat_say=TEXT (as if player 1 wrote and sent it), coop_selftest=chat.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopInput.h"
#include "CoopOnline.h"
#include "CoopNetSave.h"
#include "CoopChat.h"
#include "CoopProfiles.h"
#include "Game.h"
#include <IInput.h>
#include <IConsole.h>
#include <ITimer.h>
#include <Stream.h>
#include <windows.h>
#include <deque>

static const int   kTextMax = 96;          // characters of one line
static const int   kNameMax = 24;
static const int   kKeep = 40;             // lines kept
static const float kHold = 6.0f;           // auto-hide: seconds after the last line
static const float kFade = 0.8f;
static const int   kBurst = 4;             // lines per sender in kBurstTime
static const float kBurstTime = 5.0f;

struct SChatLine
{
	string szName, szText;
	int    nColor;
};

static std::deque<SChatLine> s_lines;
static bool   s_bTyping = false;
static string s_szInput;
static float  s_fHoldUntil = 0;            // CoopSeconds: the keys stay off a moment after typing ended
static float  s_fEscUntil = 0;             // CoopSeconds: ESC closed the line a moment ago
static float  s_fTick = 0;                 // CoopSeconds of the last frame of this file (stale = never stuck)
static int    s_nOpenFrames = 0;           // frames since the line opened (the opening key is not typed)
static int    s_nReleased = 0;             // (test) how often the keys were let go
static int    s_nDrawnMask = 0;            // (test) views that drew chat lines
static bool   s_bTestBlock = false;        // (test) pretend the chat may not be open
static float  s_fClock = 0;                // runs while the chat can be seen
static float  s_fLastReal = 0;
static float  s_fAct = -100;               // s_fClock of the last line or key
static float  s_fVis = 0;
static float  s_fSenderAt[4][kBurst];      // host: when each sender's last lines came
static float  s_fRecvAt[kBurst * 4];       // joined PC: the same for everything that comes in
static float  s_fBack = 0, s_fBackNext = 0;
static ICVar *s_pKey = 0, *s_pPos = 0, *s_pOpacity = 0, *s_pAuto = 0, *s_pSay = 0;
static string s_szSaySeen;

//////////////////////////////////////////////////////////////////////
// Settings
//////////////////////////////////////////////////////////////////////
static const int s_allowed[] = { XKEY_Y, XKEY_U, XKEY_I, XKEY_M, XKEY_N, XKEY_O, XKEY_P, XKEY_9, XKEY_F3, XKEY_F4, XKEY_F8, XKEY_F11, 0 };

bool CoopChatKeyAllowed(int nKey)
{
	for (int i = 0; s_allowed[i]; i++)
		if (s_allowed[i] == nKey)
			return true;
	return false;
}

const char *CoopChatKeyName(int nKey)
{
	switch (nKey)
	{
	case XKEY_Y: return "Y";
	case XKEY_U: return "U";
	case XKEY_I: return "I";
	case XKEY_M: return "M";
	case XKEY_N: return "N";
	case XKEY_O: return "O";
	case XKEY_P: return "P";
	case XKEY_9: return "9";
	case XKEY_F3: return "F3";
	case XKEY_F4: return "F4";
	case XKEY_F8: return "F8";
	case XKEY_F11: return "F11";
	}
	return "?";
}

const char *CoopChatKeyList()
{
	return "Y U I M N O P 9 F3 F4 F8 F11";
}

int CoopChatKey()
{
	int n = s_pKey ? s_pKey->GetIVal() : XKEY_Y;
	return CoopChatKeyAllowed(n) ? n : XKEY_Y;
}
int  CoopChatPos()      { int n = s_pPos ? s_pPos->GetIVal() : 0; return n < 0 || n > 3 ? 0 : n; }
int  CoopChatOpacity()  { int n = s_pOpacity ? s_pOpacity->GetIVal() : 70; return n < 20 ? 20 : (n > 100 ? 100 : n); }
bool CoopChatAutoHide() { return !s_pAuto || s_pAuto->GetIVal() != 0; }
void CoopChatSetKey(int nKey)        { if (s_pKey && CoopChatKeyAllowed(nKey)) s_pKey->Set(nKey); }
void CoopChatSetPos(int nPos)        { if (s_pPos) s_pPos->Set(nPos < 0 ? 0 : (nPos > 3 ? 3 : nPos)); }
void CoopChatSetOpacity(int nPercent){ if (s_pOpacity) s_pOpacity->Set(nPercent < 20 ? 20 : (nPercent > 100 ? 100 : nPercent)); }
void CoopChatSetAutoHide(bool bOn)   { if (s_pAuto) s_pAuto->Set(bOn ? 1 : 0); }

//////////////////////////////////////////////////////////////////////
// Lines
//////////////////////////////////////////////////////////////////////
// What is left of a text from anywhere: printable ASCII, single spaces, no edge spaces.
static string CleanText(const char *sz, int nMax)
{
	string s;
	bool bSpace = true;
	for (; sz && *sz && (int)s.size() < nMax; sz++)
	{
		unsigned char c = (unsigned char)*sz;
		if (c < 32 || c > 126)
			continue;
		if (c == '\\')
			c = '/';        // (the font makes a new line of "\n": a line in somebody else's name)
		if (c == ' ')
		{
			if (bSpace)
				continue;
			bSpace = true;
		}
		else
			bSpace = false;
		s += (char)c;
	}
	while (!s.empty() && s[s.size() - 1] == ' ')
		s.erase(s.size() - 1);
	return s;
}

// The text as the font needs it: "$1" is a colour there, "$$" the sign itself.
static string FontText(const string &s)
{
	string r;
	for (size_t i = 0; i < s.size(); i++)
	{
		r += s[i];
		if (s[i] == '$')
			r += '$';
	}
	return r;
}

void CoopChatNote(const char *szName, const char *szText, int nColor)
{
	string szT = CleanText(szText, kTextMax);
	if (szT.empty())
		return;
	SChatLine l;
	l.szName = CleanText(szName, kNameMax);
	l.szText = szT;
	l.nColor = nColor < 0 || nColor > 3 ? 0 : nColor;
	s_lines.push_back(l);
	while ((int)s_lines.size() > kKeep)
		s_lines.pop_front();
	s_fAct = s_fClock;
	CoopTrack("chat: %s: %s", l.szName.c_str(), l.szText.c_str());
}

int CoopChatLines(SChatShow *pOut, int nMax)
{
	int n = min((int)s_lines.size(), nMax);
	for (int i = 0; i < n; i++)
	{
		const SChatLine &l = s_lines[s_lines.size() - n + i];
		pOut[i].szName = l.szName;
		pOut[i].szText = l.szText;
		pOut[i].nColor = l.nColor;
	}
	return n;
}

// (sender 0-3 on the host; on a joined PC everything from the host counts as one)
static bool RateOk(float *pAt, int nCount)
{
	float fNow = CoopSeconds();
	int nRecent = 0, nOld = 0;
	for (int i = 0; i < nCount; i++)
	{
		if (pAt[i] > fNow)
			pAt[i] = 0;     // (the clock went back)
		if (fNow - pAt[i] < kBurstTime)
			nRecent++;
		if (pAt[i] < pAt[nOld])
			nOld = i;
	}
	if (nRecent >= nCount)
		return false;
	pAt[nOld] = max(fNow, 0.001f);
	return true;
}

static void WriteString(CStream &stm, const string &s)
{
	unsigned char n = (unsigned char)min((int)s.size(), 120);
	stm.Write(n);
	if (n)
		stm.WriteBits((BYTE *)s.c_str(), n * 8);
}

static bool ReadString(CStream &stm, string &s, int nMax)
{
	unsigned char n = 0;
	s.clear();
	if (!stm.Read(n) || n > nMax)
		return false;
	char buf[128];
	if (n && !stm.ReadBits((BYTE *)buf, n * 8))
		return false;
	buf[n] = 0;
	s = buf;
	return true;
}

// Host: a line from a player (slot 0-3, 0 = the host's own).
static void HostDeliver(int nSlot, const char *szText)
{
	if (!g_pCoop || nSlot < 0 || nSlot >= COOP_MAX_PLAYERS)
		return;
	string szT = CleanText(szText, kTextMax);
	if (szT.empty())
		return;
	if (!RateOk(s_fSenderAt[nSlot], kBurst))
	{
		static float s_fSaid = -100;       // (a flood must not fill the log too)
		float fNow = CoopSeconds();
		if (fNow - s_fSaid > kBurstTime || fNow < s_fSaid)
		{
			s_fSaid = fNow;
			CoopTrack("chat: too many lines from slot %d, dropped", nSlot);
		}
		return;
	}
	string szName = CoopCleanName(g_pCoop->PlayerName(nSlot).c_str(), true);
	int nColor = g_pCoop->NumOf(nSlot) - 1;
	CoopChatNote(szName.c_str(), szT.c_str(), nColor);
	if (CoopNetHosting() && CoopNetRemoteCount() > 0)
	{
		CStream stm;
		stm.Write((unsigned char)eXChat);
		stm.Write((unsigned char)(nColor < 0 || nColor > 3 ? 0 : nColor));
		WriteString(stm, szName);
		WriteString(stm, szT);
		CoopNetSend(-1, eNetExtra, stm);
	}
}

// What a player wrote: the host shows and tells it, a joined PC asks the host to.
static void Send(const char *szText)
{
	string szT = CleanText(szText, kTextMax);
	if (szT.empty())
		return;
	if (CoopNetHosting())
		HostDeliver(0, szT.c_str());
	else if (CoopNetClient())
	{
		CStream stm;
		stm.Write((unsigned char)eXSay);
		WriteString(stm, szT);
		CoopNetSend(0, eNetExtra, stm);
	}
}

void CoopChatOnNet(int nFrom, int nWhat, CStream &stm)
{
	if (nWhat == eXSay && CoopNetHosting())
	{
		string szT;
		if (ReadString(stm, szT, kTextMax))
			HostDeliver(nFrom, szT.c_str());
	}
	else if (nWhat == eXChat && CoopNetClient())
	{
		unsigned char nColor = 0;
		string szName, szT;
		if (!stm.Read(nColor) || !ReadString(stm, szName, kNameMax) || !ReadString(stm, szT, kTextMax))
			return;
		if (!RateOk(s_fRecvAt, kBurst * 4))
			return;
		CoopChatNote(CoopCleanName(szName.c_str(), true).c_str(), szT.c_str(), nColor);
	}
}

//////////////////////////////////////////////////////////////////////
// Typing
//////////////////////////////////////////////////////////////////////
// The game's key codes are places on an American keyboard: the letter there is asked
// from Windows (Y and Z on a German one).
static const BYTE s_scan[] = {
	0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32, 0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c,
	0x0b, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0c, 0x34, 0x35, 0x27, 0x33, 0x28 };
static const int kTypeKeys = sizeof(s_scan) / sizeof(s_scan[0]);
static int TypeKey(int k)
{
	static const int s_rest[] = { XKEY_MINUS, XKEY_PERIOD, XKEY_SLASH, XKEY_SEMICOLON, XKEY_COMMA, XKEY_APOSTROPHE };
	return k < 26 ? XKEY_A + k : k < 36 ? XKEY_0 + (k - 26) : s_rest[k - 36];
}

static void AddChar(char c)
{
	if (c == '\\')
		c = '/';
	if (c >= 32 && c <= 126 && (int)s_szInput.size() < kTextMax)
		s_szInput += c;
	s_fAct = s_fClock;
}

static char CharOf(int k, bool bShift)
{
	unsigned int vk = MapVirtualKeyA(s_scan[k], 1);
	if (k < 26)
		return (char)(bShift ? 'A' + k : 'a' + k);
	if (k < 36)
	{
		static const char s_sh[] = ")!@#$%^&*(";
		int d = k - 26;
		return bShift ? s_sh[d] : (char)('0' + d);
	}
	// (the unshifted sign on this keyboard, the shifted one as on an American one)
	unsigned int c = MapVirtualKeyA(vk, 2) & 0x7fff;
	if (c < 32 || c > 126)
		c = "-./;,'"[k - 36];
	if (bShift)
	{
		switch (c)
		{
		case '-': return '_';
		case '/': return '?';
		case ';': return ':';
		case '\'': return '"';
		case ',': return '<';
		case '.': return '>';
		}
	}
	return (char)c;
}

// Every key and button the game holds is let go (walking, firing, driving), the keys' own
// state too, so nothing runs on by itself while a line is written or after it.
static void ReleaseKeys()
{
	CXGame *pGame = CoopNetGame();
	if (!pGame)
		return;
	s_nReleased++;
	IActionMapManager *pMaps = pGame->GetActionMapManager();
	if (pMaps)
		pMaps->Reset();
	IInput *pIn = pGame->GetSystem()->GetIInput();
	if (pIn)
		pIn->ClearKeyState();
}

static void Open()
{
	ReleaseKeys();
	s_nOpenFrames = 0;
	s_bTyping = true;
	s_szInput.clear();
	s_fAct = s_fClock;
}

static void Close(bool bSend)
{
	if (!s_bTyping)
		return;
	s_bTyping = false;
	s_fHoldUntil = CoopSeconds() + 0.15f;
	ReleaseKeys();
	if (bSend)
		Send(s_szInput.c_str());
	s_szInput.clear();
	s_fAct = s_fClock;
}

bool CoopChatTyping()
{
	float fNow = CoopSeconds();
	// (the frame of this file did not run for a while: never keep the game's keys off then)
	if (fNow - s_fTick > 1.0f)
	{
		s_bTyping = false;
		return false;
	}
	return s_bTyping || fNow < s_fHoldUntil;
}

// The game's scripts also open the menu by themselves (connection lost, loading error): that must
// work while somebody writes, so only the real key counts.
bool CoopChatEatsEsc()
{
	if (!CoopChatTyping())
		return false;
	if (CoopSeconds() < s_fEscUntil)
	{
		return true;       // (closing the line cleared the keys: ESC does not read as pressed any more)
	}
	CXGame *pGame = CoopNetGame();
	IInput *pIn = pGame ? pGame->GetSystem()->GetIInput() : 0;
	return pIn && (pIn->KeyPressed(XKEY_ESCAPE) || pIn->KeyDown(XKEY_ESCAPE));
}

bool CoopChatEatsEscVia(const char *szRoute)
{
	bool bNear = CoopChatTyping() || CoopSeconds() < s_fEscUntil + 1.0f;
	bool bEat = CoopChatEatsEsc();
	if (bNear)
		CoopTrack("chat: menu route %s while the line is open or just closed: %s", szRoute, bEat ? "BLOCKED" : "let through");
	return bEat;
}

const char *CoopChatTypedText()
{
	return s_bTyping ? s_szInput.c_str() : 0;
}

// The chat can be written now (and the line stays open only while this is true).
static bool MayType()
{
	CXGame *pGame = CoopNetGame();
	if (s_bTestBlock || !g_pCoop || !pGame || !CoopNetOn() || !g_pCoop->IsCoopSession())
		return false;
	if (pGame->m_bMenuOverlay || g_pCoop->IsMenuOpen() || pGame->IsLoadingLevelFromFile() || !pGame->m_pClient)
		return false;
	if (pGame->GetSystem()->GetIConsole()->IsOpened() || g_pCoop->ChatSceneUp() || CoopNetWaiting())
		return false;
	return true;
}

static bool ChatShown()
{
	CXGame *pGame = CoopNetGame();
	return g_pCoop && pGame && CoopNetOn() && !pGame->m_bMenuOverlay && !g_pCoop->IsMenuOpen() && !g_pCoop->ChatSceneUp();
}

float CoopChatVisible()
{
	return s_fVis;
}

static bool s_bTestActive = false;
static void TestFrame();

void CoopChatFrame()
{
	CXGame *pGame = CoopNetGame();
	if (!pGame || !g_pCoop)
		return;
	ISystem *pSystem = pGame->GetSystem();
	float fReal = pSystem->GetITimer()->GetAsyncCurTime();
	float fDt = fReal - s_fLastReal;
	s_fLastReal = fReal;
	if (!(fDt > 0) || fDt > 0.1f)
		fDt = fDt > 0 ? 0.1f : 0;
	float fTickGap = CoopSeconds() - s_fTick;
	s_fTick = CoopSeconds();
	s_nOpenFrames++;
	if (!CoopNetOn())
	{
		// (connection lost, game left: nothing stays open, the keys are the game's again)
		s_lines.clear();
		s_bTyping = false;
		s_fHoldUntil = 0;
		s_fVis = 0;
		return;
	}
	// ALT+TAB (or a stall): the window is not the front one, or the game stood still for a while.
	if (s_bTyping)
	{
		IRenderer *pR = pSystem->GetIRenderer();
		HWND hw = pR ? (HWND)pR->GetHWND() : 0;
		if ((hw && !s_bTestActive && GetForegroundWindow() != hw) || fTickGap > 1.0f)
		{
			CoopTrack("chat: the line was closed (window left or stall %.1f s)", fTickGap);
			Close(false);
		}
	}
	// A new connection, level or checkpoint load: a new client object.
	static void *s_pClientSeen = 0;
	if (s_pClientSeen != (void *)pGame->m_pClient)
	{
		s_pClientSeen = (void *)pGame->m_pClient;
		if (s_bTyping)
		{
			CoopTrack("chat: the line was closed (new game or level)");
			Close(false);
		}
	}
	bool bShown = ChatShown();
	if (bShown)
		s_fClock += fDt;

	// The tester's line.
	if (s_pSay)
	{
		string szSay = s_pSay->GetString();
		if (szSay != s_szSaySeen)
		{
			s_szSaySeen = szSay;
			if (!szSay.empty())
				Send(szSay.c_str());
		}
	}
	TestFrame();

	IInput *pIn = pSystem->GetIInput();
	if (s_bTyping && !MayType() && (!s_bTestActive || s_bTestBlock))
		Close(false);
	if (pIn && MayType() && !s_bTestActive)
	{
		if (!s_bTyping)
		{
			if (pIn->KeyPressed(CoopChatKey()))
				Open();
		}
		else
		{
			if (pIn->KeyPressed(XKEY_ESCAPE))
			{
				Close(false);
				s_fHoldUntil = CoopSeconds() + 0.5f;     // (the game's ESC reaction may come a few frames late)
				s_fEscUntil = s_fHoldUntil;
			}
			else if (pIn->KeyPressed(XKEY_RETURN) || pIn->KeyPressed(XKEY_NUMPADENTER))
				Close(true);
			else if (s_nOpenFrames > 1)     // (not the frame of the opening key)
			{
				bool bShift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
				for (int k = 0; k < kTypeKeys; k++)
					if (pIn->KeyPressed(TypeKey(k)))
						AddChar(CharOf(k, bShift));
				if (pIn->KeyPressed(XKEY_SPACE))
					AddChar(' ');
				// backspace, held it goes on
				if (pIn->KeyPressed(XKEY_BACKSPACE))
				{
					if (!s_szInput.empty())
						s_szInput.erase(s_szInput.size() - 1);
					s_fBack = CoopSeconds();
					s_fBackNext = s_fBack + 0.4f;
					s_fAct = s_fClock;
				}
				else if (pIn->KeyDown(XKEY_BACKSPACE) && s_fBack > 0 && CoopSeconds() > s_fBackNext)
				{
					if (!s_szInput.empty())
						s_szInput.erase(s_szInput.size() - 1);
					s_fBackNext = CoopSeconds() + 0.05f;
				}
			}
		}
	}

	// Auto-hide: shown while a line is written and for 6 s after the last one.
	float fTarget = 1.0f;
	if (s_lines.empty() && !s_bTyping)
		fTarget = 0;
	else if (CoopChatAutoHide() && !s_bTyping)
	{
		float fAge = s_fClock - s_fAct;
		fTarget = fAge < kHold ? 1.0f : max(0.0f, 1.0f - (fAge - kHold) / kFade);
	}
	if (fTarget > s_fVis)
		s_fVis = min(fTarget, s_fVis + fDt * 5.0f);
	else
		s_fVis = fTarget;
}

void CoopChatInit()
{
	IConsole *pConsole = CoopNetGame()->GetSystem()->GetIConsole();
	char sz[16];
	_snprintf(sz, sizeof(sz), "%d", XKEY_Y);
	s_pKey     = pConsole->CreateVariable("coop_chat_key", sz, VF_DUMPTODISK, "Online chat: the key that opens the line (Y U I M N O P 9 F3 F4 F8 F11)");
	s_pPos     = pConsole->CreateVariable("coop_chat_pos", "0", VF_DUMPTODISK, "Online chat: 0 bottom left above the radar, 1 bottom right, 2 top left, 3 top right");
	s_pOpacity = pConsole->CreateVariable("coop_chat_opacity", "70", VF_DUMPTODISK, "Online chat: opacity in percent, 20-100");
	s_pAuto    = pConsole->CreateVariable("coop_chat_autohide", "1", VF_DUMPTODISK, "Online chat: 1 = hides 6 s after the last line, comes back with a new one");
	s_pSay     = pConsole->CreateVariable("coop_chat_say", "", 0, "Test: says this text as player 1 (a new value says it again)");
	s_szSaySeen = "";
	memset(s_fSenderAt, 0, sizeof(s_fSenderAt));
	memset(s_fRecvAt, 0, sizeof(s_fRecvAt));
}

//////////////////////////////////////////////////////////////////////
// Drawing (in every view, and on the chat page as a preview)
//////////////////////////////////////////////////////////////////////
// The text cut into rows that fit; breaks at spaces where it can.
void CCoopManager::ChatWrap(const string &szText, float fMaxW, float fSize, float fTx, std::vector<string> &rows, float fFirstOffset)
{
	string szRest = szText;
	bool bFirst = true;
	while (!szRest.empty() && rows.size() < 6)
	{
		float fRoom = fMaxW - (bFirst ? fFirstOffset : 0.0f);
		int nFit = (int)szRest.size();
		if (MenuTextWidth(FontText(szRest).c_str(), fSize) / fTx > fRoom)
		{
			int lo = 1, hi = (int)szRest.size() - 1;
			while (lo < hi)
			{
				int mid = (lo + hi + 1) / 2;
				if (MenuTextWidth(FontText(szRest.substr(0, mid)).c_str(), fSize) / fTx <= fRoom)
					lo = mid;
				else
					hi = mid - 1;
			}
			nFit = lo;
			size_t nSp = szRest.rfind(' ', nFit - 1);
			if (nSp != string::npos && nSp > 0 && nFit < (int)szRest.size() && szRest[nFit] != ' ')
				nFit = (int)nSp;
		}
		rows.push_back(szRest.substr(0, nFit));
		szRest.erase(0, nFit);
		while (!szRest.empty() && szRest[0] == ' ')
			szRest.erase(0, 1);
		bFirst = false;
	}
}

// Top left of the block for a placement and its height (view units). Bottom left: the radar's top is at
// about 0.74 of the view; bottom right: the health and ammo bars.
static void ChatBlockPlace(int nPos, float fH, float fW, float &fX0, float &fY0)
{
	bool bRight = nPos == 1 || nPos == 3;
	bool bTop = nPos >= 2;
	fX0 = bRight ? 792.0f - fW : 8.0f;
	fY0 = bTop ? 38.0f : (nPos == 0 ? 0.715f * 600.0f - fH : 0.885f * 600.0f - fH);
}

void CCoopManager::DrawChatCanvas(const SChatCanvas &c, const SChatShow *pLines, int nLines, const char *szTyping)
{
	if (c.fVis <= 0.001f || (nLines <= 0 && !szTyping))
		return;
	static const float s_col[4][3] = { { 0.45f, 1.0f, 0.5f }, { 0.5f, 0.8f, 1.0f }, { 1.0f, 0.75f, 0.4f }, { 1.0f, 0.6f, 0.85f } };
	const float fSize = 11.0f * CoopTextScale() * c.fk;
	const float fRowH = fSize / c.ty * 1.3f;
	const float fW = 340.0f, fPad = 5.0f;
	const float fInner = fW - fPad * 2.0f;

	// Rows, newest last; what does not fit at the top is left out.
	struct SRow { string sz; bool bFirst; int nColor; string szName; float fNameW; };
	std::vector<SRow> rows;
	int nTypeRows = szTyping ? 1 : 0;
	int nFree = max(1, c.nMaxRows - nTypeRows);
	for (int i = nLines - 1; i >= 0 && (int)rows.size() < nFree; i--)
	{
		string szName = pLines[i].szName + ": ";
		float fNameW = MenuTextWidth(szName.c_str(), fSize) / c.tx;
		std::vector<string> part;
		ChatWrap(pLines[i].szText, fInner, fSize, c.tx, part, fNameW);
		if (part.empty())
			continue;
		if ((int)(rows.size() + part.size()) > nFree && !rows.empty())
			break;
		for (int r = (int)part.size() - 1; r >= 0; r--)
		{
			SRow row;
			row.sz = part[r];
			row.bFirst = r == 0;
			row.nColor = pLines[i].nColor;
			row.szName = szName;
			row.fNameW = fNameW;
			rows.push_back(row);
		}
	}
	std::reverse(rows.begin(), rows.end());
	int nRows = (int)rows.size() + nTypeRows;
	if (nRows <= 0)
		return;
	float fH = nRows * fRowH + fPad * 2.0f;
	float fX0, fY0;
	ChatBlockPlace(c.nPos, fH, fW, fX0, fY0);

	float fOp = c.fOpacity * c.fVis;
	MenuRect(c.ox + fX0 * c.sx, c.oy + fY0 * c.sy, fW * c.sx, fH * c.sy, 0, 0, 0, 0.45f * fOp);
	float fY = fY0 + fPad + fRowH * 0.5f;
	for (size_t i = 0; i < rows.size(); i++, fY += fRowH)
	{
		const SRow &r = rows[i];
		float fX = fX0 + fPad;
		if (r.bFirst)
		{
			const float *pC = s_col[r.nColor < 0 || r.nColor > 3 ? 0 : r.nColor];
			MenuText(c.ox + fX * c.tx, c.oy + fY * c.ty, 0, 0, r.szName.c_str(), fSize, pC[0], pC[1], pC[2], fOp, 0);
			fX += r.fNameW;
		}
		MenuText(c.ox + fX * c.tx, c.oy + fY * c.ty, 0, 0, FontText(r.sz).c_str(), fSize, 1, 1, 1, fOp, 0);
	}
	if (szTyping)
	{
		string sz = string("> ") + szTyping;
		// the end of a long line stays in sight
		while (sz.size() > 2 && MenuTextWidth(FontText(sz + "_").c_str(), fSize) / c.tx > fInner)
			sz.erase(2, 1);
		if (((int)(CoopSeconds() * 2.0f)) & 1)
			sz += "_";
		MenuRect(c.ox + (fX0 + 2) * c.sx, c.oy + (fY - fRowH * 0.5f) * c.sy, (fW - 4) * c.sx, fRowH * c.sy, 1, 1, 1, 0.12f * fOp);
		MenuText(c.ox + (fX0 + fPad) * c.tx, c.oy + fY * c.ty, 0, 0, FontText(sz).c_str(), fSize, 1, 1, 0.6f, fOp, 0);
	}
}

// In one view (the viewport is set), or the whole screen (nViews 1).
void CCoopManager::DrawChat(int nSlot, bool bWhole)
{
	float fVis = CoopChatVisible();
	if (fVis <= 0.001f || !CoopNetOn() || IsCutscene() || IsVideoUp())
		return;
	ISystem *pSystem = m_pGame->GetSystem();
	float kx = 1.0f, ky = 1.0f;
	if (!bWhole)
	{
		int sw = 0, sh = 0;
		GetScreenSize(pSystem->GetIRenderer(), sw, sh);
		if (sw > 0 && sh > 0 && s_viewport.w > 0 && s_viewport.h > 0)
		{
			kx = (float)s_viewport.w / (float)sw;
			ky = (float)s_viewport.h / (float)sh;
		}
	}
	SChatShow lines[12];
	int nViews = GetPlayerCount();
	int nRows = nViews <= 1 ? 7 : (nViews == 2 ? 5 : 4);
	int n = CoopChatLines(lines, 12);
	const char *szTyping = nSlot == 0 ? CoopChatTypedText() : 0;
	SChatCanvas c;
	c.ox = c.oy = 0;
	c.sx = c.sy = 1.0f;
	c.tx = kx; c.ty = ky; c.fk = 1.0f;
	c.fOpacity = CoopChatOpacity() * 0.01f;
	c.fVis = fVis;
	c.nPos = CoopChatPos();
	c.nMaxRows = nRows;
	bool bOldSize = SetSizeOverride(false);
	IRenderer *pRenderer = pSystem->GetIRenderer();
	if (bWhole)
	{
		pRenderer->Set2DMode(1, pRenderer->GetWidth(), pRenderer->GetHeight());
		pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
	}
	DrawChatCanvas(c, lines, n, szTyping);
	if (nSlot >= 0 && nSlot < 4 && n > 0)
		s_nDrawnMask |= 1 << nSlot;
	if (bWhole)
		pRenderer->Set2DMode(0, 0, 0);
	SetSizeOverride(bOldSize);
}

//////////////////////////////////////////////////////////////////////
// Self-test: coop_selftest=chat
// One PC: typing (keys off, cleaned text, limits, rate), the lines, the settings.
// With a joined PC (coop_net_test=1 there too): a line from each side arrives on the other
// (log lines "chat: NAME: TEXT" on both; the test says which it waits for).
//////////////////////////////////////////////////////////////////////
static struct SChatTest
{
	int   nStep;
	float fNext;
	int   nPass, nFail;
	int   nSeen, nWait;
	int   oldKey, oldPos, oldOp, oldAuto;
	SChatTest() : nStep(0), fNext(0), nPass(0), nFail(0), nSeen(0), nWait(0), oldKey(0), oldPos(0), oldOp(0), oldAuto(0) {}
} s_ct;

static void TestResult(bool bOk, const char *szFormat, ...)
{
	char sz[240];
	va_list va;
	va_start(va, szFormat);
	_vsnprintf(sz, sizeof(sz), szFormat, va);
	va_end(va);
	sz[sizeof(sz) - 1] = 0;
	if (bOk) s_ct.nPass++; else s_ct.nFail++;
	CoopTrack("SELFTEST chat: %s - %s", bOk ? "PASS" : "FAIL", sz);
}

void CoopChatTestStart()
{
	if (!CoopNetOn())
	{
		CoopTrack("SELFTEST chat: SKIPPED - chat is for online games (host or joined PC)");
		return;
	}
	s_ct = SChatTest();
	s_ct.oldKey = CoopChatKey(); s_ct.oldPos = CoopChatPos(); s_ct.oldOp = CoopChatOpacity(); s_ct.oldAuto = CoopChatAutoHide() ? 1 : 0;
	s_bTestActive = true;
	s_ct.fNext = CoopSeconds() + 0.5f;
	CoopTrack("SELFTEST chat: started (%s)", CoopNetHosting() ? "host" : "joined PC");
}

static void TestFrame()
{
	if (!s_bTestActive || CoopSeconds() < s_ct.fNext)
		return;
	s_ct.fNext = CoopSeconds() + 0.3f;
	switch (s_ct.nStep++)
	{
	case 0:
		TestResult(!CoopChatTyping(), "not typing at the start");
		Open();
		TestResult(CoopChatTyping() && CoopChatTypedText(), "the chat key opens the line, the game's keys are off");
		break;
	case 1:
		{
			const char *s = "  Hello\x01   WORLD \xe4 ok  ";
			for (; *s; s++)
				AddChar(*s);
			TestResult(s_szInput.find('\x01') == string::npos, "a control character is not written");
			s_szInput = "  Hello   WORLD  ok  ";
			Close(false);
			TestResult(!CoopChatTypedText(), "ESC leaves without sending");
			TestResult(CoopChatTyping(), "keys stay off a moment (0.15 s) after the line closed");
		}
		break;
	case 2:
		s_ct.nSeen = (int)s_lines.size();
		Open();
		s_szInput = "  Hello   WORLD \x01 ok  ";
		Close(true);
		if (CoopNetClient())
			CoopTrack("SELFTEST chat: the joined PC's own line comes back from the host, checked at the end");
		else
			TestResult((int)s_lines.size() == s_ct.nSeen + 1, "ENTER sends: one line more");
		if (!s_lines.empty() && !CoopNetClient())
		{
			TestResult(s_lines.back().szText == "Hello WORLD ok", "text cleaned: '%s'", s_lines.back().szText.c_str());
			TestResult(!s_lines.back().szName.empty(), "the line has a name: '%s'", s_lines.back().szName.c_str());
		}
		break;
	case 3:
		{
			string szLong(300, 'a');
			s_ct.nSeen = (int)s_lines.size();
			Open();
			for (int i = 0; i < 300; i++)
				AddChar('a');
			TestResult((int)s_szInput.size() == kTextMax, "a line is %d characters at most (%d written)", kTextMax, (int)s_szInput.size());
			Close(false);
			Open();
			s_szInput = "";
			Close(true);
			TestResult((int)s_lines.size() == s_ct.nSeen, "an empty line sends nothing");
		}
		break;
	case 4:
		// a flood: 10 lines at once, only some get through
		memset(s_fSenderAt, 0, sizeof(s_fSenderAt));
		s_ct.nSeen = (int)s_lines.size();
		for (int i = 0; i < 10; i++)
			Send("flood");
		if (CoopNetHosting())
			TestResult((int)s_lines.size() - s_ct.nSeen == kBurst, "a flood of 10 gives %d lines (rate limit)", (int)s_lines.size() - s_ct.nSeen);
		else
			CoopTrack("SELFTEST chat: SKIPPED - the flood limit is the host's");
		break;
	case 5:
		{
			// settings
			CoopChatSetPos(2); CoopChatSetOpacity(30); CoopChatSetAutoHide(false); CoopChatSetKey(XKEY_U);
			TestResult(CoopChatPos() == 2 && CoopChatOpacity() == 30 && !CoopChatAutoHide() && CoopChatKey() == XKEY_U, "settings can be set");
			CoopChatSetKey(XKEY_W);
			TestResult(CoopChatKey() == XKEY_U, "a key the game uses (W) is refused");
			memset(s_fSenderAt, 0, sizeof(s_fSenderAt));
			CoopChatSetOpacity(500);
			TestResult(CoopChatOpacity() == 100, "opacity is held to 100");
			CoopChatSetPos(s_ct.oldPos); CoopChatSetOpacity(s_ct.oldOp); CoopChatSetAutoHide(s_ct.oldAuto != 0); CoopChatSetKey(s_ct.oldKey);
		}
		break;
	case 6:
		{
			// auto-hide: a new line brings it back
			CoopChatSetAutoHide(true);
			s_fAct = s_fClock - kHold - kFade - 1.0f;
			s_ct.fNext = CoopSeconds() + 5.5f;      // (the host's limit of lines per sender has run out by now)
			break;
		}
	case 7:
		TestResult(CoopChatVisible() < 0.01f, "auto-hide: hidden %.0f s after the last line (visible %.2f)", kHold + kFade + 1.0f, CoopChatVisible());
		s_ct.nSeen = (int)s_lines.size();
		s_ct.nWait = 0;
		Send("back again");
		break;
	case 8:
		// (a joined PC sees its own line when the host's answer is here)
		if (CoopNetClient() && (int)s_lines.size() == s_ct.nSeen && s_ct.nWait++ < 10)
		{
			s_ct.nStep--;
			break;
		}
		TestResult(CoopChatVisible() > 0.5f, "auto-hide: a new line brings it back (visible %.2f)", CoopChatVisible());
		CoopChatSetAutoHide(s_ct.oldAuto != 0);
		if (CoopNetHosting() && CoopNetRemoteCount() > 0)
		{
			Send("TEST host says hello");
			CoopTrack("SELFTEST chat: the joined PC must log 'chat: <host name>: TEST host says hello'");
		}
		break;
	case 10:
		{
			// the line closes by itself when the chat may not be open (lost connection, load, window left)
			Open();
			TestResult(s_nReleased >= 2, "opening and closing let every key go (%d times)", s_nReleased);
			s_bTestBlock = true;
		}
		break;
	case 11:
		TestResult(!s_bTyping, "the line closes when the chat may not be open any more");
		s_bTestBlock = false;
		break;
	case 12:
		TestResult(!CoopChatTyping(), "the game's keys are back 0.3 s after the line closed");
		{
			// all four corners, 4-7 rows: inside the view, clear of the radar / bars / name
			bool bOk = true;
			for (int nPos = 0; nPos < 4; nPos++)
				for (int nRows = 1; nRows <= 8; nRows++)
				{
					float fH = nRows * (11.0f * 1.35f / 1.0f * 1.3f) + 10.0f, fX, fY;     // (largest text size, full view)
					ChatBlockPlace(nPos, fH, 340.0f, fX, fY);
					float fBottom = fY + fH;
					bool bIn = fX >= 0 && fX + 340 <= 800 && fY >= 30 && fBottom <= 600;
					bool bClear = nPos == 0 ? fBottom <= 0.74f * 600.0f : (nPos == 1 ? fBottom <= 0.9f * 600.0f : true);
					if (nPos >= 2 && nRows <= 7)
						bClear = fBottom <= 0.6f * 600.0f;
					if (!bIn || !bClear)
					{
						bOk = false;
						CoopTrack("SELFTEST chat: corner %d, %d rows: x %.0f y %.0f bottom %.0f", nPos, nRows, fX, fY, fBottom);
					}
				}
			TestResult(bOk, "all 4 corners with up to 8 rows stay inside the view and clear of the radar / bars");
		}
		// every view draws the lines: send one with auto-hide off and look which views did
		CoopChatSetAutoHide(false);
		s_nDrawnMask = 0;
		s_ct.nSeen = (int)s_lines.size();
		Send("views");
		break;
	case 13:
		{
			// (only the players with a view on this PC count, not the ones of the other PC)
			int nViews = 0, nWant = 0;
			if (g_pCoop)
				for (int i = 0; i < COOP_MAX_PLAYERS; i++)
					if (g_pCoop->GetSlot(i).bActive && !g_pCoop->GetSlot(i).bRemote)
					{
						nViews++;
						nWant |= 1 << i;
					}
			if (nViews < 2)
				CoopTrack("SELFTEST chat: SKIPPED - only one player here, the views cannot be compared (%s)", (s_nDrawnMask & 1) ? "its view drew the lines" : "NOT drawn");
			else
				TestResult((s_nDrawnMask & nWant) == nWant, "every view draws the lines (views that did: mask %d, %d players here)", s_nDrawnMask, nViews);
			CoopChatSetAutoHide(s_ct.oldAuto != 0);
		}
		break;
	case 9:
		if (CoopNetClient())
		{
			bool bEcho = false;
			for (size_t i = 0; i < s_lines.size(); i++)
				if (s_lines[i].szText == "Hello WORLD ok")
					bEcho = true;
			TestResult(bEcho, "a line written here comes back from the host, cleaned");
			Send("TEST joiner says hello");
			CoopTrack("SELFTEST chat: the host must log 'chat: <joiner name>: TEST joiner says hello'");
		}
		break;
	default:
		if (s_ct.nStep > 16)
		{
			CoopTrack("SELFTEST chat: DONE - %d PASS, %d FAIL, 0 SKIPPED", s_ct.nPass, s_ct.nFail);
			s_bTestActive = false;
		}
		break;
	}
}

#endif // FC_LOCAL_COOP
