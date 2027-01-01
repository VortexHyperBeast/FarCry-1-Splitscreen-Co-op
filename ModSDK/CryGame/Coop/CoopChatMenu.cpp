//////////////////////////////////////////////////////////////////////
// Far Cry co-op: the CHAT settings page. A sub-page of the ONLINE CO-OP screen (the button
// CHAT SETTINGS there): chat key, placement, opacity, auto-hide, with a game picture and a
// sample chat over it that follows every change at once. Mouse, keyboard and controller.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopInput.h"
#include "CoopChat.h"
#include "Game.h"
#include <IRenderer.h>
#include <IInput.h>
#include <ITimer.h>

void CoopTrack(const char *szFormat, ...);

enum { CH_KEY = 0, CH_POS, CH_OPACITY, CH_AUTO, CH_BACK, CH_COUNT };

static const float s_rc[CH_COUNT][4] =
{
	{ 470,  90, 290, 40 }, { 470, 140, 290, 40 }, { 470, 190, 290, 40 }, { 470, 240, 290, 40 },
	{ 325, 540, 150, 36 },
};
static const char *s_posNames[4] = { "BOTTOM LEFT", "BOTTOM RIGHT", "TOP LEFT", "TOP RIGHT" };

static struct SChatPage
{
	bool   bOn;
	int    nSel;
	bool   bWaitKey;
	string szMessage;
	bool   bStick;
	SChatPage() : bOn(false), nSel(CH_KEY), bWaitKey(false), bStick(false) {}
} s_cp;

bool CCoopManager::ChatMenuActive() const
{
	return s_cp.bOn;
}

void CCoopManager::ChatMenuOpen()
{
	s_cp.bOn = true;
	s_cp.nSel = CH_KEY;
	s_cp.bWaitKey = false;
	s_cp.szMessage = "";
	s_cp.bStick = true;
	CoopTrack("chat page opened");
}

void CCoopManager::ChatMenuClose()
{
	if (s_cp.bOn)
		SaveCoopSettings();
	s_cp.bOn = false;
	s_cp.bWaitKey = false;
}

// A press (mouse, A, ENTER) or a step (LEFT / RIGHT: nDir -1 / +1) on a row.
static void Change(CCoopManager *pCoop, int nRow, int nDir)
{
	s_cp.szMessage = "";
	switch (nRow)
	{
	case CH_KEY:
		if (nDir == 0)
		{
			s_cp.bWaitKey = true;
			s_cp.szMessage = "Press the new key on the keyboard (ESC or B: keep the old one).";
		}
		break;
	case CH_POS:
		CoopChatSetPos((CoopChatPos() + (nDir < 0 ? 3 : 1)) % 4);
		break;
	case CH_OPACITY:
		{
			int n = CoopChatOpacity();
			n = nDir == 0 ? (n >= 100 ? 20 : n + 10) : n + nDir * 10;
			CoopChatSetOpacity(n);
		}
		break;
	case CH_AUTO:
		CoopChatSetAutoHide(!CoopChatAutoHide());
		break;
	}
	if (nRow != CH_KEY && nRow != CH_BACK)
		pCoop->SaveCoopSettings();
}

static int NextRow(int nFrom, int nDy)
{
	int n = nFrom + nDy;
	return n < 0 ? 0 : (n >= CH_COUNT ? CH_COUNT - 1 : n);
}

void CCoopManager::ChatMenuUpdate()
{
	ISystem *pSystem = m_pGame->GetSystem();
	IInput *pInput = pSystem->GetIInput();
	if (m_nFrame == m_nMenuOpenFrame)
		return;
	if (pInput && !pSystem->GetIConsole()->IsOpened())
	{
		float fOldX = m_fCursorX, fOldY = m_fCursorY;
		if (m_pGame->m_bMenuOverlay)
		{
			m_fCursorX = pInput->MouseGetVScreenX();
			m_fCursorY = pInput->MouseGetVScreenY();
		}
		else
		{
			m_fCursorX += pInput->MouseGetDeltaX();
			m_fCursorY += pInput->MouseGetDeltaY();
		}
		m_fCursorX = CLAMP(m_fCursorX, 0.0f, 799.0f);
		m_fCursorY = CLAMP(m_fCursorY, 0.0f, 599.0f);
		int nAt = -1;
		for (int i = 0; i < CH_COUNT; i++)
			if (m_fCursorX >= s_rc[i][0] && m_fCursorX < s_rc[i][0] + s_rc[i][2] && m_fCursorY >= s_rc[i][1] && m_fCursorY < s_rc[i][1] + s_rc[i][3])
				nAt = i;
		if (nAt >= 0 && (fabsf(m_fCursorX - fOldX) + fabsf(m_fCursorY - fOldY) > 0.5f) && !s_cp.bWaitKey)
			s_cp.nSel = nAt;

		if (s_cp.bWaitKey)
		{
			// The next key: one the game does not use becomes the chat key.
			if (pInput->KeyPressed(XKEY_ESCAPE))
			{
				s_cp.bWaitKey = false;
				s_cp.szMessage = "";
			}
			else
			{
				int nKey = 0;
				for (int k = XKEY_A; k <= XKEY_Z && !nKey; k++)
					if (pInput->KeyPressed(k)) nKey = k;
				for (int k = XKEY_0; k <= XKEY_9 && !nKey; k++)
					if (pInput->KeyPressed(k)) nKey = k;
				for (int k = XKEY_F1; k <= XKEY_F12 && !nKey; k++)
					if (pInput->KeyPressed(k)) nKey = k;
				static const int s_more[] = { XKEY_TAB, XKEY_SPACE, XKEY_RETURN, XKEY_BACKSPACE, XKEY_MINUS, XKEY_EQUALS, XKEY_SLASH, XKEY_PERIOD, XKEY_COMMA, XKEY_SEMICOLON, XKEY_APOSTROPHE, XKEY_LBRACKET, XKEY_BACKSLASH, 0 };
				for (int k = 0; s_more[k] && !nKey; k++)
					if (pInput->KeyPressed(s_more[k])) nKey = s_more[k];
				if (nKey)
				{
					if (CoopChatKeyAllowed(nKey))
					{
						CoopChatSetKey(nKey);
						SaveCoopSettings();
						s_cp.bWaitKey = false;
						s_cp.szMessage = "";
						CoopTrack("chat page: key %s", CoopChatKeyName(nKey));
					}
					else
					{
						static char s_sz[160];
						_snprintf(s_sz, sizeof(s_sz), "That key is used by the game. Choose one of: %s", CoopChatKeyList());
						s_sz[sizeof(s_sz) - 1] = 0;
						s_cp.szMessage = s_sz;
					}
				}
			}
			// (a controller got here too: it must get out again without a keyboard)
			for (int k = 0; k < COOP_MAX_PADS; k++)
				if (m_input.GetPad(k).connected && m_input.GetPad(k).Pressed(COOP_PAD_B))
				{
					s_cp.bWaitKey = false;
					s_cp.szMessage = "";
				}
			return;
		}

		if (pInput->KeyPressed(XKEY_ESCAPE))
		{
			ChatMenuClose();
			return;
		}
		if (pInput->MousePressed(XKEY_MOUSE1) && nAt >= 0)
		{
			s_cp.nSel = nAt;
			if (nAt == CH_BACK)
			{
				ChatMenuClose();
				return;
			}
			// opacity: the left half lowers, the right half raises
			Change(this, nAt, nAt == CH_OPACITY ? (m_fCursorX < s_rc[nAt][0] + s_rc[nAt][2] * 0.5f ? -1 : 1) : 0);
		}
		if (pInput->KeyPressed(XKEY_DOWN)) s_cp.nSel = NextRow(s_cp.nSel, 1);
		if (pInput->KeyPressed(XKEY_UP))   s_cp.nSel = NextRow(s_cp.nSel, -1);
		if (pInput->KeyPressed(XKEY_LEFT))  Change(this, s_cp.nSel, -1);
		if (pInput->KeyPressed(XKEY_RIGHT)) Change(this, s_cp.nSel, 1);
		if (pInput->KeyPressed(XKEY_RETURN) || pInput->KeyPressed(XKEY_SPACE))
		{
			if (s_cp.nSel == CH_BACK)
			{
				ChatMenuClose();
				return;
			}
			Change(this, s_cp.nSel, 0);
		}
	}

	bool bStick = false;
	for (int k = 0; k < COOP_MAX_PADS && !s_cp.bWaitKey; k++)
	{
		const SCoopPadState &pad = m_input.GetPad(k);
		if (!pad.connected)
			continue;
		int dx = 0, dy = 0;
		if (pad.Pressed(COOP_PAD_RIGHT)) dx = 1;
		else if (pad.Pressed(COOP_PAD_LEFT)) dx = -1;
		else if (pad.Pressed(COOP_PAD_DOWN)) dy = 1;
		else if (pad.Pressed(COOP_PAD_UP)) dy = -1;
		if (fabsf(pad.lx) > 0.6f || fabsf(pad.ly) > 0.6f)
		{
			if (!s_cp.bStick)
			{
				if (fabsf(pad.lx) > fabsf(pad.ly)) dx = pad.lx > 0 ? 1 : -1;
				else dy = pad.ly > 0 ? -1 : 1;
				s_cp.bStick = true;
			}
			bStick = true;
		}
		else if (fabsf(pad.lx) > 0.3f || fabsf(pad.ly) > 0.3f)
			bStick = true;
		if (dy)
			s_cp.nSel = NextRow(s_cp.nSel, dy);
		if (dx)
			Change(this, s_cp.nSel, dx);
		if (pad.Pressed(COOP_PAD_B))
		{
			ChatMenuClose();
			return;
		}
		if (pad.Pressed(COOP_PAD_A))
		{
			if (s_cp.nSel == CH_BACK)
			{
				ChatMenuClose();
				return;
			}
			Change(this, s_cp.nSel, 0);
		}
	}
	s_cp.bStick = bStick;
}

void CCoopManager::ChatMenuDraw()
{
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	const float gold[3] = { 0.9f, 0.75f, 0.35f };
	float fNow = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();

	pRenderer->Set2DMode(1, pRenderer->GetWidth(), pRenderer->GetHeight());
	pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
	MenuRect(0, 0, 800, 600, 0.06f, 0.08f, 0.07f, 1);
	{
		float uv[4];
		int nBg = GetMenuBackground(uv);
		if (nBg)
		{
			pRenderer->Draw2dImage(0, 0, 800, 600, nBg, uv[0], uv[1], uv[2], uv[3], 0, 1, 1, 1, 1, 0);
			MenuRect(0, 0, 800, 600, 0.03f, 0.04f, 0.035f, 0.72f);
		}
	}
	MenuText(200, 14, 400, 30, "CHAT", 22, 1, 0.85f, 0.45f, 1, 1);
	MenuText(40, 56, 400, 18, "HOW IT LOOKS (CHANGES AT ONCE)", 12, 1, 0.85f, 0.45f, 1, 1);

	// The picture with a sample chat over it.
	const float px = 40, py = 80, pw = 400, ph = 300;
	int nTex = MenuTexture("Textures/Coop/chat_preview.dds");
	DrawPicture(px, py, pw, ph, nTex, "(picture missing: copy the Textures folder)");
	{
		SChatCanvas c;
		c.ox = px + 2; c.oy = py + 2;
		c.sx = (pw - 4) / 800.0f; c.sy = (ph - 4) / 600.0f;
		c.tx = c.sx; c.ty = c.sy;
		c.fk = (c.sx + c.sy) * 0.5f;
		c.fOpacity = CoopChatOpacity() * 0.01f;
		c.nPos = CoopChatPos();
		c.nMaxRows = 6;
		// Auto-hide shown as it works: 6 s, a fade, a pause, a new line every 10 s.
		float fPhase = fmodf(fNow, 10.0f);
		c.fVis = !CoopChatAutoHide() ? 1.0f : (fPhase < 6.0f ? 1.0f : max(0.0f, 1.0f - (fPhase - 6.0f) / 0.8f));
		SChatShow lines[4];
		lines[0].szName = "Alex";  lines[0].szText = "anyone near the boat?";        lines[0].nColor = 1;
		lines[1].szName = "Sam";   lines[1].szText = "on my way, cover me";          lines[1].nColor = 2;
		lines[2].szName = "You";   lines[2].szText = "wait at the dock, two guards on the left";  lines[2].nColor = 0;
		lines[3].szName = "Alex";  lines[3].szText = "ok!";                           lines[3].nColor = 1;
		DrawChatCanvas(c, lines, 4, 0);
	}
	MenuText(px, py + ph + 4, pw, 14, CoopChatAutoHide() ? "Auto-hide: after 6 s the chat fades, a new line brings it back (repeats)." : "Auto-hide is off: the chat stays.", 10, 0.8f, 0.85f, 0.8f, 1, 1);

	for (int i = 0; i < CH_COUNT; i++)
	{
		const float *rc = s_rc[i];
		bool bSel = i == s_cp.nSel;
		MenuRect(rc[0], rc[1], rc[2], rc[3], 0.18f, 0.16f, 0.11f, bSel ? 1.0f : 0.88f);
		MenuOutline(rc[0], rc[1], rc[2], rc[3], bSel ? 3.0f : 1.0f, gold[0], gold[1], gold[2], bSel ? 1.0f : 0.55f);
		char sz[96];
		switch (i)
		{
		case CH_KEY:
			if (s_cp.bWaitKey)
				strcpy(sz, "PRESS A KEY ...");
			else
				_snprintf(sz, sizeof(sz), "CHAT KEY: %s", CoopChatKeyName(CoopChatKey()));
			break;
		case CH_POS:     _snprintf(sz, sizeof(sz), "PLACEMENT: %s  >", s_posNames[CoopChatPos()]); break;
		case CH_OPACITY: _snprintf(sz, sizeof(sz), "<  OPACITY: %d%%  >", CoopChatOpacity()); break;
		case CH_AUTO:    _snprintf(sz, sizeof(sz), "AUTO-HIDE: %s", CoopChatAutoHide() ? "ON" : "OFF"); break;
		default:         strcpy(sz, "BACK"); break;
		}
		sz[sizeof(sz) - 1] = 0;
		MenuText(rc[0], rc[1], rc[2], rc[3], sz, i == CH_BACK ? 14.0f : 13.0f, 1, 1, 1, 1, 1);
	}

	char szHelp[200];
	_snprintf(szHelp, sizeof(szHelp), "In the game: %s opens the line, ENTER sends, ESC cancels.", CoopChatKeyName(CoopChatKey()));
	MenuText(470, 296, 290, 16, szHelp, 11, 1, 1, 1, 1, 0);
	MenuText(470, 314, 290, 16, "Only keyboards can write. Controllers see the lines.", 11, 0.8f, 0.85f, 0.8f, 1, 0);
	MenuText(470, 332, 290, 16, "Chat works in online games.", 11, 0.8f, 0.85f, 0.8f, 1, 0);
	if (!s_cp.szMessage.empty())
	{
		MenuRect(40, 440, 720, 50, 0.02f, 0.03f, 0.02f, 0.9f);
		MenuOutline(40, 440, 720, 50, 2, 0.9f, 0.45f, 0.25f, 0.9f);
		MenuText(50, 440, 700, 50, s_cp.szMessage.c_str(), 14, 1, 1, 1, 1, 1);
	}
	MenuText(20, 586, 760, 11, "UP/DOWN OR D-PAD: CHOOSE     LEFT/RIGHT: CHANGE     ENTER OR A: PRESS     ESC OR B: BACK", 9, 0.85f, 0.85f, 0.85f, 1, 1);

	MenuRect(m_fCursorX, m_fCursorY, 3, 14, 1, 1, 1, 1);
	MenuRect(m_fCursorX, m_fCursorY, 10, 3, 1, 1, 1, 1);
	pRenderer->Set2DMode(0, 0, 0);
}

#endif // FC_LOCAL_COOP
