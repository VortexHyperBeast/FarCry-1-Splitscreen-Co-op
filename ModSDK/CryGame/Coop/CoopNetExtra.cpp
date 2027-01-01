//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play, the small things that make a joined PC show what
// the host's screen shows:
//  - the end of the campaign: credits there too, and no "connection lost"
//  - the stealth meter (and the music that goes by it): enemies think on the host
// Story videos, camera shake and messages go through the scripts (CoopNetWorld.lua).
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopManager.h"
#include "CoopInput.h"
#include "CoopOnline.h"
#include "CoopNetExtra.h"
#include "CoopChat.h"
#include "Game.h"
#include "XClient.h"
#include "XPlayer.h"
#include <IEntitySystem.h>
#include <IAISystem.h>
#include <Stream.h>
#include <map>

enum EExtraMsg
{
	eXEnd = 1,      // host: the campaign is over
	eXStealth       // host: how much the enemies see of a player: entity, value
};

static const float kEndWait  = 0.7f;    // host: time for the message (it is sent again when it got lost)
static const float kEndGone  = 4.0f;    // joined PC: the host is gone by then, whatever arrived

static float s_fEndSaid = 0;            // host: CoopSeconds, 0 = no end
static float s_fEndHeard = 0;           // joined PC: the same
static bool  s_bCredits = false;        // joined PC: show them once the main menu is there
static int   s_nMenuFrames = 0;
static std::map<int, float> s_stealth;  // joined PC: entity -> value

bool CoopNetEndWait()
{
	if (!CoopNetHosting() || (!s_fEndSaid && CoopNetRemoteCount() == 0))
		return false;
	float fNow = CoopSeconds();
	if (!s_fEndSaid)
	{
		CStream stm;
		stm.Write((unsigned char)eXEnd);
		CoopNetSend(-1, eNetExtra, stm);
		s_fEndSaid = max(fNow, 0.001f);
		CoopTrack("online: end of the campaign, the other PCs are told");
		return true;
	}
	return CoopNetRemoteCount() > 0 && fNow - s_fEndSaid < kEndWait;
}

bool CoopNetEnding()
{
	return s_fEndSaid > 0;
}

bool CoopNetCampaignOver(const char *szCause)
{
	if (!s_bCredits && !s_fEndHeard && (!szCause || !strstr(szCause, "CoopEnd")))
		return false;
	if (!s_bCredits)
		CoopTrack("online: the campaign is over, credits");
	s_bCredits = true;
	s_nMenuFrames = 0;
	s_fEndHeard = 0;
	return true;
}

float CoopNetStealth(int idPlayer)
{
	std::map<int, float>::iterator it = s_stealth.find(idPlayer);
	return it != s_stealth.end() ? it->second : 0.0f;
}

static void OnExtra(int nFrom, CStream &stm)
{
	unsigned char nWhat = 0;
	if (!stm.Read(nWhat))
		return;
	if (nWhat == eXChat || nWhat == eXSay)
	{
		CoopChatOnNet(nFrom, nWhat, stm);
		return;
	}
	if (!CoopNetClient())
		return;
	if (nWhat == eXEnd)
	{
		CoopTrack("online: the host says: end of the campaign");
		s_fEndHeard = max(CoopSeconds(), 0.001f);
	}
	else if (nWhat == eXStealth)
	{
		unsigned short id = 0, n = 0;
		if (stm.Read(id) && stm.Read(n))
			s_stealth[id] = n * 0.1f;
	}
}

// Host, five times a second: only what changed.
void CCoopManager::NetStealth()
{
	static float s_fNext = 0;
	static int s_nSent[COOP_MAX_PLAYERS], s_idSent[COOP_MAX_PLAYERS];
	float fNow = CoopSeconds();
	if (fNow < s_fNext && s_fNext - fNow < 1.0f)
		return;
	s_fNext = fNow + 0.2f;
	IAISystem *pAI = m_pGame->GetSystem()->GetAISystem();
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		SCoopPlayer &p = m_players[i];
		CPlayer *pMe = p.bActive && p.bRemote && pAI ? GetPlayer(p.id) : 0;
		if (!pMe || !CoopNetSlot(i))
		{
			s_idSent[i] = 0;
			continue;
		}
		IAIObject *pObj = p.bDowned || !pMe->IsAlive() ? 0 : pMe->GetEntity()->GetAI();
		float f = pObj ? pAI->GetPerceptionValue(pObj) : 0.0f;
		int n = f > 0 ? (int)(min(f, 6000.0f) * 10.0f + 0.5f) : 0;     // (over 110 = attacked)
		if (s_idSent[i] == (int)p.id && s_nSent[i] == n)
			continue;
		CStream stm;
		stm.Write((unsigned char)eXStealth);
		stm.Write((unsigned short)p.id);
		stm.Write((unsigned short)n);
		if (!CoopNetSend(i, eNetExtra, stm))
			continue;
		s_idSent[i] = p.id;
		s_nSent[i] = n;
	}
}

void CoopNetExtraFrame()
{
	CXGame *pGame = CoopNetGame();
	CoopChatFrame();
	if (!CoopNetHosting())
		s_fEndSaid = 0;
	else if (g_pCoop && CoopNetRemoteCount() > 0)
		g_pCoop->NetStealth();
	if (!CoopNetClient())
	{
		s_fEndHeard = 0;
		s_stealth.clear();
	}
	else if (s_fEndHeard > 0)
	{
		float fSince = CoopSeconds() - s_fEndHeard;
		if (fSince < 0)
			s_fEndHeard = max(CoopSeconds(), 0.001f);
		else if (fSince > kEndGone && pGame->m_pClient && pGame->m_pClient->IsConnected())
			pGame->m_pClient->XDisconnect("@CoopEnd");
	}
	if (!s_bCredits)
		return;
	if (CoopNetOn())
	{
		s_bCredits = false;      // (they are in another game already)
		return;
	}
	bool bMenu = pGame->m_bMenuOverlay && !pGame->m_pServer && !pGame->m_pClient && !pGame->IsLoadingLevelFromFile();
	s_nMenuFrames = bMenu ? s_nMenuFrames + 1 : 0;
	if (s_nMenuFrames < 30 || !g_pCoop)
		return;
	s_bCredits = false;
	CoopTrack("online: the credits, as on the host");
	g_pCoop->RunScript("if (UI and UI.PageCredits and GotoPage) then UI:DeactivateAllScreens(); GotoPage(\"Credits\"); end");
}

void CoopNetExtraInit()
{
	CoopNetHandle(eNetExtra, OnExtra);
	CoopChatInit();
	CoopNetGame()->GetSystem()->GetIConsole()->CreateVariable("coop_no_video", "0", 0, "Test: 1 = this PC cannot play story videos (as if the files were missing)");
}

#endif // FC_LOCAL_COOP
