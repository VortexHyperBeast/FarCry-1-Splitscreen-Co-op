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

CCoopInput::CCoopInput()
: m_hDll(0), m_pfnGetState(0), m_pfnSetState(0)
{
	memset(m_pads, 0, sizeof(m_pads));
	for (int i = 0; i < COOP_MAX_PADS; i++)
	{
		m_fNextPoll[i] = 0.0f;
		m_nMissed[i] = 0;
	}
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

void CCoopInput::Update()
{
	if (!m_pfnGetState)
		return;

	float fNow = GetTickCount() * 0.001f;

	for (int i = 0; i < COOP_MAX_PADS; i++)
	{
		SCoopPadState &pad = m_pads[i];
		unsigned int nPrev = pad.buttons;

		// Polling an empty port is slow, so check those once a second.
		if (!pad.connected && fNow < m_fNextPoll[i])
		{
			pad.pressed = pad.released = 0;
			continue;
		}

		SXState st;
		memset(&st, 0, sizeof(st));
		if (m_pfnGetState(i, &st) != 0)
		{
			// A controller that was there and does not answer once (a virtual
			// or Steam Input controller can miss a read) is asked again at
			// once, not in a second: presses in that second were lost.
			bool bWas = pad.connected;
			memset(&pad, 0, sizeof(pad));
			if (bWas)
			{
				m_nMissed[i]++;
				CoopTrack("controller %d (XInput slot %d) did not answer (%d times so far)", i + 1, i + 1, m_nMissed[i]);
			}
			m_fNextPoll[i] = fNow + ((bWas || m_nMissed[i] > 0) ? 0.05f : 1.0f);
			continue;
		}

		pad.connected = true;
		unsigned int nButtons = st.Gamepad.wButtons;
		pad.lt = st.Gamepad.bLeftTrigger / 255.0f;
		pad.rt = st.Gamepad.bRightTrigger / 255.0f;
		if (pad.lt > kTriggerThreshold) nButtons |= COOP_PAD_LT;
		if (pad.rt > kTriggerThreshold) nButtons |= COOP_PAD_RT;

		ApplyDeadZone(st.Gamepad.sThumbLX, st.Gamepad.sThumbLY, kLeftDeadZone, pad.lx, pad.ly);
		ApplyDeadZone(st.Gamepad.sThumbRX, st.Gamepad.sThumbRY, kRightDeadZone, pad.rx, pad.ry);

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
