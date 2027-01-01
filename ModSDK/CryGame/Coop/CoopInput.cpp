//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: Xbox controller input (XInput).
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopInput.h"

void CoopTrack(const char *szFormat, ...);   // CoopTracker.cpp

namespace
{
	// Same layout as XINPUT_GAMEPAD / XINPUT_STATE / XINPUT_VIBRATION.
	struct SXGamepad
	{
		unsigned short wButtons;
		unsigned char  bLeftTrigger;
		unsigned char  bRightTrigger;
		short sThumbLX, sThumbLY, sThumbRX, sThumbRY;
	};
	struct SXState
	{
		unsigned long dwPacketNumber;
		SXGamepad Gamepad;
	};
	struct SXVibration
	{
		unsigned short wLeftMotorSpeed;
		unsigned short wRightMotorSpeed;
	};

	const float kLeftDeadZone  = 7849.0f / 32767.0f;
	const float kRightDeadZone = 8689.0f / 32767.0f;
	const float kTriggerThreshold = 30.0f / 255.0f;

	// Radial dead zone, rescaled so the stick still reaches 1.0.
	void ApplyDeadZone(short sx, short sy, float fDead, float &x, float &y)
	{
		float fx = sx / 32767.0f, fy = sy / 32767.0f;
		if (fx < -1.0f) fx = -1.0f;
		if (fy < -1.0f) fy = -1.0f;
		float fLen = sqrtf(fx*fx + fy*fy);
		if (fLen <= fDead)
		{
			x = y = 0.0f;
			return;
		}
		float fScaled = (fLen - fDead) / (1.0f - fDead);
		if (fScaled > 1.0f)
			fScaled = 1.0f;
		x = fx / fLen * fScaled;
		y = fy / fLen * fScaled;
	}
}

//////////////////////////////////////////////////////////////////////
// Button bindings.
//////////////////////////////////////////////////////////////////////
static const unsigned int s_defaultBind[COOP_ACT_COUNT] =
{
	COOP_PAD_RT,      // fire
	COOP_PAD_LT,      // aim
	COOP_PAD_LB,      // grenade
	COOP_PAD_A,       // jump
	COOP_PAD_B,       // crouch
	COOP_PAD_X,       // reload
	COOP_PAD_RB,      // use
	COOP_PAD_Y,       // weapon
	COOP_PAD_UP,      // flashlight
	COOP_PAD_DOWN,    // next grenade
	COOP_PAD_LEFT,    // binoculars
	COOP_PAD_RIGHT,   // heat goggles
	COOP_PAD_LTHUMB,  // sprint
	COOP_PAD_RTHUMB,  // fire mode
};

static const char *s_actionName[COOP_ACT_COUNT] =
{
	"FIRE", "AIM / ZOOM", "THROW GRENADE", "JUMP", "CROUCH / PRONE", "RELOAD", "USE / REVIVE",
	"WEAPON (HOLD: DROP)", "FLASHLIGHT", "NEXT GRENADE", "BINOCULARS", "HEAT GOGGLES", "SPRINT", "FIRE MODE"
};

const char *CoopActionName(int n) { return (n >= 0 && n < COOP_ACT_COUNT) ? s_actionName[n] : "?"; }
unsigned int CoopDefaultBind(int n) { return (n >= 0 && n < COOP_ACT_COUNT) ? s_defaultBind[n] : 0; }

unsigned int CoopMappableButtons()
{
	unsigned int m = 0;
	for (int i = 0; i < COOP_ACT_COUNT; i++)
		m |= s_defaultBind[i];
	return m;
}

void CoopDefaultBinds(unsigned int *pOut)
{
	for (int i = 0; i < COOP_ACT_COUNT; i++)
		pOut[i] = s_defaultBind[i];
}

// "1000 2000 ...": one hex number per action. Anything unusable (a button twice,
// one that is not mappable, too few numbers) gives the defaults.
void CoopParseBinds(const char *szText, unsigned int *pOut)
{
	CoopDefaultBinds(pOut);
	if (!szText || !szText[0])
		return;
	unsigned int v[COOP_ACT_COUNT];
	unsigned int nUsed = 0, nOk = CoopMappableButtons();
	const char *p = szText;
	for (int i = 0; i < COOP_ACT_COUNT; i++)
	{
		char *pEnd = 0;
		unsigned long n = strtoul(p, &pEnd, 16);
		if (pEnd == p || n == 0 || (n & (n - 1)) != 0 || (n & ~nOk) != 0 || (nUsed & n) != 0)
			return;
		v[i] = (unsigned int)n;
		nUsed |= (unsigned int)n;
		p = pEnd;
	}
	for (int i = 0; i < COOP_ACT_COUNT; i++)
		pOut[i] = v[i];
}

void CoopFormatBinds(const unsigned int *pIn, char *szOut, int nSize)
{
	szOut[0] = 0;
	for (int i = 0; i < COOP_ACT_COUNT; i++)
	{
		char sz[16];
		_snprintf(sz, sizeof(sz), i ? " %X" : "%X", pIn[i]);
		sz[sizeof(sz) - 1] = 0;
		if ((int)(strlen(szOut) + strlen(sz)) < nSize)
			strcat(szOut, sz);
	}
}

const char *CoopPadTypeName(int t)
{
	static const char *s_n[COOP_PADTYPE_COUNT] = { "XBOX", "PLAYSTATION", "SWITCH" };
	return (t >= 0 && t < COOP_PADTYPE_COUNT) ? s_n[t] : s_n[0];
}

const char *CoopButtonName(unsigned int b, int t)
{
	// Names as printed on each pad. (The Switch pad has A and B, X and Y swapped
	// in place against the Xbox one: A is the right button.)
	switch (b)
	{
	case COOP_PAD_A:      return t == COOP_PADTYPE_PLAYSTATION ? "CROSS"    : (t == COOP_PADTYPE_SWITCH ? "B" : "A");
	case COOP_PAD_B:      return t == COOP_PADTYPE_PLAYSTATION ? "CIRCLE"   : (t == COOP_PADTYPE_SWITCH ? "A" : "B");
	case COOP_PAD_X:      return t == COOP_PADTYPE_PLAYSTATION ? "SQUARE"   : (t == COOP_PADTYPE_SWITCH ? "Y" : "X");
	case COOP_PAD_Y:      return t == COOP_PADTYPE_PLAYSTATION ? "TRIANGLE" : (t == COOP_PADTYPE_SWITCH ? "X" : "Y");
	case COOP_PAD_LB:     return t == COOP_PADTYPE_PLAYSTATION ? "L1" : (t == COOP_PADTYPE_SWITCH ? "L" : "LB");
	case COOP_PAD_RB:     return t == COOP_PADTYPE_PLAYSTATION ? "R1" : (t == COOP_PADTYPE_SWITCH ? "R" : "RB");
	case COOP_PAD_LT:     return t == COOP_PADTYPE_PLAYSTATION ? "L2" : (t == COOP_PADTYPE_SWITCH ? "ZL" : "LT");
	case COOP_PAD_RT:     return t == COOP_PADTYPE_PLAYSTATION ? "R2" : (t == COOP_PADTYPE_SWITCH ? "ZR" : "RT");
	case COOP_PAD_LTHUMB: return t == COOP_PADTYPE_PLAYSTATION ? "L3" : "LEFT STICK CLICK";
	case COOP_PAD_RTHUMB: return t == COOP_PADTYPE_PLAYSTATION ? "R3" : "RIGHT STICK CLICK";
	case COOP_PAD_UP:     return "D-PAD UP";
	case COOP_PAD_DOWN:   return "D-PAD DOWN";
	case COOP_PAD_LEFT:   return "D-PAD LEFT";
	case COOP_PAD_RIGHT:  return "D-PAD RIGHT";
	case COOP_PAD_START:  return t == COOP_PADTYPE_PLAYSTATION ? "OPTIONS"  : (t == COOP_PADTYPE_SWITCH ? "PLUS (+)" : "START");
	case COOP_PAD_BACK:   return t == COOP_PADTYPE_PLAYSTATION ? "SHARE"    : (t == COOP_PADTYPE_SWITCH ? "MINUS (-)" : "BACK");
	}
	return "?";
}

CCoopInput::CCoopInput()
: m_hDll(0), m_pfnGetState(0), m_pfnSetState(0), m_bFake(false), m_bFileAny(false), m_fFileAt(0)
{
	memset(m_bFilePad, 0, sizeof(m_bFilePad));
	memset(m_nFileButtons, 0, sizeof(m_nFileButtons));
	memset(m_fFileAxes, 0, sizeof(m_fFileAxes));
	memset(m_pads, 0, sizeof(m_pads));
	for (int i = 0; i < COOP_MAX_PADS; i++)
	{
		m_fNextPoll[i] = 0.0f;
		m_nMissed[i] = 0;
		m_fLostAt[i] = -100.0f;
		m_nSimButtons[i] = 0;
		m_nHoldButtons[i] = 0;
		m_fHoldUntil[i] = 0.0f;
		m_fSimUntil[i] = 0.0f;
		m_bSimUsed[i] = false;
		m_bUnplugged[i] = false;
		for (int k = 0; k < 4; k++)
			m_fSimSticks[i][k] = 0.0f;
	}
}

void CCoopInput::Simulate(int nPad, unsigned int nButtons, float fSeconds, const float *pSticks)
{
	if (nPad < 0 || nPad >= COOP_MAX_PADS)
		return;
	m_bSimUsed[nPad] = true;
	for (int k = 0; k < 4; k++)
		m_fSimSticks[nPad][k] = pSticks ? pSticks[k] : 0.0f;
	m_nSimButtons[nPad] = nButtons;
	m_fSimUntil[nPad] = CoopSeconds() + fSeconds;
}

void CCoopInput::SimulateHold(int nPad, unsigned int nButtons, float fSeconds)
{
	if (nPad < 0 || nPad >= COOP_MAX_PADS)
		return;
	m_bSimUsed[nPad] = true;
	m_nHoldButtons[nPad] = nButtons;
	m_fHoldUntil[nPad] = CoopSeconds() + fSeconds;
}

CCoopInput::~CCoopInput()
{
	for (int i = 0; i < COOP_MAX_PADS; i++)
		if (m_pads[i].connected)
			SetRumble(i, 0, 0);
	if (m_hDll)
		FreeLibrary((HMODULE)m_hDll);
}

bool CCoopInput::Init()
{
	static const char *s_dlls[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
	int nDll = -1;
	for (int i = 0; i < 3 && !m_hDll; i++)
	{
		m_hDll = LoadLibraryA(s_dlls[i]);
		if (m_hDll)
			nDll = i;
	}
	if (!m_hDll)
		return false;
	{
		char szPath[MAX_PATH] = "";
		GetModuleFileNameA((HMODULE)m_hDll, szPath, sizeof(szPath));
		// (Steam Input, when on for the game, puts its own controller order in
		// front of this: the slots can differ from another program's.)
		CryLogAlways("[Coop] controllers read through %s (%s)", s_dlls[nDll], szPath);
		CoopTrack("controllers read through %s (%s); Steam overlay %s", s_dlls[nDll], szPath,
			GetModuleHandleA("gameoverlayrenderer.dll") ? "loaded (Steam Input may reorder controllers)" : "not loaded");
	}
	m_pfnGetState = (PFN_XInputGetState)GetProcAddress((HMODULE)m_hDll, "XInputGetState");
	m_pfnSetState = (PFN_XInputSetState)GetProcAddress((HMODULE)m_hDll, "XInputSetState");
	return m_pfnGetState != 0;
}

float CoopSeconds()
{
	static const DWORD s_dwBase = GetTickCount();
	// (through memory: built with /arch:IA32 /fp:fast the value comes back in a register with
	// more digits than a float holds, so that a time just kept could lie "after" now, and
	// every "now - then < 0" was true once in a while: run 351, all vehicle tests after 17 minutes)
	// Never less than what was said before, whatever the rounding does.
	static volatile float s_fLast = 0;
	volatile float f = 1000.0f + (float)(GetTickCount() - s_dwBase) * 0.001f;     // (over 1000: a time of 0 is long ago)
	if (f < s_fLast && s_fLast - f < 1.0f)
		return s_fLast;
	s_fLast = f;
	return f;
}

// Stand-in for XInputGetState (test tool, see SetFake): returns 0 when the pad is "plugged in".
unsigned long CCoopInput::FakeRead(int nPad, void *pState)
{
	SXState *st = (SXState *)pState;
	memset(st, 0, sizeof(*st));
	float fNow = CoopSeconds();
	if (fNow >= m_fFileAt)
	{
		m_fFileAt = fNow + 0.1f;
		memset(m_bFilePad, 0, sizeof(m_bFilePad));
		m_bFileAny = false;
		FILE *f = fopen("coop_fakepads.txt", "r");
		if (f)
		{
			char sz[200];
			while (fgets(sz, sizeof(sz), f))
			{
				int n = 0;
				unsigned int b = 0;
				float a[6] = { 0, 0, 0, 0, 0, 0 };
				int k = sscanf(sz, "%d %x %f %f %f %f %f %f", &n, &b, &a[0], &a[1], &a[2], &a[3], &a[4], &a[5]);
				if (k >= 2 && n >= 1 && n <= COOP_MAX_PADS)
				{
					m_bFilePad[n - 1] = true;
					m_bFileAny = true;
					m_nFileButtons[n - 1] = b;
					for (int j = 0; j < 6; j++)
						m_fFileAxes[n - 1][j] = a[j];
				}
			}
			fclose(f);
		}
	}
	bool bSimOn = m_bSimUsed[nPad] && fNow < m_fSimUntil[nPad];
	// no list in the file: all four idle pads are plugged in; with a list only those in it (and sim-used ones)
	if (!m_bSimUsed[nPad] && !m_bFilePad[nPad] && m_bFileAny)
		return 1;   // ERROR_DEVICE_NOT_CONNECTED
	unsigned int b = (m_bFilePad[nPad] ? m_nFileButtons[nPad] : 0) | (bSimOn ? m_nSimButtons[nPad] : 0) | (fNow < m_fHoldUntil[nPad] ? m_nHoldButtons[nPad] : 0);
	float ax[6];
	for (int j = 0; j < 6; j++)
		ax[j] = m_bFilePad[nPad] ? m_fFileAxes[nPad][j] : 0.0f;
	if (bSimOn)
	{
		for (int j = 0; j < 4; j++)
			if (m_fSimSticks[nPad][j] != 0.0f)
				ax[j] = m_fSimSticks[nPad][j];
	}
	st->Gamepad.wButtons = (unsigned short)(b & 0xFFFF);
	st->Gamepad.bLeftTrigger = (unsigned char)(((b & COOP_PAD_LT) ? 255.0f : ax[4] * 255.0f));
	st->Gamepad.bRightTrigger = (unsigned char)(((b & COOP_PAD_RT) ? 255.0f : ax[5] * 255.0f));
	st->Gamepad.sThumbLX = (short)(ax[0] * 32767.0f);
	st->Gamepad.sThumbLY = (short)(ax[1] * 32767.0f);
	st->Gamepad.sThumbRX = (short)(ax[2] * 32767.0f);
	st->Gamepad.sThumbRY = (short)(ax[3] * 32767.0f);
	return 0;
}

void CCoopInput::Update()
{
	float fNow = CoopSeconds();

	for (int i = 0; i < COOP_MAX_PADS; i++)
	{
		SCoopPadState &pad = m_pads[i];
		unsigned int nPrev = pad.buttons;
		if (m_bUnplugged[i])
		{
			memset(&pad, 0, sizeof(pad));
			continue;
		}

		// A simulated press (test tool) keeps the pad "connected" for a moment
		// after it ends, so the release is seen like a real one.
		bool bFake = m_bFake;
		bool bSim = !bFake && m_bSimUsed[i];
		bool bSimOn = bSim && fNow < m_fSimUntil[i];
		unsigned int nSim = bSimOn ? m_nSimButtons[i] : 0;
		if (bSim && fNow < m_fHoldUntil[i])
			nSim |= m_nHoldButtons[i];
		if (!m_pfnGetState && !bSim && !bFake)
			continue;

		// Polling an empty port is slow, so check those once a second.
		if (!pad.connected && !bSim && fNow < m_fNextPoll[i])
		{
			pad.pressed = pad.released = 0;
			continue;
		}

		SXState st;
		memset(&st, 0, sizeof(st));
		bool bRead = bFake ? (FakeRead(i, &st) == 0) : (m_pfnGetState && m_pfnGetState(i, &st) == 0);
		if (!bRead && bSim)
			memset(&st, 0, sizeof(st));   // no real pad: the simulated one answers
		else if (!bRead)
		{
			// A controller that was there and does not answer once (a virtual
			// or Steam Input controller can miss a read) is asked again at
			// once, not in a second: presses in that second were lost.
			bool bWas = pad.connected;
			memset(&pad, 0, sizeof(pad));
			if (bWas)
			{
				m_nMissed[i]++;
				m_fLostAt[i] = fNow;
				CoopTrack("controller %d (XInput slot %d) did not answer (%d times so far)", i + 1, i + 1, m_nMissed[i]);
			}
			m_fNextPoll[i] = fNow + ((bFake || (m_nMissed[i] > 0 && fNow - m_fLostAt[i] < 10.0f)) ? 0.05f : 1.0f);   // (an empty port is slow to ask)
			continue;
		}

		pad.connected = true;
		unsigned int nButtons = st.Gamepad.wButtons | nSim;
		pad.lt = st.Gamepad.bLeftTrigger / 255.0f;
		pad.rt = st.Gamepad.bRightTrigger / 255.0f;
		if (pad.lt > kTriggerThreshold) nButtons |= COOP_PAD_LT;
		if (pad.rt > kTriggerThreshold) nButtons |= COOP_PAD_RT;

		ApplyDeadZone(st.Gamepad.sThumbLX, st.Gamepad.sThumbLY, kLeftDeadZone, pad.lx, pad.ly);
		ApplyDeadZone(st.Gamepad.sThumbRX, st.Gamepad.sThumbRY, kRightDeadZone, pad.rx, pad.ry);

		if (bSimOn)
		{
			if (m_fSimSticks[i][0] != 0.0f || m_fSimSticks[i][1] != 0.0f) { pad.lx = m_fSimSticks[i][0]; pad.ly = m_fSimSticks[i][1]; }
			if (m_fSimSticks[i][2] != 0.0f || m_fSimSticks[i][3] != 0.0f) { pad.rx = m_fSimSticks[i][2]; pad.ry = m_fSimSticks[i][3]; }
		}
		pad.buttons  = nButtons;
		pad.pressed  = nButtons & ~nPrev;
		pad.released = nPrev & ~nButtons;
	}
}

bool CCoopInput::SteamOverlayLoaded()
{
	return GetModuleHandleA("gameoverlayrenderer.dll") != 0;
}

void CCoopInput::SetRumble(int nPad, float fLow, float fHigh)
{
	if (!m_pfnSetState || nPad < 0 || nPad >= COOP_MAX_PADS || !m_pads[nPad].connected)
		return;
	SXVibration v;
	v.wLeftMotorSpeed  = (unsigned short)(CLAMP(fLow, 0.0f, 1.0f) * 65535.0f);
	v.wRightMotorSpeed = (unsigned short)(CLAMP(fHigh, 0.0f, 1.0f) * 65535.0f);
	m_pfnSetState(nPad, &v);
}

#endif // FC_LOCAL_COOP
