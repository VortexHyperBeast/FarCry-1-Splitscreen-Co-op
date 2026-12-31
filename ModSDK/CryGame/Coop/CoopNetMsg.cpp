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

bool CoopNetSend(int nTo, int nChannel, CStream &stm)
{
	if (!CoopNetOn() || !g_pCoop || nChannel <= 0 || nChannel >= eNetChannels)
		return false;
	if (stm.GetSize() > (size_t)(kMaxBytes * 8))
	{
		CoopTrack("error: net message on channel %d is too long (%d bytes, most %d), not sent", nChannel, (int)(stm.GetSize() / 8), kMaxBytes);
		return false;
	}
	CStream out;
	out.Write((unsigned char)nChannel);
	out.Write((unsigned short)stm.GetSize());
	out.Write(stm);
	if (CoopNetClient())
	{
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
		if (!pSlot)
			continue;
		pSlot->SendReliableMsg(XSERVERMSG_COOP, out, false, "Coop");
		bAny = true;
	}
	return bAny;
}

// A message came in. The stream is left behind it whatever the handler reads.
bool CoopNetReceive(int nFrom, CStream &stm)
{
	unsigned char nChannel = 0;
	unsigned short nBits = 0;
	if (!stm.Read(nChannel) || !stm.Read(nBits) || nBits > kMaxBytes * 8 || stm.GetReadPos() + nBits > stm.GetSize())
		return false;
	BYTE buf[kMaxBytes + 1];
	if (nBits && !stm.ReadBits(buf, nBits))
		return false;
	if (nFrom < 0 || nChannel >= eNetChannels || !s_handler[nChannel])
		return true;
	CStream in;
	if (nBits)
		in.WriteBits(buf, nBits);
	s_handler[nChannel](nFrom, in);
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
	string &sz = s_szPart[nFrom];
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
