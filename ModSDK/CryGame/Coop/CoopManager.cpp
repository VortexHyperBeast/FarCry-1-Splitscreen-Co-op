//////////////////////////////////////////////////////////////////////
// Far Cry splitscreen co-op: local players 2-4, splitscreen views,
// drop-in/out, downed/revive and enemy scaling.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"
#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#endif

#ifdef FC_LOCAL_COOP

#include "CoopChat.h"
#include "CoopManager.h"
#include "CoopMarks.h"
#include "CoopWatchdog.h"
#include <ctype.h>
#include <stdarg.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <time.h>
#include <map>
#include <algorithm>
#include "XClient.h"
#include "XServer.h"
#include "XPlayer.h"
#include "XVehicle.h"
#include "WeaponSystemEx.h"
#include "WeaponClass.h"
#include "UIHud.h"
#include "IngameDialog.h"
#include <IEntitySystem.h>
#include <IAgent.h>
#include <IMovieSystem.h>
#include <ISound.h>
#include <ICryAnimation.h>
#include <I3DEngine.h>

#include "CoopOnline.h"
#include "CoopNetCouch.h"
#include "CoopNetWorld.h"
#include "CoopNetSave.h"
#include "CoopNetPlayers.h"
#include "CoopNetRoster.h"
#include "CoopNetTest.h"

CCoopManager *g_pCoop = 0;

void CoopBootLog(const char *szText)
{
	HANDLE h = CreateFileA("coop_boot.log", FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE)
		return;
	char szLine[256];
	SYSTEMTIME st;
	GetLocalTime(&st);
	int n = _snprintf(szLine, sizeof(szLine) - 1, "%02d:%02d:%02d.%03d %s\r\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, szText);
	if (n < 0) n = sizeof(szLine) - 1;
	DWORD dw;
	WriteFile(h, szLine, (DWORD)n, &dw, NULL);
	CloseHandle(h);
}

bool      CCoopManager::s_bViewportOverride = false;
SCoopRect CCoopManager::s_viewport = { 0, 0, 0, 0 };

static const float kReviveRange      = 3.0f;    // metres
static const float kPauseHoldTime    = 0.6f;    // hold START for the pause menu (a tap uses things)

//////////////////////////////////////////////////////////////////////
// Viewport hook.
// The 3D engine sets a full-screen viewport just before it draws the scene,
// so a splitscreen view would always cover the whole screen. While a view is
// being drawn, a full-screen request is turned into that view's rectangle.
// The hook patches the renderer's virtual table, so no engine DLL is changed.
//////////////////////////////////////////////////////////////////////
typedef void (__fastcall *PFN_SetViewport)(IRenderer *pThis, void *pEdx, int x, int y, int w, int h);
static PFN_SetViewport s_pfnOrigSetViewport = 0;

// Screen size hook. While a view's 3D scene is drawn, the renderer reports
// the view's size instead of the screen's. The 3D engine builds its camera
// from that size, so the picture gets the view's own aspect instead of the
// full screen's picture squeezed into the view.
typedef int (__fastcall *PFN_GetSize)(IRenderer *pThis, void *pEdx);
static PFN_GetSize s_pfnOrigGetWidth = 0;
static PFN_GetSize s_pfnOrigGetHeight = 0;
static bool s_bSizeOverride = false;

static int __fastcall Hook_GetWidth(IRenderer *pThis, void *pEdx)
{
	if (s_bSizeOverride && CCoopManager::s_viewport.w > 0)
		return CCoopManager::s_viewport.w;
	return s_pfnOrigGetWidth(pThis, pEdx);
}

static int __fastcall Hook_GetHeight(IRenderer *pThis, void *pEdx)
{
	if (s_bSizeOverride && CCoopManager::s_viewport.h > 0)
		return CCoopManager::s_viewport.h;
	return s_pfnOrigGetHeight(pThis, pEdx);
}

static int ScreenWidth(IRenderer *pThis)  { return s_pfnOrigGetWidth  ? s_pfnOrigGetWidth(pThis, 0)  : pThis->GetWidth(); }
static int ScreenHeight(IRenderer *pThis) { return s_pfnOrigGetHeight ? s_pfnOrigGetHeight(pThis, 0) : pThis->GetHeight(); }

static void __fastcall Hook_SetViewport(IRenderer *pThis, void *pEdx, int x, int y, int w, int h)
{
	const SCoopRect &rcView = CCoopManager::s_viewport;
	if (CCoopManager::s_bViewportOverride && x == 0 && y == 0 &&
		((w == ScreenWidth(pThis) && h == ScreenHeight(pThis)) || (w == 0 && h == 0) ||
		 (s_bSizeOverride && w == rcView.w && h == rcView.h)))
	{
		const SCoopRect &rc = CCoopManager::s_viewport;
		x = rc.x; y = rc.y; w = rc.w; h = rc.h;
	}
	s_pfnOrigSetViewport(pThis, pEdx, x, y, w, h);
}

// Reads the vtable slot out of the compiler's virtual call thunk
// ("mov eax,[ecx]; jmp [eax+N]"), following an incremental-link jump first.
static int GetVirtualSlot(void *pThunk)
{
	unsigned char *p = (unsigned char *)pThunk;
	for (int i = 0; i < 4 && p[0] == 0xE9; i++)
		p = p + 5 + *(int *)(p + 1);
	if (p[0] == 0x8B && p[1] == 0x01 && p[2] == 0xFF)
	{
		if (p[3] == 0x20) return 0;
		if (p[3] == 0x60) return p[4] / 4;
		if (p[3] == 0xA0) return *(int *)(p + 4) / 4;
	}
	return -1;
}

int CoopVirtualSlot(void *pThunk) { return GetVirtualSlot(pThunk); }

//////////////////////////////////////////////////////////////////////
// Dynamic lights in every view. Entities add their lights once a frame
// (I3DEngine::AddDynamicLightSource), and the first view's render throws away
// the ones its camera does not see, so later views (players 2-4) lost the
// lights near them: rooms indoors were much darker in their views. The adds
// of the frame are kept and made again before each view, so each view has its own.
//
// The engine's list holds 128 lights and refuses every one after that, the SUN
// too, which the engine adds last, at the start of a picture. Without its exact
// light test (off while split, see UpdateDisplay) every lamp of a big level got
// into that list, lit room or not: 128 and more on Pier. Whether there was still a
// place for the sun hung on what was left over from the view drawn last, so player 1's
// sunlight on people and things went on and off. So nothing goes into the list
// between two pictures now: before each view it gets that view's lights only
// (FeedLights): in the camera's range, in a room seen by any view of the last
// picture, and at most the nearest 60 (the renderer lights with 32).
//////////////////////////////////////////////////////////////////////
typedef void (__fastcall *PFN_AddDynLight)(I3DEngine *pThis, void *pEdx, const CDLight &LSource, IEntityRender *pEnt, int nEntityLightId, const Matrix44 *pMatrix);
static PFN_AddDynLight s_pfnOrigAddDynLight = 0;
struct SCoopLightCall
{
	CDLight light;
	IEntityRender *pEnt;
	int nId;
	bool bMatrix;
	Matrix44 mat;
};
static const int kMaxLightCalls = 1024;
static const int kEngineLights = 128;     // the engine's own list
static const int kViewLights = 60;        // at most for one view (two views' and the sun fit into the engine's list)
static bool s_bLightDefer = false;        // lights added now wait for FeedLights
static int s_nLightMost = 0, s_nLightFull = 0, s_nLightFed[COOP_MAX_PLAYERS];   // for the tracker
static SCoopLightCall *s_lightCalls = 0;
static int s_nLightCalls = 0;
static bool s_bLightRecord = false, s_bLightReplay = false;

static void __fastcall Hook_AddDynLight(I3DEngine *pThis, void *pEdx, const CDLight &LSource, IEntityRender *pEnt, int nEntityLightId, const Matrix44 *pMatrix)
{
	// (the sun is added by the engine itself in every view: owner -1)
	const bool bSun = pEnt == 0 || pEnt == (IEntityRender *)-1;
	if (s_bLightRecord && !s_bLightReplay && !bSun && s_lightCalls && s_nLightCalls < kMaxLightCalls)
	{
		SCoopLightCall &c = s_lightCalls[s_nLightCalls++];
		// the copy holds a reference to the shader and image (CDLight::operator=)
		SAFE_RELEASE(c.light.m_pShader);
		SAFE_RELEASE(c.light.m_pLightImage);
		c.light = LSource;
		c.pEnt = pEnt;
		c.nId = nEntityLightId;
		c.bMatrix = pMatrix != 0;
		if (pMatrix)
			c.mat = *pMatrix;
		if (s_bLightDefer)
			return;
	}
	s_pfnOrigAddDynLight(pThis, pEdx, LSource, pEnt, nEntityLightId, pMatrix);
}

void CCoopManager::InstallLightHook()
{
	static bool s_bTried = false;
	if (s_bTried)
		return;
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	if (!p3D)
		return;
	s_bTried = true;
	void (I3DEngine::*pmf)(const CDLight &, IEntityRender *, int, const Matrix44 *) = &I3DEngine::AddDynamicLightSource;
	int nSlot = GetVirtualSlot(*(void **)&pmf);
	if (nSlot < 0 || nSlot > 400)
	{
		CryLogAlways("[Coop] could not find I3DEngine::AddDynamicLightSource: players 2-4 may see fewer lights");
		return;
	}
	void **pVTable = *(void ***)p3D;
	DWORD dwOld;
	if (!VirtualProtect(&pVTable[nSlot], sizeof(void *), PAGE_READWRITE, &dwOld))
		return;
	s_lightCalls = new SCoopLightCall[kMaxLightCalls];
	s_pfnOrigAddDynLight = (PFN_AddDynLight)pVTable[nSlot];
	pVTable[nSlot] = (void *)&Hook_AddDynLight;
	VirtualProtect(&pVTable[nSlot], sizeof(void *), dwOld, &dwOld);
	CryLogAlways("[Coop] dynamic light hook installed (slot %d)", nSlot);
}

int CoopLightCallCount() { return s_nLightCalls; }

// A new frame: the lights added from now on are kept (only while the screen is split).
void CCoopManager::BeginLightFrame()
{
	InstallLightHook();
	static int s_nMaxLogged = 0;
	if (s_nLightCalls > s_nMaxLogged && s_nLightCalls >= 16)
	{
		s_nMaxLogged = s_nLightCalls;
		CoopTrack("dynamic lights kept for the views: %d in a frame%s", s_nLightCalls, s_nLightCalls >= kMaxLightCalls ? " (the most kept)" : "");
	}
	s_nLightMost = max(s_nLightMost, s_nLightCalls);
	s_nLightFull += s_nLightCalls >= kEngineLights ? 1 : 0;
	static DWORD s_dwLogAt = 0;
	if (GetTickCount() - s_dwLogAt >= 10000)
	{
		s_dwLogAt = GetTickCount();
		if (s_nLightMost >= kEngineLights - 8)
			CoopTrack("lamps: up to %d added for a picture (the engine takes %d, the sun included; %d pictures over that); %s P1 %d P2 %d P3 %d P4 %d",
				s_nLightMost, kEngineLights, s_nLightFull, s_bLightDefer ? "given to the views, most:" : "all at once (coop_light_feed 0)",
				s_nLightFed[0], s_nLightFed[1], s_nLightFed[2], s_nLightFed[3]);
		s_nLightMost = s_nLightFull = 0;
		memset(s_nLightFed, 0, sizeof(s_nLightFed));
	}
	s_nLightCalls = 0;
	const bool bSplit = IsSplitActive();
	s_bLightRecord = bSplit && (!coop_view_lights || coop_view_lights->GetIVal());
	s_bLightDefer = s_bLightRecord && s_pfnOrigAddDynLight && (!coop_light_feed || coop_light_feed->GetIVal()) && CanRenderSplit();
}

// The split views are not drawn after all (one full view): every light the engine has room for.
void CCoopManager::FlushLights()
{
	if (!s_bLightDefer)
		return;
	s_bLightDefer = false;
	s_nLightCalls = min(s_nLightCalls, kEngineLights - 8);
	ReplayLights();
}

// Before each view (its camera is set): the lights this view needs.
void CCoopManager::FeedLights(int nSlot, const CCamera &cam, bool bFirst)
{
	if (!s_bLightDefer)
	{
		if (!bFirst)      // (as before: the first view has them already)
			ReplayLights();
		return;
	}
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	if (!p3D)
		return;
	static int s_nUse[kMaxLightCalls];
	static float s_fFar[kMaxLightCalls];
	int nUse = 0;
	const Vec3 vCam = cam.GetPos();
	for (int i = 0; i < s_nLightCalls; i++)
	{
		SCoopLightCall &c = s_lightCalls[i];
		Vec3 v = c.bMatrix ? c.mat.TransformPointOLD(c.light.m_vObjectSpacePos) : c.light.m_Origin;
		if (!cam.IsSphereVisibleFast(Sphere(v, c.light.m_fRadius)))
			continue;
		if (!LightRoomSeen(c.pEnt, (c.light.m_Flags & DLF_THIS_AREA_ONLY) == 0))
			continue;
		s_nUse[nUse] = i;
		s_fFar[nUse++] = (v - vCam).len() - c.light.m_fRadius;
	}
	float fLimit = 1e20f;
	if (nUse > kViewLights)
	{
		static std::vector<float> s_sort;
		s_sort.assign(s_fFar, s_fFar + nUse);
		std::nth_element(s_sort.begin(), s_sort.begin() + kViewLights, s_sort.end());
		fLimit = s_sort[kViewLights];
	}
	s_bLightReplay = true;
	int nFed = 0;
	for (int k = 0; k < nUse; k++)
	{
		if (s_fFar[k] >= fLimit)
			continue;
		SCoopLightCall &c = s_lightCalls[s_nUse[k]];
		s_pfnOrigAddDynLight(p3D, 0, c.light, c.pEnt, c.nId, c.bMatrix ? &c.mat : 0);
		nFed++;
	}
	s_bLightReplay = false;
	s_nLightFed[nSlot & 3] = max(s_nLightFed[nSlot & 3], nFed);
}

// Before a later view: the frame's lights again, for this view's camera.
void CCoopManager::ReplayLights()
{
	if (!s_pfnOrigAddDynLight || !s_bLightRecord || !s_nLightCalls)
		return;
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	if (!p3D)
		return;
	s_bLightReplay = true;
	for (int i = 0; i < s_nLightCalls && i < kEngineLights; i++)
	{
		SCoopLightCall &c = s_lightCalls[i];
		s_pfnOrigAddDynLight(p3D, 0, c.light, c.pEnt, c.nId, c.bMatrix ? &c.mat : 0);
	}
	s_bLightReplay = false;
}

void CCoopManager::InstallViewportHook()
{
	if (m_bHookInstalled)
		return;
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	if (!pRenderer)
		return;

	void (IRenderer::*pmf)(int, int, int, int) = &IRenderer::SetViewport;
	void *pThunk = *(void **)&pmf;
	int nSlot = GetVirtualSlot(pThunk);
	if (nSlot < 0 || nSlot > 400)
	{
		m_pGame->GetSystem()->GetILog()->LogWarning("[Coop] could not find IRenderer::SetViewport, splitscreen views will overlap");
		return;
	}

	void **pVTable = *(void ***)pRenderer;
	DWORD dwOld;
	if (!VirtualProtect(&pVTable[nSlot], sizeof(void *), PAGE_READWRITE, &dwOld))
		return;
	s_pfnOrigSetViewport = (PFN_SetViewport)pVTable[nSlot];
	pVTable[nSlot] = (void *)&Hook_SetViewport;
	VirtualProtect(&pVTable[nSlot], sizeof(void *), dwOld, &dwOld);
	m_bHookInstalled = true;
	CryLogAlways("[Coop] viewport hook installed (slot %d)", nSlot);

	// Screen size hooks, for a native picture in every view.
	int (IRenderer::*pmfW)() = &IRenderer::GetWidth;
	int (IRenderer::*pmfH)() = &IRenderer::GetHeight;
	int nSlotW = GetVirtualSlot(*(void **)&pmfW);
	int nSlotH = GetVirtualSlot(*(void **)&pmfH);
	if (nSlotW < 0 || nSlotW > 400 || nSlotH < 0 || nSlotH > 400 || nSlotW == nSlot || nSlotH == nSlot)
	{
		CryLogAlways("[Coop] could not find IRenderer::GetWidth/GetHeight, split views keep the screen's aspect");
		return;
	}
	if (VirtualProtect(&pVTable[nSlotW], sizeof(void *), PAGE_READWRITE, &dwOld))
	{
		s_pfnOrigGetWidth = (PFN_GetSize)pVTable[nSlotW];
		pVTable[nSlotW] = (void *)&Hook_GetWidth;
		VirtualProtect(&pVTable[nSlotW], sizeof(void *), dwOld, &dwOld);
	}
	if (VirtualProtect(&pVTable[nSlotH], sizeof(void *), PAGE_READWRITE, &dwOld))
	{
		s_pfnOrigGetHeight = (PFN_GetSize)pVTable[nSlotH];
		pVTable[nSlotH] = (void *)&Hook_GetHeight;
		VirtualProtect(&pVTable[nSlotH], sizeof(void *), dwOld, &dwOld);
	}
	CryLogAlways("[Coop] screen size hooks installed (slots %d, %d)", nSlotW, nSlotH);
}

//////////////////////////////////////////////////////////////////////
// Field of view for a split view.
// The engine's vertical view angle is fov * height / width. The full-screen
// picture sets the native angles; a view wider than the screen keeps the
// native height and shows more to the sides (capped by coop_fov_max), a view
// taller than the screen keeps the native width and shows more above and below.
//////////////////////////////////////////////////////////////////////
float CoopViewFov(float fFov, int nScreenW, int nScreenH, int nViewW, int nViewH, float fMaxDeg)
{
	if (nScreenW <= 0 || nScreenH <= 0 || nViewW <= 0 || nViewH <= 0)
		return fFov;
	float fScreenAspect = (float)nScreenW / (float)nScreenH;
	float fViewAspect = (float)nViewW / (float)nViewH;
	float fVert = fFov / fScreenAspect;                                   // native vertical angle
	float fHorz = 2.0f * atanf(tanf(fVert * 0.5f) * fScreenAspect);      // native horizontal angle
	float fNewVert;
	if (fViewAspect >= fScreenAspect * 0.99f)
	{
		fNewVert = fVert;
		float fMax = DEG2RAD(fMaxDeg);
		if (fMax < fHorz) fMax = fHorz;
		if (2.0f * atanf(tanf(fNewVert * 0.5f) * fViewAspect) > fMax)
			fNewVert = 2.0f * atanf(tanf(fMax * 0.5f) / fViewAspect);
	}
	else
		fNewVert = 2.0f * atanf(tanf(fHorz * 0.5f) / fViewAspect);
	return fNewVert * fViewAspect;
}

//////////////////////////////////////////////////////////////////////
// Player skins: the single-player hero and the multiplayer characters,
// which are made for the player's animations.
//////////////////////////////////////////////////////////////////////
static const char *s_skins[][2] =
{
	{ "JACK",        "objects/characters/pmodels/hero/hero.cgf" },
	{ "SCOUT",       "objects/characters/mercenaries/merc_scout/merc_scout_mp.cgf" },
	{ "REAR GUARD",  "objects/characters/mercenaries/merc_rear/merc_rear_mp.cgf" },
	{ "SNIPER",      "objects/characters/mercenaries/merc_sniper/merc_sniper_mp.cgf" },
	{ "COVER",       "objects/characters/mercenaries/merc_cover/merc_cover_mp.cgf" },
	{ "WORKER",      "objects/characters/workers/evil_worker/evil_worker_mp.cgf" },
	{ "CROWE",       "objects/characters/story_characters/mertz/mertz_mp.cgf" },
	{ "JACK (MP)",   "objects/characters/pmodels/hero/hero_mp.cgf" },
};

int CoopSkinCount() { return (int)(sizeof(s_skins) / sizeof(s_skins[0])); }
const char *CoopSkinName(int n) { return (n >= 0 && n < CoopSkinCount()) ? s_skins[n][0] : "CUSTOM"; }
const char *CoopSkinModel(int n) { return (n >= 0 && n < CoopSkinCount()) ? s_skins[n][1] : ""; }
const char *CoopDefaultSkin(int nSlot)
{
	// Different characters by default, so the players are easy to tell apart.
	static const int s_default[COOP_MAX_PLAYERS] = { 0, 1, 2, 3 };
	return s_skins[s_default[nSlot & 3]][1];
}

//////////////////////////////////////////////////////////////////////
CCoopManager::CCoopManager(CXGame *pGame)
: m_pGame(pGame), m_bRenderingViews(false), m_bHookInstalled(false), m_fLastSpawnCheck(0), m_fNoticeTime(0), m_nFrame(0), m_nLevelCounter(0),
  m_bMenuOpen(false), m_nMenuOpenFrame(0), m_nMenuCloseFrame(-1), m_nMenuCount(1), m_bBodiesForced(false), m_nMenuLevel(0), m_bEffectsOff(false), m_bHiddenForCutscene(false), m_fNextWindowCheck(0), m_fNextMenuButtonCheck(0), m_bMenuButtonLogged(false), m_nMenuLayout(0), m_nMenuEnemy(0), m_fCursorX(400), m_fCursorY(300),
  m_nDragPad(-1), m_fDragDX(0), m_fDragDY(0), m_nMenuDifficulty(1), m_nMenuAutoBalance(0), m_nMenuFriendly(1), m_nMenuCheats(0), m_bClaimPads(false), m_nMenuSave(0),
  m_bCoopSession(false), m_nPendingSession(-1), m_bLocalSwapped(false), m_idRealP1(INVALID_WID), m_bHudLabel(false), m_bHudLabelShown(false), m_fRestartAt(0), m_nNoticeSlot(-1), m_fNextHookCheck(0), m_bModulesLogged(false), m_fNextTriggerScan(0), m_idHudLabelOwner(INVALID_WID), m_nEndGameRecheck(0), m_fBackStaticTop(-1), m_nEndGameFrame(0), m_bBorderlessOn(false), m_nMenuPage(0), m_nCtlFrom(1), m_bCountListOpen(false), m_fSkinAngle(0), m_nDisplayMode(0), m_bVideoScreenActive(false), coop_difficulty(0), coop_autobalance(0)
{
	for (int h = 0; h < COOP_MAX_PLAYERS; h++)
	{
		m_nSaveHealth[h] = -1, m_bSaveArmed[h] = false, m_nSavedWeapon[h] = -1;
		m_fTagScanAt[h] = 0;
		m_bGameBinoc = false;
		m_fGameBinocAt = 0;
	}
	for (int r = 0; r < COOP_MAX_PLAYERS; r++)
	{
		m_fRumbleEnd[r] = m_fPadLost[r] = 0;
		m_nRumblePad[r] = -1;
		m_bPadSeen[r] = false;
	}
	m_bGuest = m_bGuestTeam = false;
	m_fNetBleed = m_fNetRespawn = 60.0f;
	m_fLastClock = 0;
	m_nMenuRespawn = m_nMenuText = 0;
	m_nMenuMarkers = 1;
	m_nMenuAmmo = 1;
	m_nMenuHealth = 0;
	m_bStatsWait = false;
	m_fStatsUntil = 0;
	m_fStatsShown = 0;
	memset(m_szStats, 0, sizeof(m_szStats));
	m_nGameSel = -1;
	m_bFinalEnd = false;
	m_vP1LastPos = Vec3(0, 0, 0);
	m_bSpotNoFront = false;
	m_bSpotSafe = false; m_bSpotOnlyPreferred = false;
	m_bSpotAvoid = false;
	m_bIgnoreBadZones = false;
	m_vSpotAvoid = Vec3(0, 0, 0);
	m_nP1PosLevel = -1;
	m_fNoFollowUntil = 0;
	memset(m_bHeld, 0, sizeof(m_bHeld));
	m_nJoinHintLevel = -1;
	m_fKbUse = m_fP1PadUse = m_fJoinTick = 0;
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		m_fJoinAsked[k] = m_fJoinFrom[k] = m_fJoinHint[k] = 0;
		m_bJoinSeen[k] = false;
		m_carryAt[k] = -2;
		m_carryLatch[k] = false;
		m_menuIn[k] = k == 0;
	}
	m_fWakeAt = 0;
	m_fWakeLogAt = 0;
	m_nWakeLogGen = -1;
	for (int n = 0; n < 16; n++)
	{
		m_pSkinModel[n] = 0;
		m_bSkinModelTried[n] = false;
		m_pSkinKeep[n] = 0;
	}
	for (int k = 0; k < COOP_MAX_PADS; k++)
	{
		m_menuStickLatch[k] = false;
		m_nPadSwallow[k] = 0;
		m_fPadFlash[k] = -100.0f;
	}
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		p.bActive = false;
		p.id = INVALID_WID;
		p.nPad = i;
		p.bLeftPlace = false;
		p.bJoinWaits = false;
		m_menuPads[i] = i;
		coop_pad[i] = 0;
		coop_look[i] = coop_invert[i] = coop_rumble[i] = coop_model[i] = coop_binds[i] = coop_padtype[i] = coop_profile[i] = 0;
		m_menuSkin[i] = 0;
		m_menuLook[i] = 160;
		m_menuInvert[i] = 0;
		m_menuRumble[i] = 1;
		CoopDefaultBinds(m_menuBinds[i]);
		m_menuPadType[i] = 0;
		m_menuPadTypeAuto[i] = true;
		m_ctlRow[i] = 0;
		m_ctlListen[i] = false;
		p.fWeaponHeld = -1;
		p.bWeaponDropped = false;
		p.fDropLogAt = 0;
		p.nDropPickups = -1;
		p.nDropWeaponAfter = -1;
		p.fSwapHintUntil = 0;
		p.fJoinTime = 0;
		p.bDowned = false; p.bBledOut = false;
		p.fDownedTime = 0;
		p.fReviveProgress = 0;
		p.nReviver = p.nHelperNear = -1;
		m_nReviveTarget[i] = -1;
		p.bSlideStopped = false; p.fBodyAt = 0;
		p.bFalls = p.bFarOff = false;
		p.nBodyFixes = 0;
		p.nLastWeapon = -1;
		p.nFootWeapon = -1;
		p.bBackCombo = false;
		p.fNextTeleport = 0;
		p.fWeaponRefreshAt = p.fWeaponCheckAt = p.fProtectUntil = 0;
		p.bRagdoll = false;
		p.bBledOut = false;
		p.fStandUntil = 0;
		p.bSprint = false;
		p.bAiming = false;
		p.nZoomEvent = -1;
		p.fZoom = 1.0f;
		p.bBinoc = p.bHeat = false;
		p.fSwapLabelUntil = 0;
		p.fBackHeld = 0;
		p.idRide = 0;
		p.nRideSeat = 0;
		p.nRideWeapon = -1;
		p.fRideCheckAt = 0;
		p.fAutoRideUntil = 0;
		p.idInVehicle = p.idExitVehicle = 0;
		p.fExitCheckAt = 0;
		p.fRideSince = 0;
		p.fRideYaw = 0;
		p.fSpawnCheck = 0;
		p.vSpawnPos = Vec3(0, 0, 0);
		p.nRideAnimTries = 0;
		p.fBHeld = -1;
		p.fLadderOff = 0; p.fLadderJump = 0;
		p.fSteer = 1; p.fSteerAt = 0;
		p.bBProne = false;
		p.fWeaponHeld = -1;
		p.bWeaponDropped = false;
		p.nTrkHealth = p.nTrkArmor = p.nTrkStance = p.nTrkLight = p.nTrkVehicle = p.nTrkAlive = -999;
	}
	coop_markers = 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		m_players[i].bRemote = false;
	coop_pad_steer = coop_tracker = coop_hit_fix = coop_prone_hold = coop_drop_hold = coop_friendly_fire = coop_count = coop_view_lights = coop_view_first = coop_light_vis = coop_light_scissor = coop_flicker_log = coop_ground_lock = coop_body_room = coop_near_draw = coop_keep_seen = coop_smooth_anim = coop_light_feed = coop_god = coop_test_cheats = coop_split_unfocused = coop_test_ammo = coop_test_damage = coop_warp = coop_find = coop_why = coop_warp_player = coop_event = 0;
	m_fWarpRetryAt = 0;
	m_pWarpVehicle = 0;
	m_nSpawnGen = 0;
	coop_seat_edge = coop_seat_height = coop_seat_back = 0;
	coop_seat[0] = coop_seat[1] = coop_seat[2] = 0;
	m_players[0].bActive = true;   // player 1 is always in
	m_szNotice[0] = 0;
	g_pCoop = this;
}

CCoopManager::~CCoopManager()
{
	if (g_pCoop == this)
		g_pCoop = 0;
	CoopGammaStop();
	CoopWatchdogStop();
}

void CCoopManager::Init()
{
	IConsole *pConsole = m_pGame->GetSystem()->GetIConsole();
	coop_enable        = pConsole->CreateVariable("coop_enable", "1", VF_DUMPTODISK, "Splitscreen co-op: 1 = on, 0 = plain single player");
	coop_dropin        = pConsole->CreateVariable("coop_dropin", "1", VF_DUMPTODISK, "Press START on a free controller to join");
	coop_p1_pad        = pConsole->CreateVariable("coop_p1_pad", "1", VF_DUMPTODISK, "Controller 1 also drives player 1");
	coop_look_speed    = pConsole->CreateVariable("coop_look_speed", "160", VF_DUMPTODISK, "Right stick turn speed, degrees per second");
	coop_invert_y      = pConsole->CreateVariable("coop_invert_y", "0", VF_DUMPTODISK, "Invert right stick up/down");
	pConsole->CreateVariable("coop_menu_background", "1", VF_DUMPTODISK, "1 = the mod's menu picture behind the menus, 0 = the game's own");
	coop_heat_style    = pConsole->CreateVariable("coop_heat_style", "1", VF_DUMPTODISK, "Heat goggles for split views: 1 = the game's heat shaders on people, 0 = outlines");
	coop_fov_fix       = pConsole->CreateVariable("coop_fov_fix", "1", VF_DUMPTODISK, "1 = native picture in split views (no stretching), 0 = old behaviour");
	coop_fov_max       = pConsole->CreateVariable("coop_fov_max", "105", VF_DUMPTODISK, "Widest horizontal view angle, in degrees, for views wider than the screen");
	coop_hud           = pConsole->CreateVariable("coop_hud", "1", VF_DUMPTODISK, "1 = game HUD in every view, 0 = simple HUD for players 2-4");
	coop_revive        = pConsole->CreateVariable("coop_revive", "1", VF_DUMPTODISK, "Downed/revive: 0 = off, 1 = on (player 1 too, so the game only ends when everyone is down)");
	coop_down_ragdoll  = pConsole->CreateVariable("coop_down_ragdoll", "1", VF_DUMPTODISK, "Downed players fall like a body (1) or lie prone (0)");
	coop_revive_time   = pConsole->CreateVariable("coop_revive_time", "4", VF_DUMPTODISK, "Seconds holding USE to revive");
	coop_revive_protect = pConsole->CreateVariable("coop_revive_protect", "2.5", VF_DUMPTODISK, "Seconds a revived player takes no damage (0 = off)");
	coop_bleedout_time = pConsole->CreateVariable("coop_bleedout_time", "25", VF_DUMPTODISK, "Seconds before a downed player dies");
	coop_tracker       = pConsole->CreateVariable("coop_tracker", "1", VF_DUMPTODISK, "1: write coop_tracker.log (players' state, damage, use, vehicles; for development)");
	coop_seat_edge     = pConsole->CreateVariable("coop_seat_edge", "0.15", VF_DUMPTODISK, "Boat riders: metres in from the boat's side");
	coop_seat_height       = pConsole->CreateVariable("coop_seat_height", "-0.15", VF_DUMPTODISK, "Boat riders: metres above the driver's seat height (negative = lower)");
	coop_seat_back     = pConsole->CreateVariable("coop_seat_back", "0.85", VF_DUMPTODISK, "Boat riders: metres behind the driver for seats 2 and 3");
	coop_seat[0]       = pConsole->CreateVariable("coop_seat1", "", 0, "Boat rider seat 1 (player 2): \"x y z\" in the boat's space, empty = automatic");
	coop_seat[1]       = pConsole->CreateVariable("coop_seat2", "", 0, "Boat rider seat 2 (player 3): \"x y z\" in the boat's space, empty = automatic");
	coop_seat[2]       = pConsole->CreateVariable("coop_seat3", "", 0, "Boat rider seat 3 (player 4): \"x y z\" in the boat's space, empty = automatic");
	pConsole->CreateVariable("coop_settings_version", "0", VF_DUMPTODISK, "co-op settings version (new defaults are applied once when it is older than the mod)");
	coop_view_first    = pConsole->CreateVariable("coop_view_first", "0", 0, "Test: the split view drawn first (0 = player 1's, 1 = player 2's...)");
	coop_view_lights   = pConsole->CreateVariable("coop_view_lights", "1", VF_DUMPTODISK, "1: every split view gets the dynamic lights near it (0 = only those player 1's view sees, darker rooms for players 2-4)");
	pConsole->CreateVariable("coop_online_ip", "", VF_DUMPTODISK, "ONLINE CO-OP screen: the host's address typed last");
	pConsole->CreateVariable("coop_online_menu", "0", 0, "Test: 1 opens the ONLINE CO-OP screen");
	coop_count         = pConsole->CreateVariable("coop_count", "2", VF_DUMPTODISK, "players chosen on the co-op screen last time (2-4)");
	coop_warp          = pConsole->CreateVariable("coop_warp", "", 0, "Test: everyone goes to \"x y z\", to an entity's name, or to \"class:ClassName[:n]\" (the n-th of that class); cleared after");
	coop_warp_player   = pConsole->CreateVariable("coop_warp_player", "", 0, "Test: \"N target\" (target as coop_warp): only player N goes there; a vehicle: its driver's door; cleared after");
	coop_event         = pConsole->CreateVariable("coop_event", "", 0, "Test: \"EntityName EventName\": runs that entity's Event_EventName as player 1 (fires a level trigger to skip ahead); cleared after");
	coop_why           = pConsole->CreateVariable("coop_why", "", 0, "Test: any text: why each player can or cannot get into the vehicles within 6 m, in coop_tracker.log; cleared after");
	coop_find          = pConsole->CreateVariable("coop_find", "", 0, "Test: lists entities whose name or class contains this text (with positions) in coop_tracker.log; cleared after");
	coop_god           = pConsole->CreateVariable("coop_god", "0", 0, "Test: 1 = co-op players take no damage (a level's own mission-failed kill still works)");
	coop_split_unfocused = pConsole->CreateVariable("coop_split_unfocused", "0", VF_DUMPTODISK, "1 = keep drawing the split views while the game window is not in front (0: one full view then, safer on alt-tab)");
	pConsole->CreateVariable("coop_fakepad", "0", 0, "Tester: 1 = read the controllers from a stand-in for XInput (Simulate steps and coop_fakepads.txt) instead of the DLL");
	pConsole->CreateVariable("coop_tag_debug", "0", 0, "Tester: 1 = magenta cross on the nearest enemy while the binoculars are up (checks the tag maths), logs the camera");
	coop_markers       = pConsole->CreateVariable("coop_markers", "1", VF_DUMPTODISK, "Teammate markers in each view: name, distance, DOWN with the way to them (0 = only who is down)");
	coop_test_cheats   = pConsole->CreateVariable("coop_test_cheats", "0", VF_DUMPTODISK, "Test: 1 = god mode, infinite ammo and 10x damage for co-op players (co-op game page, or F6 in a game)");
	coop_test_ammo     = pConsole->CreateVariable("coop_test_ammo", "0", 0, "Test: 1 = co-op players' clips and spare ammo stay full");
	coop_test_damage   = pConsole->CreateVariable("coop_test_damage", "1", 0, "Test: co-op players' hits on enemies do this many times the damage (10 = ten times)");
	coop_friendly_fire = pConsole->CreateVariable("coop_friendly_fire", "1", VF_DUMPTODISK, "1 (default): co-op players' bullets and grenades hurt each other (vehicle explosions always do)");
	coop_hit_fix       = pConsole->CreateVariable("coop_hit_fix", "1", VF_DUMPTODISK, "1: an enemy bullet that the damage rules drop for players 2-4 still hurts them");
	coop_drop_hold     = pConsole->CreateVariable("coop_drop_hold", "0.6", VF_DUMPTODISK, "Seconds holding the pad's weapon button (Y / Triangle) to drop the weapon");
	coop_prone_hold    = pConsole->CreateVariable("coop_prone_hold", "0.35", VF_DUMPTODISK, "Seconds holding the pad's crouch button (B / Circle) to lie down");
	coop_enemy_health  = pConsole->CreateVariable("coop_enemy_health", "0", VF_DUMPTODISK, "Co-op difficulty: 0 = 100%, 1 = 150%, 2 = 200% enemy health for 2 players, +25% per extra player");
	pConsole->CreateVariable("coop_menu_outline", "1", VF_DUMPTODISK, "1: dark outline on menu text over the mod's background");
	coop_death_restart = pConsole->CreateVariable("coop_death_restart", "1", VF_DUMPTODISK, "1: when a player dies (not revived in time) everyone restarts from the last checkpoint; 0 (BLED-OUT RESPAWN: ON): they come back next to a teammate after coop_respawn_time seconds");
	coop_respawn_time  = pConsole->CreateVariable("coop_respawn_time", "60", VF_DUMPTODISK, "With coop_death_restart 0: seconds after bleeding out before a player comes back next to a teammate");
	coop_text_size     = pConsole->CreateVariable("coop_text_size", "0", VF_DUMPTODISK, "Co-op texts in the views (messages, revive, teammate markers): 0 = normal, 1 = large");
	coop_share_health  = pConsole->CreateVariable("coop_share_health", "0", VF_DUMPTODISK, "1: a health pack heals every teammate who is up too (0 = only who takes it)");
	coop_share_ammo    = pConsole->CreateVariable("coop_share_ammo", "1", VF_DUMPTODISK, "1: ammo and grenades a player picks up go to every teammate too (0 = only to who picks them up)");
	coop_stats         = pConsole->CreateVariable("coop_stats", "1", VF_DUMPTODISK, "1: kills, revives and downs of the last level are shown at the start of the next one");
	coop_level         = pConsole->CreateVariable("coop_level", "", VF_DUMPTODISK, "Last level started from the co-op screen");
	coop_borderless    = pConsole->CreateVariable("coop_borderless", "1", VF_DUMPTODISK, "Windowed mode (r_Fullscreen 0) becomes a borderless window covering the whole monitor");
	coop_light_scissor = pConsole->CreateVariable("coop_light_scissor", "1", VF_DUMPTODISK, "1 = splitscreen turns off the renderer's scissor (r_Scissor): it clips lamp light to the top-left view's rectangle in every view");
	coop_light_feed    = pConsole->CreateVariable("coop_light_feed", "0", 0, "1 = splitscreen: each view gets its own lights (0, as the engine does it = every lamp of the level at once, for tests: in big levels there can be no place left for the sun)");
	coop_keep_seen     = pConsole->CreateVariable("coop_keep_seen", "1", 0, "1 = splitscreen: lamps and characters seen in any view stay lit and animated (0 = the engine's count, for tests: player 1's rooms can flicker)");
	coop_smooth_anim   = pConsole->CreateVariable("coop_smooth_anim", "1", 0, "1 = splitscreen: people seen in any view move in every picture (0 = the engine's way, for tests: whoever player 1's camera does not see moves about 4 times a second)");
	coop_near_draw     = pConsole->CreateVariable("coop_near_draw", "3", 0, "splitscreen: what is near a player stays in their view while another player looks there from far away: 1 = their own gun and arms, 2 = people, vehicles and things, 3 = both, 0 = as before (for tests)");
	coop_body_room     = pConsole->CreateVariable("coop_body_room", "1", 0, "1 = splitscreen: a teammate's body is drawn and lit in the room it stands in (0 = as before, for tests: in the room of whoever looks)");
	coop_pad_steer     = pConsole->CreateVariable("coop_pad_steer", "1", 0, "1 = on a controller vehicles steer as far as the stick is pushed (0 = all or nothing, as with the keys)");
	coop_ground_lock   = pConsole->CreateVariable("coop_ground_lock", "1", 0, "1 = splitscreen: ground close to one player and far from another keeps its sharp texture (0 = the engine changes it back and forth between the views; what is kept stays kept until the level is loaded again)");
	coop_flicker_log   = pConsole->CreateVariable("coop_flicker_log", "1", 0, "1 = splitscreen: people and lights that drop out of a view for a few pictures are written to coop_tracker.log (lines \"flicker:\")");
	coop_light_vis     = pConsole->CreateVariable("coop_light_vis", "1", VF_DUMPTODISK, "1 = splitscreen turns off the engine's exact light visibility test (e_dynamic_light_exact_vis_test), which drops lights not seen in player 1's view");
	coop_split_effects = pConsole->CreateVariable("coop_split_effects", "0", VF_DUMPTODISK, "1 = keep motion blur, glare, heat haze and image enhance in splitscreen (they leave ghost images)");
	coop_layout        = pConsole->CreateVariable("coop_layout", "0", VF_DUMPTODISK, "2 players: 0 = top/bottom, 1 = side by side");
	// One-shot commands, read and reset every frame.
	pConsole->CreateVariable("coop_join", "-1", 0, "Add player N (2-4) on their saved controller");
	pConsole->CreateVariable("coop_leave", "-1", 0, "Remove player N (2-4)");
	pConsole->CreateVariable("coop_status", "0", 0, "Set to 1 to print the co-op players to the console");
	pConsole->CreateVariable("coop_pad_sim", "", 0, "Test: \"N BUTTON[+BUTTON] SECONDS[; more steps; WAIT SECONDS] [#tag]\" holds buttons (A B X Y LB RB LT RT L3 R3 UP DOWN LEFT RIGHT START BACK) on player N's pad, no controller needed. The #tag only makes a repeated line count as new");
	pConsole->CreateVariable("coop_look", "", 0, "Test: \"N [NAME | class:C | enemy]\" turns player N's view toward that entity (default: nearest enemy); only the view turns");
	pConsole->CreateVariable("coop_ctl_open", "0", 0, "Test: N (1-4) opens the co-op screen on the CONTROLS page for player N (give a new #tag value to repeat, e.g. \"2 #2\")");
	pConsole->CreateVariable("coop_menu", "0", 0, "Set to 1 to open the players & inputs screen (same as F2)");
	// Which controller each player uses, set on the players & inputs screen.
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		char szName[32], szValue[8];
		_snprintf(szName, sizeof(szName), "coop_pad_p%d", i + 1);
		_snprintf(szValue, sizeof(szValue), "%d", i + 1);
		coop_pad[i] = pConsole->CreateVariable(szName, szValue, VF_DUMPTODISK, "Controller (1-4) used by this player, 0 = none (player 1: keyboard and mouse only)");
		_snprintf(szName, sizeof(szName), "coop_p%d_look", i + 1);
		coop_look[i] = pConsole->CreateVariable(szName, coop_look_speed->GetString(), VF_DUMPTODISK, "This player's right stick turn speed, degrees per second");
		_snprintf(szName, sizeof(szName), "coop_p%d_invert", i + 1);
		coop_invert[i] = pConsole->CreateVariable(szName, coop_invert_y->GetString(), VF_DUMPTODISK, "This player's inverted look: 1 = stick up looks down");
		_snprintf(szName, sizeof(szName), "coop_p%d_rumble", i + 1);
		coop_rumble[i] = pConsole->CreateVariable(szName, "1", VF_DUMPTODISK, "Rumble on this player's controller");
		{
			unsigned int nDef[COOP_ACT_COUNT];
			char szDef[160];
			CoopDefaultBinds(nDef);
			CoopFormatBinds(nDef, szDef, sizeof(szDef));
			_snprintf(szName, sizeof(szName), "coop_p%d_binds", i + 1);
			coop_binds[i] = pConsole->CreateVariable(szName, szDef, VF_DUMPTODISK, "This player's pad buttons, one hex number per action (set on the controls page of players settings)");
			_snprintf(szName, sizeof(szName), "coop_p%d_padtype", i + 1);
			coop_padtype[i] = pConsole->CreateVariable(szName, "-1", VF_DUMPTODISK, "Controller picture on the controls page: -1 = by the connected pads (Sony / Nintendo, else Xbox), 0 Xbox, 1 PlayStation, 2 Switch");
		}
		_snprintf(szName, sizeof(szName), "coop_p%d_profile", i + 1);
		coop_profile[i] = pConsole->CreateVariable(szName, "", VF_DUMPTODISK, "Name of this player's profile (coop_profiles.cfg), empty = none; a new name makes a new profile");
		_snprintf(szName, sizeof(szName), "coop_p%d_model", i + 1);
		coop_model[i] = pConsole->CreateVariable(szName, CoopDefaultSkin(i), VF_DUMPTODISK, "This player's character model (skin) in co-op games");
	}
	g_pCoopShaderKeep = pConsole->CreateVariable("coop_shader_keep", "1", 0, "1 = what the game's shader compiler makes is kept in Shaders/Cache/Coop, so that it runs only once for each shader (0 = at every start, as the original game)");
	CoopShaderKeepStart();
	pConsole->CreateVariable("coop_early_skins", "1", VF_DUMPTODISK, "1 = the characters on the co-op screen are loaded when the game starts, so the screen opens without a wait (0 = when it is opened)");
	pConsole->CreateVariable("coop_model_times", "0", 0, "Tester: 1 = the next opening of the co-op screen loads every skin once and writes how long each takes");
	pConsole->CreateVariable("coop_fast_save", "1", 0, "1 = co-op checkpoints are written without packing them (shorter standstill, bigger files), 0 = as the original game does");
	pConsole->CreateVariable("coop_window", "", 0, "Test: \"x y\": with r_Fullscreen 0 a normal window with its corner there (two copies of the game on one screen)");
	CoopNetInit(m_pGame);
	coop_difficulty  = pConsole->CreateVariable("coop_difficulty", "1", VF_DUMPTODISK, "Co-op games' difficulty, as the campaign: 0 easy, 1 medium, 2 challenging, 3 veteran, 4 realistic");
	coop_autobalance = pConsole->CreateVariable("coop_autobalance", "0", VF_DUMPTODISK, "Co-op games' AI auto-balance (ai_autobalance), 0/1");
	LoadCoopSettings();
	LoadPadAssignment();

	if (m_input.Init())
		CryLogAlways("[Coop] XInput ready");
	else
		m_pGame->GetSystem()->GetILog()->LogWarning("[Coop] XInput not found, controllers are not available");
}

//////////////////////////////////////////////////////////////////////
// The co-op screen's choices (players, controllers, skins, level, difficulty
// ...) in coop_settings.cfg next to the game, written whenever they are saved
// there. The game writes its own settings only when it quits normally, so a
// game that was closed or crashed forgot them (2 players, first level).
//////////////////////////////////////////////////////////////////////
static const string s_szSettingsName = CoopFileName("coop_settings", ".cfg");   // (a second copy of the game has its own)
static const char *s_szSettingsFile = s_szSettingsName.c_str();
static time_t s_tSettingsWritten = 0;   // the file's time when last read or written here

static time_t CoopSettingsFileTime()
{
	struct _stat st;
	if (_stat(s_szSettingsFile, &st) != 0)
		return 0;
	return st.st_mtime;
}

// Someone edited coop_settings.cfg while the game runs (seat tuning without the
// console): read it again. Checked once a second.
void CCoopManager::CheckSettingsFile()
{
	static float s_fNext = 0;
	float fNow = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
	if (fNow < s_fNext && s_fNext - fNow < 2.0f)
		return;
	s_fNext = fNow + 1.0f;
	time_t t = CoopSettingsFileTime();
	static bool s_bReadAfterStart = false;
	if (!s_bReadAfterStart)
	{
		s_bReadAfterStart = true;
		// first check after start: read the file now (the game's own settings
		// were read after ours and may hold older values)
		LoadCoopSettings();
		if (GetPlayerCount() <= 1)
			LoadPadAssignment();
		return;
	}
	if (t && t != s_tSettingsWritten)
	{
		CoopTrack("coop_settings.cfg was changed: read again");
		LoadCoopSettings();
	}
}

static void CoopSettingNames(std::vector<string> &names)
{
	static const char *s_fixed[] = { "coop_settings_version", "coop_online_ip", "coop_count", "coop_level", "coop_difficulty", "coop_autobalance", "coop_layout",
		"coop_enemy_health", "coop_death_restart", "coop_respawn_time", "coop_revive_time", "coop_revive_protect", "coop_bleedout_time", "coop_text_size", "coop_share_ammo", "coop_share_health", "coop_stats", "coop_markers", "coop_dropin", "coop_p1_pad", "coop_friendly_fire", "coop_view_lights", "coop_view_first", "coop_light_vis", "coop_light_scissor", "coop_god", "coop_split_unfocused", "coop_test_cheats", "coop_test_ammo", "coop_test_damage", "coop_drop_hold", "coop_seat_edge", "coop_seat_height", "coop_seat_back", "coop_seat1", "coop_seat2", "coop_seat3", "coop_chat_key", "coop_chat_pos", "coop_chat_opacity", "coop_chat_autohide", 0 };
	for (int i = 0; s_fixed[i]; i++)
		names.push_back(s_fixed[i]);
	for (int i = 1; i <= COOP_MAX_PLAYERS; i++)
	{
		char sz[32];
		_snprintf(sz, sizeof(sz), "coop_pad_p%d", i);  names.push_back(sz);
		_snprintf(sz, sizeof(sz), "coop_p%d_look", i);   names.push_back(sz);
		_snprintf(sz, sizeof(sz), "coop_p%d_invert", i); names.push_back(sz);
		_snprintf(sz, sizeof(sz), "coop_p%d_rumble", i); names.push_back(sz);
		_snprintf(sz, sizeof(sz), "coop_p%d_model", i);  names.push_back(sz);
		_snprintf(sz, sizeof(sz), "coop_p%d_binds", i);   names.push_back(sz);
		_snprintf(sz, sizeof(sz), "coop_p%d_padtype", i); names.push_back(sz);
		_snprintf(sz, sizeof(sz), "coop_p%d_profile", i); names.push_back(sz);
	}
}

// The file is made to be edited by hand: a number that is missing, no number or
// far off (a revive time of 0, a look speed of "fast") becomes one that works.
static const char *CoopCheckedValue(const char *szName, const char *szVal, char *szOut, int nOut)
{
	struct SLimit { const char *szName; float fMin, fMax; const char *szDefault; };
	static const SLimit s_limits[] = {
		{ "coop_count", 1, 4, "2" }, { "coop_difficulty", 0, 4, "1" }, { "coop_autobalance", 0, 1, "0" }, { "coop_layout", 0, 1, "0" },
		{ "coop_enemy_health", 0, 2, "0" }, { "coop_death_restart", 0, 1, "1" }, { "coop_respawn_time", 1, 300, "60" },
		{ "coop_revive_time", 0.5f, 30, "4" }, { "coop_bleedout_time", 0, 600, "25" }, { "coop_revive_protect", 0, 10, "2.5" }, { "coop_text_size", 0, 1, "0" },
		{ "coop_share_ammo", 0, 1, "1" }, { "coop_share_health", 0, 1, "0" }, { "coop_stats", 0, 1, "1" },
		{ "coop_markers", 0, 1, "1" }, { "coop_dropin", 0, 1, "1" }, { "coop_p1_pad", 0, 1, "1" }, { "coop_friendly_fire", 0, 1, "1" },
		{ "coop_view_lights", 0, 1, "1" }, { "coop_view_first", 0, 3, "0" }, { "coop_light_vis", 0, 1, "1" }, { "coop_light_scissor", 0, 1, "1" },
		{ "coop_split_unfocused", 0, 1, "0" }, { "coop_drop_hold", 0.2f, 3, "0.6" }, { "coop_chat_pos", 0, 3, "0" }, { "coop_chat_opacity", 20, 100, "70" }, { "coop_chat_autohide", 0, 1, "1" },
		{ "coop_seat_edge", -3, 3, "0.15" }, { "coop_seat_height", -3, 3, "-0.15" }, { "coop_seat_back", -3, 5, "0.85" },
		{ "coop_p1_look", 40, 400, "160" }, { "coop_p2_look", 40, 400, "160" }, { "coop_p3_look", 40, 400, "160" }, { "coop_p4_look", 40, 400, "160" },
		{ "coop_pad_p1", 0, 4, "1" }, { "coop_pad_p2", 0, 4, "2" }, { "coop_pad_p3", 0, 4, "3" }, { "coop_pad_p4", 0, 4, "4" },
		{ 0, 0, 0, 0 } };
	for (int i = 0; s_limits[i].szName; i++)
	{
		const SLimit &l = s_limits[i];
		if (stricmp(l.szName, szName) != 0)
			continue;
		char *pEnd = 0;
		double f = strtod(szVal, &pEnd);
		if (pEnd == szVal || !(f > -1e9 && f < 1e9))
			_snprintf(szOut, nOut, "%s", l.szDefault);
		else if (f < l.fMin || f > l.fMax)
			_snprintf(szOut, nOut, "%g", f < l.fMin ? l.fMin : l.fMax);
		else
			return szVal;
		szOut[nOut - 1] = 0;
		CoopTrack("settings file: %s=%s does not work, %s is used", szName, szVal, szOut);
		return szOut;
	}
	return szVal;
}

// Lines "cvar.NAME=VALUE" in coop_settings.cfg set any console variable (also
// cheat-protected ones: the file is the player's, the console needs devmode):
// for tests on a PC whose console does not run commands. Kept when the file
// is written again.
static std::vector<string> s_passLines;

void CCoopManager::SaveCoopSettings()
{
	IConsole *pConsole = m_pGame->GetSystem()->GetIConsole();
	// The file was edited since the game last read or wrote it (the co-op screen
	// was open, which does not read it): its test switches are kept, not
	// written over with the old values (build 125: coop_god etc. "did nothing").
	time_t tNow = CoopSettingsFileTime();
	if (tNow && tNow != s_tSettingsWritten)
	{
		FILE *fr = fopen(s_szSettingsFile, "rt");
		if (fr)
		{
			static const char *s_keep[] = { "coop_god", "coop_test_cheats", "coop_test_ammo", "coop_test_damage", "coop_split_unfocused", 0 };
			char szL[256];
			while (fgets(szL, sizeof(szL), fr))
			{
				char *pEq = strchr(szL, '=');
				if (!pEq)
					continue;
				*pEq = 0;
				char *pName = szL;
				if (strncmp(pName, "cvar.", 5) == 0)
					pName += 5;
				for (size_t e = strlen(pName); e && (pName[e - 1] == ' ' || pName[e - 1] == '\t'); e--)
					pName[e - 1] = 0;
				char *pVal = pEq + 1;
				while (*pVal == ' ' || *pVal == '\t') pVal++;
				for (size_t e = strlen(pVal); e && (pVal[e - 1] == '\n' || pVal[e - 1] == '\r' || pVal[e - 1] == ' '); e--)
					pVal[e - 1] = 0;
				for (int k = 0; s_keep[k]; k++)
					if (stricmp(pName, s_keep[k]) == 0)
					{
						ICVar *pK = pConsole->GetCVar(s_keep[k]);
						if (pK)
							pK->Set(pVal);
						CoopTrack("settings file edited while the co-op screen was open: %s=%s kept", s_keep[k], pVal);
					}
			}
			fclose(fr);
		}
	}
	// (into a second file first: a crash or a full disk must not cost everybody their settings)
	string szNew = string(s_szSettingsFile) + ".new";
	FILE *f = fopen(szNew.c_str(), "wt");
	bool bNew = f != 0;
	if (!f)
		f = fopen(s_szSettingsFile, "wt");
	if (!f)
	{
		CoopTrack("error: the co-op settings cannot be written");
		return;
	}
	fprintf(f, "-- Far Cry splitscreen co-op settings (written by the game)\n");
	std::vector<string> names;
	CoopSettingNames(names);
	for (size_t i = 0; i < names.size(); i++)
	{
		ICVar *pVar = pConsole->GetCVar(names[i].c_str());
		if (pVar && pVar->GetString())
			fprintf(f, "%s=%s\n", names[i].c_str(), pVar->GetString());
	}
	for (size_t i = 0; i < s_passLines.size(); i++)
		fprintf(f, "%s\n", s_passLines[i].c_str());
	bool bOk = !ferror(f);
	bOk = fclose(f) == 0 && bOk;
	if (bNew && bOk && !MoveFileExA(szNew.c_str(), s_szSettingsFile, MOVEFILE_REPLACE_EXISTING))
	{
		bOk = CopyFileA(szNew.c_str(), s_szSettingsFile, FALSE) != 0;      // (an editor has it open)
		DeleteFileA(szNew.c_str());
	}
	if (!bOk)
	{
		CoopTrack("error: the co-op settings could not be saved (%d)", (int)GetLastError());
		return;
	}
	s_tSettingsWritten = CoopSettingsFileTime();
	CoopTrack("co-op settings saved: %d players, level '%s'", coop_count ? coop_count->GetIVal() : 0, coop_level ? coop_level->GetString() : "");
}

// Settings saved by an older version keep their old values, so a changed
// default would never reach players who already played. Each version that
// changes a default puts it here once.
void CCoopManager::UpgradeCoopSettings()
{
	IConsole *pConsole = m_pGame->GetSystem()->GetIConsole();
	ICVar *pVer = pConsole->GetCVar("coop_settings_version");
	int nOld = pVer ? pVer->GetIVal() : 64;
	if (nOld >= 64)
		return;
	// v0.54: friendly fire is on by default (an option on the co-op game
	// page), boat riders sit 15 cm lower.
	if (nOld < 54)
	{
		if (coop_friendly_fire) coop_friendly_fire->Set(1);
		if (coop_seat_height) coop_seat_height->Set(-0.15f);
	}
	// v0.55: the back seats further back.
	if (nOld < 55 && coop_seat_back)
		coop_seat_back->Set(0.85f);
	// v1.64: back after bleeding out takes a minute, it was 8 s (another time set by hand stays).
	if (coop_respawn_time && coop_respawn_time->GetFVal() == 8.0f)
		coop_respawn_time->Set(60);
	pVer->Set(64);
	CoopTrack("co-op settings from version %d: new defaults applied", nOld);
	SaveCoopSettings();
}

// coop_warp / coop_find lines already run (level, load and value), and
// whether this read of the file had them (a removed line forgets its value).
static string s_szLastWarp, s_szLastFind, s_szLastWhy, s_szLastWarpP, s_szLastSim, s_szLastCtl, s_szLastLook;
// "cvar." lines other than the one-shot tools: the value before the file set
// it, put back when the line is removed (ai_ignoreplayer stayed 1).
static std::vector<string> s_testDone, s_testSeen;   // test lines already run / present in this read of the file
std::vector<string> g_coopEvents;       // coop_event lines of one read of the file, run one per frame
static std::vector<string> s_fileCmds;   // "name=value" lines read from coop_settings.cfg, queued on the next frame
static std::map<string, string> s_cvarOrig;
static std::vector<string> s_cvarSeen;
static bool s_bWarpLine = false, s_bFindLine = false, s_bWhyLine = false, s_bWarpPLine = false, s_bSimLine = false, s_bCtlLine = false, s_bLookLine = false;

void CCoopManager::LoadCoopSettings()
{
	IConsole *pConsole = m_pGame->GetSystem()->GetIConsole();
	s_tSettingsWritten = CoopSettingsFileTime();
	if (!s_tSettingsWritten)
		s_tSettingsWritten = 1;
	FILE *f = fopen(s_szSettingsFile, "rt");
	if (!f)
	{
		UpgradeCoopSettings();
		return;
	}
	std::vector<string> names;
	CoopSettingNames(names);
	std::vector<std::pair<string, string> > late;
	char szLine[512];
	int nRead = 0;
	s_passLines.clear();
	s_bWarpLine = s_bFindLine = s_bWhyLine = s_bWarpPLine = s_bSimLine = s_bCtlLine = s_bLookLine = false;
	s_cvarSeen.clear();
	s_testSeen.clear();
	while (fgets(szLine, sizeof(szLine), f))
	{
		char *pEq = strchr(szLine, '=');
		if (!pEq || szLine[0] == '-')
			continue;
		*pEq = 0;
		char *pVal = pEq + 1;
		size_t n = strlen(pVal);
		while (n && (pVal[n - 1] == '\n' || pVal[n - 1] == '\r' || pVal[n - 1] == ' ' || pVal[n - 1] == '\t'))
			pVal[--n] = 0;   // (a trailing space made "Buggy1 " find nothing)
		while (*pVal == ' ' || *pVal == '\t')
			pVal++;
		for (size_t e = strlen(szLine); e && (szLine[e - 1] == ' ' || szLine[e - 1] == '\t'); e--)
			szLine[e - 1] = 0;
		if (strncmp(szLine, "cvar.", 5) == 0 && szLine[5])
		{
			ICVar *pAny = pConsole->GetCVar(szLine + 5);
			// Test steps (coop_pad_sim / coop_ctl_open / coop_look): every line runs once, however
			// many such lines the file holds; a line that is taken out of the file can be added again.
			if (stricmp(szLine + 5, "coop_pad_sim") == 0 || stricmp(szLine + 5, "coop_ctl_open") == 0 || stricmp(szLine + 5, "coop_look") == 0 || stricmp(szLine + 5, "coop_selftest") == 0)
			{
				string szTKey = string(szLine + 5) + "|" + pVal;
				s_testSeen.push_back(szTKey);
				s_passLines.push_back(string(szLine) + "=" + pVal);
				if (std::find(s_testDone.begin(), s_testDone.end(), szTKey) == s_testDone.end())
				{
					s_testDone.push_back(szTKey);
					s_fileCmds.push_back(string(szLine + 5) + "=" + pVal);
					CoopTrack("settings file: test line %s = %s queued", szLine + 5, pVal);
				}
				continue;
			}
			// A level event runs once per line, also across level changes (a forced level
			// end left in the file ended every level after it); the line taken out and put
			// back, or with another " #tag", runs again.
			if (stricmp(szLine + 5, "coop_event") == 0)
			{
				string szEKey = string("coop_event|") + pVal;
				s_testSeen.push_back(szEKey);
				s_passLines.push_back(string(szLine) + "=" + pVal);
				if (std::find(s_testDone.begin(), s_testDone.end(), szEKey) == s_testDone.end())
				{
					s_testDone.push_back(szEKey);
					g_coopEvents.push_back(pVal);
					CoopTrack("settings file: coop_event = %s (once)", pVal);
				}
				continue;
			}
			// One-shot tester tools run again only when their line changes
			// (the file is read again whenever it is saved).
			string *pLast = 0;
			if (stricmp(szLine + 5, "coop_warp") == 0) { pLast = &s_szLastWarp; s_bWarpLine = true; }
			else if (stricmp(szLine + 5, "coop_find") == 0) { pLast = &s_szLastFind; s_bFindLine = true; }
			else if (stricmp(szLine + 5, "coop_why") == 0) { pLast = &s_szLastWhy; s_bWhyLine = true; }
			else if (stricmp(szLine + 5, "coop_warp_player") == 0) { pLast = &s_szLastWarpP; s_bWarpPLine = true; }
			else if (stricmp(szLine + 5, "coop_pad_sim") == 0) { pLast = &s_szLastSim; s_bSimLine = true; }
			else if (stricmp(szLine + 5, "coop_ctl_open") == 0) { pLast = &s_szLastCtl; s_bCtlLine = true; }
			else if (stricmp(szLine + 5, "coop_look") == 0) { pLast = &s_szLastLook; s_bLookLine = true; }
			// (the same line counts again in another level or game)
			char szCount[32];
			_snprintf(szCount, sizeof(szCount), "|%d|%d|", m_nLevelCounter, m_nSpawnGen);
			string szKey = string(m_pGame->GetLevelName() ? m_pGame->GetLevelName() : "") + szCount + pVal;
			// Test steps run once per line, whatever happens to the level (the controls page
			// opened again in the middle of a game when an old line counted as new).
			if (pLast == &s_szLastSim || pLast == &s_szLastCtl || pLast == &s_szLastLook)
				szKey = pVal;
			if (pLast && *pLast == szKey)
			{
				s_passLines.push_back(string(szLine) + "=" + pVal);
				continue;
			}
			if (pLast)
				*pLast = szKey;
			if (pAny && !pLast)
			{
				string szName = szLine + 5;
				s_cvarSeen.push_back(szName);
				if (s_cvarOrig.find(szName) == s_cvarOrig.end())
					s_cvarOrig[szName] = pAny->GetString() ? pAny->GetString() : "";
			}
			if (pLast == &s_szLastSim || pLast == &s_szLastCtl || pLast == &s_szLastLook)
			{
				// Queued, not set: several lines saved together all run, in order.
				s_fileCmds.push_back(string(szLine + 5) + "=" + pVal);
				CoopTrack("settings file: test line %s = %s queued", szLine + 5, pVal);
				s_passLines.push_back(string(szLine) + "=" + pVal);
				continue;
			}
			if (pAny)
			{
				pAny->ForceSet(pVal);
				if (!pLast && std::find(names.begin(), names.end(), string(szLine + 5)) != names.end())
					late.push_back(std::make_pair(string(szLine + 5), string(pVal)));
			}
			CoopTrack("settings file: %s = %s%s", szLine + 5, pVal, pAny ? "" : " (no such variable)");
			s_passLines.push_back(string(szLine) + "=" + pVal);
			continue;
		}
		bool bKnown = false;
		for (size_t i = 0; i < names.size() && !bKnown; i++)
			bKnown = names[i] == szLine;
		ICVar *pVar = bKnown ? pConsole->GetCVar(szLine) : 0;
		if (pVar)
		{
			char szGood[32];
			pVar->Set((char *)CoopCheckedValue(szLine, pVal, szGood, sizeof(szGood)));
			nRead++;
		}
		else if (strstr(szLine, "coop_"))
			CoopTrack("settings file: line '%s' not used (tester lines start with cvar., e.g. cvar.coop_warp_player=3 Boat7)", szLine);
	}
	fclose(f);
	// "cvar.coop_friendly_fire=1" goes before the plain "coop_friendly_fire=0" of the same
	// file, wherever the lines are.
	for (size_t i = 0; i < late.size(); i++)
	{
		ICVar *pLate = pConsole->GetCVar(late[i].first.c_str());
		if (pLate)
			pLate->ForceSet(late[i].second.c_str());
	}
	for (std::map<string, string>::iterator it = s_cvarOrig.begin(); it != s_cvarOrig.end(); )
	{
		bool bSeen = false;
		for (size_t k = 0; k < s_cvarSeen.size() && !bSeen; k++)
			bSeen = stricmp(s_cvarSeen[k].c_str(), it->first.c_str()) == 0;
		if (bSeen)
		{
			++it;
			continue;
		}
		ICVar *pBack = pConsole->GetCVar(it->first.c_str());
		if (pBack)
			pBack->ForceSet(it->second.c_str());
		CoopTrack("settings file: the %s line is gone: back to %s", it->first.c_str(), it->second.c_str());
		s_cvarOrig.erase(it++);
	}
	for (int t = (int)s_testDone.size() - 1; t >= 0; t--)
		if (std::find(s_testSeen.begin(), s_testSeen.end(), s_testDone[t]) == s_testSeen.end())
			s_testDone.erase(s_testDone.begin() + t);
	if (!s_bWarpLine) s_szLastWarp = "";
	if (!s_bFindLine) s_szLastFind = "";
	if (!s_bWhyLine) s_szLastWhy = "";
	if (!s_bWarpPLine) s_szLastWarpP = "";
	if (!s_bSimLine) s_szLastSim = "";
	if (!s_bCtlLine) s_szLastCtl = "";
	if (!s_bLookLine) s_szLastLook = "";
	CoopNetHostVars();
	CryLogAlways("[Coop] %d co-op settings read from %s", nRead, s_szSettingsFile);
	UpgradeCoopSettings();
	CoopTrack("%d co-op settings read from %s (seat edge %s, height %s, back %s)", nRead, s_szSettingsFile,
		coop_seat_edge ? coop_seat_edge->GetString() : "-", coop_seat_height ? coop_seat_height->GetString() : "-", coop_seat_back ? coop_seat_back->GetString() : "-");
}

void CCoopManager::ShutDown()
{
	ReleaseSkinModels();
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		m_players[i].bActive = false;
}

float CCoopManager::CoopTextScale() const
{
	return coop_text_size && coop_text_size->GetIVal() ? 1.35f : 1.0f;
}

// A co-op text in one player's view: fX, fY = pixels from the view's corner
// (top of the line; its middle with bCentre), fSize in 800x600 units of the
// whole screen. The renderer's own Draw2dLabel has a fixed size in pixels
// (tiny at 2560x1440) and does not centre in the retail game. A text wider
// than the view is made smaller.
void CCoopManager::CoopLabel(const SCoopRect &rc, float fX, float fY, float fSize, const float *pColor, bool bCentre, const char *szFormat, ...)
{
	char szText[256];
	va_list args;
	va_start(args, szFormat);
	_vsnprintf(szText, sizeof(szText), szFormat, args);
	va_end(args);
	szText[sizeof(szText) - 1] = 0;
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	float W = (float)pRenderer->GetWidth(), H = (float)pRenderer->GetHeight();
	if (W < 1 || H < 1 || !szText[0])
		return;
	fSize *= CoopTextScale();
	float fWide = MenuTextWidth(szText, fSize) * W / 800.0f;
	float fRoom = bCentre ? rc.w * 0.96f : rc.w * 0.98f - fX;
	if (fWide > fRoom && fRoom > 0)
		fSize *= fRoom / fWide;
	pRenderer->Set2DMode(1, (int)W, (int)H);
	MenuText((rc.x + fX) * 800.0f / W, (rc.y + fY) * 600.0f / H, 0, fSize, szText, fSize, pColor[0], pColor[1], pColor[2], pColor[3], bCentre ? 1 : 0);
	pRenderer->Set2DMode(0, 0, 0);
}

// Degrees into -180..180. (A value that is no number or far out, from a broken
// physics state, must not keep a loop going for ever.)
float CoopAngle180(float f)
{
	if (!(f > -1e6f && f < 1e6f))
		return 0;
	f = fmodf(f, 360.0f);
	if (f > 180.0f) f -= 360.0f;
	if (f < -180.0f) f += 360.0f;
	return f;
}

float CCoopManager::Now() const
{
	return m_pGame->GetSystem()->GetITimer()->GetCurrTime();
}

IEntity *CCoopManager::GetEntity(EntityId id) const
{
	if (id == INVALID_WID)
		return 0;
	IEntity *pEnt = m_pGame->GetSystem()->GetIEntitySystem()->GetEntity(id);
	if (pEnt && pEnt->IsGarbage())
		return 0;
	return pEnt;
}

CPlayer *CCoopManager::GetPlayer(EntityId id) const
{
	IEntity *pEnt = GetEntity(id);
	if (!pEnt || !pEnt->GetContainer())
		return 0;
	CPlayer *pPlayer = 0;
	pEnt->GetContainer()->QueryContainerInterface(CIT_IPLAYER, (void **)&pPlayer);
	return pPlayer;
}

EntityId CCoopManager::GetP1Id() const
{
	if (!m_pGame->m_pClient)
		return INVALID_WID;
	// While another player is the active one for a moment, player 1 is the one
	// that was active before the swap.
	if (m_bLocalSwapped)
		return m_idRealP1;
	return m_pGame->m_pClient->m_wPlayerID;
}

bool CCoopManager::IsLocalPlayer(EntityId id) const
{
	if (id == INVALID_WID)
		return false;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive && m_players[i].id == id && !(m_bGuest && m_players[i].bRemote))   // (a guest's teammates on other PCs are not played here)
			return true;
	return false;
}

int CCoopManager::GetSlotOfEntity(EntityId id) const
{
	if (id == INVALID_WID)
		return -1;
	if (id == m_players[0].id)
		return 0;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive && m_players[i].id == id)
			return i;
	return -1;
}

int CCoopManager::GetPlayerCount() const
{
	int n = 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive)
			n++;
	return n;
}

//////////////////////////////////////////////////////////////////////
// Joining and leaving.
//////////////////////////////////////////////////////////////////////
bool CCoopManager::IsCoopOn() const
{
	return coop_enable->GetIVal() && m_bCoopSession;
}

bool CCoopManager::CanSpawnNow()
{
	return IsCoopOn() && InGameNow();
}

bool CCoopManager::InGameNow()
{
	if (!m_pGame->m_pClient || (!CoopNetClient() && (m_pGame->IsMultiplayer() || !m_pGame->m_pServer)))
		return false;
	// (with players on other PCs the game goes on behind the host's menu)
	if ((m_pGame->m_bMenuOverlay && CoopNetRemoteCount() == 0) || m_pGame->IsLoadingLevelFromFile())
		return false;
	if (m_pGame->m_pClient->m_CameraParams && m_pGame->m_pClient->m_CameraParams->nCameraId)
		return false;   // cutscene
	CPlayer *pP1 = GetPlayer(GetP1Id());
	if (!pP1)
		return false;
	return true;
}

// Controller per player, saved in coop_pad_p1..p4. A controller is used by one player at most.
void CCoopManager::LoadPadAssignment()
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		int nPad = coop_pad[i] ? coop_pad[i]->GetIVal() - 1 : i;
		if (nPad < 0 || nPad >= COOP_MAX_PADS)
			nPad = -1;
		for (int j = 0; j < i; j++)
			if (m_players[j].nPad == nPad)
				nPad = -1;
		m_players[i].nPad = nPad;
	}
}

void CCoopManager::SavePadAssignment()
{
	if (m_bGuest)
		return;                  // (the numbers are the host's there)
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (coop_pad[i])
			coop_pad[i]->Set(m_players[i].nPad + 1);
}

int CCoopManager::GetSlotOfPad(int nPad, bool bActiveOnly) const
{
	if (nPad < 0)
		return -1;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].nPad == nPad && (!bActiveOnly || m_players[i].bActive))
			return i;
	return -1;
}

void CCoopManager::Join(int nSlot, int nPad)
{
	if (m_bGuest)
		return;
	if (nSlot < 1 || nSlot >= COOP_MAX_PLAYERS)
		return;
	SCoopPlayer &p = m_players[nSlot];
	if (p.bActive)
		return;
	if (nPad < 0 && !p.bRemote)
		nPad = p.nPad;
	if (nPad < 0 && !p.bRemote && nSlot < COOP_MAX_PADS && GetSlotOfPad(nSlot, true) < 0)
		nPad = nSlot;   // no saved controller (coop_join N): pad N when it is free
	if (nPad >= 0)
	{
		// Take the controller away from whoever had it saved but is not playing.
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (i != nSlot && m_players[i].nPad == nPad)
				m_players[i].nPad = -1;
	}
	p.bActive = true;
	p.bLeftPlace = p.bJoinWaits = false;
	p.nPad = nPad;
	p.id = INVALID_WID;   // spawned by CheckPlayers()
	p.fJoinTime = Now();
	p.bDowned = false; p.bBledOut = false;
	p.fReviveProgress = 0;
	p.fBackHeld = 0;
	_snprintf(m_szNotice, sizeof(m_szNotice), "%s joined", PlayerName(nSlot).c_str());
	m_fNoticeTime = Now(); m_nNoticeSlot = -1;
	CryLogAlways("[Coop] player %d joined on controller %d", nSlot + 1, nPad + 1);
}

void CCoopManager::Leave(int nSlot)
{
	if (m_bGuest)
	{
		if (CoopNetCouchOf(nSlot))
		{
			CoopNetCouchLeave(nSlot);
			m_input.SetRumble(m_players[nSlot].nPad, 0, 0);
			m_players[nSlot].nPad = -1;
			m_players[nSlot].bRemote = true;     // (till the host has taken them out)
			m_players[nSlot].fBackHeld = 0;
			m_fNoticeTime = Now(); m_nNoticeSlot = -1;
		}
		return;
	}
	if (nSlot < 1 || nSlot >= COOP_MAX_PLAYERS || !m_players[nSlot].bActive)
		return;
	SCoopPlayer &p = m_players[nSlot];
	const string szWho = PlayerName(nSlot);      // (not known any more below)
	CPlayer *pMe = GetPlayer(p.id);
	// Down and out by the controller, in again with START: that must not be a free
	// revive. (The rest of the wait after bleeding out, else 20 s.)
	if (p.nPad >= 0 && p.nPad < COOP_MAX_PADS && p.bDowned && InGameNow())
	{
		float fWait = 20.0f;
		if (p.bBledOut && p.bWaitsBack)
			fWait = CLAMP(coop_respawn_time->GetFVal() - (Now() - p.fDownedTime), 1.0f, 300.0f);
		m_fJoinFrom[p.nPad] = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime() + fWait;
	}
	if (p.bRemote)
		CoopNetRosterLeft(nSlot);
	// Off the gun and out of the seat first, so both are free for the others.
	if (pMe && pMe->GetEntity() && !pMe->GetEntity()->IsGarbage())
	{
		LeaveMountedGun(nSlot, pMe, "left the game");
		if (pMe->m_pVehicle)
		{
			char szOut[96];
			_snprintf(szOut, sizeof(szOut), "if (Coop_LeaveVehicle) then Coop_LeaveVehicle(%d); end", (int)p.id);
			RunScript(szOut);
		}
	}
	RemovePlayerEntity(nSlot);
	m_fPadLost[nSlot] = 0;
	p.fBackHeld = 0;
	p.bActive = false;
	p.bLeftPlace = !p.bRemote;
	if (p.bRemote)
	{
		p.bRemote = false;
		CoopNetForget(nSlot);
	}
	m_input.SetRumble(m_players[nSlot].nPad, 0, 0);
	_snprintf(m_szNotice, sizeof(m_szNotice), "%s left", szWho.c_str());
	m_fNoticeTime = Now(); m_nNoticeSlot = -1;
	CryLogAlways("[Coop] player %d left", nSlot + 1);
}

void CCoopManager::DumpStatus()
{
	ILog *pLog = m_pGame->GetSystem()->GetILog();
	pLog->LogToConsole("[Coop] enabled=%d players=%d xinput=%d hook=%d", coop_enable->GetIVal(), GetPlayerCount(), m_input.IsAvailable() ? 1 : 0, m_bHookInstalled ? 1 : 0);
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &p = m_players[i];
		CPlayer *pPlayer = GetPlayer(i == 0 ? GetP1Id() : p.id);
		pLog->LogToConsole("  P%d active=%d entity=%d pad=%d connected=%d health=%d downed=%d",
			i + 1, p.bActive ? 1 : 0, (int)(i == 0 ? GetP1Id() : p.id), p.nPad + 1,
			(p.nPad >= 0 && m_input.GetPad(p.nPad).connected) ? 1 : 0,
			pPlayer ? pPlayer->m_stats.health : -1, p.bDowned ? 1 : 0);
	}
}

void CCoopManager::RemovePlayerEntity(int nSlot)
{
	SCoopPlayer &p = m_players[nSlot];
	if (p.id != INVALID_WID && GetEntity(p.id) && m_pGame->m_pServer)
		m_pGame->m_pServer->m_pISystem->RemoveEntity(p.id);
	p.id = INVALID_WID;
	p.bDowned = false; p.bBledOut = false;
	// (nothing of the old body for the next one)
	p.bRagdoll = p.bSlideStopped = p.bFalls = p.bFarOff = false;
	p.fReviveProgress = 0;
	p.nReviver = p.nHelperNear = -1;
	p.fStandUntil = p.fWeaponRefreshAt = p.fWeaponCheckAt = p.fProtectUntil = 0;
	p.nLastWeapon = p.nFootWeapon = p.nRideWeapon = -1;
	p.idRide = 0;
}

IEntity *CCoopManager::SpawnPlayerEntity(int nSlot, IEntity *pNear, bool *pBroughtBack)
{
	if (pBroughtBack)
		*pBroughtBack = false;
	if (!pNear || !m_pGame->m_pServer)
		return 0;
	m_nSpawnGen++;
	KeepSeated(nSlot, 0);
	// level start triggers stay player 1's for the first 3 s (CoopLevel.lua Coop_MakeEnter)
	RunScript("if (type(_time) == \"number\") then g_CoopTrigGrace = _time + 3; end");

	char szName[32];
	_snprintf(szName, sizeof(szName), "CoopPlayer%d", nSlot + 1);

	// A checkpoint or saved game can bring the body back: use it.
	IEntity *pOld = m_pGame->m_pServer->m_pISystem->GetEntity(szName);
	if (pOld && !pOld->IsGarbage())
	{
		CPlayer *pOldPlayer = 0;
		if (pOld->GetContainer())
			pOld->GetContainer()->QueryContainerInterface(CIT_IPLAYER, (void **)&pOldPlayer);
		// (Not one saved while riding in a vehicle: still held there, it could not walk.)
		if (pOldPlayer && pOldPlayer->IsAlive() && !pOld->IsBound())
		{
			CoopTrack("P%d body brought back by the load (entity %d), health %d, own weapons kept", nSlot + 1, (int)pOld->GetId(), pOldPlayer->m_stats.health);
			if (pBroughtBack)
				*pBroughtBack = true;
			return pOld;
		}
		// (the new body takes the same seat again: a partner saved at the wheel came back as a
		// passenger, with nobody driving)
		if (pOldPlayer && pOldPlayer->IsAlive() && pOldPlayer->m_pVehicle)
		{
			char szCode[96];
			_snprintf(szCode, sizeof(szCode), "if (Coop_NoteSeat) then Coop_NoteSeat(%d); end", (int)pOld->GetId());
			RunScript(szCode);
		}
		if (pOldPlayer && pOldPlayer->IsAlive())
			KeepSeated(nSlot, pOldPlayer);
		m_pGame->m_pServer->m_pISystem->RemoveEntity(pOld->GetId(), true);
	}

	// Next to the teammate: to the side and a little behind, by slot.
	Vec3 vAng = pNear->GetAngles();
	float fYaw = DEG2RAD(vAng.z);
	// (a yaw of 0 looks along -y: see ConvertToRadAngles)
	Vec3 vFwd(cry_sinf(fYaw), -cry_cosf(fYaw), 0);
	Vec3 vRight(vFwd.y, -vFwd.x, 0);
	static const float s_side[COOP_MAX_PLAYERS] = { 0.0f, 1.2f, -1.2f, 0.0f };
	static const float s_back[COOP_MAX_PLAYERS] = { 0.0f, -0.6f, -0.6f, -1.6f };
	Vec3 vPos = pNear->GetPos() + vRight * s_side[nSlot] + vFwd * s_back[nSlot];
	vPos.z += 0.3f;

	CEntityDesc ed;
	ed.ClassId   = pNear->GetClassId();
	ed.className = pNear->GetEntityClassName();
	ed.name      = szName;
	ed.pos       = vPos;
	ed.angles    = Vec3(0, 0, vAng.z);
	const char *szModel = GetSessionPlayerModel(nSlot);
	if (szModel)
		ed.sModel = szModel;   // this player's skin

	IEntity *pEnt = m_pGame->m_pServer->m_pISystem->SpawnEntity(ed);
	if (!pEnt)
	{
		m_pGame->GetSystem()->GetILog()->LogWarning("[Coop] could not spawn player %d", nSlot + 1);
		return 0;
	}
	CryLogAlways("[Coop] spawned player %d (entity %d)", nSlot + 1, pEnt->GetId());
	// A free place near the teammate (walls, water, beams): their own side first.
	// In a line beside the teammate: player 2 on the right, 3 on the left,
	// 4 further right (nobody in the teammate's view, nobody looking at a back).
	static const float s_deg[COOP_MAX_PLAYERS] = { 90.0f, 90.0f, -90.0f, 90.0f };
	static const float s_dist[COOP_MAX_PLAYERS] = { 1.3f, 1.3f, 1.3f, 2.5f };
	Vec3 vFree;
	int nSpot = -1;
	// Level starts with a fixed place per player (scenery without collision
	// around player 1, see s_badZones).
	// (turn: degrees added to the teammate's facing, + = to the left)
	struct SStartSpots { const char *szLevel; float x, y, r; float p[3][3]; float turn[3]; };
	static const SStartSpots s_starts[] = {
		// Volcano: pillar rows around player 1; open floor 7 m ahead (b111)
		// Two pillars 3 m ahead leave a gap from y 1417.6 to 1421.8: everyone within
		// it, the outer two turned to the door (b146: half their view was pillar).
		// Second line: player 1 is on the open floor already.
		{ "volcano", 714.5f, 1420.0f, 3.0f, { { 707.6f, 1419.5f, 51.1f }, { 707.6f, 1421.35f, 51.1f }, { 707.6f, 1418.65f, 51.1f } }, { -4.0f, 19.0f, -15.0f } },
		{ "volcano", 707.6f, 1420.4f, 1.0f, { { 707.6f, 1419.5f, 51.1f }, { 707.6f, 1421.35f, 51.1f }, { 707.6f, 1418.65f, 51.1f } }, { -4.0f, 19.0f, -15.0f } },
		// Pier start on the cliff: 807.6 1129.3 (P3's old place) is at the edge
		// and they fell after a load (b130); the two clean places seen there and
		// the middle between them, behind player 1.
		// Archive start: P4's own place 2.5 m right had a pillar across half the
		// view (b142, no collision); b143: the left side past P3 has a wall, so P4
		// stands behind player 1, clear of the pillar (x 646).
		// River: start in a 3 m tunnel, x 282.1 is its left wall with no
		// collision (b149: P4 at 280.9 looked into the wall); P2/P3 behind player 1,
		// P4 beside them (b150: 283.4 419.7 had a wall 1.05 m from the camera)
		{ "river", 283.4f, 422.0f, 1.5f, { { 282.6f, 420.9f, 66.4f }, { 284.2f, 420.9f, 66.4f }, { 284.85f, 422.0f, 66.4f } }, { 0, 0, 0 } },
		// P2 and P3 have a red banner 1.6 m ahead at the outer edge of their view (b145):
		// turned to the middle a little, to the door, and 0.3 m ahead of player 1 (b251: a thin
		// strip was left at both edges of their views, more turning only swaps the sides).
		{ "archive", 644.25f, 1034.0f, 1.5f, { { 643.95f, 1032.70f, 131.2f }, { 643.95f, 1035.30f, 131.2f }, { 645.40f, 1033.25f, 131.2f } }, { -17.0f, 17.0f, 0.0f } },
		// (v2.20: P2 at 806.86 1129.91 slid off that edge under fire, so nearer to player 1)
		{ "pier", 805.2f, 1131.3f, 1.5f, { { 806.45f, 1130.45f, 128.79f }, { 803.11f, 1128.87f, 128.98f }, { 804.99f, 1129.39f, 129.2f } }, { 0, 0, 0 } },
		{ 0, 0, 0, 0, { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } }, { 0, 0, 0 } }
	};
	{
		char szLow[64] = "";
		const char *szLevel = m_pGame->GetLevelName();
		for (int c = 0; szLevel && szLevel[c] && c < 63; c++) { szLow[c] = (char)tolower((unsigned char)szLevel[c]); szLow[c + 1] = 0; }
		Vec3 vP = pNear->GetPos();
		for (int k = 0; s_starts[k].szLevel && nSlot >= 1 && nSlot <= 3; k++)
			if (strstr(szLow, s_starts[k].szLevel) && fabsf(vP.x - s_starts[k].x) < s_starts[k].r && fabsf(vP.y - s_starts[k].y) < s_starts[k].r)
			{
				const float *q = s_starts[k].p[nSlot - 1];
				// Somebody stands there already (a teammate who walked, an NPC): another place.
				Vec3 vQ(q[0], q[1], q[2]);
				float fFloor = 0;
				if (FloorUnder(vQ + Vec3(0, 0, 1.0f), 4.0f, pEnt, fFloor))
					vQ.z = fFloor;
				if (PlaceTaken(vQ, pEnt, 0.6f))
				{
					CoopTrack("P%d: the level's start place is taken, looking for another one", nSlot + 1);
					break;
				}
				vFree = vQ + Vec3(0, 0, 0.1f);
				nSpot = 900;
				pEnt->SetAngles(Vec3(0, 0, vAng.z + s_starts[k].turn[nSlot - 1]));
				// Volcano: player 1 joins the others on the open floor (b145: the
				// group stood 7 m apart, player 1 among the pillars)
				IEntity *pP1e = GetEntity(GetP1Id());
				// (only at the start of the level: nobody in the game is moved by somebody joining)
				if (nSlot == 1 && Now() < 30.0f && pP1e && strcmp(s_starts[k].szLevel, "volcano") == 0 && (pP1e->GetPos() - Vec3(714.5f, 1420.0f, pP1e->GetPos().z)).GetLength() < 1.5f)
				{
					pP1e->SetPos(Vec3(707.6f, 1420.4f, 51.2f));
					CoopTrack("Volcano start: player 1 moved to the open floor with the others (707.6 1420.4)");
				}
			}
	}
	if (nSpot < 0)
		nSpot = FindFreeSpot(pNear, pEnt, s_deg[nSlot], s_dist[nSlot], vFree);
	const char *szInVehicle = 0;
	// Nowhere free beside them: beside another teammate on foot, before anybody gets pushed.
	IEntity *pBeside = 0;
	int nNear = GetSlotOfEntity(pNear->GetId());
	CPlayer *pNearPl = nNear >= 0 ? GetPlayer(pNear->GetId()) : 0;
	for (int j = 0; j < COOP_MAX_PLAYERS && nSpot < 0 && pNearPl && !pNearPl->m_pVehicle; j++)
	{
		CPlayer *pj = j != nSlot && j != nNear && m_players[j].bActive && !m_players[j].bDowned ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
		if (!pj || !pj->IsAlive() || pj->m_pVehicle || pj->m_stats.onLadder)
			continue;
		nSpot = FindFreeSpot(pj->GetEntity(), pEnt, 90.0f, 1.4f, vFree);
		if (nSpot >= 0)
			pBeside = pj->GetEntity();
	}
	if (nSpot >= 0)
		pEnt->SetPos(vFree);
	else
	{
		pEnt->SetPos(pNear->GetPos() + Vec3(0, 0, 0.1f));   // nowhere free: on the teammate, the bodies push apart
		// a start in a vehicle (the start boat): no room around player 1 is
		// expected, they ride with them a moment later
		IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
		IEntityItPtr pIt = pES->GetEntityIterator();   // (never 0 in a game)
		IEntity *pV;
		while ((pV = pIt->Next()) != 0 && !szInVehicle)
		{
			CVehicle *pVeh = 0;
			if (!pV->IsGarbage() && pV->GetContainer() && pV->GetContainer()->QueryContainerInterface(CIT_IVEHICLE, (void **)&pVeh) && pVeh
				&& (pV->GetPos() - pNear->GetPos()).Length() < 4.0f)
				szInVehicle = pV->GetName();
		}
	}
	m_players[nSlot].vSpawnPos = pEnt->GetPos();
	// (at a level start the world needs a moment; joining later: at once, not a jump 1.5 s after it)
	m_players[nSlot].fSpawnCheck = Now() + (Now() > 15.0f ? 0.05f : 1.5f);
	if (nSpot >= 0 && !SpotSafe(vFree - Vec3(0, 0, 0.1f), pNear, pEnt))
		CoopTrack("P%d: no place clear of an edge or a slope, the best one was taken", nSlot + 1);
	if (pBeside)
		pNear = pBeside;
	CoopTrack("P%d spawned (entity %d) next to %s (at %.2f %.2f %.2f facing %.0f), %s at %.2f %.2f %.2f", nSlot + 1, (int)pEnt->GetId(), pNear->GetName(),
		pNear->GetPos().x, pNear->GetPos().y, pNear->GetPos().z, pNear->GetAngles().z,
		nSpot < 0 ? (szInVehicle ? "at the teammate's vehicle (a start in a vehicle: they ride)" : "no free place found, on the teammate") : nSpot == 900 ? "the level's start place" : (nSpot == 0 ? "own place free" : (nSpot >= 100 ? "moved to a tight place" : "moved to a free place")),
		pEnt->GetPos().x, pEnt->GetPos().y, pEnt->GetPos().z);
	return pEnt;
}

// Same weapons as the teammate, with the current weapon's ammo.
// Whoever drives a buggy or stands at a mounted gun has that gun in a weapon slot.
// It is not theirs to copy or to take along.
bool CCoopManager::IsHandWeapon(int nWeapon) const
{
	static const char *s_fixed[] = { "VehicleMountedMG", "VehicleMountedRocketMG", "VehicleMountedRocket", "VehicleMountedAutoMG",
		"MG", "Mortar", "MutantMG", "MutantShotgun", "COVERRL", 0 };
	if (nWeapon <= 0)
		return false;
	for (int i = 0; s_fixed[i]; i++)
		if (m_pGame->GetWeaponSystemEx()->GetWeaponClassIDByName(s_fixed[i]) == nWeapon)
			return false;
	return true;
}

int CCoopManager::OwnWeapon(int nSlot, CPlayer *pPlayer)
{
	const SCoopPlayer &p = m_players[nSlot];
	int nWant[5] = { pPlayer->GetSelectedWeaponId(), p.idRide ? p.nRideWeapon : -1, pPlayer->m_pVehicle || pPlayer->m_stats.onLadder ? pPlayer->m_PrevWeaponID : -1, p.nFootWeapon, p.nLastWeapon };
	int nFirst = -1;
	for (int n = 0; n < 5; n++)
		for (int k = 0; k < PLAYER_MAX_WEAPONS; k++)
		{
			int w = pPlayer->m_vWeaponSlots[k];
			if (!IsHandWeapon(w))
				continue;
			if (w == nWant[n])
				return w;
			if (nFirst < 0)
				nFirst = w;
		}
	return nFirst;
}

string CCoopManager::SavedWeapons()
{
	string sz;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *pP = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		char szNum[16];
		_snprintf(szNum, sizeof(szNum), "%d ", pP ? OwnWeapon(i, pP) : -1);
		sz += szNum;
	}
	return sz;
}

void CCoopManager::SavedWeapons(const char *sz)
{
	int n[4] = { -1, -1, -1, -1 };
	if (sz)
		sscanf(sz, "%d %d %d %d", &n[0], &n[1], &n[2], &n[3]);
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		m_nSavedWeapon[i] = i < 4 ? n[i] : -1;
}

int CCoopManager::CountHandWeapons(CPlayer *pP) const
{
	int n = 0;
	for (int i = 0; pP && i < PLAYER_MAX_WEAPONS; i++)
		if (IsHandWeapon(pP->m_vWeaponSlots[i]))
			n++;
	return n;
}

// A vehicle's gun still carried on foot (also from a save made up to v1.54) goes.
void CCoopManager::DropVehicleGuns()
{
	static int s_nSeen[COOP_MAX_PLAYERS];
	static DWORD s_dwAt = 0;
	if (GetTickCount() - s_dwAt < 500)
		return;
	s_dwAt = GetTickCount();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *pP = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		int nGun = 0;
		if (pP && pP->IsAlive() && !m_players[i].bDowned && !m_players[i].idRide && !pP->m_pVehicle && !pP->m_pMountedWeapon)
			for (int k = 0; k < PLAYER_MAX_WEAPONS && !nGun; k++)
				if (pP->m_vWeaponSlots[k] && !IsHandWeapon(pP->m_vWeaponSlots[k]))
					nGun = pP->m_vWeaponSlots[k];
		// (a second: getting in and out takes a moment)
		s_nSeen[i] = nGun ? s_nSeen[i] + 1 : 0;
		if (s_nSeen[i] < 3)
			continue;
		s_nSeen[i] = 0;
		pP->MakeWeaponAvailable(nGun, false);
		if (i > 0)
			m_players[i].fWeaponRefreshAt = Now() + 0.2f;
		CoopTrack("P%d carried a vehicle's gun (weapon %d) on foot: taken away, %d weapon(s) left, in hand %d", i + 1, nGun, CountHandWeapons(pP), pP->GetSelectedWeaponId());
	}
}

void CCoopManager::CopyLoadout(CPlayer *pFrom, CPlayer *pTo)
{
	if (!pFrom || !pTo)
		return;
	int nFrom = CountHandWeapons(pFrom);
	if (nFrom > 0)
	{
		// The level's own start weapons go first: with the copies on top a player
		// carried 7 (b186), and the game takes no pickup and no swap past 4.
		pTo->DeselectWeapon();
		pTo->RemoveAllWeapons();
		for (int i = 0; i < PLAYER_MAX_WEAPONS; i++)
			pTo->m_vWeaponSlots[i] = 0;
	}
	for (int i = 0; i < PLAYER_MAX_WEAPONS; i++)
		if (IsHandWeapon(pFrom->m_vWeaponSlots[i]))
			pTo->MakeWeaponAvailable(pFrom->m_vWeaponSlots[i], true);
	int nWeapon = pFrom->GetSelectedWeaponId();
	if (IsHandWeapon(nWeapon))
	{
		pTo->SelectWeapon(nWeapon);
		pTo->m_stats.ammo = pFrom->m_stats.ammo;
		pTo->m_stats.ammo_in_clip = pFrom->m_stats.ammo_in_clip;
	}
	else
		pTo->SelectFirstWeapon();
	// (armor they picked up themselves stays)
	if (pTo->m_stats.armor < pFrom->m_stats.armor)
		pTo->m_stats.armor = pFrom->m_stats.armor;
}

// The map's corner, 0 0: where a body is that has not been put anywhere yet.
static bool CoopNowhere(IEntity *pE)
{
	return !pE || (fabsf(pE->GetPos().x) < 1.0f && fabsf(pE->GetPos().y) < 1.0f);
}

// Spawns missing players, respawns dead ones and follows P1's entity.
void CCoopManager::CheckPlayers()
{
	if (m_bGuest)
		return;
	DropVehicleGuns();
	EntityId idP1 = GetP1Id();
	if (idP1 != m_players[0].id)
	{
		m_players[0].id = idP1;
		m_players[0].bDowned = false; m_players[0].bBledOut = false;
		m_players[0].idRide = 0;     // (a new body)
		m_players[0].fJoinTime = Now();
		m_players[0].fWeaponRefreshAt = m_players[0].fWeaponCheckAt = m_players[0].fProtectUntil = 0;
		m_players[0].bRagdoll = m_players[0].bSlideStopped = m_players[0].bFalls = m_players[0].bFarOff = false;
	}
	// Everyone down or dead: back to the last checkpoint for everyone. Player 1
	// dead for real (not down) also restarts: the single-player game cannot go on
	// without them.
	// (Whatever coop_death_restart says: with nobody up there is nobody to come
	// back to. Also with one player left who is down: the others left the game.)
	if ((GetPlayerCount() > 1 || m_players[0].bDowned) && m_fRestartAt <= 0 && InGameNow())
	{
		int nUp = 0, nKnown = 0;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			if (!m_players[i].bActive)
				continue;
			CPlayer *pi = GetPlayer(i == 0 ? idP1 : m_players[i].id);
			if (!pi)
				continue;
			nKnown++;
			if (pi->IsAlive() && !m_players[i].bDowned)
				nUp++;
		}
		CPlayer *pP1 = GetPlayer(idP1);
		if (nKnown > 0 && nUp == 0)
			RestartAfterDeath(-1);
		else if (pP1 && !pP1->IsAlive() && !m_players[0].bDowned)
			RestartAfterDeath(0);
	}
	if (m_fRestartAt > 0 || !CanSpawnNow())
		return;

	// A player who arrives in a new level with no weapons while a teammate has
	// some (the first gun was picked up by a partner on Training, so player 1
	// started Carrier unarmed): the teammate's weapons, once a few seconds in.
	{
		static int s_nArmLevel = -1;
		static float s_fArmAt = 0;
		float fReal = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
		if (s_nArmLevel != m_nLevelCounter)
		{
			s_nArmLevel = m_nLevelCounter;
			s_fArmAt = fReal + 4.0f;
		}
		if (s_fArmAt > 0 && fReal >= s_fArmAt && GetPlayerCount() > 1)
		{
			s_fArmAt = 0;
			CPlayer *pBest = 0;
			int nBest = 0;
			for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			{
				CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? idP1 : m_players[i].id) : 0;
				int n = CountHandWeapons(pi);
				if (n > nBest)
				{
					nBest = n;
					pBest = pi;
				}
			}
			// Everyone unarmed (Dam start, captured): keep watching until one of
			// them picks up a gun, then the others get a copy (b145: one M3 at
			// the start, the next guns 125 m away).
			if (!pBest)
			{
				s_fArmAt = fReal + 1.0f;
				static int s_nLogged = -1;
				if (s_nLogged != m_nLevelCounter)
				{
					s_nLogged = m_nLevelCounter;
					CoopTrack("level start: nobody has a weapon, the first gun picked up is shared with the others");
				}
			}
			for (int i = 0; i < COOP_MAX_PLAYERS && pBest; i++)
			{
				CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? idP1 : m_players[i].id) : 0;
				if (!pi || pi == pBest || !pi->IsAlive() || m_players[i].bDowned || pi->m_pVehicle || m_players[i].idRide)
					continue;
				if (CountHandWeapons(pi) == 0)
				{
					CopyLoadout(pBest, pi);
					if (i > 0)
						m_players[i].fWeaponRefreshAt = Now() + 0.2f;   // taken out as them
					CoopTrack("P%d started the level with no weapons: given a teammate's (%d weapons), now weapon %d", i + 1, nBest, pi->GetSelectedWeaponId());
				}
			}
		}
	}

	float fNow = Now();
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		if (!p.bActive)
		{
			// Left, and a checkpoint from before that was loaded: their saved body stood
			// there with nobody in it.
			char szLeft[32];
			_snprintf(szLeft, sizeof(szLeft), "CoopPlayer%d", i + 1);
			IEntity *pLeft = m_pGame->m_pServer ? m_pGame->m_pServer->m_pISystem->GetEntity(szLeft) : 0;
			if (pLeft && !pLeft->IsGarbage())
			{
				CoopTrack("P%d is not in the game: the body from the save (entity %d) goes", i + 1, (int)pLeft->GetId());
				m_pGame->m_pServer->m_pISystem->RemoveEntity(pLeft->GetId());
			}
			continue;
		}

		// After a level change the old id can belong to something else.
		IEntity *pCur = GetEntity(p.id);
		char szName[32];
		_snprintf(szName, sizeof(szName), "CoopPlayer%d", i + 1);
		if (pCur && stricmp(pCur->GetName(), szName) != 0)
			p.id = INVALID_WID;

		CPlayer *pPlayer = GetPlayer(p.id);
		if (pPlayer && !pPlayer->IsAlive() && !p.bDowned && coop_death_restart->GetIVal())
		{
			// Dead for real (revive off, or something the revive does not catch): as
			// after bleeding out. Before, they lay there until everyone was down.
			CoopTrack("P%d is dead, not down: back to the last checkpoint", i + 1);
			RestartAfterDeath(i);
			return;
		}
		if (pPlayer && !pPlayer->IsAlive() && !p.bDowned)
		{
			// Dead: come back next to a living teammate after a while.
			if (p.fDownedTime == 0)
				p.fDownedTime = fNow;
			if (fNow - p.fDownedTime < coop_respawn_time->GetFVal())
				continue;
			RemovePlayerEntity(i);
			pPlayer = 0;
		}
		// Left at the map's corner (b219, Boat start: P4 at 0 0 0): to the team.
		if (pPlayer && !p.idRide && !p.bDowned && !pPlayer->m_pVehicle && CoopNowhere(pPlayer->GetEntity()))
		{
			for (int j = 0; j < COOP_MAX_PLAYERS; j++)
			{
				CPlayer *pj = (j != i && m_players[j].bActive) ? GetPlayer(j == 0 ? idP1 : m_players[j].id) : 0;
				if (!pj || !pj->IsAlive() || CoopNowhere(pj->GetEntity()))
					continue;
				Vec3 v = pj->GetEntity()->GetPos() + Vec3(0, 0, 0.1f);
				PlaceNextTo(pPlayer, pj->GetEntity(), v);
				pPlayer->GetEntity()->SetPos(v);
				p.fAutoRideUntil = fNow + 8.0f;
				CoopTrack("P%d was at 0 0 (never placed): put next to P%d at %.1f %.1f %.1f", i + 1, j + 1, v.x, v.y, v.z);
				break;
			}
		}
		if (pPlayer)
			continue;

		if (p.bRemote && !CoopNetRosterMaySpawn(i))
			continue;
		// Find a living teammate to spawn next to (P1 first).
		IEntity *pNear = 0;
		CPlayer *pNearPlayer = 0;
		// (who joins in the middle of a level; at its start everybody goes to player 1)
		bool bLate = fNow - m_players[0].fJoinTime > 10.0f && p.fJoinTime > m_players[0].fJoinTime + 5.0f;
		for (int nTry = 0; nTry < 2 * COOP_MAX_PLAYERS && !pNear; nTry++)
		{
			int j = nTry % COOP_MAX_PLAYERS;
			EntityId idj = (j == 0) ? idP1 : m_players[j].id;
			CPlayer *pj = (j == i) ? 0 : GetPlayer(idj);
			// (first round: not next to somebody on a glider, high up in the air)
			if (nTry < COOP_MAX_PLAYERS && bLate && pj && pj->m_pVehicle && pj->m_pVehicle->GetEntity() &&
				stricmp(pj->m_pVehicle->GetEntity()->GetEntityClassName(), "Paraglider") == 0)
				continue;
			if (pj && pj->IsAlive() && !m_players[j].bDowned)
			{
				// (not yet put on their start place: a moment later)
				if (CoopNowhere(GetEntity(idj)))
				{
					static float s_fSaid = -10.0f;
					if (fNow > s_fSaid + 2.0f || fNow < s_fSaid)
					{
						s_fSaid = fNow;
						CoopTrack("P%d spawn: P%d has no place in the level yet, not next to them", i + 1, j + 1);
					}
					if (j == 0)
						break;       // player 1 decides where the team starts
					continue;
				}
				pNear = GetEntity(idj);
				pNearPlayer = pj;
			}
		}
		if (!pNear)
			continue;

		if (m_nSavedWeapon[i] >= 0)
			p.nFootWeapon = p.nLastWeapon = m_nSavedWeapon[i];
		m_nSavedWeapon[i] = -1;
		bool bBroughtBack = false;
		IEntity *pEnt = SpawnPlayerEntity(i, pNear, &bBroughtBack);
		if (!pEnt)
			continue;
		p.id = pEnt->GetId();
		p.fDownedTime = 0;
		p.bDowned = false; p.bBledOut = false;
		p.fReviveProgress = 0;
		p.bSprint = p.bAiming = false;
		p.nZoomEvent = -1;
		p.fZoom = 1.0f;
		p.bBinoc = p.bHeat = false;
		p.szSwapLabel = "";
		p.szNearLabel = "";
		p.cmd.Reset();
		// Looking where they stand facing (the teammate's way), not world north:
		// their look comes from their own command's angles, which a reset zeroes.
		p.cmd.SetDeltaAngles(Vec3(0, 0, pEnt->GetAngles().z));
		p.idRide = 0;
		p.fRideCheckAt = 0;
		p.nRideWeapon = -1;
		p.fAutoRideUntil = Now() + 8.0f;   // into player 1's vehicle, if they start in one
		p.fBHeld = -1;
		p.fLadderOff = 0; p.fLadderJump = 0;
		p.fSteer = 1; p.fSteerAt = 0;
		p.bBProne = false;
		p.fWeaponHeld = -1;
		p.bWeaponDropped = false;
		CPlayer *pNew = GetPlayer(p.id);
		if (pNew)
		{
			pNew->m_bFirstPerson = true;
			// A body brought back by a checkpoint has its own saved weapons and ammo.
			// In a new level: their own weapons from the one before.
			bool bCarried = !bBroughtBack && LoadCarried(i, pNew);
			if (p.bRemote && CoopNetRosterGive(i, bBroughtBack, bCarried))
				;   // (from another PC, back again: what they had)
			else if (bCarried)
				;
			else if (!bBroughtBack && GiveSeated(i, pNew))
				;   // (saved in a vehicle: a new body with what the old one had)
			else if (!bBroughtBack || (pNew->GetSelectedWeaponId() < 0 && pNew->m_vWeaponSlots[0] == 0))
				CopyLoadout(pNearPlayer, pNew);
		}
		// (saved with the hands empty, riding along: what they have is taken out below)
		if (bBroughtBack && pNew && pNew->GetSelectedWeaponId() < 0 && CountHandWeapons(pNew) > 0)
		{
			bool bHas = false;
			for (int k = 0; k < PLAYER_MAX_WEAPONS; k++)
				bHas = bHas || (p.nLastWeapon > 0 && pNew->m_vWeaponSlots[k] == p.nLastWeapon);
			for (int k = PLAYER_MAX_WEAPONS - 1; k >= 0 && !bHas; k--)
				if (IsHandWeapon(pNew->m_vWeaponSlots[k]))
					p.nLastWeapon = pNew->m_vWeaponSlots[k];
		}
		// Their first-person weapon is set up as them a moment later (switching
		// away and back), so it is not shown in player 1's pose at the first load.
		p.fWeaponRefreshAt = Now() + 0.4f;
		// (where they last went down is from before the load: b186 stood a limp
		// body up there, in the sea, far from the team)
		p.vDownPos = pEnt->GetPos();
		// A body from before a load that failed can still be held in a boat seat.
		if (bBroughtBack && pNew && !pNew->m_pVehicle && !pNew->m_pMountedWeapon)
		{
			pNew->m_AnimationSystemEnabled = 1;
			pEnt->ActivatePhysics(true);
		}
		// A body saved while down comes back limp: it stands up as after a revive.
		if (bBroughtBack && pNew && pEnt->GetPhysics() && pEnt->GetPhysics()->GetType() != PE_LIVING)
		{
			CoopTrack("P%d body brought back limp (physics type %d): standing up", i + 1, (int)pEnt->GetPhysics()->GetType());
			p.bRagdoll = true;
			ReviveSlot(i, pNew, "checkpoint load");
		}
		if (bBroughtBack && pNew)
		{
			BringToTeam(i, pNew, pNear, "checkpoint load");
			CheckTeamAfterLoad(i);   // and again a moment later
		}
	}
}

void CoopResetHudWeapons();
// A level or save loads now (OnStartOrLoad): nothing of the level before stays.
// The bodies are found or made again by CheckPlayers. (With the old ids kept, a
// save loaded while someone rode in a boat could find the same ids again and
// leave them riding in it.)
void CCoopManager::ForgetBodies()
{
	CoopResetHudWeapons();
	ResetTimers();
	m_binocTags.clear();
	m_gameRadarSeen.clear();
	m_bGameBinoc = false;
	m_aiTargetShooter.clear();
	m_aiTargetLast.clear();
	m_szDownable = "";
	RunScript("g_CoopDownable = {}; g_CoopScriptedKill = 0; g_CoopLevelMove = 0; g_CoopPullBack = 0; if (Coop_ResetLevel) then Coop_ResetLevel(); end");
	for (int k = 0; k < COOP_MAX_PADS; k++)
		m_fJoinFrom[k] = 0;   // (everybody is up again in a loaded game)
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		p.id = INVALID_WID;
		p.bDowned = p.bBledOut = p.bRagdoll = false;
		p.fDownedTime = 0;
		p.fReviveProgress = 0;
		p.nReviver = p.nHelperNear = -1;
		p.idRide = 0;
		p.nRideWeapon = -1;
		p.idInVehicle = p.idExitVehicle = 0;
		p.szSwapHint = p.szSwapLabel = p.szNearLabel = "";
		// nobody starts a level (or a loaded checkpoint) with the binoculars or goggles up
		p.bBinoc = p.bHeat = p.bAiming = p.bSprint = false;
		p.nZoomEvent = -1;
		p.fZoom = 1.0f;
		p.nTrkHealth = p.nTrkArmor = p.nTrkStance = -999;
		p.nTrkLight = p.nTrkVehicle = p.nTrkAlive = -999;
		char szVar[32];
		_snprintf(szVar, sizeof(szVar), "g_CoopWentDown%d", i + 1);
		m_pGame->GetSystem()->GetIScriptSystem()->SetGlobalValue(szVar, 0);
	}
}

// Times kept in the level clock, which starts again with every level and load: a
// time from the level before would be minutes ahead (a restart that never comes
// and keeps players 2-4 from spawning, a teleport refused for a quarter of an hour).
void CCoopManager::ResetTimers()
{
	m_fRestartAt = 0;
	m_fNoFollowUntil = 0;
	m_fWarpRetryAt = 0;
	m_fNextHookCheck = 0;
	m_fNextTriggerScan = 0;
	m_fLastSpawnCheck = 0;
	m_fWakeAt = m_fWakeLogAt = 0;
	m_fGameBinocAt = 0;
	m_szNotice[0] = 0;
	m_fNoticeTime = 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		m_fTagScanAt[i] = 0;
		p.fNextTeleport = 0;
		p.fWeaponRefreshAt = p.fWeaponCheckAt = p.fProtectUntil = 0;
		p.fSwapHintUntil = p.fSwapLabelUntil = 0;
		p.fStandUntil = 0;
		p.fSpawnCheck = 0;
		p.fExitCheckAt = 0;
		p.fRideCheckAt = 0;
		p.fAutoRideUntil = 0;
		p.fRideSince = 0;
		p.fDropLogAt = 0;
		if (p.bDowned)
			p.fDownedTime = Now();
	}
}

// The level clock runs on while a menu pauses the game (and in a long hitch). Nobody can
// revive anybody then: a downed player bled out the moment the menu was closed.
void CCoopManager::ShiftDownedClocks(float fBy)
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		if (p.bDowned)
			p.fDownedTime += fBy;
		if (p.fProtectUntil > 0)
			p.fProtectUntil += fBy;
	}
}

void CCoopManager::CheckClock()
{
	float fNow = Now();
	if (fNow < m_fLastClock - 0.5f)
	{
		CoopTrack("the level clock started again (%.1f -> %.1f)", m_fLastClock, fNow);
		ResetTimers();
	}
	else if (m_fLastClock > 0 && (m_pGame->m_bMenuOverlay || m_bMenuOpen || CoopNetWaiting() || fNow - m_fLastClock > 1.0f))
		ShiftDownedClocks(fNow - m_fLastClock);
	m_fLastClock = fNow;
}

// Rumble ends by real time, also when the game pauses, loads or a cutscene
// starts right after the hit (the pad kept shaking behind the pause menu).
void CCoopManager::UpdateRumble()
{
	float fNow = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (m_fRumbleEnd[i] > 0 && (fNow >= m_fRumbleEnd[i] || m_fRumbleEnd[i] > fNow + 1.0f || m_bMenuOpen || m_pGame->m_bMenuOverlay))
		{
			m_input.SetRumble(m_nRumblePad[i], 0, 0);
			m_fRumbleEnd[i] = 0;
		}
		// A controller that went away in the middle of the game: said in that
		// player's view (Render) until it is back.
		SCoopPlayer &p = m_players[i];
		bool bThere = p.nPad >= 0 && m_input.GetPad(p.nPad).connected;
		if (bThere || p.nPad < 0 || !p.bActive)
		{
			if (bThere && m_fPadLost[i] > 0)
				CoopTrack("P%d controller %d is back", i + 1, p.nPad + 1);
			m_bPadSeen[i] = bThere;
			m_fPadLost[i] = 0;
		}
		else if (m_bPadSeen[i] && m_fPadLost[i] <= 0)
		{
			m_fPadLost[i] = fNow > 0 ? fNow : 0.001f;
			p.bAiming = p.bSprint = false;
			CoopTrack("P%d controller %d went away", i + 1, p.nPad + 1);
		}
	}
}

//////////////////////////////////////////////////////////////////////
// coop_join / coop_leave / coop_status from the console: every frame, also
// while the game is paused (the console pauses it).
//////////////////////////////////////////////////////////////////////
// ---- Tester steps (coop_pad_sim, coop_ctl_open, coop_look) ----
// One queue, in the order the lines arrive; each step starts 0.25 s after the one before ended.
//   "N BUTTON[+BUTTON][+LS=x,y][+RS=x,y] SECONDS"  hold buttons / push sticks on player N's pad
//   "open N"  the co-op screen on the controls page for player N
//   "look N [NAME | class:C | enemy]"  turn player N's view to that entity (default: nearest enemy)
//   "fetch N [NAME | enemy]"  move the nearest living enemy (or the named one) 12 m in front of player N, on the ground, and turn N's view to it
//   "wait SECONDS";  steps are split by ';';  a trailing "#tag" is ignored (makes a repeated line count as new)
// Sight test for tagging and for the test aim: is the way clear? Foliage and other
// small things the eye sees through do not count; terrain and big solid things do.
static CXGame *s_pSightGame = 0;
static Vec3 s_vLastCam[COOP_MAX_PLAYERS];      // each view's real camera position (tester aim)
static DWORD s_dwLastCamAt[COOP_MAX_PLAYERS];
static Vec3 s_vLastCamAng[COOP_MAX_PLAYERS];
static CCamera s_camFinal[COOP_MAX_PLAYERS];     // each view's camera as it was rendered (after pitch, fov, zoom, Update)
static DWORD s_dwCamFinalAt[COOP_MAX_PLAYERS];
// The camera of the view being drawn: the copy kept by RenderView, else the system's current one.
static const CCamera &CoopViewCam(ISystem *pSystem, int nSlot)
{
	if (nSlot >= 0 && nSlot < COOP_MAX_PLAYERS && s_dwCamFinalAt[nSlot] && GetTickCount() - s_dwCamFinalAt[nSlot] < 300)
	{
		static bool s_bLogged[COOP_MAX_PLAYERS] = { false, false, false, false };
		const CCamera &cs = pSystem->GetViewCamera();
		if (!s_bLogged[nSlot] && fabsf(cs.GetFov() - s_camFinal[nSlot].GetFov()) > 0.02f)
		{
			s_bLogged[nSlot] = true;
			CoopTrack("camera P%d: the system's view camera at draw time (fov %.1f deg, pitch %.1f) is NOT the rendered one (fov %.1f deg, pitch %.1f); the rendered copy is used",
				nSlot + 1, RAD2DEG(cs.GetFov()), cs.GetAngles().x, RAD2DEG(s_camFinal[nSlot].GetFov()), s_camFinal[nSlot].GetAngles().x);
		}
		return s_camFinal[nSlot];
	}
	return pSystem->GetViewCamera();
}
// (for CoopLoadTest.inl) false: this view was not drawn in the last 0.3 s.
bool CoopTestCam(int nSlot, Vec3 &vPos, Vec3 &vAng)
{
	if (!s_dwCamFinalAt[nSlot] || GetTickCount() - s_dwCamFinalAt[nSlot] > 300)
		return false;
	vPos = s_camFinal[nSlot].GetPos();
	vAng = s_camFinal[nSlot].GetAngles();
	return true;
}
static bool CoopContainsNoCase(const char *szHay, const char *szNeedle);
// The game's camera pitch for a direction: positive looks DOWN (as in ConvertVectorToCameraAngles).
// Without the minus sign the tester aimed up at enemies below and the tag self-test failed (b168-b173).
static float CoopPitchTo(const Vec3 &v)
{
	return -RAD2DEG(atan2f(v.z, sqrtf(v.x * v.x + v.y * v.y)));
}

// The hit's material as a short word ("" when unknown): the material table's own "type" or its name.
static bool CoopMaterialIsVegetation(int nSurface, char *szOut, int nOut, bool &bKnown)
{
	bKnown = false;
	if (szOut) szOut[0] = 0;
	if (!s_pSightGame || nSurface < 0)
		return false;
	IScriptObject *pMat = s_pSightGame->m_XSurfaceMgr.GetMaterialBySurfaceID(nSurface);
	if (!pMat)
		return false;
	const char *szType = 0;
	if (!pMat->GetValue("type", szType) || !szType || !szType[0])
		return false;
	bKnown = true;
	if (szOut) _snprintf(szOut, nOut, "%s", szType);
	static const char *s_veg[] = { "leaf", "leaves", "foliage", "bush", "grass", "plant", "vegetation", "palm", "branch", "frond", "fern", "shrub", "bamboo", 0 };
	for (int i = 0; s_veg[i]; i++)
		if (CoopContainsNoCase(szType, s_veg[i]))
			return true;
	return false;
}

bool CoopSightClear(IPhysicalWorld *pWorld, const Vec3 &vFrom, const Vec3 &vTo, IPhysicalEntity *pSkip1, IPhysicalEntity *pSkip2, char *szWhy, int nWhy)
{
	if (szWhy)
		szWhy[0] = 0;
	if (!pWorld)
		return true;
	const int kMask = ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid;
	// The ray stops at everything (also foliage), so it is cast again from just
	// past each small thing it hits, until it reaches the target or a real obstacle.
	Vec3 vCur = vFrom;
	float fTotal = (vTo - vFrom).Length();
	if (!(fTotal > 0.1f))
		return true;
	Vec3 vDir = (vTo - vFrom) * (1.0f / fTotal);
	int nSmall = 0;
	for (int iter = 0; iter < 8; iter++)
	{
		ray_hit hit;
		if (!pWorld->RayWorldIntersection(vectorf(vCur), vectorf(vTo - vCur), kMask, rwi_stop_at_pierceable, &hit, 1, pSkip1, pSkip2))
			break;
		Vec3 vHit(hit.pt.x, hit.pt.y, hit.pt.z);
		float fAlong = (vHit - vFrom).Length();
		if (hit.bTerrain)
		{
			if (szWhy) _snprintf(szWhy, nWhy, "blocked by terrain at %.0f m", fAlong);
			return false;
		}
		float fSize = 0;
		if (hit.pCollider)
		{
			pe_status_pos sp;
			if (hit.pCollider->GetStatus(&sp))
			{
				float dx = sp.BBox[1].x - sp.BBox[0].x, dy = sp.BBox[1].y - sp.BBox[0].y, dz = sp.BBox[1].z - sp.BBox[0].z;
				fSize = dx > dy ? dx : dy;
				if (dz > fSize) fSize = dz;
			}
		}
		// By material when known: only vegetation lets the sight through (huts, crates and
		// walls block even when small); an unknown material falls back to the size.
		char szMat[40];
		bool bKnown = false;
		bool bVeg = CoopMaterialIsVegetation(hit.surface_idx, szMat, sizeof(szMat), bKnown);
		if (bKnown && !bVeg && fSize > 0.4f)
		{
			if (szWhy) _snprintf(szWhy, nWhy, "blocked by %s (%.1f m) at %.0f m", szMat, fSize, fAlong);
			return false;
		}
		if (!bKnown && fSize > 7.0f)
		{
			if (szWhy) _snprintf(szWhy, nWhy, "blocked by a large object (%.0f m wide) at %.0f m", fSize, fAlong);
			return false;
		}
		if (bKnown && bVeg && fSize > 7.0f)
		{
			if (szWhy) _snprintf(szWhy, nWhy, "blocked by a large %s thing (%.0f m) at %.0f m", szMat, fSize, fAlong);
			return false;
		}
		nSmall++;
		vCur = vHit + vDir * 0.3f;
		if ((vCur - vFrom).Length() >= fTotal)
			break;
	}
	if (nSmall >= 8)
	{
		if (szWhy) _snprintf(szWhy, nWhy, "blocked by dense foliage or clutter (8+ things)");
		return false;
	}
	if (szWhy && nSmall)
		_snprintf(szWhy, nWhy, "seen through %d small thing(s)", nSmall);
	return true;
}

static unsigned int CoopButtonFromName(const char *sz);
static bool s_bPadAim = false;      // player 1 aims by the controller (PadAimP1)

// This player's controller has been away for half a second (one missed read is not away).
static bool PadAway(int nSlot, bool bHere)
{
	static float s_fHere[COOP_MAX_PLAYERS];
	const float fNow = CoopSeconds();
	if (bHere || fNow < s_fHere[nSlot])
		s_fHere[nSlot] = fNow;
	return fNow - s_fHere[nSlot] > 0.5f;
}
struct SSimStep { float fAt; int nKind; int nPlayer; unsigned int nMask; float fSec; float st[4]; char szTarget[64]; };
static std::vector<SSimStep> s_sim;
static float s_fSimEnd = 0;
static EntityId s_fetchId[COOP_MAX_PLAYERS];        // the enemy the last fetch put in front of each player
static EntityId s_plId = 0;                          // a pickup being placed: out of reach first, then in front of the player
static Vec3 s_plPos;
static float s_plAt = 0;
static EntityId s_plEnt[COOP_MAX_PLAYERS];          // the pickup placed for each player
static EntityId s_wkId[COOP_MAX_PLAYERS];           // walking onto it
static float s_wkEnd[COOP_MAX_PLAYERS];
static bool s_wkMoved[COOP_MAX_PLAYERS];
static Vec3 s_stSwapPos[COOP_MAX_PLAYERS];
static int s_placedW[COOP_MAX_PLAYERS];            // weapon id of the pickup the last place put in front of each player
static EntityId s_lastTagId[COOP_MAX_PLAYERS];     // what each player tagged last (0 = nothing since their fetch)
static std::map<EntityId, int> s_tagBy;             // who tagged an enemy last
void CoopTagBy(EntityId id, int nSlot) { s_tagBy[id] = nSlot; }   // (a player on another PC)
// self-test bookkeeping
enum { CHK_TAG = 1, CHK_LOWER, CHK_KILL, CHK_KILLED, CHK_SUMMARY, CHK_DROP_PRE, CHK_DROP_POST, CHK_SWAP_PRE, CHK_SWAP_POST, CHK_BINDS_SET, CHK_BINDS_CHECK, CHK_MSG, CHK_SIGHT, CHK_HINT, CHK_SWAPW_POST, CHK_PICK_PRE, CHK_PICK_MOVE, CHK_PICK_POST, CHK_CTL_PRE, CHK_CTL_APPLIED, CHK_CTL_LEFT, CHK_CTL_SAVED, CHK_RM_SET, CHK_RM_RT, CHK_RM_X, CHK_RM_P1, CHK_RM_END, CHK_PICK_STAY,
	CHK_TEAM = 100, CHK_HEAL, CHK_AMMO, CHK_HUD_SET, CHK_HUD, CHK_GUN_ON, CHK_GUN_DOWN, CHK_GUN_LYING, CHK_GUN_REVIVED, CHK_GUN_MOVE, CHK_GUN_MOVED,
	CHK_PAD_OUT, CHK_PAD_LOST, CHK_PAD_TAKEN, CHK_PAD_MOVES, CHK_LEAVE, CHK_LEFT, CHK_REJOINED, CHK_LEAVE_GUN, CHK_FF, CHK_WPN_PRE, CHK_WPN, CHK_BODY, CHK_WPN_HOME, CHK_RESPAWN, CHK_SEATS, CHK_MIX };
static Vec3 s_wpHome[COOP_MAX_PLAYERS];
bool CoopWayBullet(IPhysicalWorld *pW, const Vec3 &a, const Vec3 &b, IPhysicalEntity *pMe, IEntity *pTarget, char *szWhat, int nWhat);   // CoopRoute.cpp
bool CoopBodyBox(IEntity *pEnt, Vec3 &vMin, Vec3 &vMax);   // CoopStory.cpp: the space a limp body takes
static const char *s_wpNames[] = { "Falcon", "AG36", "MP5", "Shotgun", "SniperRifle", "OICW", "P90", "M4", "M249", "RL", 0 };
static int s_wpHealth, s_wpClip;
static bool s_wpClear;
static int s_stPass, s_stFail, s_stSkip, s_stDone = 0;
static EntityId s_stTagged = 0;
static int s_stBefore[COOP_MAX_PLAYERS], s_stPickBefore[COOP_MAX_PLAYERS];
static std::vector<EntityId> s_stPickIds[COOP_MAX_PLAYERS];   // pickups of the weapon in hand that lay around before the drop
static string s_stBindsP1, s_stBindsP2;
static char s_stMode[16];
static int s_rmClip[2], s_rmOk;
static string s_rmBinds;

// How the last self-test went, and how many have ended so far (CoopNetTest.cpp).
int CoopSelfTestDone(int &nPass, int &nFail, int &nSkip, bool &bIdle)
{
	nPass = s_stPass;
	nFail = s_stFail;
	nSkip = s_stSkip;
	bIdle = s_sim.empty() && CoopSeconds() > s_fSimEnd;
	return s_stDone;
}

static void QueueTestSteps(const string &szAll)
{
	float fNowT = CoopSeconds();
	if (strnicmp(szAll.c_str(), "stop", 4) == 0)
	{
		CoopTrack("test steps: stopped, %d waiting step(s) taken out", (int)s_sim.size());
		s_sim.clear();
		s_fSimEnd = 0;
		return;
	}
	if (s_fSimEnd > fNowT + 1.0f)
		CoopTrack("test steps: '%s' waits %.0f s for the %d step(s) before it (a self-test runs; coop_pad_sim=stop ends it)", szAll.c_str(), s_fSimEnd - fNowT, (int)s_sim.size());
	size_t nPos = 0;
	while (nPos <= szAll.size())
	{
		size_t nEnd = szAll.find(';', nPos);
		if (nEnd == string::npos)
			nEnd = szAll.size();
		string szStep = szAll.substr(nPos, nEnd - nPos);
		nPos = nEnd + 1;
		size_t nTag = szStep.find('#');
		if (nTag != string::npos)
			szStep = szStep.substr(0, nTag);
		size_t nFirst = szStep.find_first_not_of(" \t");
		if (nFirst == string::npos)
			continue;
		const char *p = szStep.c_str() + nFirst;
		float fAt = s_fSimEnd > fNowT ? s_fSimEnd : fNowT;
		SSimStep st;
		memset(&st, 0, sizeof(st));
		st.fAt = fAt;
		float fSec = 0.2f;
		int nPlayer = 0;
		if (strnicmp(p, "wait", 4) == 0)
		{
			if (sscanf(p + 4, "%f", &fSec) == 1 && fSec > 0)
				s_fSimEnd = fAt + fSec;
			continue;
		}
		if (strnicmp(p, "open", 4) == 0 && sscanf(p + 4, "%d", &nPlayer) == 1 && nPlayer >= 1 && nPlayer <= COOP_MAX_PLAYERS)
		{
			st.nKind = 1; st.nPlayer = nPlayer; st.fSec = 0.3f;
			s_sim.push_back(st);
			s_fSimEnd = fAt + 0.3f + 0.25f;
			continue;
		}
		if ((strnicmp(p, "nobinoc", 7) == 0 && sscanf(p + 7, "%d", &nPlayer) == 1) || (strnicmp(p, "givebinoc", 9) == 0 && sscanf(p + 9, "%d", &nPlayer) == 1))
		{
			if (nPlayer >= 1 && nPlayer <= COOP_MAX_PLAYERS)
			{
				st.nKind = (strnicmp(p, "nobinoc", 7) == 0) ? 4 : 5;
				st.nPlayer = nPlayer; st.fSec = 0.1f;
				s_sim.push_back(st);
				s_fSimEnd = fAt + 0.1f + 0.25f;
				continue;
			}
		}
		if (strnicmp(p, "giveheat", 8) == 0 && sscanf(p + 8, "%d", &nPlayer) == 1 && nPlayer >= 1 && nPlayer <= COOP_MAX_PLAYERS)
		{
			st.nKind = 16; st.nPlayer = nPlayer; st.fSec = 0.1f;
			s_sim.push_back(st);
			s_fSimEnd = fAt + 0.1f + 0.25f;
			continue;
		}
		if ((strnicmp(p, "give", 4) == 0 && sscanf(p + 4, "%d", &nPlayer) == 1) || (strnicmp(p, "fill", 4) == 0 && sscanf(p + 4, "%d", &nPlayer) == 1) ||
			(strnicmp(p, "place", 5) == 0 && sscanf(p + 5, "%d", &nPlayer) == 1))
		{
			if (nPlayer >= 1 && nPlayer <= COOP_MAX_PLAYERS)
			{
				st.nKind = (strnicmp(p, "give", 4) == 0) ? 9 : ((strnicmp(p, "fill", 4) == 0) ? 10 : 11);
				st.nPlayer = nPlayer; st.fSec = 0.2f;
				const char *pT = p + (st.nKind == 11 ? 5 : 4);
				while (*pT == ' ' || *pT == '\t') pT++;
				while (*pT >= '0' && *pT <= '9') pT++;
				while (*pT == ' ' || *pT == '\t') pT++;
				strncpy(st.szTarget, pT, sizeof(st.szTarget) - 1);
				for (size_t e2 = strlen(st.szTarget); e2 && (st.szTarget[e2 - 1] == ' ' || st.szTarget[e2 - 1] == '\t'); e2--)
					st.szTarget[e2 - 1] = 0;
				s_sim.push_back(st);
				s_fSimEnd = fAt + 0.2f + 0.25f;
				continue;
			}
		}
		if (strnicmp(p, "fetch", 5) == 0 && sscanf(p + 5, "%d", &nPlayer) == 1 && nPlayer >= 1 && nPlayer <= COOP_MAX_PLAYERS)
		{
			st.nKind = 3; st.nPlayer = nPlayer; st.fSec = 0.5f;
			const char *pT = p + 5;
			while (*pT == ' ' || *pT == '\t') pT++;
			while (*pT >= '0' && *pT <= '9') pT++;
			while (*pT == ' ' || *pT == '\t') pT++;
			strncpy(st.szTarget, pT, sizeof(st.szTarget) - 1);
			for (size_t e2 = strlen(st.szTarget); e2 && (st.szTarget[e2 - 1] == ' ' || st.szTarget[e2 - 1] == '\t'); e2--)
				st.szTarget[e2 - 1] = 0;
			s_sim.push_back(st);
			s_fSimEnd = fAt + 0.5f + 0.25f;
			continue;
		}
		if (strnicmp(p, "look", 4) == 0 && sscanf(p + 4, "%d", &nPlayer) == 1 && nPlayer >= 1 && nPlayer <= COOP_MAX_PLAYERS)
		{
			st.nKind = 2; st.nPlayer = nPlayer; st.fSec = 0.1f;
			const char *pT = p + 4;
			while (*pT == ' ' || *pT == '\t') pT++;
			while (*pT >= '0' && *pT <= '9') pT++;
			while (*pT == ' ' || *pT == '\t') pT++;
			strncpy(st.szTarget, pT, sizeof(st.szTarget) - 1);
			for (size_t e2 = strlen(st.szTarget); e2 && (st.szTarget[e2 - 1] == ' ' || st.szTarget[e2 - 1] == '\t'); e2--)
				st.szTarget[e2 - 1] = 0;
			s_sim.push_back(st);
			s_fSimEnd = fAt + 0.1f + 0.25f;
			continue;
		}
		// "hold N BUTTON[+BUTTON] SECONDS": kept down while the next steps go on (aim + D-pad)
		const bool bHoldStep = strnicmp(p, "hold", 4) == 0 && (p[4] == ' ' || p[4] == '\t');
		if (bHoldStep)
			p += 5;
		char szBtns[120] = "";
		if (sscanf(p, "%d %119s %f", &nPlayer, szBtns, &fSec) >= 2 && nPlayer >= 1 && nPlayer <= COOP_MAX_PLAYERS && fSec > 0.0f)
		{
			bool bOk = true;
			for (char *tok = strtok(szBtns, "+"); tok; tok = strtok(0, "+"))
			{
				char *pEq = strchr(tok, '=');
				if (pEq)
				{
					float x = 0, y = 0;
					*pEq = 0;
					if (sscanf(pEq + 1, "%f,%f", &x, &y) == 2 && stricmp(tok, "LS") == 0) { st.st[0] = x; st.st[1] = y; }
					else if (pEq && stricmp(tok, "RS") == 0 && sscanf(pEq + 1, "%f,%f", &x, &y) == 2) { st.st[2] = x; st.st[3] = y; }
					else bOk = false;
					continue;
				}
				unsigned int b = CoopButtonFromName(tok);
				if (b)
					st.nMask |= b;
				else
					bOk = false;
			}
			if (bOk && (st.nMask || st.st[0] || st.st[1] || st.st[2] || st.st[3]))
			{
				st.nKind = bHoldStep ? 17 : 0; st.nPlayer = nPlayer; st.fSec = fSec;
				s_sim.push_back(st);
				s_fSimEnd = fAt + (bHoldStep ? 0.5f : fSec) + 0.25f;
				continue;
			}
		}
		CoopTrack("test steps: bad step '%s' (\"N BUTTON[+LS=x,y][+RS=x,y] SECONDS\", \"open N\", \"look N [NAME]\", \"wait S\"; split by ;)", p);
	}
}

static bool CoopContainsNoCase(const char *szHay, const char *szNeedle)
{
	if (!szHay || !szNeedle || !szNeedle[0])
		return false;
	size_t n = strlen(szNeedle);
	for (; *szHay; szHay++)
		if (strnicmp(szHay, szNeedle, n) == 0)
			return true;
	return false;
}

static string CoopIdName(EntityId id)
{
	char sz[24];
	_snprintf(sz, sizeof(sz), "id:%d", (int)id);
	return string(sz);
}

// The fetched enemy held in place (in the air for the "look up" test) until the tag was checked.
static EntityId s_pinId = 0;
static Vec3 s_pinPos;
static float s_pinEnd = 0;
static int s_fetchPose[COOP_MAX_PLAYERS];
static const char *s_szPose[3] = { "level", "up", "down" };

// Some enemies can't be hurt by anyone, by the level's own setting (Training's REINF_ONE*, Pier's
// Merc_Cover.MercCover_M4_72 ...: b239's weapons test put one up as the target of 31 shots).
static bool CoopInvulnerable(IScriptSystem *pSS, IEntity *pE)
{
	IScriptObject *pSO = pE->GetScriptObject();
	_SmartScriptObject pProps(pSS, true);
	int n = 0;
	return pSO && pSO->GetValue("Properties", pProps) && pProps->GetValue("bInvulnerable", n) && n == 1;
}

// Tester: puts a living enemy in open view in front of player N, so the tagging code can be tested
// without hunting for one. Only the enemy is moved (freeze the AI with ai_systemupdate=0 to keep it there).
void CCoopManager::TestFetchEnemy(int nPlayer, const char *szTarget, int nPose)
{
	int nSlot = nPlayer - 1;
	EntityId id = (nSlot == 0) ? GetP1Id() : ((nSlot > 0 && nSlot < COOP_MAX_PLAYERS && m_players[nSlot].bActive) ? m_players[nSlot].id : 0);
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	IEntity *pMe = id ? pES->GetEntity(id) : 0;
	if (!pMe)
	{
		CoopTrack("fetch: no player %d", nPlayer);
		return;
	}
	bool bAny = !szTarget || !szTarget[0] || stricmp(szTarget, "enemy") == 0;
	s_fetchId[nSlot] = 0;
	s_lastTagId[nSlot] = 0;
	s_fetchPose[nSlot] = nPose;
	s_pinId = 0;
	bool bSolo = GetPlayerCount() < 2;
	Vec3 vMe = pMe->GetPos();
	IEntity *pBest = 0;
	float fBest = 1e12f;
	IEntityItPtr pIt = pES->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		if (pE == pMe || !IsTaggableEnemy(pE))
			continue;
		if (!bAny && !CoopContainsNoCase(pE->GetName(), szTarget) && !CoopContainsNoCase(pE->GetEntityClassName(), szTarget))
			continue;
		// People (not the mutants), unless asked for by name.
		if (bAny && CoopContainsNoCase(pE->GetEntityClassName(), "mutant"))
			continue;
		float d = (pE->GetPos() - vMe).len2();
		if (std::find(m_binocTags.begin(), m_binocTags.end(), pE->GetId()) != m_binocTags.end())
			d += (nPose >= 0) ? 0.0f : 1e9f;   // already tagged: only when no untagged one is left (the self-test takes the tag off)
		if (bAny && CoopInvulnerable(m_pGame->GetSystem()->GetIScriptSystem(), pE))
			d += 1e10f;   // (only when there is no other)
		if (bSolo && nPose < 0 && std::find(m_gameRadarSeen.begin(), m_gameRadarSeen.end(), pE->GetId()) != m_gameRadarSeen.end())
			d += 1e9f;
		if (d < fBest)
		{
			fBest = d;
			pBest = pE;
		}
	}
	if (!pBest)
	{
		CoopTrack("fetch: player %d: no living enemy found for '%s'", nPlayer, bAny ? "enemy" : szTarget);
		return;
	}
	if (fBest > 9e9f && strcmp(s_stMode, "weapons") == 0)
	{
		char szCode[160];
		_snprintf(szCode, sizeof(szCode), "local e = System:GetEntity(%d); if (e and e.Properties) then e.Properties.bInvulnerable = 0; end", (int)pBest->GetId());
		szCode[sizeof(szCode) - 1] = 0;
		RunScript(szCode);
		CoopTrack("fetch: %s can't be hurt in this level (bInvulnerable), taken off for the test", pBest->GetName());
	}
	if (fBest > 9e9f)
		fBest -= 1e10f;
	s_pSightGame = m_pGame;
	Vec3 vLook = (nSlot == 0 && m_pGame->m_pClient) ? m_pGame->m_pClient->m_PlayerProcessingCmd.GetDeltaAngles() : m_players[nSlot].cmd.GetDeltaAngles();
	IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
	// A spot with a floor near the player's height and a clear line from the eye:
	// the view direction first, then to the sides and behind, nearer and nearer.
	static const float s_fDist[] = { 12.0f, 9.0f, 6.0f, 4.0f, 0 };
	static const float s_fTurn[] = { 0, 45, -45, 90, -90, 135, -135, 180 };
	Vec3 vPos = vMe;
	bool bFound = false;
	float fUsedDist = 0, fUsedTurn = 0;
	if (nPose == 1)
	{
		// above the player, held in the air
		static const float s_fUpD[] = { 9.0f, 7.0f, 5.0f, 12.0f, 0 };
		static const float s_fUpH[] = { 5.0f, 4.0f, 3.0f, 2.5f, 0 };
		for (int hi = 0; s_fUpH[hi] > 0 && !bFound; hi++)
			for (int di = 0; s_fUpD[di] > 0 && !bFound; di++)
				for (int ti = 0; ti < 8 && !bFound; ti++)
				{
					float fY = DEG2RAD(vLook.z + s_fTurn[ti]);
					Vec3 vTry = vMe + Vec3(sinf(fY) * s_fUpD[di], -cosf(fY) * s_fUpD[di], s_fUpH[hi]);
					char szW[96];
					if (!CoopSightClear(pWorld, vMe + Vec3(0, 0, 1.6f), vTry + Vec3(0, 0, 1.2f), pMe->GetPhysics(), pBest->GetPhysics(), szW, sizeof(szW)) || szW[0])
						continue;
					vPos = vTry; bFound = true; fUsedDist = s_fUpD[di]; fUsedTurn = s_fTurn[ti];
				}
	}
	else if (nPose == 2)
	{
		// on lower ground; without any, close by on the player's own ground
		static const float s_fDnD[] = { 8.0f, 12.0f, 16.0f, 22.0f, 6.0f, 30.0f, 3.0f, 2.5f, 0 };
		I3DEngine *p3DF = m_pGame->GetSystem()->GetI3DEngine();
		for (int di = 0; s_fDnD[di] > 0 && !bFound; di++)
			for (int ti = 0; ti < 16 && !bFound; ti++)
			{
				float fTurn = ti * 22.5f, fY = DEG2RAD(vLook.z + fTurn), fD = s_fDnD[di];
				Vec3 vTry = vMe + Vec3(sinf(fY) * fD, -cosf(fY) * fD, 0);
				ray_hit hit;
				if (!pWorld || !pWorld->RayWorldIntersection(vectorf(vTry + Vec3(0, 0, 1.5f)), vectorf(Vec3(0, 0, -30.0f)),
					ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable, &hit, 1, pMe->GetPhysics(), pBest->GetPhysics()))
					continue;
				vTry.z = hit.pt.z + 0.05f;
				float fWater = p3DF ? p3DF->GetWaterLevel(&vTry) : -1e6f;
				if (fWater > vTry.z + 0.3f)
					vTry.z = fWater - 0.3f;
				if (atan2f(vMe.z + 1.6f - vTry.z - 1.2f, fD) < DEG2RAD(6.5f) || vTry.z > vMe.z + 0.3f)
					continue;   // not looking down
				char szW[96];
				if (!CoopSightClear(pWorld, vMe + Vec3(0, 0, 1.6f), vTry + Vec3(0, 0, 1.2f), pMe->GetPhysics(), pBest->GetPhysics(), szW, sizeof(szW)) || szW[0])
					continue;
				vPos = vTry; bFound = true; fUsedDist = fD; fUsedTurn = fTurn;
			}
	}
	for (int di = 0; nPose < 1 && s_fDist[di] > 0 && !bFound; di++)
		for (int ti = 0; ti < 8 && !bFound; ti++)
		{
			float fY = DEG2RAD(vLook.z + s_fTurn[ti]);
			Vec3 vTry = vMe + Vec3(sinf(fY) * s_fDist[di], -cosf(fY) * s_fDist[di], 0);
			ray_hit hit;
			if (!pWorld || !pWorld->RayWorldIntersection(vectorf(vTry + Vec3(0, 0, 1.5f)), vectorf(Vec3(0, 0, -4.0f)),
				ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable, &hit, 1, pMe->GetPhysics(), pBest->GetPhysics()))
				continue;
			if (fabsf(hit.pt.z - vMe.z) > 0.7f)
				continue;   // a cliff edge, a roof or a hole
			vTry.z = hit.pt.z + 0.05f;
			char szW[96];
			if (!CoopSightClear(pWorld, vMe + Vec3(0, 0, 1.6f), vTry + Vec3(0, 0, 1.2f), pMe->GetPhysics(), pBest->GetPhysics(), szW, sizeof(szW)))
				continue;
			vPos = vTry;
			bFound = true;
			fUsedDist = s_fDist[di];
			fUsedTurn = s_fTurn[ti];
		}
	if (!bFound)
	{
		if (nPose > 0)
			CoopTrack("fetch: player %d: no clear spot to look %s at here, enemy not moved", nPlayer, s_szPose[nPose]);
		else
		CoopTrack("fetch: player %d: no spot with a floor at their height and a clear line within 12 m in any direction, enemy not moved", nPlayer);
		return;
	}
	float fYaw = DEG2RAD(vLook.z + fUsedTurn);
	if (nSlot >= 0 && nSlot < COOP_MAX_PLAYERS)
	{
		s_fetchId[nSlot] = pBest->GetId();
	}
	if (nPose >= 0)
	{
		// self-test: starts untagged and stays put, also with the AI running
		m_binocTags.erase(std::remove(m_binocTags.begin(), m_binocTags.end(), pBest->GetId()), m_binocTags.end());
		s_tagBy.erase(pBest->GetId());
		if (bSolo)
		{
			m_gameRadarSeen.erase(std::remove(m_gameRadarSeen.begin(), m_gameRadarSeen.end(), pBest->GetId()), m_gameRadarSeen.end());
			char szCode[96];
			_snprintf(szCode, sizeof(szCode), "local e = System:GetEntity(%d); if (e) then e.bShowOnRadar = nil; end", (int)pBest->GetId());
			RunScript(szCode);
		}
		s_pinId = pBest->GetId();
		s_pinPos = vPos;
		s_pinEnd = CoopSeconds() + 8.0f;
	}
	pBest->SetPos(vPos);
	Vec3 vA = pBest->GetAngles();
	vA.z = vLook.z + fUsedTurn + 180.0f;   // facing the player
	pBest->SetAngles(vA);
	CoopTrack("fetch: %s (class %s) moved %.0f m%s to %.1f %.1f %.1f, %.0f m from player %d (%.0f degrees from their view)", pBest->GetName(), pBest->GetEntityClassName(), sqrtf(fBest > 1e9f ? fBest - 1e9f : fBest), fBest > 1e9f ? " (already tagged: no untagged one left)" : "", vPos.x, vPos.y, vPos.z, fUsedDist, nPlayer, fUsedTurn);
	// ... and the view onto it (chest height, as the tagging looks).
	TestLookAt(nPlayer, CoopIdName(pBest->GetId()).c_str());
}

// Turns player N's view toward an entity: only the view, so aiming, binoculars,
// tagging and shooting are the game's own code.
// Closed-loop look: for 1.5 s after a look the view is corrected by the real camera's angles
// (the tester's aim must not depend on what the game does with the angles it was given).
static EntityId s_lkId[COOP_MAX_PLAYERS];
static float s_lkEnd[COOP_MAX_PLAYERS], s_lkChest[COOP_MAX_PLAYERS], s_lkZ0[COOP_MAX_PLAYERS], s_lkPrevErr[COOP_MAX_PLAYERS];
static int s_lkBad[COOP_MAX_PLAYERS];
static Vec3 s_lkAng[COOP_MAX_PLAYERS];   // the angles first set, before the corrections
static int s_lookLogSlot = -1;
static float s_lookLogAt = 0;

void CCoopManager::TestLookAt(int nPlayer, const char *szTarget)
{
	s_pSightGame = m_pGame;
	int nSlot = nPlayer - 1;
	EntityId id = (nSlot == 0) ? GetP1Id() : ((nSlot > 0 && nSlot < COOP_MAX_PLAYERS && m_players[nSlot].bActive) ? m_players[nSlot].id : 0);
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	IEntity *pMe = id ? pES->GetEntity(id) : 0;
	if (!pMe)
	{
		CoopTrack("look: no player %d", nPlayer);
		return;
	}
	Vec3 vEye = pMe->GetPos() + Vec3(0, 0, 1.6f);
	if (nSlot >= 0 && nSlot < COOP_MAX_PLAYERS && s_dwLastCamAt[nSlot] && GetTickCount() - s_dwLastCamAt[nSlot] < 2000)
		vEye = s_vLastCam[nSlot];   // the camera that really rendered this player's view
	IEntity *pBest = 0, *pBestAny = 0;
	float fBest = 1e12f, fBestAny = 1e12f;
	IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
	bool bEnemy = !szTarget || !szTarget[0] || stricmp(szTarget, "enemy") == 0 || stricmp(szTarget, "nearest") == 0;
	EntityId idWant = (szTarget && strnicmp(szTarget, "id:", 3) == 0) ? (EntityId)atoi(szTarget + 3) : 0;
	// a co-op player: P4 or CoopPlayer4 (a downed one: the body)
	int nMate = -1;
	if (szTarget && strnicmp(szTarget, "CoopPlayer", 10) == 0)
		nMate = atoi(szTarget + 10) - 1;
	else if (szTarget && (szTarget[0] == 'P' || szTarget[0] == 'p') && szTarget[1] >= '1' && szTarget[1] <= '4' && (!szTarget[2] || szTarget[2] == ' '))
		nMate = szTarget[1] - '1';
	if (nMate >= 0 && nMate < COOP_MAX_PLAYERS && m_players[nMate].bActive)
		idWant = nMate == 0 ? GetP1Id() : m_players[nMate].id;
	IEntityItPtr pIt = pES->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		if (pE == pMe || pE->IsGarbage())
			continue;
		bool bMatch;
		if (idWant)
			bMatch = pE->GetId() == idWant;
		else if (bEnemy)
			bMatch = IsTaggableEnemy(pE);
		else if (strnicmp(szTarget, "class:", 6) == 0)
			bMatch = CoopContainsNoCase(pE->GetEntityClassName(), szTarget + 6);
		else
			bMatch = CoopContainsNoCase(pE->GetName(), szTarget) && GetSlotOfEntity(pE->GetId()) < 0;
		if (!bMatch)
			continue;
		float d = (pE->GetPos() - vEye).len2();
		if (bEnemy)
		{
			// the nearest enemy in clear sight first; the nearest one at all as a fallback
			if (d < fBestAny)
			{
				fBestAny = d;
				pBestAny = pE;
			}
			if (d >= fBest || d > 300.0f * 300.0f)
				continue;
			char szW[96];
			if (!CoopSightClear(pWorld, vEye, pE->GetPos() + Vec3(0, 0, 1.4f), pMe->GetPhysics(), pE->GetPhysics(), szW, sizeof(szW)))
				continue;
		}
		if (d < fBest)
		{
			fBest = d;
			pBest = pE;
		}
	}
	if (!pBest && pBestAny)
	{
		CoopTrack("look: player %d: no enemy in clear sight within 300 m, turning to the nearest one anyway (%s, %.0f m)", nPlayer, pBestAny->GetName(), sqrtf(fBestAny));
		pBest = pBestAny;
		fBest = fBestAny;
	}
	if (!pBest)
	{
		CoopTrack("look: player %d found nothing for '%s'", nPlayer, bEnemy ? "enemy" : szTarget);
		return;
	}
	float fChest = (bEnemy || IsTaggableEnemy(pBest)) ? 1.2f : (CoopContainsNoCase(pBest->GetEntityClassName(), "pickup") ? 0.1f : 0.5f);
	if (strcmp(s_stMode, "weapons") == 0 && IsTaggableEnemy(pBest))
	{
		// (a crouched one is lower: the shots of a player on another PC, whose view is not put
		// right here, went over their head or just hit it, build 351)
		CPlayer *pE = GetPlayer(pBest->GetId());
		Vec3 vHead;
		if (pE)
		{
			pE->CoopGetHeadPos(vHead);
			fChest = max(0.5f, min(1.2f, vHead.z - pBest->GetPos().z - 0.45f));
		}
	}
	if (nMate >= 0)
		fChest = (nMate < COOP_MAX_PLAYERS && m_players[nMate].bDowned) ? 0.3f : 1.2f;
	Vec3 vTo = pBest->GetPos() + Vec3(0, 0, fChest) - vEye;
	float fYaw = RAD2DEG(atan2f(vTo.x, -vTo.y));   // forward = (sin yaw, -cos yaw)
	float fPitch = CoopPitchTo(vTo);
	Vec3 vAng(fPitch, 0, fYaw);
	{
		Vec3 vOld = (nSlot == 0 && m_pGame->m_pClient) ? m_pGame->m_pClient->m_PlayerProcessingCmd.GetDeltaAngles() : m_players[nSlot].cmd.GetDeltaAngles();
		Vec3 vEA = pMe->GetAngles();
		CoopTrack("look: player %d BEFORE cmd angles (pitch %.0f, yaw %.0f), entity angles (%.0f, %.0f, %.0f)", nPlayer, vOld.x, vOld.z, vEA.x, vEA.y, vEA.z);
	}
	if (nSlot >= 0 && nSlot < COOP_MAX_PLAYERS)
	{
		s_lkId[nSlot] = pBest->GetId();
		s_lkEnd[nSlot] = CoopSeconds() + 4.0f;
		s_lkChest[nSlot] = fChest;
		s_lkZ0[nSlot] = pBest->GetPos().z;
		s_lkPrevErr[nSlot] = 999.0f;
		s_lkBad[nSlot] = 0;
		s_lkAng[nSlot] = vAng;
	}
	s_lookLogSlot = nSlot;
	s_lookLogAt = CoopSeconds() + 0.5f;
	if (nSlot == 0 && m_pGame->m_pClient)
		m_pGame->m_pClient->m_PlayerProcessingCmd.SetDeltaAngles(vAng);
	else if (nSlot > 0)
		m_players[nSlot].cmd.SetDeltaAngles(vAng);
	if (nSlot > 0 && m_players[nSlot].bRemote)
		CoopNetTestLook(nSlot, vAng);
	Vec3 vEnt = pMe->GetAngles();
	vEnt.x = fPitch;
	vEnt.z = fYaw;
	pMe->SetAngles(vEnt);
	CoopTrack("look: player %d turns to %s (class %s) at %.1f m, yaw %.0f pitch %.0f", nPlayer, pBest->GetName(), pBest->GetEntityClassName(), sqrtf(fBest), fYaw, fPitch);
}

// coop_pad_sim "N BUTTON[+BUTTON] SECONDS [#tag]" (tester tool, see CLAUDE.md).
static unsigned int CoopButtonFromName(const char *sz)
{
	static const struct { const char *n; unsigned int b; } s_t[] =
	{
		{ "A", COOP_PAD_A }, { "B", COOP_PAD_B }, { "X", COOP_PAD_X }, { "Y", COOP_PAD_Y },
		{ "LB", COOP_PAD_LB }, { "RB", COOP_PAD_RB }, { "LT", COOP_PAD_LT }, { "RT", COOP_PAD_RT },
		{ "L3", COOP_PAD_LTHUMB }, { "R3", COOP_PAD_RTHUMB }, { "UP", COOP_PAD_UP }, { "DOWN", COOP_PAD_DOWN },
		{ "LEFT", COOP_PAD_LEFT }, { "RIGHT", COOP_PAD_RIGHT }, { "START", COOP_PAD_START }, { "BACK", COOP_PAD_BACK }, { 0, 0 }
	};
	for (int i = 0; s_t[i].n; i++)
		if (stricmp(sz, s_t[i].n) == 0)
			return s_t[i].b;
	return 0;
}



// ---- Test set-up: weapons and pickups ------------------------------------------------------

void CCoopManager::TestGive(int nPlayer, const char *szWeapon)
{
	int n = nPlayer - 1;
	CPlayer *pP = GetPlayer(n == 0 ? GetP1Id() : m_players[n].id);
	if (!pP || !szWeapon || !szWeapon[0])
	{
		CoopTrack("give: no player %d or no weapon name", nPlayer);
		return;
	}
	int nId = m_pGame->GetWeaponSystemEx()->GetWeaponClassIDByName(szWeapon);
	if (nId < 0)
	{
		CoopTrack("give: unknown weapon '%s'", szWeapon);
		return;
	}
	// slots full: one of the others goes
	for (int i = 0; i < PLAYER_MAX_WEAPONS && !CoopCarries(pP, nId) && pP->CountAvaliableWeapons() >= 4; i++)
		if (pP->m_vWeaponSlots[i])
			pP->MakeWeaponAvailable(pP->m_vWeaponSlots[i], false);
	pP->MakeWeaponAvailable(nId, true);
	pP->SelectWeapon(nId);
	CoopTrack("give: player %d got %s (weapon %d), %d weapon(s) now", nPlayer, szWeapon, nId, pP->CountAvaliableWeapons());
}

// Fills the weapon slots: no weapon can be taken without dropping one.
void CCoopManager::TestFill(int nPlayer)
{
	int n = nPlayer - 1;
	CPlayer *pP = GetPlayer(n == 0 ? GetP1Id() : m_players[n].id);
	if (!pP)
	{
		CoopTrack("fill: no player %d", nPlayer);
		return;
	}
	static const char *s_w[] = { "Machete", "Falcon", "MP5", "Shotgun", "AG36", "M4", "SniperRifle", "OICW", "Rocket", 0 };
	// The game lets a player carry 4 weapons; the 5th needs one dropped (more would be an impossible inventory).
	for (int i = 0; s_w[i] && pP->CountAvaliableWeapons() < 4; i++)
	{
		int nId = m_pGame->GetWeaponSystemEx()->GetWeaponClassIDByName(s_w[i]);
		if (nId >= 0)
			pP->MakeWeaponAvailable(nId, true);
	}
	// (a player with weapons has one in hand; P1 stood there with empty hands and full slots, b246)
	for (int i = 0; i < PLAYER_MAX_WEAPONS && pP->GetSelectedWeaponId() < 0; i++)
		if (pP->m_vWeaponSlots[i])
			pP->SelectWeapon(pP->m_vWeaponSlots[i]);
	CoopTrack("fill: player %d carries %d weapon(s) (the limit is 4)", nPlayer, pP->CountAvaliableWeapons());
}

// A weapon pickup the player does not have yet, moved 1.2 m in front of them.
void CCoopManager::TestPlace(int nPlayer)
{
	int n = nPlayer - 1;
	CPlayer *pP = GetPlayer(n == 0 ? GetP1Id() : m_players[n].id);
	if (!pP)
	{
		CoopTrack("place: no player %d", nPlayer);
		return;
	}
	IEntity *pMe = pP->GetEntity();
	Vec3 vMe = pMe->GetPos();
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	IEntityItPtr pIt = pES->GetEntityIterator();
	IEntity *pE, *pBest = 0;
	float fBest = 1e12f;
	const char *szBestW = "";
	while ((pE = pIt->Next()) != 0)
	{
		const char *szCls = pE->GetEntityClassName();
		if (pE->IsGarbage() || pE->IsHidden() || !szCls || !strstr(szCls, "ickup") || !pE->GetScriptObject())
			continue;
		const char *szW = 0;
		if (!pE->GetScriptObject()->GetValue("weapon", szW) || !szW || !szW[0])
			continue;
		int nId = m_pGame->GetWeaponSystemEx()->GetWeaponClassIDByName(szW);
		bool bOwned = false;
		for (int i = 0; i < PLAYER_MAX_WEAPONS && nId >= 0; i++)
			if (pP->m_vWeaponSlots[i] == nId)
				bOwned = true;
		if (nId < 0 || bOwned)
			continue;
		float d = (pE->GetPos() - vMe).len2();
		if (d < fBest) { fBest = d; pBest = pE; szBestW = szW; }
	}
	if (!pBest)
	{
		CoopTrack("place: player %d: no weapon pickup they do not have in this level", nPlayer);
		return;
	}
	Vec3 vA = (n == 0 && m_pGame->m_pClient) ? m_pGame->m_pClient->m_PlayerProcessingCmd.GetDeltaAngles() : m_players[n].cmd.GetDeltaAngles();
	float fY = DEG2RAD(vA.z);
	Vec3 vPos;
	// Lying on the ground 4 m ahead (the player walks onto it, as in the game), or in the next
	// direction with level ground and a free way (b246: it landed on a roof 2 m up).
	IPhysicalWorld *pW = m_pGame->GetSystem()->GetIPhysicalWorld();
	for (int k = 0; k <= 8; k++)
	{
		float fA = fY + (k < 8 ? ((k & 1) ? 1.0f : -1.0f) * ((k + 1) / 2) * DEG2RAD(45.0f) : 0.0f);
		Vec3 vDir(sinf(fA), -cosf(fA), 0.0f);
		vPos = vMe + vDir * 4.0f;
		vPos.z = vMe.z + 0.2f;
		if (k == 8 || !pW)
		{
			// (nothing better: straight ahead, if that is no water)
			Vec3 vW = vPos;
			if (m_pGame->GetSystem()->GetI3DEngine()->GetWaterLevel(&vW) <= vMe.z - 0.8f)
				break;
			s_plEnt[n] = 0;
			s_placedW[n] = 0;
			CoopTrack("place: player %d: only water around them, no pickup placed", nPlayer);
			return;
		}
		const int nTypes = ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid;
		ray_hit hit;
		if (pW->RayWorldIntersection(vectorf(vMe + Vec3(0, 0, 1.0f)), vectorf(vDir * 4.3f), nTypes, rwi_stop_at_pierceable, &hit, 1, pMe->GetPhysics()))
			continue;
		// (and nothing low to walk against: player 4 stopped 2 m before it, b251)
		if (pW->RayWorldIntersection(vectorf(vMe + Vec3(0, 0, 0.45f)), vectorf(vDir * 4.3f), nTypes, rwi_stop_at_pierceable, &hit, 1, pMe->GetPhysics()))
			continue;
		if (!pW->RayWorldIntersection(vectorf(vPos + Vec3(0, 0, 0.8f)), vectorf(Vec3(0, 0, -2.0f)), nTypes, rwi_stop_at_pierceable, &hit, 1, pMe->GetPhysics()))
			continue;
		vPos.z = hit.pt.z + 0.2f;
		{
			// (not in the sea: build 351 laid it over the water at Fort's cabana, both players
			// swam then and a swimmer swaps nothing)
			Vec3 vW = vPos;
			if (m_pGame->GetSystem()->GetI3DEngine()->GetWaterLevel(&vW) > hit.pt.z + 0.5f)
				continue;
		}
		break;
	}
	{
		// one that was taken before lies there again (it is hidden and cannot be picked otherwise)
		char szCode[200];
		_snprintf(szCode, sizeof(szCode), "local e = System:GetEntity(%d); if (e and e.GetState and e:GetState() ~= \"Active\") then e:GotoState(\"Active\"); Coop_Log(\"place: used pickup made active again\"); end", (int)pBest->GetId());
		szCode[sizeof(szCode) - 1] = 0;
		RunScript(szCode);
	}
	pBest->SetPos(vPos);
	s_plEnt[n] = pBest->GetId();
	s_placedW[n] = m_pGame->GetWeaponSystemEx()->GetWeaponClassIDByName(szBestW);
	CoopTrack("place: pickup %s (weapon %s) moved %.0f m to lie 4 m in front of player %d", pBest->GetName(), szBestW, sqrtf(fBest), nPlayer);
}

// ---- Self-tests (coop_selftest=tag|drop|binds in coop_settings.cfg) -------------------------
// One PASS / FAIL / SKIPPED line per step in coop_tracker.log ("SELFTEST ..."). The steps use the
// tester queue; the buttons go through the normal pad path with each player's own binding.
static void SelfAddStep(int nKind, int nPlayer, unsigned int nMask, float fSec, float fWait, const char *szText = 0)
{
	float fNowT = CoopSeconds();
	SSimStep st;
	memset(&st, 0, sizeof(st));
	st.fAt = s_fSimEnd > fNowT ? s_fSimEnd : fNowT;
	st.nKind = nKind; st.nPlayer = nPlayer; st.nMask = nMask; st.fSec = fSec;
	if (szText)
		strncpy(st.szTarget, szText, sizeof(st.szTarget) - 1);
	s_sim.push_back(st);
	s_fSimEnd = st.fAt + fWait;
}

static void SelfAddStepStick(int nPlayer, float lx, float ly, float fSec, float fWait)
{
	float fNowT = CoopSeconds();
	SSimStep st;
	memset(&st, 0, sizeof(st));
	st.fAt = s_fSimEnd > fNowT ? s_fSimEnd : fNowT;
	st.nKind = 0; st.nPlayer = nPlayer; st.nMask = 0; st.fSec = fSec;
	st.st[0] = lx; st.st[1] = ly;
	s_sim.push_back(st);
	s_fSimEnd = st.fAt + fWait;
}

static void SelfResult(const char *szTest, int nPlayer, int nKind, const char *szFmt, ...)
{
	char szMsg[480];
	va_list va;
	va_start(va, szFmt);
	_vsnprintf(szMsg, sizeof(szMsg), szFmt, va);
	va_end(va);
	szMsg[sizeof(szMsg) - 1] = 0;
	static const char *s_k[3] = { "PASS", "FAIL", "SKIPPED" };
	if (nKind == 0) s_stPass++; else if (nKind == 1) s_stFail++; else s_stSkip++;
	if (nPlayer > 0)
		CoopTrack("SELFTEST %s P%d: %s - %s", szTest, nPlayer, s_k[nKind], szMsg);
	else
		CoopTrack("SELFTEST %s: %s - %s", szTest, s_k[nKind], szMsg);
}

bool CCoopManager::CoopCarries(CPlayer *pP, int nWeapon)
{
	for (int i = 0; i < PLAYER_MAX_WEAPONS; i++)
		if (nWeapon > 0 && pP->m_vWeaponSlots[i] == nWeapon)
			return true;
	return false;
}

// The pickups of one weapon within fR metres (by the weapon they give, not by counting entities).
static void CoopWeaponPickups(CXGame *pGame, IEntity *pMe, int nWeapon, float fR, std::vector<EntityId> &out)
{
	out.clear();
	IEntityItPtr pIt = pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		const char *szCls = pE->GetEntityClassName(), *szW = 0;
		if (pE->IsGarbage() || !szCls || !strstr(szCls, "ickup") || !pE->GetScriptObject() || !pE->GetScriptObject()->GetValue("weapon", szW) || !szW)
			continue;
		if ((pE->GetPos() - pMe->GetPos()).len2() < fR * fR && pGame->GetWeaponSystemEx()->GetWeaponClassIDByName(szW) == nWeapon)
			out.push_back(pE->GetId());
	}
}

// The pickup of the dropped weapon: one that was not there before.
static IEntity *CoopNewPickup(CXGame *pGame, IEntity *pMe, int nWeapon, const std::vector<EntityId> &before)
{
	std::vector<EntityId> now;
	CoopWeaponPickups(pGame, pMe, nWeapon, 20.0f, now);
	for (size_t i = 0; i < now.size(); i++)
		if (std::find(before.begin(), before.end(), now[i]) == before.end())
			return pGame->GetSystem()->GetIEntitySystem()->GetEntity(now[i]);
	return 0;
}

void CCoopManager::RouteEye(int nSlot, Vec3 &vEye) const
{
	if (s_dwLastCamAt[nSlot] && GetTickCount() - s_dwLastCamAt[nSlot] < 500)
		vEye = s_vLastCam[nSlot];
}

// Self-test "mix": the cases are in CoopMix.cpp. Step 1 = everybody up and back to the start.
void CCoopManager::AddMixTest()
{
	int nLast = 0, nPlayers = GetPlayerCount();
	for (int n = 2; n <= COOP_MAX_PLAYERS; n++)
		if (m_players[n - 1].bActive)
			nLast = n;
	const float fRevive = coop_revive_time->GetFVal();
	#define MIX(n, nStep, fWait) SelfAddStep(7, n, CHK_MIX | ((nStep) << 16), 0, fWait)
	for (int n = 1; n <= COOP_MAX_PLAYERS; n++)
		if (m_players[n - 1].bActive)
			SelfAddStep(9, n, 0, 0, 0.8f, "MP5");
	SeatsEverybodyOut();                       // (Fort starts in a boat)
	MIX(1, 0, 0.1f);
	for (int k = 0; k < 2; k++)                // down on a ladder: a partner, then player 1
	{
		int n = k ? 1 : nLast;
		MIX(1, 1, 1.5f);
		MIX(n, 10, 0.4f);
		MIX(n, 11, 2.5f);
		MIX(n, 12, 2.0f);
		MIX(n, 13, 0.2f);
	}
	MIX(1, 1, 1.5f);                           // BACK from a ladder, BACK to somebody on a ladder
	MIX(nLast, 10, 0.5f);
	MIX(nLast, 14, 1.5f);
	MIX(nLast, 15, 0.2f);
	MIX(1, 1, 1.5f);
	MIX(1, 10, 0.3f);
	MIX(nLast, 16, 0.3f);
	MIX(1, 1, 1.5f);                           // leaves the game at the wheel, joins again
	MIX(nLast, 20, 1.0f);
	MIX(nLast, 21, 2.5f);
	MIX(nLast, 22, 1.5f);
	MIX(nLast, 23, 4.0f);
	MIX(nLast, 24, 0.2f);
	for (int k = 0; k < 2; k++)                // player 1 is down and moved by a cutscene, by an event
	{
		MIX(1, 1, 1.5f);
		MIX(1, 30, 2.5f);
		MIX(1, 31 + k, 1.8f);
		MIX(1, 33 + k, 0.2f);
	}
	MIX(1, 1, 1.5f);                           // the co-op screen open while somebody bleeds out
	MIX(nLast, 30, 2.0f);
	MIX(nLast, 40, 0.5f);
	MIX(nLast, 41, 0.6f);
	MIX(nLast, 42, 1.5f);
	MIX(1, 1, 1.5f);                           // options changed while down, then revived
	MIX(nLast, 30, 2.0f);
	MIX(nLast, 45, 0.6f);
	MIX(nLast, 46, 0.2f);
	MIX(nLast, 50, 0.8f);
	SelfAddStep(6, 1, COOP_ACT_USE, fRevive + 1.0f, fRevive + 2.5f);
	MIX(nLast, 54, 0.2f);
	MIX(1, 1, 1.5f);                           // leaves by the co-op screen while down
	MIX(nLast, 30, 2.0f);
	MIX(nLast, 47, 1.5f);
	MIX(nLast, 23, 4.0f);
	for (int k = 0; k < 2; k++)                // a checkpoint, a cutscene in the middle of a revive
	{
		MIX(1, 1, 1.5f);
		MIX(nLast, 30, 2.5f);
		MIX(nLast, 50, 0.8f);
		SelfAddStep(6, 1, COOP_ACT_USE, 1.6f, 1.0f);
		MIX(nLast, 51 + k, 2.0f);
		MIX(nLast, 53, 0.2f);
	}
	if (nPlayers > 2)                          // the helper goes down in the middle of a revive
	{
		MIX(1, 1, 1.5f);
		MIX(nLast, 30, 2.5f);
		MIX(nLast, 50, 0.8f);
		SelfAddStep(6, 1, COOP_ACT_USE, 1.6f, 1.0f);
		MIX(nLast, 55, 1.0f);
		MIX(nLast, 56, 0.2f);
	}
	MIX(1, 1, 1.5f);                           // a weapon under a downed player
	MIX(nLast, 30, 2.0f);
	MIX(nLast, 60, 1.5f);
	for (int k = 0; k < 2; k++)                // binoculars at a mounted gun, down there
	{
		int n = k ? 1 : nLast;
		MIX(1, 1, 1.5f);
		MIX(n, 70, 0.6f);
		MIX(n, 71, 0.2f);
		MIX(n, 30, 2.0f);
		MIX(n, 72, 2.0f);
		MIX(n, 73, 0.2f);
	}
	for (int k = 0; k < 2; k++)                // hit while flying a glider: a partner, then player 1
	{
		int n = k ? 1 : nLast;
		MIX(1, 1, 1.5f);
		MIX(n, 80, 1.5f);
		MIX(n, 81, 1.5f);
		MIX(n, 82, 0.6f);
		MIX(n, 83, 3.0f);
		MIX(n, 84, 2.5f);
		MIX(n, 85, 0.2f);
	}
	MIX(1, 1, 1.5f);                           // a cutscene while a boat revives a swimmer
	MIX(nLast, 90, 1.5f);
	MIX(nLast, 91, 1.5f);
	MIX(nLast, 92, 0.8f);
	MIX(nLast, 30, 2.0f);
	SelfAddStep(6, 1, COOP_ACT_USE, 1.6f, 1.0f);
	MIX(nLast, 93, 1.5f);
	MIX(nLast, 94, 0.2f);
	MIX(1, 1, 1.0f);
	MIX(nLast, 95, 0.2f);
	MIX(1, 99, 1.0f);
	#undef MIX
}

void CCoopManager::StartSelfTest(const char *szMode)
{
	if (szMode && strnicmp(szMode, "route", 5) == 0 && (!szMode[5] || szMode[5] == ':'))
	{
		RouteStart(szMode[5] ? szMode + 6 : "");
		return;
	}
	if (szMode && strnicmp(szMode, "online", 6) == 0 && (!szMode[6] || szMode[6] == ':' || szMode[6] == ' '))
	{
		NetTestStart(szMode[6] == ':' ? szMode + 7 : "");
		return;
	}
	if (szMode && strnicmp(szMode, "own", 3) == 0 && (!szMode[3] || szMode[3] == ' '))
	{
		CoopNetTestOwn();
		return;
	}
	if (szMode && stricmp(szMode, "loads") == 0)
	{
		LoadTestStart();
		return;
	}
	if (szMode && stricmp(szMode, "saves") == 0)
	{
		SaveTestStart();
		return;
	}
	if (SelfTestWait(szMode))
		return;
	s_stPass = s_stFail = s_stSkip = 0;
	s_stTagged = 0;
	_snprintf(s_stMode, sizeof(s_stMode), "%s", szMode ? szMode : "");
	s_stMode[sizeof(s_stMode) - 1] = 0;
	for (char *c = s_stMode; *c; c++) *c = (char)tolower((unsigned char)*c);
	if (strcmp(s_stMode, "dropin") == 0 || strcmp(s_stMode, "slots") == 0 || strcmp(s_stMode, "pictures") == 0 || strcmp(s_stMode, "shared") == 0 || strcmp(s_stMode, "scene") == 0 || strcmp(s_stMode, "vote") == 0 || strcmp(s_stMode, "place") == 0)
	{
		JoinTestStart(s_stMode);
		return;
	}
	if (strcmp(s_stMode, "chat") == 0)
	{
		CoopChatTestStart();
		return;
	}
	if (strcmp(s_stMode, "skins") == 0)
	{
		SkinTestStart();
		return;
	}
	if (strcmp(s_stMode, "profiles") == 0 || strcmp(s_stMode, "results") == 0)
	{
		ProfileTestStart(strcmp(s_stMode, "results") == 0);
		return;
	}
	// Buttons of a player without a controller go to the one with their number: not if that is somebody else's.
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
			if (j != i && (i == 0 || m_players[i].bActive) && !m_players[i].bRemote && m_players[i].nPad < 0 && m_players[j].bActive && !m_players[j].bRemote && m_players[j].nPad == i)
			{
				CoopTrack("SELFTEST %s: SKIPPED - player %d has no controller and controller %d is player %d's: the test would press player %d's buttons (set coop_pad_p1 to 1, coop_pad_p2 to 2 ...)",
					s_stMode, i + 1, i + 1, j + 1, j + 1);
				return;
			}
	CoopTrack("SELFTEST %s: started (%d player(s) in the game)", s_stMode, GetPlayerCount());
	if (strcmp(s_stMode, "tag") != 0 && strcmp(s_stMode, "drop") != 0 && strcmp(s_stMode, "binds") != 0 && strcmp(s_stMode, "sight") != 0 && strcmp(s_stMode, "hint") != 0 && strcmp(s_stMode, "pickup") != 0 && strcmp(s_stMode, "controls") != 0 && strcmp(s_stMode, "remap") != 0 && strcmp(s_stMode, "menu") != 0 && strcmp(s_stMode, "pages") != 0 &&
		strcmp(s_stMode, "ammo") != 0 && strcmp(s_stMode, "heal") != 0 && strcmp(s_stMode, "ff") != 0 && strcmp(s_stMode, "weapons") != 0 && strcmp(s_stMode, "bodies") != 0 && strcmp(s_stMode, "respawn") != 0 && strcmp(s_stMode, "seats") != 0 && strcmp(s_stMode, "gunseat") != 0 && strcmp(s_stMode, "mix") != 0 && strcmp(s_stMode, "ladder") != 0 && strcmp(s_stMode, "swim") != 0 && strcmp(s_stMode, "hud") != 0 && strcmp(s_stMode, "gun") != 0 && strcmp(s_stMode, "pads") != 0 && strcmp(s_stMode, "join") != 0 && strcmp(s_stMode, "team") != 0)
	{
		SelfResult(s_stMode, 0, 2, "unknown self-test (use tag, drop, binds, sight, hint, pickup, controls, remap, menu, pages, ammo, ff, hud, gun, pads, join or team = the last six, weapons, bodies, respawn, seats, gunseat, mix, ladder, swim, dropin, slots, pictures, shared, scene, skins, profiles, results, chat)");
		return;
	}
	if (strcmp(s_stMode, "menu") == 0 || strcmp(s_stMode, "pages") == 0)
	{
		MenuSelfTestStart(strcmp(s_stMode, "pages") == 0);
		return;
	}
	{
		static const char *s_parts[] = { "ammo", "heal", "ff", "hud", "gun", "pads", "join", 0 };
		bool bAny = false;
		for (int i = 0; s_parts[i]; i++)
			if (strcmp(s_stMode, "team") == 0 || strcmp(s_stMode, s_parts[i]) == 0)
			{
				TeamTestAdd(s_parts[i]);
				bAny = true;
			}
		if (bAny)
		{
			SelfAddStep(7, 0, CHK_SUMMARY, 0, 0.1f);
			return;
		}
	}
	if (strcmp(s_stMode, "respawn") == 0)
	{
		// the option off (default): bleeding out = checkpoint; on: back with the team after 60 s
		int nLast = 0;
		for (int n = 2; n <= COOP_MAX_PLAYERS; n++)
			if (m_players[n - 1].bActive)
				nLast = n;
		if (!nLast)
		{
			SelfResult("respawn", 0, 2, "needs two players or more");
			return;
		}
		SelfAddStep(7, 1, CHK_RESPAWN, 0, 0.5f);                          // the defaults
		SelfAddStep(7, nLast, CHK_RESPAWN | (1 << 16), 0, 0.5f);          // off: down
		SelfAddStep(7, nLast, CHK_RESPAWN | (2 << 16), 0, 2.0f);          // the restart is announced (and called off)
		for (int k = 0; k < 2; k++)
		{
			int n = k ? 1 : nLast;                                        // a partner, then player 1
			SelfAddStep(9, n, 0, 0, 0.6f, "Falcon");
			SelfAddStep(9, n, 0, 0, 1.3f, "MP5");
			SelfAddStep(7, n, CHK_RESPAWN | (3 << 16), 0, 0.5f);          // on: down
			SelfAddStep(7, n, CHK_RESPAWN | (4 << 16), 0, 0.1f);          // bled out, waits
			SelfAddStep(7, n, CHK_RESPAWN | (5 << 16), 0, 1.5f);          // back after 60 s
			SelfAddStep(7, n, CHK_RESPAWN | (6 << 16), 0, 2.7f);          // armed, next to somebody (then the protection ends)
			SelfAddStep(3, n, 1, 0, 0.3f);                                // an enemy in front of them
			SelfAddStep(12, n, 0, 0, 0.6f);
			SelfAddStep(7, n, CHK_WPN_PRE, 0, 0.1f);
			SelfAddStep(7, n, CHK_RESPAWN | (9 << 16), 0, 0.5f);   // (another PC hears of the filled clip)
			SelfAddStep(6, n, COOP_ACT_FIRE, 0.6f, 1.2f);
			SelfAddStep(7, n, CHK_RESPAWN | (8 << 16), 0, 0.1f);          // fired, the enemy was hurt
			SelfAddStepStick(n, 0, 1.0f, 0.9f, 1.1f);
			SelfAddStep(7, n, CHK_RESPAWN | (10 << 16), 0, 0.1f);         // walked
			SelfAddStep(6, n, COOP_ACT_WEAPON, 0.1f, 1.2f);
			SelfAddStep(7, n, CHK_RESPAWN | (11 << 16), 0, 0.3f);         // other weapon in hand
			SelfAddStep(7, n, CHK_RESPAWN | (12 << 16), 0, 3.5f);         // down once more, a teammate comes
			SelfAddStep(7, n, CHK_RESPAWN | (13 << 16), 0, 0.6f);
			int nMate = n == 1 ? nLast : 1;
			SelfAddStep(6, nMate, COOP_ACT_USE, coop_revive_time->GetFVal() + 1.0f, coop_revive_time->GetFVal() + 1.8f);
			SelfAddStep(7, n, CHK_RESPAWN | (14 << 16), 0, 0.5f);         // revived by them
		}
		// what can happen during the wait
		#define RESPAWN_CASE(n, nCase, fWait) SelfAddStep(7, n, CHK_RESPAWN | (15 << 16) | ((nCase) << 20), 0, fWait)
		for (int k = 0; k < 3; k++)                                       // a checkpoint, a cutscene, the option switched off
			for (int n = nLast; n > 0; n = (n == nLast && k < 2) ? 1 : 0)
			{
				SelfAddStep(7, n, CHK_RESPAWN | (3 << 16), 0, 0.5f);
				SelfAddStep(7, n, CHK_RESPAWN | (4 << 16), 0, 0.5f);
				RESPAWN_CASE(n, k == 2 ? 2 : k, k == 2 ? 3.2f : 1.5f);
				RESPAWN_CASE(n, k == 2 ? 4 : 3, 0.5f);
			}
		RESPAWN_CASE(nLast, 5, 0.5f);                                     // all but player 1 at once
		RESPAWN_CASE(nLast, 6, 1.5f);
		RESPAWN_CASE(nLast, 7, 0.5f);
		SelfAddStep(7, nLast, CHK_RESPAWN | (3 << 16), 0, 0.5f);          // leaves while waiting, joins again
		SelfAddStep(7, nLast, CHK_RESPAWN | (4 << 16), 0, 0.5f);
		RESPAWN_CASE(nLast, 8, 1.0f);
		RESPAWN_CASE(nLast, 9, 3.0f);
		RESPAWN_CASE(nLast, 10, 0.5f);
		#undef RESPAWN_CASE
		SelfAddStep(7, 1, CHK_RESPAWN | (7 << 16), 0, 0.1f);              // the settings as they were
		SelfAddStep(7, 0, CHK_SUMMARY, 0, 0.1f);
		return;
	}
	if (strcmp(s_stMode, "seats") == 0)
	{
		// bled out at a mounted gun, as a rider, on foot while a teammate drives (respawn after 6 s here)
		int nLast = 0;
		for (int n = 2; n <= COOP_MAX_PLAYERS; n++)
			if (m_players[n - 1].bActive)
				nLast = n;
		if (!nLast)
		{
			SelfResult("seats", 0, 2, "needs two players or more");
			return;
		}
		#define SEATS_STEP(n, nStep, nKind, fWait) SelfAddStep(7, n, CHK_SEATS | ((nStep) << 16) | ((nKind) << 20), 0, fWait)
		SelfAddStep(9, 1, 0, 0, 1.0f, "MP5");
		SelfAddStep(9, nLast, 0, 0, 1.0f, "MP5");
		SEATS_STEP(1, 10, 0, 2.5f);            // (Fort starts in a boat) everybody out
		SEATS_STEP(nLast, 0, 0, 0.3f);         // settings, places
		SEATS_STEP(nLast, 1, 0, 1.0f);         // at a mounted gun
		SEATS_STEP(nLast, 2, 0, 0.5f);         // down there
		SEATS_STEP(nLast, 3, 0, 2.5f);         // bled out, back
		SEATS_STEP(nLast, 4, 0, 0.3f);
		for (int nKind = 0; nKind < 2; nKind++)        // a car, a boat
			for (int nWho = 0; nWho < 2; nWho++)       // the last player rides with player 1; player 1 is out while player 2 drives
			{
				int nOut = nWho ? 1 : nLast;
				SEATS_STEP(1, 10, nKind, 2.5f);                // out of what the last case left them in
				SEATS_STEP(nWho ? 2 : 1, 5, nKind, 3.0f);      // everyone beside the vehicle
				SEATS_STEP(nWho ? 2 : 1, 6, nKind, 2.5f);      // the driver
				SEATS_STEP(nWho ? 2 : 1, 7, nKind, 2.5f);      // the others
				SEATS_STEP(nWho ? 2 : 1, 8, nKind, 0.3f);      // all where they should be?
				SEATS_STEP(nOut, 2, nKind, 0.5f);
				SEATS_STEP(nOut, 3, nKind, 3.0f);
				SEATS_STEP(nOut, 9, nKind, 0.3f);              // back aboard (player 1: beside it)
				SEATS_STEP(nOut, 10, nKind, 2.5f);             // everybody out
				SEATS_STEP(nOut, 11, nKind, 0.1f);
				SelfAddStep(6, nOut, COOP_ACT_FIRE, 0.6f, 1.2f);
				SEATS_STEP(nOut, 12, nKind, 0.3f);             // armed, fires
			}
		SEATS_STEP(1, 13, 0, 0.5f);            // settings and places as they were
		#undef SEATS_STEP
		SelfAddStep(7, 0, CHK_SUMMARY, 0, 0.1f);
		return;
	}
	if (strcmp(s_stMode, "gunseat") == 0)
	{
		// the Buggy's minigun seat (needs a Buggy in the level: Fort, Boat, Rebellion; 2 players or more)
		int nLast = 0;
		for (int n = 2; n <= COOP_MAX_PLAYERS; n++)
			if (m_players[n - 1].bActive)
				nLast = n;
		if (!nLast)
		{
			SelfResult("gunseat", 0, 2, "needs two players or more");
			return;
		}
		#define GUN_STEP(n, nStep, fWait) SelfAddStep(7, n, CHK_SEATS | ((nStep) << 16) | (2 << 20), 0, fWait)
		SelfAddStep(9, 1, 0, 0, 1.0f, "MP5");
		GUN_STEP(1, 10, 2.5f);                 // everybody out
		GUN_STEP(nLast, 0, 0.3f);              // settings, places
		GUN_STEP(1, 1, 3.0f);                  // everyone beside the Buggy
		GUN_STEP(1, 2, 2.5f);                  // player 1 drives
		GUN_STEP(1, 3, 2.5f);                  // the others get in (the 4th one takes the gun seat)
		GUN_STEP(1, 4, 1.0f);                  // who sits where, picture
		GUN_STEP(1, 5, 0.1f);
		SelfAddStep(6, 1, COOP_ACT_FIRE, 0.6f, 1.2f);
		GUN_STEP(1, 6, 0.3f);                  // the driver fires only without a gunner
		if (nLast < 4)
			SelfAddStep(6, nLast, COOP_ACT_SPRINT, 0.15f, 1.5f);    // the seat change button
		GUN_STEP(nLast, 7, 1.0f);              // at the gun: the gunner has the weapon, the driver none; picture
		GUN_STEP(nLast, 8, 0.1f);
		SelfAddStep(6, 1, COOP_ACT_FIRE, 0.6f, 1.2f);
		SelfAddStep(6, nLast, COOP_ACT_FIRE, 0.6f, 1.2f);
		GUN_STEP(nLast, 9, 0.3f);              // only the gunner fired
		if (nLast == 2)
		{
			SelfAddStep(6, nLast, COOP_ACT_SPRINT, 0.15f, 1.5f);    // and back
			GUN_STEP(nLast, 14, 0.3f);
			SelfAddStep(6, nLast, COOP_ACT_SPRINT, 0.15f, 1.5f);    // to the gun again
			GUN_STEP(nLast, 7, 0.5f);
		}
		GUN_STEP(nLast, 12, 3.0f);             // down at the gun
		GUN_STEP(nLast, 15, 0.5f);             // the gun is free, the driver has it; revived
		for (int k = 0; k < 18; k++)           // the look of the seat: 6 candidates, 3 calls each (player 1 takes the pictures)
			GUN_STEP(nLast, 11, 1.8f);
		GUN_STEP(1, 10, 2.5f);                 // everybody out
		GUN_STEP(1, 13, 0.5f);                 // settings and places as they were
		#undef GUN_STEP
		SelfAddStep(7, 0, CHK_SUMMARY, 0, 0.1f);
		return;
	}
	if (strcmp(s_stMode, "ladder") == 0 || strcmp(s_stMode, "swim") == 0)
	{
		// (the cases are in CoopMix.cpp)
		bool bSwim = strcmp(s_stMode, "swim") == 0;
		#define MIX(n, nStep, fWait) SelfAddStep(7, n, CHK_MIX | ((nStep) << 16), 0, fWait)
		MIX(1, 0, 0.1f);
		for (int n = 1; n <= COOP_MAX_PLAYERS; n++)
		{
			if (n > 1 && !m_players[n - 1].bActive)
				continue;
			MIX(1, 1, 1.5f);
			if (bSwim)
			{
				MIX(n, 103, 0.5f);
				MIX(n, 104, 1.2f);
				MIX(n, 105, 0.5f);
				MIX(n, 104, 0.1f);
				SelfAddStep(6, n, COOP_ACT_JUMP, 1.2f, 1.1f);
				MIX(n, 107, 0.3f);
			}
			else
			{
				SelfAddStep(9, n, 0, 0, 0.8f, "MP5");
				MIX(n, 100, 1.0f);
				MIX(n, 110, 0.1f);
				SelfAddStepStick(n, 0, 1.0f, 0.8f, 1.0f);
				MIX(n, 101, 0.1f);
				SelfAddStep(6, n, COOP_ACT_JUMP, 0.1f, 2.5f);
				MIX(n, 102, 0.1f);
				MIX(n, 108, 0.3f);
				SelfAddStepStick(n, 0, 1.0f, 1.5f, 1.6f);
				MIX(n, 109, 0.1f);
			}
		}
		MIX(1, 99, 1.0f);
		#undef MIX
		SelfAddStep(7, 0, CHK_SUMMARY, 0, 0.1f);
		return;
	}
	if (strcmp(s_stMode, "mix") == 0)
	{
		if (GetPlayerCount() < 2)
			SelfResult("mix", 0, 2, "needs two players or more");
		else
		{
			AddMixTest();
			SelfAddStep(7, 0, CHK_SUMMARY, 0, 0.1f);
		}
		return;
	}
	if (strcmp(s_stMode, "bodies") == 0)
	{
		if (GetPlayerCount() < 2)
		{
			SelfResult("bodies", 0, 2, "needs two players or more");
			return;
		}
		// (check number: step in bits 16-19, kind of fall above 20)
		int nUp = -1;
		for (int nKind = 0; nKind < 5; nKind++)
			for (int n = 1; n <= COOP_MAX_PLAYERS; n++)
			{
				if (!m_players[n - 1].bActive)
					continue;
				if (nUp < 0)
					nUp = n;
				int nK = nKind << 20;
				SelfAddStep(7, n, CHK_BODY | (4 << 16) | nK, 0, nKind == 0 ? 0.05f : 0.6f);   // back to where they were at the start
				if (nKind == 1)
					SelfAddStepStick(n, 0, (n & 1) ? 1.0f : -1.0f, 1.2f, 0.9f);   // hit while still running
				else if (nKind == 2)
					SelfAddStep(6, n, COOP_ACT_CROUCH, 0.1f, 0.8f);
				else if (nKind == 3)
				{
					SelfAddStepStick(n, 0, (n & 1) ? -1.0f : 1.0f, 0.5f, 0.5f);
					SelfAddStep(6, n, COOP_ACT_JUMP, 0.1f, 0.35f);
				}
				SelfAddStep(7, n, CHK_BODY | nK, 0, nKind == 4 ? 0.35f : 3.2f);
				if (nKind == 4)
					SelfAddStep(7, n, CHK_BODY | (1 << 16) | nK, 0, 4.0f);
				SelfAddStep(7, n, CHK_BODY | (2 << 16) | nK, 0, 1.5f);
				SelfAddStep(7, n, CHK_BODY | (3 << 16) | nK, 0, 0.1f);
				SelfAddStep(6, n, COOP_ACT_FIRE, 0.4f, 0.7f);                 // they can shoot again
				SelfAddStep(7, n, CHK_BODY | (5 << 16) | nK, 0, 0.2f);
			}
		for (int n = 1; n <= COOP_MAX_PLAYERS; n++)
			if (m_players[n - 1].bActive)
				SelfAddStep(7, n, CHK_BODY | (4 << 16) | (5 << 20), 0, 0.3f);
		for (int nStep = 0; nStep < 4; nStep++)
		{
			if (nStep == 1)
				continue;
			for (int n = nUp + 1; n <= COOP_MAX_PLAYERS; n++)
				if (m_players[n - 1].bActive)
					SelfAddStep(7, n, CHK_BODY | (nStep << 16) | (5 << 20), 0, 0.02f);
			SelfAddStep(7, 0, CHK_BODY | (15 << 16), 0, nStep == 0 ? 3.2f : 1.5f);      // (only the wait)
		}
		for (int n = nUp + 1; n <= COOP_MAX_PLAYERS; n++)
			if (m_players[n - 1].bActive)
			{
				SelfAddStep(6, n, COOP_ACT_FIRE, 0.4f, 0.7f);
				SelfAddStep(7, n, CHK_BODY | (5 << 16) | (5 << 20), 0, 0.1f);
			}
		SelfAddStep(7, 0, CHK_SUMMARY, 0, 0.1f);
		return;
	}
	if (strcmp(s_stMode, "weapons") == 0)
	{
		// every player fires every weapon at an enemy held in front of them
		for (int n = 1; n <= COOP_MAX_PLAYERS; n++)
		{
			if (!GetPlayer(n == 1 ? GetP1Id() : (m_players[n - 1].bActive ? m_players[n - 1].id : 0)))
				continue;
			s_wpHome[n - 1] = GetPlayer(n == 1 ? GetP1Id() : m_players[n - 1].id)->GetEntity()->GetPos();
			for (int w = 0; s_wpNames[w]; w++)
			{
				SelfAddStep(7, n, CHK_WPN_HOME, 0, 0.3f);
				SelfAddStep(3, n, 1, 0, 0.3f);               // (a living one each time)
				SelfAddStep(9, n, 0, 0, 1.3f, s_wpNames[w]);
				SelfAddStep(12, n, 0, 0, 0.5f);
				SelfAddStep(7, n, CHK_WPN_PRE, 0, 0.1f, s_wpNames[w]);
				if (strcmp(s_wpNames[w], "SniperRifle") == 0)
				{
					// (from the hip it does not shoot straight: through the scope)
					SelfAddStep(6, n, COOP_ACT_AIM, 1.5f, 1.0f);
					SelfAddStep(6, n, COOP_ACT_FIRE | 0x100, 0.6f, 1.3f);
				}
				else
					SelfAddStep(6, n, COOP_ACT_FIRE, 0.6f, 1.3f);
				SelfAddStep(7, n, CHK_WPN | (w << 16), 0, 0.1f);
			}
		}
		SelfAddStep(7, 0, CHK_SUMMARY, 0, 0.1f);
		return;
	}
	bool bTag = strcmp(s_stMode, "tag") == 0, bDrop = strcmp(s_stMode, "drop") == 0;
	bool bHome = bDrop || strcmp(s_stMode, "hint") == 0 || strcmp(s_stMode, "pickup") == 0;
	if (strcmp(s_stMode, "remap") == 0)
	{
		if (GetPlayerCount() < 2)
		{
			SelfResult("remap", 0, 2, "needs players 1 and 2 in the game");
			SelfAddStep(7, 0, CHK_SUMMARY, 0, 0.1f);
			return;
		}
		SelfAddStep(9, 1, 0, 0, 0.4f, "Falcon");
		SelfAddStep(9, 2, 0, 0, 0.8f, "Falcon");
		SelfAddStep(7, 2, CHK_RM_SET, 0, 0.3f);                       // player 2: fire on X
		SelfAddStep(0, 2, COOP_PAD_RT, 0.5f, 0.9f);                   // RT no longer fires
		SelfAddStep(7, 2, CHK_RM_RT, 0, 0.1f);
		SelfAddStep(0, 2, COOP_PAD_X, 0.5f, 0.9f);                    // X fires
		SelfAddStep(7, 2, CHK_RM_X, 0, 0.1f);
		SelfAddStep(0, 1, COOP_PAD_RT, 0.5f, 0.9f);                   // player 1's RT still fires
		SelfAddStep(7, 1, CHK_RM_P1, 0, 0.1f);
		SelfAddStep(7, 2, CHK_RM_END, 0, 0.2f);
		SelfAddStep(7, 0, CHK_SUMMARY, 0, 0.1f);
		return;
	}
	if (strcmp(s_stMode, "sight") == 0)
	{
		SelfAddStep(7, 1, CHK_SIGHT, 0, 0.3f);
		SelfAddStep(7, 0, CHK_SUMMARY, 0, 0.1f);
		return;
	}
	if (strcmp(s_stMode, "binds") == 0)
	{
		SelfAddStep(7, 1, CHK_BINDS_SET, 0, 0.6f);
		SelfAddStep(7, 1, CHK_BINDS_CHECK, 0, 0.3f);
		SelfAddStep(7, 0, CHK_SUMMARY, 0, 0.1f);
		return;
	}
	for (int n = 1; n <= COOP_MAX_PLAYERS; n++)
	{
		EntityId id = (n == 1) ? GetP1Id() : (m_players[n - 1].bActive ? m_players[n - 1].id : 0);
		if ((!id || !GetPlayer(id)) && strcmp(s_stMode, "controls") != 0)
		{
			SelfAddStep(7, n, CHK_MSG, 0, 0.05f, bTag ? "tag" : "drop");   // "player not in the game" -> SKIPPED
			continue;
		}
		if (bHome)
		{
			// (where they are now, on land: enemies and walks pushed both into the sea, build 351)
			s_wpHome[n - 1] = GetPlayer(id)->GetEntity()->GetPos();
			SelfAddStep(7, n, CHK_WPN_HOME, 0, 0.5f);
		}
		if (bTag)
		{
			SelfAddStep(5, n, 0, 0, 0.35f);                              // gives the binoculars (set-up)
			for (int nPose = 0; nPose < 3; nPose++)                      // looking level, up, down
			{
				SelfAddStep(3, n, 1 + nPose, 0, 1.0f);                       // fetch an enemy, untagged, and look at it
				SelfAddStep(12, n, 0, 0, 0.6f);                              // aim at the same enemy again
				SelfAddStep(6, n, COOP_ACT_BINOCULARS, 0.15f, 0.4f + 1.6f);  // the player's own binoculars button
				SelfAddStep(7, n, CHK_TAG, 0, 0.3f);
				SelfAddStep(7, n, CHK_LOWER, 0, 1.0f);
			}
		}
		else if (strcmp(s_stMode, "controls") == 0)
		{
			// the controls page of player n, driven by that player's pad: FIRE = X, then START
			SelfAddStep(1, n, 0, 0, 0.8f);                                // open the page
			SelfAddStep(7, n, CHK_CTL_PRE, 0, 0.1f);
			SelfAddStep(0, n, COOP_PAD_A, 0.1f, 0.5f);                    // listen for a button (row: fire)
			SelfAddStep(0, n, COOP_PAD_X, 0.1f, 0.5f);                    // the new button
			SelfAddStep(7, n, CHK_CTL_APPLIED, 0, 0.1f);
			SelfAddStep(0, n, COOP_PAD_START, 0.1f, 0.6f);                // done
			SelfAddStep(7, n, CHK_CTL_LEFT, 0, 0.1f);
			SelfAddStep(7, n, CHK_CTL_SAVED, 0, 0.6f);                    // the screen closed the usual way, the file read
		}
		else if (strcmp(s_stMode, "hint") == 0)
		{
			SelfAddStep(10, n, 0, 0, 0.3f);                              // carry 4 weapons
			SelfAddStep(11, n, 0, 0, 0.3f);                              // a new weapon lies 4 m ahead
			SelfAddStep(15, n, 0, 0, 0.8f);                              // look at it
			SelfAddStep(13, n, 0, 0, 4.4f);                              // walk onto it (left stick), stand there
			SelfAddStep(7, n, CHK_HINT, 0, 0.1f);
			SelfAddStep(6, n, COOP_ACT_WEAPON, 0.9f, 0.4f + 3.0f);       // hold: drop one (it can be picked up again after 1 s)
			SelfAddStep(7, n, CHK_SWAPW_POST, 0, 0.3f);                  // taken while standing still, the old one left down?
		}
		else if (strcmp(s_stMode, "pickup") == 0)
		{
			SelfAddStep(10, n, 0, 0, 0.3f);
			SelfAddStep(7, n, CHK_PICK_PRE, 0, 0.7f);
			SelfAddStep(6, n, COOP_ACT_WEAPON, 0.9f, 0.4f + 1.9f);       // hold: drop it
			SelfAddStep(7, n, CHK_PICK_STAY, 0, 0.1f);                   // not straight back
			SelfAddStepStick(n, 0, -1.0f, 1.0f, 1.8f);                   // step away
			SelfAddStep(7, n, CHK_PICK_MOVE, 0, 2.0f);                   // walk onto it
			SelfAddStep(7, n, CHK_PICK_POST, 0, 0.3f);
		}
		else
		{
			SelfAddStep(7, n, CHK_SWAP_PRE, 0, 0.1f);
			SelfAddStep(6, n, COOP_ACT_WEAPON, 0.1f, 0.4f + 0.9f);       // a tap = next weapon
			SelfAddStep(7, n, CHK_SWAP_POST, 0, 0.1f);
			SelfAddStep(7, n, CHK_DROP_PRE, 0, 0.1f);
			SelfAddStep(6, n, COOP_ACT_WEAPON, 0.9f, 0.4f + 1.9f);       // a hold = drop
			SelfAddStep(7, n, CHK_DROP_POST, 0, 0.4f);
		}
	}
	if (bTag)
	{
		SelfAddStep(7, 0, CHK_KILL, 0, 1.4f);
		SelfAddStep(7, 0, CHK_KILLED, 0, 0.2f);
	}
	SelfAddStep(7, 0, CHK_SUMMARY, 0, 0.1f);
}

// The team tests: shared ammo, the HUD values per view, going down and moving away
// at a mounted gun, a controller taken over, leaving and joining in the game.
static Vec3 s_tmPos[COOP_MAX_PLAYERS];
static int s_tmSlot = -1, s_tmOldPad = -1, s_tmNewPad = -1, s_tmCount = 0;
static bool s_tmOk = false;
static EntityId s_tmOldId = 0;

void CCoopManager::TeamTestAdd(const char *szPart)
{
	if (GetPlayerCount() < 2)
	{
		SelfResult(szPart, 0, 2, "needs two players or more");
		return;
	}
	if (strcmp(szPart, "hud") == 0)
		SelfAddStep(7, 0, CHK_HUD_SET, 0, 4.0f);
	int nLast = 0;
	for (int n = 1; n <= COOP_MAX_PLAYERS; n++)
	{
		if (!m_players[n - 1].bActive)
			continue;
		nLast = n;
		if (strcmp(szPart, "ammo") == 0)
			SelfAddStep(7, n, CHK_AMMO, 0, 0.3f);
		else if (strcmp(szPart, "heal") == 0)
			SelfAddStep(7, n, CHK_HEAL, 0, 0.3f);
		else if (strcmp(szPart, "ff") == 0)
			SelfAddStep(7, n, CHK_FF, 0, 0.3f);
		else if (strcmp(szPart, "hud") == 0)
			SelfAddStep(7, n, CHK_HUD, 0, 0.05f);
		else if (strcmp(szPart, "gun") == 0)
		{
			SelfAddStep(7, n, CHK_GUN_ON, 0, 0.8f);
			SelfAddStep(7, n, CHK_GUN_DOWN, 0, 2.5f);
			SelfAddStep(7, n, CHK_GUN_LYING, 0, 1.5f);      // and revives them
			SelfAddStep(7, n, CHK_GUN_REVIVED, 0, 0.3f);
			SelfAddStep(7, n, CHK_GUN_MOVE, 0, 0.9f);       // on it again, then BACK / T
			SelfAddStep(7, n, CHK_GUN_MOVED, 0, 0.5f);
		}
	}
	if (strcmp(szPart, "pads") == 0)
	{
		SelfAddStep(7, nLast, CHK_PAD_OUT, 0, 2.0f);
		SelfAddStep(7, nLast, CHK_PAD_LOST, 0, 1.0f);       // and START on a free one
		SelfAddStep(7, nLast, CHK_PAD_TAKEN, 0, 1.3f);      // and the stick
		SelfAddStep(7, nLast, CHK_PAD_MOVES, 0, 0.5f);
	}
	else if (strcmp(szPart, "join") == 0)
	{
		SelfAddStep(7, nLast, CHK_LEAVE, 0, 1.5f);
		SelfAddStep(7, nLast, CHK_LEFT, 0, 5.0f);           // and START on their pad
		SelfAddStep(7, nLast, CHK_REJOINED, 0, 0.5f);
		SelfAddStep(7, nLast, CHK_LEAVE_GUN, 0, 1.5f);      // the same from a mounted gun
		SelfAddStep(7, nLast, CHK_LEFT, 1, 5.0f);
		SelfAddStep(7, nLast, CHK_REJOINED, 0, 0.5f);
	}
}

// Runs a Lua test (Coop_TR) and says its result.
int CCoopManager::LuaTestResult(const char *szTest, int nPlayer, const char *szCall, bool bSayPass)
{
	char szCode[256];
	_snprintf(szCode, sizeof(szCode), "g_CoopTR = 1; g_CoopTRText = \"the test stopped with a script error\"; %s", szCall);
	szCode[sizeof(szCode) - 1] = 0;
	RunScript(szCode);
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	int nR = 1;
	const char *sz = 0;
	CoopGetNumber(pSS, "g_CoopTR", nR);
	pSS->GetGlobalValue("g_CoopTRText", sz);
	if (nR != 0 || bSayPass)
		SelfResult(szTest, nPlayer, nR < 0 || nR > 2 ? 1 : nR, "%s", sz ? sz : "?");
	return nR;
}

void CCoopManager::TeamTestCheck(int nCheck, int nPlayer)
{
	int n = nPlayer - 1;
	EntityId idMe = n == 0 ? GetP1Id() : (n > 0 ? m_players[n].id : 0);
	CPlayer *pMe = (n >= 0 && m_players[n].bActive) ? GetPlayer(idMe) : 0;
	IEntity *pEnt = pMe ? pMe->GetEntity() : 0;
	char szCode[512];
	switch (nCheck)
	{
	case CHK_HEAL:
		_snprintf(szCode, sizeof(szCode), "Coop_TestHeal(%d);", nPlayer);
		LuaTestResult("heal", nPlayer, szCode);
		break;
	case CHK_AMMO:
		_snprintf(szCode, sizeof(szCode), "Coop_TestShare(%d);", nPlayer);
		LuaTestResult("ammo", nPlayer, szCode);
		break;
	case CHK_FF:
		_snprintf(szCode, sizeof(szCode), "Coop_TestFF(%d);", nPlayer);
		LuaTestResult("ff", nPlayer, szCode);
		break;
	case CHK_HUD_SET:
		RunScript("if (Coop_TestHudSet) then Coop_TestHudSet(); end");
		break;
	case CHK_HUD:
		_snprintf(szCode, sizeof(szCode), "Coop_TestHudCheck(%d);", nPlayer);
		LuaTestResult("hud", nPlayer, szCode);
		break;
	case CHK_GUN_ON:
	case CHK_GUN_MOVE:
		s_tmOk = false;
		if (!pEnt)
			break;
		if (nCheck == CHK_GUN_ON)
			s_tmPos[n] = pEnt->GetPos();
		if (n == 0)
			m_fNoFollowUntil = Now() + 2.0f;   // (the team stays where it is)
		_snprintf(szCode, sizeof(szCode), "Coop_TestGunOn(%d);", (int)idMe);
		if (LuaTestResult("gun", nPlayer, szCode, false) != 0)
			break;
		s_tmOk = pMe->m_pMountedWeapon != 0;
		if (!s_tmOk)
			SelfResult("gun", nPlayer, 1, "the gun took them but the game does not know it");
		else if (nCheck == CHK_GUN_MOVE)
		{
			m_players[n].fNextTeleport = 0;
			if (n == 0) TeleportP1ToTeammate(); else TeleportToP1(n);
		}
		break;
	case CHK_GUN_DOWN:
		if (!s_tmOk || !pMe)
			break;
		_snprintf(szCode, sizeof(szCode), "local p = System:GetEntity(%d); if (p and p.cnt and GameRules and GameRules.ApplyDamage) then"
			" local g = g_CoopGod; g_CoopGod = 0; g_CoopTestHit = 1; GameRules:ApplyDamage(p, p.cnt.health + p.cnt.armor + 10, \"normal\"); g_CoopTestHit = 0; g_CoopGod = g; end", (int)idMe);
		szCode[sizeof(szCode) - 1] = 0;
		RunScript(szCode);
		break;
	case CHK_GUN_LYING:
		if (!s_tmOk || !pMe)
			break;
		if (!m_players[n].bDowned)
		{
			SelfResult("gun", nPlayer, 1, "a deadly hit at the gun did not put them down (health %d)", pMe->m_stats.health);
			s_tmOk = false;
			break;
		}
		if (pMe->m_pMountedWeapon)
			SelfResult("gun", nPlayer, 1, "down, but still held by the gun");
		else if (LuaTestResult("gun", nPlayer, "Coop_TestGunFree();", false) == 0)
			SelfResult("gun", nPlayer, 0, "went down at the gun: off it, body %.1f m from where they fell", (pEnt->GetPos() - m_players[n].vDownPos).Length());
		ReviveSlot(n, pMe, "self-test");
		break;
	case CHK_GUN_REVIVED:
		if (!s_tmOk || !pMe)
			break;
		SelfResult("gun", nPlayer, (!m_players[n].bDowned && pMe->IsAlive() && !pMe->m_pMountedWeapon) ? 0 : 1, "revived there: %s, weapon in hand %d (before %d)",
			m_players[n].bDowned ? "still down" : "up", pMe->GetSelectedWeaponId(), m_players[n].nLastWeapon);
		break;
	case CHK_GUN_MOVED:
		if (s_tmOk && pEnt)
		{
			float fNear = 1e6f;
			for (int j = 0; j < COOP_MAX_PLAYERS; j++)
			{
				IEntity *pj = (j != n && m_players[j].bActive) ? GetEntity(j == 0 ? GetP1Id() : m_players[j].id) : 0;
				if (pj && (n == 0 || j == 0))
					fNear = min(fNear, (pj->GetPos() - pEnt->GetPos()).Length());
			}
			SelfResult("gun", nPlayer, (!pMe->m_pMountedWeapon && fNear < 6.0f) ? 0 : 1, "teleported away from the gun (%s): %s, %.1f m from the teammate", n == 0 ? "T" : "BACK",
				pMe->m_pMountedWeapon ? "still held by it" : "off it", fNear);
		}
		if (pEnt && !pMe->m_pVehicle && !m_players[n].idRide)
		{
			LeaveMountedGun(n, pMe, "self-test over");
			if (n == 0)
				m_fNoFollowUntil = Now() + 2.0f;
			pEnt->SetPos(s_tmPos[n] + Vec3(0, 0, 0.1f));
			CoopNetTellPlace(n);
		}
		break;
	case CHK_PAD_OUT:
	{
		s_tmOk = false;
		s_tmSlot = n;
		s_tmOldPad = n >= 0 ? m_players[n].nPad : -1;
		s_tmNewPad = -1;
		for (int k = 0; k < COOP_MAX_PADS && s_tmNewPad < 0; k++)
			if (GetSlotOfPad(k, true) < 0)
				s_tmNewPad = k;
		if (n < 1 || !pMe || s_tmOldPad < 0 || !m_input.GetPad(s_tmOldPad).connected)
			SelfResult("pads", nPlayer, 2, "this player has no connected controller (coop_fakepad 1, or press something with coop_pad_sim first)");
		else if (s_tmNewPad < 0)
			SelfResult("pads", nPlayer, 2, "no free controller: run it with 2 or 3 players");
		else
		{
			s_tmOk = true;
			s_tmCount = GetPlayerCount();
			m_input.Unplug(s_tmOldPad, true);
		}
		break;
	}
	case CHK_PAD_LOST:
		if (!s_tmOk)
			break;
		SelfResult("pads", nPlayer, m_fPadLost[n] > 0 ? 0 : 1, "controller %d pulled out: %s", s_tmOldPad + 1, m_fPadLost[n] > 0 ? "said in this player's view" : "not noticed");
		m_input.Simulate(s_tmNewPad, COOP_PAD_START, 0.2f, 0);
		break;
	case CHK_PAD_TAKEN:
		if (!s_tmOk)
			break;
		SelfResult("pads", nPlayer, (m_players[n].nPad == s_tmNewPad && GetPlayerCount() == s_tmCount) ? 0 : 1, "START on controller %d: this player now has controller %d, %d player(s) (before %d)",
			s_tmNewPad + 1, m_players[n].nPad + 1, GetPlayerCount(), s_tmCount);
		if (pEnt)
			s_tmPos[n] = pEnt->GetPos();
		{
			float st[4] = { 0, 1.0f, 0, 0 };
			m_input.Simulate(s_tmNewPad, 0, 1.0f, st);
		}
		break;
	case CHK_PAD_MOVES:
		if (!s_tmOk)
			break;
		if (pEnt)
		{
			float fMoved = (pEnt->GetPos() - s_tmPos[n]).Length();
			SelfResult("pads", nPlayer, fMoved > 0.4f ? 0 : 1, "the new controller's stick moved them %.1f m", fMoved);
		}
		// back as it was; a player who joined by mistake goes again
		for (int j = 1; j < COOP_MAX_PLAYERS; j++)
			if (j != n && m_players[j].bActive && m_players[j].nPad == s_tmNewPad)
				Leave(j);
		m_input.Unplug(s_tmOldPad, false);
		m_players[n].nPad = s_tmOldPad;
		SavePadAssignment();
		break;
	case CHK_LEAVE:
	case CHK_LEAVE_GUN:
		s_tmOk = false;
		if (n < 1 || !pMe || m_players[n].nPad < 0)
		{
			SelfResult("join", nPlayer, 2, "this player is not in the game or has no controller");
			break;
		}
		if (nCheck == CHK_LEAVE_GUN)
		{
			_snprintf(szCode, sizeof(szCode), "Coop_TestGunOn(%d);", (int)idMe);
			if (LuaTestResult("join from a gun", nPlayer, szCode, false) != 0)
				break;
		}
		s_tmOk = true;
		s_tmCount = GetPlayerCount();
		s_tmOldId = idMe;
		s_tmOldPad = m_players[n].nPad;
		Leave(n);
		break;
	case CHK_LEFT:
	{
		if (!s_tmOk)
			break;
		IEntity *pOld = GetEntity(s_tmOldId);
		char szName[32];
		_snprintf(szName, sizeof(szName), "CoopPlayer%d", nPlayer);
		bool bGone = !pOld || pOld->IsGarbage() || stricmp(pOld->GetName(), szName) != 0;
		CPlayer *pP1 = GetPlayer(GetP1Id());
		SelfResult("join", nPlayer, (bGone && GetPlayerCount() == s_tmCount - 1 && pP1 && pP1->IsAlive()) ? 0 : 1, "left: body %s, %d player(s) in the game (before %d), player 1 %s",
			bGone ? "gone" : "STILL THERE", GetPlayerCount(), s_tmCount, pP1 && pP1->IsAlive() ? "ok" : "NOT ok");
		m_input.Simulate(s_tmOldPad, COOP_PAD_START, 0.2f, 0);
		if (!coop_dropin->GetIVal())
			Join(n, s_tmOldPad);
		break;
	}
	case CHK_REJOINED:
	{
		if (!s_tmOk)
			break;
		if (!pMe || !pEnt)
		{
			SelfResult("join", nPlayer, 1, "START on controller %d did not bring them back (%d player(s))", s_tmOldPad + 1, GetPlayerCount());
			break;
		}
		float fNear = 1e6f;
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
		{
			IEntity *pj = (j != n && m_players[j].bActive) ? GetEntity(j == 0 ? GetP1Id() : m_players[j].id) : 0;
			if (pj)
				fNear = min(fNear, (pj->GetPos() - pEnt->GetPos()).Length());
		}
		CPlayer *pP1 = GetPlayer(GetP1Id());
		bool bArmed = pMe->CountAvaliableWeapons() > 0 || !pP1 || pP1->CountAvaliableWeapons() == 0;
		bool bGear = !pP1 || ((!pP1->m_stats.has_binoculars || pMe->m_stats.has_binoculars) && (!pP1->m_stats.has_flashlight || pMe->m_stats.has_flashlight));
		SelfResult("join", nPlayer, (pMe->IsAlive() && fNear < 12.0f && bArmed && bGear && GetPlayerCount() == s_tmCount) ? 0 : 1,
			"back in the game: %s, %.1f m from a teammate, %d weapon(s), in hand %d, binoculars and flashlight %s, %d player(s)", pMe->IsAlive() ? "alive" : "DEAD", fNear,
			pMe->CountAvaliableWeapons(), pMe->GetSelectedWeaponId(), bGear ? "as player 1" : "MISSING", GetPlayerCount());
		if (nCheck == CHK_REJOINED && s_tmOk)
			LuaTestResult("join", nPlayer, "if (g_CoopTestGun) then Coop_TestGunFree(); else Coop_TR(0, \"\"); end", false);
		break;
	}
	}
}

// The pickup TestPlace put in front of a player (0 = none) and its weapon.
EntityId CoopPlacedPickup(int nSlot, int &nWeapon)
{
	nWeapon = s_placedW[nSlot];
	return s_plEnt[nSlot];
}

// For the tests in CoopStory.cpp: the enemy fetched for a player (0 = none) and the health it had
// before the shot (-1: it was dead already).
EntityId CoopFetchedEnemy(int nSlot, int &nHealthBefore)
{
	nHealthBefore = s_wpHealth;
	s_pinId = 0;
	return s_fetchId[nSlot];
}

void CCoopManager::SelfTestCheck(int nCheck, int nPlayer)
{
	if ((nCheck & 0xffff) == CHK_BODY || (nCheck & 0xffff) == CHK_RESPAWN || (nCheck & 0xffff) == CHK_SEATS || (nCheck & 0xffff) == CHK_MIX)
	{
		bool bMix = (nCheck & 0xffff) == CHK_MIX;
		bool bSeats = (nCheck & 0xffff) == CHK_SEATS;
		bool bBody = (nCheck & 0xffff) == CHK_BODY;
		int nStep = (nCheck >> 16) & 15;
		if ((bBody && nStep > 5) || nPlayer < 1)
			return;
		char szText[400] = "";
		int nR = bMix ? MixTestStep(nCheck >> 16, nPlayer - 1, szText, sizeof(szText) - 1) : bSeats ? SeatsTestStep(nStep, nCheck >> 20, nPlayer - 1, szText, sizeof(szText) - 1) : bBody ? BodyTestStep(nStep, nCheck >> 20, nPlayer - 1, szText, sizeof(szText) - 1) : RespawnTestStep(nStep == 15 ? 16 + (nCheck >> 20) : nStep, nPlayer - 1, szText, sizeof(szText) - 1);
		if (nR == -2)
		{
			// the body still falls: this step again in half a second, everything after it later
			SSimStep st;
			memset(&st, 0, sizeof(st));
			st.fAt = CoopSeconds() + 0.5f;
			st.nKind = 7; st.nPlayer = nPlayer; st.nMask = (unsigned int)nCheck;
			for (size_t i = 0; i < s_sim.size(); i++)
				s_sim[i].fAt += 0.5f;
			s_fSimEnd += 0.5f;
			s_sim.insert(s_sim.begin(), st);
			return;
		}
		if (nR >= 0)
			SelfResult(bMix ? "mix" : bSeats ? "seats" : (bBody ? "bodies" : "respawn"), nPlayer, nR, "%s", szText);
		return;
	}
	// (the weapon checks carry the weapon's number above bit 16)
	if (nCheck > CHK_TEAM && (nCheck & 0xffff) != CHK_WPN && nCheck != CHK_WPN_PRE && nCheck != CHK_WPN_HOME)
	{
		TeamTestCheck(nCheck, nPlayer);
		return;
	}
	int n = nPlayer - 1;
	int nWpn = nCheck >> 16;
	nCheck &= 0xffff;
	ISystem *pSystem = m_pGame->GetSystem();
	IEntitySystem *pES = pSystem->GetIEntitySystem();
	EntityId idMe = (n == 0) ? GetP1Id() : ((n > 0 && n < COOP_MAX_PLAYERS) ? m_players[n].id : 0);
	CPlayer *pMe = (n >= 0 && idMe) ? GetPlayer(idMe) : 0;
	switch (nCheck)
	{
	case CHK_WPN_HOME:
	{
		// The enemies' bullets push players (as in the original game): on Pier's cliff player 2 was
		// pushed into the sea before their turn, and nobody can shoot while swimming (b251).
		if (pMe && pMe->GetEntity())
		{
			Vec3 vAt = pMe->GetEntity()->GetPos();
			if (pMe->IsSwimming() || (vAt - s_wpHome[n]).len2() > 2.0f * 2.0f)
			{
				CoopTrack("weapons: P%d is at %.1f %.1f %.1f%s, back to where the test began (%.1f %.1f %.1f)", nPlayer, vAt.x, vAt.y, vAt.z,
					pMe->IsSwimming() ? ", swimming" : "", s_wpHome[n].x, s_wpHome[n].y, s_wpHome[n].z);
				pMe->GetEntity()->SetPos(s_wpHome[n] + Vec3(0, 0, 0.1f));
				CoopNetTellPlace(n);
			}
		}
		break;
	}
	case CHK_WPN_PRE:
	{
		CPlayer *pE = (pMe && s_fetchId[n]) ? GetPlayer(s_fetchId[n]) : 0;
		if (!pE)
			break;
		s_pinId = s_fetchId[n];                              // (held for the next shots)
		s_pinEnd = CoopSeconds() + 8.0f;
		if (pE->m_stats.health <= 0)
		{
			// (killed since the fetch, Pier b244: by another enemy's grenade. Healed, the dead
			// body passed for a living one that nothing hurts, for every shot after it.)
			s_wpHealth = -1;
			break;
		}
		pE->m_stats.health = s_wpHealth = 255;               // (the most the game keeps)
		if (pMe->m_stats.ammo_in_clip < 5)
			pMe->m_stats.ammo_in_clip = 5;
		s_wpClip = pMe->m_stats.ammo_in_clip;
		{
			Vec3 vGun = ConvertToRadAngles(pMe->m_vEyeAngles);
			s_wpClear = CoopWayBullet(pSystem->GetIPhysicalWorld(), pMe->m_vEyePos, pMe->m_vEyePos + vGun * 14.0f, pMe->GetEntity()->GetPhysics(), pE->GetEntity(), 0, 0);
		}
		break;
	}
	case CHK_WPN:
	{
		const char *szW = s_wpNames[nWpn];
		CPlayer *pE = (pMe && s_fetchId[n]) ? GetPlayer(s_fetchId[n]) : 0;
		if (!pE || !pE->GetEntity() || !pMe->GetEntity())
		{
			SelfResult("weapons", nPlayer, 2, "%s: no enemy in front of them (see the 'fetch:' line)", szW);
			break;
		}
		if (s_wpHealth < 0)
		{
			SelfResult("weapons", nPlayer, 2, "%s: %s was killed by someone else before the shot", szW, pE->GetEntity()->GetName());
			s_pinId = 0;
			break;
		}
		int nHurt = s_wpHealth - (int)pE->m_stats.health, nShots = s_wpClip - (int)pMe->m_stats.ammo_in_clip;
		int nId = m_pGame->GetWeaponSystemEx()->GetWeaponClassIDByName(szW);
		if (pMe->GetSelectedWeaponId() != nId)
			SelfResult("weapons", nPlayer, 2, "%s: not in hand (weapon %d is), this level may not have it", szW, (int)pMe->GetSelectedWeaponId());
		else if (nHurt <= 0 && pMe->IsSwimming())
			SelfResult("weapons", nPlayer, 2, "%s: they are swimming, nobody can shoot there", szW);
		else if (nHurt > 0)
			SelfResult("weapons", nPlayer, 0, "%s: %d damage%s, clip %d -> %d", szW, nHurt, pE->m_stats.health <= 0 ? " (dead)" : "", s_wpClip, (int)pMe->m_stats.ammo_in_clip);
		else
		{
			char szMet[300];
			Vec3 vGun = ConvertToRadAngles(pMe->m_vEyeAngles + pMe->m_vShake);
			CoopWayBullet(pSystem->GetIPhysicalWorld(), pMe->m_vEyePos, pMe->m_vEyePos + vGun * 14.0f, pMe->GetEntity()->GetPhysics(), pE->GetEntity(), szMet, sizeof(szMet));
			CoopTrack("weapons: P%d with %s points at %s; %s is at %.1f %.1f %.1f, they at %.1f %.1f %.1f", nPlayer, szW, szMet, pE->GetEntity()->GetName(),
				pE->GetEntity()->GetPos().x, pE->GetEntity()->GetPos().y, pE->GetEntity()->GetPos().z, pMe->GetEntity()->GetPos().x, pMe->GetEntity()->GetPos().y, pMe->GetEntity()->GetPos().z);
			// (b257, Pier: another enemy stood in between and was killed instead; a player had been
			// pushed off the cliff)
			if (nShots > 0 && (!s_wpClear || (pMe->GetEntity()->GetPos() - s_wpHome[n]).len2() > 4.0f * 4.0f))
				SelfResult("weapons", nPlayer, 2, "%s: fired, but %s", szW, s_wpClear ? "they were pushed away from the place" : "the enemy was not in line before the shot (somebody or something in between)");
			else if (nShots > 0 && m_players[n].bRemote && !CoopWayBullet(pSystem->GetIPhysicalWorld(), pMe->m_vEyePos, pMe->m_vEyePos + vGun * 14.0f, pMe->GetEntity()->GetPhysics(), pE->GetEntity(), 0, 0))
				SelfResult("weapons", nPlayer, 2, "%s: fired past the enemy (see the 'points at' line)", szW);
			else
				SelfResult("weapons", nPlayer, 1, "%s: no damage, %s", szW, nShots > 0 ? "though it fired" : "and it may not have fired (clip the same)");
		}
		if (pE->m_stats.health > 0)      // (never on a dead one: it would pass for living, build 237)
			pE->m_stats.health = 100;
		s_pinId = 0;
		break;
	}
	case CHK_MSG:
		SelfResult(s_stMode, nPlayer, 2, "player %d is not in the game", nPlayer);
		break;
	case CHK_TAG:
	{
		s_pinId = 0;
		if (!pMe)
			break;
		s_lkId[n] = 0;
		int nPose = (s_fetchPose[n] >= 0 && s_fetchPose[n] < 3) ? s_fetchPose[n] : 0;
		const char *szPose = s_szPose[nPose];
		EntityId id = s_fetchId[n];
		IEntity *pE = id ? pES->GetEntity(id) : 0;
		if (!pE)
		{
			SelfResult("tag", nPlayer, 2, "looking %s: no enemy or no clear spot (see the 'fetch:' line)", szPose);
			break;
		}
		bool bSolo = GetPlayerCount() < 2;
		bool bUp = bSolo ? m_bGameBinoc : m_players[n].bRemote ? CoopNetTestBinoc(n) == 1 : m_players[n].bBinoc;
		std::map<EntityId, int>::iterator it = s_tagBy.find(id);
		int nBy = (it != s_tagBy.end()) ? it->second : -1;
		bool bOurs = std::find(m_binocTags.begin(), m_binocTags.end(), id) != m_binocTags.end();
		bool bIn = bSolo ? (nBy == 0) : bOurs;
		float fD = (pE->GetPos() - pMe->GetEntity()->GetPos()).Length();
		float fElev = -s_vLastCamAng[n].x;   // up is positive here
		fElev = CoopAngle180(fElev);
		if (bIn && nBy == n)
		{
			SelfResult("tag", nPlayer, 0, "looking %s (%+.0f deg): %s tagged by this player at %.0f m%s", szPose, fElev, pE->GetName(), fD, bSolo ? (bOurs ? " (one player: co-op scan)" : " (one player: the game's own tracker)") : "");
			if (bOurs)
				s_stTagged = id;
		}
		else if (bIn)
			SelfResult("tag", nPlayer, 1, "looking %s: %s is tagged, but by player %d", szPose, pE->GetName(), nBy + 1);
		else if (!bUp)
			SelfResult("tag", nPlayer, 1, "looking %s: %s not tagged, the binoculars did not come up after the button", szPose, pE->GetName());
		else
			{
				const char *szRj = TagRejectReason(pE);
				SelfResult("tag", nPlayer, 1, "looking %s (%+.0f deg): %s at %.0f m NOT tagged with the binoculars up (see the 'binoculars:' reason lines); the scan counts it as: %s", szPose, fElev, pE->GetName(), fD,
					szRj ? (szRj[0] ? szRj : "not an enemy (dead, hidden or gone)") : "taggable");
			}
		break;
	}
	case CHK_LOWER:
		// (theirs stayed up on another PC: no weapon button and no shot after it, build 351)
		if (n >= 0 && (GetPlayerCount() < 2 ? m_bGameBinoc : m_players[n].bRemote ? CoopNetTestBinoc(n) == 1 : m_players[n].bBinoc))
		{
			int nPad = m_players[n].nPad >= 0 ? m_players[n].nPad : n;
			TestPad(n, nPad, PadBind(n, COOP_ACT_BINOCULARS), 0.15f, 0, true);
		}
		break;
	case CHK_KILL:
	{
		IEntity *pE = s_stTagged ? pES->GetEntity(s_stTagged) : 0;
		CPlayer *pP = 0;
		if (pE && pE->GetContainer())
			pE->GetContainer()->QueryContainerInterface(CIT_IPLAYER, (void **)&pP);
		if (!pE || !pP)
		{
			s_stTagged = 0;
			SelfResult("tag", 0, 2, "kill check: no tagged enemy from the steps above");
			break;
		}
		// A deadly hit by player 1 (health set to 0 by hand is no death for the game's scripts:
		// other PCs never heard of it, build 351, CABANA_ALARMER).
		char szCode[160];
		_snprintf(szCode, sizeof(szCode), "local e = System:GetEntity(%d); if (e) then Coop_KillNamed(e, e:GetName(), 1); end", (int)s_stTagged);
		szCode[sizeof(szCode) - 1] = 0;
		RunScript(szCode);
		if (pP->m_stats.health > 0)
		{
			pP->m_stats.health = 0;
			_snprintf(szCode, sizeof(szCode), "local e = System:GetEntity(%d); if (e) then e:KillCharacter(0); end", (int)s_stTagged);
			szCode[sizeof(szCode) - 1] = 0;
			RunScript(szCode);
		}
		CoopTrack("SELFTEST tag: killed %s", pE->GetName());
		break;
	}
	case CHK_KILLED:
	{
		if (!s_stTagged)
		{
			SelfResult("tag", 0, 2, "dead tag removal: nothing was killed");
			break;
		}
		// the list the radars draw from, read without pruning it here
		bool bIn = std::find(m_binocTags.begin(), m_binocTags.end(), s_stTagged) != m_binocTags.end();
		IEntity *pE = pES->GetEntity(s_stTagged);
		if (bIn)
			SelfResult("tag", 0, 1, "%s is dead but still on the tag list the radars draw from", pE ? pE->GetName() : "?");
		else
			SelfResult("tag", 0, 0, "%s is dead and off the tag list the radars draw from (%d tag(s) left)", pE ? pE->GetName() : "?", (int)m_binocTags.size());
		break;
	}
	case CHK_SWAP_PRE:
		s_stBefore[n] = pMe ? (int)pMe->GetSelectedWeaponId() : -1;
		s_stPickBefore[n] = (pMe && pMe->CountAvaliableWeapons() >= 2) ? 1 : 0;
		break;
	case CHK_SWAP_POST:
	{
		if (!pMe || !s_stPickBefore[n])
		{
			SelfResult("swap", nPlayer, 2, "needs two weapons in hand");
			break;
		}
		int nNow = (int)pMe->GetSelectedWeaponId();
		SelfResult("swap", nPlayer, nNow != s_stBefore[n] ? 0 : 1, "weapon %d -> %d after a tap on the weapon button", s_stBefore[n], nNow);
		break;
	}
	case CHK_DROP_PRE:
	{
		s_stBefore[n] = pMe ? (int)pMe->GetSelectedWeaponId() : -1;
		s_stPickIds[n].clear();
		if (pMe)
			CoopWeaponPickups(m_pGame, pMe->GetEntity(), s_stBefore[n], 40.0f, s_stPickIds[n]);
		m_players[n].nDropPickups = -1;
		break;
	}
	case CHK_DROP_POST:
	{
		if (!pMe || s_stBefore[n] < 0)
		{
			SelfResult("drop", nPlayer, 2, "no weapon in hand to drop");
			break;
		}
		SCoopPlayer &p = m_players[n];
		IEntity *pNew = CoopNewPickup(m_pGame, pMe->GetEntity(), s_stBefore[n], s_stPickIds[n]);
		bool bStill = CoopCarries(pMe, s_stBefore[n]);
		if (p.nDropPickups < 0)
			SelfResult("drop", nPlayer, 1, "no drop happened after holding the weapon button 0.9 s");
		else if (!bStill && pNew)
			SelfResult("drop", nPlayer, 0, "weapon %d dropped and stays down (its pickup lies %.1f m away), weapon in hand now %d", s_stBefore[n], (pNew->GetPos() - pMe->GetEntity()->GetPos()).Length(), (int)pMe->GetSelectedWeaponId());
		else
			SelfResult("drop", nPlayer, 1, "weapon %d: %s, %s", s_stBefore[n], bStill ? "still carried (or picked straight back up)" : "no longer carried", pNew ? "a new pickup of it lies there" : "no new pickup of it within 20 m");
		// pickup: not covered (walking onto it is left to a human)
		break;
	}
	case CHK_BINDS_SET:
	{
		if (!coop_binds[0] || !coop_binds[1])
		{
			SelfResult("binds", 0, 2, "no bind variables");
			break;
		}
		s_stBindsP1 = coop_binds[0]->GetString();
		s_stBindsP2 = coop_binds[1]->GetString();
		unsigned int b[COOP_ACT_COUNT];
		CoopParseBinds(s_stBindsP2.c_str(), b);
		unsigned int t = b[COOP_ACT_FIRE]; b[COOP_ACT_FIRE] = b[COOP_ACT_JUMP]; b[COOP_ACT_JUMP] = t;   // player 2 swaps fire and jump
		char sz[256];
		CoopFormatBinds(b, sz, sizeof(sz));
		coop_binds[1]->Set(sz);
		CoopTrack("SELFTEST binds: player 2 now has fire and jump swapped");
		break;
	}
	case CHK_BINDS_CHECK:
	{
		unsigned int o1[COOP_ACT_COUNT], o2[COOP_ACT_COUNT];
		CoopParseBinds(s_stBindsP1.c_str(), o1);
		CoopParseBinds(s_stBindsP2.c_str(), o2);
		bool bP1Same = true;
		for (int a = 0; a < COOP_ACT_COUNT; a++)
			if (PadBind(0, a) != o1[a])
				bP1Same = false;
		bool bP2Changed = PadBind(1, COOP_ACT_FIRE) == o2[COOP_ACT_JUMP] && PadBind(1, COOP_ACT_JUMP) == o2[COOP_ACT_FIRE];
		SelfResult("binds", 1, bP1Same ? 0 : 1, "player 1's 14 buttons %s after player 2 remapped", bP1Same ? "are unchanged" : "CHANGED");
		SelfResult("binds", 2, bP2Changed ? 0 : 1, "player 2's fire and jump %s", bP2Changed ? "are swapped as set" : "did not change");
		coop_binds[1]->Set(s_stBindsP2.c_str());   // back as it was
		break;
	}
	case CHK_SIGHT:
	{
		// Looks around player 1 for vegetation and for a solid thing; the sight test (the one the tag uses)
		// is run to a spot 2.5 m behind each. No enemy is moved: the point stands where one would stand.
		if (!pMe)
		{
			SelfResult("sight", 0, 2, "player 1 not found");
			break;
		}
		IPhysicalWorld *pWorld = pSystem->GetIPhysicalWorld();
		Vec3 vEye = (s_dwLastCamAt[0] && GetTickCount() - s_dwLastCamAt[0] < 2000) ? s_vLastCam[0] : pMe->GetEntity()->GetPos() + Vec3(0, 0, 1.6f);
		s_pSightGame = m_pGame;
		const int kMask = ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid;
		struct SFound { bool b; Vec3 dir; Vec3 pt; float d; float size; char mat[40]; } veg, sol;
		veg.b = sol.b = false;
		int nUnknown = 0, nHits = 0;
		for (int py = 0; py < 24; py++)
			for (int pi = 0; pi < 4; pi++)
			{
				float fYaw = DEG2RAD(py * 15.0f), fPit = DEG2RAD(-2.0f - pi * 5.0f);
				Vec3 vDir(sinf(fYaw) * cosf(fPit), -cosf(fYaw) * cosf(fPit), sinf(fPit));
				ray_hit hit;
				if (!pWorld->RayWorldIntersection(vectorf(vEye), vectorf(vDir * 45.0f), kMask, rwi_stop_at_pierceable, &hit, 1, pMe->GetEntity()->GetPhysics()))
					continue;
				if (hit.bTerrain || hit.dist < 3.0f)
					continue;
				nHits++;
				float fSize = 0;
				if (hit.pCollider)
				{
					pe_status_pos sp;
					if (hit.pCollider->GetStatus(&sp))
					{
						float dx = sp.BBox[1].x - sp.BBox[0].x, dy = sp.BBox[1].y - sp.BBox[0].y, dz = sp.BBox[1].z - sp.BBox[0].z;
						fSize = dx > dy ? dx : dy;
						if (dz > fSize) fSize = dz;
					}
				}
				char szM[40];
				bool bKnown = false;
				bool bVeg = CoopMaterialIsVegetation(hit.surface_idx, szM, sizeof(szM), bKnown);
				if (!bKnown) { nUnknown++; continue; }
				{
					// the spot 2.5 m behind must lie above the ground, else terrain (not this thing) blocks it
					Vec3 vB = Vec3(hit.pt.x, hit.pt.y, hit.pt.z) + vDir * 2.5f;
					if (vB.z < pSystem->GetI3DEngine()->GetTerrainElevation(vB.x, vB.y) + 0.3f)
						continue;
				}
				SFound *pF = 0;
				if (bVeg && fSize <= 7.0f && (!veg.b || hit.dist < veg.d)) pF = &veg;
				else if (!bVeg && fSize > 0.4f && fSize <= 20.0f && (!sol.b || hit.dist < sol.d)) pF = &sol;
				if (pF)
				{
					pF->b = true; pF->dir = vDir; pF->pt = Vec3(hit.pt.x, hit.pt.y, hit.pt.z); pF->d = hit.dist; pF->size = fSize;
					_snprintf(pF->mat, sizeof(pF->mat), "%s", szM);
				}
			}
		CoopTrack("SELFTEST sight: %d thing(s) hit around player 1, %d with an unreadable material", nHits, nUnknown);
		struct SCase { SFound *f; const char *name; bool bWantClear; } cases[2] = { { &veg, "vegetation", true }, { &sol, "solid object", false } };
		for (int c = 0; c < 2; c++)
		{
			SFound &f = *cases[c].f;
			if (!f.b)
			{
				SelfResult("sight", 0, 2, "no %s with a readable material within 45 m of player 1 (move next to bushes / a wall and run it again)", cases[c].name);
				continue;
			}
			Vec3 vBehind = f.pt + f.dir * 2.5f;
			char szW[96];
			bool bClear = CoopSightClear(pWorld, vEye, vBehind, pMe->GetEntity()->GetPhysics(), 0, szW, sizeof(szW));
			SelfResult("sight", 0, bClear == cases[c].bWantClear ? 0 : 1, "%s '%s' (%.1f m wide) at %.0f m: the tag's sight test to a spot behind it says %s%s%s%s",
				cases[c].name, f.mat, f.size, f.d, bClear ? "CLEAR" : "BLOCKED", szW[0] ? " (" : "", szW, szW[0] ? ")" : "");
		}
		break;
	}
	case CHK_HINT:
	{
		if (!pMe || s_placedW[n] <= 0)
		{
			SelfResult("hint", nPlayer, 2, "no weapon pickup was placed (see the 'place:' line)");
			break;
		}
		s_stBefore[n] = (int)pMe->GetSelectedWeaponId();
		s_stSwapPos[n] = pMe->GetEntity()->GetPos();
		string szRaw = m_szShownRaw[n], szShown = m_szShown[n];
		string szBtn = CoopButtonName(PadBind(n, COOP_ACT_WEAPON), PadTypeOf(n));
		if (m_players[n].bRemote && !CoopNetTestText(n, szRaw, szShown, szBtn))
			SelfResult("hint", nPlayer, 2, "their PC did not say what it shows");
		else if (!m_players[n].bRemote && (m_players[n].nPad < 0 || !m_input.GetPad(m_players[n].nPad).connected))
			SelfResult("hint", nPlayer, 2, "this player has no connected pad (the text only changes for pad players)");
		else if (szRaw.empty())
			SelfResult("hint", nPlayer, 1, "no use text on this view with the pickup in front (%d weapons carried, the limit is 4)", pMe->CountAvaliableWeapons());
		else if (!CoopContainsNoCase(szRaw.c_str(), "DropWeapon"))
			SelfResult("hint", nPlayer, 2, "the use text is not the drop hint: '%s'", szRaw.c_str());
		else if (szShown.find("Hold ") == 0 && szShown.find(szBtn) != string::npos && szShown.find("@PressDropWeapon") == string::npos && !CoopContainsNoCase(szShown.c_str(), "DropWeapon"))
			SelfResult("hint", nPlayer, 0, "game text '%s' is shown as '%s'", szRaw.c_str(), szShown.c_str());
		else
			SelfResult("hint", nPlayer, 1, "game text '%s' is shown as '%s' (expected Hold %s)", szRaw.c_str(), szShown.c_str(), szBtn.c_str());
		break;
	}
	case CHK_SWAPW_POST:
	{
		if (!pMe || s_placedW[n] <= 0)
		{
			SelfResult("swap for another weapon", nPlayer, 2, "no weapon pickup was placed");
			break;
		}
		bool bHas = CoopCarries(pMe, s_placedW[n]), bOld = CoopCarries(pMe, s_stBefore[n]);
		bool bHand = pMe->GetSelectedWeaponId() == s_placedW[n];
		float fMoved = (pMe->GetEntity()->GetPos() - s_stSwapPos[n]).Length();
		if (s_stBefore[n] <= 0)
			SelfResult("swap for another weapon", nPlayer, 2, "no weapon in hand to drop");
		else
			SelfResult("swap for another weapon", nPlayer, (bHas && !bOld) ? 0 : 1, "standing on it (moved %.1f m): new weapon %d %s%s, old weapon %d %s (%d weapons carried)", fMoved,
				s_placedW[n], bHas ? "taken" : "NOT taken", bHand ? " and in hand" : "", s_stBefore[n], bOld ? "STILL CARRIED or picked back up" : "stays down", pMe->CountAvaliableWeapons());
		break;
	}
	case CHK_PICK_PRE:
	{
		if (!pMe)
			break;
		if (pMe->GetSelectedWeaponId() < 0)
			pMe->SelectFirstWeapon();
		s_stBefore[n] = (int)pMe->GetSelectedWeaponId();
		CoopWeaponPickups(m_pGame, pMe->GetEntity(), s_stBefore[n], 40.0f, s_stPickIds[n]);
		m_players[n].nDropPickups = -1;
		break;
	}
	case CHK_PICK_STAY:
		if (pMe && s_stBefore[n] > 0)
		{
			bool bBack = CoopCarries(pMe, s_stBefore[n]);
			SelfResult("pickup", nPlayer, bBack ? 1 : 0, "dropped weapon %d %s", s_stBefore[n], bBack ? "came straight back (or was never dropped)" : "stays down while the player stands still");
		}
		break;
	case CHK_PICK_MOVE:
	{
		s_stPickBefore[n] = 0;
		if (!pMe || s_stBefore[n] < 0)
			break;
		// the very pickup this drop made (b177 walked onto an older, used-up one of the same kind)
		IEntity *pBest = CoopNewPickup(m_pGame, pMe->GetEntity(), s_stBefore[n], s_stPickIds[n]);
		if (pBest)
		{
			s_stPickBefore[n] = 1;
			pMe->GetEntity()->SetPos(pBest->GetPos() + Vec3(0, 0, 0.1f));
			CoopNetTellPlace(n);
			CoopTrack("SELFTEST pickup: player %d walks onto %s", nPlayer, pBest->GetName());
		}
		break;
	}
	case CHK_PICK_POST:
	{
		if (!pMe || s_stBefore[n] < 0)
		{
			SelfResult("pickup", nPlayer, 2, "no weapon in hand to drop");
			break;
		}
		bool bHas = false;
		for (int i = 0; i < PLAYER_MAX_WEAPONS; i++)
			if (pMe->m_vWeaponSlots[i] == s_stBefore[n])
				bHas = true;
		if (!bHas && pMe->CountAvaliableWeapons() >= 4)
			SelfResult("pickup", nPlayer, 2, "another weapon lying there was taken meanwhile: no free slot to pick weapon %d up again", s_stBefore[n]);
		else if (!s_stPickBefore[n])
			SelfResult("pickup", nPlayer, 1, "after the drop no new pickup of weapon %d was found", s_stBefore[n]);
		else
			SelfResult("pickup", nPlayer, bHas ? 0 : 1, "dropped weapon %d %s after walking onto its pickup", s_stBefore[n], bHas ? "is back in the slots" : "was NOT picked up again");
		break;
	}
	case CHK_CTL_PRE:
		s_stBindsP1 = (n >= 0 && coop_binds[n]) ? coop_binds[n]->GetString() : "";
		if (!OnControlsPage())
			SelfResult("controls", nPlayer, 1, "the controls page did not open for this player");
		break;
	case CHK_CTL_APPLIED:
	{
		if (!OnControlsPage())
		{
			SelfResult("controls", nPlayer, 2, "the controls page is not open");
			break;
		}
		bool bNow = n >= 0 && coop_binds[n] && s_stBindsP1 != coop_binds[n]->GetString();
		bool bFire = PadBind(n, COOP_ACT_FIRE) == COOP_PAD_X;
		SelfResult("controls", nPlayer, (bNow && bFire) ? 0 : 1, "A then X: FIRE %s, buttons %s at once (coop_p%d_binds %s)", bFire ? "= X" : "NOT = X", bNow ? "applied" : "NOT applied", nPlayer, bNow ? "changed" : "unchanged");
		break;
	}
	case CHK_CTL_LEFT:
		SelfResult("controls", nPlayer, (!OnControlsPage() && IsMenuOpen()) ? 0 : 1, "START on the page %s", !OnControlsPage() ? (IsMenuOpen() ? "went back to the settings page" : "closed the whole screen") : "did nothing");
		break;
	case CHK_CTL_SAVED:
	{
		if (IsMenuOpen())
			CloseMenu(false);   // the way a player leaves (ESC / B at the top): without "apply"
		FILE *f = fopen(s_szSettingsFile, "rt");
		bool bInFile = false;
		char szWant[200];
		_snprintf(szWant, sizeof(szWant), "coop_p%d_binds=%s", nPlayer, n >= 0 && coop_binds[n] ? coop_binds[n]->GetString() : "?");
		if (f)
		{
			char szL[400];
			while (fgets(szL, sizeof(szL), f))
				if (strstr(szL, szWant) && !s_stBindsP1.empty() && s_stBindsP1 != (n >= 0 && coop_binds[n] ? coop_binds[n]->GetString() : ""))
					bInFile = true;
			fclose(f);
		}
		SelfResult("controls", nPlayer, bInFile ? 0 : 1, "after the screen was closed, coop_settings.cfg %s the changed buttons of this player", bInFile ? "holds" : "does NOT hold");
		// back to what it was
		if (n >= 0 && coop_binds[n] && !s_stBindsP1.empty())
			coop_binds[n]->Set(s_stBindsP1.c_str());
		SaveCoopSettings();
		break;
	}
	case CHK_RM_SET:
	{
		CPlayer *p1 = GetPlayer(GetP1Id());
		int nGun = m_pGame->GetWeaponSystemEx()->GetWeaponClassIDByName("Falcon");
		if (p1 && p1->GetSelectedWeaponId() == nGun && p1->m_stats.ammo_in_clip <= 0) p1->m_stats.ammo_in_clip = 9;
		if (pMe && pMe->GetSelectedWeaponId() == nGun && pMe->m_stats.ammo_in_clip <= 0) pMe->m_stats.ammo_in_clip = 9;
		s_rmOk = (p1 && pMe && p1->m_stats.ammo_in_clip > 0 && pMe->m_stats.ammo_in_clip > 0 && coop_binds[1]) ? 1 : 0;
		if (!s_rmOk)
		{
			SelfResult("remap", 0, 2, "players 1 and 2 need a gun with ammo in the clip (give Falcon failed?)");
			break;
		}
		s_rmClip[0] = p1->m_stats.ammo_in_clip;
		s_rmClip[1] = pMe->m_stats.ammo_in_clip;
		s_rmBinds = coop_binds[1]->GetString();
		unsigned int b[COOP_ACT_COUNT];
		CoopParseBinds(s_rmBinds.c_str(), b);
		for (int a = 0; a < COOP_ACT_COUNT; a++)
			if (b[a] == COOP_PAD_X && a != COOP_ACT_FIRE)
				b[a] = b[COOP_ACT_FIRE];   // the action that had X gets the old fire button
		b[COOP_ACT_FIRE] = COOP_PAD_X;
		char sz[256];
		CoopFormatBinds(b, sz, sizeof(sz));
		coop_binds[1]->Set(sz);
		CoopTrack("SELFTEST remap: player 2 has fire on X (clip P1 %d, P2 %d)", s_rmClip[0], s_rmClip[1]);
		break;
	}
	case CHK_RM_RT:
		if (s_rmOk && pMe)
			SelfResult("remap", 2, pMe->m_stats.ammo_in_clip >= s_rmClip[1] ? 0 : 1, "player 2's RT after fire moved to X: clip %d -> %d (must not drop)", s_rmClip[1], pMe->m_stats.ammo_in_clip);
		break;
	case CHK_RM_X:
		if (s_rmOk && pMe)
		{
			bool bDrop = pMe->m_stats.ammo_in_clip < s_rmClip[1];
			SelfResult("remap", 2, bDrop ? 0 : 1, "player 2's X (fire): clip %d -> %d (must drop)", s_rmClip[1], pMe->m_stats.ammo_in_clip);
		}
		break;
	case CHK_RM_P1:
		if (s_rmOk && pMe)
			SelfResult("remap", 1, pMe->m_stats.ammo_in_clip < s_rmClip[0] ? 0 : 1, "player 1's RT is still fire: clip %d -> %d (must drop)", s_rmClip[0], pMe->m_stats.ammo_in_clip);
		break;
	case CHK_RM_END:
		if (coop_binds[1] && !s_rmBinds.empty())
			coop_binds[1]->Set(s_rmBinds.c_str());
		break;
	case CHK_SUMMARY:
		if (s_stPass + s_stFail + s_stSkip == 0)
			SelfResult(s_stMode, 0, 1, "the test judged nothing (a fault of the test itself)");
		s_stDone++;
		CoopTrack("SELFTEST %s: DONE - %d PASS, %d FAIL, %d SKIPPED", s_stMode, s_stPass, s_stFail, s_stSkip);
		break;
	}
}

void CCoopManager::HandleConsoleCommands()
{
	RouteTick();
	IConsole *pConsole = m_pGame->GetSystem()->GetIConsole();
	{
		ICVar *pFake = pConsole->GetCVar("coop_fakepad");
		bool bFake = pFake && pFake->GetIVal() != 0;
		if (bFake != m_input.IsFake())
		{
			m_input.SetFake(bFake);
			CoopTrack("test: fake XInput %s (controllers come from the stand-in, see coop_fakepads.txt)", bFake ? "ON" : "off");
		}
	}
	if (s_pinId)
	{
		IEntity *pPin = m_pGame->GetSystem()->GetIEntitySystem()->GetEntity(s_pinId);
		if (!pPin || CoopSeconds() > s_pinEnd)
			s_pinId = 0;
		else
			pPin->SetPos(s_pinPos);
	}
	for (int k = 0; k < COOP_MAX_PLAYERS; k++)
	{
		if (!s_wkId[k])
			continue;
		EntityId idK = (k == 0) ? GetP1Id() : m_players[k].id;
		IEntity *pK = idK ? m_pGame->GetSystem()->GetIEntitySystem()->GetEntity(idK) : 0;
		IEntity *pT = m_pGame->GetSystem()->GetIEntitySystem()->GetEntity(s_wkId[k]);
		float fT = CoopSeconds();
		float fD = (pK && pT) ? sqrtf((pK->GetPos().x - pT->GetPos().x) * (pK->GetPos().x - pT->GetPos().x) + (pK->GetPos().y - pT->GetPos().y) * (pK->GetPos().y - pT->GetPos().y)) : 0.0f;
		if (fD < 1.5f)
			s_lkId[k] = 0;   // near it the view stays as it is
		if (!pK || !pT || fD < 0.6f || fT >= s_wkEnd[k])
		{
			if (pK && pT && fT >= s_wkEnd[k] && fD >= 0.6f && !s_wkMoved[k])
			{
				// something is in the way: it lies in front of their feet now, the last steps are still walked
				Vec3 vTo = pT->GetPos() - pK->GetPos();
				vTo.z = 0;
				pT->SetPos(pK->GetPos() + vTo * (0.7f / fD) + Vec3(0, 0, 0.2f));
				CoopTrack("walk: player %d is stopped %.1f m before the pickup, it was put in front of their feet", k + 1, fD);
				s_wkMoved[k] = true;
				s_wkEnd[k] = fT + 0.8f;
				continue;
			}
			CoopTrack("walk: player %d %s the pickup (%.1f m left)", k + 1, (pK && pT && fD < 0.6f) ? "reached" : "did not reach", fD);
			s_wkId[k] = 0;
			continue;
		}
		float st[4] = { 0, 0.6f, 0, 0 };   // left stick forward, a walk
		int nPad = m_players[k].nPad >= 0 ? m_players[k].nPad : k;
		TestPad(k, nPad, 0, 0.12f, st, false);
	}
	if (s_lookLogSlot >= 0 && CoopSeconds() >= s_lookLogAt)
	{
		int n = s_lookLogSlot;
		s_lookLogSlot = -1;
		EntityId idL = (n == 0) ? GetP1Id() : m_players[n].id;
		IEntity *pL = idL ? m_pGame->GetSystem()->GetIEntitySystem()->GetEntity(idL) : 0;
		Vec3 vC = (n == 0 && m_pGame->m_pClient) ? m_pGame->m_pClient->m_PlayerProcessingCmd.GetDeltaAngles() : m_players[n].cmd.GetDeltaAngles();
		Vec3 vE = pL ? pL->GetAngles() : Vec3(0, 0, 0);
		CoopTrack("look: player %d AFTER 0.5 s cmd angles (pitch %.0f, yaw %.0f), entity angles (%.0f, %.0f, %.0f), camera angles (pitch %.1f, yaw %.1f)", n + 1, vC.x, vC.z, vE.x, vE.y, vE.z, s_vLastCamAng[n].x, s_vLastCamAng[n].z);
		CPlayer *pLP = (n >= 0 && idL) ? GetPlayer(idL) : 0;
		IEntity *pTg = s_lkId[n] ? m_pGame->GetSystem()->GetIEntitySystem()->GetEntity(s_lkId[n]) : 0;
		CoopTrack("look: player %d angle limit V %d, stance %d; target %s z %.2f now, %.2f when looked at", n + 1, pLP ? (int)pLP->IsAngleLimitVOn() : -1,
			pLP ? (int)pLP->m_CurStance : -1, pTg ? pTg->GetName() : "-", pTg ? pTg->GetPos().z : 0.0f, s_lkZ0[n]);
	}
	for (int k = 0; k < COOP_MAX_PLAYERS; k++)
	{
		if (!s_lkId[k])
			continue;
		float fT = CoopSeconds();
		IEntity *pTg = m_pGame->GetSystem()->GetIEntitySystem()->GetEntity(s_lkId[k]);
		if (fT >= s_lkEnd[k] || !pTg || !s_dwLastCamAt[k] || GetTickCount() - s_dwLastCamAt[k] > 500)
		{
			if (pTg && s_dwLastCamAt[k])
			{
				Vec3 vD = (pTg->GetPos() + Vec3(0, 0, s_lkChest[k])) - s_vLastCam[k];
				float fWantP = CoopPitchTo(vD);
				CoopTrack("look: player %d settled: wanted pitch %.1f, camera pitch %.1f (error %.1f deg)", k + 1, fWantP, s_vLastCamAng[k].x, fWantP - s_vLastCamAng[k].x);
			}
			s_lkId[k] = 0;
			continue;
		}
		Vec3 vD = (pTg->GetPos() + Vec3(0, 0, s_lkChest[k])) - s_vLastCam[k];
		float fWantY = RAD2DEG(atan2f(vD.x, -vD.y));
		float fWantP = CoopPitchTo(vD);
		float fEY = fWantY - s_vLastCamAng[k].z, fEP = fWantP - s_vLastCamAng[k].x;
		fEY = CoopAngle180(fEY);
		float fErr = fabsf(fEY) + fabsf(fEP);
		if (fErr > s_lkPrevErr[k] + 0.5f)
		{
			if (++s_lkBad[k] >= 8)
			{
				CoopTrack("look: player %d correction stopped: the error grows (%.1f -> %.1f deg)", k + 1, s_lkPrevErr[k], fErr);
				s_lkId[k] = 0;
				// (the corrections did not reach the view, so they piled up: b186
				// left player 1 looking at the floor at the Volcano start)
				CXEntityProcessingCmd *pB = (k == 0) ? (m_pGame->m_pClient ? &m_pGame->m_pClient->m_PlayerProcessingCmd : 0) : &m_players[k].cmd;
				if (pB)
					pB->SetDeltaAngles(s_lkAng[k]);
				continue;
			}
		}
		s_lkPrevErr[k] = fErr;
		if (fErr < 0.3f)
			continue;
		CXEntityProcessingCmd *pC = (k == 0) ? (m_pGame->m_pClient ? &m_pGame->m_pClient->m_PlayerProcessingCmd : 0) : &m_players[k].cmd;
		if (!pC)
			continue;
		Vec3 vA = pC->GetDeltaAngles();
		vA.x += fEP * 0.35f;
		vA.z += fEY * 0.35f;
		pC->SetDeltaAngles(vA);
	}
	{
		// Tester lines (see QueueTestSteps): from the settings file, then from the console.
		for (size_t i = 0; i < s_fileCmds.size(); i++)
		{
			size_t nEq = s_fileCmds[i].find('=');
			string szName = s_fileCmds[i].substr(0, nEq), szVal = s_fileCmds[i].substr(nEq + 1);
			if (stricmp(szName.c_str(), "coop_pad_sim") == 0)
				QueueTestSteps(szVal);
			else if (stricmp(szName.c_str(), "coop_ctl_open") == 0)
				QueueTestSteps(string("open ") + szVal);
			else if (stricmp(szName.c_str(), "coop_look") == 0)
				QueueTestSteps(string("look ") + szVal);
			else if (stricmp(szName.c_str(), "coop_selftest") == 0)
				StartSelfTest(szVal.c_str());
		}
		s_fileCmds.clear();
		ICVar *pSim = pConsole->GetCVar("coop_pad_sim");
		if (pSim && pSim->GetString() && pSim->GetString()[0])
		{
			string szAll = pSim->GetString();
			pSim->ForceSet("");
			QueueTestSteps(szAll);
		}
		ICVar *pCtl = pConsole->GetCVar("coop_ctl_open");
		if (pCtl && pCtl->GetString() && atoi(pCtl->GetString()) > 0)
		{
			string szOpen = string("open ") + pCtl->GetString();
			pCtl->ForceSet("0");
			QueueTestSteps(szOpen);
		}
		ICVar *pLook = pConsole->GetCVar("coop_look");
		if (pLook && pLook->GetString() && pLook->GetString()[0])
		{
			string szLook = string("look ") + pLook->GetString();
			pLook->ForceSet("");
			QueueTestSteps(szLook);
		}
		float fNowT = CoopSeconds();
		while (!s_sim.empty() && fNowT >= s_sim[0].fAt)
		{
			SSimStep st = s_sim[0];
			s_sim.erase(s_sim.begin());
			if (st.nKind == 1)
				OpenControlsPage(st.nPlayer - 1);
			else if (st.nKind == 2)
				TestLookAt(st.nPlayer, st.szTarget);
			else if (st.nKind == 3)
				TestFetchEnemy(st.nPlayer, st.szTarget, (int)st.nMask - 1);
			else if (st.nKind == 15)
			{
				IEntity *pT = s_plEnt[st.nPlayer - 1] ? m_pGame->GetSystem()->GetIEntitySystem()->GetEntity(s_plEnt[st.nPlayer - 1]) : 0;
				if (pT)
					TestLookAt(st.nPlayer, CoopIdName(pT->GetId()).c_str());
			}
			else if (st.nKind == 13)
			{
				s_wkId[st.nPlayer - 1] = s_plEnt[st.nPlayer - 1];
				s_wkEnd[st.nPlayer - 1] = CoopSeconds() + 3.4f;
				s_wkMoved[st.nPlayer - 1] = false;
			}
			else if (st.nKind == 12)
			{
				IEntity *pT = s_fetchId[st.nPlayer - 1] ? m_pGame->GetSystem()->GetIEntitySystem()->GetEntity(s_fetchId[st.nPlayer - 1]) : 0;
				if (pT)
					TestLookAt(st.nPlayer, CoopIdName(pT->GetId()).c_str());
			}
			else if (st.nKind == 9)
				TestGive(st.nPlayer, st.szTarget);
			else if (st.nKind == 16)
			{
				// heat goggles with full energy
				EntityId idH = (st.nPlayer == 1) ? GetP1Id() : m_players[st.nPlayer - 1].id;
				char szCode[256];
				_snprintf(szCode, sizeof(szCode), "local e = System:GetEntity(%d); if (e) then if (not e.items) then e.items = {}; end; e.items.heatvisiongoggles = 1; e.Energy = e.MaxEnergy or 100; end", (int)idH);
				RunScript(szCode);
				CoopTrack("test: player %d has heat goggles and energy now", st.nPlayer);
			}
			else if (st.nKind == 17)
			{
				int nPad = m_players[st.nPlayer - 1].nPad;
				if (nPad < 0 || nPad >= COOP_MAX_PADS)
					nPad = st.nPlayer - 1;
				m_input.SimulateHold(nPad, st.nMask, st.fSec);
				CoopTrack("test: player %d holds buttons %x for %.1f s (pad %d)", st.nPlayer, st.nMask, st.fSec, nPad + 1);
			}
			else if (st.nKind == 10)
				TestFill(st.nPlayer);
			else if (st.nKind == 11)
				TestPlace(st.nPlayer);
			else if (st.nKind == 6)
			{
				// a button of the player's own binding, held through the normal pad path
				int n = st.nPlayer - 1;
				s_wkId[n] = 0;   // a walk still going would let go of the button
				int nPad = m_players[n].nPad;
				if (nPad < 0 || nPad >= COOP_MAX_PADS)
					nPad = n;
				int nAct = (int)st.nMask & 0xff;
				bool bAimToo = (st.nMask & 0x100) != 0;      // with the aim button held
				TestPad(n, nPad, PadBind(n, nAct) | (bAimToo ? PadBind(n, COOP_ACT_AIM) : 0), st.fSec, 0, true);
				CoopTrack("pad sim: player %d (pad %d) presses %s (%s)%s for %.2f s", st.nPlayer, nPad + 1, CoopActionName(nAct),
					CoopButtonName(PadBind(n, nAct), PadTypeOf(n)), bAimToo ? " while aiming" : "", st.fSec);
			}
			else if (st.nKind == 7)
				SelfTestCheck((int)st.nMask, st.nPlayer);
			else if (st.nKind == 4 || st.nKind == 5)
			{
				// takes the binoculars away (or hands them back): the "no binoculars picked up" case
				int n = st.nPlayer - 1;
				EntityId idB = (n == 0) ? GetP1Id() : m_players[n].id;
				CPlayer *pB = idB ? GetPlayer(idB) : 0;
				if (pB)
				{
					pB->m_stats.has_binoculars = (st.nKind == 5);
					if (st.nKind == 4)
						m_players[n].bBinoc = false;
				}
				CoopTrack("test: player %d %s", st.nPlayer, pB ? (st.nKind == 4 ? "has no binoculars now" : "has binoculars now") : "not found");
			}
			else
			{
				// The player's pad: the one chosen on the screen while it is open, else the player's own.
				int nPad = m_bMenuOpen ? m_menuPads[st.nPlayer - 1] : m_players[st.nPlayer - 1].nPad;
				if (nPad < 0 || nPad >= COOP_MAX_PADS)
					nPad = st.nPlayer - 1;
				TestPad(st.nPlayer - 1, nPad, st.nMask, st.fSec, st.st, false);
				CoopTrack("pad sim: player %d (pad %d) holds %x for %.2f s%s", st.nPlayer, nPad + 1, st.nMask, st.fSec,
					(st.st[0] || st.st[1] || st.st[2] || st.st[3]) ? " with stick" : "");
			}
		}
	}
	ICVar *pJoin = pConsole->GetCVar("coop_join");
	ICVar *pLeave = pConsole->GetCVar("coop_leave");
	ICVar *pStatus = pConsole->GetCVar("coop_status");
	if (pJoin && pJoin->GetIVal() >= 0)
	{
		// coop_join N from the console: say what happened, since nothing is
		// seen when the player cannot join now.
		int nSlot = pJoin->GetIVal() - 1;
		pJoin->Set(-1);
		ILog *pLog = m_pGame->GetSystem()->GetILog();
		if (nSlot < 1 || nSlot >= COOP_MAX_PLAYERS)
			pLog->LogToConsole("[Coop] coop_join: give a player number from 2 to 4");
		else if (m_players[nSlot].bActive)
			pLog->LogToConsole("[Coop] coop_join: player %d is already playing", nSlot + 1);
		else if (InGameNow() && !m_bCoopSession)
			pLog->LogToConsole("[Coop] coop_join: this is a single-player game; start co-op from SPLITSCREEN CO-OP");
		else if (SceneUp())
			pLog->LogToConsole("[Coop] coop_join: not during a cutscene, try again after it");
		else
		{
			Join(nSlot);
			SavePadAssignment();
			pLog->LogToConsole("[Coop] coop_join: player %d joined on controller %d (they appear in the game in a moment)", nSlot + 1, m_players[nSlot].nPad + 1);
		}
		CoopTrack("console coop_join %d", nSlot + 1);
	}
	if (pLeave && pLeave->GetIVal() >= 1) { Leave(pLeave->GetIVal() - 1); pLeave->Set(-1); }
	if (pStatus && pStatus->GetIVal())    { DumpStatus(); pStatus->Set(0); }
}

// This PC lost its own player after a load (416, online: joined while the host loads): their
// body stood in the level, but the client knew no player, so nobody could join, be revived or
// start again. Who it was says the server, else the only body that is nobody else's.
int g_nCoopBodyErrors = 0;      // (the self-tests look at it)
void CCoopManager::CheckP1Lost()
{
	static float s_fSince = 0, s_fSaid = -100.0f;
	CXClient *pClient = m_pGame->m_pClient;
	// (or has a partner's: both would play one body, 425 after the second load)
	IEntity *pNow = pClient && GetPlayer(pClient->m_wPlayerID) ? GetEntity(pClient->m_wPlayerID) : 0;
	if (!pClient || !m_pGame->m_pServer || m_bGuest || !IsCoopOn() || m_pGame->IsMultiplayer() || m_pGame->IsLoadingLevelFromFile() || (pNow && strnicmp(pNow->GetName(), "CoopPlayer", 10) != 0))
	{
		s_fSince = 0;
		return;
	}
	float fNow = CoopSeconds();
	if (s_fSince <= 0 || s_fSince > fNow)
		s_fSince = fNow;
	if (fNow - s_fSince < 0.5f)
		return;
	EntityId idSlot = INVALID_WID, idBody = INVALID_WID;
	CXServerSlot *pOwn = 0;
	CXServer::XSlotMap &slots = m_pGame->m_pServer->GetSlotsMap();
	for (CXServer::XSlotMap::iterator it = slots.begin(); it != slots.end(); ++it)
		if (it->second && it->second->IsLocalHost() && !it->second->IsXServerSlotGarbage())
		{
			pOwn = it->second;
			idSlot = pOwn->GetPlayerId();
		}
	IEntityItPtr pIt = m_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		if (pE->IsGarbage() || strnicmp(pE->GetName(), "CoopPlayer", 10) == 0)
			continue;
		CPlayer *pP = GetPlayer(pE->GetId());
		if (pP && !pP->IsAI() && (idBody == INVALID_WID || pE->GetId() == idSlot))
			idBody = pE->GetId();
	}
	if (idBody != INVALID_WID || fNow > s_fSaid + 30.0f || fNow < s_fSaid)
	{
		s_fSaid = fNow;
		g_nCoopBodyErrors++;
		IEntity *pWas = GetEntity(pClient->m_wPlayerID);
		CoopTrack("error: player 1 lost their body: the client has %d (%s), the server %d, in the level %d%s", (int)pClient->m_wPlayerID,
			pWas ? pWas->GetName() : "nothing", (int)idSlot, (int)idBody, idBody != INVALID_WID ? ", given back" : "");
	}
	s_fSince = 0;
	if (idBody != INVALID_WID)
	{
		pClient->SetPlayerID(idBody);
		if (pOwn && idSlot != idBody)
			pOwn->SetPlayerID(idBody);
	}
}

//////////////////////////////////////////////////////////////////////
// Per-frame update.
//////////////////////////////////////////////////////////////////////
void CCoopManager::UpdateBeforeClient()
{
	IConsole *pConsole = m_pGame->GetSystem()->GetIConsole();

	// Player 1 must be the client's player between frames.
	if (m_bLocalSwapped)
	{
		// (after a load the number can belong to some other thing)
		if (GetPlayer(m_idRealP1))
			SetActiveLocalPlayer(m_idRealP1);
		m_bLocalSwapped = false;
	}
	CheckP1Lost();

	if (!coop_enable->GetIVal())
	{
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive)
				Leave(i);
	}

	// A start or load from the menus that did not happen (back to the game
	// with ESC) does not change the session later on.
	if (m_nPendingSession >= 0 && !m_pGame->m_bMenuOverlay && InGameNow())
		m_nPendingSession = -1;

	bool bCoop = IsCoopOn();
	bool bInGame = InGameNow();
	bool bMenuJustClosed = (m_nFrame == m_nMenuCloseFrame);
	float fNow = Now();
	float fFrameTime = m_pGame->GetSystem()->GetITimer()->GetFrameTime();

	// (Joining with START on a free controller: UpdateJoins, CoopJoin.cpp.)
	// Drop-out: players 2-4 hold BACK. A pad that is unplugged keeps its player.
	for (int i = 1; i < COOP_MAX_PLAYERS && bCoop; i++)
		if (m_players[i].bActive && m_players[i].nPad >= 0)
			UpdateLeaveHold(i, fFrameTime, bInGame);

	// Player 1 has the T key for a teleport to the closest teammate; on the controller
	// BACK (held: steady the scope) tapped twice does it.
	if (bCoop && m_players[0].nPad >= 0 && coop_p1_pad->GetIVal())
	{
		static float s_fTap = -1.0f;    // seconds since the first tap (-1: none)
		SCoopPlayer &p = m_players[0];
		const SCoopPadState &pad = m_input.GetPad(p.nPad);
		if (s_fTap >= 0 && (s_fTap += fFrameTime) > 0.6f)
			s_fTap = -1.0f;
		if (pad.connected && pad.Held(COOP_PAD_BACK))
		{
			if (pad.pressed & ~COOP_PAD_BACK)
				p.bBackCombo = true;
			p.fBackHeld += fFrameTime;
		}
		else
		{
			if (pad.connected && p.fBackHeld > 0 && p.fBackHeld < 0.35f && !p.bBackCombo && bInGame && !m_bMenuOpen && !bMenuJustClosed && GetPlayerCount() > 1)
			{
				if (s_fTap >= 0)
				{
					s_fTap = -1.0f;
					TeleportP1ToTeammate();
				}
				else
					s_fTap = 0;
			}
			p.fBackHeld = 0;
			p.bBackCombo = false;
		}
	}

	if (bCoop && (m_fLastSpawnCheck + 0.25f < fNow || m_fLastSpawnCheck > fNow))
	{
		m_fLastSpawnCheck = fNow;
		CheckPlayers();
	}

	CoopNetHostFrame();

	// (the host's menu does not stop an online game: the controller belongs to the menu)
	if (m_pGame->m_bMenuOverlay || (m_bMenuOpen && CoopNetOn()) || CoopNetWaiting())
		bInGame = false;
	// (what is held when the waiting ends counts from the next press)
	if (CoopNetWaiting())
		for (int k = 0; k < COOP_MAX_PADS; k++)
			m_nPadSwallow[k] |= m_input.GetPad(k).buttons;

	// START (Options / Menu button): a tap uses things (see BuildPadCmd), holding it
	// opens the pause menu, on player 1's controller only. (Also in the online lobby.)
	if (bInGame || (CoopNetWaiting() && !m_pGame->m_bMenuOverlay && !m_bMenuOpen))
	{
		static float s_fStartHeld[COOP_MAX_PLAYERS] = { 0, 0, 0, 0 };
		static float s_fStartLook = 0;
		float fStartStep = CLAMP(CoopSeconds() - s_fStartLook, 0.0f, 0.3f);
		s_fStartLook = CoopSeconds();
		for (int i = 0; i < 1; i++)
		{
			SCoopPlayer &p = m_players[i];
			bool bOk = p.bActive && p.nPad >= 0 && (i > 0 || coop_p1_pad->GetIVal());
			const SCoopPadState &pad = m_input.GetPad(bOk ? p.nPad : 0);
			if (!bOk || !pad.connected || !pad.Held(COOP_PAD_START) || pad.Held(COOP_PAD_BACK) || bMenuJustClosed)
			{
				s_fStartHeld[i] = 0;
				continue;
			}
			// (by the wall clock: a slow window's frame time is cut short)
			float fBefore = s_fStartHeld[i];
			s_fStartHeld[i] += fBefore > 0 ? max(fFrameTime, fStartStep) : fFrameTime;
			if (fBefore < kPauseHoldTime && s_fStartHeld[i] >= kPauseHoldTime)
			{
				if (CoopNetWaiting())
					CoopTrack("online: START held, the menu opens over the waiting screen");
				m_pGame->SendMessage("Switch");   // open the menu, same as ESC
				return;
			}
		}
	}

	// Player 1's controller also drives player 1, through the normal client command.
	if (bInGame && coop_p1_pad->GetIVal() && m_pGame->m_pClient && m_players[0].nPad >= 0)
	{
		const SCoopPadState &pad = m_input.GetPad(m_players[0].nPad);
		CPlayer *pP1 = GetPlayer(GetP1Id());
		if (pad.connected && pP1)
		{
			// Down: only the look is used (ProcessCmd drops the rest).
			BuildPadCmd(0, pP1, pad, m_pGame->m_pClient->m_PlayerProcessingCmd, fFrameTime);
			if (m_players[0].bDowned)
			{
				m_players[0].nZoomEvent = -1;
				m_players[0].bAiming = m_players[0].bSprint = false;
			}
			if (m_players[0].bBinoc)
				m_players[0].nZoomEvent = -1;   // LT steps the binocular zoom instead
			if (m_players[0].nZoomEvent >= 0 || m_players[0].bAiming || s_bPadAim)
				PadAimP1(pP1);
		}
	}
	// The controller went away (battery, cable, given to somebody else) with the trigger held: nobody would let go of it.
	const bool bP1Away = PadAway(0, coop_p1_pad->GetIVal() && m_players[0].nPad >= 0 && m_input.GetPad(m_players[0].nPad).connected);
	if (bInGame && bP1Away && (m_players[0].bAiming || s_bPadAim))
	{
		m_players[0].bAiming = m_players[0].bSprint = false;
		if (CPlayer *pP1 = GetPlayer(GetP1Id()))
			PadAimP1(pP1);
	}
}

// The game's hints name keyboard keys ("Press DROPWEAPON (Default J) to drop ...",
// "Press USE ..."). A player on a controller sees their own button instead.
void CCoopManager::PadHintText(int nSlot, const char *szIn, string &szOut)
{
	szOut = szIn ? szIn : "";
	if (nSlot < 0 || nSlot >= COOP_MAX_PLAYERS || m_players[nSlot].nPad < 0 || !m_input.GetPad(m_players[nSlot].nPad).connected)
		return;
	int nType = PadTypeOf(nSlot);
	string szDrop = string("Hold ") + CoopButtonName(PadBind(nSlot, COOP_ACT_WEAPON), nType);
	string szUse = CoopButtonName(PadBind(nSlot, COOP_ACT_USE), nType);
	// The game's text is localisation tokens ("@PressDropWeapon @RL @AndPickUp @M4"), translated when
	// drawn: the first token becomes the player's own words, the weapon tokens stay.
	size_t nTok = szOut.find("@PressDropWeapon");
	if (nTok != string::npos)
		szOut.replace(nTok, 16, szDrop + ": swap");
	size_t nAnd = szOut.find("@AndPickUp");
	if (nAnd != string::npos)
		szOut.replace(nAnd, 10, "for");
	size_t n = szOut.find("DROPWEAPON");
	if (n != string::npos)
	{
		size_t nStart = n, nEnd = n + 10;
		if (nStart >= 6 && szOut.compare(nStart - 6, 6, "Press ") == 0)
			nStart -= 6;
		if (szOut.compare(nEnd, 10, " (Default ") == 0)
		{
			size_t nClose = szOut.find(')', nEnd);
			if (nClose != string::npos)
				nEnd = nClose + 1;
		}
		szOut.replace(nStart, nEnd - nStart, szDrop);
	}
	// "Press USE button to ..." / "Press USE to ..."
	n = szOut.find("Press USE");
	if (n != string::npos)
	{
		size_t nLen = 3;
		if (szOut.compare(n + 9, 4, "_KEY") == 0 || szOut.compare(n + 9, 4, " KEY") == 0)
			nLen = 7;
		else if (szOut.compare(n + 9, 7, " button") == 0)
			nLen = 10;
		szOut.replace(n + 6, nLen, szUse);
	}
}

string CCoopManager::KeyNameOf(int nAction)
{
	IActionMapManager *pMaps = m_pGame->GetActionMapManager();
	IActionMap *pMap = pMaps ? pMaps->GetActionMap("default") : 0;
	IInput *pInput = m_pGame->GetSystem()->GetIInput();
	for (int i = 0; pMap && pInput && i < MAX_BINDS_PER_ACTION; i++)
	{
		int nKey = 0, nMod = 0;
		pMap->GetBinding(nAction, i, nKey, nMod);
		if (!nKey)
			continue;
		if (!IS_MOUSE_KEY(nKey))
		{
			// (by the letters on this PC's keyboard)
			wchar_t szw[64] = { 0 };
			if (pInput->GetOSKeyName(nKey, szw, 63) && szw[0])
			{
				string sz;
				bool bPlain = true;
				for (int k = 0; szw[k]; k++)
				{
					bPlain = bPlain && szw[k] < 128;
					sz += (char)toupper((int)(szw[k] & 127));
				}
				if (bPlain)
					return sz;
			}
		}
		const char *sz = pInput->GetKeyName(nKey, 0, true);
		if (sz && sz[0])
			return sz;
	}
	return "";
}

bool CCoopManager::KeyHeldFor(int nAction)
{
	IActionMapManager *pMaps = m_pGame->GetActionMapManager();
	IActionMap *pMap = pMaps ? pMaps->GetActionMap("default") : 0;
	IInput *pInput = m_pGame->GetSystem()->GetIInput();
	if (!pInput || CoopChatTyping())     // (a letter of a message is not the key)
		return false;
	bool bAny = false;
	for (int i = 0; pMap && i < MAX_BINDS_PER_ACTION; i++)
	{
		int nKey = 0, nMod = 0;
		pMap->GetBinding(nAction, i, nKey, nMod);
		if (!nKey)
			continue;
		bAny = true;
		if (IS_MOUSE_KEY(nKey) ? pInput->MouseDown(nKey) : pInput->KeyDown(nKey))
			return true;
	}
	return !bAny && nAction == ACTION_USE && pInput->KeyDown(XKEY_F);
}

static bool WordChar(wchar_t c)
{
	return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || c == L'_' || c > 127;
}

// The game's texts name the action, not the key ("Press USE_KEY to drive the 4WD vehicle", "Press
// DROPWEAPON (Default J) ..."), many only after the translation. Here they are translated.
void CCoopManager::PromptWords(wstring &sz)
{
	static const struct { const wchar_t *szWord; int nAct, nGame; } s_words[] =
	{
		{ L"USE_KEY", COOP_ACT_USE, ACTION_USE }, { L"USE", COOP_ACT_USE, ACTION_USE }, { L"la touche UTILISER", COOP_ACT_USE, ACTION_USE }, { L"UTILISER", COOP_ACT_USE, ACTION_USE }, { L"DROPWEAPON", COOP_ACT_WEAPON, ACTION_DROPWEAPON },
	};
	for (int w = 0; w < sizeof(s_words) / sizeof(s_words[0]); w++)
	{
		const size_t nLen = wcslen(s_words[w].szWord);
		size_t n = sz.find(s_words[w].szWord);
		while (n != wstring::npos && ((n > 0 && WordChar(sz[n - 1])) || (n + nLen < sz.size() && WordChar(sz[n + nLen]))))
			n = sz.find(s_words[w].szWord, n + 1);
		if (n == wstring::npos)
			continue;
		// (a line all in capitals: an ordinary word)
		bool bSmall = false;
		for (size_t k = 0; k < sz.size(); k++)
			bSmall = bSmall || (sz[k] >= L'a' && sz[k] <= L'z');
		if (!bSmall)
			return;
		CXClient *pClient = m_pGame->m_pClient;
		int nSlot = pClient ? GetSlotOfEntity(pClient->GetPlayerId()) : 0;
		if (nSlot < 0 || nSlot >= COOP_MAX_PLAYERS)
			nSlot = 0;
		const bool bPad = m_players[nSlot].nPad >= 0 && m_input.GetPad(m_players[nSlot].nPad).connected && (nSlot > 0 || coop_p1_pad->GetIVal());
		const bool bDrop = s_words[w].nAct == COOP_ACT_WEAPON;
		string szBy = bPad ? string(CoopButtonName(PadBind(nSlot, s_words[w].nAct), PadTypeOf(nSlot))) : KeyNameOf(s_words[w].nGame);
		if (szBy.empty())
			continue;
		size_t nStart = n, nEnd = n + nLen;
		// ("Press USE KEY to ...", "Press USE button to ...": the name is enough)
		static const wchar_t *s_after[] = { L" KEY", L" key", L" Key", L" BUTTON", L" button", L" Button" };
		for (int k = 0; k < sizeof(s_after) / sizeof(s_after[0]) && !bDrop; k++)
		{
			const size_t nAfter = wcslen(s_after[k]);
			if (sz.compare(nEnd, nAfter, s_after[k]) == 0 && (nEnd + nAfter == sz.size() || !WordChar(sz[nEnd + nAfter])))
			{
				nEnd += nAfter;
				break;
			}
		}
		if (bDrop && sz.compare(nEnd, 10, L" (Default ") == 0 && sz.find(L')', nEnd) != wstring::npos)
			nEnd = sz.find(L')', nEnd) + 1;
		if (bPad && bDrop && nStart >= 6 && sz.compare(nStart - 6, 6, L"Press ") == 0)
			nStart -= 6, szBy = string("Hold ") + szBy;
		wstring szw;
		for (size_t k = 0; k < szBy.size(); k++)
			szw += (wchar_t)(unsigned char)szBy[k];
		sz.replace(nStart, nEnd - nStart, szw);
	}
}

unsigned int CCoopManager::PadBind(int nSlot, int nAction) const
{
	unsigned int b[COOP_ACT_COUNT];
	nSlot = CfgSlot(nSlot);
	CoopParseBinds((nSlot >= 0 && nSlot < COOP_MAX_PLAYERS && coop_binds[nSlot]) ? coop_binds[nSlot]->GetString() : 0, b);
	return (nAction >= 0 && nAction < COOP_ACT_COUNT) ? b[nAction] : 0;
}

void CCoopManager::BuildPadCmd(int nSlot, CPlayer *pPlayer, const SCoopPadState &padIn, CXEntityProcessingCmd &cmd, float fFrameTime)
{
	// Buttons pressed in a menu stay hidden from the game until they are let go.
	SCoopPadState pad = padIn;
	for (int k = 0; k < COOP_MAX_PADS; k++)
		if (&padIn == &m_input.GetPad(k))
		{
			unsigned int nSw = m_nPadSwallow[k];
			pad.buttons &= ~nSw;
			pad.pressed &= ~nSw;
			if (nSw & COOP_PAD_LT) pad.lt = 0;
			if (nSw & COOP_PAD_RT) pad.rt = 0;
		}
	if (CoopNetWaiting())
		pad.buttons = pad.pressed = 0, pad.lt = pad.rt = pad.lx = pad.ly = pad.rx = pad.ry = 0;
	SCoopPlayer &p = m_players[nSlot];
	// After a drop: what lies near them now (the dropped weapon is a pickup the script spawns).
	if (p.fDropLogAt > 0 && Now() >= p.fDropLogAt)
	{
		p.fDropLogAt = 0;
		Vec3 vMe = pPlayer->GetEntity()->GetPos();
		int nFound = 0;
		IEntityItPtr pIt = m_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
		IEntity *pE;
		while ((pE = pIt->Next()) != 0 && nFound < 12)
		{
			if (pE->IsGarbage() || pE == pPlayer->GetEntity())
				continue;
			Vec3 v = pE->GetPos();
			if ((v - vMe).len2() > 6.0f * 6.0f)
				continue;
			const char *szCls = pE->GetEntityClassName();
			if (!szCls || (!strstr(szCls, "ickup") && !strstr(szCls, "eapon")))
				continue;
			CoopTrack("P%d drop: %s (class %s) lies at %.1f %.1f %.1f, %.1f m away", nSlot + 1, pE->GetName(), szCls, v.x, v.y, v.z, (v - vMe).Length());
			nFound++;
		}
		CoopTrack("P%d drop: %d pickup(s) within 6 m now, weapon in hand %d", nSlot + 1, nFound, (int)pPlayer->GetSelectedWeaponId());
		p.nDropPickups = nFound;
		p.nDropWeaponAfter = (int)pPlayer->GetSelectedWeaponId();
	}
	// This player's buttons (set on the controls page).
	unsigned int bnd[COOP_ACT_COUNT];
	int nCfg = CfgSlot(nSlot);
	CoopParseBinds(coop_binds[nCfg] ? coop_binds[nCfg]->GetString() : 0, bnd);
	ScopeButtons(nSlot, pPlayer, pad, bnd[COOP_ACT_AIM] | bnd[COOP_ACT_FIRE]);

	// Move: left stick. Movement is digital in this game, a light push walks.
	// (0.1 behind the dead zone = about a third of the way; it was 0.43 of the way. A direction counts
	// from a quarter of the push, so a light push straight on does not go sideways too.)
	const float kMoveThreshold = 0.1f;
	float fMove = sqrtf(pad.lx*pad.lx + pad.ly*pad.ly);
	float fAxis = max(kMoveThreshold, 0.25f * fMove);
	if (pad.ly >  fAxis) cmd.AddAction(ACTION_MOVE_FORWARD);
	if (pad.ly < -fAxis) cmd.AddAction(ACTION_MOVE_BACKWARD);
	// (steering goes by how far the stick is pushed, so it can start right behind the dead zone)
	const float fSide = fabsf(pad.lx);
	const bool bSteers = pPlayer->m_pVehicle && coop_pad_steer->GetIVal() != 0;
	if (bSteers)
	{
		fAxis = max(0.03f, 0.12f * fMove);
		if (fSide > fAxis)
		{
			p.fSteer = min(1.0f, 0.05f + 0.95f * (fSide - fAxis) / (0.65f - fAxis));
			p.fSteerAt = CoopSeconds();
		}
	}
	if (pad.lx >  fAxis) cmd.AddAction(ACTION_MOVE_RIGHT);
	if (pad.lx < -fAxis) cmd.AddAction(ACTION_MOVE_LEFT);
	if (fMove > kMoveThreshold && fMove < 0.6f && !pPlayer->m_pVehicle)
		cmd.AddAction(ACTION_WALK);               // (in a vehicle the walk key is the brake)

	// Sprint: click the left stick, lasts until the stick is let go.
	if (pPlayer->m_pVehicle || (CoopNetClient() && CoopNetRideOf(pPlayer->GetEntity()->GetId())))
	{
		// (in a vehicle it changes seats: once per press, also with the stick let go;
		// a Buggy's gun seat is one of the places, splitscreen and online)
		if (pad.Pressed(bnd[COOP_ACT_SPRINT]))
			cmd.AddAction(ACTION_RUNSPRINT);
		p.bSprint = false;
	}
	else if (pad.Pressed(bnd[COOP_ACT_SPRINT]) && IsRiding(pPlayer->GetEntity()->GetId()))
		RideToGunSeat(nSlot, pPlayer);   // (riding along: the gun seat of a Buggy, if free)
	else if (pad.Pressed(bnd[COOP_ACT_SPRINT]))
		p.bSprint = !p.bSprint;
	if (fMove < kMoveThreshold)
		p.bSprint = false;
	if (p.bSprint)
		cmd.AddAction(ACTION_RUNSPRINT);

	// Look: right stick, slower when zoomed in (as with the mouse).
	float fFovMul = 1.0f;
	IEntityCamera *pCam = pPlayer->GetEntity()->GetCamera();
	if (pCam)
		fFovMul = (float)(pCam->GetFov() / 1.5707963267948966);
	if ((nSlot > 0 || p.bBinoc) && p.fZoom > 1.0f)
		fFovMul /= p.fZoom;
	float fSpeed = coop_look[nCfg]->GetFVal() * fFrameTime * fFovMul;
	// Response curve: fine aim near the centre.
	float rx = pad.rx * fabsf(pad.rx);
	float ry = pad.ry * fabsf(pad.ry);
	// Stick up looks up; coop_invert_y 1 for flight-style.
	if (!coop_invert[nCfg]->GetIVal())
		ry = -ry;
	if (rx != 0.0f)
	{
		cmd.GetDeltaAngles()[ROLL] -= rx * fSpeed;
		cmd.AddAction(ACTION_TURNLR);
	}
	if (ry != 0.0f)
	{
		cmd.GetDeltaAngles()[YAW] += ry * fSpeed * 0.75f;
		cmd.AddAction(ACTION_TURNUD);
	}

	// Buttons.
	if (pad.Held(bnd[COOP_ACT_FIRE]))   cmd.AddAction(ACTION_FIRE0);
	if (pad.Pressed(bnd[COOP_ACT_GRENADE])) cmd.AddAction(ACTION_FIRE_GRENADE);
	// Jump: once per press. The game's own key counts for as long as it is held, and three things
	// need that: coming up in the water, braking a vehicle and letting go of a ladder (the game
	// pushes them back by 1 m a second). On a ladder one press is enough: pushed until they are off.
	{
		bool bPress = pad.Pressed(bnd[COOP_ACT_JUMP]) != 0;
		if (!pPlayer->m_stats.onLadder || p.bDowned)
		{
			if (p.fLadderOff > 0)
				CoopTrack("P%d jump on a ladder: off it after %.2f s, %.2f m from where they hung", nSlot + 1, 1.5f - p.fLadderOff, (pPlayer->GetEntity()->GetPos() - p.vLadderOff).Length());
			p.fLadderOff = 0;
		}
		else if (bPress)
		{
			p.fLadderOff = 1.5f;
			p.vLadderOff = pPlayer->GetEntity()->GetPos();
			CoopTrack("P%d jump on a ladder: letting go", nSlot + 1);
		}
		else if (p.fLadderOff > 0)
		{
			p.fLadderOff -= fFrameTime;
			if (p.fLadderOff < 1.0f && !CoopNetClient())
				PushOffLadder(nSlot, pPlayer);
		}
		if (bPress || p.fLadderOff > 0 || (pad.Held(bnd[COOP_ACT_JUMP]) && (pPlayer->m_pVehicle || pPlayer->IsSwimming())))
			cmd.AddAction(ACTION_JUMP);
	}
	// Crouch button (B / Circle): a tap crouches or stands up again (on release),
	// holding it lies down until it is let go. In a vehicle a press re-centres
	// the camera, as the crouch key does.
	{
		EntityId idMe = pPlayer->GetEntity()->GetId();
		if (pPlayer->m_pVehicle || IsRiding(idMe) || p.bDowned)
		{
			if (pad.Pressed(bnd[COOP_ACT_CROUCH]) && pPlayer->m_pVehicle)
				cmd.AddAction(ACTION_MOVEMODE_TOGGLE);
			p.fBHeld = -1;
			p.bBProne = false;
		}
		else if (pad.Held(bnd[COOP_ACT_CROUCH]))
		{
			float fHold = coop_prone_hold ? coop_prone_hold->GetFVal() : 0.35f;
			if (p.fBHeld < 0)
			{
				p.fBHeld = 0;
				p.bBProne = false;
			}
			else
				p.fBHeld += fFrameTime;
			if (!p.bBProne && p.fBHeld >= fHold)
			{
				p.bBProne = true;
				if (pPlayer->m_bStayCrouch)
					cmd.AddAction(ACTION_MOVEMODE_TOGGLE);   // the crouch toggle off, or it pulls them back up
				if (pPlayer->m_CurStance != CPlayer::eProne)
					cmd.AddAction(ACTION_MOVEMODE2);
				CoopTrack("P%d crouch button held: lie down (stance %d)", nSlot + 1, (int)pPlayer->m_CurStance);
			}
		}
		else if (p.fBHeld >= 0)
		{
			if (p.bBProne)
			{
				if (pPlayer->m_CurStance == CPlayer::eProne)
					cmd.AddAction(ACTION_MOVEMODE2);       // let go: up again
				CoopTrack("P%d crouch button let go: stand up", nSlot + 1);
			}
			else
			{
				cmd.AddAction(ACTION_MOVEMODE_TOGGLE);     // tap: crouch on / off
				CoopTrack("P%d crouch button tap: crouch %s", nSlot + 1, pPlayer->m_bStayCrouch ? "off" : "on");
			}
			p.fBHeld = -1;
			p.bBProne = false;
		}
	}
	if (pad.Pressed(bnd[COOP_ACT_RELOAD])) cmd.AddAction(ACTION_RELOAD);
	if (pad.Pressed(bnd[COOP_ACT_USE])) cmd.AddAction(ACTION_USE);   // once per press, like the key (held = revive)
	if (pad.Pressed(COOP_PAD_START) && !pad.Held(COOP_PAD_BACK))
		cmd.AddAction(ACTION_USE);   // Options / Menu button: use (hold it for the pause menu)
	// Weapon button (Y / Triangle): a tap (on release) takes the next weapon,
	// holding it drops the weapon in hand (it does not switch weapon too).
	if (pad.Held(bnd[COOP_ACT_WEAPON]) && !p.bDowned)
	{
		if (p.fWeaponHeld < 0)
		{
			p.fWeaponHeld = 0;
			p.bWeaponDropped = false;
		}
		else
			p.fWeaponHeld += fFrameTime;
		float fDropHold = coop_drop_hold ? coop_drop_hold->GetFVal() : 0.6f;
		if (!p.bWeaponDropped && p.fWeaponHeld >= fDropHold)
		{
			p.bWeaponDropped = true;
			if (!pPlayer->m_pVehicle)
			{
				cmd.AddAction(ACTION_DROPWEAPON);
				p.fDropLogAt = Now() + 0.6f;
				CoopTrack("P%d weapon button held: drop weapon (weapon %d)", nSlot + 1, (int)pPlayer->GetSelectedWeaponId());
			}
		}
	}
	else if (p.fWeaponHeld >= 0)
	{
		if (!p.bWeaponDropped && !p.bDowned)
			cmd.AddAction(ACTION_NEXT_WEAPON);
		p.fWeaponHeld = -1;
		p.bWeaponDropped = false;
	}
	if (pad.Pressed(bnd[COOP_ACT_FLASHLIGHT]))     cmd.AddAction(ACTION_FLASHLIGHT);
	if (pad.Pressed(bnd[COOP_ACT_CYCLE_GRENADE]))  cmd.AddAction(ACTION_CYCLE_GRENADE);
	// Binoculars and heat goggles (Vortex: no lean on the pad).
	if (pad.Pressed(bnd[COOP_ACT_BINOCULARS]))     ToggleGadget(nSlot, pPlayer, 0);
	if (pad.Pressed(bnd[COOP_ACT_GOGGLES]))        ToggleGadget(nSlot, pPlayer, 1);
	if (pad.Pressed(bnd[COOP_ACT_FIREMODE]))       cmd.AddAction(ACTION_FIREMODE);
	if (pad.Held(COOP_PAD_BACK) && nSlot == 0) cmd.AddAction(ACTION_HOLDBREATH);

	// Aim: hold the left trigger (zoom toggles on press and release).
	// The event is sent while this player is the local one (the zoom script only
	// zooms the local player), with the values the keyboard's zoom key sends.
	// Players 2-4 aim in their own view only (see UpdateAfterClient): the game's
	// zoom script works on one global scope layer and camera, which is player 1's.
	// Binoculars up: no shooting or throwing (as in the game, the gun is down).
	if (p.bBinoc)
	{
		cmd.RemoveAction(ACTION_FIRE0);
		cmd.RemoveAction(ACTION_FIRE_GRENADE);
	}
	bool bAim = pad.Held(bnd[COOP_ACT_AIM]);
	if (bAim != p.bAiming)
	{
		if (nSlot == 0)
			p.nZoomEvent = bAim ? 1 : 0;
		p.bAiming = bAim;
	}
}

// Player 1's aim on a controller: on while the trigger is held, off when it is let go, like
// players 2-4. The game's own event is a switch for the sniper rifle and the launcher (press = on,
// press = off, the release does nothing) and is lost while reloading; with the mouse it stays so.
void CCoopManager::PadAimP1(CPlayer *pP1)
{
	static float s_fNext = 0;
	SCoopPlayer &p = m_players[0];
	const int nEvent = p.nZoomEvent;
	p.nZoomEvent = -1;
	const float fNow = CoopSeconds();
	const bool bEdge = nEvent >= 0;
	if (!bEdge && fNow < s_fNext && s_fNext - fNow < 1.0f)
		return;
	s_fNext = fNow + 0.3f;
	IEntity *pEnt = pP1->GetEntity();
	const bool bUp = pP1->m_stats.aiming;
	if (p.bAiming)
	{
		if (!bEdge && GetPlayerCount() < 2)
		{
			// (one player has the game's own binoculars: the scope's event would put them away)
			PollGameBinoculars(true);
			if (m_bGameBinoc)
				return;
		}
		// (again later only when the game took the aim away, for example after a reload, and they stand)
		// (pressed while running with a scope: not before they stand, as for players 2-4)
		const bool bRunsIn = pP1->m_stats.running && !pP1->m_pVehicle && HasScope(pP1);
		if (!bUp && ((bEdge && !bRunsIn) || (!p.bDowned && !p.bBinoc && !p.idRide && !pP1->m_pVehicle && !pP1->m_pMountedWeapon && pP1->IsAlive()
			&& !pP1->m_stats.moving && !pP1->m_stats.running && !pP1->m_stats.reloading && !IsCutscene())))
			pEnt->SendScriptEvent(ScriptEvent_ZoomToggle, 1);
		s_bPadAim = true;
		return;
	}
	if (bUp)
		pEnt->SendScriptEvent(ScriptEvent_ZoomToggle, 2);      // (2 = off for every weapon)
	else
		s_bPadAim = false;
}

static DWORD s_dwUseAsk[COOP_MAX_PLAYERS] = { 0, 0, 0, 0 };
static bool s_bAtUse[COOP_MAX_PLAYERS] = { false, false, false, false };

void CCoopManager::UpdateAfterClient()
{
	CoopNetWorldLate();
	CoopNetPlayersLate();
	LogModules();
	if (!CanSpawnNow())
		return;
	CheckGunShown();
	if (m_bGuest)
	{
		UpdateNetClient();
		return;
	}
	UpdateDamageHook();
	UpdateLevelScripts();
	UpdateStory();
	TrackPlayers();
	TrackSpeed();

	float fFrameTime = m_pGame->GetSystem()->GetITimer()->GetFrameTime();

	if (CoopNetHosting())
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive && m_players[i].bRemote)
				CoopNetBeforeMove(i, GetPlayer(m_players[i].id));
	NetCheckOut();

	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		if (!p.bActive)
			continue;
		CPlayer *pPlayer = GetPlayer(i == 0 ? GetP1Id() : p.id);
		if (!pPlayer)
			continue;

		UpdateDowned(i, pPlayer, fFrameTime);
		UpdatePlayerFixes(i, pPlayer);
		UpdateRide(i, pPlayer);
		if (i == 0)
		{
			// T: player 1 next to the closest teammate (stuck after a revive and the like).
			{
				IInput *pIn = m_pGame->GetSystem()->GetIInput();
				IConsole *pCon = m_pGame->GetSystem()->GetIConsole();
				if (pIn && GetPlayerCount() > 1 && !m_bMenuOpen && !m_pGame->m_bMenuOverlay && !(pCon && pCon->IsOpened()) &&
					pIn->KeyPressed(XKEY_T) && !CoopChatTyping())
					TeleportP1ToTeammate();
			}
			FollowP1Teleport(pPlayer);
			HintLeftBehind(pPlayer, fFrameTime);
			// Binoculars / heat goggles asked for by a key (the game's item keys
			// call Coop_ItemActivation in a co-op game).
			{
				int nReq = 0;
				if (CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopGadgetReq", nReq) && nReq > 0)
				{
					RunScript("g_CoopGadgetReq = 0;");
					int nReqSlot = nReq / 10 - 1, nItem = nReq % 10;
					if (nReqSlot >= 0 && nReqSlot < COOP_MAX_PLAYERS && m_players[nReqSlot].bActive)
						ToggleGadget(nReqSlot, GetPlayer(nReqSlot == 0 ? GetP1Id() : m_players[nReqSlot].id), nItem);
				}
			}
			UpdateGadgets(0, pPlayer, fFrameTime);
			{
				float fTarget = p.bBinoc ? (p.bAiming ? 8.0f : 4.0f) : 1.0f;
				float fStep = fFrameTime * 8.0f;
				p.fZoom += (fTarget - p.fZoom) * (fStep > 1.0f ? 1.0f : fStep);
				if (fabsf(p.fZoom - fTarget) < 0.01f)
					p.fZoom = fTarget;
			}
			// Player 1 at a button or card slot that another player came to first.
			// (one press counts once: a lift button works again after a moment)
			static bool s_bUseHeld = false;
			bool bUseNow = m_pGame->m_pClient && m_pGame->m_pClient->m_PrevPlayerProcessingCmd.CheckAction(ACTION_USE);
			bool bUseEdge = bUseNow && !s_bUseHeld;
			s_bUseHeld = bUseNow;
			p.szNearLabel = "";
			// Online: player 1 rides along where a joined player drives, as the others do.
			static DWORD s_dwInSeat = 0;
			bool bJustOut = s_dwInSeat && GetTickCount() - s_dwInSeat < 600;
			if (pPlayer->m_pVehicle || p.idRide)
				s_dwInSeat = GetTickCount() | 1;
			if (p.idRide)
			{
				CXEntityProcessingCmd &cmdP1 = m_pGame->m_pClient->m_PrevPlayerProcessingCmd;
				if (cmdP1.CheckAction(ACTION_CHANGE_VIEW))
					m_pGame->SetViewMode(pPlayer->m_bFirstPerson);
				if (cmdP1.CheckAction(ACTION_FLASHLIGHT) && pPlayer->m_stats.has_flashlight)
					pPlayer->SwitchFlashLight(!pPlayer->m_bLightOn);
				if (bUseEdge && Now() - p.fRideSince > 0.6f && !ReviveTargetNear(0))
					EndRide(0, pPlayer, "use");
				if (p.idRide)
					p.szNearLabel = ReviveTargetNear(0) ? "" : "Press USE to get out";
				continue;
			}
			if (bUseEdge && !bJustOut && CoopNetHosting() && !p.bDowned && pPlayer->IsAlive() && !pPlayer->m_pVehicle && !pPlayer->m_pMountedWeapon
				&& !IsNextToDowned(0) && !AtUseTrigger(0, pPlayer))
			{
				IEntity *pRide = FindRideVehicle(pPlayer, 6.5f, true);
				if (pRide && StartRide(0, pPlayer, pRide, "use"))
					continue;
			}
			if (GetPlayerCount() > 1 && !p.bDowned && pPlayer->IsAlive() && !pPlayer->m_pVehicle && !pPlayer->m_pMountedWeapon && !IsNextToDowned(0))
			{
				if (bUseEdge)
					UseTriggers(0, pPlayer, true, 0);
				UseTriggers(0, pPlayer, false, &p.szNearLabel);
			}
			continue;   // P1's command goes through the client
		}

		p.cmd.Reset();
		if (p.bRemote)
		{
			// Their command came from their own PC.
			if (pPlayer->IsAlive())
				CoopNetBuildCmd(i, p.cmd, p.bAiming);
			p.nZoomEvent = -1;
			p.nPad = -1;             // (whatever the co-op screen says)
			if (p.bDowned)
				p.bAiming = false;
		}
		else if (p.nPad >= 0 && m_input.GetPad(p.nPad).connected && pPlayer->IsAlive())
		{
			// Down: the stick still looks around (the view angles of the
			// command); ProcessCmd drops moving, shooting and using.
			BuildPadCmd(i, pPlayer, m_input.GetPad(p.nPad), p.cmd, fFrameTime);
			if (p.bDowned)
			{
				p.nZoomEvent = -1;
				p.bAiming = p.bSprint = false;
			}
		}
		if (!p.bRemote && PadAway(i, p.nPad >= 0 && m_input.GetPad(p.nPad).connected))
			p.bAiming = p.bSprint = false;    // (controller gone with the trigger held: the scope would stay up)

		// Same as the client does for the local player in single player. The
		// weapon scripts play the first-person reload, grenade and fire animations
		// only for the local player, so this player is the local one meanwhile.
		// HUD use text written during this player's turn is theirs.
		IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
		_SmartScriptObject soHud(pSS, true);
		bool bHud = pSS->GetGlobalValue("Hud", soHud);
		string szSavedLabel;
		if (bHud)
		{
			const char *sz = 0;
			if (soHud->GetValue("label", sz) && sz)
				szSavedLabel = sz;
			soHud->SetToNull("label");
		}

		SetActiveLocalPlayer(p.id);
		if (p.fWeaponRefreshAt > 0 && Now() >= p.fWeaponRefreshAt && pPlayer->IsAlive() && !p.bDowned && !pPlayer->m_pVehicle && !p.idRide && !pPlayer->m_pMountedWeapon)
		{
			p.fWeaponRefreshAt = 0;
			int nCur = pPlayer->GetSelectedWeaponId();
			int nWant = nCur >= 0 ? nCur : p.nLastWeapon;
			if (nWant >= 0)
			{
				pPlayer->SelectWeapon(-1, false);
				bool bOk = pPlayer->SelectWeapon(nWant);
				CryLogAlways("[Coop] P%d weapon %d taken out again as their own: %s", i + 1, nWant, bOk ? "ok" : "failed");
				if (!bOk && nCur >= 0)
					pPlayer->SelectWeapon(nCur, false);
			}
		}
		p.nZoomEvent = -1;
		bool bUsePress = p.cmd.CheckAction(ACTION_USE);
		// Next to a downed teammate USE revives only (no vehicle seat, door or
		// pickup on the same press, b133).
		if (bUsePress && !p.bDowned && ReviveTargetNear(i))
		{
			p.cmd.RemoveAction(ACTION_USE);
			bUsePress = false;
		}
		// For the level scripts: a rider gets no "push the boat" or "drive" text.
		{
			IScriptObject *pSORide = pPlayer->GetEntity()->GetScriptObject();
			if (pSORide)
				pSORide->SetValue("coop_riding", p.idRide ? 1 : 0);
		}
		if (p.idRide)
		{
			// Riding: sitting still, looking around (the camera, see RenderView);
			// USE gets out.
			if (bUsePress && Now() - p.fRideSince > 0.6f)
				EndRide(i, pPlayer, "use");
			bUsePress = false;
			// The flashlight works while riding (the player's own actions are not
			// run then, so the game never saw the press).
			if (p.idRide && p.cmd.CheckAction(ACTION_FLASHLIGHT) && pPlayer->m_stats.has_flashlight)
			{
				pPlayer->SwitchFlashLight(!pPlayer->m_bLightOn);
				CoopTrack("P%d flashlight %s while riding", i + 1, pPlayer->m_bLightOn ? "on" : "off");
			}
		}
		else
		{
			// USE next to a vehicle a teammate is in: ride along (the game's own
			// seats are for its driver and gunner).
			s_bAtUse[i] = bUsePress && pPlayer->IsAlive() && !p.bDowned && !pPlayer->m_pVehicle && AtUseTrigger(i, pPlayer);
			if (bUsePress && !s_bAtUse[i] && pPlayer->IsAlive() && !p.bDowned && !pPlayer->m_pVehicle)
			{
				IEntity *pRide = FindRideVehicle(pPlayer, 6.5f, true);
				// or one a friendly character drives (Val's forklift in Factory)
				if (!pRide)
				{
					char szFr[96];
					_snprintf(szFr, sizeof(szFr), "g_CoopRideId = 0; if (Coop_FriendlyRide) then g_CoopRideId = Coop_FriendlyRide(%d, 5); end", (int)p.id);
					RunScript(szFr);
					int nRideId = 0;
					if (CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopRideId", nRideId) && nRideId > 0)
						pRide = m_pGame->GetSystem()->GetIEntitySystem()->GetEntity((EntityId)nRideId);
				}
				if (pRide && StartRide(i, pPlayer, pRide, "use"))
				{
					p.cmd.RemoveAction(ACTION_USE);
					bUsePress = false;
				}
			}
			if (!p.idRide)
			{
				pPlayer->ProcessAngles(p.cmd);
				if (pPlayer->IsAlive())
					pPlayer->ProcessCmd(0, p.cmd);
			}
		}
		if (p.bRemote)
			CoopNetAfterMove(i, pPlayer, pPlayer->IsAlive() && !p.bDowned && !p.idRide && !pPlayer->m_pVehicle && !pPlayer->m_pMountedWeapon);

		// Use: the game's use handler takes the things the player's box touches.
		// If nothing took it (use_pressed stays set), try again with a slightly
		// bigger box, calling OnUse ourselves.
		// In a vehicle: the vehicle's own update takes use_pressed and lets
		// them out; no nearby use or refusal log.
		if (bUsePress && pPlayer->IsAlive() && !p.bDowned && pPlayer->m_pVehicle)
		{
			char szIn[96];
			_snprintf(szIn, sizeof(szIn), "if (Coop_InVehicleUse) then Coop_InVehicleUse(%d); end", (int)p.id);
			RunScript(szIn);
		}
		else if (bUsePress && pPlayer->IsAlive() && !p.bDowned && pPlayer->m_pMountedWeapon)
			CoopTrack("P%d use pressed on a mounted gun: getting off", i + 1);
		else if (bUsePress && pPlayer->IsAlive() && !p.bDowned && IsNextToDowned(i))
			;   // reviving (logged when it starts)
		else if (bUsePress && pPlayer->IsAlive() && !p.bDowned)
		{
			bool bGameUsed = !pPlayer->m_stats.use_pressed;
			int nUsed = bGameUsed ? 0 : UseNearby(pPlayer, true, 0);
			if (!bGameUsed && nUsed <= 0 && UseTriggers(i, pPlayer, true, 0) > 0)
				nUsed = 1;
			// A vehicle the game's contact did not take them into (far from
			// player 1): its own entry, run for them.
			if (!bGameUsed && nUsed <= 0 && !s_bAtUse[i])
			{
				char szEnter[96];
				_snprintf(szEnter, sizeof(szEnter), "g_CoopEntered = 0; if (Coop_EnterNearby) then g_CoopEntered = Coop_EnterNearby(%d); end", (int)p.id);
				RunScript(szEnter);
				int nEntered = 0;
				if (CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopEntered", nEntered) && nEntered > 0)
					nUsed = 1;
			}
			// A beached boat: push it, as player 1 does by holding USE against it.
			if (!bGameUsed && nUsed <= 0 && !s_bAtUse[i])
			{
				char szPush[96];
				_snprintf(szPush, sizeof(szPush), "if (Coop_PushNearby) then g_CoopPushed = Coop_PushNearby(%d); end", (int)p.id);
				int nPushed = 0;
				RunScript(szPush);
				if (CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopPushed", nPushed) && nPushed > 0)
				{
					nUsed = 1;
					RunScript("g_CoopPushed = 0");
				}
				else
				{
					// a vehicle near them that the game would not let them into: why
					char szWhy[96];
					_snprintf(szWhy, sizeof(szWhy), "if (Coop_VehicleEntryWhy) then Coop_VehicleEntryWhy(%d, \"use\"); end", (int)p.id);
					RunScript(szWhy);
				}
			}
			CryLogAlways("[Coop] P%d use: game %s, nearby %s", i + 1, bGameUsed ? "used" : "nothing",
				bGameUsed ? "-" : (nUsed > 0 ? "used" : (nUsed == 0 ? "nothing usable" : "refused")));
			if (!bGameUsed && nUsed == 0)
				s_dwUseAsk[i] = GetTickCount() | 1;     // a lever or button of the level may still answer
			else
				CoopTrack("P%d use pressed: %s", i + 1, bGameUsed ? "the game used something" : (nUsed > 0 ? "used something nearby" : "refused"));
		}
		if (s_dwUseAsk[i] && GetTickCount() - s_dwUseAsk[i] > 500)
		{
			s_dwUseAsk[i] = 0;
			char szAsk[80];
			_snprintf(szAsk, sizeof(szAsk), "if (Coop_UseAnswer) then Coop_UseAnswer(%d); end", i + 1);
			RunScript(szAsk);
		}
		p.szNearLabel = "";
		if (pPlayer->IsAlive() && !p.bDowned && p.idRide)
			p.szNearLabel = ReviveTargetNear(i) ? "" : "Press USE to get out";   // (USE revives then)
		else if (pPlayer->IsAlive() && !p.bDowned)
		{
			UseNearby(pPlayer, false, &p.szNearLabel);
			if (p.szNearLabel.empty())
				UseTriggers(i, pPlayer, false, &p.szNearLabel);
		}

		// Aim: zoom this player's own view and steady their aim.
		if (!pPlayer->IsAlive() || p.bDowned || pPlayer->m_pVehicle || p.idRide)
			p.bAiming = false;
		UpdateGadgets(i, pPlayer, fFrameTime);
		ScopeMoves(i, pPlayer);
		const bool bScope = p.bAiming && !p.bBinoc && HasScope(pPlayer);
		float fTarget = p.bAiming && (bScope ? IsScoped(i, pPlayer) : !pPlayer->m_stats.reloading) ? GetAimZoom(pPlayer) : 1.0f;
		if (p.bBinoc)
			fTarget = p.bAiming ? 8.0f : 4.0f;   // binoculars: 4x, 8x with LT held
		float fStep = fFrameTime * 8.0f;
		p.fZoom += (fTarget - p.fZoom) * (fStep > 1.0f ? 1.0f : fStep);
		if (fabsf(p.fZoom - fTarget) < 0.01f)
			p.fZoom = fTarget;
		AimState(i, pPlayer, bScope);

		if (bHud)
		{
			const char *sz = 0;
			if (soHud->GetValue("label", sz) && sz && sz[0])
			{
				p.szSwapLabel = sz;
				p.fSwapLabelUntil = Now() + 0.5f;
			}
			if (szSavedLabel.empty())
				soHud->SetToNull("label");
			else
				soHud->SetValue("label", szSavedLabel.c_str());
		}
		// Areas (use buttons, elevators, triggers) only follow the local player in
		// the game, so they are checked for this player here too.
		pPlayer->m_AreaUser.SetEntity(pPlayer->GetEntity());
		m_pGame->m_XAreaMgr.UpdatePlayer(pPlayer->m_AreaUser);
		SetActiveLocalPlayer(GetP1Id());
	}

	// (the vehicle has moved since: player 1 sits where it is now, and sees it from there)
	if (m_players[0].idRide)
	{
		CPlayer *pP1 = GetPlayer(GetP1Id());
		if (pP1)
			UpdateRide(0, pP1);
		CoopNetP1Camera();
	}
	UpdateRevive(fFrameTime);
	RumbleWhenHurt();
	UpdateSkins();
	UpdateNames();
}

void CCoopManager::RumbleWhenHurt()
{
	// Rumble when hurt (UpdateRumble ends it).
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		if (!p.bActive || p.nPad < 0)
			continue;
		CPlayer *pPlayer = GetPlayer(i == 0 ? GetP1Id() : p.id);
		static int s_lastHealth[COOP_MAX_PLAYERS] = { 0, 0, 0, 0 };
		int nHealth = pPlayer ? pPlayer->m_stats.health : 0;
		if (pPlayer && nHealth < s_lastHealth[i] && coop_rumble[CfgSlot(i)]->GetIVal())
		{
			float fHit = (s_lastHealth[i] - nHealth) / 40.0f;
			m_input.SetRumble(p.nPad, fHit, fHit * 0.6f);
			m_nRumblePad[i] = p.nPad;
			m_fRumbleEnd[i] = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime() + 0.25f;   // (UpdateRumble)
		}
		s_lastHealth[i] = nHealth;
	}
}

//////////////////////////////////////////////////////////////////////
// Downed / revive.
// CScriptObjectPlayer::StartDie asks OnLocalPlayerDamaged first: a local
// player who would die goes down instead, while a teammate is still up.
//////////////////////////////////////////////////////////////////////
bool CCoopManager::OnLocalPlayerDamaged(CPlayer *pPlayer, int &nNewHealth)
{
	if (m_bGuest || !IsCoopOn() || !coop_revive->GetIVal() || GetPlayerCount() < 2)
		return false;
	int nSlot = GetSlotOfEntity(pPlayer->GetEntity()->GetId());
	if (nSlot < 0)
		return false;
	SCoopPlayer &p = m_players[nSlot];
	if (p.bDowned)
		return false;   // bled out: die for real

	// Is anyone else still up?
	bool bTeammateUp = false;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (i == nSlot || !m_players[i].bActive || m_players[i].bDowned)
			continue;
		CPlayer *pOther = GetPlayer(i == 0 ? GetP1Id() : m_players[i].id);
		if (pOther && pOther->IsAlive())
			bTeammateUp = true;
	}
	if (!bTeammateUp)
		return false;

	// Reached through the game's dead state (the damage hook missed it): the
	// revive puts the state, body and weapon back.
	CryLogAlways("[Coop] P%d down (through the dead state)", nSlot + 1);
	GoDown(nSlot, pPlayer, true);
	nNewHealth = 1;
	return true;
}

// Down: lying on the ground with 1 health, no moving, shooting or using, until a
// teammate holds USE next to them or the bleed-out time runs out.
void CCoopManager::GoDown(int nSlot, CPlayer *pPlayer, bool bBodyDone)
{
	SCoopPlayer &p = m_players[nSlot];
	if (p.idRide)
		EndRide(nSlot, pPlayer, "went down");
	LeaveMountedGun(nSlot, pPlayer, "went down");
	p.bDowned = true;
	p.bBledOut = p.bWaitsBack = false;
	p.vDownPos = pPlayer->GetEntity()->GetPos();
	p.fDownedTime = Now();
	p.fReviveProgress = 0;
	p.nReviver = p.nHelperNear = -1;
	p.bAiming = false;
	p.bSprint = false;
	p.fZoom = 1.0f;
	if (p.bBinoc || p.bHeat)
		CoopTrack("P%d went down: binoculars and heat goggles off", nSlot + 1);
	p.bBinoc = p.bHeat = false;
	if (nSlot == 0)
		DropViewLayers(pPlayer);
	if (pPlayer->GetSelectedWeaponId() >= 0)
		p.nLastWeapon = pPlayer->GetSelectedWeaponId();
	// in a vehicle the selected weapon is none or the vehicle's gun: the one
	// they last held on foot comes back on the revive (b134: weapon -1)
	if (pPlayer->m_pVehicle || p.idRide)
		p.nLastWeapon = p.nFootWeapon >= 0 ? p.nFootWeapon : p.nLastWeapon;
	pPlayer->m_stats.health = 1;
	pPlayer->m_stats.aiming = false;
	p.bSlideStopped = false;
	p.bFalls = p.bFarOff = false;
	p.fBodyAt = Now();
	p.nBodyFixes = 0;
	bool bLeft = false;
	// Down in a game seat (driver, gunner, passenger): out of the vehicle first,
	// beside it, then down as anywhere else (player 1 stayed at the wheel, b133).
	if (pPlayer->m_pVehicle && pPlayer->m_pVehicle->GetEntity())
	{
		IEntity *pVeh = pPlayer->m_pVehicle->GetEntity();
		char szLeave[96];
		_snprintf(szLeave, sizeof(szLeave), "if (Coop_LeaveVehicle) then Coop_LeaveVehicle(%d); end", (int)pPlayer->GetEntity()->GetId());
		RunScript(szLeave);
		Vec3 vOut;
		if (!pPlayer->m_pVehicle && (FindFreeSpot(pVeh, pPlayer->GetEntity(), 90.0f, 2.2f, vOut) >= 0 || FindFreeSpot(pVeh, pPlayer->GetEntity(), -90.0f, 2.2f, vOut) >= 0))
			pPlayer->GetEntity()->SetPos(vOut);
		p.vDownPos = pPlayer->GetEntity()->GetPos();
		bLeft = !pPlayer->m_pVehicle;
		CoopTrack("P%d went down in %s: %s", nSlot + 1, pVeh->GetName(), pPlayer->m_pVehicle ? "could not get out (stays seated)" : "out of the vehicle, beside it");
	}
	// Off a boat: they lie at the surface, not on the sea floor or in the air.
	float fSurface = 0, fHitZ = p.vDownPos.z;
	if (!pPlayer->m_pVehicle && OverWater(p.vDownPos, pPlayer->GetEntity(), fSurface))
	{
		if (p.vDownPos.z > fSurface - 0.4f)
			p.vDownPos.z = fSurface - 0.4f;
		// (a swimmer stays where they are: the floor below is the sea bed)
	}
	else if (!pPlayer->m_pVehicle)
	{
		// Hit in a jump or a fall: the place is the floor (or the sea) below, not a point in the air.
		float fZ = 0, fLow = 0;
		bool bFloor = FloorUnder(p.vDownPos + Vec3(0, 0, 0.5f), 250.0f, pPlayer->GetEntity(), fZ);
		// (off a glider or a car in the air: the first thing below is that vehicle, Pier b277)
		if (bLeft && FloorUnder(p.vDownPos + Vec3(0, 0, 0.5f), 400.0f, pPlayer->GetEntity(), fLow, true) && fLow < p.vDownPos.z - 2.5f)
		{
			bFloor = true;
			fZ = fLow;
		}
		if (bFloor && fZ < p.vDownPos.z - 0.2f)
		{
			Vec3 vW = p.vDownPos;
			I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
			fSurface = p3D ? p3D->GetWaterLevel(&vW) : -1000.0f;
			float fTo = fZ + 0.05f;
			if (fZ < fSurface - 1.0f && p.vDownPos.z > fSurface - 0.4f)
				fTo = fSurface - 0.4f;
			if (fTo < p.vDownPos.z - 1.0f)
				CoopTrack("P%d hit in the air, %s %.1f m below", nSlot + 1, fTo > fZ + 0.1f ? "water" : "floor", p.vDownPos.z - fTo);
			p.vDownPos.z = fTo;
		}
	}
	p.bRagdoll = bBodyDone || (coop_down_ragdoll->GetIVal() != 0 && !pPlayer->m_pVehicle);
	p.bFalls = p.bRagdoll && fHitZ - p.vDownPos.z > 4.0f;   // (a long fall drifts: SettleFallen)
	// Weapon away (the body drops it from its hands).
	if (pPlayer->GetSelectedWeaponId() >= 0 && !pPlayer->m_pVehicle)
		pPlayer->SelectWeapon(-1, false);
	if (p.bRagdoll && !bBodyDone)
	{
		MakeLimp(pPlayer->GetEntity(), false);
	}
	else if (!p.bRagdoll)
		pPlayer->GoProne();
	CountStat(nSlot, "down");
	_snprintf(m_szNotice, sizeof(m_szNotice), "%s is down! Hold USE next to them to revive", PlayerName(nSlot).c_str());
	m_fNoticeTime = Now(); m_nNoticeSlot = -1;
	CryLogAlways("[Coop] P%d down at %.1f %.1f %.1f, weapon %d, %s", nSlot + 1, p.vDownPos.x, p.vDownPos.y, p.vDownPos.z, p.nLastWeapon,
		p.bRagdoll ? "limp body" : "prone");
	CoopTrack("P%d DOWN at %.1f %.1f %.1f, weapon %d, %s, in vehicle %d", nSlot + 1, p.vDownPos.x, p.vDownPos.y, p.vDownPos.z, p.nLastWeapon,
		p.bRagdoll ? "limp body" : "prone", pPlayer->m_pVehicle ? 1 : 0);
}

// Off a mounted gun. The gun lets go of a dead gunner only (a downed player has 1
// health) and puts its gunner back behind it every frame, so going down there and
// every teleport from there ended in a fight between the two.
void CCoopManager::LeaveMountedGun(int nSlot, CPlayer *pPlayer, const char *szWhy)
{
	LeaveLadder(nSlot, pPlayer, szWhy);
	if (nSlot < 0 || !pPlayer || !pPlayer->m_pMountedWeapon || pPlayer->m_pVehicle)
		return;   // (a vehicle's gunner leaves with Coop_LeaveVehicle)
	char szCode[96];
	_snprintf(szCode, sizeof(szCode), "if (Coop_LeaveGun) then Coop_LeaveGun(%d); end", (int)pPlayer->GetEntity()->GetId());
	RunScript(szCode);
	CoopTrack("P%d off the mounted gun (%s): %s, weapon %d", nSlot + 1, szWhy, pPlayer->m_pMountedWeapon ? "still held" : "ok", pPlayer->GetSelectedWeaponId());
}

float CCoopManager::SteerAmount(int nEntity)
{
	int nSlot = nEntity > 0 ? GetSlotOfEntity((EntityId)nEntity) : -1;
	if (nSlot < 0 || !coop_pad_steer || !coop_pad_steer->GetIVal())
		return 1.0f;
	const float fAgo = CoopSeconds() - m_players[nSlot].fSteerAt;
	return m_players[nSlot].fSteerAt > 0 && fAgo >= 0 && fAgo < 0.2f ? m_players[nSlot].fSteer : 1.0f;
}

// Who jumps off a ladder is not taken by it again at once (Coop_MakeLadderEnter in CoopLevel.lua).
// By the command, so the host and the joined PC do the same, with the keyboard too.
void CCoopManager::LadderMove(CPlayer *pPlayer, bool bJump, bool bForward)
{
	int nSlot = pPlayer && pPlayer->GetEntity() && IsCoopSession() ? GetSlotOfEntity(pPlayer->GetEntity()->GetId()) : -1;
	if (nSlot < 0)
		return;
	SCoopPlayer &p = m_players[nSlot];
	float fNow = CoopSeconds();
	char szCode[96];
	if (bJump && pPlayer->m_stats.onLadder)
	{
		if (p.fLadderJump > 0 && fNow - p.fLadderJump < 0.1f)
			return;
		p.fLadderJump = fNow;
		_snprintf(szCode, sizeof(szCode), "if (Coop_LadderJump) then Coop_LadderJump(%d); end", (int)pPlayer->GetEntity()->GetId());
		RunScript(szCode);
	}
	else if (p.fLadderJump > 0 && bForward && !pPlayer->m_stats.onLadder && fNow - p.fLadderJump > 1.0f)
	{
		p.fLadderJump = 0;
		_snprintf(szCode, sizeof(szCode), "if (Coop_LadderAgain) then Coop_LadderAgain(%d); end", (int)pPlayer->GetEntity()->GetId());
		RunScript(szCode);
	}
}

// The game's own push did not get them away in half a second (run 536: player 1, at some 400 pictures
// a second; player 2, moved in larger steps, came off): let go for them, a step back from the ladder.
void CCoopManager::PushOffLadder(int nSlot, CPlayer *pPlayer)
{
	IEntity *pEnt = pPlayer->GetEntity();
	SCoopPlayer &p = m_players[nSlot];
	Vec3 v = pEnt->GetPos(), vBack = v - pPlayer->m_vLadderPosition;
	float fWent = (v - p.vLadderOff).Length();
	vBack.z = 0;
	if (vBack.Length() < 0.05f || vBack.Length() > 3.0f)
	{
		float fYaw = DEG2RAD(pEnt->GetAngles().z);
		vBack = Vec3(-sinf(fYaw), cosf(fYaw), 0);      // (the way the game pushes)
	}
	vBack.Normalize();
	p.fLadderOff = 0;
	LeaveLadder(nSlot, pPlayer, "jumped, still on it");
	float fStep = 0;
	for (float f = 0.4f; f > 0.05f && fStep == 0; f -= 0.1f)
		if (pPlayer->CanStand(v + vBack * f))
			fStep = f;
	if (fStep > 0)
		pEnt->SetPos(v + vBack * fStep);
	if (pEnt->GetPhysics())
	{
		pe_action_set_velocity sv;
		sv.v = vectorf(vBack.x, vBack.y, 0);
		pEnt->GetPhysics()->Action(&sv);
	}
	CoopTrack("P%d jump on a ladder: the game moved them %.2f m in half a second, put %.1f m back from it", nSlot + 1, fWent, fStep);
}

// Off a ladder. The game notices it only when the body leaves the ladder's box, and then puts
// the weapon back into their hands: into those of a downed player too, and whoever was moved
// away kept climbing (no weight, no weapon) until then.
void CCoopManager::LeaveLadder(int nSlot, CPlayer *pPlayer, const char *szWhy)
{
	if (nSlot < 0 || !pPlayer || !pPlayer->GetEntity() || !pPlayer->m_stats.onLadder)
		return;
	char szCode[96];
	_snprintf(szCode, sizeof(szCode), "if (Coop_LeaveLadder) then Coop_LeaveLadder(%d); end", (int)pPlayer->GetEntity()->GetId());
	RunScript(szCode);
	bool bStill = pPlayer->m_stats.onLadder;
	pPlayer->m_stats.onLadder = false;
	SCoopPlayer &p = m_players[nSlot];
	if (pPlayer->GetSelectedWeaponId() < 0 && p.nFootWeapon >= 0 && !p.bDowned)
		pPlayer->SelectWeapon(p.nFootWeapon, false);
	if (nSlot > 0 && !p.bDowned && pPlayer->GetSelectedWeaponId() >= 0)
	{
		p.nLastWeapon = pPlayer->GetSelectedWeaponId();
		p.fWeaponRefreshAt = Now();   // in their own turn, as them
	}
	CoopTrack("P%d off the ladder (%s)%s, weapon %d", nSlot + 1, szWhy, bStill ? " (the ladder did not know them)" : "", pPlayer->GetSelectedWeaponId());
}

// A limp body stands up at this place, with the living physics, stance sizes and animations of a new player.
void CCoopManager::MakeLiving(IEntity *pEnt, const Vec3 &vPos)
{
	Vec3 vAng = pEnt->GetAngles();
	pEnt->SetPos(vPos);
	pEnt->SetAngles(Vec3(0, 0, vAng.z));
	char szBody[1024];
	_snprintf(szBody, sizeof(szBody),
		"local e = System:GetEntity(%d);"
		"if (e and e.PhysParams) then "
		" local m = Game:GetMaterialIDByName(\"mat_flesh\");"
		" e:CreateLivingEntity(e.PhysParams, m);"
		" if (e.BulletImpactParams) then "
		"  e:PhysicalizeCharacter(e.PhysParams.mass, m, e.BulletImpactParams.stiffness_scale, 0);"
		"  e:SetCharacterPhysicParams(0, \"\", PHYSICPARAM_SIMULATION, e.BulletImpactParams);"
		" end;"
		" if (e.PlayerDimNormal) then e.cnt:SetDimNormal(e.PlayerDimNormal); end;"
		" if (e.PlayerDimCrouch) then e.cnt:SetDimCrouch(e.PlayerDimCrouch); end;"
		" if (e.PlayerDimProne) then e.cnt:SetDimProne(e.PlayerDimProne); end;"
		" if (e.DynProp) then e.cnt:SetDynamicsProperties(e.DynProp); end;"
		" e.isPhysicalized = 1;"
		" e:EnablePhysics(1); e:DrawCharacter(0, 1);"
		"end;", (int)pEnt->GetId());
	RunScript(szBody);
	// The limp body (KillCharacter) blocks new animations and holds the
	// closed-eyes face for good, with every face morph frozen: undo that,
	// so the face, eyes and animations are a living player's again.
	ICryCharInstance *pChar = pEnt->GetCharInterface() ? pEnt->GetCharInterface()->GetCharacter(0) : 0;
	if (pChar)
	{
		pChar->EnableStartAnimation(true);
		pChar->StopAllMorphs();
	}
	pEnt->ResetAnimations(0);
}

// Back up: everything a living player has, as before going down.
void CCoopManager::ReviveSlot(int nSlot, CPlayer *pPlayer, const char *szHow)
{
	SCoopPlayer &p = m_players[nSlot];
	p.bDowned = false; p.bBledOut = false;
	p.fReviveProgress = 0;
	p.fDownedTime = 0;
	int nBy = p.nReviver;
	p.nReviver = p.nHelperNear = -1;
	p.cmd.Reset();
	LeaveLadder(nSlot, pPlayer, "revived");   // (a limp body can touch a ladder)
	int nMax = pPlayer->m_stats.maxHealth > 0 ? pPlayer->m_stats.maxHealth : 255;
	pPlayer->m_stats.health = max(1, (int)(nMax * kReviveHealthPart));

	// If the game's dead state ran (body limp, weapon put away, screen fading),
	// back to the alive state. Nothing happens for a player still alive there.
	IEntity *pEnt = pPlayer->GetEntity();
	bool bWasRagdoll = p.bRagdoll;
	p.bRagdoll = false;
	if (bWasRagdoll)
	{
		// Stand up there, with the living physics, stance sizes and animations of a new player.
		Vec3 vPos = ReviveSpot(nSlot, pEnt, nBy);
		p.bFalls = p.bFarOff = false;
		if (nSlot == 0 && (vPos - pEnt->GetPos()).Length() > 8.0f)
			m_nP1PosLevel = -1;   // the revive put them there, not the level: the team stays
		// In deep water: up at the surface, head out.
		float fSurface = 0;
		if (OverWater(vPos, pEnt, fSurface) && vPos.z < fSurface - 1.3f)
			vPos.z = fSurface - 1.3f;
		MakeLiving(pEnt, vPos);
	}
	char szCode[1024];
	_snprintf(szCode, sizeof(szCode),
		"local e = System:GetEntity(%d);"
		"if (e) then "
		" e.isDedbody = nil;"
		" if (e.GetState and e:GetState() ~= \"Alive\") then "
		"  e:GotoState(\"Alive\");"
		"  e:EnablePhysics(1); e:DrawCharacter(0, 1);"
		"  if (e.cnt) then e.cnt.alive = 1; end;"
		"  if (e == _localplayer) then System:SetScreenFx(\"ScreenFade\", 0); Input:SetActionMap(\"default\"); end;"
		"  setglobal(\"g_CoopStateFixed\", 1);"
		" end;"
		" if (e.DoRandomExpressions) then e:DoRandomExpressions(\"Scripts/Expressions/DefaultRandomExpressions.lua\", 0); end;"
		"end;", (int)pEnt->GetId());
	m_pGame->GetSystem()->GetIScriptSystem()->SetGlobalValue("g_CoopStateFixed", 0);
	RunScript(szCode);
	int nFixed = 0;
	CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopStateFixed", nFixed);
	pPlayer->m_stats.health = max(1, (int)(nMax * kReviveHealthPart));

	bool bStood = pPlayer->CoopForceStand();
	p.fStandUntil = bStood ? 0 : Now() + 10.0f;
	if (nSlot == 0 && pPlayer->GetSelectedWeaponId() < 0 && p.nLastWeapon >= 0)
		pPlayer->SelectWeapon(p.nLastWeapon);
	else if (nSlot > 0)
		p.fWeaponRefreshAt = Now();   // in their own turn, as them
	p.fWeaponCheckAt = Now() + 0.6f;
	p.nWeaponTries = 0;
	p.fProtectUntil = coop_revive_protect->GetFVal() > 0 ? Now() + coop_revive_protect->GetFVal() : 0;
	CryLogAlways("[Coop] P%d back up (%s): health %d, weapon %d, dead state %s, body %s, %s", nSlot + 1, szHow,
		pPlayer->m_stats.health, pPlayer->GetSelectedWeaponId(), nFixed ? "undone" : "not used",
		bWasRagdoll ? "living again" : "was prone", bStood ? "standing" : "standing up soon");
	CoopTrack("P%d BACK UP (%s): health %d, weapon %d, dead state %s, body %s, %s, eyes: living expressions", nSlot + 1, szHow,
		pPlayer->m_stats.health, pPlayer->GetSelectedWeaponId(), nFixed ? "undone" : "not used",
		bWasRagdoll ? "living again" : "was prone", bStood ? "standing" : "standing up soon");
	_snprintf(m_szNotice, sizeof(m_szNotice), "%s is back up", PlayerName(nSlot).c_str());
	m_fNoticeTime = Now(); m_nNoticeSlot = -1;
}

// An enemy shooting at one of players 2-4: the AI aims at the player's AI
// object. Its own aim error is kept; only the difference between that object's
// place and the player's body is corrected, so players 2-4 are hit as player 1 is.
void CCoopManager::CorrectAIFire(IEntity *pShooter, Vec3 &vFireDir)
{
	if (!IsCoopOn() || !pShooter || GetPlayerCount() < 2)
		return;
	IAIObject *pAI = pShooter->GetAI();
	IPipeUser *pPipe = 0;
	if (!pAI || !pAI->CanBeConvertedTo(AIOBJECT_PIPEUSER, (void **)&pPipe) || !pPipe)
		return;
	IAIObject *pTarget = pPipe->GetAttentionTarget();
	if (!pTarget || pTarget->GetType() != AIOBJECT_PLAYER)
		return;
	IEntity *pTargetEnt = (IEntity *)pTarget->GetAssociation();
	if (!pTargetEnt)
		return;
	int nSlot = GetSlotOfEntity(pTargetEnt->GetId());
	if (nSlot <= 0)
		return;
	CPlayer *pTP = GetPlayer(pTargetEnt->GetId());
	if (!pTP || !pTP->IsAlive() || m_players[nSlot].bDowned)
		return;
	Vec3 vFrom = pAI->GetPos();
	Vec3 vAIPos = pTarget->GetPos();
	// The body: a little under the eyes (chest), by stance.
	float fChest = pTP->m_stats.prone ? 0.25f : (pTP->m_stats.crouch ? 0.75f : 1.25f);
	Vec3 vBody = pTargetEnt->GetPos() + Vec3(0, 0, fChest);
	Vec3 vOff = vBody - vAIPos;
	float fLen = vFireDir.Length();
	float fDist = (vAIPos - vFrom).Length();
	if (fLen < 0.0001f || fDist < 0.5f || vOff.Length() < 0.2f)
		return;
	Vec3 vNew = (vFireDir / fLen) * fDist + vOff;
	float fNew = vNew.Length();
	if (fNew < 0.0001f)
		return;
	vFireDir = vNew * (fLen / fNew);
	static int s_nLogged = 0;
	if (s_nLogged < 6)
	{
		s_nLogged++;
		CryLogAlways("[Coop] enemy %s shoots at P%d: aim moved %.2f m to the body", pShooter->GetName(), nSlot + 1, vOff.Length());
	}
}

bool CCoopManager::IsNextToDowned(int nSlot) const
{
	for (int j = 0; j < COOP_MAX_PLAYERS; j++)
		if (j != nSlot && m_players[j].bActive && m_players[j].bDowned && (m_players[j].nReviver == nSlot || m_nReviveTarget[nSlot] == j))
			return true;
	return false;
}

bool CCoopManager::IsPlayerDowned(EntityId id) const
{
	if (!IsCoopOn())
		return false;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive && m_players[i].bDowned && (i == 0 ? GetP1Id() : m_players[i].id) == id)
			return true;
	return false;
}

//////////////////////////////////////////////////////////////////////
// The game kills a player in GameRules:ApplyDamage (health below 1: dead
// state, weapon put away, body limp, death fade). Players who can go down are
// kept out of it: the hook stops the switch to the dead state for them and
// tells us, and they go down instead, so a revive has nothing to undo.
//////////////////////////////////////////////////////////////////////
static const char *s_szDamageHook =
	"if (not Coop_ApplyDamage) then "
	"function Coop_FakeGotoState(t, s)"
	" if (s == \"Dead\") then Coop_WentDead = 1; else Coop_RealGotoState(t, s); end;"
	"end;"
	"function Coop_ApplyDamage(self, target, damage, dtype)"
	" local slot = nil;"
	" if (g_CoopDownable and target and target.id) then slot = g_CoopDownable[target.id]; end;"
	" if (not slot) then return Coop_OrigApplyDamage(self, target, damage, dtype); end;"
	" if (slot == 0) then return; end;"
	// (minus their number: just revived, nothing hurts them for a moment, only a self-test's hit)
	" if (slot < 0) then if (g_CoopTestHit ~= 1) then return; end; slot = 0 - slot; end;"
	" if (g_CoopGod == 1 and damage and damage < 999) then return; end;"
	" local td = self.TimeDied; local dp = self.player_death_pos;"
	" Coop_RealGotoState = target.GotoState; Coop_WentDead = nil;"
	" target.GotoState = Coop_FakeGotoState;"
	" local r = Coop_OrigApplyDamage(self, target, damage, dtype);"
	" target.GotoState = Coop_RealGotoState;"
	" if (Coop_WentDead) then"
	"  self.TimeDied = td; self.player_death_pos = dp;"
	"  if (target.cnt) then target.cnt.health = 1; end;"
	"  setglobal(\"g_CoopWentDown\"..slot, 1);"
	" end;"
	" return r;"
	"end;"
	"end;"
	"if (GameRules and GameRules.ApplyDamage and GameRules.ApplyDamage ~= Coop_ApplyDamage) then"
	" Coop_OrigApplyDamage = GameRules.ApplyDamage; GameRules.ApplyDamage = Coop_ApplyDamage;"
	" g_CoopHookNew = 1;"
	"end;"
	// Damage to co-op players: written to the tracker, and an enemy bullet that
	// the game's damage rules turned into nothing for players 2-4 (no health or
	// armor taken) still hurts them, as it would player 1 (coop_hit_fix).
	"if (not Coop_OnDamage) then "
	// (online: the hit is told to the players on other PCs, CoopNetPlayers.lua)
	"function Coop_OnDamage(self, hit)"
	" if (g_CoopNetRole == 1 and Coop_NP_Hit) then return Coop_NP_Hit(self, hit); end;"
	" return Coop_OnDamageIn(self, hit);"
	"end;"
	"function Coop_OnDamageIn(self, hit)"
	" local t = nil; if (hit) then t = hit.target; end;"
	" local slot = nil;"
	" if (t and t.id and g_CoopSlots) then slot = g_CoopSlots[t.id]; end;"
	" if (not slot or not t.cnt) then"
	"  local fr = nil; if (t and t.cnt and Coop_IsFriendlyNpc) then fr = Coop_IsFriendlyNpc(t); end;"
	// God mode covers Valerie: with the cheats on nobody could see why the
	// mission stops working once she is dead.
	"  if (fr and g_CoopGod == 1 and g_CoopSlots and hit and not g_CoopTestKill and t.GetName and t:GetName() == \"Valerie\") then return; end;"
	// Tester damage multiplier (coop_test_damage): co-op players' hits on others
	"  if (not fr and g_CoopDmgMul and g_CoopDmgMul ~= 1 and hit and hit.damage and hit.shooter and hit.shooter.id and g_CoopSlots and g_CoopSlots[hit.shooter.id]) then"
	"   hit.damage = hit.damage * g_CoopDmgMul;"
	"  end;"
	"  if (t and t.cnt and Coop_LogHit) then"
	"   local eh0 = t.cnt.health; local er = Coop_OrigOnDamage(self, hit);"
	"   Coop_LogHit(t, hit, eh0); return er;"
	"  end;"
	"  return Coop_OrigOnDamage(self, hit);"
	" end;"
	" local sh = hit.shooter; local shn = \"?\"; local ai = \"\";"
	" if (sh and sh.GetName) then shn = sh:GetName(); end;"
	" if (sh == t and hit.drowning) then shn = \"drowning\"; elseif (sh == t and hit.falling) then shn = \"a fall\"; end;"
	" if (sh and sh.ai) then ai = \" (enemy)\"; end;"
	" local shslot = nil; if (sh and sh.id and g_CoopSlots) then shslot = g_CoopSlots[sh.id]; end;"
	// Tester god mode (coop_god 1): no damage, except a level's mission-failed
	// kill (1000 from the player themselves).
	" if (g_CoopGod == 1 and sh ~= t) then"
	"  if (Game.CoopTrack) then Game:CoopTrack(\"P\"..slot..\" damage from \"..shn..ai..\": \"..tostring(hit.damage)..\" (type \"..tostring(hit.damage_type)..\") not taken, coop_god 1\"); end;"
	"  return;"
	" end;"
	// Friendly fire: another co-op player's bullets and grenades do not hurt
	// teammates unless coop_friendly_fire is on. A vehicle blowing up is not
	// stopped (its owner is the vehicle, or its driver with the vehicle as weapon).
	" if (shslot and shslot ~= slot and g_CoopFriendlyFire ~= 1 and not (sh.driverT) and not (hit.weapon and hit.weapon.driverT)) then"
	"  if (Game.CoopTrack) then Game:CoopTrack(\"P\"..slot..\" damage from \"..shn..\" (player \"..shslot..\"): \"..tostring(hit.damage)..\" not taken, friendly fire is off (coop_friendly_fire 0)\"); end;"
	"  return;"
	" end;"
	// A level script killing the player outright (a mission failed: Swamp,
	// Val died) hits them with 1000 from themselves and no damage type. In single
	// player that death reloads the checkpoint; in co-op it must not turn into a
	// revivable down that leaves the mission broken.
	" if (sh == t and (not hit.explosion) and hit.damage and hit.damage >= 999 and hit.damage_type == nil) then"
	"  if (Coop_NearbyNames) then Coop_NearbyNames(t, 25, \"P\"..slot..\" level kill: things within 25 m: \"); end;"
	"  if (g_CoopGod == 1) then"
	"   if (Game.CoopTrack) then Game:CoopTrack(\"P\"..slot..\" killed by the level (\"..tostring(hit.damage)..\" from themselves, no type): mission fail IGNORED, coop_god 1\"); end;"
	"   return;"
	"  end;"
	"  g_CoopScriptedKill = slot;"
	"  if (Game.CoopTrack) then Game:CoopTrack(\"P\"..slot..\" killed by the level (\"..tostring(hit.damage)..\" from themselves, no type): mission failed\"); end;"
	" end;"
	" local h0 = t.cnt.health; local a0 = t.cnt.armor;"
	" local r = Coop_OrigOnDamage(self, hit);"
	" local h1 = t.cnt.health; local a1 = t.cnt.armor;"
	" if (shslot) then ai = \" (player \"..shslot..\")\"; end;"
	" local mat = \"none\"; if (hit.target_material) then mat = tostring(hit.target_material.type); end;"
	" local why = \"\";"
	" if (h1 == h0 and a1 == a0 and hit.damage and hit.damage > 0) then"
	"  if (hit.explosion) then local e = 0; if (t.IsAffectedByExplosion) then e = t:IsAffectedByExplosion(); end;"
	"   if (e <= 0) then why = \" - not taken: the blast did not reach the body (shielded)\"; else why = \" - not taken\"; end;"
	"  elseif (not hit.target_material and hit.landed ~= 1) then why = \" - not taken: the hit has no body part\";"
	"  else why = \" - not taken\"; end;"
	" end;"
	" if (hit.explosion) then mat = mat..\", explosion\"; end;"
	" if (Game.CoopTrack) then Game:CoopTrack(\"P\"..slot..\" damage from \"..shn..ai..\": \"..tostring(hit.damage)..\", type \"..tostring(hit.damage_type)..\", body part \"..mat..\", health \"..tostring(h0)..\" -> \"..tostring(h1)..\", armor \"..tostring(a0)..\" -> \"..tostring(a1)..why); end;"
	" if (g_CoopHitFix == 1 and slot > 1 and sh and sh.ai and hit.damage and hit.damage > 0 and h0 and h0 > 0 and h1 == h0 and a1 == a0"
	"     and (not hit.explosion) and (not hit.target_material) and g_CoopDownable and (g_CoopDownable[t.id] or 1) > 0) then"
	"  local f = 1;"
	"  if (GameRules.ai_to_player_damage and GameRules.ai_to_player_damage[3]) then f = GameRules.ai_to_player_damage[3]; end;"
	"  GameRules:ApplyDamage(t, hit.damage * f, hit.damage_type);"
	"  if (Game.CoopTrack) then Game:CoopTrack(\"P\"..slot..\": the damage rules took nothing, applied \"..tostring(hit.damage * f)..\" -> health \"..tostring(t.cnt.health)); end;"
	" end;"
	" return r;"
	"end;"
	"end;"
	"if (GameRules and GameRules.OnDamage and GameRules.OnDamage ~= Coop_OnDamage) then"
	" Coop_OrigOnDamage = GameRules.OnDamage; GameRules.OnDamage = Coop_OnDamage;"
	" g_CoopHookNew = 1;"
	"end;";

void CCoopManager::UpdateDamageHook()
{
	if (m_bGuest)
		return;
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	if (!pSS)
		return;
	// Who can go down now: revive on, 2+ players, not down already, someone else up.
	string szList;
	if (IsCoopOn() && coop_revive->GetIVal() && GetPlayerCount() >= 2)
	{
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		{
			SCoopPlayer &p = m_players[i];
			CPlayer *pPlayer = p.bActive ? GetPlayer(i == 0 ? GetP1Id() : p.id) : 0;
			if (!pPlayer || !pPlayer->IsAlive())
				continue;
			if (p.fProtectUntil > 0 && Now() >= p.fProtectUntil)
			{
				p.fProtectUntil = 0;
				CoopTrack("P%d can be hurt again", i + 1);
			}
			// (away: their PC lost the connection or still loads the level)
			if (p.bDowned || m_bHiddenForCutscene || CoopNetAway(i) || CoopNetWaiting())
			{
				// In a cutscene: no damage, nobody can do anything about it.
				// Down: no more damage (the bleed-out time is the danger).
				char sz[32];
				_snprintf(sz, sizeof(sz), "[%d]=0,", (int)pPlayer->GetEntity()->GetId());
				szList += sz;
				continue;
			}
			bool bOtherUp = false;
			for (int j = 0; j < COOP_MAX_PLAYERS; j++)
			{
				CPlayer *pj = (j != i && m_players[j].bActive && !m_players[j].bDowned) ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
				if (pj && pj->IsAlive())
					bOtherUp = true;
			}
			// Just revived: a moment to get into cover (the enemy that shot them is often still there).
			if (!bOtherUp && p.fProtectUntil <= 0)
				continue;
			char sz[32];
			_snprintf(sz, sizeof(sz), "[%d]=%d,", (int)pPlayer->GetEntity()->GetId(), p.fProtectUntil > 0 ? -(i + 1) : i + 1);
			szList += sz;
		}
	}
	// Every player's slot (tracker and hit fix), and the hit fix switch.
	{
		string szSlots;
		for (int i = 0; i < COOP_MAX_PLAYERS && IsCoopOn(); i++)
		{
			CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
			if (!pi)
				continue;
			char sz[32];
			_snprintf(sz, sizeof(sz), "[%d]=%d,", (int)pi->GetEntity()->GetId(), i + 1);
			szSlots += sz;
		}
		szSlots += coop_hit_fix && coop_hit_fix->GetIVal() ? "}; g_CoopHitFix = 1;" : "}; g_CoopHitFix = 0;";
		szSlots += coop_friendly_fire && coop_friendly_fire->GetIVal() ? " g_CoopFriendlyFire = 1;" : " g_CoopFriendlyFire = 0;";
		bool bCheats = coop_test_cheats && coop_test_cheats->GetIVal();
		szSlots += (coop_share_ammo && coop_share_ammo->GetIVal()) ? " g_CoopShareAmmo = 1;" : " g_CoopShareAmmo = 0;";
		szSlots += (coop_share_health && coop_share_health->GetIVal()) ? " g_CoopShareHealth = 1;" : " g_CoopShareHealth = 0;";
		szSlots += (bCheats || (coop_god && coop_god->GetIVal())) ? " g_CoopGod = 1;" : " g_CoopGod = 0;";
		{
			char szT[64];
			float fMul = coop_test_damage ? coop_test_damage->GetFVal() : 1.0f;
			if (bCheats && fMul < 10.0f)
				fMul = 10.0f;
			_snprintf(szT, sizeof(szT), " g_CoopDmgMul = %.2f; g_CoopTestAmmo = %d;", fMul > 0.0f ? fMul : 1.0f,
				(bCheats || (coop_test_ammo && coop_test_ammo->GetIVal())) ? 1 : 0);
			szT[sizeof(szT) - 1] = 0;
			szSlots += szT;
		}
		szSlots += " g_CoopRideVehicles = {";
		for (int i = 1; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive && m_players[i].idRide)
			{
				char sz[24];
				_snprintf(sz, sizeof(sz), "[%d]=1,", (int)m_players[i].idRide);
				szSlots += sz;
			}
		szSlots += "};";
		static string s_szSlots;
		if (szSlots != s_szSlots)
		{
			s_szSlots = szSlots;
			string szCode = "g_CoopSlots = {" + szSlots;
			RunScript(szCode.c_str());
		}
	}
	if (szList != m_szDownable)
	{
		m_szDownable = szList;
		string szCode = "g_CoopDownable = {" + szList + "};";
		RunScript(szCode.c_str());
	}
	float fNow = Now();
	if (fNow >= m_fNextHookCheck || fNow < m_fNextHookCheck - 5.0f)
	{
		m_fNextHookCheck = fNow + 1.0f;
		pSS->SetGlobalValue("g_CoopHookNew", 0);
		RunScript(s_szDamageHook);
		int nNew = 0;
		if (CoopGetNumber(pSS, "g_CoopHookNew", nNew) && nNew)
			CryLogAlways("[Coop] damage hook installed (players go down instead of dying)");
	}
	// The level killed a player (mission failed): back to the checkpoint.
	{
		int nKill = 0;
		if (CoopGetNumber(pSS, "g_CoopScriptedKill", nKill) && nKill)
		{
			pSS->SetGlobalValue("g_CoopScriptedKill", 0);
			RestartAfterDeath(-2);
		}
	}
	// Players the hook kept out of the dead state.
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		char szVar[32];
		_snprintf(szVar, sizeof(szVar), "g_CoopWentDown%d", i + 1);
		int n = 0;
		if (!CoopGetNumber(pSS, szVar, n) || !n)
			continue;
		pSS->SetGlobalValue(szVar, 0);
		SCoopPlayer &p = m_players[i];
		CPlayer *pPlayer = p.bActive ? GetPlayer(i == 0 ? GetP1Id() : p.id) : 0;
		if (pPlayer && !p.bDowned)
			GoDown(i, pPlayer);
	}
}
// A free spot next to a teammate (behind, beside, in front), with nothing in
// between and ground under it: the player is put there. -1 = no room.
// A free place for a player near a teammate: in sight of them, on ground not
// far above or below them, not under water (unless they are in water too),
// with head room and room around the body. Tried first at the preferred
// direction (degrees from the teammate's facing) and distance, then all round,
// further out. Returns the number of the place tried, or -1.
int CCoopManager::FindFreeSpot(IEntity *pTarget, IEntity *pMe, float fPreferDeg, float fPreferDist, Vec3 &vOut)
{
	// Strict and clear of edges first; then strict (a narrow bridge, a small deck);
	// then looser (closer, less room, more height difference), for tight places
	// (a pipe, a carrier's deck); -1 only when all fail.
	for (int nPass = 0; nPass < 3; nPass++)
	{
		m_bSpotSafe = nPass == 0;
		int n = FindFreeSpotPass(pTarget, pMe, fPreferDeg, fPreferDist, nPass == 2, vOut);
		m_bSpotSafe = false;
		if (n >= 0)
			return n + (nPass == 2 ? 100 : 0);
	}
	return -1;
}

// Ground that holds somebody who is pushed or hit: not steep, and no drop of more than
// 2.5 m within 0.8 m (a wall or a rail in between is fine).
bool CCoopManager::SpotSafe(const Vec3 &vFeet, IEntity *pSkipA, IEntity *pSkipB)
{
	IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
	if (!pWorld)
		return true;
	const int kGround = ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid;
	IPhysicalEntity *pS1 = pSkipA ? pSkipA->GetPhysics() : 0, *pS2 = pSkipB ? pSkipB->GetPhysics() : 0;
	ray_hit hit;
	if (!pWorld->RayWorldIntersection(vectorf(vFeet + Vec3(0, 0, 0.5f)), vectorf(Vec3(0, 0, -1.5f)), kGround, rwi_stop_at_pierceable, &hit, 1, pS1, pS2))
		return false;
	if (hit.n.z < 0.75f * sqrtf(hit.n.x * hit.n.x + hit.n.y * hit.n.y + hit.n.z * hit.n.z))
		return false;
	for (int k = 0; k < 8; k++)
	{
		float a = (float)k * gf_PI * 0.25f;
		Vec3 vOut(0.8f * cry_cosf(a), 0.8f * cry_sinf(a), 0);
		if (pWorld->RayWorldIntersection(vectorf(vFeet + Vec3(0, 0, 0.6f)), vectorf(vOut), kGround, rwi_stop_at_pierceable, &hit, 1, pS1, pS2))
			continue;
		if (!pWorld->RayWorldIntersection(vectorf(vFeet + vOut + Vec3(0, 0, 0.6f)), vectorf(Vec3(0, 0, -3.1f)), kGround, rwi_stop_at_pierceable, &hit, 1, pS1, pS2))
			return false;
	}
	return true;
}

// Another player (also one without a physical body yet) or a living body at this place.
bool CCoopManager::PlaceTaken(const Vec3 &vFeet, IEntity *pMe, float fRadius)
{
	for (int j = 0; j < COOP_MAX_PLAYERS; j++)
	{
		IEntity *pj = m_players[j].bActive ? GetEntity(j == 0 ? GetP1Id() : m_players[j].id) : 0;
		if (!pj || pj == pMe)
			continue;
		Vec3 d = pj->GetPos() - vFeet;
		if (fabsf(d.z) < 1.8f && d.x * d.x + d.y * d.y < fRadius * fRadius)
			return true;
	}
	return LivingAt(vFeet, pMe, 0, fRadius) != 0;
}

int CCoopManager::FindFreeSpotPass(IEntity *pTarget, IEntity *pMe, float fPreferDeg, float fPreferDist, bool bLoose, Vec3 &vOut)
{
	IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	Vec3 vT = pTarget->GetPos();
	float fYaw = DEG2RAD(pTarget->GetAngles().z);
	IPhysicalEntity *pSkip1 = pTarget->GetPhysics(), *pSkip2 = pMe ? pMe->GetPhysics() : 0;
	const int kMask = ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid | ent_living;
	const int kGround = ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid;
	float fWaterT = p3D ? p3D->GetWaterLevel(&vT) : -1e6f;
	bool bTargetWet = vT.z < fWaterT - 0.5f;
	// Beside the teammate first (a line, nobody looking at a back), then
	// behind; in front of them (in their view) last.
	static const float kDirs[12] = { 90.0f, -90.0f, 112.5f, -112.5f, 135.0f, -135.0f, 157.5f, -157.5f, 180.0f, 45.0f, -45.0f, 0.0f };
	static const float kDists[3] = { 1.4f, 2.2f, 3.2f };
	static const float kDistsLoose[3] = { 0.9f, 1.4f, 2.2f };
	const float fRoom = bLoose ? 0.3f : 0.45f;       // room around the body
	const float fStep = bLoose ? 2.5f : 1.6f;        // ground up or down from the teammate
	const float fMargin = bLoose ? 0.1f : 0.5f;      // in sight, past the spot
	int nTry = 0;
	int nBest = -1;
	float fBestDepth = 0;
	Vec3 vBest(0, 0, 0);
	for (int r = -1; r < 3 * 12; r++, nTry++)
	{
		float fDeg = (r < 0) ? fPreferDeg : kDirs[r % 12];
		float fDist = (r < 0) ? fPreferDist : (bLoose ? kDistsLoose[r / 12] : kDists[r / 12]);
		if (m_bSpotOnlyPreferred && r >= 0)
			break;      // only the asked place
		if (m_bSpotNoFront && fabsf(fDeg) < 60.0f)
			continue;   // not in the teammate's view
		// A yaw of 0 looks along -y (ConvertToRadAngles: forward = sin(yaw),
		// -cos(yaw)), so a direction of 0 degrees, in front, is yaw - 90.
		float a = fYaw + DEG2RAD(fDeg) - gf_PI * 0.5f;
		Vec3 vOff(cry_cosf(a) * fDist, cry_sinf(a) * fDist, 0);
		Vec3 vFrom = vT + Vec3(0, 0, 1.0f);
		Vec3 vSpot = vFrom + vOff;
		if (!pWorld)
		{
			vOut = vT + vOff;
			return nTry;
		}
		ray_hit hit;
		Vec3 vDir = vOff.GetNormalized();
		if (pWorld->RayWorldIntersection(vectorf(vFrom), vectorf(vOff + vDir * fMargin), kMask, rwi_stop_at_pierceable, &hit, 1, pSkip1, pSkip2))
			continue;
		// ground below, not far from the teammate's height
		if (!pWorld->RayWorldIntersection(vectorf(vSpot), vectorf(Vec3(0, 0, -(fStep + 1.4f))), kGround, rwi_stop_at_pierceable, &hit, 1, pSkip1, pSkip2))
			continue;
		float fGround = hit.pt.z;
		if (fabsf(fGround - vT.z) > fStep)
			continue;
		Vec3 vFeet(vSpot.x, vSpot.y, fGround);
		// not under water
		if (!bTargetWet && p3D && fGround < p3D->GetWaterLevel(&vFeet) - 0.3f)
			continue;
		if (m_bSpotSafe && !SpotSafe(vFeet, pTarget, pMe))
			continue;
		// head room
		if (pWorld->RayWorldIntersection(vectorf(vFeet + Vec3(0, 0, 0.3f)), vectorf(Vec3(0, 0, bLoose ? 1.2f : 1.6f)), kMask, rwi_stop_at_pierceable, &hit, 1, pSkip1, pSkip2))
			continue;
		// room around the body at chest and knee height
		bool bRoom = true;
		for (int k = 0; k < 4 && bRoom; k++)
		{
			float b = k * gf_PI * 0.5f;
			Vec3 vSide(cry_cosf(b) * fRoom, cry_sinf(b) * fRoom, 0);
			for (int h = 0; h < 3 && bRoom; h++)
				if (pWorld->RayWorldIntersection(vectorf(vFeet + Vec3(0, 0, h == 2 ? 1.65f : (h ? 1.3f : 0.5f))), vectorf(vSide), kMask, rwi_stop_at_pierceable, &hit, 1, pSkip1, pSkip2))
					bRoom = false;
		}
		if (!bRoom)
			continue;
		// not where another player already stands (one spawned this same moment
		// has no body in the physics yet, so the rays above miss them)
		bool bTaken = false;
		for (int j = 0; j < COOP_MAX_PLAYERS && !bTaken; j++)
		{
			if (!m_players[j].bActive)
				continue;
			IEntity *pOther = GetEntity(j == 0 ? GetP1Id() : m_players[j].id);
			if (!pOther || pOther == pMe || pOther == pTarget)
				continue;
			Vec3 d = pOther->GetPos() - vFeet;
			if (fabsf(d.z) < 1.8f && d.x * d.x + d.y * d.y < 0.9f * 0.9f)
				bTaken = true;
		}
		if (bTaken)
			continue;
		// away from someone in the way (Val in Swamp)
		if (m_bSpotAvoid)
		{
			Vec3 d = m_vSpotAvoid - vFeet;
			if (fabsf(d.z) < 2.0f && d.x * d.x + d.y * d.y < 1.6f * 1.6f)
				continue;
		}
		// not inside someone or something else (an NPC, a vehicle, a crate:
		// the rays start inside them and miss them)
		if (BodyBlockedAt(vFeet, pTarget, pMe))
			continue;
		// a camera with a wall filling part of the view (they face the
		// teammate's way)
		if (InBadZone(vFeet) || EyeBlocked(vFeet, fYaw, pTarget, pMe, 0, 0, bLoose ? 0.6f : 1.0f))
			continue;
		// Last resort (bad places allowed): the least bad of them all.
		if (m_bIgnoreBadZones)
		{
			float fDepth = BadZoneDepth(vFeet);
			if (nBest < 0 || fDepth < fBestDepth)
			{
				nBest = nTry;
				fBestDepth = fDepth;
				vBest = vFeet + Vec3(0, 0, 0.1f);
			}
			continue;
		}
		vOut = vFeet + Vec3(0, 0, 0.1f);
		return nTry;
	}
	if (nBest >= 0)
	{
		vOut = vBest;
		return nBest;
	}
	return -1;
}

// A wall or pipe right in front of the eyes (the camera would show it across
// part of the view: Bunker start): rays at eye height across the view (to 0.75 m
// ahead) and to the sides (0.35 m). fYaw in radians, 0 = looking along -y.
// Places known to put a camera into scenery that has no collision, so the
// wall rays can't see it (Bunker start: a corner just left of the camera).
struct SCoopBadZone { const char *szLevel; float x0, x1, y0, y1, z0, z1; };
static const SCoopBadZone s_badZones[] = {
	// Bunker start room: the jutting wall on the high-x side covers more of the
	// view the further a camera is from the pipe side (Ally map, build 97).
	{ "bunker", 1171.8f, 1174.8f, 1411.4f, 1414.8f, 60.0f, 90.0f },
	// Volcano start corridor (facing -x): pillar rows on both sides have no
	// collision (eye rays never hit them, b100: P4 at y 1417.5 stood inside
	// one, P2 1418.7 / P3 1421.3 had one filling half the view).
	// b110: spots at y 1418.7 / 1420.9 still had a pillar 0.5 m beside the eye,
	// so only the middle strip of the corridor is kept (players line up).
	// b111: even the middle strip near player 1 (714.5 1420) had a pillar in
	// view; the open floor 7 m ahead (x < 709, P4's fallback 707.6 1420.5) is
	// clean, so the whole pillar stretch is bad.
	{ "volcano", 709.0f, 720.0f, 1405.0f, 1432.0f, 45.0f, 60.0f },
	// Archive start: a pillar with no collision filled a quarter of the view
	// at 645.1 1032.0 (b143).
	{ "archive", 644.6f, 646.8f, 1031.3f, 1032.5f, 125.0f, 140.0f },
	{ "river", 278.0f, 282.1f, 416.0f, 428.0f, 60.0f, 72.0f },
	{ 0, 0, 0, 0, 0, 0, 0 }
};

// How far into a bad place (0 outside): the zone's x0 side is its best edge.
float CCoopManager::BadZoneDepth(const Vec3 &v)
{
	const char *szLevel = m_pGame->GetLevelName();
	if (!szLevel)
		return 0;
	char szLow[64];
	int n = 0;
	for (; szLevel[n] && n < 63; n++)
		szLow[n] = (char)tolower((unsigned char)szLevel[n]);
	szLow[n] = 0;
	for (int i = 0; s_badZones[i].szLevel; i++)
	{
		const SCoopBadZone &z = s_badZones[i];
		if (strstr(szLow, z.szLevel) && v.x >= z.x0 && v.x <= z.x1 && v.y >= z.y0 && v.y <= z.y1 && v.z >= z.z0 && v.z <= z.z1)
			return v.x - z.x0;
	}
	return 0;
}

bool CCoopManager::InBadZone(const Vec3 &v)
{
	if (m_bIgnoreBadZones)
		return false;
	const char *szLevel = m_pGame->GetLevelName();
	if (!szLevel || !szLevel[0])
		return false;
	char szLow[64];
	int n = 0;
	for (; szLevel[n] && n < 63; n++)
		szLow[n] = (char)tolower((unsigned char)szLevel[n]);
	szLow[n] = 0;
	for (int i = 0; s_badZones[i].szLevel; i++)
	{
		const SCoopBadZone &z = s_badZones[i];
		if (strstr(szLow, z.szLevel) && v.x >= z.x0 && v.x <= z.x1 && v.y >= z.y0 && v.y <= z.y1 && v.z >= z.z0 && v.z <= z.z1)
			return true;
	}
	return false;
}

bool CCoopManager::EyeBlocked(const Vec3 &vFeet, float fYaw, IEntity *pSkipA, IEntity *pSkipB, float *pDist, float *pDeg, float fScale)
{
	ISystem *pSystem = m_pGame->GetSystem();
	IPhysicalWorld *pWorld = pSystem->GetIPhysicalWorld();
	if (pDist) *pDist = 99.0f;
	if (pDeg) *pDeg = 0;
	if (!pWorld)
		return false;
	// Rooms load their walls into physics only near a camera: make sure they are
	// there around this spot.
	I3DEngine *p3D = pSystem->GetI3DEngine();
	if (p3D)
		p3D->CheckPhysicalized(vFeet - Vec3(2, 2, 0), vFeet + Vec3(2, 2, 2.5f));
	const int kMask = ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid;
	IPhysicalEntity *pS1 = pSkipA ? pSkipA->GetPhysics() : 0, *pS2 = pSkipB ? pSkipB->GetPhysics() : 0;
	// Across the view: 0.75 m ahead up to 60 degrees, 0.35 m to the sides
	// (longer rays, build 96, caught round pipes and rejected good places).
	static const float kDeg[11] = { 0, 15, -15, 30, -30, 45, -45, 60, -60, 90, -90 };
	bool bBlocked = false;
	for (int h = 0; h < 2; h++)
	{
		Vec3 vEye = vFeet + Vec3(0, 0, h ? 1.75f : 1.5f);
		for (int k = 0; k < 11; k++)
		{
			float fDegK = kDeg[k];
			// straight ahead a little further: a square pillar filling the
			// middle of the view (Volcano start)
			float fLen = (fabsf(fDegK) >= 90.0f ? 0.35f : (fabsf(fDegK) <= 15.0f ? 1.1f : 0.75f)) * fScale;
			float b = fYaw + DEG2RAD(fDegK);
			Vec3 vDir(cry_sinf(b), -cry_cosf(b), 0);
			// Out from the eye, then back in from the end: an eye already inside
			// a wall's solid gets no hit going out, but one coming in.
			for (int r = 0; r < 2; r++)
			{
				ray_hit hit;
				Vec3 vFrom = r ? vEye + vDir * fLen : vEye;
				Vec3 vRay = r ? vDir * -fLen : vDir * fLen;
				if (pWorld->RayWorldIntersection(vectorf(vFrom), vectorf(vRay), kMask, rwi_stop_at_pierceable, &hit, 1, pS1, pS2))
				{
					bBlocked = true;
					float fD = r ? fLen - hit.dist : hit.dist;
					if (pDist && fD < *pDist)
					{
						*pDist = fD;
						if (pDeg) *pDeg = fDegK;
					}
				}
			}
		}
	}
	return bBlocked;
}

// Another living body (an NPC, an enemy) within fRadius of these feet.
IEntity *CCoopManager::LivingAt(const Vec3 &vFeet, IEntity *pSkipA, IEntity *pSkipB, float fRadius)
{
	IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
	if (!pWorld)
		return 0;
	IPhysicalEntity **pList = 0;
	Vec3 vMin = vFeet - Vec3(fRadius, fRadius, 0.3f), vMax = vFeet + Vec3(fRadius, fRadius, 1.9f);
	int n = pWorld->GetEntitiesInBox(vectorf(vMin), vectorf(vMax), pList, ent_living);
	for (int i = 0; i < n && pList; i++)
	{
		IEntity *pEnt = (IEntity *)pList[i]->GetForeignData(OT_ENTITY);
		if (!pEnt || pEnt == pSkipA || pEnt == pSkipB || pEnt->IsHidden())
			continue;
		Vec3 d = pEnt->GetPos() - vFeet;
		if (d.x * d.x + d.y * d.y < fRadius * fRadius)
			return pEnt;
	}
	return 0;
}

// A body standing at these feet would be inside: a living body (NPC), or a
// moving object (a vehicle, a crate) whose box holds the body's middle.
IEntity *CCoopManager::BodyBlockedAt(const Vec3 &vFeet, IEntity *pSkipA, IEntity *pSkipB)
{
	IEntity *pLiving = LivingAt(vFeet, pSkipA, pSkipB, 0.7f);
	if (pLiving)
		return pLiving;
	IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
	if (!pWorld)
		return 0;
	IPhysicalEntity **pList = 0;
	Vec3 vMin = vFeet + Vec3(-0.25f, -0.25f, 0.4f), vMax = vFeet + Vec3(0.25f, 0.25f, 1.5f);
	int n = pWorld->GetEntitiesInBox(vectorf(vMin), vectorf(vMax), pList, ent_rigid | ent_sleeping_rigid);
	for (int i = 0; i < n && pList; i++)
	{
		IEntity *pEnt = (IEntity *)pList[i]->GetForeignData(OT_ENTITY);
		if (!pEnt || pEnt == pSkipA || pEnt == pSkipB || pEnt->IsHidden() || GetSlotOfEntity(pEnt->GetId()) >= 0)
			continue;
		return pEnt;
	}
	return 0;
}

// Beside a swimmer: 1.4 m off, nothing in between, no other player there. False: vOut as it was.
bool CCoopManager::SwimSpot(IEntity *pTarget, IEntity *pMe, Vec3 &vOut)
{
	IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
	Vec3 vT = pTarget->GetPos();
	float fYaw = DEG2RAD(pTarget->GetAngles().z);
	for (int k = 0; k < 8; k++)
	{
		float a = fYaw + (float)k * gf_PI * 0.25f;
		Vec3 vOff(1.4f * cry_cosf(a), 1.4f * cry_sinf(a), 0);
		ray_hit hit;
		bool bFree = true;
		for (int h = 0; h < 2 && bFree; h++)
			if (pWorld->RayWorldIntersection(vectorf(vT + Vec3(0, 0, h ? 1.4f : 0.5f)), vectorf(vOff * 1.35f), ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid | ent_living,
				rwi_stop_at_pierceable, &hit, 1, pTarget->GetPhysics(), pMe->GetPhysics()))
				bFree = false;
		for (int j = 0; j < COOP_MAX_PLAYERS && bFree; j++)
		{
			IEntity *pOther = m_players[j].bActive ? GetEntity(j == 0 ? GetP1Id() : m_players[j].id) : 0;
			if (pOther && pOther != pMe && pOther != pTarget && (pOther->GetPos() - vT - vOff).Length() < 0.9f)
				bFree = false;
		}
		if (!bFree)
			continue;
		vOut = vT + vOff;
		return true;
	}
	return false;
}

int CCoopManager::PlaceNextTo(CPlayer *pMe, IEntity *pTarget, Vec3 &vOut)
{
	LeaveMountedGun(GetSlotOfEntity(pMe->GetEntity()->GetId()), pMe, "moved");
	if (I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine())
		p3D->CheckPhysicalized(pTarget->GetPos() - Vec3(2, 2, 2), pTarget->GetPos() + Vec3(2, 2, 2));
	int n = FindFreeSpot(pTarget, pMe->GetEntity(), 90.0f, 1.4f, vOut);
	if (n < 0)
	{
		// nowhere free (a pit, a narrow deck, a lift): around the teammate, each
		// player on their own side 0.7 m out (not all on one spot), the bodies
		// push apart
		int nSlot = GetSlotOfEntity(pMe->GetEntity()->GetId());
		float fA = DEG2RAD(120.0f * (float)(nSlot < 1 ? 1 : nSlot));
		vOut = pTarget->GetPos() + Vec3(0.7f * cry_cosf(fA), 0.7f * cry_sinf(fA), 0.1f);
		n = 999;
	}
	// The teammate swims: no ground is needed, 1.4 m beside them at the surface, not on
	// the sea floor and not on top of them.
	int nMate = GetSlotOfEntity(pTarget->GetId());
	CPlayer *pMate = nMate >= 0 ? GetPlayer(pTarget->GetId()) : 0;
	if (pMate && pMate->IsSwimming())
	{
		if (n == 999)
			SwimSpot(pTarget, pMe->GetEntity(), vOut);
		if (vOut.z < pTarget->GetPos().z)
			vOut.z = pTarget->GetPos().z;
	}
	pMe->GetEntity()->SetPos(vOut);
	Vec3 vAng = pMe->GetEntity()->GetAngles();
	vAng.z = pTarget->GetAngles().z;
	pMe->GetEntity()->SetAngles(vAng);
	return n;
}

// Player 1 (T key): next to the closest teammate who is up, when stuck.
bool CCoopManager::TeleportP1ToTeammate()
{
	if (m_bGuest)
	{
		// The host puts us next to its player 1 (or says why not).
		if (Now() < m_players[0].fNextTeleport)
			return false;
		m_players[0].fNextTeleport = Now() + 1.0f;
		CoopNetAskTeleport();
		return true;
	}
	SCoopPlayer &p = m_players[0];
	CPlayer *pMe = GetPlayer(GetP1Id());
	const char *szWhy = 0;
	int nBest = -1;
	float fBest = 1e9f;
	if (!pMe || !pMe->IsAlive() || p.bDowned)
		szWhy = "you are down";
	else if (pMe->m_pVehicle)
		szWhy = "you are in a vehicle";
	else if (Now() < p.fNextTeleport)
		szWhy = "wait a moment";
	else
	{
		for (int j = 1; j < COOP_MAX_PLAYERS; j++)
		{
			CPlayer *pj = m_players[j].bActive ? GetPlayer(m_players[j].id) : 0;
			if (!pj || !pj->IsAlive() || m_players[j].bDowned || m_players[j].idRide || pj->m_pVehicle || IsHighUp(pj))
				continue;
			float d = (pj->GetEntity()->GetPos() - pMe->GetEntity()->GetPos()).Length();
			if (d < fBest)
			{
				fBest = d;
				nBest = j;
			}
		}
		// All in a vehicle: beside it.
		for (int j = 1; j < COOP_MAX_PLAYERS && nBest < 0; j++)
		{
			CPlayer *pj = (m_players[j].bActive && !m_players[j].bDowned) ? GetPlayer(m_players[j].id) : 0;
			IEntity *pV = (pj && pj->IsAlive()) ? (pj->m_pVehicle ? pj->m_pVehicle->GetEntity() : GetEntity(m_players[j].idRide)) : 0;
			Vec3 vOut;
			if (!pV || stricmp(pV->GetEntityClassName(), "Paraglider") == 0 ||
				(FindFreeSpot(pV, pMe->GetEntity(), 90.0f, 2.6f, vOut) < 0 && FindFreeSpot(pV, pMe->GetEntity(), -90.0f, 2.6f, vOut) < 0))
				continue;
			LeaveMountedGun(0, pMe, "moved");
			pMe->GetEntity()->SetPos(vOut);
			p.fNextTeleport = Now() + 3.0f;
			m_nP1PosLevel = -1;
			_snprintf(m_szNotice, sizeof(m_szNotice), "%s teleported to %s's vehicle", PlayerName(0).c_str(), PlayerName(j, true).c_str());
			m_fNoticeTime = Now(); m_nNoticeSlot = 0;
			CoopTrack("P1 teleported beside P%d's %s (%.1f %.1f %.1f)", j + 1, pV->GetName(), vOut.x, vOut.y, vOut.z);
			return true;
		}
		if (nBest < 0)
			szWhy = "no teammate up within reach";
	}
	if (szWhy)
	{
		_snprintf(m_szNotice, sizeof(m_szNotice), "Player 1: no teleport, %s", szWhy);
		m_fNoticeTime = Now(); m_nNoticeSlot = 0;
		CoopTrack("P1 teleport (T) refused: %s", szWhy);
		return false;
	}
	Vec3 vTo;
	if (PlaceNextTo(pMe, GetEntity(m_players[nBest].id), vTo) < 0)
	{
		_snprintf(m_szNotice, sizeof(m_szNotice), "%s: no room next to %s", PlayerName(0).c_str(), PlayerName(nBest, true).c_str());
		m_fNoticeTime = Now(); m_nNoticeSlot = 0;
		p.fNextTeleport = Now() + 1.0f;
		CoopTrack("P1 teleport (T) refused: no room next to P%d", nBest + 1);
		return false;
	}
	p.fNextTeleport = Now() + 3.0f;
	m_nP1PosLevel = -1;   // their own teleport: the others stay where they are
	_snprintf(m_szNotice, sizeof(m_szNotice), "%s teleported to %s", PlayerName(0).c_str(), PlayerName(nBest, true).c_str());
	m_fNoticeTime = Now(); m_nNoticeSlot = 0;
	CryLogAlways("[Coop] P1 teleported next to P%d (%.1f %.1f %.1f)", nBest + 1, vTo.x, vTo.y, vTo.z);
	CoopTrack("P1 teleported (T) next to P%d (%.1f %.1f %.1f)", nBest + 1, vTo.x, vTo.y, vTo.z);
	return true;
}


// On a ladder, or in the air with nothing close below: whoever is put next to them falls.
bool CCoopManager::IsHighUp(CPlayer *pPlayer)
{
	if (!pPlayer || !pPlayer->GetEntity() || pPlayer->m_pVehicle || pPlayer->m_pMountedWeapon || pPlayer->IsSwimming())
		return false;
	float fZ = 0;
	return pPlayer->m_stats.onLadder || !FloorUnder(pPlayer->GetEntity()->GetPos() + Vec3(0, 0, 0.5f), 4.0f, pPlayer->GetEntity(), fZ);
}

// Players 2-4: next to player 1, on the ground with nothing in between, not
// inside them. Not while down, in a vehicle, or when player 1 is down or dead.
bool CoopGetNumber(IScriptSystem *pSS, const char *szName, float &fVal)
{
	if (!pSS || !szName)
		return false;
	char szCode[160];
	_snprintf(szCode, sizeof(szCode), "g_CoopNumBox = { v = %s };", szName);
	szCode[sizeof(szCode) - 1] = 0;
	if (!pSS->ExecuteBuffer(szCode, strlen(szCode)))
		return false;
	_SmartScriptObject soBox(pSS, true);
	if (!pSS->GetGlobalValue("g_CoopNumBox", soBox))
		return false;
	return soBox->GetValue("v", fVal);
}

bool CoopGetNumber(IScriptSystem *pSS, const char *szName, int &nVal)
{
	float f = 0;
	if (!CoopGetNumber(pSS, szName, f))
		return false;
	nVal = (int)(f >= 0 ? f + 0.5f : f - 0.5f);
	return true;
}

// A level script moved player 1 far in one step (a cutscene end, a lift, a
// "next area" teleport): players 2-4 who are up and on foot come along.
void CCoopManager::FollowP1Teleport(CPlayer *pP1)
{
	IEntity *pP1Ent = pP1 ? pP1->GetEntity() : 0;
	if (!pP1Ent || m_bHeld[0])
		return;   // (held: the ground there is not solid yet, the others come right after)
	Vec3 vNow = pP1Ent->GetPos();
	bool bValid = m_nP1PosLevel == m_nLevelCounter;
	Vec3 vOld = m_vP1LastPos;
	m_vP1LastPos = vNow;
	m_nP1PosLevel = m_nLevelCounter;
	// A level event moved player 1 (Coop_MissionEvent): the team comes along even
	// for a few metres, out of a vehicle too.
	int nLevelMove = 0;
	if (CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopLevelMove", nLevelMove) && nLevelMove)
	{
		// (during a cutscene the team is hidden: right after it, where player 1 ends up)
		if (bValid && IsCutscene())
			nLevelMove = 0;
		else
			RunScript("g_CoopLevelMove = 0;");
	}
	if (m_fNoFollowUntil > Now() + 3.0f)
		m_fNoFollowUntil = 0;   // the clock started again (new level or load)
	if (Now() < m_fNoFollowUntil)
		return;   // a tester warp just moved player 1
	if (!bValid || GetPlayerCount() < 2 || !pP1->IsAlive() || m_players[0].bDowned || pP1->m_pVehicle || m_players[0].idRide)
		return;
	const float kJump = 25.0f;
	const float kFar = nLevelMove ? 8.0f : 25.0f;
	if (!nLevelMove && (vNow - vOld).len2() < kJump * kJump)
		return;
	int nMoved = 0;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		CPlayer *pMe = p.bActive ? GetPlayer(p.id) : 0;
		if (!pMe || !pMe->IsAlive() || (p.bDowned && (!nLevelMove || p.bBledOut)) || !pMe->GetEntity() || (!nLevelMove && (p.idRide || pMe->m_pVehicle)))
			continue;
		if ((pMe->GetEntity()->GetPos() - vNow).len2() < kFar * kFar && (!nLevelMove || SameRoom(pMe->GetEntity(), pP1Ent)))
			continue;
		// (down, and the team goes where they can't be reached from any more)
		if (p.bDowned)
			ReviveSlot(i, pMe, "the level moved the team");
		if (p.idRide)
			EndRide(i, pMe, "the level moved the team");
		else if (pMe->m_pVehicle)
		{
			char szOut[96];
			_snprintf(szOut, sizeof(szOut), "if (Coop_LeaveVehicle) then Coop_LeaveVehicle(%d); end", (int)p.id);
			RunScript(szOut);
		}
		Vec3 vTo;
		if (PlaceNextTo(pMe, pP1Ent, vTo) >= 0)
		{
			nMoved++;
			CoopTrack("P%d followed P1's scripted move (%.0f m) to %.1f %.1f %.1f", i + 1, (vNow - vOld).len(), vTo.x, vTo.y, vTo.z);
		}
	}
	if (nMoved > 0)
	{
		strncpy(m_szNotice, "The team followed player 1", sizeof(m_szNotice) - 1);
		m_fNoticeTime = Now(); m_nNoticeSlot = -1;
	}
}

// Close is not enough after a level moved player 1: on the same floor and in the
// same room too (Factory: two players above the ceiling, b196).
bool CCoopManager::SameRoom(IEntity *pA, IEntity *pB)
{
	Vec3 a = pA->GetPos(), b = pB->GetPos();
	if (fabsf(a.z - b.z) > 2.0f)
		return false;
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	return !p3D || p3D->GetVisAreaFromPos(a + Vec3(0, 0, 1.0f)) == p3D->GetVisAreaFromPos(b + Vec3(0, 0, 1.0f));
}

// A partner a lift or a closed door left behind may not know that BACK brings
// them to player 1: told in their own view after half a minute, at most every
// five minutes. (Far away on purpose: nothing happens to them.) Another floor
// counts sooner than distance: players spread out over an island all the time.
void CCoopManager::HintLeftBehind(CPlayer *pP1, float fFrameTime)
{
	static float s_fApart[COOP_MAX_PLAYERS], s_fQuiet[COOP_MAX_PLAYERS];
	bool bP1Ok = pP1 && pP1->GetEntity() && pP1->IsAlive() && !m_players[0].bDowned && !IsCutscene();
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		s_fQuiet[i] = max(0.0f, s_fQuiet[i] - fFrameTime);
		CPlayer *pMe = p.bActive ? GetPlayer(p.id) : 0;
		bool bApart = false;
		if (bP1Ok && (p.nPad >= 0 || p.bRemote) && pMe && pMe->GetEntity() && pMe->IsAlive() && !p.bDowned && !p.idRide && !pMe->m_pVehicle)
		{
			Vec3 d = pMe->GetEntity()->GetPos() - pP1->GetEntity()->GetPos();
			bApart = d.len2() > 100.0f * 100.0f || (fabsf(d.z) > 12.0f && d.x * d.x + d.y * d.y < 40.0f * 40.0f);
		}
		s_fApart[i] = bApart ? s_fApart[i] + fFrameTime : 0.0f;
		if (s_fApart[i] < 30.0f || s_fQuiet[i] > 0)
			continue;
		s_fQuiet[i] = 300.0f;
		if (p.bRemote && CoopNetCouchMain(i) <= 0)
			_snprintf(m_szNotice, sizeof(m_szNotice), "Left behind? T (controller: BACK twice): to player 1");
		else
			_snprintf(m_szNotice, sizeof(m_szNotice), "Left behind? Tap %s: to player 1", CoopButtonName(COOP_PAD_BACK, PadTypeOf(i)));
		m_szNotice[sizeof(m_szNotice) - 1] = 0;
		m_fNoticeTime = Now(); m_nNoticeSlot = i;
		CoopTrack("P%d apart from player 1 for 30 s: told about the BACK button", i + 1);
	}
}

bool CCoopManager::TeleportToP1(int nSlot)
{
	SCoopPlayer &p = m_players[nSlot];
	if (m_bGuest)
	{
		if (Now() < p.fNextTeleport)
			return false;
		p.fNextTeleport = Now() + 1.0f;
		SCoopNetAs as(nSlot);
		CoopNetAskTeleport();
		return true;
	}
	CPlayer *pMe = GetPlayer(p.id);
	CPlayer *pP1 = GetPlayer(GetP1Id());
	const char *szWhy = 0;
	if (!pMe || !pMe->IsAlive() || p.bDowned)
		szWhy = "you are down";
	else if (!pP1 || !pP1->IsAlive() || m_players[0].bDowned)
		szWhy = "player 1 is down";
	else if (p.idRide)
		szWhy = "you are in a vehicle (USE gets out)";
	else if (pMe->m_pVehicle)
		szWhy = "not in a vehicle";
	else if (Now() < p.fNextTeleport)
		szWhy = "wait a moment";
	else if (pP1->m_pVehicle && pP1->m_pVehicle->GetEntity())
	{
		// Player 1 in a vehicle: ride along with them.
		p.fNextTeleport = Now() + 3.0f;
		if (StartRide(nSlot, pMe, pP1->m_pVehicle->GetEntity(), "BACK: to player 1"))
			return true;
		szWhy = "no room in player 1's vehicle";
	}
	else if (IsHighUp(pP1))
		szWhy = "player 1 is climbing or falling, try again";
	else if (Now() < p.fNextTeleport)
		szWhy = "wait a moment";
	char szMsg[96];
	if (szWhy)
	{
		_snprintf(szMsg, sizeof(szMsg), "%s: no teleport, %s", PlayerName(nSlot).c_str(), szWhy);
		strncpy(m_szNotice, szMsg, sizeof(m_szNotice) - 1);
		m_fNoticeTime = Now(); m_nNoticeSlot = nSlot;
		CryLogAlways("[Coop] P%d teleport refused: %s", nSlot + 1, szWhy);
		return false;
	}

	IEntity *pP1Ent = pP1->GetEntity();
	Vec3 vTo;
	int k = PlaceNextTo(pMe, pP1Ent, vTo);
	if (k >= 0)
	{
		p.fNextTeleport = Now() + 3.0f;
		_snprintf(szMsg, sizeof(szMsg), "%s teleported to %s", PlayerName(nSlot).c_str(), PlayerName(0, true).c_str());
		strncpy(m_szNotice, szMsg, sizeof(m_szNotice) - 1);
		m_fNoticeTime = Now(); m_nNoticeSlot = nSlot;
		CryLogAlways("[Coop] P%d teleported next to P1 (%.1f %.1f %.1f, side %d)", nSlot + 1, vTo.x, vTo.y, vTo.z, k);
		CoopTrack("P%d teleported next to P1 (%.1f %.1f %.1f)", nSlot + 1, vTo.x, vTo.y, vTo.z);
		return true;
	}
	_snprintf(szMsg, sizeof(szMsg), "%s: no room next to %s", PlayerName(nSlot).c_str(), PlayerName(0, true).c_str());
	strncpy(m_szNotice, szMsg, sizeof(m_szNotice) - 1);
	m_fNoticeTime = Now(); m_nNoticeSlot = nSlot;
	CryLogAlways("[Coop] P%d teleport refused: no free spot next to P1", nSlot + 1);
	p.fNextTeleport = Now() + 1.0f;
	return false;
}

//////////////////////////////////////////////////////////////////////
// Buttons, elevator calls and the like are proximity triggers that need USE.
// The trigger keeps one "who" (the first player who came in): another player
// in it, or one who came in after the first left, was ignored. These let
// players 2-4 press them and see their prompt, whoever the trigger has.
//////////////////////////////////////////////////////////////////////
// A lever, button or card slot goes before a vehicle that stands near it (b212,
// Regulator: USE at the lever put the player on the forklift 4 m away).
bool CCoopManager::AtUseTrigger(int nSlot, CPlayer *pPlayer)
{
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	if (!pES || !pSS || !pPlayer)
		return false;
	Vec3 vMe = pPlayer->GetEntity()->GetPos();
	size_t nUse = m_useTriggers.size();
	for (size_t k = 0; k < nUse + m_keyTriggers.size(); k++)
	{
		IEntity *pT = pES->GetEntity(k < nUse ? m_useTriggers[k] : m_keyTriggers[k - nUse]);
		if (!pT || pT->IsGarbage() || (pT->GetPos() - vMe).len2() > 8.0f * 8.0f)
			continue;
		char szCode[160];
		_snprintf(szCode, sizeof(szCode), "g_CoopAtUse = 0; if (Coop_AtUseTrigger) then g_CoopAtUse = Coop_AtUseTrigger(%d, %d); end", (int)pT->GetId(), (int)pPlayer->GetEntity()->GetId());
		RunScript(szCode);
		int n = 0;
		if (CoopGetNumber(pSS, "g_CoopAtUse", n) && n > 0)
		{
			CoopTrack("P%d use pressed at %s: goes before any vehicle near it", nSlot + 1, pT->GetName());
			return true;
		}
	}
	return false;
}

int CCoopManager::UseTriggers(int nSlot, CPlayer *pPlayer, bool bUse, string *pLabel)
{
	ISystem *pSystem = m_pGame->GetSystem();
	IEntitySystem *pES = pSystem->GetIEntitySystem();
	IScriptSystem *pSS = pSystem->GetIScriptSystem();
	if (!pES || !pSS || !pPlayer)
		return 0;
	float fNow = Now();
	if (fNow >= m_fNextTriggerScan || fNow < m_fNextTriggerScan - 10.0f)
	{
		m_fNextTriggerScan = fNow + 5.0f;
		m_useTriggers.clear();
		m_keyTriggers.clear();
		IEntityItPtr pIt = pES->GetEntityIterator();
		pIt->MoveFirst();
		IEntity *pE;
		while ((pE = pIt->Next()) != NULL)
		{
			if (!pE->IsGarbage() && stricmp(pE->GetEntityClassName(), "ProximityKeyTrigger") == 0)
				m_keyTriggers.push_back(pE->GetId());
			if (pE->IsGarbage() || stricmp(pE->GetEntityClassName(), "ProximityTrigger") != 0)
				continue;
			IScriptObject *pSO = pE->GetScriptObject();
			_SmartScriptObject soProps(pSS, true);
			int nUseButton = 0;
			if (pSO && pSO->GetValue("Properties", soProps) && soProps->GetValue("bActivateWithUseButton", nUseButton) && nUseButton)
				m_useTriggers.push_back(pE->GetId());
		}
	}
	Vec3 vMe = pPlayer->GetEntity()->GetPos();
	size_t nUse = m_useTriggers.size();
	for (size_t k = 0; k < nUse + m_keyTriggers.size(); k++)
	{
		IEntity *pT = pES->GetEntity(k < nUse ? m_useTriggers[k] : m_keyTriggers[k - nUse]);
		IScriptObject *pSO = pT ? pT->GetScriptObject() : 0;
		if (!pSO || pT->IsGarbage())
			continue;
		_SmartScriptObject soProps(pSS, true);
		float dx = 5, dy = 5, dz = 5;
		if (pSO->GetValue("Properties", soProps))
		{
			soProps->GetValue("DimX", dx);
			soProps->GetValue("DimY", dy);
			soProps->GetValue("DimZ", dz);
		}
		// (roughly near it; Coop_SharedUse looks closely)
		Vec3 d = vMe - pT->GetPos();
		if (fabsf(d.x) > dx * 0.5f + 0.9f || fabsf(d.y) > dy * 0.5f + 0.9f || d.z < -dz * 0.5f - 1.8f || d.z > dz * 0.5f + 0.1f)
			continue;
		char szCode[160];
		_snprintf(szCode, sizeof(szCode), "g_CoopTrig = 0; if (Coop_SharedUse) then Coop_SharedUse(%d, %d, %d); end",
			(int)pT->GetId(), (int)pPlayer->GetEntity()->GetId(), bUse ? 1 : 0);
		RunScript(szCode);
		int nRes = 0;
		CoopGetNumber(pSS, "g_CoopTrig", nRes);
		if (bUse && nRes == 1)
		{
			CryLogAlways("[Coop] P%d pressed %s (use trigger)", nSlot + 1, pT->GetName());
			return 1;
		}
		if (!bUse && nRes == 2 && pLabel)
		{
			const char *sz = 0;
			if (pSS->GetGlobalValue("g_CoopTrigText", sz) && sz && sz[0])
			{
				*pLabel = sz;
				return 1;
			}
		}
	}
	return 0;
}

// Every loaded module with its address range, once, so a crash address in
// error.log can be traced to a module.
void CCoopManager::LogModules()
{
	if (m_bModulesLogged)
		return;
	m_bModulesLogged = true;
	HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
	if (hSnap == INVALID_HANDLE_VALUE)
		return;
	MODULEENTRY32 me;
	me.dwSize = sizeof(me);
	CryLogAlways("[Coop] modules (for crash addresses):");
	for (BOOL b = Module32First(hSnap, &me); b; b = Module32Next(hSnap, &me))
		CryLogAlways("[Coop]   %08X-%08X %s", (unsigned)(size_t)me.modBaseAddr, (unsigned)((size_t)me.modBaseAddr + me.modBaseSize), me.szModule);
	CloseHandle(hSnap);
}

void CCoopManager::UpdateDowned(int nSlot, CPlayer *pPlayer, float fFrameTime)
{
	SCoopPlayer &p = m_players[nSlot];
	if (m_nSavedWeapon[nSlot] >= 0)          // (player 1 after a load)
	{
		p.nFootWeapon = m_nSavedWeapon[nSlot];
		m_nSavedWeapon[nSlot] = -1;
	}
	if (!p.bDowned && pPlayer->IsAlive() && !pPlayer->m_pVehicle && !p.idRide && IsHandWeapon(pPlayer->GetSelectedWeaponId()))
		p.nFootWeapon = pPlayer->GetSelectedWeaponId();
	// In a seat or on a ladder the game remembers the weapon for afterwards, but not in a save:
	// after a load they got out with empty hands (438, Buggy driver with somebody at the gun), or
	// with their first weapon instead of the last. Not for who holds their own weapon in the seat.
	if (pPlayer->IsAlive() && (pPlayer->m_pVehicle || pPlayer->m_stats.onLadder) && !IsHandWeapon(pPlayer->GetSelectedWeaponId()) && !IsHandWeapon(pPlayer->m_PrevWeaponID))
	{
		int nOwn = OwnWeapon(nSlot, pPlayer);
		if (nOwn >= 0)
		{
			CoopTrack("P%d %s without a weapon for afterwards (%d): %d", nSlot + 1, pPlayer->m_pVehicle ? "in a seat" : "on a ladder", pPlayer->m_PrevWeaponID, nOwn);
			pPlayer->m_PrevWeaponID = nOwn;
		}
	}
	if (!p.bDowned && p.fStandUntil > 0)
	{
		// Revived but there was no room or the new body was not ready: stand up
		// as soon as it works.
		if (pPlayer->IsAlive() && pPlayer->CoopForceStand())
		{
			p.fStandUntil = 0;
			CryLogAlways("[Coop] P%d standing again after the revive", nSlot + 1);
		}
		else if (Now() > p.fStandUntil)
		{
			p.fStandUntil = 0;
			CryLogAlways("[Coop] P%d could not stand up after the revive (no room?)", nSlot + 1);
		}
	}
	if (!p.bDowned)
		return;
	// The clock ran on in a cutscene nobody could revive them in: OnCutscene gets them
	// up at its end, before that they would count as bled out.
	if (m_bHiddenForCutscene)
		return;
	if (!pPlayer->IsAlive())
	{
		p.bDowned = false; p.bBledOut = false;
		p.bRagdoll = false;
		p.fDownedTime = Now();
		return;
	}
	pPlayer->m_stats.health = 1;
	if (p.bRagdoll && (!p.bBledOut || p.bWaitsBack))   // (with the respawn on they lie there for a minute)
		UpdateLimpBody(nSlot, pPlayer);
	// The look of a downed player only turns their camera: keep it in range.
	{
		CXEntityProcessingCmd *pCmd = (nSlot == 0) ? (m_pGame->m_pClient ? &m_pGame->m_pClient->m_PlayerProcessingCmd : 0) : &p.cmd;
		if (pCmd)
		{
			Vec3 &a = pCmd->GetDeltaAngles();
			a.x = CoopAngle180(a.x);
			if (a.x > 80.0f) a.x = 80.0f;
			if (a.x < -80.0f) a.x = -80.0f;
		}
	}
	// Bleeding out: coop_bleedout_time seconds (paused while someone revives
	// them). Then they are out (no revive) until the checkpoint restart, which
	// comes when nobody is left standing (CheckPlayers). The body stays as it is:
	// no death in the game's own sense, so its death screen never comes up.
	if (p.bBledOut)
	{
		if (p.bWaitsBack)
			RespawnBledOut(nSlot, pPlayer);
		else if (m_fRestartAt <= 0)
			RestartAfterDeath(nSlot);
		return;
	}
	if (p.nReviver >= 0 || CoopNetAway(nSlot))
		p.fDownedTime += fFrameTime;
	else if (coop_bleedout_time->GetFVal() > 0 && Now() - p.fDownedTime > coop_bleedout_time->GetFVal())
	{
		p.bBledOut = true;
		p.bWaitsBack = !coop_death_restart->GetIVal();
		p.fReviveProgress = 0;
		if (coop_death_restart->GetIVal())
			_snprintf(m_szNotice, sizeof(m_szNotice), "%s bled out", PlayerName(nSlot).c_str());
		else
			_snprintf(m_szNotice, sizeof(m_szNotice), "%s bled out - back with the team in %d s", PlayerName(nSlot).c_str(), (int)coop_respawn_time->GetFVal());
		m_fNoticeTime = Now(); m_nNoticeSlot = -1;
		CryLogAlways("[Coop] P%d bled out", nSlot + 1);
		CoopTrack("P%d BLED OUT after %.1f s down", nSlot + 1, Now() - p.fDownedTime);
		// A bled-out player means the checkpoint again, for everyone.
		if (coop_death_restart->GetIVal())
			RestartAfterDeath(nSlot);
		else
			p.fDownedTime = Now();   // from here to the respawn
	}
}

// coop_death_restart 0 (as in many co-op campaigns): who bled out comes back next
// to a teammate after coop_respawn_time seconds, as long as one is up.
void CCoopManager::RespawnBledOut(int nSlot, CPlayer *pPlayer)
{
	SCoopPlayer &p = m_players[nSlot];
	float fWaited = Now() - p.fDownedTime, fOver = fWaited - coop_respawn_time->GetFVal();
	if (fOver < 0 || m_fRestartAt > 0)
		return;
	// (everybody in the air or on a glider: a minute more, then they stand up where they lie)
	char szHow[64];
	_snprintf(szHow, sizeof(szHow), "respawn %.1f s after bleeding out", fWaited);
	if (BackToTeam(nSlot, pPlayer, szHow, fOver > 60.0f))
		return;
	static float s_fSaid = 0;
	if (Now() > s_fSaid + 5.0f || Now() < s_fSaid)
	{
		s_fSaid = Now();
		CoopTrack("P%d waits to come back: no teammate on firm ground, in the water or in a vehicle now", nSlot + 1);
	}
}

// Stands on something, swims: a place for others too. Not in a fall, a jump or on a ladder.
static bool CoopSteady(CPlayer *pPlayer)
{
	IPhysicalEntity *pPhys = pPlayer->GetEntity()->GetPhysics();
	pe_status_living sl;
	if (pPlayer->IsSwimming() || pPlayer->m_pMountedWeapon)   // (a gunner's body has no physics)
		return true;
	return pPhys && pPhys->GetType() == PE_LIVING && pPhys->GetStatus(&sl) && !sl.bFlying && !pPlayer->m_stats.onLadder;
}

// Who bled out stands up next to a teammate: on dry ground first (player 1 first; a swimmer
// can't shoot), else next to one who swims, else beside a teammate's vehicle and, players 2-4, into it. bNow: without such a teammate they stand up
// where they lie. False: nobody to come back to at the moment.
bool CCoopManager::BackToTeam(int nSlot, CPlayer *pPlayer, const char *szHow, bool bNow)
{
	SCoopPlayer &p = m_players[nSlot];
	int nTo = -1;
	IEntity *pVehicle = 0;
	for (int nPass = 0; nPass < 3 && nTo < 0; nPass++)
		for (int j = 0; j < COOP_MAX_PLAYERS && nTo < 0; j++)
		{
			CPlayer *pj = (j != nSlot && m_players[j].bActive && !m_players[j].bDowned) ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
			if (!pj || !pj->GetEntity() || !pj->IsAlive() || m_bHeld[j] || CoopNowhere(pj->GetEntity()))
				continue;
			IEntity *pV = pj->m_pVehicle ? pj->m_pVehicle->GetEntity() : (m_players[j].idRide ? GetEntity(m_players[j].idRide) : 0);
			if (nPass < 2 ? (!pV && CoopSteady(pj) && pj->IsSwimming() == (nPass == 1)) : (pV && !pV->IsGarbage() && stricmp(pV->GetEntityClassName(), "Paraglider") != 0))
			{
				nTo = j;
				pVehicle = pV;
			}
		}
	if (nTo < 0 && !bNow)
		return false;
	if (pPlayer->m_pVehicle)
	{
		// (they could not get out when they went down)
		char szLeave[96];
		_snprintf(szLeave, sizeof(szLeave), "if (Coop_LeaveVehicle) then Coop_LeaveVehicle(%d); end", (int)pPlayer->GetEntity()->GetId());
		RunScript(szLeave);
	}
	ReviveSlot(nSlot, pPlayer, szHow);
	if (nSlot == 0)
		m_nP1PosLevel = -1;   // the others stay where they are
	if (nTo < 0)
	{
		CoopTrack("P%d stands up where they lay: no teammate they could be put next to", nSlot + 1);
		return true;
	}
	IEntity *pMe = pPlayer->GetEntity(), *pMate = GetEntity(nTo == 0 ? GetP1Id() : m_players[nTo].id);
	Vec3 vTo;
	if (pVehicle)
	{
		// beside it (next to the seat is inside the vehicle), then in, a moment later
		if (FindFreeSpot(pVehicle, pMe, 90.0f, 2.6f, vTo) < 0 && FindFreeSpot(pVehicle, pMe, -90.0f, 2.6f, vTo) < 0)
		{
			float fA = DEG2RAD(pVehicle->GetAngles().z) + (nSlot & 1 ? 0.0f : gf_PI);
			vTo = pVehicle->GetPos() + Vec3(3.0f * cry_cosf(fA), 3.0f * cry_sinf(fA), 1.0f);
		}
		pMe->SetPos(vTo);
		pMe->SetAngles(Vec3(0, 0, pMate->GetAngles().z));
		BoardAfterRevive(nSlot, pVehicle->GetId());
	}
	else
		PlaceNextTo(pPlayer, pMate, vTo);
	p.vDownPos = vTo;
	if (nSlot > 0)
		p.cmd.SetDeltaAngles(Vec3(0, 0, pMate->GetAngles().z));
	_snprintf(m_szNotice, sizeof(m_szNotice), "%s is back, next to %s", PlayerName(nSlot).c_str(), PlayerName(nTo, true).c_str());
	m_fNoticeTime = Now(); m_nNoticeSlot = -1;
	CoopTrack("P%d is back (%s): next to P%d%s%s at %.1f %.1f %.1f", nSlot + 1, szHow, nTo + 1, pVehicle ? " by " : "", pVehicle ? pVehicle->GetName() : "", vTo.x, vTo.y, vTo.z);
	return true;
}

// Hit high up in the air. Falling: the body drifts, its place is where it comes to lie. Lying:
// with nobody who could walk there (the foot of a cliff, out at sea) it is laid next to the
// nearest teammate who stands; while all of them fly or swim, it waits for the first who lands.
// True: the body falls or was moved, nothing else to do with it now.
bool CCoopManager::SettleFallen(int nSlot, CPlayer *pPlayer, const Vec3 &vMin, const Vec3 &vMax, float fSpeed)
{
	SCoopPlayer &p = m_players[nSlot];
	IEntity *pEnt = pPlayer->GetEntity();
	Vec3 vBody((vMin.x + vMax.x) * 0.5f, (vMin.y + vMax.y) * 0.5f, vMin.z);
	if (p.bFalls)
	{
		float fSurface = 0, fZ = 0;
		bool bLate = Now() - p.fBodyAt > 20.0f;
		bool bWet = OverWater(vBody, pEnt, fSurface) && vBody.z < fSurface + 0.3f;
		bool bGround = FloorUnder(Vec3(vBody.x, vBody.y, vMax.z), vMax.z - vMin.z + 0.6f, pEnt, fZ, true);
		if (BodyRests(nSlot))
			bGround = true;       // (on a deck or a lift)
		if (!bWet && !bGround && !bLate)
			return true;
		if (!bWet && !bLate && (fSpeed < 0 || fSpeed > 1.5f))
			return false;     // (down, but still rolling: UpdateLimpBody brakes it)
		Vec3 vFloor;
		p.vDownPos = bWet ? Vec3(vBody.x, vBody.y, fSurface - 0.4f) : (FindFloorNear(vBody, nSlot, vFloor) ? vFloor : vBody);
		p.bFalls = false;
		p.bFarOff = true;
		CoopTrack("P%d fell for %.1f s, lies %s at %.1f %.1f %.1f, place for the revive %.1f %.1f %.1f", nSlot + 1, Now() - p.fBodyAt, bWet ? "in the water" : (bGround ? "on the ground" : "NOT on any ground"),
			vBody.x, vBody.y, vBody.z, p.vDownPos.x, p.vDownPos.y, p.vDownPos.z);
		p.fDownedTime = Now();   // (nobody could help during the fall)
	}
	if (p.bBledOut)
	{
		p.bFarOff = false;
		return false;
	}
	int nTo = -1;
	float fBest = 1e9f;
	for (int j = 0; j < COOP_MAX_PLAYERS; j++)
	{
		CPlayer *pj = (j != nSlot && m_players[j].bActive && !m_players[j].bDowned) ? GetPlayer(j == 0 ? GetP1Id() : m_players[j].id) : 0;
		if (!pj || !pj->GetEntity() || !pj->IsAlive() || m_bHeld[j] || CoopNowhere(pj->GetEntity()) || IsHighUp(pj))
			continue;
		IEntity *pV = pj->m_pVehicle ? pj->m_pVehicle->GetEntity() : (m_players[j].idRide ? GetEntity(m_players[j].idRide) : 0);
		if (pV && stricmp(pV->GetEntityClassName(), "Paraglider") == 0)
			continue;
		Vec3 vD = pj->GetEntity()->GetPos() - p.vDownPos;
		float fFlat = sqrtf(vD.x * vD.x + vD.y * vD.y);
		if (fFlat < 60.0f && fabsf(vD.z) < 10.0f)
		{
			p.bFarOff = false;
			CoopTrack("P%d lies %.0f m from P%d: near enough", nSlot + 1, fFlat, j + 1);
			return false;
		}
		if (!pV && !pj->IsSwimming() && CoopSteady(pj) && vD.Length() < fBest)
		{
			fBest = vD.Length();
			nTo = j;
		}
	}
	if (nTo < 0)
		return false;
	Vec3 vTo, vFrom = p.vDownPos;
	PlaceNextTo(pPlayer, GetEntity(nTo == 0 ? GetP1Id() : m_players[nTo].id), vTo);
	if (nSlot == 0)
		m_nP1PosLevel = -1;
	p.vDownPos = vTo;
	p.bFarOff = p.bSlideStopped = false;
	p.fDownedTime = p.fBodyAt = Now();     // (a new body: it falls down there once more)
	p.nBodyFixes = 0;
	MakeLimp(pEnt, true);
	_snprintf(m_szNotice, sizeof(m_szNotice), "%s fell out of reach: now next to %s", PlayerName(nSlot).c_str(), PlayerName(nTo, true).c_str());
	m_szNotice[sizeof(m_szNotice) - 1] = 0;
	m_fNoticeTime = Now(); m_nNoticeSlot = -1;
	CoopTrack("P%d fell to %.1f %.1f %.1f, %.0f m from the nearest teammate: laid next to P%d at %.1f %.1f %.1f", nSlot + 1, vFrom.x, vFrom.y, vFrom.z, fBest, nTo + 1, vTo.x, vTo.y, vTo.z);
	return true;
}

// A checkpoint: the game does not save a limp body at all, and a save without player 1
// cannot be loaded again (the game stops with "player id NOT FOUND"). So whoever is down or
// out is up again at a checkpoint, as in other co-op games. False: nobody is up, the last
// checkpoint is about to be loaded: nothing is saved.
bool CCoopManager::ReviveForSave()
{
	if (!IsCoopOn())
		return true;
	int nUp = 0, nDown = 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		CPlayer *pi = m_players[i].bActive ? GetPlayer(i == 0 ? GetP1Id() : m_players[i].id) : 0;
		if (!pi || !pi->IsAlive())
			continue;
		if (m_players[i].bDowned)
			nDown++;
		else
			nUp++;
	}
	if (!nDown)
		return true;
	if (!nUp || m_fRestartAt > 0)
	{
		CoopTrack("checkpoint not saved: %s", nUp ? "the last one is about to be loaded" : "nobody is up");
		return false;
	}
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		CPlayer *pi = (p.bActive && p.bDowned) ? GetPlayer(i == 0 ? GetP1Id() : p.id) : 0;
		if (!pi || !pi->IsAlive())
			continue;
		if (p.bBledOut)
			BackToTeam(i, pi, "checkpoint", true);
		else
			ReviveSlot(i, pi, "checkpoint");
	}
	strncpy(m_szNotice, "Checkpoint: everyone is back up", sizeof(m_szNotice) - 1);
	m_fNoticeTime = Now(); m_nNoticeSlot = -1;
	return true;
}

// Deep water below (or around) a place, with no deck, pier or boat in between.
bool CCoopManager::OverWater(const Vec3 &vPos, IEntity *pMe, float &fSurface)
{
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	if (!p3D)
		return false;
	Vec3 v = vPos;
	fSurface = p3D->GetWaterLevel(&v);
	if (p3D->GetTerrainElevation(v.x, v.y) > fSurface - 1.0f || v.z > fSurface + 4.0f)
		return false;
	if (v.z <= fSurface)
		return true;
	IPhysicalWorld *pWorld = m_pGame->GetSystem()->GetIPhysicalWorld();
	ray_hit hit;
	return !pWorld || !pWorld->RayWorldIntersection(vectorf(v + Vec3(0, 0, 0.3f)), vectorf(Vec3(0, 0, fSurface - v.z - 0.3f)),
		ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable, &hit, 1, pMe ? pMe->GetPhysics() : 0);
}

// Close enough to revive: next to the body, or where they went down. In deep
// water nobody can stand there and a boat drifts on: from a boat or swimming,
// 9 m is enough (Fort, b186: down 3 to 6 m from the Zodiac, out of reach).
// From a seat 7 m: who goes down in a vehicle is put beside it, and USE took the
// others out instead, at a place just about out of reach (Fort beach, b191).
// A revive that has started gets 2 m more, so a small move does not end it.
bool CCoopManager::InReviveReach(int nBy, IEntity *pDowned, const SCoopPlayer &d, bool bBusy)
{
	CPlayer *pBy = GetPlayer(nBy == 0 ? GetP1Id() : m_players[nBy].id);
	if (!pBy)
		return false;
	Vec3 vR = pBy->GetEntity()->GetPos();
	float fRange = kReviveRange, fZTol = 1.5f, fSurface = 0;
	if (pBy->m_pVehicle || m_players[nBy].idRide)
	{
		fRange = 7.0f;
		fZTol = 3.5f;
	}
	if (OverWater(d.vDownPos, pDowned, fSurface))
	{
		fRange = 9.0f;
		fZTol = 5.0f;
	}
	if (bBusy)
	{
		fRange += 2.0f;
		fZTol += 1.5f;     // (both slide down a slope, Pier b280: 2.4 m apart and lost at 20%)
	}
	Vec3 vMin, vMax, vBody = pDowned->GetPos();
	if (CoopBodyBox(pDowned, vMin, vMax))   // (the entity itself sinks with the body's hips)
		vBody = Vec3((vMin.x + vMax.x) * 0.5f, (vMin.y + vMax.y) * 0.5f, vMin.z);
	Vec3 vA = vR - vBody, vB = vR - d.vDownPos;
	return (vA.x*vA.x + vA.y*vA.y <= fRange * fRange && fabsf(vA.z) < fZTol) ||
		(vB.x*vB.x + vB.y*vB.y <= fRange * fRange && fabsf(vB.z) < fZTol);
}

bool CCoopManager::ReviveTargetNear(int nSlot)
{
	if (nSlot < 0 || nSlot >= COOP_MAX_PLAYERS || !m_players[nSlot].bActive || m_players[nSlot].bDowned)
		return false;
	IEntity *pMe = GetEntity(nSlot == 0 ? GetP1Id() : m_players[nSlot].id);
	if (!pMe)
		return false;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &d = m_players[i];
		if (i == nSlot || !d.bActive || !d.bDowned || d.bBledOut)
			continue;
		IEntity *pD = GetEntity(i == 0 ? GetP1Id() : d.id);
		if (!pD)
			continue;
		if (InReviveReach(nSlot, pD, d, d.nReviver == nSlot))
			return true;
	}
	return false;
}

void CCoopManager::UpdateRevive(float fFrameTime)
{
	CheckRevivedWeapons();
	// Each player helps one teammate at a time (two bodies side by side, USE revived both).
	for (int j = 0; j < COOP_MAX_PLAYERS; j++)
		m_nReviveTarget[j] = PickReviveTarget(j);
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &d = m_players[i];
		if (!d.bActive || !d.bDowned || d.bBledOut)
		{
			d.nReviver = d.nHelperNear = -1;
			continue;
		}
		CPlayer *pDowned = GetPlayer(i == 0 ? GetP1Id() : d.id);
		if (!pDowned)
			continue;

		bool bReviving = false;
		const int nWas = d.nReviver;
		d.nReviver = d.nHelperNear = -1;
		for (int j = 0; j < COOP_MAX_PLAYERS; j++)
		{
			SCoopPlayer &r = m_players[j];
			if (j == i || !r.bActive || r.bDowned)
				continue;
			CPlayer *pRescuer = GetPlayer(j == 0 ? GetP1Id() : r.id);
			if (!pRescuer || !pRescuer->IsAlive())
				continue;
			// Next to the body, or where they went down.
			if (!InReviveReach(j, pDowned->GetEntity(), d, nWas == j))
				continue;
			if (d.nHelperNear < 0)
				d.nHelperNear = j;
			// Hold USE: RB on a controller (START held opens the pause menu), the use key (F) on the keyboard.
			bool bUse = false;
			if (r.nPad >= 0)
			{
				const SCoopPadState &rp = m_input.GetPad(r.nPad);
				if (rp.connected && rp.Held(PadBind(j, COOP_ACT_USE)))
					bUse = true;
			}
			if (r.bRemote && CoopNetUseHeld(j))
				bUse = true;
			if (j == 0)
			{
				IInput *pIn = m_pGame->GetSystem()->GetIInput();
				if (pIn && KeyHeldFor(ACTION_USE))
					bUse = true;
				if (m_pGame->m_pClient && m_pGame->m_pClient->m_PrevPlayerProcessingCmd.CheckAction(ACTION_USE))
					bUse = true;
			}
			if (bUse && !bReviving && m_nReviveTarget[j] == i)
			{
				bReviving = true;
				d.nReviver = j;
			}
		}

		if (bReviving)
		{
			if (d.fReviveProgress <= 0.0f && d.nReviver >= 0)
				CoopTrack("P%d reviving P%d", d.nReviver + 1, i + 1);
			d.fReviveProgress += fFrameTime / max(0.5f, coop_revive_time->GetFVal());
			if (d.fReviveProgress >= 1.0f)
			{
				char szHow[32];
				_snprintf(szHow, sizeof(szHow), "revived by P%d", d.nReviver + 1);
				int nBy = d.nReviver;
				float fSurface = 0;
				bool bWet = OverWater(d.vDownPos, pDowned->GetEntity(), fSurface);
				ReviveSlot(i, pDowned, szHow);
				CountStat(nBy, "revive");
				// from a boat: pulled in, on a free place
				CPlayer *pBy = GetPlayer(nBy == 0 ? GetP1Id() : m_players[nBy].id);
				IEntity *pBoat = (pBy && pBy->m_pVehicle) ? pBy->m_pVehicle->GetEntity() : (m_players[nBy].idRide ? GetEntity(m_players[nBy].idRide) : 0);
				if (bWet && pBoat)
					BoardAfterRevive(i, pBoat->GetId());
			}
		}
		else
		{
			if (nWas >= 0)
			{
				IEntity *pWas = GetEntity(nWas == 0 ? GetP1Id() : m_players[nWas].id);
				CoopTrack("P%d stopped reviving P%d at %d%%: %s, %.1f m away", nWas + 1, i + 1, (int)(d.fReviveProgress * 100),
					d.nHelperNear == nWas ? "button let go" : "out of reach or down", pWas ? (pWas->GetPos() - pDowned->GetEntity()->GetPos()).Length() : -1.0f);
			}
			d.fReviveProgress = max(0.0f, d.fReviveProgress - fFrameTime * 0.5f);
		}
	}
}

float CCoopManager::GetEnemyHealthScale() const
{
	if (!IsCoopOn() || m_bGuest)
		return 1.0f;
	int nPlayers = GetPlayerCount();
	if (nPlayers < 2)
		return 1.0f;
	int nLevel = coop_enemy_health->GetIVal();
	float fBase = (nLevel <= 0) ? 1.0f : (nLevel == 1 ? 1.5f : 2.0f);
	return fBase + 0.25f * (nPlayers - 2);
}

//////////////////////////////////////////////////////////////////////
// Rendering.
//////////////////////////////////////////////////////////////////////
bool CCoopManager::IsSplitActive()
{
	if (!IsCoopOn() || !m_pGame->m_pClient || m_pGame->m_bMenuOverlay)
		return false;
	if (m_pGame->m_pClient->m_CameraParams && m_pGame->m_pClient->m_CameraParams->nCameraId)
		return false;   // cutscenes are full screen
	int nViews = 0, nRemote = 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		EntityId id = (i == 0) ? GetP1Id() : m_players[i].id;
		if (m_players[i].bActive && GetPlayer(id))
		{
			if (m_players[i].bRemote)
				nRemote++;
			else
				nViews++;
		}
	}
	// (teammates on other PCs: one view, drawn the co-op way)
	return nViews > 1 || (nViews == 1 && nRemote > 0);
}

// Alt-tab: the renderer may lose and reset its device at any frame start, and
// each extra view starts a frame. Build 122 crashed in the renderer on an
// alt-tab, so while the game window is not in front only one full view is drawn.
bool CCoopManager::CanRenderSplit()
{
	IRenderer *pR = m_pGame->GetSystem()->GetIRenderer();
	HWND hW = pR ? (HWND)pR->GetHWND() : 0;
	bool bOk = hW && !IsIconic(hW) && (GetForegroundWindow() == hW || (coop_split_unfocused && coop_split_unfocused->GetIVal()));
	static bool s_bWasOk = true;
	if (bOk != s_bWasOk)
	{
		s_bWasOk = bOk;
		CoopTrack("game window %s: %s", bOk ? "in front again" : "not in front (alt-tab)", bOk ? "split views back" : "one full view until it is back");
	}
	return bOk;
}

// F7: one block in coop_tracker.log with every player's state, for bug reports
// ("SNAPSHOT 3 ... press F7 when you see the bug, then send coop_tracker.log").
void CCoopManager::TrackerSnapshot(const char *szWhy)
{
	static int s_nSnap = 0;
	s_nSnap++;
	CoopTrack("===== SNAPSHOT %d (%s): level %s, split %s, %d players, cheats %s =====", s_nSnap, szWhy,
		m_pGame->GetLevelName() ? m_pGame->GetLevelName() : "?", IsSplitActive() ? "on" : "off", GetPlayerCount(),
		(coop_test_cheats && coop_test_cheats->GetIVal()) ? "ON" : "OFF");
	{
		// what lamps and a dark picture depend on
		static const char *s_szLight[] = { "r_Scissor", "e_dynamic_light_exact_vis_test", "e_dynamic_light", "e_brightness", "r_Brightness", "r_Contrast", "r_Gamma", 0 };
		string szLight;
		IConsole *pCon = m_pGame->GetSystem()->GetIConsole();
		for (int k = 0; s_szLight[k]; k++)
		{
			ICVar *pV = pCon ? pCon->GetCVar(s_szLight[k]) : 0;
			if (pV)
				szLight += string(" ") + s_szLight[k] + "=" + pV->GetString();
		}
		CoopTrack("  light:%s, cutscene %s", szLight.c_str(), IsCutscene() ? "yes" : "no");
	}
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		if (!p.bActive)
			continue;
		EntityId id = (i == 0) ? GetP1Id() : p.id;
		CPlayer *pP = GetPlayer(id);
		IEntity *pE = pP ? pP->GetEntity() : 0;
		if (!pE)
		{
			CoopTrack("  P%d: no body (entity %d)", i + 1, (int)id);
			continue;
		}
		Vec3 v = pE->GetPos(), a = pE->GetAngles();
		ICryCharInstance *pFP = pE->GetCharInterface() ? pE->GetCharInterface()->GetCharacter(1) : 0;
		ICryCharInstance *pBody = pE->GetCharInterface() ? pE->GetCharInterface()->GetCharacter(0) : 0;
		IEntity *pVeh = pP->m_pVehicle ? pP->m_pVehicle->GetEntity() : 0;
		IEntity *pRide = p.idRide ? GetEntity(p.idRide) : 0;
		CoopTrack("  P%d '%s' at %.1f %.1f %.1f facing %.0f pitch %.0f | health %d armor %d stamina %.0f | stance %s%s%s | %s",
			i + 1, pE->GetName(), v.x, v.y, v.z, a.z, a.x, pP->m_stats.health, pP->m_stats.armor, pP->m_stats.stamina,
			pP->m_stats.prone ? "prone" : (pP->m_stats.crouch ? "crouch" : "stand"), pP->m_bSwimming ? " swimming" : "",
			p.bDowned ? " DOWNED" : "", pP->IsAlive() ? "alive" : "DEAD");
		CoopTrack("  P%d weapon %d clip %d ammo %d | first person %d, fp weapon shown %d (char %s), body %s | aim %d zoom %.2f binoc %d heat %d",
			i + 1, pP->GetSelectedWeaponId(), pP->m_stats.ammo_in_clip, pP->m_stats.ammo, pP->m_bFirstPerson ? 1 : 0,
			pP->m_stats.drawfpweapon ? 1 : 0, pFP ? ((pFP->GetFlags() & CS_FLAG_DRAW_MODEL) ? "drawn" : "hidden") : "none",
			pBody ? ((pBody->GetFlags() & CS_FLAG_DRAW_MODEL) ? "drawn" : "hidden") : "none",
			p.bAiming ? 1 : 0, p.fZoom, p.bBinoc ? 1 : 0, p.bHeat ? 1 : 0);
		CoopTrack("  P%d vehicle %s (seat state %d) riding %s mounted gun %s pad %d",
			i + 1, pVeh ? pVeh->GetName() : "-", (int)pP->m_stats.inVehicleState, pRide ? pRide->GetName() : "-",
			pP->m_pMountedWeapon ? pP->m_pMountedWeapon->GetName() : "-", p.nPad);
	}
	RunScript("if (Game.CoopTrack and ClientStuff and ClientStuff.vlayers) then local s = \"\";"
		" for i, n in {\"WeaponScope\", \"Binoculars\", \"HeatVision\", \"NightVision\", \"SmokeBlur\"} do if (ClientStuff.vlayers:IsActive(n)) then s = s..\" \"..n; end; end;"
		" if (s == \"\") then s = \" none\"; end; Game:CoopTrack(\"  P1 screen layers:\"..s); end;");
	_snprintf(m_szNotice, sizeof(m_szNotice), "SNAPSHOT %d saved to coop_tracker.log", s_nSnap);
	m_fNoticeTime = Now(); m_nNoticeSlot = -1;
}

// 2 players: top and bottom (or side by side). 3 players: P1 on top, 2 and 3 below. 4 players: quarters.
void CCoopManager::GetViewRect(int nView, int nViews, SCoopRect &rc)
{
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	int W = pRenderer->GetWidth(), H = pRenderer->GetHeight();
	int hw = W / 2, hh = H / 2;
	if (nViews <= 1)
	{
		rc.x = 0; rc.y = 0; rc.w = W; rc.h = H;
	}
	else if (nViews == 2)
	{
		if (coop_layout->GetIVal() == 1)
		{
			rc.x = nView ? hw : 0; rc.y = 0; rc.w = nView ? W - hw : hw; rc.h = H;
		}
		else
		{
			rc.x = 0; rc.y = nView ? hh : 0; rc.w = W; rc.h = nView ? H - hh : hh;
		}
	}
	else if (nViews == 3)
	{
		if (nView == 0) { rc.x = 0; rc.y = 0; rc.w = W; rc.h = hh; }
		else { rc.x = (nView == 1) ? 0 : hw; rc.y = hh; rc.w = (nView == 1) ? hw : W - hw; rc.h = H - hh; }
	}
	else
	{
		rc.x = (nView & 1) ? hw : 0;
		rc.y = (nView & 2) ? hh : 0;
		rc.w = (nView & 1) ? W - hw : hw;
		rc.h = (nView & 2) ? H - hh : hh;
	}
}

// Makes "my player" (client id and the scripts' _localplayer) point at this player,
// so the HUD, radar and first-person drawing follow the view being drawn.
void CCoopManager::SetActiveLocalPlayer(EntityId id)
{
	CXClient *pClient = m_pGame->m_pClient;
	if (!pClient || pClient->m_wPlayerID == id)
		return;
	if (!m_bLocalSwapped)
		m_idRealP1 = pClient->m_wPlayerID;
	m_bLocalSwapped = (id != m_idRealP1);
	pClient->m_wPlayerID = id;

	// Each player has their own first-person weapons: the weapon classes give
	// out the active player's ones.
	int nSlot = m_bLocalSwapped ? GetSlotOfEntity(id) : 0;
	if (nSlot < 0)
		nSlot = 0;
	CWeaponSystemEx *pWS = m_pGame->GetWeaponSystemEx();
	if (pWS)
	{
		for (unsigned int i = 0; i < pWS->GetNumWeaponClasses(); i++)
		{
			CWeaponClass *pWC = pWS->GetWeaponClass(i);
			if (pWC)
				pWC->SetCoopSlot(nSlot);
		}
	}
	IEntity *pEnt = GetEntity(id);
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	if (pEnt)
		pSS->SetGlobalValue("_localplayer", pEnt->GetScriptObject());
	pSS->SetGlobalValue("g_CoopLocalSlot", nSlot + 1);   // (scope and binocular questions, CoopLevel.lua)
}

EntityId CCoopManager::GetActivePlayerId() const
{
	return m_pGame->m_pClient ? m_pGame->m_pClient->m_wPlayerID : INVALID_WID;
}

EntityId CCoopManager::BeginPartnerScope(EntityId id)
{
	CXClient *pClient = m_pGame->m_pClient;
	if (!pClient || m_bRenderingViews || !IsCoopOn() || !IsLocalPlayer(id))
		return INVALID_WID;
	EntityId idPrev = pClient->m_wPlayerID;
	if (idPrev == id)
		return INVALID_WID;
	SetActiveLocalPlayer(id);
	return idPrev;
}

void CCoopManager::EndPartnerScope(EntityId idPrev)
{
	if (idPrev != INVALID_WID)
		SetActiveLocalPlayer(idPrev);
}

void CCoopManager::GetScreenSize(IRenderer *pRenderer, int &w, int &h)
{
	w = ScreenWidth(pRenderer);
	h = ScreenHeight(pRenderer);
}

//////////////////////////////////////////////////////////////////////
// The HUD's use text (Hud.label, "Press USE to ...") is set by the use trigger a
// player stands in and drawn once by the HUD. Find whose it is, so it shows in
// that player's view only.
//////////////////////////////////////////////////////////////////////
// What one of the game's scripts, run as this player 2-4, just told them (Coop_CallAsSlot in
// CoopLevel.lua): each has their own, so everybody at the same car reads it.
const char *CCoopManager::ScriptLabel(int nSlot)
{
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	char szText[32], szTime[32];
	sprintf(szText, "g_CoopLabelText%d", nSlot + 1);
	sprintf(szTime, "g_CoopLabelTime%d", nSlot + 1);
	const char *sz = 0;
	float fTime = -100.0f, fNowLua = 0.0f;
	if (nSlot <= 0 || !pSS || !pSS->GetGlobalValue(szText, sz) || !sz || !sz[0] || !CoopGetNumber(pSS, szTime, fTime) || !CoopGetNumber(pSS, "_time", fNowLua))
		return 0;
	return fNowLua >= fTime && fNowLua - fTime < 0.25f ? sz : 0;
}

void CCoopManager::FindHudLabelOwner()
{
	m_bHudLabel = false;
	m_idHudLabelOwner = INVALID_WID;
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	if (!pSS)
		return;
	_SmartScriptObject soHud(pSS, true);
	const char *szLabel = 0;
	if (!pSS->GetGlobalValue("Hud", soHud) || !soHud->GetValue("label", szLabel) || !szLabel || !szLabel[0])
		return;
	m_bHudLabel = true;
	m_szHudLabel = szLabel;

	IEntityIt *pIt = m_pGame->GetSystem()->GetIEntitySystem()->GetEntityIterator();
	if (!pIt)
		return;
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		IScriptObject *pSO = pE->GetScriptObject();
		if (!pSO)
			continue;
		_SmartScriptObject soWho(pSS, true), soProps(pSS, true);
		const char *szText = 0;
		if (!pSO->GetValue("Who", soWho) || !pSO->GetValue("Properties", soProps) ||
			!soProps->GetValue("TextInstruction", szText) || !szText || strcmp(szText, szLabel) != 0)
			continue;
		int nId = 0;
		if (!soWho->GetValue("id", nId))
			continue;
		if (GetSlotOfEntity((EntityId)nId) >= 0)
		{
			m_idHudLabelOwner = (EntityId)nId;
			break;
		}
	}
	pIt->Release();
}

// Files an entity for drawing by where its body stands. The engine takes the camera's
// place instead for everybody who is in first person (ERF_DONOTCHECKVIS and a gun
// drawn near), whoever's camera that is: a teammate outside ended up in the room of the
// player looking, missing there or lit like that room.
static void RegisterByBody(I3DEngine *p3D, IEntity *pEnt)
{
	const bool bNear = (pEnt->GetRndFlags() & ERF_DONOTCHECKVIS) != 0;
	if (bNear)
		pEnt->SetRndFlags(ERF_DONOTCHECKVIS, false);
	p3D->RegisterEntity(pEnt);
	if (bNear)
		pEnt->SetRndFlags(ERF_DONOTCHECKVIS, true);
}

// The 3D engine files a first-person player under the vis area of the camera
// that was current when the player moved, which for players 2-4 is player 1's.
// Their own view then skipped them (and their weapon) when player 1's area was
// out of sight. Before each view its player is filed again with its own camera.
//
// Outdoors a player goes into the ground square (64 m) they stand in, and that goes
// wrong with more than one view: the engine draws a square's people and things BEFORE
// it works out how far the square is from this camera, so it goes by the distance of
// the last view that had the square in sight. With player 2 looking at player 1's place
// from 200 m, everything there counted as 200 m away in player 1's own view too, too
// far to be drawn: no gun, no arms (and see NearThings). The engine has one list
// without a distance, for things drawn right at the camera; the view's own player
// goes there.
void CCoopManager::ReregisterForView(IEntity *pEnt, const CCamera &cam)
{
	I3DEngine *p3D = m_pGame->GetSystem()->GetI3DEngine();
	if (!p3D || !pEnt)
		return;
	p3D->SetCamera(cam, false);
	if (!p3D->UnRegisterEntity(pEnt))
		return;
	CPlayer *pP = GetPlayer(pEnt->GetId());
	ICryCharInstance *pBody = pEnt->GetCharInterface() ? pEnt->GetCharInterface()->GetCharacter(0) : 0;
	if (pBody && pP && pP->m_bFirstPerson && !pP->m_pVehicle && (!coop_near_draw || (coop_near_draw->GetIVal() & 1)))
	{
		const int nFlags = pBody->GetFlags();
		pBody->SetFlags(nFlags | CS_FLAG_DRAW_MODEL | CS_FLAG_DRAW_NEAR);
		p3D->RegisterEntity(pEnt);
		pBody->SetFlags(nFlags);
	}
	else
		p3D->RegisterEntity(pEnt);
}

// The same for everybody and everything else near this view's camera (see above):
// enemies, teammates, vehicles and things flickered or were gone while another player
// looked there from far away. For this one view, what is within its normal sight
// distance may be seen from ten times as far, so the wrong distance does no harm.
static std::vector<std::pair<EntityId, unsigned char> > s_nearThings;

void CCoopManager::NearThings(int nSlot, const CCamera &cam)
{
	s_nearThings.clear();
	if (coop_near_draw && !(coop_near_draw->GetIVal() & 2))
		return;
	// only with another player's camera (of the last second) somewhere else
	Vec3 vFar[COOP_MAX_PLAYERS];
	int nFar = 0;
	const Vec3 vCam = cam.GetPos();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		if (i == nSlot || !m_players[i].bActive || !s_dwLastCamAt[i] || GetTickCount() - s_dwLastCamAt[i] > 1000)
			continue;
		Vec3 v = s_vLastCam[i] - vCam;
		if (v.x * v.x + v.y * v.y > 20.0f * 20.0f)
			vFar[nFar++] = s_vLastCam[i];
	}
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	if (!nFar || !pES)
		return;
	const float fZoom = 0.05f + 0.95f * (RAD2DEG(cam.GetFov()) / 90.0f);   // (as the engine does it)
	int nSaved = 0, nStill = 0;
	IEntityItPtr pIt = pES->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		if (!pE->m_pSector || pE->m_pVisArea || pE->ucViewDistRatio == 255 || pE->IsGarbage() || pE->IsHidden())
			continue;
		const Vec3 vAt = (pE->m_vWSBoxMin + pE->m_vWSBoxMax) * 0.5f;
		const float dx = vAt.x - vCam.x, dy = vAt.y - vCam.y;
		const float fMax = pE->GetMaxViewDist(), fNear = fMax * 0.83f;   // (beyond that the engine fades things out)
		if ((dx * dx + dy * dy) * fZoom * fZoom > fNear * fNear)
			continue;
		s_nearThings.push_back(std::make_pair(pE->GetId(), pE->ucViewDistRatio));
		pE->SetViewDistUnlimited();
		for (int i = 0; i < nFar; i++)
		{
			const float fx = vAt.x - vFar[i].x, fy = vAt.y - vFar[i].y;
			const float fD = sqrtf(fx * fx + fy * fy);
			if (fD > fMax)
			{
				nSaved++;
				if (fD > pE->GetMaxViewDist())
					nStill++;
				break;
			}
		}
	}
	// Tracker, every 10 seconds
	static DWORD s_dwLogAt[COOP_MAX_PLAYERS];
	static int s_nMost[COOP_MAX_PLAYERS], s_nMostStill[COOP_MAX_PLAYERS];
	s_nMost[nSlot] = max(s_nMost[nSlot], nSaved);
	s_nMostStill[nSlot] = max(s_nMostStill[nSlot], nStill);
	if (s_nMost[nSlot] && GetTickCount() - s_dwLogAt[nSlot] >= 10000)
	{
		s_dwLogAt[nSlot] = GetTickCount();
		CoopTrack("near: up to %d people and things near P%d could vanish when a player far away looks there; %d of them are too small for the cure at this distance", s_nMost[nSlot], nSlot + 1, s_nMostStill[nSlot]);
		s_nMost[nSlot] = s_nMostStill[nSlot] = 0;
	}
}

void CCoopManager::NearThingsBack()
{
	for (size_t i = 0; i < s_nearThings.size(); i++)
		if (IEntity *pE = GetEntity(s_nearThings[i].first))
			pE->ucViewDistRatio = s_nearThings[i].second;
	s_nearThings.clear();
}

void CCoopManager::RenderView(int nSlot, const SCoopRect &rc, bool bFirst, bool bUpdateHud)
{
	ISystem *pSystem = m_pGame->GetSystem();
	IRenderer *pRenderer = pSystem->GetIRenderer();
	EntityId id = (nSlot == 0) ? m_players[0].id : m_players[nSlot].id;
	IEntity *pEnt = GetEntity(id);
	if (!pEnt)
		return;

	static const char *s_szStep[COOP_MAX_PLAYERS] = { "drawing player 1's view", "drawing player 2's view", "drawing player 3's view", "drawing player 4's view" };
	COOP_STEP(s_szStep[nSlot & 3]);
	SetActiveLocalPlayer(id);

	// The first-person weapon shown for this player is their own copy. A partner
	// who got their weapon before the copies existed (the first load) still held
	// player 1's, drawn out of place until the next weapon change.
	{
		CPlayer *pP = GetPlayer(id);
		CWeaponClass *pW = (pP && !pP->m_pVehicle) ? pP->GetSelectedWeapon() : 0;
		IEntityCharacter *pCI = pEnt->GetCharInterface();
		if (pW && pCI)
		{
			ICryCharInstance *pWant = pW->GetCoopCharacter(nSlot);
			ICryCharInstance *pHas = pCI->GetCharacter(1);
			if (pWant && pHas && pHas != pWant)
			{
				pCI->SetCharacter(1, pWant);
				static int s_nLogged = 0;
				if (s_nLogged++ < 8)
					CryLogAlways("[Coop] P%d first-person weapon set to their own copy", nSlot + 1);
			}
		}
		// Each view's first-person weapon shown or hidden by its own player's
		// setting: the draw flag sits on the character, and another player's
		// scope, glider or vehicle (or a shared character) hid it in this view too
		// (build 127: P1 sniping hid P2's gun, P1's arms gone after the glider).
		if (pP && pCI && pCI->GetCharacter(1) && pP->m_bFirstPerson && !pP->m_pVehicle && !pP->m_pMountedWeapon && pP->GetSelectedWeaponId() >= 0)
			pEnt->DrawCharacter(1, pP->m_stats.drawfpweapon ? CS_FLAG_DRAW_NEAR : 0);
	}

	// Players 2-4 looking through a scope: their view's weapon and arms are not
	// drawn, and the scripts know it (the scope picture, no crosshair).
	CPlayer *pScoped = GetPlayer(id);
	const bool bScoped = IsScoped(nSlot, pScoped);
	const bool bGunShown = bScoped && pScoped->m_stats.drawfpweapon;
	if (bGunShown)
	{
		pScoped->m_stats.drawfpweapon = false;
		pEnt->DrawCharacter(1, 0);
	}
	// (compiled each time it runs: only when something changed, and once a second for a new level's tables)
	static int s_nLayers[COOP_MAX_PLAYERS];
	static float s_fLayers[COOP_MAX_PLAYERS];
	const int nLayers = 4 + (bScoped ? 1 : 0) + (m_players[nSlot].bBinoc ? 2 : 0) + (bScoped ? 8 * ScopeStep(nSlot, pScoped) : 0);
	const float fLayersAgo = CoopSeconds() - s_fLayers[nSlot];
	if (s_nLayers[nSlot] != nLayers || fLayersAgo > 1.0f || fLayersAgo < 0)
	{
		s_nLayers[nSlot] = nLayers;
		s_fLayers[nSlot] = CoopSeconds();
		char szLayers[240];
		_snprintf(szLayers, sizeof(szLayers), "if (Coop_SetViewLayers) then Coop_SetViewLayers(%d, %d, %d, %d); end",
			nSlot + 1, bScoped ? 1 : 0, m_players[nSlot].bBinoc ? 1 : 0, bScoped ? ScopeStep(nSlot, pScoped) : 1);
		szLayers[sizeof(szLayers) - 1] = 0;
		RunScript(szLayers);
	}

	// A new frame id for each extra view, so the engine draws everything again.
	if (!bFirst)
		pSystem->RenderBegin();

	s_viewport = rc;
	s_bViewportOverride = true;
	pRenderer->SetViewport(rc.x, rc.y, rc.w, rc.h);

	IEntityCamera *pEntCam = pEnt->GetCamera();
	if (pEntCam)
	{
		CCamera cam = pEntCam->GetCamera();
		CPlayer *pPlayer = GetPlayer(id);
		if (pPlayer)
			cam.SetAngle(cam.GetAngles() + pPlayer->m_vShake);
		// Down: the camera stays on the limp body's head and looks where the
		// player looks (their command's view angles; the body is not turned).
		Vec3 vHead;
		bool bOwnLook = false;
		if (pPlayer && m_players[nSlot].bDowned && m_players[nSlot].bRagdoll && pPlayer->CoopGetHeadPos(vHead))
		{
			cam.SetPos(vHead);
			bOwnLook = true;
		}
		else if (pPlayer && nSlot == 0 && CoopNetP1Rides() && GetEntity(m_players[0].idRide))
		{
			// (online: at the sitting body's eyes, or around the vehicle after F1)
			Vec3 vEye;
			CoopNetRideEye(pPlayer, GetEntity(m_players[0].idRide), RideLook(0), vEye);
			cam.SetPos(vEye);
			bOwnLook = true;
		}
		else if (pPlayer && nSlot > 0 && m_players[nSlot].idRide && GetEntity(m_players[nSlot].idRide))
		{
			// Riding along: eyes at the sitting body's head (or above the seat),
			// looking freely.
			IEntity *pV = GetEntity(m_players[nSlot].idRide);
			Vec3 vEye = (m_bGuest ? pEnt->GetPos() : RideSeatPos(pV, m_players[nSlot].nRideSeat)) + Vec3(0, 0, 0.9f);
			if (pPlayer->CoopGetHeadPos(vHead) && vHead.z > vEye.z - 0.6f && vHead.z < vEye.z + 0.6f)
				vEye = vHead - Vec3(0, 0, 0.15f);
			cam.SetPos(vEye);
			bOwnLook = true;
		}
		if (bOwnLook)
		{
			Vec3 vLook = (nSlot == 0 && m_pGame->m_pClient) ? m_pGame->m_pClient->m_PlayerProcessingCmd.GetDeltaAngles()
				: m_players[nSlot].cmd.GetDeltaAngles();
			float fPitch = vLook.x;
			fPitch = CoopAngle180(fPitch);
			vLook.x = fPitch < -80.0f ? -80.0f : (fPitch > 80.0f ? 80.0f : fPitch);
			vLook.y = 0;
			cam.SetAngle(vLook);
		}
		if (coop_fov_fix->GetIVal())
			cam.SetFov(CoopViewFov(cam.GetFov(), ScreenWidth(pRenderer), ScreenHeight(pRenderer), rc.w, rc.h, coop_fov_max->GetFVal()));
		if (bScoped)
			cam.SetFov(cam.GetFov() / m_players[nSlot].fZoom);   // (the game's scope divides the angle)
		else if ((nSlot > 0 || m_players[nSlot].bBinoc) && m_players[nSlot].fZoom > 1.001f)
			cam.SetFov(2.0f * atanf(tanf(cam.GetFov() * 0.5f) / m_players[nSlot].fZoom));
		// A camera right at the water surface (swimming) drew a black band and a
		// broken water line in a split view (build 129, P3 at Pier): the camera is
		// kept clearly above or below the surface.
		{
			I3DEngine *p3DW = pSystem->GetI3DEngine();
			Vec3 vCamPos = cam.GetPos();
			float fWater = p3DW ? p3DW->GetWaterLevel(&vCamPos) : -1e6f;
			float fD = vCamPos.z - fWater;
			if (fWater > -1e5f && fabsf(fD) < 0.3f)
			{
				vCamPos.z = fWater + (fD >= -0.1f ? 0.3f : -0.3f);
				cam.SetPos(vCamPos);
			}
		}
		cam.SetProjRatio((float)rc.h / (float)rc.w);
		cam.Update(rc.w, rc.h);
		pSystem->SetViewCamera(cam);
		s_vLastCam[nSlot] = cam.GetPos();
		s_vLastCamAng[nSlot] = cam.GetAngles();
		s_camFinal[nSlot] = cam;
		s_dwCamFinalAt[nSlot] = GetTickCount();
		s_dwLastCamAt[nSlot] = GetTickCount();
		FeedLights(nSlot, cam, bFirst);
		ReregisterForView(pEnt, cam);
		// The other players' bodies in this view: placed in the world (sector /
		// indoor area) by where they stand, like any character, so they get the
		// lights there. First-person players are otherwise placed by their own
		// camera, which left them in another view's area: unlit, black.
		I3DEngine *p3D = pSystem->GetI3DEngine();
		for (int j = 0; j < COOP_MAX_PLAYERS && p3D; j++)
		{
			EntityId idj = (j == 0) ? m_players[0].id : m_players[j].id;
			if (j == nSlot || !m_players[j].bActive || idj == id)
				continue;
			IEntity *pOther = GetEntity(idj);
			if (!pOther)
				continue;
			pOther->SetRegisterInSectors(true);
			if (p3D->UnRegisterEntity(pOther))
			{
				if (!coop_body_room || coop_body_room->GetIVal())
					RegisterByBody(p3D, pOther);
				else
					p3D->RegisterEntity(pOther);
			}
		}
	}

	// Heat goggles: the game's heat shaders on the people seen in this view only.
	bool bHeatBodies = GetPlayerCount() > 1 && m_players[nSlot].bHeat && coop_heat_style->GetIVal() == 1;
	if (bHeatBodies)
	{
		char szHeat[96];
		_snprintf(szHeat, sizeof(szHeat), "if (Coop_HeatBodies) then Coop_HeatBodies(%d, 1); end", (int)id);
		RunScript(szHeat);
	}
	s_bSizeOverride = coop_fov_fix->GetIVal() != 0;
	const bool bDeferLights = s_bLightDefer;
	s_bLightDefer = false;        // (lights added while the view is drawn go to the engine at once)
	const int nIdAtStart = pRenderer->GetFrameID();
	NearThings(nSlot, s_camFinal[nSlot]);
	pSystem->Render();
	NearThingsBack();
	s_bLightDefer = bDeferLights;
	s_bSizeOverride = false;
	// Tracker: was this view's own player drawn at all? If not, gun and arms are missing.
	{
		CPlayer *pOwn = GetPlayer(id);
		static int s_nMissed[COOP_MAX_PLAYERS];
		static DWORD s_dwMissLogAt[COOP_MAX_PLAYERS];
		const bool bGun = pOwn && pOwn->m_bFirstPerson && pOwn->m_stats.drawfpweapon && pOwn->m_nSelectedWeaponID != -1 && !pOwn->m_pVehicle && !IsRiding(id) && !IsCutscene();
		if (!bGun || pEnt->GetDrawFrame(0) >= nIdAtStart)
		{
			if (s_nMissed[nSlot] > 2)
				CoopTrack("gun: P%d is drawn in their own view again, after %d pictures without", nSlot + 1, s_nMissed[nSlot]);
			s_nMissed[nSlot] = 0;
		}
		else if (++s_nMissed[nSlot] == 3 || GetTickCount() - s_dwMissLogAt[nSlot] >= 10000)
		{
			s_dwMissLogAt[nSlot] = GetTickCount();
			I3DEngine *p3DG = pSystem->GetI3DEngine();
			IVisArea *pRoom = pEnt->GetEntityVisArea(), *pCamRoom = p3DG->GetVisAreaFromPos(s_vLastCam[nSlot]);
			Vec3 vLo, vHi;
			pEnt->GetRenderBBox(vLo, vHi);
			CoopTrack("gun: P%d NOT drawn in their own view (gun and arms missing), %d pictures now: filed in %s, camera in %s, sector %s, box %.1f %.1f %.1f to %.1f %.1f %.1f, radius %.2f, hidden %d, last drawn at count %d, this view %d to %d",
				nSlot + 1, s_nMissed[nSlot], pRoom ? (pRoom == pCamRoom ? "the same room" : "ANOTHER room") : "no room", pCamRoom ? "a room" : "no room", pEnt->m_pSector ? "yes" : "none",
				vLo.x, vLo.y, vLo.z, vHi.x, vHi.y, vHi.z, pEnt->GetRadius(), pEnt->IsHidden() ? 1 : 0, pEnt->GetDrawFrame(0), nIdAtStart, pRenderer->GetFrameID());
		}
	}
	if (bHeatBodies)
		RunScript("if (Coop_HeatBodies) then Coop_HeatBodies(0, 0); end");
	if (bGunShown)
		pScoped->m_stats.drawfpweapon = true;

	// HUD for this view, drawn inside its rectangle.
	if (bUpdateHud)
	{
		pRenderer->SetViewport(rc.x, rc.y, rc.w, rc.h);
		if (GetPlayerCount() > 1)
			DrawGadgets(nSlot, id);
		if (GetPlayerCount() > 1 && !m_players[nSlot].bBinoc && !IsCutscene())
			DrawMates(nSlot, id);
		if (GetPlayerCount() > 1)
			DrawChat(nSlot, false);     // (one player: BeforeSoloHud's place, Game.cpp)
		if (nSlot == 0 || coop_hud->GetIVal())
		{
			if (m_pGame->m_pCurrentUI && m_pGame->m_pClient->m_bDisplayHud)
			{
				// The use text only in its owner's view. Text with no known owner
				// was written for the game's local player, player 1 (doors and
				// pickups only prompt the local player); players 2-4 get the text
				// from their own turn or from a door they touch.
				IScriptSystem *pSS = pSystem->GetIScriptSystem();
				_SmartScriptObject soHud(pSS, true);
				if (pSS->GetGlobalValue("Hud", soHud))
				{
					const char *szShow = 0;
					if (m_bHudLabel && (m_idHudLabelOwner == id || (m_idHudLabelOwner == INVALID_WID && nSlot == 0)))
						szShow = m_szHudLabel.c_str();
					else if ((szShow = ScriptLabel(nSlot)) == 0)
					{
						SCoopPlayer &pp = m_players[nSlot];
						if (nSlot > 0 && !pp.szSwapLabel.empty() && Now() < pp.fSwapLabelUntil)
							szShow = pp.szSwapLabel.c_str();
						else if (!pp.szNearLabel.empty())
							szShow = pp.szNearLabel.c_str();
						else if (!pp.szSwapHint.empty() && Now() < pp.fSwapHintUntil && !pp.bDowned)
							szShow = pp.szSwapHint.c_str();
					}
					string szPadText;
					if (szShow)
					{
						PadHintText(nSlot, szShow, szPadText);
						m_szShownRaw[nSlot] = szShow;
						szShow = szPadText.c_str();
						m_szShown[nSlot] = szShow;
					}
					else
						m_szShownRaw[nSlot] = m_szShown[nSlot] = "";
					if (szShow)
						soHud->SetValue("label", szShow);
					else
						soHud->SetToNull("label");
				}
				// HUD text is placed and centred with the screen size: give it
				// the view's size while the view's HUD is drawn.
				s_bSizeOverride = coop_fov_fix->GetIVal() != 0;
				if (GetPlayerCount() > 1)
					HudStateIn(nSlot);
				m_pGame->m_pCurrentUI->Update();
				// Binoculars: the game's own mask, compass, zoom and range, in this view.
				if (GetPlayerCount() > 1 && m_players[nSlot].bBinoc)
				{
					char szBino[96];
					_snprintf(szBino, sizeof(szBino), "if (Coop_DrawBinoculars) then Coop_DrawBinoculars(%d, %d); end", (int)id,
						m_players[nSlot].bAiming ? 8 : 4);
					RunScript(szBino);
				}
				if (GetPlayerCount() > 1)
					HudStateOut(nSlot);
				s_bSizeOverride = false;
				// The HUD clears the use text once it is shown; the game sets it
				// again each frame while it is wanted.
				const char *szAfter = 0;
				if (m_bHudLabel && pSS->GetGlobalValue("Hud", soHud) && (!soHud->GetValue("label", szAfter) || !szAfter || !szAfter[0]))
					m_bHudLabelShown = true;
			}
		}
	}

	// Flashbang white-out for this player only (set by Coop_FlashExplode).
	if (bUpdateHud && GetPlayerCount() > 1)
		DrawFlash(nSlot);

	s_bViewportOverride = false;
	pRenderer->SetViewport(0, 0, pRenderer->GetWidth(), pRenderer->GetHeight());

	if (bUpdateHud && nSlot != 0 && !coop_hud->GetIVal())
		DrawCoopHud(nSlot, rc);
}

// One player left in a co-op game: the game draws the one view itself. Its use text
// names the pad's button too, and the tester's aim knows this camera.
void CCoopManager::BeforeSoloHud()
{
	if (!IsCoopOn() || !InGameNow() || IsCutscene() || GetPlayerCount() != 1)
		return;
	ISystem *pSystem = m_pGame->GetSystem();
	const CCamera &cam = pSystem->GetViewCamera();
	s_vLastCam[0] = cam.GetPos();
	s_vLastCamAng[0] = cam.GetAngles();
	s_dwLastCamAt[0] = GetTickCount();
	// The game's binoculars tag an enemy that stands still only after a second of
	// seeing its head without a break; the co-op scan runs along with them, so one
	// player tags as quickly and surely as four do.
	if (m_bGameBinoc)
		ScanBinocTags(0, GetP1Id());
	m_szShownRaw[0] = m_szShown[0] = "";
	IScriptSystem *pSS = pSystem->GetIScriptSystem();
	_SmartScriptObject soHud(pSS, true);
	if (!pSS->GetGlobalValue("Hud", soHud))
		return;
	const char *sz = 0;
	string szRaw;
	if (soHud->GetValue("label", sz) && sz && sz[0])
		szRaw = sz;
	else if (!m_players[0].szSwapHint.empty() && Now() < m_players[0].fSwapHintUntil)
		szRaw = m_players[0].szSwapHint;
	if (szRaw.empty())
		return;
	string szPad;
	PadHintText(0, szRaw.c_str(), szPad);
	m_szShownRaw[0] = szRaw;
	m_szShown[0] = szPad;
	soHud->SetValue("label", szPad.c_str());
}

void CCoopManager::Render(bool bRenderFrame, bool bUpdateHud)
{
	ISystem *pSystem = m_pGame->GetSystem();
	IRenderer *pRenderer = pSystem->GetIRenderer();
	EntityId idP1 = GetP1Id();

	int slots[COOP_MAX_PLAYERS];
	int nViews = 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		EntityId id = (i == 0) ? idP1 : m_players[i].id;
		if (m_players[i].bActive && !m_players[i].bRemote && GetPlayer(id))
			slots[nViews++] = i;
	}
	// Players on other PCs have a body here, but no view.
	int nBodies = nViews;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive && m_players[i].bRemote && GetPlayer(m_players[i].id))
			slots[nBodies++] = i;
	m_players[0].id = idP1;

	CCamera camP1 = pSystem->GetViewCamera();

	// Body drawing per view: in your own first-person view your body is hidden
	// (otherwise your head shows in front of the camera when you jump or crouch),
	// in the others' views it is drawn. The game's own setting comes back after.
	int savedBody[COOP_MAX_PLAYERS];
	for (int v = 0; v < nBodies; v++)
	{
		savedBody[v] = -1;
		CPlayer *pPlayer = GetPlayer(m_players[slots[v]].id);
		// (vehicles and gliders too: left to the game's one shared setting, a
		// glider pilot saw their own face in first person, and their body
		// vanished from every view once anyone switched to first person)
		ICryCharInstance *pChar = pPlayer ? pPlayer->GetEntity()->GetCharInterface()->GetCharacter(0) : 0;
		if (pChar)
			savedBody[v] = (pChar->GetFlags() & CS_FLAG_DRAW_MODEL) ? 1 : 0;
	}

	if (bUpdateHud)
	{
		FindHudLabelOwner();
		// Player 1's hit directions since the last frame (the game sets them on
		// the one HUD for player 1); players 2-4's are noted by CoopLevel.lua.
		// Each view then shows only its own player's (HudStateIn).
		RunScript("if (Hud and Hud.dmgindicator and Hud.dmgindicator ~= 0) then"
			" if (type(g_CoopDmgPending) ~= \"table\") then g_CoopDmgPending = {}; end;"
			" local o = g_CoopDmgPending[1]; if (not o) then o = 0; end;"
			" if (bor) then g_CoopDmgPending[1] = bor(o, Hud.dmgindicator); else g_CoopDmgPending[1] = Hud.dmgindicator; end;"
			" Hud.dmgindicator = 0; end;");
	}
	m_bHudLabelShown = false;
	m_bRenderingViews = true;
	const int nFirstId = pRenderer->GetFrameID();
	// coop_view_first (test): which view is drawn first (0 = player 1's).
	int nRot = (coop_view_first && nViews > 0) ? ((coop_view_first->GetIVal() % nViews) + nViews) % nViews : 0;
	for (int n = 0; n < nViews; n++)
	{
		int v = (n + nRot) % nViews;
		for (int w = 0; w < nBodies; w++)
		{
			if (savedBody[w] < 0)
				continue;
			CPlayer *pPlayer = GetPlayer(m_players[slots[w]].id);
			bool bShow = (w == v) ? (!pPlayer->m_bFirstPerson && (savedBody[w] == 1 || pPlayer->m_pVehicle) && !pPlayer->m_stats.bModelHidden) : !pPlayer->m_stats.bModelHidden;
			pPlayer->GetEntity()->DrawCharacter(0, bShow ? ETY_DRAW_NORMAL : ETY_DRAW_NONE);
		}
		SCoopRect rc;
		GetViewRect(v, nViews, rc);
		if (bRenderFrame)
		{
			const int nIdBefore = pRenderer->GetFrameID();
			RenderView(slots[v], rc, n == 0, bUpdateHud);
			if (nViews > 1)
				WatchDropouts(slots[v], nIdBefore, n == 0);
			// Tracker, every 10 seconds: how many lights reach each view's camera
			// (rooms looked darker in the views of players 2-4).
			static float s_fNextLightLog = 0;
			static char s_szLightLog[320];
			float fT = Now();
			if (n == 0)
				s_szLightLog[0] = 0;
			if (fT >= s_fNextLightLog || fT < s_fNextLightLog - 20.0f)
			{
				I3DEngine *p3D = pSystem->GetI3DEngine();
				unsigned int nMask = p3D ? p3D->GetLightMaskFromPosition(pSystem->GetViewCamera().GetPos(), 10.0f) : 0;
				int nBits = 0;
				for (unsigned int m = nMask; m; m >>= 1)
					nBits += m & 1;
				char sz[72];
				const Vec3 &vC = s_vLastCam[slots[v]];
				_snprintf(sz, sizeof(sz), " P%d %d (%08x) at %.0f %.0f %.0f facing %.0f", slots[v] + 1, nBits, nMask, vC.x, vC.y, vC.z, s_vLastCamAng[slots[v]].z);
				sz[sizeof(sz) - 1] = 0;
				strncat(s_szLightLog, sz, sizeof(s_szLightLog) - strlen(s_szLightLog) - 1);
				if (n == nViews - 1)
				{
					s_fNextLightLog = fT + 10.0f;
					CoopTrack("lights near each view's camera:%s; lights kept this frame %d", s_szLightLog, CoopLightCallCount());
				}
			}
		}
	}
	m_bRenderingViews = false;
	if (bRenderFrame && nViews > 1)
	{
		KeepSeenThings(nFirstId);
		WatchPoses();
		Vec3 vCams[COOP_MAX_PLAYERS];
		float fSight = 0;
		for (int v = 0; v < nViews; v++)
		{
			vCams[v] = s_vLastCam[slots[v]];
			fSight = max(fSight, s_camFinal[slots[v]].GetZMax());
		}
		KeepGroundSharp(vCams, nViews, fSight);
	}

	// Between frames every body stays drawn: the engine only animates characters
	// that are drawn, and player 1 (hidden by the game for first person) would
	// otherwise stand in a T-pose in the other views. Player 1's first-person
	// setting comes back when splitscreen ends (UpdateDisplay).
	for (int v = 0; v < nBodies; v++)
	{
		CPlayer *pPlayer = (savedBody[v] >= 0) ? GetPlayer(m_players[slots[v]].id) : 0;
		if (pPlayer)
			pPlayer->GetEntity()->DrawCharacter(0, pPlayer->m_stats.bModelHidden ? ETY_DRAW_NONE : ETY_DRAW_NORMAL);
	}
	m_bBodiesForced = true;

	// The game's own use text back as it was (its triggers and timers own it).
	if (bUpdateHud && bRenderFrame)
	{
		IScriptSystem *pSS = pSystem->GetIScriptSystem();
		_SmartScriptObject soHud(pSS, true);
		if (pSS->GetGlobalValue("Hud", soHud))
		{
			if (m_bHudLabel && !m_bHudLabelShown)
				soHud->SetValue("label", m_szHudLabel.c_str());
			else
				soHud->SetToNull("label");
		}
	}

	// Back to player 1 for everything else this frame (sound, menus, game logic).
	SetActiveLocalPlayer(idP1);
	pSystem->SetViewCamera(camP1);
	s_bViewportOverride = false;
	pRenderer->SetViewport(0, 0, pRenderer->GetWidth(), pRenderer->GetHeight());

	if (bUpdateHud && m_pGame->GetIngameDialogManager())
		m_pGame->GetIngameDialogManager()->Update();

	// Downed bars and notices, full screen. Labels are drawn last in the frame,
	// over everything: not while a menu (pause or co-op screen) is shown.
	if (bRenderFrame && !m_pGame->m_bMenuOverlay && !m_bMenuOpen)
	{
		const float fUnit = (float)pRenderer->GetHeight() / 600.0f;   // one unit of text size in pixels
		for (int v = 0; v < nViews; v++)
		{
			SCoopRect rc;
			GetViewRect(v, nViews, rc);
			SCoopPlayer &p = m_players[slots[v]];
			if (p.bDowned)
			{
				float fColor[4] = { 1, 0.3f, 0.2f, 1 };
				CoopLabel(rc, rc.w * 0.5f, rc.h * 0.4f, 20.0f, fColor, true, p.bBledOut ? "OUT" : "DOWN");
			}
			if (nViews > 1)
			{
				const int nNum = NumOf(slots[v]);   // (the number everybody knows them by)
				const float *c = CoopPlayerColor(nNum - 1);
				float fColor[4] = { c[0], c[1], c[2], 0.8f };
				CoopLabel(rc, 6.0f * fUnit, 4.0f * fUnit, 12.0f, fColor, false, "%s", TagName(slots[v]).c_str());
			}
		}
		// (player 1 has the keyboard as well: said for a few seconds only)
		for (int v = 0; v < nViews; v++)
		{
			int s = slots[v];
			float fLost = pSystem->GetITimer()->GetAsyncCurTime() - m_fPadLost[s];
			if (m_fPadLost[s] <= 0 || fLost < 1.0f || (s == 0 && fLost > 7.0f))   // (one missed read is nothing)
				continue;
			SCoopRect rc;
			GetViewRect(v, nViews, rc);
			float fColor[4] = { 1, 0.75f, 0.2f, 1 };
			CoopLabel(rc, rc.w * 0.5f, rc.h * 0.2f, nViews > 2 ? 13.0f : 15.0f, fColor, true, "Controller %d is not connected", m_players[s].nPad + 1);
			CoopLabel(rc, rc.w * 0.5f, rc.h * 0.2f + 18.0f * CoopTextScale() * fUnit, nViews > 2 ? 11.0f : 12.0f, fColor, true, "%s on another one takes over", CoopButtonName(COOP_PAD_START, PadTypeOf(s)));
		}
		DrawReviveBars(nViews, slots);
		DrawStats(nViews, slots);
		// Co-op messages: top left of each player's own view, under the P1-P4 tag.
		if (m_szNotice[0] && Now() - m_fNoticeTime < 4.0f)
		{
			float fColor[4] = { 1, 0.9f, 0.4f, 1 };
			for (int v = 0; v < nViews; v++)
			{
				if (m_nNoticeSlot >= 0 && slots[v] != m_nNoticeSlot)
					continue;
				SCoopRect rc;
				GetViewRect(v, nViews, rc);
				CoopLabel(rc, 6.0f * fUnit, (6.0f + 13.0f * CoopTextScale()) * fUnit, nViews > 2 ? 12.0f : 14.0f, fColor, false, "%s", m_szNotice);
			}
		}
	}
}

// Revive progress in the views of the downed player and of the one reviving
// them: a bar that fills while USE is held, and the button to hold.
void CCoopManager::DrawReviveBars(int nViews, const int *slots)
{
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	float W = (float)pRenderer->GetWidth(), H = (float)pRenderer->GetHeight();
	if (W < 1 || H < 1)
		return;
	for (int v = 0; v < nViews; v++)
	{
		int s = slots[v];
		SCoopRect rc;
		GetViewRect(v, nViews, rc);
		const SCoopPlayer &me = m_players[s];
		int nOther = -1;        // the downed player (when I help) or my helper (when I am down)
		bool bActive = false;   // USE held right now
		float fProgress = 0;
		if (me.bDowned)
		{
			fProgress = me.fReviveProgress;
			nOther = me.nReviver >= 0 ? me.nReviver : me.nHelperNear;
			bActive = me.nReviver >= 0;
		}
		else
		{
			nOther = m_nReviveTarget[s];
			if (nOther >= 0 && (!m_players[nOther].bDowned || m_players[nOther].bBledOut))
				nOther = -1;   // (just revived)
			if (nOther >= 0)
			{
				bActive = m_players[nOther].nReviver == s;
				fProgress = m_players[nOther].fReviveProgress;
			}
			if (nOther < 0)
				continue;
		}
		if (!me.bDowned && !bActive && fProgress <= 0 && nOther < 0)
			continue;

		// Bleed-out ring in the downed player's view: full red when they go down,
		// emptying with the time left (coop_bleedout_time, paused while revived).
		if (me.bDowned && !me.bBledOut && BleedTime() > 0)
		{
			float fLeft = 1.0f - (Now() - me.fDownedTime) / BleedTime();
			fLeft = fLeft < 0 ? 0 : (fLeft > 1 ? 1 : fLeft);
			float sx2 = 800.0f / W, sy2 = 600.0f / H;
			float cx = (rc.x + rc.w * 0.5f) * sx2, cy = (rc.y + rc.h * 0.28f) * sy2;
			float rPix = (float)min(rc.w, rc.h) * 0.07f;      // radius in pixels: round on screen
			const int kSeg = 48;
			pRenderer->Set2DMode(1, (int)W, (int)H);
			for (int k = 0; k < kSeg; k++)
			{
				// Clockwise from the top; the red part shrinks back towards the top.
				float a = 6.2831853f * ((float)k + 0.5f) / (float)kSeg;
				float px = (rc.x + rc.w * 0.5f + sinf(a) * rPix) * sx2;
				float py = (rc.y + rc.h * 0.28f - cosf(a) * rPix) * sy2;
				float d = rPix * 0.16f;
				float dw = d * sx2, dh = d * sy2;
				bool bOn = ((float)k + 0.5f) / (float)kSeg <= fLeft;
				MenuRect(px - dw * 0.5f - 0.6f, py - dh * 0.5f - 0.6f, dw + 1.2f, dh + 1.2f, 0, 0, 0, 0.6f);
				if (bOn)
					MenuRect(px - dw * 0.5f, py - dh * 0.5f, dw, dh, 0.9f, 0.08f, 0.05f, 0.95f);
				else
					MenuRect(px - dw * 0.5f, py - dh * 0.5f, dw, dh, 0.25f, 0.25f, 0.25f, 0.6f);
			}
			(void)cx; (void)cy;
			pRenderer->Set2DMode(0, 0, 0);
		}

		char szText[96];
		// their own use button, by its name on their controller
		string szKey = KeyNameOf(ACTION_USE);
		if (szKey.empty())
			szKey = "F";
		const string szBoard = szKey;
		if (me.nPad >= 0 && (s > 0 || m_input.GetPad(me.nPad).connected))
		{
			szKey = CoopButtonName(PadBind(s, COOP_ACT_USE), PadTypeOf(s));
			if (s == 0)
				szKey += " / " + szBoard;
		}
		if (me.bDowned && me.bBledOut && me.bWaitsBack && m_fRestartAt <= 0)
			_snprintf(szText, sizeof(szText), "You bled out - back with the team in %d s", max(1, (int)(RespawnTime() - (Now() - me.fDownedTime) + 1.0f)));
		else if (me.bDowned && me.bBledOut)
			_snprintf(szText, sizeof(szText), "You bled out - back to the last checkpoint");
		else if (me.bDowned)
		{
			if (bActive)
				_snprintf(szText, sizeof(szText), "%s is reviving you", PlayerName(nOther).c_str());
			else if (nOther >= 0)
				_snprintf(szText, sizeof(szText), "%s can revive you", PlayerName(nOther).c_str());
			else
				_snprintf(szText, sizeof(szText), "Wait for a teammate to revive you");
		}
		else if (bActive)
			_snprintf(szText, sizeof(szText), "Reviving %s", PlayerName(nOther, true).c_str());
		else
			_snprintf(szText, sizeof(szText), "Hold %s to revive %s", szKey.c_str(), PlayerName(nOther, true).c_str());

		// Bar in the middle of the view, a little below the centre (800x600 units).
		float sx = 800.0f / W, sy = 600.0f / H;
		float vw = rc.w * sx, vh = rc.h * sy;
		float bw = vw * 0.32f, bh = max(5.0f, vh * 0.025f);
		float bx = rc.x * sx + (vw - bw) * 0.5f, by = rc.y * sy + vh * 0.58f;
		float fColor[4] = { 1, 1, 1, 0.95f };
		const float fText = nViews > 2 ? 13.0f : 15.0f;
		CoopLabel(rc, rc.w * 0.5f, (by - 5.0f - fText * CoopTextScale()) / sy - rc.y, fText, fColor, true, "%s", szText);
		if (bActive || fProgress > 0)
		{
			pRenderer->Set2DMode(1, (int)W, (int)H);
			MenuRect(bx - 2, by - 2, bw + 4, bh + 4, 0, 0, 0, 0.7f);
			MenuRect(bx, by, bw, bh, 0.2f, 0.2f, 0.2f, 0.8f);
			float f = fProgress < 0 ? 0 : (fProgress > 1 ? 1 : fProgress);
			MenuRect(bx, by, bw * f, bh, 0.9f, 0.12f, 0.08f, 0.95f);
			pRenderer->Set2DMode(0, 0, 0);
		}
	}
}

// Fallback HUD for players 2-4 (coop_hud 0): health, armor, ammo.
//////////////////////////////////////////////////////////////////////
// Binoculars and heat goggles. Player 1's pad uses the game's own (the same
// as its keys). The game's are one full-screen layer for its local player, so
// players 2-4 get their own in their view: binoculars zoom their view (4x,
// 8x with LT) with the gun down; heat goggles tint their view and show warm
// bodies, using up energy like the game's.
//////////////////////////////////////////////////////////////////////
void CCoopManager::ToggleGadget(int nSlot, CPlayer *pPlayer, int nItem)
{
	if (!pPlayer || !pPlayer->GetEntity())
		return;
	if (nSlot == 0 && GetPlayerCount() < 2)
	{
		pPlayer->GetEntity()->SendScriptEvent(ScriptEvent_ItemActivated, nItem);
		return;
	}
	SCoopPlayer &p = m_players[nSlot];
	if (!pPlayer->IsAlive() || p.bDowned)
	{
		CoopTrack("P%d %s refused: down", nSlot + 1, nItem == 0 ? "binoculars" : "heat goggles");
		return;
	}
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	char szCode[512];
	if (nItem == 0)
	{
		const char *szWhy = 0;
		if (p.bBinoc)
			p.bBinoc = false;
		else if (!pPlayer->m_stats.has_binoculars)
			szWhy = "no binoculars picked up";
		else if (pPlayer->m_pVehicle || p.idRide)
			szWhy = "not in a vehicle";
		else if (pPlayer->m_pMountedWeapon)
			szWhy = "not at a mounted gun";
		else if (pPlayer->IsSwimming())
			szWhy = "not while swimming";
		else
		{
			p.bBinoc = true;
			if (nSlot == 0)
				DropViewLayers(pPlayer);     // (the game's own scope comes down; trigger still held: back when they are closed)
		}
		if (szWhy)
		{
			_snprintf(m_szNotice, sizeof(m_szNotice), "%s: binoculars - %s", PlayerName(nSlot).c_str(), szWhy);
			m_fNoticeTime = Now(); m_nNoticeSlot = nSlot;
			CoopTrack("P%d binoculars refused: %s", nSlot + 1, szWhy);
		}
		else
			CoopTrack("P%d binoculars %s", nSlot + 1, p.bBinoc ? "up" : "down");
		return;
	}
	if (p.bHeat)
	{
		p.bHeat = false;
		CoopTrack("P%d heat goggles off", nSlot + 1);
		return;
	}
	// The goggles must be picked up, and there must be energy for them.
	_snprintf(szCode, sizeof(szCode),
		"g_CoopGadgetOk = 0; local e = System:GetEntity(%d);"
		"if (e and e.items and e.items.heatvisiongoggles and e.Energy and e.cnt and (not e.cnt:IsSwimming())"
		" and (e.Energy > (e.MinRequiredEnergy or 0))) then g_CoopGadgetOk = 1;"
		" if (HeatVision and HeatVision.ActivateSnd) then Sound:PlaySound(HeatVision.ActivateSnd); end; end;",
		(int)pPlayer->GetEntity()->GetId());
	RunScript(szCode);
	int nOk = 0;
	CoopGetNumber(pSS, "g_CoopGadgetOk", nOk);
	p.bHeat = nOk != 0;
	if (!p.bHeat)
	{
		_snprintf(m_szNotice, sizeof(m_szNotice), "%s: no heat goggles or not enough energy", PlayerName(nSlot).c_str());
		m_fNoticeTime = Now(); m_nNoticeSlot = nSlot;
	}
	CoopTrack("P%d heat goggles %s", nSlot + 1, p.bHeat ? "on" : "refused (none or no energy)");
}

// One player: are the game's own binoculars up? Asked ten times a second, or right now.
void CCoopManager::PollGameBinoculars(bool bNow)
{
	float fNow = Now();
	// (the clock restarts with each level: a time far ahead is an old level's)
	if (!bNow && fNow < m_fGameBinocAt && m_fGameBinocAt - fNow < 1.0f)
		return;
	m_fGameBinocAt = fNow + 0.1f;
	RunScript("g_CoopGameBinoc = 0; if (ClientStuff and ClientStuff.vlayers and ClientStuff.vlayers:IsActive(\"Binoculars\")) then g_CoopGameBinoc = 1; end");
	int nUp = 0;
	bool bUp = CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopGameBinoc", nUp) && nUp;
	if (bUp != m_bGameBinoc)
	{
		m_bGameBinoc = bUp;
		CoopTrack("game binoculars (one player) %s", bUp ? "up" : "down");
	}
}

void CCoopManager::UpdateGadgets(int nSlot, CPlayer *pPlayer, float fFrameTime)
{
	SCoopPlayer &p = m_players[nSlot];
	if (GetPlayerCount() < 2)
	{
		p.bBinoc = p.bHeat = false;
		// the game's own binoculars: up or down (their tags are logged by NoteGameRadarEntity)
		if (nSlot == 0)
			PollGameBinoculars(false);
		return;
	}
	if ((!pPlayer->IsAlive() || p.bDowned) && (p.bBinoc || p.bHeat))
	{
		CoopTrack("P%d went down: binoculars and heat goggles off", nSlot + 1);
		p.bBinoc = p.bHeat = false;
	}
	if ((pPlayer->m_pVehicle || p.idRide) && p.bBinoc)
	{
		CoopTrack("P%d in a vehicle: binoculars off", nSlot + 1);
		p.bBinoc = false;
	}
	static float s_fAimsSince = -1;      // (a moment, not one picture: the flag can lag behind in the outside view)
	if (nSlot == 0 && !(p.bBinoc && pPlayer->m_stats.aiming))
		s_fAimsSince = -1;
	else if (nSlot == 0 && (s_fAimsSince < 0 || CoopSeconds() < s_fAimsSince))
		s_fAimsSince = CoopSeconds();
	else if (nSlot == 0 && CoopSeconds() - s_fAimsSince > 0.15f)
	{
		// (the mouse's aim key with the binoculars up: the original game puts them away and aims)
		CoopTrack("P1 aims: binoculars off");
		p.bBinoc = false;
	}
	if (p.bBinoc && (pPlayer->m_pMountedWeapon || pPlayer->IsSwimming()))
	{
		CoopTrack("P%d %s: binoculars off", nSlot + 1, pPlayer->m_pMountedWeapon ? "at a mounted gun" : "swims");
		p.bBinoc = false;
	}
	if (!p.bHeat)
		return;
	// Energy goes down as with the game's goggles (not while looking through binoculars).
	char szCode[384];
	_snprintf(szCode, sizeof(szCode),
		"g_CoopGadgetOk = 0; local e = System:GetEntity(%d);"
		"if (e and e.Energy) then"
		" if (%d == 0 and e.ChangeEnergy) then e.ChangeEnergy(e, -%f * ((HeatVision and HeatVision.EnergyDecreaseRate) or 3)); end;"
		" if (e.Energy > 0) then g_CoopGadgetOk = 1; end; end;",
		(int)pPlayer->GetEntity()->GetId(), p.bBinoc ? 1 : 0, fFrameTime);
	RunScript(szCode);
	int nOk = 0;
	CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopGadgetOk", nOk);
	if (!nOk)
	{
		p.bHeat = false;
		CoopTrack("P%d heat goggles off: no energy left", nSlot + 1);
	}
}

//////////////////////////////////////////////////////////////////////
// Binocular tags. The game's binoculars mark the enemies the player looks at
// on the radar (the Awareness Scope). In a co-op game the binoculars are the
// mod's own, per view, so the marking is done here: an enemy near the middle
// of a binocular view, in sight, is tagged for the whole team until it dies.
//////////////////////////////////////////////////////////////////////
// 0 = an enemy that can be tagged; "" = not an enemy at all (nobody asks why); else why not.
const char *CCoopManager::TagRejectReason(IEntity *pE)
{
	if (!pE || pE->IsGarbage() || pE->IsHidden() || !pE->GetContainer())
		return "";
	if (GetSlotOfEntity(pE->GetId()) >= 0 || pE->GetId() == GetP1Id())
		return "";
	CPlayer *pP = 0;
	pE->GetContainer()->QueryContainerInterface(CIT_IPLAYER, (void **)&pP);
	if (!pP || !pP->IsAlive())
		return "";
	if (m_bGuest)
	{
		// (nobody thinks here: by what the level says about them)
		if (!pP->IsAI())
			return "";
		_SmartScriptObject soProps(m_pGame->GetSystem()->GetIScriptSystem(), true);
		int nSpecial = 0;
		if (pE->GetScriptObject() && pE->GetScriptObject()->GetValue("Properties", soProps) && soProps->GetValue("special", nSpecial) && nSpecial)
			return "special character (friend or story)";
		return 0;
	}
	IAIObject *pAI = pE->GetAI();
	if (!pAI || pAI->GetType() != AIOBJECT_PUPPET)
		return "";
	IPuppet *pPuppet = 0;
	if (pAI->CanBeConvertedTo(AIOBJECT_PUPPET, (void **)&pPuppet) && pPuppet)
	{
		// Val and other friends are "special" or don't react to the player.
		AgentParameters ap = pPuppet->GetPuppetParameters();
		if (ap.m_bSpecial)
			return "special character (friend or story)";
		if (!ap.m_bPerceivePlayer)
			return "does not perceive the player";
	}
	return 0;
}

bool CCoopManager::IsTaggableEnemy(IEntity *pE)
{
	return TagRejectReason(pE) == 0;
}

// One player: the game's own binoculars tag by putting the enemy on its radar list.
// Logged once per enemy so the solo case can be checked in the tracker log.
void CCoopManager::NoteGameRadarEntity(EntityId id)
{
	if (GetPlayerCount() >= 2 || std::find(m_gameRadarSeen.begin(), m_gameRadarSeen.end(), id) != m_gameRadarSeen.end())
		return;
	// An enemy on the move is tagged in the very frame the binoculars come up, before
	// the next regular look at them: ask now, or the tag is taken for an old one.
	if (!m_bGameBinoc && IsCoopOn())
		PollGameBinoculars(true);
	if (!m_bGameBinoc)
	{
		// not tagging: remember what is on the radar anyway (it is not a tag made now)
		m_gameRadarSeen.push_back(id);
		return;
	}
	IEntity *pE = m_pGame->GetSystem()->GetIEntitySystem()->GetEntity(id);
	if (!pE || !IsTaggableEnemy(pE))
		return;
	m_gameRadarSeen.push_back(id);
	if (std::find(m_binocTags.begin(), m_binocTags.end(), id) != m_binocTags.end())
		return;   // tagged by ScanBinocTags, which logged it
	s_tagBy[id] = 0;
	CoopTrack("game binoculars (one player) TAGGED %s (class %s) at %.0f m: it is on the game's radar list now", pE->GetName(), pE->GetEntityClassName(),
		(pE->GetPos() - m_pGame->GetSystem()->GetViewCamera().GetPos()).Length());
}

bool CCoopManager::IsBinocTagAlert(EntityId id)
{
	if (m_bGuest)
		return CoopNetTagAlert(id);
	IEntity *pE = m_pGame->GetSystem()->GetIEntitySystem()->GetEntity(id);
	IAIObject *pAI = pE ? pE->GetAI() : 0;
	IPipeUser *pPipe = 0;
	if (!pAI || !pAI->CanBeConvertedTo(AIOBJECT_PIPEUSER, (void **)&pPipe) || !pPipe)
		return false;
	IAIObject *pT = pPipe->GetAttentionTarget();
	return pT && pT->GetType() == AIOBJECT_PLAYER;
}

// Tags of dead or removed enemies go (also called by every radar draw).
void CCoopManager::PruneBinocTags()
{
	IEntitySystem *pES = m_pGame->GetSystem()->GetIEntitySystem();
	for (int t = (int)m_binocTags.size() - 1; t >= 0; t--)
	{
		IEntity *pE = pES->GetEntity(m_binocTags[t]);
		CPlayer *pP = 0;
		if (pE && pE->GetContainer())
			pE->GetContainer()->QueryContainerInterface(CIT_IPLAYER, (void **)&pP);
		if (!pE || pE->IsGarbage() || !pP || !pP->IsAlive())
			m_binocTags.erase(m_binocTags.begin() + t);
	}
}

void CCoopManager::ScanBinocTags(int nSlot, EntityId idSelf)
{
	s_pSightGame = m_pGame;
	ISystem *pSystem = m_pGame->GetSystem();
	IEntitySystem *pES = pSystem->GetIEntitySystem();
	float fNow = Now();

	PruneBinocTags();

	// Ten looks a second are enough (each costs a ray per enemy in the middle).
	if (fNow < m_fTagScanAt[nSlot] && m_fTagScanAt[nSlot] - fNow < 1.0f)
		return;
	m_fTagScanAt[nSlot] = fNow + 0.1f;

	// Binoculars just raised: the reasons are logged once the zoom has settled.
	static float s_fDiagAt[COOP_MAX_PLAYERS] = { 0, 0, 0, 0 };
	static string s_szKey[COOP_MAX_PLAYERS];
	static DWORD s_dwLastScan[COOP_MAX_PLAYERS] = { 0, 0, 0, 0 };
	DWORD dwTick = GetTickCount();
	if (dwTick - s_dwLastScan[nSlot] > 600)
	{
		s_fDiagAt[nSlot] = fNow + 0.8f;
		s_szKey[nSlot] = "";
	}
	s_dwLastScan[nSlot] = dwTick;

	// One player: the game draws the view itself, over the whole window
	// (s_viewport and the kept camera are from the last split view).
	bool bSolo = GetPlayerCount() < 2;
	const CCamera &cam = bSolo ? pSystem->GetViewCamera() : CoopViewCam(pSystem, nSlot);
	Matrix34 vm = cam.GetVMatrix();
	Vec3 edge = cam.GetEdgeP();
	float fHalfZ = cam.GetViewSurfaceZ() * 0.5f;
	if (!(fHalfZ > 0) || !(edge.y > 0))
		return;
	int nViewW = bSolo ? pSystem->GetIRenderer()->GetWidth() : s_viewport.w;
	int nViewH = bSolo ? pSystem->GetIRenderer()->GetHeight() : s_viewport.h;
	float fAspect = (nViewW > 0 && nViewH > 0) ? (float)nViewW / (float)nViewH : 4.0f / 3.0f;
	Vec3 vCam = cam.GetPos();
	IPhysicalWorld *pWorld = pSystem->GetIPhysicalWorld();
	IEntity *pSelf = pES->GetEntity(idSelf);
	IPhysicalEntity *pSkipSelf = pSelf ? pSelf->GetPhysics() : 0;
	const int kMask = ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid;

	// Why enemies near the middle are NOT tagged (the three nearest), logged about once a second.
	struct SDiag { float d; char sz[160]; };
	SDiag diag[3];
	int nDiag = 0, nNew = 0;
	char szWhy[96];
	bool bAlready = false;
	char szAlready[64] = "";
	std::vector<EntityId> soloNew;

	IEntityItPtr pIt = pES->GetEntityIterator();
	IEntity *pE;
	while ((pE = pIt->Next()) != 0)
	{
		if (pE->GetId() == idSelf)
			continue;
		if (std::find(m_binocTags.begin(), m_binocTags.end(), pE->GetId()) != m_binocTags.end())
		{
			// Already tagged: say so when it is in the middle of this view.
			Vec3 vT = vm * (pE->GetPos() + Vec3(0, 0, 1.2f));
			if (vT.y >= 1.0f && vT.y < 400.0f)
			{
				float tx = 400.0f + (vT.x / vT.y) * (edge.y / fHalfZ) / fAspect * 400.0f;
				float ty = 300.0f - (vT.z / vT.y) * edge.y / fHalfZ * 300.0f;
				if (fabsf(tx - 400.0f) < 160.0f && fabsf(ty - 300.0f) < 120.0f)
				{
					bAlready = true;
					_snprintf(szAlready, sizeof(szAlready), "%s", pE->GetName());
				}
			}
			continue;
		}
		Vec3 vPos = pE->GetPos();
		float fDist = (vPos - vCam).Length();
		if (fDist > 500.0f)
			continue;
		const char *szRej = TagRejectReason(pE);
		if (szRej && !szRej[0])
			continue;   // not an enemy
		szWhy[0] = 0;
		bool bOk = false;
		if (szRej)
			_snprintf(szWhy, sizeof(szWhy), "not taggable: %s", szRej);
		else if (fDist > 400.0f)
			_snprintf(szWhy, sizeof(szWhy), "too far (limit 400 m)");
		else
		{
			// The chest on the view (800 x 600): near the middle of the binoculars
			// (the game's mask leaves a wide oval; its inner part counts).
			Vec3 vChest = vm * (vPos + Vec3(0, 0, 1.2f));
			float x = 0, y = 0;
			if (vChest.y >= 1.0f)
			{
				x = 400.0f + (vChest.x / vChest.y) * (edge.y / fHalfZ) / fAspect * 400.0f;
				y = 300.0f - (vChest.z / vChest.y) * edge.y / fHalfZ * 300.0f;
			}
			Vec3 vDirTo = vPos - vCam;
			float fBear = RAD2DEG(atan2f(vDirTo.x, -vDirTo.y));
			Vec3 vCA = cam.GetAngles();
			if (vChest.y < 1.0f)
				_snprintf(szWhy, sizeof(szWhy), "behind the view (camera yaw %.0f, enemy bearing %.0f)", vCA.z, fBear);
			else
			{
				// Any part of the body counts, from the chest and head to the legs: close up,
				// or behind low cover, the chest alone can be outside the picture's middle or
				// hidden. In sight: a ray from the eye to that part is not blocked (foliage
				// and small things do not block it).
				static const float s_fPart[4] = { 1.2f, 1.6f, 0.8f, 0.4f };
				char szA[96] = "";
				bool bInPicture = false;
				for (int k = 0; k < 4 && !bOk; k++)
				{
					Vec3 vPart = vm * (vPos + Vec3(0, 0, s_fPart[k]));
					if (vPart.y < 1.0f)
						continue;
					float px = 400.0f + (vPart.x / vPart.y) * (edge.y / fHalfZ) / fAspect * 400.0f;
					float py = 300.0f - (vPart.z / vPart.y) * edge.y / fHalfZ * 300.0f;
					if (fabsf(px - 400.0f) > 330.0f || fabsf(py - 300.0f) > 190.0f)
						continue;
					bInPicture = true;
					bOk = CoopSightClear(pWorld, vCam, vPos + Vec3(0, 0, s_fPart[k]), pSkipSelf, pE->GetPhysics(), szA, sizeof(szA));
				}
				if (!bInPicture)
					_snprintf(szWhy, sizeof(szWhy), "off the middle of the view (%.0f,%.0f of 800x600; camera yaw %.0f, enemy bearing %.0f)", x, y, vCA.z, fBear);
				else if (!bOk)
					_snprintf(szWhy, sizeof(szWhy), "%s", szA);
			}
		}
		szWhy[sizeof(szWhy) - 1] = 0;
		if (!bOk)
		{
			if (fDist < 250.0f)
			{
				int k = nDiag;
				if (nDiag < 3)
					nDiag++;
				else if (fDist < diag[2].d)
					k = 2;
				else
					continue;
				while (k > 0 && diag[k - 1].d > fDist)
				{
					diag[k] = diag[k - 1];
					k--;
				}
				diag[k].d = fDist;
				_snprintf(diag[k].sz, sizeof(diag[k].sz), "%s at %.0f m: %s", pE->GetName(), fDist, szWhy);
				diag[k].sz[sizeof(diag[k].sz) - 1] = 0;
			}
			continue;
		}
		m_binocTags.push_back(pE->GetId());
		if (m_bGuest)
			CoopNetSendTag(pE->GetId());
		s_tagBy[pE->GetId()] = nSlot;
		s_lastTagId[nSlot] = pE->GetId();
		nNew++;
		if (bSolo)
			soloNew.push_back(pE->GetId());
		_snprintf(m_szNotice, sizeof(m_szNotice), "%s: enemy tagged", PlayerName(nSlot).c_str());
		m_fNoticeTime = Now(); m_nNoticeSlot = nSlot;
		CoopTrack("P%d binoculars tagged %s (id %d) at %.0f m: on every player's radar (%d tagged)",
			nSlot + 1, pE->GetName(), (int)pE->GetId(), fDist, (int)m_binocTags.size());
	}
	// One player: also a tag of the game's own, with its sound (once: not again from the game's tracker).
	for (size_t t = 0; t < soloNew.size(); t++)
	{
		char szCode[384];
		_snprintf(szCode, sizeof(szCode),
			"local e = System:GetEntity(%d); if (e and (not e.bShowOnRadar)) then e.bShowOnRadar = 1;"
			" if (MoTrackLayer) then local c = MoTrackLayer.CurrEntities; if (c and c[%d]) then c[%d].bSndPlayed = 1; end;"
			" if (MoTrackLayer.TargetSnd) then Sound:PlaySound(MoTrackLayer.TargetSnd); end; end; end;",
			(int)soloNew[t], (int)soloNew[t], (int)soloNew[t]);
		szCode[sizeof(szCode) - 1] = 0;
		RunScript(szCode);
	}
	if (!nNew && bAlready)
	{
		static float s_fAlreadyAt[COOP_MAX_PLAYERS] = { 0, 0, 0, 0 };
		if (fNow >= s_fAlreadyAt[nSlot] || s_fAlreadyAt[nSlot] - fNow > 5.0f)
		{
			s_fAlreadyAt[nSlot] = fNow + 2.0f;
			_snprintf(m_szNotice, sizeof(m_szNotice), "%s: enemy already tagged", PlayerName(nSlot).c_str());
			m_fNoticeTime = fNow; m_nNoticeSlot = nSlot;
			CoopTrack("P%d binoculars: %s is already tagged", nSlot + 1, szAlready);
		}
	}
	if (!nNew && (fNow >= s_fDiagAt[nSlot] || s_fDiagAt[nSlot] - fNow > 5.0f))
	{
		s_fDiagAt[nSlot] = fNow + 1.0f;
		// only when the reasons change (numbers after the first '(' or digit run are ignored)
		string szKey;
		for (int k = 0; k < nDiag; k++)
		{
			for (const char *c = diag[k].sz; *c && *c != '(' ; c++)
				if (!isdigit((unsigned char)*c))
					szKey += *c;
			szKey += '|';
		}
		if (!nDiag)
			szKey = "none";
		if (szKey != s_szKey[nSlot])
		{
			s_szKey[nSlot] = szKey;
			if (!nDiag)
				CoopTrack("P%d binoculars: no untagged enemy within 250 m", nSlot + 1);
			for (int k = 0; k < nDiag; k++)
				CoopTrack("P%d binoculars: %s", nSlot + 1, diag[k].sz);
		}
	}
}

// Drawn in the player's view (the viewport is theirs), under the HUD.
void CCoopManager::DrawGadgets(int nSlot, EntityId idSelf)
{
	SCoopPlayer &p = m_players[nSlot];
	if (!p.bBinoc && !p.bHeat)
		return;
	ISystem *pSystem = m_pGame->GetSystem();
	if (p.bBinoc)
		ScanBinocTags(nSlot, idSelf);
	ICVar *pTagDbg = pSystem->GetIConsole()->GetCVar("coop_tag_debug");
	if (p.bBinoc && pTagDbg && pTagDbg->GetIVal())
	{
		// Same maths as the tag test and the teammate markers: a cross where the nearest enemy's chest should be.
		const CCamera &cam = CoopViewCam(pSystem, nSlot);
		Matrix34 vm = cam.GetVMatrix();
		Vec3 edge = cam.GetEdgeP();
		float fHalfZ = cam.GetViewSurfaceZ() * 0.5f;
		float fAspect = (s_viewport.w > 0 && s_viewport.h > 0) ? (float)s_viewport.w / (float)s_viewport.h : 4.0f / 3.0f;
		IEntityItPtr pIt = pSystem->GetIEntitySystem()->GetEntityIterator();
		IEntity *pE, *pBest = 0;
		float fBest = 1e12f;
		while ((pE = pIt->Next()) != 0)
		{
			const char *szR = TagRejectReason(pE);
			if (pE->GetId() == idSelf || (szR && !szR[0]))
				continue;
			Vec3 vC = vm * (pE->GetPos() + Vec3(0, 0, 1.2f));
			// the one nearest to the middle of the view, not one behind it
			float d = (vC.y >= 1.0f) ? (vC.x * vC.x + vC.z * vC.z) / (vC.y * vC.y) : 1e9f + vC.y * vC.y;
			if (d < fBest) { fBest = d; pBest = pE; }
		}
		if (pBest && fHalfZ > 0 && edge.y > 0)
		{
			fBest = (pBest->GetPos() - cam.GetPos()).len2();
			Vec3 v = vm * (pBest->GetPos() + Vec3(0, 0, 1.2f));
			float x = -9999, y = -9999;
			if (v.y >= 1.0f)
			{
				x = 400.0f + (v.x / v.y) * (edge.y / fHalfZ) / fAspect * 400.0f;
				y = 300.0f - (v.z / v.y) * edge.y / fHalfZ * 300.0f;
			}
			float cx = x < 0 ? 0 : (x > 800 ? 800 : x), cy = y < 0 ? 0 : (y > 600 ? 600 : y);
			bool bIn = (x >= 0 && x <= 800 && y >= 0 && y <= 600);
			// green cross = inside the view, red box at the edge = outside (clamped)
			MenuRect(cx - 24, cy - 2, 48, 4, bIn ? 0.2f : 1.0f, bIn ? 1.0f : 0.2f, 1.0f, 1.0f);
			MenuRect(cx - 2, cy - 24, 4, 48, bIn ? 0.2f : 1.0f, bIn ? 1.0f : 0.2f, 1.0f, 1.0f);
			static float s_fDbgAt = 0;
			float fNow = Now();
			if (fNow >= s_fDbgAt || s_fDbgAt - fNow > 2.0f)
			{
				s_fDbgAt = fNow + 1.0f;
				Vec3 vA = cam.GetAngles();
				CoopTrack("tagdebug P%d: %s at %.1f m, cross at (%.0f,%.0f) %s; camera yaw %.0f pitch %.0f fov %.1f deg, zoom %.1f, edge.y %.2f halfZ %.2f, viewport %dx%d",
					nSlot + 1, pBest->GetName(), sqrtf(fBest), x, y, bIn ? "inside" : "OUTSIDE", vA.z, vA.x, RAD2DEG(cam.GetFov()), p.fZoom, edge.y, fHalfZ, s_viewport.w, s_viewport.h);
			}
		}
	}
	if (p.bHeat)
	{
		bool bShaders = coop_heat_style->GetIVal() == 1;
		MenuRect(0, 0, 800, 600, 0.05f, 0.12f, 0.45f, bShaders ? 0.3f : 0.45f);
		// Warm bodies: people (enemies, Val, teammates) within 80 m.
		const CCamera &cam = CoopViewCam(pSystem, nSlot);
		Matrix34 vm = cam.GetVMatrix();
		Vec3 edge = cam.GetEdgeP();
		float fHalfX = cam.GetViewSurfaceX() * 0.5f, fHalfZ = cam.GetViewSurfaceZ() * 0.5f;
		// Across the view: the vertical scale over the view's own width/height
		// (the camera's surface size is the full screen's in wide views).
		float fAspect = (s_viewport.w > 0 && s_viewport.h > 0) ? (float)s_viewport.w / (float)s_viewport.h : 4.0f / 3.0f;
		if (!bShaders && fHalfX > 0 && fHalfZ > 0 && edge.y > 0)
		{
			IEntityItPtr pIt = pSystem->GetIEntitySystem()->GetEntityIterator();
			IEntity *pE;
			int nDrawn = 0;
			while ((pE = pIt->Next()) != 0 && nDrawn < 64)
			{
				if (pE->GetId() == idSelf || pE->IsGarbage() || !pE->GetContainer() || pE->IsHidden())
					continue;
				CPlayer *pOther = 0;
				pE->GetContainer()->QueryContainerInterface(CIT_IPLAYER, (void **)&pOther);
				if (!pOther || !pOther->IsAlive())
					continue;
				Vec3 vPos = pE->GetPos();
				if ((vPos - cam.GetPos()).len2() > 80.0f * 80.0f)
					continue;
				Vec3 vLo = vm * (vPos + Vec3(0, 0, 0.1f));
				Vec3 vHi = vm * (vPos + Vec3(0, 0, 1.8f));
				if (vLo.y < 0.2f || vHi.y < 0.2f)
					continue;
				float x = 400.0f + (vLo.x / vLo.y) * (edge.y / fHalfZ) / fAspect * 400.0f;
				float yLo = 300.0f - (vLo.z / vLo.y) * edge.y / fHalfZ * 300.0f;
				float yHi = 300.0f - (vHi.z / vHi.y) * edge.y / fHalfZ * 300.0f;
				float h = yLo - yHi;
				if (!(h > 2.0f) || h > 6000.0f)
					continue;
				// a body is about 0.3 of its height wide, in pixels: the units
				// are 800 x 600 over this view whatever its shape
				float w = h * 0.3f * (4.0f / 3.0f) / fAspect;
				if (x + w < 0 || x - w > 800 || yLo < 0 || yHi > 600)
					continue;
				// A warm glow with a bright edge: the body stays visible inside.
				float x0 = x - w * 0.5f, y0 = yHi, t = w * 0.07f;
				if (t < 1.0f) t = 1.0f;
				if (t > 6.0f) t = 6.0f;
				MenuRect(x0, y0, w, h, 1.0f, 0.55f, 0.1f, 0.16f);
				MenuRect(x0, y0, w, t, 1.0f, 0.8f, 0.25f, 0.75f);
				MenuRect(x0, y0 + h - t, w, t, 1.0f, 0.8f, 0.25f, 0.75f);
				MenuRect(x0, y0, t, h, 1.0f, 0.8f, 0.25f, 0.75f);
				MenuRect(x0 + w - t, y0, t, h, 1.0f, 0.8f, 0.25f, 0.75f);
				nDrawn++;
			}
		}
	}
}

// Teammate markers (as co-op games show their team's nav points): a small
// tag over each teammate's head in their colour with their number and the
// distance, faded when close; a downed teammate's tag is red with DOWN and
// stays on the view's edge, pointing the way, when they are out of sight.
bool CCoopManager::SetSizeOverride(bool bOn)
{
	bool bOld = s_bSizeOverride;
	s_bSizeOverride = bOn;
	return bOld;
}

void CCoopManager::DrawMates(int nSlot, EntityId idSelf)
{
	// (PLAYER MARKERS off: only who is down is shown, a teammate has to find them)
	const bool bDownOnly = !coop_markers || !coop_markers->GetIVal();
	ISystem *pSystem = m_pGame->GetSystem();
	const CCamera &cam = CoopViewCam(pSystem, nSlot);
	Matrix34 vm = cam.GetVMatrix();
	Vec3 edge = cam.GetEdgeP();
	float fHalfX = cam.GetViewSurfaceX() * 0.5f, fHalfZ = cam.GetViewSurfaceZ() * 0.5f;
	if (!(fHalfX > 0) || !(fHalfZ > 0) || !(edge.y > 0))
		return;
	float fAspect = (s_viewport.w > 0 && s_viewport.h > 0) ? (float)s_viewport.w / (float)s_viewport.h : 4.0f / 3.0f;
	// The font places text with the whole screen's size but draws it into the
	// view (as UIHud's CoopFitText): positions scaled to land in the view
	// (b136: labels at twice the marker's place).
	float kx = 1.0f, ky = 1.0f;
	{
		int sw = 0, sh = 0;
		GetScreenSize(pSystem->GetIRenderer(), sw, sh);
		if (sw > 0 && sh > 0 && s_viewport.w > 0 && s_viewport.h > 0)
		{
			kx = (float)s_viewport.w / (float)sw;
			ky = (float)s_viewport.h / (float)sh;
		}
	}
	bool bOldSize = s_bSizeOverride;
	s_bSizeOverride = false;
	CPlayer *pSelf = GetPlayer(idSelf);
	IEntity *pMyVeh = (pSelf && pSelf->m_pVehicle) ? pSelf->m_pVehicle->GetEntity() : 0;
	EntityId idMyRide = m_players[nSlot].idRide;
	SCoopMark marks[COOP_MAX_PLAYERS];
	int nMarks = 0;
	// (top left, drawn later over the whole screen: this view's name, and the message under it)
	SCoopTaken top[2];
	int nTop = 0;
	{
		int nViews = 0;
		for (int i = 0; i < COOP_MAX_PLAYERS; i++)
			if (m_players[i].bActive && !m_players[i].bRemote)
				nViews++;
		float fText = CoopTextScale(), fLine = nViews > 2 ? 12.0f : 14.0f;
		if (nViews > 1)
		{
			SCoopTaken t = { 0, 0, (10.0f + MenuTextWidth(TagName(nSlot).c_str(), 12.0f * fText)) / kx, (6.0f + 13.0f * fText) / ky };
			top[nTop++] = t;
		}
		if (m_szNotice[0] && Now() - m_fNoticeTime < 4.0f && (m_nNoticeSlot < 0 || m_nNoticeSlot == nSlot))
		{
			SCoopTaken t = { 0, 0, (10.0f + MenuTextWidth(m_szNotice, fLine * fText)) / kx, (8.0f + (13.0f + fLine) * fText) / ky };
			top[nTop++] = t;
		}
	}
	for (int j = 0; j < COOP_MAX_PLAYERS; j++)
	{
		SCoopPlayer &m = m_players[j];
		if (j == nSlot || !m.bActive)
			continue;
		EntityId idMate = (j == 0) ? GetP1Id() : m.id;
		CPlayer *pMate = GetPlayer(idMate);
		if (!pMate || idMate == idSelf || pMate->GetEntity()->IsHidden())
			continue;
		bool bDown = m.bDowned && !m.bBledOut;
		bool bOut = m.bDowned && m.bBledOut;      // (nobody can help them: when they are back)
		if (!pMate->IsAlive() && !bDown)
			continue;
		if (bDownOnly && !bDown)
			continue;
		if (bOut && (!m.bWaitsBack || m_fRestartAt > 0))
			continue;
		Vec3 vHead = (bDown || bOut ? DownedPlace(j, pMate->GetEntity()) : pMate->GetEntity()->GetPos()) + Vec3(0, 0, bDown || bOut ? 0.8f : 2.15f);
		float fDist = (vHead - cam.GetPos()).len();
		if (!bDown && !bOut && fDist < 5.0f)
			continue;
		// nobody in the same vehicle (riders a metre away in the boat, b136)
		if (!bDown)
		{
			IEntity *pTheirVeh = pMate->m_pVehicle ? pMate->m_pVehicle->GetEntity() : 0;
			EntityId idTheirRide = m.idRide;
			EntityId idA = pMyVeh ? pMyVeh->GetId() : idMyRide, idB = pTheirVeh ? pTheirVeh->GetId() : idTheirRide;
			if (idA && idA == idB)
				continue;
		}
		Vec3 v = vm * vHead;
		float x, y;
		bool bOff = false;
		if (v.y > 0.2f)
		{
			x = 400.0f + (v.x / v.y) * (edge.y / fHalfZ) / fAspect * 400.0f;
			y = 300.0f - (v.z / v.y) * edge.y / fHalfZ * 300.0f;
			bOff = x < 20 || x > 780 || y < 20 || y > 580;
		}
		else
		{
			// behind the camera: on the side they are on, low in the view
			// (straight behind: bottom centre)
			x = fabsf(v.x) < 0.5f ? 400.0f : (v.x >= 0 ? 800.0f : 0.0f);
			y = fabsf(v.x) < 0.5f ? 560.0f : 450.0f;
			bOff = true;
		}
		if (bOff && !bDown)
			continue;   // only a downed teammate is shown off screen
		if (x < 24) x = 24;
		if (x > 776) x = 776;
		if (y < 24) y = 24;
		if (y > CoopMarkLowest(x)) y = CoopMarkLowest(x);      // (over the HUD, not on it)
		const float *c = CoopPlayerColor(NumOf(j) - 1);
		float r = bDown ? 1.0f : c[0], g = bDown ? 0.2f : c[1], b = bDown ? 0.15f : c[2];
		float a = bDown ? (0.65f + 0.35f * cry_sinf(Now() * 6.0f)) : (fDist < 10.0f ? 0.35f + 0.08f * (fDist - 5.0f) : 0.75f);
		// a small diamond-ish block over the head, the text above it
		MenuRect(x - 3, y - 3, 6, 6, r, g, b, a);
		// Hurt, or down: a small bar under it with their health, or the time left
		// to reach them (it grows back while they are revived).
		{
			float fPart = 1.0f, fBleed = BleedTime();
			int nMax = pMate->m_stats.maxHealth > 0 ? pMate->m_stats.maxHealth : 255;
			if (bOut)
				fPart = 1.0f;
			else if (!bDown)
				fPart = (float)pMate->m_stats.health / (float)nMax;
			else if (m.nReviver >= 0)
				fPart = m.fReviveProgress;
			else if (fBleed > 0)
				fPart = 1.0f - (Now() - m.fDownedTime) / fBleed;
			fPart = fPart < 0 ? 0 : (fPart > 1 ? 1 : fPart);
			if (bDown || fPart < 0.75f)
			{
				const float fW = 26.0f, fH = 3.0f;
				MenuRect(x - fW * 0.5f - 1, y + 5, fW + 2, fH + 2, 0, 0, 0, a * 0.7f);
				if (bDown && m.nReviver >= 0)
					MenuRect(x - fW * 0.5f, y + 6, fW * fPart, fH, 0.3f, 0.9f, 0.3f, a);
				else
					MenuRect(x - fW * 0.5f, y + 6, fW * fPart, fH, bDown || fPart < 0.35f ? 1.0f : 0.95f, bDown || fPart < 0.35f ? 0.2f : 0.8f, 0.15f, a);
			}
		}
		char sz[64];
		const string szTag = TagName(j);
		int nLeft = (int)(BleedTime() - (Now() - m.fDownedTime) + 0.99f);
		if (bDown && !m.bBledOut && m.nReviver < 0 && BleedTime() > 0 && nLeft > 0)
			_snprintf(sz, sizeof(sz), "%s DOWN %.0fm  %d s", szTag.c_str(), fDist, nLeft);
		else if (bDown)
			_snprintf(sz, sizeof(sz), "%s DOWN %.0fm", szTag.c_str(), fDist);
		else if (bOut)
			_snprintf(sz, sizeof(sz), "%s BACK IN %d s", szTag.c_str(), max(1, (int)(RespawnTime() - (Now() - m.fDownedTime) + 0.99f)));
		else if (fDist >= 10.0f)
			_snprintf(sz, sizeof(sz), "%s %.0fm", szTag.c_str(), fDist);
		else
			_snprintf(sz, sizeof(sz), "%s", szTag.c_str());
		sz[sizeof(sz) - 1] = 0;
		// Its place, in the view's 800x600 units (the font's are the whole
		// screen's). The countdowns are larger and on a dark plate: b257's
		// "BACK IN" could not be read in a quarter view.
		SCoopMark &k = marks[nMarks++];
		strcpy(k.sz, sz);
		k.bBig = bDown || bOut;
		k.bEdge = bDown && (x < 30 || x > 770);
		k.fSize = (k.bBig ? 16.0f : 12.0f) * CoopTextScale();
		k.w = MenuTextWidth(sz, k.fSize) / kx + (k.bBig ? 12.0f : 4.0f);
		k.h = k.fSize / ky + (k.bBig ? 4.0f : 0.0f);
		k.x = x;
		if (k.x < k.w * 0.5f + 4) k.x = k.w * 0.5f + 4;
		if (k.x > 796 - k.w * 0.5f) k.x = 796 - k.w * 0.5f;
		k.y = k.bEdge && y + 14 + k.h < CoopMarkLowest(x) ? y + 14 + k.h * 0.5f : y - 6 - k.h * 0.5f;
		k.r = r; k.g = g; k.b = b;
		k.a = bOut ? 1.0f : a;
	}
	// The texts last, the countdowns nearest to their marker; one that would
	// lie over another, or over the HUD, moves (CoopMarks.h).
	const SCoopMark *done[COOP_MAX_PLAYERS];
	int nDone = 0;
	for (int nPass = 0; nPass < 2; nPass++)
		for (int i = 0; i < nMarks; i++)
		{
			SCoopMark &k = marks[i];
			if (k.bBig != (nPass == 0))
				continue;
			CoopMarkPlace(k, done, nDone, top, nTop);
			done[nDone++] = &k;
			if (k.bBig)
				MenuRect(k.x - k.w * 0.5f, k.y - k.h * 0.5f, k.w, k.h, 0, 0, 0, 0.55f);
			MenuText(k.x * kx, k.y * ky, 0, 0, k.sz, k.fSize, k.r, k.g, k.b, k.a, 1);
		}
	s_bSizeOverride = bOldSize;
}

// White fade over the view of a player blinded by a flashbang: full white for
// the first part, then fading out. The viewport is the player's view here.
void CCoopManager::DrawFlash(int nSlot)
{
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	if (!pSS)
		return;
	char szEnd[32], szLen[32];
	_snprintf(szEnd, sizeof(szEnd), "g_CoopFlash%d", nSlot + 1);
	_snprintf(szLen, sizeof(szLen), "g_CoopFlashLen%d", nSlot + 1);
	float fEnd = 0, fLen = 0, fTime = 0;
	if (!CoopGetNumber(pSS, szEnd, fEnd) || !CoopGetNumber(pSS, szLen, fLen) || !CoopGetNumber(pSS, "_time", fTime))
		return;
	float fLeft = fEnd - fTime;
	if (!(fLeft > 0) || !(fLen > 0))
		return;
	if (fLeft > fLen + 1.0f)
	{
		// a time from before a load: forget it
		pSS->SetGlobalValue(szEnd, 0.0f);
		return;
	}
	float fAlpha = fLeft / fLen * 1.6f;
	if (fAlpha > 1.0f)
		fAlpha = 1.0f;
	MenuRect(0, 0, 800, 600, 1.0f, 1.0f, 1.0f, fAlpha);
}

void CCoopManager::DrawCoopHud(int nSlot, const SCoopRect &rc)
{
	CPlayer *pPlayer = GetPlayer(m_players[nSlot].id);
	if (!pPlayer)
		return;
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	float fColor[4] = { 0.9f, 0.95f, 0.8f, 1 };
	pRenderer->Draw2dLabel(rc.x + 12.0f, rc.y + rc.h - 28.0f, 1.5f, fColor, false,
		"HEALTH %d   ARMOR %d", pPlayer->m_stats.health, pPlayer->m_stats.armor);
	pRenderer->Draw2dLabel(rc.x + rc.w - 180.0f, rc.y + rc.h - 28.0f, 1.5f, fColor, false,
		"AMMO %d / %d", pPlayer->m_stats.ammo_in_clip, pPlayer->m_stats.ammo);
}

#endif // FC_LOCAL_COOP

//////////////////////////////////////////////////////////////////////
// Players 2-4 and usable things. The game's use handler (and its prompts) are
// made for its one local player; these give the other players the same.
// bUse: call OnUse(player) on what they touch (returns 1 used, -1 refused, 0 none).
// pLabel: the "open the door" text when they touch a closed door that opens by use.
//////////////////////////////////////////////////////////////////////
static bool CoopScriptFlag(IScriptObject *pObj, const char *szKey, bool &bVal)
{
	int n = 0;
	bool b = false;
	if (pObj->GetValue(szKey, n))
	{
		bVal = n != 0;
		return true;
	}
	if (pObj->GetValue(szKey, b))
	{
		bVal = b;
		return true;
	}
	return false;
}

int CCoopManager::UseNearby(CPlayer *pPlayer, bool bUse, string *pLabel)
{
	ISystem *pSystem = m_pGame->GetSystem();
	IScriptSystem *pSS = pSystem->GetIScriptSystem();
	IPhysicalWorld *pWorld = pSystem->GetIPhysicalWorld();
	IEntity *pEnt = pPlayer->GetEntity();
	if (!pSS || !pWorld || !pEnt)
		return 0;
	Vec3 mins, maxs;
	pEnt->GetBBox(mins, maxs);
	const float fGrow = bUse ? 0.35f : 0.25f;
	mins -= Vec3(fGrow, fGrow, 0.1f);
	maxs += Vec3(fGrow, fGrow, 0.1f);
	IPhysicalEntity **ppList = 0;
	int nCount = pWorld->GetEntitiesInBox(vectorf(mins), vectorf(maxs), ppList, ent_living | ent_rigid | ent_sleeping_rigid | ent_static);
	if (nCount <= 0 || !ppList)
		return 0;

	// The list is the physics' own buffer: copy the ids before calling scripts.
	std::vector<EntityId> ids;
	for (int i = 0; i < nCount; i++)
	{
		// Only physics that belongs to a game entity: static brushes and plants carry
		// other data (taking it for an entity crashed in the script system).
		IEntity *pOther = ppList[i] ? (IEntity *)ppList[i]->GetForeignData(OT_ENTITY) : 0;
		if (!pOther || pOther->IsGarbage() || pOther->GetId() == pEnt->GetId())
			continue;
		if (GetSlotOfEntity(pOther->GetId()) >= 0)
			continue;
		ids.push_back(pOther->GetId());
	}

	int nResult = 0;
	IEntitySystem *pES = pSystem->GetIEntitySystem();
	for (size_t i = 0; i < ids.size(); i++)
	{
		IEntity *pOther = pES->GetEntity(ids[i]);
		IScriptObject *pSO = pOther ? pOther->GetScriptObject() : 0;
		if (!pSO)
			continue;
		HSCRIPTFUNCTION hUse = 0;
		if (pOther->IsGarbage() || !pSO->GetValue("OnUse", hUse) || !hUse)
			continue;
		if (bUse)
		{
			int nRet = 0;
			pSS->BeginCall(hUse);
			pSS->PushFuncParam(pSO);
			pSS->PushFuncParam(pEnt->GetScriptObject());
			pSS->EndCall(nRet);
			pSS->ReleaseFunc(hUse);
			CryLogAlways("[Coop] use %s (%s): %d", pOther->GetName(), pOther->GetEntityClassName(), nRet);
			if (nRet == 1)
				return 1;
			nResult = -1;
			continue;
		}
		pSS->ReleaseFunc(hUse);
		if (!pLabel)
			continue;

		// Doors: the same text the door shows the local player.
		_SmartScriptObject soProps(pSS, true);
		bool bAuto = true, bLocked = false, bClosed = false;
		if (!pSO->GetValue("Properties", soProps) || !CoopScriptFlag(soProps, "bAutomatic", bAuto))
			continue;
		CoopScriptFlag(soProps, "bLocked", bLocked);
		if (bLocked)
			continue;
		bool bPrompt;
		if (CoopScriptFlag(pSO, "isclosed", bClosed))
			bPrompt = bClosed && bAuto;          // Door: opens by use while closed
		else
			bPrompt = !bAuto;                    // AutomaticDoor set to open by use
		if (!bPrompt)
			continue;
		static string s_szOpenDoor;
		if (s_szOpenDoor.empty())
		{
			const char *sz = 0;
			if (pSS->BeginCall("Localize"))
			{
				pSS->PushFuncParam("OpenDoor");
				pSS->EndCall(sz);
			}
			s_szOpenDoor = (sz && sz[0]) ? sz : "Press USE button to open the door";
		}
		*pLabel = s_szOpenDoor;
		return 0;
	}
	return nResult;
}

// How much players 2-4's view zooms when they aim: the weapon's first zoom step
// if it has one, else a light zoom (iron sights) or a scope zoom.
float CCoopManager::GetAimZoom(CPlayer *pPlayer)
{
	CWeaponClass *pWeapon = pPlayer->GetSelectedWeapon();
	IScriptObject *pSO = pWeapon ? pWeapon->GetScriptObject() : 0;
	float fZoom = 1.35f;
	if (pSO)
	{
		IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
		_SmartScriptObject soSteps(pSS, true);
		float fStep = 0;
		bool bAimMode = false;
		int nSlot = GetSlotOfEntity(pPlayer->GetEntity()->GetId());
		if (nSlot > 0 && HasScope(pPlayer))
		{
			if (pSO->GetValue("ZoomSteps", soSteps) && soSteps->GetAt(ScopeStep(nSlot, pPlayer), fStep) && fStep > 1.0f)
				return fStep > 20.0f ? 20.0f : fStep;      // (sniper rifle 3, 6, 12, 18)
			fStep = 0;
		}
		if (pSO->GetValue("ZoomSteps", soSteps) && soSteps->GetAt(1, fStep) && fStep > 1.0f)
			fZoom = fStep;
		else if (!(CoopScriptFlag(pSO, "AimMode", bAimMode) && bAimMode))
			fZoom = 1.6f;
	}
	if (fZoom > 8.0f)
		fZoom = 8.0f;
	return fZoom;
}

// Weapons whose zoom is a scope picture in the original game (sniper rifle,
// launcher, AG36, OICW): the weapon can zoom, has no iron-sight mode, and its
// fire mode in use allows it.
bool CCoopManager::HasScope(CPlayer *pPlayer)
{
	return CanAim(pPlayer, true);
}

// The weapon in hand can aim at all (bScopeOnly: through a scope picture).
bool CCoopManager::CanAim(CPlayer *pPlayer, bool bScopeOnly)
{
	CWeaponClass *pWeapon = pPlayer->GetSelectedWeapon();
	IScriptObject *pSO = pWeapon ? pWeapon->GetScriptObject() : 0;
	if (!pSO)
		return false;
	bool bFlag = false;
	if (CoopScriptFlag(pSO, "NoZoom", bFlag) && bFlag)
		return false;
	if (bScopeOnly && CoopScriptFlag(pSO, "AimMode", bFlag) && bFlag)
		return false;
	IScriptSystem *pSS = m_pGame->GetSystem()->GetIScriptSystem();
	_SmartScriptObject soParams(pSS, true);
	IScriptObject *pPlayerSO = pPlayer->GetEntity()->GetScriptObject();
	if (pPlayerSO && pPlayerSO->GetValue("fireparams", soParams) && CoopScriptFlag(soParams, "no_zoom", bFlag) && bFlag)
		return false;
	return true;
}

// The zoom step of this player's scope (from 1); another weapon starts at the first.
static int s_nScopeStep[COOP_MAX_PLAYERS];
static bool s_bScopeWalked[COOP_MAX_PLAYERS];      // the scope came down because they moved (ScopeMoves)
static int s_nScopeWeapon[COOP_MAX_PLAYERS];
int CCoopManager::ScopeStep(int nSlot, CPlayer *pPlayer)
{
	if (nSlot < 0 || nSlot >= COOP_MAX_PLAYERS || !pPlayer)
		return 1;
	int nWeapon = (int)pPlayer->GetSelectedWeaponId();
	if (s_nScopeWeapon[nSlot] != nWeapon || s_nScopeStep[nSlot] < 1)
	{
		s_nScopeWeapon[nSlot] = nWeapon;
		s_nScopeStep[nSlot] = 1;
	}
	return s_nScopeStep[nSlot];
}

// Looking through a scope, D-pad up / down zooms in / out (the mouse wheel's job in the original
// game) and does nothing else. nKeep: buttons that aim or fire, never taken away.
void CCoopManager::ScopeButtons(int nSlot, CPlayer *pPlayer, SCoopPadState &pad, unsigned int nKeep)
{
	const unsigned int nMask = (COOP_PAD_UP | COOP_PAD_DOWN) & ~nKeep;
	const SCoopPlayer &p = m_players[nSlot];
	if (!p.bAiming)
		s_nScopeStep[nSlot] = 1;      // (each look through it starts at the first step, as player 1's does)
	if (!((pad.buttons | pad.pressed) & nMask) || !p.bAiming || p.bBinoc || !pPlayer)
		return;
	if (p.bDowned || p.idRide || pPlayer->m_pVehicle || !pPlayer->IsAlive() || !HasScope(pPlayer))
		return;
	int nDir = (pad.pressed & nMask & COOP_PAD_UP) ? 1 : (pad.pressed & nMask & COOP_PAD_DOWN) ? -1 : 0;
	pad.buttons &= ~nMask;
	pad.pressed &= ~nMask;
	if (!nDir || (nSlot > 0 && !IsScoped(nSlot, pPlayer)))
		return;            // (trigger held, scope down because they walk: still not the flashlight)
	if (nSlot == 0)
	{
		// (player 1 has the game's own scope)
		RunScript(nDir > 0 ? "if (ClientStuff and ClientStuff.vlayers:IsActive(\"WeaponScope\")) then ZoomView:ZoomIn(); end"
			: "if (ClientStuff and ClientStuff.vlayers:IsActive(\"WeaponScope\")) then ZoomView:ZoomOut(); end");
		return;
	}
	CWeaponClass *pWeapon = pPlayer->GetSelectedWeapon();
	IScriptObject *pSO = pWeapon ? pWeapon->GetScriptObject() : 0;
	_SmartScriptObject soSteps(m_pGame->GetSystem()->GetIScriptSystem(), true);
	int nStep = ScopeStep(nSlot, pPlayer) + nDir;
	float fStep = 0;
	if (nStep >= 1 && pSO && pSO->GetValue("ZoomSteps", soSteps) && soSteps->GetAt(nStep, fStep) && fStep > 1.0f)
	{
		s_nScopeStep[nSlot] = nStep;
		CoopTrack("P%d scope: zoom step %d (%.0fx)", nSlot + 1, nStep, fStep);
	}
	else
		CoopTrack("P%d scope: stays at step %d, weapon %d has no step %d", nSlot + 1, nStep - nDir, (int)pPlayer->GetSelectedWeaponId(), nStep);
}

// Players 2-4 holding aim with such a weapon: not while down, riding, at a
// mounted gun, reloading, swimming or in a cutscene (as player 1's scope).
bool CCoopManager::IsScoped(int nSlot, CPlayer *pPlayer)
{
	if (nSlot <= 0 || !pPlayer)
		return false;
	const SCoopPlayer &p = m_players[nSlot];
	return p.bAiming && !p.bBinoc && !p.bDowned && !p.idRide && pPlayer->IsAlive() && !pPlayer->m_pVehicle
		&& !pPlayer->m_pMountedWeapon && !pPlayer->m_stats.reloading && !pPlayer->IsSwimming() && !IsCutscene()
		&& !s_bScopeWalked[nSlot] && HasScope(pPlayer);
}

// The gun in the hands of everybody who plays at this PC is on their screen. The scripts show it
// when it is taken in hand, but only if the player lives and is the one at the screen at that
// moment: a joined player's body gets its gun before its health (Pier, 524: nothing drawn, ammo
// and shots all right, the next weapon showed). Same watch for every other way to a body or gun.
void CCoopManager::CheckGunShown()
{
	static EntityId s_idBody[COOP_MAX_PLAYERS] = { 0, 0, 0, 0 };
	static float s_fBody[COOP_MAX_PLAYERS], s_fSince[COOP_MAX_PLAYERS];
	static bool s_bSaid[COOP_MAX_PLAYERS];
	static int s_nTries[COOP_MAX_PLAYERS];
	static float s_fLastTry[COOP_MAX_PLAYERS];
	static int s_nLevel[COOP_MAX_PLAYERS];
	if (!m_bGuest && !IsCoopSession())
		return;
	const float fNow = CoopSeconds();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &p = m_players[i];
		const EntityId id = i == 0 ? GetP1Id() : p.id;
		CPlayer *pMe = (i == 0 || (p.bActive && !p.bRemote)) ? GetPlayer(id) : 0;
		IEntity *pEnt = pMe ? pMe->GetEntity() : 0;
		if (!pEnt)
		{
			s_idBody[i] = 0;
			s_fSince[i] = 0;
			continue;
		}
		// (a load can give the same number to the new body; one that lay dead starts again, too)
		if (s_idBody[i] != id || s_nLevel[i] != m_nLevelCounter || !pMe->IsAlive() || pMe->m_stats.health <= 0)
		{
			s_idBody[i] = id;
			s_nLevel[i] = m_nLevelCounter;
			s_fBody[i] = fNow;
			s_fSince[i] = 0;
			s_bSaid[i] = false;
			s_nTries[i] = 0;
		}
		CPlayer::PlayerStats &st = pMe->m_stats;
		const int nGun = pMe->GetSelectedWeaponId();
		CWeaponClass *pW = nGun > 0 ? pMe->GetSelectedWeapon() : 0;
		IEntityCharacter *pCI = pEnt->GetCharInterface();
		ICryCharInstance *pWant = pW ? pW->GetCoopCharacter(i) : 0;
		if (!pWant || !pCI || !pMe->IsAlive() || st.health <= 0 || p.bDowned || p.idRide || pMe->m_pVehicle || pMe->m_pMountedWeapon
			|| !pMe->m_bFirstPerson || st.reloading || st.onLadder || pMe->IsSwimming() || p.bBinoc || (i > 0 && p.bAiming) || IsCutscene())
		{
			s_fSince[i] = 0;
			continue;
		}
		const bool bNone = !pCI->GetCharacter(1);
		if (!bNone && st.drawfpweapon)
		{
			s_fSince[i] = 0;
			if (!s_bSaid[i] && fNow - s_fBody[i] > 3.0f)
			{
				s_bSaid[i] = true;
				CoopTrack("gun on the screen: P%d yes (weapon %d)", NumOf(i), nGun);
			}
			continue;
		}
		if (s_fSince[i] <= 0)
			s_fSince[i] = fNow;
		const bool bNewBody = fNow - s_fBody[i] < 3.0f;
		// (a new body: in the picture in which it gets its health, before that one is drawn)
		if (!bNewBody && fNow - s_fSince[i] < 0.5f)
			continue;
		// (hidden again and again: then something wants it so, left alone for a while)
		if (s_nTries[i] >= 3 && fNow - s_fLastTry[i] < 20.0f)
			continue;
		if (s_nTries[i] >= 3)
			s_nTries[i] = 0;
		s_fSince[i] = 0;
		if (i == 0)
		{
			// (a scope or the binoculars hide it on purpose)
			RunScript("g_CoopGunHid = 0; if (ClientStuff and ClientStuff.vlayers and (ClientStuff.vlayers:IsActive(\"Binoculars\") or ClientStuff.vlayers:IsActive(\"WeaponScope\"))) then g_CoopGunHid = 1; end");
			int nHid = 0;
			if (CoopGetNumber(m_pGame->GetSystem()->GetIScriptSystem(), "g_CoopGunHid", nHid) && nHid)
				continue;
		}
		s_nTries[i]++;
		s_fLastTry[i] = fNow;
		{
			SCoopLocalAs as(m_bGuest ? i : 0);
			const EntityId idPrev = m_bGuest ? INVALID_WID : BeginPartnerScope(id);
			pMe->SelectWeapon(-1, false);
			pMe->SelectWeapon(nGun, false);
			st.drawfpweapon = true;
			if (!m_bGuest)
				EndPartnerScope(idPrev);
		}
		CoopTrack("%sgun on the screen: P%d did not see weapon %d (%s), taken out again: %s", bNewBody ? "" : "error: ", NumOf(i), nGun,
			bNone ? "no model in the hands" : "hidden", pMe->GetSelectedWeaponId() == nGun && pCI->GetCharacter(1) ? "there now" : "STILL not");
	}
}

// As the original game does with its scope (BasicWeapon.lua, outOfScopeTime): half a second of moving on
// foot takes it down, and it does not come up while running. With the trigger still held it is back
// when they stand (player 1: PadAimP1).
void CCoopManager::ScopeMoves(int nSlot, CPlayer *pPlayer)
{
	static float s_fMovesSince[COOP_MAX_PLAYERS];
	if (nSlot <= 0 || nSlot >= COOP_MAX_PLAYERS)
		return;
	const SCoopPlayer &p = m_players[nSlot];
	const float fNow = CoopSeconds();
	if (!p.bAiming || p.bBinoc || !(pPlayer->m_stats.moving || pPlayer->m_stats.running))
	{
		s_fMovesSince[nSlot] = 0;
		s_bScopeWalked[nSlot] = !p.bAiming && pPlayer->m_stats.running;      // (pressed while running: not yet)
		return;
	}
	if (s_fMovesSince[nSlot] <= 0 || fNow < s_fMovesSince[nSlot])
		s_fMovesSince[nSlot] = fNow;
	if (fNow - s_fMovesSince[nSlot] > 0.5f)
	{
		s_bScopeWalked[nSlot] = true;
		s_nScopeStep[nSlot] = 1;
	}
}

// Iron sights: the gun comes up to the middle of the view in half a second and goes down the same
// way. The original does that for player 1 only (WeaponScope.lua, target_pos; the same places here).
void CCoopManager::GunToSights(int nSlot, CPlayer *pPlayer, bool bScope)
{
	static float s_fUp[COOP_MAX_PLAYERS];
	static int s_nWeapon[COOP_MAX_PLAYERS];
	CWeaponClass *pWeapon = pPlayer->GetSelectedWeapon();
	if (nSlot <= 0 || nSlot >= COOP_MAX_PLAYERS || !pWeapon)
		return;
	const SCoopPlayer &p = m_players[nSlot];
	if (s_nWeapon[nSlot] != pPlayer->GetSelectedWeaponId() || pPlayer->m_stats.reloading)
		s_fUp[nSlot] = 0;            // (at once, as in the original)
	s_nWeapon[nSlot] = pPlayer->GetSelectedWeaponId();
	const bool bUp = p.bAiming && !bScope && !p.bBinoc && !p.bDowned && !p.idRide && pPlayer->IsAlive() && !pPlayer->m_pVehicle
		&& !pPlayer->m_pMountedWeapon && !pPlayer->m_stats.reloading && !pPlayer->IsSwimming() && CanAim(pPlayer, false);
	const float fStep = m_pGame->GetSystem()->GetITimer()->GetFrameTime() * 2.0f;
	s_fUp[nSlot] = CLAMP(s_fUp[nSlot] + (bUp ? fStep : -fStep), 0.0f, 1.0f);
	Vec3 v(0.11f, 0.09f, 0.05f);
	if (stricmp(pWeapon->GetName().c_str(), "M4") == 0)
		v = Vec3(0.09f, 0.01f, 0.03f);
	else if (stricmp(pWeapon->GetName().c_str(), "MP5") == 0)
		v = Vec3(0.05f, 0.04f, 0.03f);
	pWeapon->SetCoopFpvPos(nSlot, v * s_fUp[nSlot]);
}

// What the original game sets while somebody aims: "aiming", and no running (iron sights too).
void CCoopManager::AimState(int nSlot, CPlayer *pPlayer, bool bScope)
{
	const SCoopPlayer &p = m_players[nSlot];
	pPlayer->m_stats.aiming = p.bAiming;
	if (p.bRemote)
		return;            // (their own PC does this and sends where they are)
	GunToSights(nSlot, pPlayer, bScope);
	if (bScope && !IsScoped(nSlot, pPlayer))
		pPlayer->m_stats.aiming = false;
	pPlayer->m_stats.bForceWalk = pPlayer->m_stats.aiming && !p.bBinoc && !pPlayer->m_stats.reloading && CanAim(pPlayer, false);
}

void CCoopManager::DropViewLayers(CPlayer *pPlayer)
{
	char szDrop[96];
	_snprintf(szDrop, sizeof(szDrop), "if (Coop_DropViewLayers) then Coop_DropViewLayers(%d); end", (int)pPlayer->GetEntity()->GetId());
	szDrop[sizeof(szDrop) - 1] = 0;
	RunScript(szDrop);
}

bool CCoopManager::IsInMenuOverlay() const
{
	return m_pGame->m_bMenuOverlay;
}

//////////////////////////////////////////////////////////////////////
// A player died (bled out, or killed outright): everyone goes back to the last
// co-op checkpoint, a moment later so the death is seen.
//////////////////////////////////////////////////////////////////////
void CCoopManager::RestartAfterDeath(int nSlot)
{
	if (m_fRestartAt > 0)
		return;
	m_fRestartAt = Now() + 2.5f;
	if (nSlot == -2)
		_snprintf(m_szNotice, sizeof(m_szNotice), "Mission failed - back to the last checkpoint");
	else if (nSlot < 0)
		_snprintf(m_szNotice, sizeof(m_szNotice), "Everyone is down - back to the last checkpoint");
	else if (m_players[nSlot].bBledOut)
		_snprintf(m_szNotice, sizeof(m_szNotice), "%s bled out - back to the last checkpoint", PlayerName(nSlot).c_str());
	else
		_snprintf(m_szNotice, sizeof(m_szNotice), "%s died - back to the last checkpoint", PlayerName(nSlot).c_str());
	m_fNoticeTime = Now(); m_nNoticeSlot = -1;
	const char *szWhy = nSlot == -2 ? "mission failed" : (nSlot < 0 ? "everyone is down" : "a player died or bled out");
	CryLogAlways("[Coop] %s (P%d): restarting from the last checkpoint", szWhy, nSlot + 1);
	CoopTrack("RESTART from the last checkpoint: %s (P%d)", szWhy, nSlot + 1);
}

void CCoopManager::UpdateRestart()
{
	if (m_fRestartAt <= 0 || Now() < m_fRestartAt)
		return;
	m_fRestartAt = 0;
	ScanCoopSaves();
	if (m_saves.empty())
	{
		// (a full disk, saves deleted meanwhile) the level from its start
		const char *szLevel = m_pGame->GetLevelName();
		CryLogAlways("[Coop] no co-op checkpoint to go back to: level %s again", szLevel ? szLevel : "?");
		CoopTrack("no co-op checkpoint to go back to: level %s from its start", szLevel ? szLevel : "?");
		if (!szLevel || !szLevel[0])
			return;
		m_nPendingSession = 1;
		char szStart[512];
		_snprintf(szStart, sizeof(szStart),
			"local l = \"%s\"; local s = l;"
			"if (DEFIANT) then for i, t in DEFIANT do if (strlower(t[1]) == strlower(l)) then s = t[1]..\" \"..t[2]; end; end; end;"
			"UI:TerminateGame(); setglobal(\"g_LevelStated\", 0); setglobal(\"g_GameType\", \"Default\");"
			"Game:SendMessage(\"StartLevel \"..s);", szLevel);
		szStart[sizeof(szStart) - 1] = 0;
		RunScript(szStart);
		return;
	}
	string szSave = m_saves[0].szFile;
	CryLogAlways("[Coop] loading co-op save %s (restart after a death)", szSave.c_str());
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		m_players[i].bDowned = false; m_players[i].bBledOut = false;
		m_players[i].fDownedTime = 0;
		m_players[i].fReviveProgress = 0;
	}
	m_nPendingSession = 1;
	char szCode[512];
	_snprintf(szCode, sizeof(szCode),
		"UI:TerminateGame();"
		"setglobal(\"g_LevelStated\", 0);"
		"setglobal(\"g_GameType\", \"Default\");"
		"Game:SendMessage(\"LoadGame %s\");",
		szSave.c_str());
	RunScript(szCode);
}
