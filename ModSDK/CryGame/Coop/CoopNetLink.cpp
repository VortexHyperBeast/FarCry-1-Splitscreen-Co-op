//////////////////////////////////////////////////////////////////////
// Far Cry co-op: online play over a VPN or the internet.
//
// The engine's network layer was made for multiplayer matches: when one packet with
// a reliable message in it is lost, the other side throws away everything that comes
// after it until it is sent again, 0.6 s plus the ping later. All enemies and players
// stand still that long. On one PC or a LAN nothing is ever lost; over a VPN between
// two homes it happens every few seconds.
//
// So the packets of an online co-op game get a thin layer of their own, between
// CryNetwork.dll and Windows (its imports sendto and recvfrom, changed in memory only
// and only once an online game begins; see CoopGamma.cpp for the same thing):
// - Every packet has a number. The receiver hands them on in order. Is one missing that
//   mattered, it asks for it at once and holds the later ones back for that moment.
// - Packets that matter (all but the ones with nothing but positions) go out twice, the
//   second time 15 ms later: mostly nobody has to ask.
// - Both sides must have it: the client says hello first and keeps its packets back till
//   the host answers. No answer in 1.5 s: all goes the old way. Packets of anything else
//   are left alone. (The engine's connection start stops for ever when one of its first
//   answers is lost: it repeats the question, but never the answer.)
// - The biggest packet is 1136 bytes, which fits every VPN (the tightest: 1280 less 28).
//
// Settings: coop_net_link 0 = off (before the game starts; for comparing).
// Tester: coop_net_lag MS, coop_net_jitter MS, coop_net_loss PERCENT: what this PC sends
// arrives that much later, unevenly, or not at all. Set them in both copies.
// Log: "link:" lines every 5 s.
//////////////////////////////////////////////////////////////////////
#include "stdafx.h"

#ifdef FC_LOCAL_COOP

#include "CoopOnline.h"
#include "Game.h"
#include <windows.h>
#include <deque>
#include <vector>

void CoopTrack(const char *szFormat, ...);

// (no winsock header: it does not go together with the ones above)
typedef UINT_PTR NETSOCK;
typedef int (WINAPI *SendToFunc)(NETSOCK s, const char *pBuf, int nLen, int nFlags, const void *pTo, int nToLen);
typedef int (WINAPI *RecvFromFunc)(NETSOCK s, char *pBuf, int nLen, int nFlags, void *pFrom, int *pFromLen);
typedef int (WINAPI *SetOptFunc)(NETSOCK s, int nLevel, int nOpt, const char *pVal, int nLen);
static const DWORD kWouldBlock = 10035, kTooLong = 10040;

static const int   kPeers     = 8;
static const int   kRing      = 256;        // packets remembered, a power of 2
static const int   kMaxPacket = 2048;
static const int   kHead      = 12;
static const double kAgainAfter = 15.0;     // ms: the second copy of a packet that matters
static const double kLateOk   = 8.0;        // ms: a packet with positions only may come after the next one
static const double kHoldBack = 1500.0;     // ms: the client's first packets wait for the host's hello
static const double kForget   = 300000.0;   // ms of silence

enum { LINK_HELLO = 1, LINK_ACK, LINK_DATA, LINK_NACK, LINK_PING, LINK_PONG };

struct SAddr
{
	BYTE b[16];
	bool operator==(const SAddr &o) const { return memcmp(b, o.b, 8) == 0; }    // (family, port, IP)
};

struct SPacket
{
	WORD   nSeq;
	bool   bUsed, bMatters, bAgain;
	int    nLen;
	double fAt, fLast;
	BYTE   data[kMaxPacket];
};

struct SPeer
{
	bool    bUsed, bUp;
	NETSOCK sock;
	SAddr   addr;
	WORD    nSession;
	double  fBegan, fHello, fHeard, fPing, fRtt;
	int     nTold;                     // packets of the connection start in the log
	// out
	WORD    nOut;
	SPacket out[kRing];
	// in
	WORD    nNext, nTop;               // the next one to hand on; one past the highest that came
	SPacket in[kRing];
	BYTE    nKind[kRing];              // of a missing one: 0 = not known, 1 = positions only, 2 = matters
	double  fMissing[kRing], fAsked[kRing];
	// counted for the log
	int     nSent, nSentMatters, nSentBytes, nGot, nGaps, nAsked, nResent, nLost, nLostMatters, nLargest;
	double  fHeldMost;
};

struct SDelayed
{
	NETSOCK sock;
	SAddr   addr;
	double  fDue;
	std::vector<BYTE> data;
};

static SPeer *s_peers = 0;                  // (allocated when an online game begins)
static std::deque<SDelayed> s_delayed;
static std::deque<std::vector<BYTE> > s_hold;   // client: said before the host answered
static SendToFunc s_pSendTo = 0;
static RecvFromFunc s_pRecvFrom = 0;
static SetOptFunc s_pSetOpt = 0;
static ICVar *coop_net_outside = 0;
static ICVar *coop_net_link = 0, *coop_net_lag = 0, *coop_net_jitter = 0, *coop_net_loss = 0;
static bool s_bTried = false, s_bHooked = false;
static double s_fReport = 0;
static NETSOCK s_sockSized = (NETSOCK)-1;

static double Ms()
{
	static LARGE_INTEGER s_f, s_0;
	LARGE_INTEGER n;
	QueryPerformanceCounter(&n);
	if (!s_f.QuadPart)
	{
		QueryPerformanceFrequency(&s_f);
		s_0 = n;
	}
	return 1000.0 + (double)(n.QuadPart - s_0.QuadPart) * 1000.0 / (double)s_f.QuadPart;
}

static WORD GetW(const BYTE *p) { return (WORD)(p[0] | (p[1] << 8)); }
static void PutW(BYTE *p, WORD n) { p[0] = (BYTE)n; p[1] = (BYTE)(n >> 8); }
static DWORD GetD(const BYTE *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((DWORD)p[3] << 24); }
static void PutD(BYTE *p, DWORD n) { PutW(p, (WORD)n); PutW(p + 2, (WORD)(n >> 16)); }

static bool IsOurs(const BYTE *p, int n)
{
	return n >= 6 && p[0] == 0xC9 && p[1] == 'F' && p[2] == 'C' && p[3] >= LINK_HELLO && p[3] <= LINK_PONG;
}

static void Head(BYTE *p, int nType, WORD nSession)
{
	p[0] = 0xC9; p[1] = 'F'; p[2] = 'C'; p[3] = (BYTE)nType;
	PutW(p + 4, nSession);
}

// To Windows, or into the tester's bad connection.
static int Wire(NETSOCK s, const BYTE *p, int n, const SAddr &to)
{
	float fLag = coop_net_lag->GetFVal(), fJitter = coop_net_jitter->GetFVal(), fLoss = coop_net_loss->GetFVal();
	if (!CoopNetOn() || (fLag <= 0 && fJitter <= 0 && fLoss <= 0 && s_delayed.empty()))
		return s_pSendTo(s, (const char *)p, n, 0, to.b, 16);
	if (fLoss > 0 && (rand() % 10000) < (int)(fLoss * 100.0f))
		return n;
	s_delayed.push_back(SDelayed());
	SDelayed &d = s_delayed.back();
	d.sock = s;
	d.addr = to;
	d.data.assign(p, p + n);
	d.fDue = Ms() + max(fLag, 0.0f) + (fJitter > 0 ? fJitter * (rand() % 1000) * 0.001f : 0.0f);
	if (s_delayed.size() > 1)                  // (late in bunches, but in order, as on a real line)
		d.fDue = max(d.fDue, s_delayed[s_delayed.size() - 2].fDue);
	return n;
}

static SPeer *FindPeer(NETSOCK s, const SAddr &a)
{
	for (int i = 0; s_peers && i < kPeers; i++)
		if (s_peers[i].bUsed && s_peers[i].sock == s && s_peers[i].addr == a)
			return &s_peers[i];
	return 0;
}

static SPeer *NewPeer(NETSOCK s, const SAddr &a, WORD nSession)
{
	SPeer *p = FindPeer(s, a);
	for (int i = 0; !p && i < kPeers; i++)
		if (!s_peers[i].bUsed)
			p = &s_peers[i];
	if (!p)                                   // (all taken: the one that is silent the longest goes)
	{
		p = &s_peers[0];
		for (int i = 1; i < kPeers; i++)
			if (s_peers[i].fHeard < p->fHeard)
				p = &s_peers[i];
	}
	memset(p, 0, sizeof(*p));
	p->bUsed = true;
	p->sock = s;
	p->addr = a;
	p->nSession = nSession;
	p->nOut = p->nNext = p->nTop = 1;
	p->fRtt = 100.0;
	p->fHeard = p->fBegan = Ms();
	return p;
}

// Does this engine packet hold anything but positions? (CNP.h: kind, second channel,
// number, answer, ping wanted, "unreliable")
static bool Matters(const BYTE *p, int n)
{
	CStream stm;
	if (n <= 0 || n > (int)BITS2BYTES(stm.GetAllocatedSize()))
		return true;
	memcpy(stm.GetPtr(), p, n);
	stm.SetSize(n * 8);
	unsigned char nKind = 0, nSeq = 0, nAck = 0;
	bool bSecond = false, bPing = false, bUnreliable = false;
	if (!stm.ReadPkd(nKind) || !stm.Read(bSecond) || nKind != 1)
		return true;
	if (!stm.ReadPkd(nSeq) || !stm.ReadPkd(nAck) || !stm.Read(bPing) || !stm.Read(bUnreliable))
		return true;
	return !bUnreliable;
}

// The first packets both ways, for the log: a connection that hangs shows where.
static void Told(SPeer &p, const char *szWay, const BYTE *pData, int n)
{
	if (p.nTold >= 24)
		return;
	p.nTold++;
	CoopTrack("link: .%d start, %.0f ms, %s: kind %d, %d bytes%s", (int)p.addr.b[7], Ms() - p.fBegan, szWay, n > 0 ? (int)pData[0] : -1, n, p.bUp ? "" : " (old way)");
}

static void SendKept(SPeer &p, SPacket &k)
{
	k.fLast = Ms();
	Wire(p.sock, k.data, k.nLen, p.addr);
}

static int SendData(SPeer &p, const BYTE *pData, int n)
{
	SPacket &k = p.out[p.nOut & (kRing - 1)];
	k.nSeq = p.nOut;
	k.bUsed = true;
	k.bMatters = Matters(pData, n);
	k.bAgain = !k.bMatters;
	k.nLen = n + kHead;
	k.fAt = Ms();
	// which of the 32 before it matter: the receiver knows what is worth waiting for
	DWORD nMask = 0;
	for (int i = 0; i < 32; i++)
	{
		const SPacket &o = p.out[(WORD)(p.nOut - 1 - i) & (kRing - 1)];
		if (o.bUsed && o.nSeq == (WORD)(p.nOut - 1 - i) && o.bMatters)
			nMask |= 1u << i;
	}
	Head(k.data, LINK_DATA, p.nSession);
	PutW(k.data + 6, p.nOut);
	PutD(k.data + 8, nMask);
	memcpy(k.data + kHead, pData, n);
	p.nOut++;
	p.nSent++;
	p.nSentMatters += k.bMatters ? 1 : 0;
	p.nSentBytes += k.nLen * (k.bMatters ? 2 : 1);
	p.nLargest = max(p.nLargest, k.nLen);
	SendKept(p, k);
	return n;
}

// Client: the host answered, or has not got it. What waited goes out.
static void LetGo(SPeer &p)
{
	while (!s_hold.empty())
	{
		std::vector<BYTE> d;
		d.swap(s_hold.front());
		s_hold.pop_front();
		Told(p, "out", &d[0], (int)d.size());
		if (p.bUp)
			SendData(p, &d[0], (int)d.size());
		else
			Wire(p.sock, &d[0], (int)d.size(), p.addr);
	}
}

static void Hello(SPeer &p)
{
	BYTE out[6];
	p.fHello = Ms();
	Head(out, LINK_HELLO, p.nSession);
	Wire(p.sock, out, sizeof(out), p.addr);
}

static void OnData(SPeer &p, const BYTE *pData, int n)
{
	if (n <= kHead || n > kMaxPacket)
		return;
	WORD nSeq = GetW(pData + 6);
	DWORD nMask = GetD(pData + 8);
	double fNow = Ms();
	int d = (short)(nSeq - p.nNext);
	if (d < 0)
		return;                                       // the second copy, or too late
	if (d >= kRing)
	{
		// (a very long gap: go on from here)
		p.nLost += d;
		for (int i = 0; i < kRing; i++)
			p.in[i].bUsed = false;
		memset(p.nKind, 0, sizeof(p.nKind));
		memset(p.fMissing, 0, sizeof(p.fMissing));
		p.nNext = p.nTop = nSeq;
	}
	SPacket &k = p.in[nSeq & (kRing - 1)];
	if (k.bUsed)
		return;
	for (WORD i = p.nTop; (short)(nSeq - i) > 0; i++)
	{
		p.fMissing[i & (kRing - 1)] = fNow;
		p.fAsked[i & (kRing - 1)] = 0;
		p.nKind[i & (kRing - 1)] = 0;
		p.nGaps++;
	}
	if ((short)(nSeq - p.nTop) >= 0)
		p.nTop = (WORD)(nSeq + 1);
	for (int i = 0; i < 32; i++)
	{
		WORD nOld = (WORD)(nSeq - 1 - i);
		if ((short)(nOld - p.nNext) >= 0 && !p.in[nOld & (kRing - 1)].bUsed)
			p.nKind[nOld & (kRing - 1)] = (nMask >> i) & 1 ? 2 : 1;
	}
	k.bUsed = true;
	k.nSeq = nSeq;
	k.nLen = n - kHead;
	k.fAt = fNow;
	memcpy(k.data, pData + kHead, k.nLen);
	p.nGot++;
}

// The next packet for the engine, 0 = none now.
static SPacket *NextReady(SPeer &p)
{
	double fNow = Ms();
	while (p.nNext != p.nTop)
	{
		int i = p.nNext & (kRing - 1);
		if (p.in[i].bUsed)
		{
			p.in[i].bUsed = false;
			p.fHeldMost = max(p.fHeldMost, fNow - p.in[i].fAt);
			p.nNext++;
			return &p.in[i];
		}
		double fWait = p.nKind[i] == 1 ? kLateOk : min(max(p.fRtt * 3.0 + 100.0, 250.0), 1000.0);
		if (fNow - p.fMissing[i] < fWait)
			return 0;
		p.nLost++;
		p.nLostMatters += p.nKind[i] == 1 ? 0 : 1;    // (the engine sends its content again itself)
		p.nNext++;
	}
	return 0;
}

static void OnOurs(NETSOCK s, const SAddr &from, const BYTE *p, int n)
{
	WORD nSession = GetW(p + 4);
	SPeer *pPeer = FindPeer(s, from);
	BYTE out[kMaxPacket];
	if (p[3] == LINK_HELLO)
	{
		if (!CoopNetHosting() || !s_peers || !coop_net_link->GetIVal())
			return;
		if (!pPeer || pPeer->nSession != nSession)
		{
			pPeer = NewPeer(s, from, nSession);
			CoopTrack("link: a PC (address ending in .%d) has it too, lost packets are sent again at once", (int)from.b[7]);
		}
		pPeer->bUp = true;
		Head(out, LINK_ACK, nSession);
		Wire(s, out, 6, from);
		return;
	}
	if (!pPeer || pPeer->nSession != nSession)
		return;
	pPeer->fHeard = Ms();
	if (!pPeer->bUp)
	{
		pPeer->bUp = true;
		CoopTrack("link: the host has it too, lost packets are sent again at once");
		LetGo(*pPeer);
	}
	switch (p[3])
	{
	case LINK_DATA:
		OnData(*pPeer, p, n);
		break;
	case LINK_NACK:
		for (int i = 6; i + 1 < n; i += 2)
		{
			WORD nSeq = GetW(p + i);
			SPacket &k = pPeer->out[nSeq & (kRing - 1)];
			if (k.bUsed && k.nSeq == nSeq && Ms() - k.fLast > min(pPeer->fRtt * 0.5, 50.0))
			{
				pPeer->nResent++;
				k.bAgain = true;
				SendKept(*pPeer, k);
			}
		}
		break;
	case LINK_PING:
		if (n >= 10)
		{
			memcpy(out, p, 10);
			Head(out, LINK_PONG, nSession);
			Wire(s, out, 10, from);
		}
		break;
	case LINK_PONG:
		if (n >= 10)
		{
			double f = (double)(DWORD)((DWORD)Ms() - GetD(p + 6));
			if (f < 5000.0)
				pPeer->fRtt = pPeer->fRtt * 0.7 + f * 0.3;
		}
		break;
	}
}

// What is due: the tester's late packets, second copies, questions for missing ones.
static void Tick()
{
	if (!s_peers)
		return;
	double fNow = Ms();
	static double s_fTick = 0;
	if (fNow - s_fTick < 1.0)
		return;
	s_fTick = fNow;
	for (int i = 0; i < kPeers; i++)
	{
		SPeer &p = s_peers[i];
		if (!p.bUsed)
			continue;
		if (fNow - p.fHeard > kForget)
		{
			p.bUsed = false;
			continue;
		}
		if (!p.bUp)
		{
			if (CoopNetClient() && !s_hold.empty())
			{
				if (fNow - p.fBegan > kHoldBack)
				{
					CoopTrack("link: the host does not answer it, the old way");
					LetGo(p);
				}
				else if (fNow - p.fHello > 50.0)
					Hello(p);
			}
			continue;
		}
		for (WORD n = (WORD)(p.nOut - 32); n != p.nOut; n++)
		{
			SPacket &k = p.out[n & (kRing - 1)];
			if (k.bUsed && k.nSeq == n && !k.bAgain && fNow - k.fAt >= kAgainAfter)
			{
				k.bAgain = true;
				SendKept(p, k);
			}
		}
		BYTE out[6 + 2 * 32];
		int nLen = 6;
		for (WORD n = p.nNext; n != p.nTop && nLen < (int)sizeof(out); n++)
		{
			int k = n & (kRing - 1);
			// (its second copy may still be on the way: one that hasn't come by then is asked for)
			if (p.in[k].bUsed || p.nKind[k] == 1 || fNow - p.fMissing[k] < kAgainAfter + 5.0 ||
				(p.fAsked[k] > 0 && fNow - p.fAsked[k] < p.fRtt + 20.0))
				continue;
			p.fAsked[k] = fNow;
			p.nAsked++;
			PutW(out + nLen, n);
			nLen += 2;
		}
		if (nLen > 6)
		{
			Head(out, LINK_NACK, p.nSession);
			Wire(p.sock, out, nLen, p.addr);
		}
		if (fNow - p.fPing > 1000.0 && fNow - p.fHeard < 30000.0)
		{
			p.fPing = fNow;
			Head(out, LINK_PING, p.nSession);
			PutD(out + 6, (DWORD)fNow);
			Wire(p.sock, out, 10, p.addr);
		}
	}
	while (!s_delayed.empty() && s_delayed.front().fDue <= fNow)
	{
		SDelayed &d = s_delayed.front();
		s_pSendTo(d.sock, (const char *)&d.data[0], (int)d.data.size(), 0, d.addr.b, 16);
		s_delayed.pop_front();
	}
}

static void ReadAddr(SAddr &a, const void *p, int n)
{
	memset(&a, 0, sizeof(a));
	memcpy(a.b, p, min(n, 16));
}

// The engine's server throws out everybody whose address is not one of a home network
// (127, 10, 172.16-31, 192.168: "@LanIPOnly"), and its other kinds of server ask for an
// Ubi.com login. VPNs use others (Radmin 26.x, Hamachi 25.x, Tailscale 100.x), and so
// does the internet. The host's engine gets 10.254.253.N for them; here and at Windows
// it is always the real one.
static DWORD s_nOutside[250];
static int s_nOutsideNext = 0;

static bool HomeAddress(const BYTE *ip)
{
	if (coop_net_outside && coop_net_outside->GetIVal())
		return false;
	return ip[0] == 127 || ip[0] == 10 || (ip[0] == 192 && ip[1] == 168) || (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31);
}

static void ToEngine(SAddr &a)
{
	BYTE *ip = a.b + 4;
	if (!CoopNetHosting() || HomeAddress(ip))
		return;
	DWORD nIP;
	memcpy(&nIP, ip, 4);
	int k = 0;
	while (k < 250 && s_nOutside[k] != nIP)
		k++;
	if (k == 250)
	{
		k = s_nOutsideNext;
		s_nOutsideNext = (k + 1) % 250;
		s_nOutside[k] = nIP;
		CoopTrack("link: somebody asks from outside the home network (VPN or internet, .%d), let in as number %d", (int)ip[3], k + 1);
	}
	// (tester, coop_net_outside 2: an address the engine refuses, to see that it does)
	ip[0] = coop_net_outside && coop_net_outside->GetIVal() == 2 ? 26 : 10;
	ip[1] = 254;
	ip[2] = 253;
	ip[3] = (BYTE)(k + 1);
}

// (also after the game was ended: a last word to them)
static void FromEngine(SAddr &a)
{
	BYTE *ip = a.b + 4;
	if ((ip[0] == 10 || ip[0] == 26) && ip[1] == 254 && ip[2] == 253 && ip[3] >= 1 && ip[3] <= 250 && s_nOutside[ip[3] - 1])
		memcpy(ip, &s_nOutside[ip[3] - 1], 4);
}

static int WINAPI CoopSendTo(NETSOCK s, const char *pBuf, int nLen, int nFlags, const void *pTo, int nToLen)
{
	if (!pTo || nToLen < 8)
		return s_pSendTo(s, pBuf, nLen, nFlags, pTo, nToLen);
	const BYTE *p = (const BYTE *)pBuf;
	SAddr to;
	ReadAddr(to, pTo, nToLen);
	FromEngine(to);
	if (!CoopNetOn() || !s_peers || nLen <= 0 || nLen > kMaxPacket - kHead)
		return s_pSendTo(s, pBuf, nLen, nFlags, to.b, min(nToLen, 16));
	Tick();
	SPeer *pPeer = FindPeer(s, to);
	// (0x7f and 0xff: questions about running games, not a connection)
	if (!pPeer && CoopNetClient() && coop_net_link->GetIVal() && p[0] != 0x7f && p[0] != 0xff)
	{
		pPeer = NewPeer(s, to, (WORD)(1 + (GetTickCount() ^ (GetCurrentProcessId() << 3)) % 65000));
		CoopTrack("link: asking the host");
	}
	if (!pPeer)
		return Wire(s, p, nLen, to);
	if (!pPeer->bUp && CoopNetClient())
	{
		if (Ms() - pPeer->fHello > 50.0 && Ms() - pPeer->fHeard < 20000.0)
			Hello(*pPeer);
		if (Ms() - pPeer->fBegan < kHoldBack)
		{
			s_hold.push_back(std::vector<BYTE>(p, p + nLen));
			return nLen;
		}
	}
	Told(*pPeer, "out", p, nLen);
	return pPeer->bUp ? SendData(*pPeer, p, nLen) : Wire(s, p, nLen, to);
}

// What waits in order goes to the engine, -1 = nothing yet.
static int HandOn(NETSOCK s, char *pBuf, int nLen, void *pFrom, int *pFromLen, bool &bFull)
{
	bFull = false;
	for (int i = 0; i < kPeers; i++)
	{
		SPeer &p = s_peers[i];
		if (!p.bUsed || p.sock != s)
			continue;
		SPacket *k = NextReady(p);
		if (!k || k->nLen > nLen)
		{
			bFull = bFull || (WORD)(p.nTop - p.nNext) >= kRing / 2;
			continue;
		}
		Told(p, "in", k->data, k->nLen);
		memcpy(pBuf, k->data, k->nLen);
		if (pFrom && pFromLen)
		{
			SAddr a = p.addr;
			ToEngine(a);
			memcpy(pFrom, a.b, min(*pFromLen, 16));
			*pFromLen = 16;
		}
		return k->nLen;
	}
	return -1;
}

static int WINAPI CoopRecvFrom(NETSOCK s, char *pBuf, int nLen, int nFlags, void *pFrom, int *pFromLen)
{
	if (!CoopNetOn() || !s_peers)
		return s_pRecvFrom(s, pBuf, nLen, nFlags, pFrom, pFromLen);
	Tick();
	static BYTE s_buf[8192];
	int nErrors = 0;
	for (;;)
	{
		// (after a level load or ALT+TAB more waits at Windows than there is room for here:
		// first hand on, then fetch the next; with a gap in front the rest stays there)
		bool bFull;
		int nReady = HandOn(s, pBuf, nLen, pFrom, pFromLen, bFull);
		if (nReady >= 0)
			return nReady;
		if (bFull)
			break;
		SAddr from;
		int nFrom = sizeof(from.b);
		memset(&from, 0, sizeof(from));
		int n = s_pRecvFrom(s, (char *)s_buf, sizeof(s_buf), nFlags, from.b, &nFrom);
		if (n < 0)
		{
			// (Windows tells here that an earlier packet found nobody: what waits behind it counts)
			DWORD nErr = GetLastError();
			if (nErr != kWouldBlock && nErrors++ < 64)
				continue;
			break;
		}
		if (IsOurs(s_buf, n))
		{
			OnOurs(s, from, s_buf, n);
			continue;
		}
		if (n > nLen)
		{
			SetLastError(kTooLong);
			return -1;
		}
		if (SPeer *pPeer = FindPeer(s, from))
			Told(*pPeer, "in", s_buf, n);
		memcpy(pBuf, s_buf, n);
		if (pFrom && pFromLen)
		{
			ToEngine(from);
			memcpy(pFrom, from.b, min(*pFromLen, 16));
			*pFromLen = 16;
		}
		return n;
	}
	SetLastError(kWouldBlock);
	return -1;
}

// Every place where a module keeps the address of one of these functions.
static int Replace(HMODULE hMod, FARPROC *pOld, int nOld, DWORD_PTR nNew, DWORD_PTR &nWas)
{
	BYTE *pBase = (BYTE *)hMod;
	IMAGE_DOS_HEADER *pDos = (IMAGE_DOS_HEADER *)pBase;
	if (pDos->e_magic != IMAGE_DOS_SIGNATURE)
		return 0;
	IMAGE_NT_HEADERS *pNT = (IMAGE_NT_HEADERS *)(pBase + pDos->e_lfanew);
	const IMAGE_DATA_DIRECTORY &dir = pNT->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	if (pNT->Signature != IMAGE_NT_SIGNATURE || !dir.VirtualAddress || !dir.Size)
		return 0;
	int nDone = 0;
	for (IMAGE_IMPORT_DESCRIPTOR *pImp = (IMAGE_IMPORT_DESCRIPTOR *)(pBase + dir.VirtualAddress); pImp->Name; pImp++)
		for (IMAGE_THUNK_DATA *pFunc = (IMAGE_THUNK_DATA *)(pBase + pImp->FirstThunk); pFunc->u1.Function; pFunc++)
			for (int i = 0; i < nOld; i++)
			{
				// (by address: they are imported by number, from one of two DLLs)
				if (!pOld[i] || (DWORD_PTR)pFunc->u1.Function != (DWORD_PTR)pOld[i])
					continue;
				DWORD nProt = 0, nDummy = 0;
				if (!VirtualProtect(&pFunc->u1.Function, sizeof(DWORD_PTR), PAGE_READWRITE, &nProt))
					continue;
				nWas = (DWORD_PTR)pOld[i];
				*(DWORD_PTR *)&pFunc->u1.Function = nNew;
				VirtualProtect(&pFunc->u1.Function, sizeof(DWORD_PTR), nProt, &nDummy);
				nDone++;
				break;
			}
	return nDone;
}

static void Hook()
{
	if (s_bTried)
		return;
	s_bTried = true;
	HMODULE hNet = GetModuleHandleA("CryNetwork.dll"), h2 = GetModuleHandleA("ws2_32.dll"), h1 = GetModuleHandleA("wsock32.dll");
	if (!hNet || !h2)
	{
		CoopTrack("link: CryNetwork.dll is not there, off");
		return;
	}
	s_peers = new SPeer[kPeers];
	memset(s_peers, 0, sizeof(SPeer) * kPeers);
	FARPROC send[2] = { GetProcAddress(h2, "sendto"), h1 ? GetProcAddress(h1, "sendto") : 0 };
	FARPROC recv[2] = { GetProcAddress(h2, "recvfrom"), h1 ? GetProcAddress(h1, "recvfrom") : 0 };
	s_pSendTo = (SendToFunc)send[0];
	s_pRecvFrom = (RecvFromFunc)recv[0];
	s_pSetOpt = (SetOptFunc)GetProcAddress(h2, "setsockopt");
	DWORD_PTR nWas = 0;
	int nRecv = s_pSendTo && s_pRecvFrom ? Replace(hNet, recv, 2, (DWORD_PTR)CoopRecvFrom, nWas) : 0;
	if (nRecv)
		s_pRecvFrom = (RecvFromFunc)nWas;
	int nSend = nRecv ? Replace(hNet, send, 2, (DWORD_PTR)CoopSendTo, nWas) : 0;
	if (nSend)
		s_pSendTo = (SendToFunc)nWas;
	s_bHooked = nSend > 0 && nRecv > 0;
	if (!s_bHooked)
	{
		// (the receiving half alone only passes on)
		delete[] s_peers;
		s_peers = 0;
	}
	CoopTrack("link: %s (sendto %d, recvfrom %d places in CryNetwork.dll)", s_bHooked ? "ready" : "NOT possible, off", nSend, nRecv);
}

void CoopNetLinkHook() { Hook(); }

void CoopNetLinkInit(IConsole *pConsole)
{
	coop_net_outside = pConsole->CreateVariable("coop_net_outside", "0", 0, "Test (host): 1 = everybody who joins counts as coming from a VPN or the internet, 2 = and the engine is told so (it refuses them)");
	coop_net_link   = pConsole->CreateVariable("coop_net_link", "1", 0, "Online co-op: lost packets are sent again at once (0 = the engine's own way, 0.6 s later)");
	coop_net_lag    = pConsole->CreateVariable("coop_net_lag", "0", 0, "Test: what this PC sends arrives this many ms later (online co-op)");
	coop_net_jitter = pConsole->CreateVariable("coop_net_jitter", "0", 0, "Test: ... and up to this many ms more, changing from packet to packet");
	coop_net_loss   = pConsole->CreateVariable("coop_net_loss", "0", 0, "Test: percent of what this PC sends that never arrives");
}

// Client: a new connection. Its socket may get the number the last one had.
void CoopNetLinkNew()
{
	for (int i = 0; s_peers && i < kPeers; i++)
		s_peers[i].bUsed = false;
	s_sockSized = (NETSOCK)-1;
	s_delayed.clear();
	s_hold.clear();
}

void CoopNetLinkFrame()
{
	if (!CoopNetOn())
	{
		if (s_peers)
			CoopNetLinkNew();
		return;
	}
	Hook();
	if (!s_bHooked)
		return;
	Tick();
	double fNow = Ms();
	if (fNow - s_fReport < 5000.0)
		return;
	float fSec = (float)min((fNow - s_fReport) * 0.001, 10.0);
	bool bFirst = s_fReport <= 0;
	s_fReport = fNow;
	for (int i = 0; i < kPeers; i++)
	{
		SPeer &p = s_peers[i];
		if (!p.bUsed)
			continue;
		// (room for what comes while a level loads or the disk is slow: Windows keeps 64 KB)
		if (s_pSetOpt && s_sockSized != p.sock)
		{
			int nBytes = 512 * 1024;
			s_pSetOpt(p.sock, 0xffff, 0x1002, (const char *)&nBytes, sizeof(nBytes));
			s_sockSized = p.sock;
		}
		if (!bFirst && p.bUp && (p.nSent || p.nGot))
			CoopTrack("link: .%d ping %.0f ms, out %.0f packets/s (%.0f that matter), %.0f KB/s, largest %d bytes; in %.0f/s, %d missing at first, asked %d times, %d gone for good (%d that mattered); sent again %d, longest held back %.0f ms%s",
				(int)p.addr.b[7], p.fRtt, p.nSent / fSec, p.nSentMatters / fSec, p.nSentBytes / fSec / 1024.0f, p.nLargest, p.nGot / fSec, p.nGaps, p.nAsked, p.nLost, p.nLostMatters, p.nResent, p.fHeldMost,
				coop_net_lag->GetFVal() > 0 || coop_net_jitter->GetFVal() > 0 || coop_net_loss->GetFVal() > 0 ? " (tester's bad connection)" : "");
		p.nSent = p.nSentMatters = p.nSentBytes = p.nGot = p.nGaps = p.nAsked = p.nResent = p.nLost = p.nLostMatters = p.nLargest = 0;
		p.fHeldMost = 0;
	}
}

#endif // FC_LOCAL_COOP
