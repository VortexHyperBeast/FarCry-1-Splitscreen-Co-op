//////////////////////////////////////////////////////////////////////
// Far Cry co-op: skipping a scene is a vote.
//
// In-level cutscenes and story videos end for everybody or for nobody: every player
// has to agree (hold A 0.8 s, or the skip key = player 1's vote). One who does not
// vote lets it play to the end. So nobody loads the next level while another still
// watches (the cutscene's end also waits for a slower PC: CoopNetWorld.cpp, CutBarrier).
//  - Who counts: the players who watch when the scene starts (on this PC and on joined
//    PCs, each one votes with their own controller), and still are there now.
//    A player who leaves or loses the connection stops counting, one who joins during
//    the scene does not start to. The votes start anew with every scene.
//  - Alone (one unit) it works as before: hold A = skip.
//  - The credits are not voted on: the game is over by then, each PC has its own.
//  - The host counts. A joined PC sends "eWVote" (again every 1.5 s until the scene is
//    over); the host tells the joined PCs how it stands ("eWVoteInfo") for the text.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopOnline.h"
#include "CoopNetCouch.h"
#include "CoopNetSave.h"
#include "Game.h"
#include "GameShared.h"
#include "XServer.h"
#include "XPlayer.h"
#include "CoopNetDrive.h"
#include <IScriptSystem.h>
#include <IMovieSystem.h>
#include <IInput.h>

static const float kHoldTime = 0.8f;

static int      s_nSkips = 0;        // times a scene was skipped (a won vote, or one player watches)
static int      s_nKind = 0;         // 0 no scene, 1 cutscene, 2 story video
static unsigned s_nStart = 0;        // host: who watched when it began (bits = units)
static unsigned s_nVoted = 0;        // host: who voted
static bool     s_bDecided = false;
static float    s_fDecidedAt = 0;
static float    s_fSceneAt = 0;      // the scene (or the next one right after it) began
static unsigned char s_nRound = 0;   // host: counts the scenes; joined PC: the host's number of this one
static bool     s_bRound = false;    // joined PC: the host has said it
static unsigned s_nLocalVoted = 0;   // joined PC: which of the players here voted (bit = local slot)
static float    s_fSentAt = 0;       // joined PC: the vote went out at this time
static float    s_fInfoAt = 0;       // host: the state went out at this time
static int      s_nSentH = -1, s_nSentN = -1;
static int      s_nHave = 0, s_nNeed = 0;   // how it stands (host: counted here, joined PC: told)
static float    s_fInfoHeard = -100.0f;     // joined PC: when the host last said
static float    s_fHold[COOP_MAX_PLAYERS];
static bool     s_bNextScene = false;           // another scene began right after a skipped one: held buttons don't count
static bool     s_bRelease[COOP_MAX_PLAYERS];   // A was held when the scene began: let go first

static int Bits(unsigned n)
{
	int c = 0;
	for (; n; n >>= 1)
		c += n & 1;
	return c;
}

int CCoopManager::VoteUnit(int nSlot) const
{
	return nSlot;
}

unsigned CCoopManager::VoteUnits() const
{
	unsigned n = 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &p = m_players[i];
		if (!p.bActive)
			continue;
		if (p.bRemote)
		{
			int k = CoopNetCouchMain(i) > 0 ? CoopNetCouchMain(i) : i;
			if (CoopNetSlot(k))                // (a connection that is gone does not count)
				n |= 1u << i;
		}
		else
			n |= 1u << i;
	}
	return n;
}

// Players 2-4 of this PC whose controller has been gone for 3 s: they can't vote, so the
// others decide without them. Back again = they count again. (Player 1 has the keyboard.)
unsigned CCoopManager::VoteAway() const
{
	unsigned n = 0;
	float fNow = m_pGame->GetSystem()->GetITimer()->GetAsyncCurTime();
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
		if (m_players[i].bActive && !m_players[i].bRemote && m_fPadLost[i] > 0 && fNow - m_fPadLost[i] > 3.0f)
			n |= 1u << i;
	return n;
}

bool CCoopManager::VoteNeeded() const
{
	if (CoopNetClient())
		return true;
	unsigned n = s_nKind ? (s_nStart & VoteUnits()) : VoteUnits();
	return Bits(n) > 1;
}

// The scene ends, for everybody on the host (the joined PCs follow the host's own scene).
void CCoopManager::SkipNow()
{
	s_nSkips++;
	int nKind = s_nKind;
	if (!nKind)
		nKind = IsCutscene() ? 1 : 2;
	if (nKind == 1)
	{
		IMovieSystem *pMovie = m_pGame->GetSystem()->GetIMovieSystem();
		if (pMovie)
		{
			CoopTrack("cutscene skipped");
			pMovie->StopAllCutScenes();
		}
	}
	else
	{
		CoopTrack("story video skipped");
		RunScript("if (UI.PageCutScenePlayer.bCanSkip and tonumber(UI.PageCutScenePlayer.bCanSkip) ~= 0) then g_CoopForceStop = 1; UI:StopCutScene(); g_CoopForceStop = nil; end;");
	}
}

void CCoopManager::VoteCast(int nUnit)
{
	if (CoopNetClient())
	{
		if (nUnit < 0 || nUnit >= COOP_MAX_PLAYERS)
			return;
		if (!(s_nLocalVoted & (1u << nUnit)))
			CoopTrack("vote: player %d here votes to skip", nUnit + 1);
		s_nLocalVoted |= 1u << nUnit;
		s_fSentAt = 0;
		return;
	}
	if (!VoteNeeded())
	{
		SkipNow();
		return;
	}
	if (!s_nKind || nUnit < 0 || nUnit >= COOP_MAX_PLAYERS)
		return;
	if (!(s_nVoted & (1u << nUnit)))
		CoopTrack("vote: player %d votes to skip (%d of %d so far)", nUnit + 1,
			Bits((s_nVoted | (1u << nUnit)) & s_nStart & VoteUnits()), Bits(s_nStart & VoteUnits()));
	s_nVoted |= 1u << nUnit;
}

// A joined PC's player voted (host).
void CoopVoteNet(int nFrom)
{
	if (!CoopNetHosting() || nFrom < 0 || nFrom >= COOP_MAX_PLAYERS || !s_nKind || !(s_nStart & (1u << nFrom)))
		return;
	if (!(s_nVoted & (1u << nFrom)))
		CoopTrack("vote: P%d votes to skip", nFrom + 1);
	s_nVoted |= 1u << nFrom;
}

// A joined PC's list: the host's slot of each player there who voted (255 = the first one there).
void CoopVoteNetMsg(int nFrom, CStream &stm)
{
	unsigned char n = 0, nRound = 0;
	if (!stm.Read(nRound) || !stm.Read(n) || n > COOP_MAX_PLAYERS)
		return;
	if (nRound != s_nRound)
		return;                              // (meant for the scene before this one)
	for (int i = 0; i < n; i++)
	{
		unsigned char b = 0;
		if (!stm.Read(b))
			return;
		int nSlot = b == 255 ? nFrom : b;
		if (nSlot == nFrom || (nSlot > 0 && nSlot < COOP_MAX_PLAYERS && CoopNetCouchMain(nSlot) == nFrom))
			CoopVoteNet(nSlot);
	}
}

// For the self-test (CoopJoin.cpp, coop_selftest=vote).
int CoopVoteSkips() { return s_nSkips; }

void CoopVoteState(int &nKind, int &nHave, int &nNeed, bool &bDecided)
{
	nKind = s_nKind;
	nHave = s_nHave;
	nNeed = s_nNeed;
	bDecided = s_bDecided;
}

// Joined PC: how the host says the vote stands.
void CoopVoteInfoMsg(CStream &stm)
{
	unsigned char nRound = 0, nHave = 0, nNeed = 0;
	if (!stm.Read(nRound) || !stm.Read(nHave) || !stm.Read(nNeed))
		return;
	if (s_bRound && nRound != s_nRound)
	{
		// The host is in the next scene: what was voted here was for the last one.
		s_nLocalVoted = 0;
		s_bNextScene = true;
		s_fSceneAt = CoopSeconds();
	}
	s_nRound = nRound;
	s_bRound = true;
	s_nHave = nHave;
	s_nNeed = nNeed;
	s_fInfoHeard = CoopSeconds();
}

// The game's skip key (space bar, F7).
void CCoopManager::SkipKey()
{
	// (a video or the credits: the game's page reads the keys itself and asks for UI:StopCutScene, VoteVideo;
	// StopAllCutScenes here ended a video with no vote)
	if (IsVideoUp())
	{
		CoopTrack("vote: the skip key in a video: left to the video page");
		return;
	}
	if (!IsCoopOn() || !IsCutscene())
	{
		IMovieSystem *pMovie = m_pGame->GetSystem()->GetIMovieSystem();
		if (pMovie)
			pMovie->StopAllCutScenes();
		return;
	}
	if (VoteNeeded())
		return;          // (with several players the keyboard votes by a hold, VotePads)
	if (s_nKind != 1 || (CoopSeconds() >= s_fSceneAt && CoopSeconds() - s_fSceneAt < 0.5f))
		return;          // (the key that ended the scene or video before this one, still held)
	VoteCast(0);
}

// The game's video page asks to stop the video (ESC, space, a click).
int CCoopManager::VoteVideo()
{
	bool bCredits = false;
	if (!IsVideoUp(&bCredits) || bCredits || !VoteNeeded())
		return 0;
	static float s_fLogged = 0;
	if (CoopSeconds() - s_fLogged > 1.0f || CoopSeconds() < s_fLogged)
	{
		s_fLogged = CoopSeconds();
		CoopTrack("vote: the video page asked to stop the video: swallowed (a vote needs a hold)");
	}
	return 1;        // (swallowed: the keyboard votes by holding SPACE / ESC, VotePads)
}

// "Switch" (menu <> game) asked for by the game itself: GotoMenu / GotoGame, for example at the
// end of a video. Gives back what was noted before.
bool CoopOwnSwitch(bool bOwn)
{
	static bool s_bOwn = false;
	bool bWas = s_bOwn;
	s_bOwn = bOwn;
	return bWas;
}

static float s_fVideoSeen = -100.0f;    // a story video was up at this time
static bool  s_bVideoEsc = false;       // ESC has been down since the video

// ESC (the engine's console sends "Switch" for it) while a story video is up, or still held / pressed
// just as it ended: the page reads the key itself (one player: it skips, several: it is a vote).
bool CCoopManager::VideoEatsSwitch()
{
	float fAgo = CoopSeconds() - s_fVideoSeen;
	bool bUp = IsVideoUp();
	if (!bUp && !(fAgo >= 0 && fAgo < 0.5f) && !s_bVideoEsc)
		return false;
	CoopTrack("vote: ESC %s: no menu", bUp ? "in a video" : "right after a video");
	return true;
}

// Hold A on a controller = that player's vote. Cutscenes always (alone it skips at once),
// videos when several watch (alone, VideoSkip does it).
void CCoopManager::VotePads(int nKind, bool bNew)
{
	float fDt = m_pGame->GetSystem()->GetITimer()->GetFrameTime();
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &p = m_players[i];
		if (!p.bActive || p.bRemote || p.nPad < 0 || !m_input.GetPad(p.nPad).connected)
		{
			if (bNew)
				s_bRelease[i] = true;      // (a missed read just now: it may be held)
			s_fHold[i] = 0;
			continue;
		}
		bool bHeld = m_input.GetPad(p.nPad).Held(COOP_PAD_A);
		if (bNew || CoopNetWaiting())
			s_bRelease[i] = bHeld;         // (held since before it started: does not count)
		if (s_bRelease[i])
		{
			if (!bHeld)
				s_bRelease[i] = false;
			s_fHold[i] = 0;
			continue;
		}
		if (!bHeld || m_bMenuOpen || (nKind == 1 && m_pGame->m_bMenuOverlay))
		{
			s_fHold[i] = 0;
			continue;
		}
		s_fHold[i] += fDt;
		if (s_fHold[i] < kHoldTime)
			continue;
		s_fHold[i] = 0;
		s_bRelease[i] = true;
		VoteCast(VoteUnit(i));
	}
	// The keyboard (player 1): hold SPACE (in a video also ESC) 0.8 s, like a pad.
	static float s_fKey = 0;
	static bool s_bKeyRelease = false;
	IInput *pIn = m_pGame->GetSystem()->GetIInput();
	if (!m_players[0].bActive || m_players[0].bRemote || !pIn || !VoteNeeded())
	{
		s_fKey = 0;
		return;
	}
	bool bKey = !m_bMenuOpen && (pIn->KeyDown(XKEY_SPACE) || (nKind == 2 && pIn->KeyDown(XKEY_ESCAPE)));
	// (the end of a video clears the game's key state: a key still held then reads as up, so "let go" asks Windows)
	bool bKeyReal = bKey || ((GetAsyncKeyState(VK_SPACE) | GetAsyncKeyState(VK_ESCAPE)) & 0x8000) != 0;
	if (bNew || CoopNetWaiting())
		s_bKeyRelease = bKeyReal;
	if (s_bKeyRelease)
	{
		if (!bKeyReal)
			s_bKeyRelease = false;
		s_fKey = 0;
		return;
	}
	if (!bKey)
	{
		s_fKey = 0;
		return;
	}
	s_fKey += fDt;
	if (s_fKey >= kHoldTime)
	{
		s_fKey = 0;
		s_bKeyRelease = true;
		VoteCast(0);
	}
}

// Every frame.
void CCoopManager::VoteTick()
{
	CheckAfterCutscene();
	int nKind = 0;
	bool bCredits = false;
	if (IsCoopOn() && IsCutscene())
		nKind = 1;
	else if (IsVideoUp(&bCredits) && !bCredits)
		nKind = 2;
	float fNow = CoopSeconds();
	bool bEscDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
	if (nKind == 2)
	{
		s_fVideoSeen = fNow;
		s_bVideoEsc = bEscDown;
	}
	else if (!bEscDown)
		s_bVideoEsc = false;
	bool bNew = false;
	if (nKind != s_nKind)
	{
		bNew = nKind != 0;
		s_nKind = nKind;
		s_nVoted = 0;
		s_bDecided = false;
		s_nLocalVoted = 0;
		s_bRound = false;
		s_fSceneAt = fNow;
		if (nKind && !CoopNetClient())
			s_nRound++;
		s_fSentAt = s_fInfoAt = 0;
		s_nSentH = s_nSentN = -1;
		s_nHave = s_nNeed = 0;
		s_nStart = nKind && !CoopNetClient() ? VoteUnits() : 0;
		if (nKind == 2)
			RunScript("if (Coop_PatchVideos) then Coop_PatchVideos(); end");    // (the page's own UI:StopCutScene may have come back)
		if (nKind)
			CoopTrack("vote: %s begins, %d PC(s) / player(s) watch", nKind == 1 ? "a cutscene" : "a story video", CoopNetClient() ? 0 : Bits(s_nStart));
		else
			CoopTrack("vote: the scene is over");
	}
	if (!nKind)
		return;
	if (nKind == 1 || VoteNeeded())
		VotePads(nKind, bNew || s_bNextScene);
	s_bNextScene = false;
	if (CoopNetClient())
	{
		if (s_nLocalVoted && s_bRound && (fNow - s_fSentAt > 1.5f || fNow < s_fSentAt))
		{
			s_fSentAt = fNow;
			unsigned char list[COOP_MAX_PLAYERS];
			int n = 0;
			for (int l = 0; l < COOP_MAX_PLAYERS; l++)
			{
				if (!(s_nLocalVoted & (1u << l)))
					continue;
				int nHost = l == 0 ? 255 : CoopNetCouchHostOf(l);
				if (nHost > 0 || nHost == 255)
					list[n++] = (unsigned char)nHost;
			}
			CStream stm;
			stm.Write((unsigned char)eWVote);
			stm.Write(s_nRound);
			stm.Write((unsigned char)n);
			for (int i = 0; i < n; i++)
				stm.Write(list[i]);
			CoopNetSend(0, eNetWorld, stm);
		}
		return;
	}
	if (s_bDecided && (fNow - s_fDecidedAt > 2.0f || fNow < s_fDecidedAt))
	{
		// Still a scene: the next one began in the same moment. Its vote starts anew.
		s_bDecided = false;
		s_bNextScene = true;
		s_nVoted = 0;
		s_nStart = VoteUnits();
		s_nRound++;
		s_fSceneAt = fNow;
		CoopTrack("vote: another scene right after it, %d player(s) watch", Bits(s_nStart));
	}
	unsigned nNeed = s_nStart & VoteUnits() & ~VoteAway();
	int nN = Bits(nNeed), nH = Bits(s_nVoted & nNeed);
	// (one is enough when the others have left after that one's vote)
	if (!s_bDecided && nH > 0 && nH == nN)
	{
		s_bDecided = true;
		s_fDecidedAt = fNow;
		CoopTrack("vote: everybody agrees (%d of %d): the scene is skipped", nH, nN);
		SkipNow();
	}
	s_nHave = nH;
	s_nNeed = nN;
	if (CoopNetRemoteCount() > 0 && (nH != s_nSentH || nN != s_nSentN || fNow - s_fInfoAt > 0.5f || fNow < s_fInfoAt))
	{
		s_nSentH = nH;
		s_nSentN = nN;
		s_fInfoAt = fNow;
		CStream stm;
		stm.Write((unsigned char)eWVoteInfo);
		stm.Write(s_nRound);
		stm.Write((unsigned char)nH);
		stm.Write((unsigned char)nN);
		CoopNetSend(-1, eNetWorld, stm);
	}
}

void CCoopManager::DrawVote()
{
	if (!s_nKind || m_bMenuOpen)
		return;
	if (CoopNetClient() && CoopSeconds() - s_fInfoHeard > 3.0f)
		return;
	if (!CoopNetClient() && !VoteNeeded())
		return;
	if (s_nNeed < (CoopNetClient() ? 2 : 1))
		return;
	// (at the start of a scene, and again as soon as somebody voted: not over the whole scene)
	if (s_nHave == 0 && !s_nLocalVoted && CoopSeconds() - s_fSceneAt > 8.0f)
		return;
	// Who here still has to vote, and with which button (each player's own layout).
	bool bOpen = false;
	const char *szBtn[COOP_MAX_PLAYERS];
	int nBtn = 0;
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
	{
		const SCoopPlayer &p = m_players[i];
		if (!p.bActive || p.bRemote)
			continue;
		bool bVoted = CoopNetClient() ? (s_nLocalVoted & (1u << i)) != 0 : (s_nVoted & (1u << i)) != 0;
		if (bVoted || (VoteAway() & (1u << i)))
			continue;
		bOpen = true;
		if (p.nPad >= 0)
		{
			const char *sz = CoopButtonName(COOP_PAD_A, PadTypeOf(i));
			bool bHave = false;
			for (int k = 0; k < nBtn; k++)
				bHave = bHave || strcmp(szBtn[k], sz) == 0;
			if (!bHave)
				szBtn[nBtn++] = sz;
		}
		else if (i == 0)
			szBtn[nBtn++] = "SPACE";      // (player 1 at the keyboard beside others with controllers)
	}
	IRenderer *pRenderer = m_pGame->GetSystem()->GetIRenderer();
	int W = pRenderer ? pRenderer->GetWidth() : 0, H = pRenderer ? pRenderer->GetHeight() : 0;
	if (W < 1 || H < 1)
		return;
	// "Hold A to skip 1/4": the button of whoever looks (a keyboard player: "Hold SPACE"), then who agreed of all.
	char szText[200];
	if (!bOpen)
		_snprintf(szText, sizeof(szText), "Skip %d/%d - waiting for the others", s_nHave, s_nNeed);
	else
	{
		char szHow[100] = "";
		for (int k = 0; k < nBtn; k++)
		{
			if (k)
				strncat(szHow, " / ", sizeof(szHow) - strlen(szHow) - 1);
			strncat(szHow, szBtn[k], sizeof(szHow) - strlen(szHow) - 1);
		}
		if (nBtn)
			_snprintf(szText, sizeof(szText), "Hold %s to skip %d/%d", szHow, s_nHave, s_nNeed);
		else
			_snprintf(szText, sizeof(szText), "Hold SPACE to skip %d/%d", s_nHave, s_nNeed);
	}
	szText[sizeof(szText) - 1] = 0;
	const float fUnit = (float)H / 600.0f;
	float fSize = 14.0f;
	float w = MenuTextWidth(szText, fSize * CoopTextScale()) + 24.0f;
	float y = 548.0f;
	pRenderer->Set2DMode(1, W, H);
	MenuRect(400.0f - w * 0.5f, y - 3.0f, w, (fSize + 6.0f) * CoopTextScale(), 0, 0, 0, 0.6f);
	pRenderer->Set2DMode(0, 0, 0);
	SCoopRect rcAll;
	rcAll.x = rcAll.y = 0; rcAll.w = W; rcAll.h = H;
	float fColor[4] = { 1, bOpen ? 1.0f : 0.9f, bOpen ? 1.0f : 0.5f, 1 };
	CoopLabel(rcAll, W * 0.5f, y * fUnit, fSize, fColor, true, "%s", szText);
}

#endif // FC_LOCAL_COOP
