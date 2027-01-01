//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: Xbox controller input (XInput).
// Pad N is player N. XInput is loaded at run time, so the game still
// starts on systems without it.
//////////////////////////////////////////////////////////////////////
#ifndef COOP_INPUT_H
#define COOP_INPUT_H

#ifdef FC_LOCAL_COOP

#define COOP_MAX_PADS 4

enum ECoopPadButton
{
	COOP_PAD_UP        = 0x0001,
	COOP_PAD_DOWN      = 0x0002,
	COOP_PAD_LEFT      = 0x0004,
	COOP_PAD_RIGHT     = 0x0008,
	COOP_PAD_START     = 0x0010,
	COOP_PAD_BACK      = 0x0020,
	COOP_PAD_LTHUMB    = 0x0040,
	COOP_PAD_RTHUMB    = 0x0080,
	COOP_PAD_LB        = 0x0100,
	COOP_PAD_RB        = 0x0200,
	COOP_PAD_A         = 0x1000,
	COOP_PAD_B         = 0x2000,
	COOP_PAD_X         = 0x4000,
	COOP_PAD_Y         = 0x8000,
	// Triggers, turned into buttons.
	COOP_PAD_LT        = 0x10000,
	COOP_PAD_RT        = 0x20000,
};

// What a pad button can be set to do (the players' controls screen). Every
// action has one button, every button at most one action: setting a button
// that is taken swaps the two.
enum ECoopAction
{
	COOP_ACT_FIRE = 0,
	COOP_ACT_AIM,
	COOP_ACT_GRENADE,
	COOP_ACT_JUMP,
	COOP_ACT_CROUCH,
	COOP_ACT_RELOAD,
	COOP_ACT_USE,
	COOP_ACT_WEAPON,          // tap: next weapon, hold: drop the weapon
	COOP_ACT_FLASHLIGHT,
	COOP_ACT_CYCLE_GRENADE,
	COOP_ACT_BINOCULARS,
	COOP_ACT_GOGGLES,
	COOP_ACT_SPRINT,
	COOP_ACT_FIREMODE,
	COOP_ACT_COUNT
};

// Controller picture and button names on the controls screen.
enum { COOP_PADTYPE_XBOX = 0, COOP_PADTYPE_PLAYSTATION = 1, COOP_PADTYPE_SWITCH = 2, COOP_PADTYPE_COUNT = 3 };

const char *CoopActionName(int nAction);
unsigned int CoopDefaultBind(int nAction);
unsigned int CoopMappableButtons();                                  // the 14 buttons an action can have
void CoopDefaultBinds(unsigned int *pOut);                           // COOP_ACT_COUNT values
void CoopParseBinds(const char *szText, unsigned int *pOut);         // bad or missing text = defaults
void CoopFormatBinds(const unsigned int *pIn, char *szOut, int nSize);
const char *CoopButtonName(unsigned int nButton, int nPadType);
const char *CoopPadTypeName(int nPadType);

struct SCoopPadState
{
	bool  connected;
	unsigned int buttons;      // held this frame
	unsigned int pressed;      // went down this frame
	unsigned int released;     // went up this frame
	float lx, ly, rx, ry;      // sticks, -1..1, dead zone applied
	float lt, rt;              // triggers, 0..1

	bool Held(unsigned int b) const { return (buttons & b) != 0; }
	bool Pressed(unsigned int b) const { return (pressed & b) != 0; }
};

// Real seconds for tests and simulated pads. Never GetTickCount() * 0.001f: after three days of
// Windows uptime a float is only exact to 16 ms and sums of frame times run up to twice too fast.
float CoopSeconds();

class CCoopInput
{
public:
	CCoopInput();
	~CCoopInput();

	bool Init();
	void Update();
	const SCoopPadState &GetPad(int nPad) const { return m_pads[nPad]; }
	bool IsAvailable() const { return m_pfnGetState != 0; }
	void SetRumble(int nPad, float fLow, float fHigh);
	// Test tool (coop_pad_sim): holds buttons on a pad for a time, as if pressed
	// on it. Works with no controller connected; goes through Update like a real pad.
	// A pad used this way stays "connected" (no input) for the rest of the run.
	// pSticks: lx, ly, rx, ry (or none).
	void Simulate(int nPad, unsigned int nButtons, float fSeconds, const float *pSticks = 0);
	// The same, kept down under whatever Simulate presses meanwhile (aim held + D-pad).
	void SimulateHold(int nPad, unsigned int nButtons, float fSeconds);
	// Test tool (cvar coop_fakepad 1): the controllers are read from a stand-in for XInput
	// instead of the DLL: the buttons and sticks of Simulate() and of the optional file
	// coop_fakepads.txt ("N hexButtons lx ly rx ry lt rt" per line, pad N = 1..4) arrive as
	// raw XInput states, so the whole reading path (dead zones, triggers, edges, connect) runs.
	void SetFake(bool bOn) { m_bFake = bOn; }
	// Test tool (coop_selftest=pads, join): the pad answers nothing, as if pulled out.
	void Unplug(int nPad, bool bOut) { if (nPad >= 0 && nPad < COOP_MAX_PADS) m_bUnplugged[nPad] = bOut; }
	bool IsFake() const { return m_bFake; }
	static bool SteamOverlayLoaded();   // Steam runs the game (Steam Input may hide the controllers)

private:
	typedef unsigned long (__stdcall *PFN_XInputGetState)(unsigned long, void *);
	typedef unsigned long (__stdcall *PFN_XInputSetState)(unsigned long, void *);

	void *m_hDll;
	PFN_XInputGetState m_pfnGetState;
	PFN_XInputSetState m_pfnSetState;
	SCoopPadState m_pads[COOP_MAX_PADS];
	float m_fNextPoll[COOP_MAX_PADS];   // disconnected pads are polled less often
	int   m_nMissed[COOP_MAX_PADS];     // reads a connected pad did not answer
	float   m_fLostAt[COOP_MAX_PADS];     // when a controller stopped answering
	unsigned int m_nSimButtons[COOP_MAX_PADS];
	unsigned int m_nHoldButtons[COOP_MAX_PADS];
	float m_fHoldUntil[COOP_MAX_PADS];
	float m_fSimUntil[COOP_MAX_PADS];   // seconds (GetTickCount time), 0 = none
	float m_fSimSticks[COOP_MAX_PADS][4];
	bool  m_bSimUsed[COOP_MAX_PADS];
	bool  m_bFake;
	bool  m_bUnplugged[COOP_MAX_PADS];
	bool  m_bFileAny;   // coop_fakepads.txt lists at least one pad
	float m_fFileAt;
	bool  m_bFilePad[COOP_MAX_PADS];
	unsigned int m_nFileButtons[COOP_MAX_PADS];
	float m_fFileAxes[COOP_MAX_PADS][6];   // lx ly rx ry lt rt
	unsigned long FakeRead(int nPad, void *pState);
};

#endif // FC_LOCAL_COOP
#endif // COOP_INPUT_H
