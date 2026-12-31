//////////////////////////////////////////////////////////////////////
// Far Cry co-op: messages between the PCs of an online co-op game.
//
// Every part of the online mode sends its own data through one channel number
// (ENetChannel in CoopOnline.h). Messages are reliable and arrive in order.
// How to add synced data: docs/coop/ONLINE.md, "Adding synced data".
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopOnline.h"
#include "CoopManager.h"
#include "Game.h"
#include "XServerSlot.h"
#include "XClient.h"
#include "XNetwork.h"
#include <IScriptSystem.h>
#include <Stream.h>

#include "CoopNetCouch.h"

void CoopTrack(const char *szFormat, ...);

// The network packs whole messages into packets of 1024 bytes: a longer one would
// never leave, and nothing behind it either.
static const int kMaxBytes = 900;
static const int kTextPart = 700;
static const int kTextMax  = 16000;

static CoopNetHandler s_handler[eNetChannels];
static CoopNetJoined  s_joined[8];
static int            s_nJoined = 0;
static string         s_szPart[COOP_MAX_PLAYERS];     // a long text until its last part is there

// Several players on a joined PC share its connection. A message to or from one who
// is not the first there has this bit on its channel and their number behind it.
static const unsigned char kForOne = 0x80;
static int s_nAs = -1;                // client: the host's slot of the player who sends (-1 = the first one here)
static int s_nFor = -1;               // client: ... of the player this message is for

SCoopNetAs::SCoopNetAs(int nLocal) : m_nOld(s_nAs)
{
	s_nAs = nLocal > 0 && g_pCoop && CoopNetCouchOf(nLocal) ? g_pCoop->NetSlot(nLocal) : -1;
}

SCoopNetAs::~SCoopNetAs() { s_nAs = m_nOld; }

int CoopNetForLocal()
{
	return s_nFor >= 0 && g_pCoop ? g_pCoop->NetSlot(s_nFor) : 0;
}

void CoopNetHandle(int nChannel, CoopNetHandler pHandler)
{
	if (nChannel > 0 && nChannel < eNetChannels)
		s_handler[nChannel] = pHandler;
}

void CoopNetOnJoined(CoopNetJoined pJoined)
{
	for (int i = 0; i < s_nJoined; i++)
		if (s_joined[i] == pJoined)
			return;
	if (s_nJoined < 8)
		s_joined[s_nJoined++] = pJoined;
}

void CoopNetTellJoined(int nSlot)
{
	if (nSlot >= 0 && nSlot < COOP_MAX_PLAYERS)
		s_szPart[nSlot] = "";
	for (int i = 0; i < s_nJoined; i++)
		s_joined[i](nSlot);
	char sz[96];
	_snprintf(sz, sizeof(sz), "if (Coop_NetJoined) then Coop_NetJoined(%d); end", nSlot + 1);
	if (g_pCoop)
		g_pCoop->RunScript(sz);
}

// Another connection: what is there of a long text will never get its last part (-1 = all).
void CoopNetTextClear(int nSlot)
{
	for (int i = 0; i < COOP_MAX_PLAYERS; i++)
		if (nSlot < 0 || nSlot == i)
			s_szPart[i] = "";
}

bool CoopNetSend(int nTo, int nChannel, CStream &stm)
{
	if (!CoopNetOn() || !g_pCoop || nChannel <= 0 || nChannel >= eNetChannels)
		return false;
	if (stm.GetSize() > (size_t)(kMaxBytes * 8))
	{
		CoopTrack("error: net message on channel %d is too long (%d bytes, most %d), not sent", nChannel, (int)(stm.GetSize() / 8), kMaxBytes);
		return false;
	}
	if (CoopNetClient())
	{
		CStream out;
		out.Write((unsigned char)(nChannel | (s_nAs >= 0 ? kForOne : 0)));
		if (s_nAs >= 0)
			out.Write((unsigned char)s_nAs);
		out.Write((unsigned short)stm.GetSize());
		out.Write(stm);
		CXClient *pClient = CoopNetGame()->m_pClient;
		if (!pClient || !pClient->IsConnected())
			return false;
		pClient->SendReliableMsg(XCLIENTMSG_COOP, out);
		return true;
	}
	bool bAny = false;
	for (int i = 1; i < COOP_MAX_PLAYERS; i++)
	{
		CXServerSlot *pSlot = (nTo < 0 || nTo == i) ? CoopNetSlot(i) : 0;
		bool bCouch = CoopNetCouchMain(i) > 0;
		if (!pSlot || (nTo < 0 && bCouch))      // (what is for everybody goes to every PC once)
			continue;
		CStream out;
		out.Write((unsigned char)(nChannel | (bCouch ? kForOne : 0)));
		if (bCouch)
			out.Write((unsigned char)i);
		out.Write((unsigned short)stm.GetSize());
		out.Write(stm);
		pSlot->SendReliableMsg(XSERVERMSG_COOP, out, false, "Coop");
		bAny = true;
	}
	return bAny;
}

// A message came in. The stream is left behind it whatever the handler reads.
bool CoopNetReceive(int nFrom, CStream &stm)
{
	unsigned char nChannel = 0, nOne = 0;
	unsigned short nBits = 0;
	if (!stm.Read(nChannel) || ((nChannel & kForOne) && !stm.Read(nOne)) || !stm.Read(nBits) || nBits > kMaxBytes * 8 || stm.GetReadPos() + nBits > stm.GetSize())
		return false;
	BYTE buf[kMaxBytes + 1];
	if (nBits && !stm.ReadBits(buf, nBits))
		return false;
	if (CoopNetHosting())
		CoopNetHeardFrom(nFrom);
	int nFor = -1;
	if (nChannel & kForOne)
	{
		nChannel &= ~kForOne;
		if (nOne < 1 && CoopNetHosting())
			return true;
		if (CoopNetHosting())
		{
			if (CoopNetCouchMain(nOne) != nFrom)
				return true;                     // (not theirs, or out by now)
			nFrom = nOne;
		}
		else
		{
			nFor = nOne;
			int l = g_pCoop ? g_pCoop->NetSlot(nFor) : 0;
			if (l <= 0 || l >= COOP_MAX_PLAYERS)
				return true;
		}
	}
	if (nFrom < 0 || nChannel >= eNetChannels || !s_handler[nChannel])
		return true;
	CStream in;
	if (nBits)
		in.WriteBits(buf, nBits);
	s_nFor = nFor;
	s_handler[nChannel](nFrom, in);
	s_nFor = -1;
	return true;
}

//////////////////////////////////////////////////////////////////////
// Scripts: Game:CoopNetSend(to, "Name", "text") calls Coop_Net_Name(from, text)
// on the other side. Players count from 1; to 0 = all (host), the host (client).
//////////////////////////////////////////////////////////////////////
bool CoopNetSendText(int nTo, const char *szName, const char *szText)
{
	string szAll = szName;
	szAll += '\n';
	szAll += szText;
	int nLen = (int)szAll.size();
	if (nLen > kTextMax)
	{
		CoopTrack("error: net text %s is too long (%d)", szName, nLen);
		return false;
	}
	bool bOk = true;
	for (int nAt = 0; nAt < nLen && bOk; nAt += kTextPart)
	{
		int n = min(kTextPart, nLen - nAt);
		CStream stm;
		stm.Write((bool)(nAt + n < nLen));       // more to come
		stm.Write((unsigned short)n);
		stm.WriteBits((BYTE *)szAll.c_str() + nAt, n * 8);
		bOk = CoopNetSend(nTo, eNetText, stm);
	}
	return bOk;
}

static void OnText(int nFrom, CStream &stm)
{
	bool bMore = false;
	unsigned short n = 0;
	char buf[kTextPart + 1];
	if (!stm.Read(bMore) || !stm.Read(n) || n > kTextPart || !stm.ReadBits((BYTE *)buf, n * 8))
		return;
	buf[n] = 0;
	string &sz = s_szPart[CoopNetClient() ? CoopNetForLocal() : nFrom];
	sz += buf;
	if (bMore && sz.size() <= kTextMax)
		return;
	string szAll = sz;
	sz = "";
	string::size_type nEnd = szAll.find('\n');
	if (nEnd == string::npos)
		return;
	// (only functions made for it can be called from another PC)
	string szFunc = "Coop_Net_" + szAll.substr(0, nEnd);
	string szText = szAll.substr(nEnd + 1);
	IScriptSystem *pSS = CoopNetGame()->GetSystem()->GetIScriptSystem();
	HSCRIPTFUNCTION hFunc = pSS->GetFunctionPtr(szFunc.c_str());
	if (!hFunc)
	{
		CoopTrack("net: no script %s here", szFunc.c_str());
		return;
	}
	// (for another player of this PC: they are _localplayer meanwhile; without a body
	// here it can wait, the host says it again when there is one)
	int nLocal = CoopNetForLocal();
	SCoopLocalAs as(nLocal);
	if (nLocal > 0 && as.m_nSlot != nLocal)
	{
		pSS->ReleaseFunc(hFunc);
		return;
	}
	pSS->BeginCall(hFunc);
	pSS->PushFuncParam(nFrom + 1);
	pSS->PushFuncParam(szText.c_str());
	pSS->EndCall();
	pSS->ReleaseFunc(hFunc);
}

void CoopNetMsgInit()
{
	CoopNetHandle(eNetText, OnText);
}

#endif // FC_LOCAL_COOP
