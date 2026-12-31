//////////////////////////////////////////////////////////////////////
// Far Cry co-op: carries the engine's UDP packets over something else (Steam).
//
// The engine only knows UDP sockets, so it keeps talking to one, on this PC:
//   joining PC:  engine <-> 127.0.0.2:port <-> bridge <-> Steam
//   host:        Steam <-> bridge <-> one socket per connection <-> engine (sv_port)
// To the host's engine every player is a client from 127.0.0.x. (127.0.0.2 and
// not .1 on the joining PC: the engine takes .1 for its own local server.)
//
// Each packet carries a number for the connection. When the engine connects anew
// it uses a new port; that gives a new number, and so a new socket on the host, or
// the server would take the new connection for the old one.
//
// One thread does it all: a level load stops the game's thread for seconds.
//////////////////////////////////////////////////////////////////////
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#include <mmsystem.h>
#include <process.h>
#include <string.h>
#include <time.h>

#ifdef FC_LOCAL_COOP

#include "CoopSteamBridge.h"

static const unsigned char kData = 0xC1, kHello = 0xC0;
static const int kHead = 5;                    // kind, connection
static const int kMaxPacket = 4096;            // (the engine sends 1124 bytes at most)
static const int kLinks = 16;
static const DWORD kOldLink = 10000;           // ms a replaced connection is kept
static const DWORD kIdleLink = 300000;         // ... and a silent one (a level load is silent)

struct SLink
{
	bool     bUsed, bReplaced;
	CoopPeer peer;
	unsigned int nConn;
	SOCKET   s;
	DWORD    nHeard;                           // the other PC's last packet
};

static struct SBridge
{
	ICoopPipe *pPipe;
	HANDLE hThread;
	volatile LONG bStop;
	volatile LONG nGamePort;
	bool bHost, bWsa;
	// joining PC
	CoopPeer host;
	SOCKET s;
	sockaddr_in engine;                        // where the engine sends from
	bool bEngine, bHeard;
	unsigned int nConn;
	// host
	SLink links[kLinks];
	volatile LONG nToPipe, nFromPipe, nBytesTo, nBytesFrom, nDropped, nLargest, nLinks;
} s_br;

static SOCKET OpenSocket(unsigned long nIP)
{
	SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (s == INVALID_SOCKET)
		return s;
	sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(nIP);
	u_long nOn = 1;
	int nBuf = 256 * 1024;
	setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char *)&nBuf, sizeof(nBuf));
	// A closed port on the other side must not turn into an error here (SIO_UDP_CONNRESET).
	BOOL bOff = FALSE;
	DWORD nRet = 0;
	WSAIoctl(s, _WSAIOW(IOC_VENDOR, 12), &bOff, sizeof(bOff), 0, 0, &nRet, 0, 0);
	if (bind(s, (sockaddr *)&a, sizeof(a)) == SOCKET_ERROR || ioctlsocket(s, FIONBIO, &nOn) == SOCKET_ERROR)
	{
		closesocket(s);
		return INVALID_SOCKET;
	}
	return s;
}

static void ToPipe(CoopPeer to, unsigned char *pBuf, int nData, unsigned int nConn, bool bQueue)
{
	pBuf[0] = kData;
	memcpy(pBuf + 1, &nConn, 4);
	int n = nData + kHead;
	if (!s_br.pPipe->Send(to, pBuf, n, bQueue))
	{
		InterlockedIncrement(&s_br.nDropped);
		return;
	}
	InterlockedIncrement(&s_br.nToPipe);
	InterlockedExchangeAdd(&s_br.nBytesTo, n);
	if (n > s_br.nLargest)
		s_br.nLargest = n;
}

static void CloseLink(SLink &l)
{
	if (!l.bUsed)
		return;
	closesocket(l.s);
	memset(&l, 0, sizeof(l));
	InterlockedDecrement(&s_br.nLinks);
}

// Host: the socket that stands for this connection of this player.
static SLink *LinkOf(CoopPeer peer, unsigned int nConn, DWORD nNow)
{
	SLink *pNewest = 0;
	int i;
	for (i = 0; i < kLinks; i++)
	{
		SLink &l = s_br.links[i];
		if (!l.bUsed || l.peer != peer)
			continue;
		if (l.nConn == nConn)
			return &l;
		if (!l.bReplaced)
			pNewest = &l;
	}
	// A late packet of an older connection.
	if (pNewest && (int)(nConn - pNewest->nConn) < 0 && nNow - pNewest->nHeard < kOldLink)
		return 0;
	int nFree = -1;
	for (i = 0; i < kLinks && nFree < 0; i++)
		if (!s_br.links[i].bUsed)
			nFree = i;
	if (nFree < 0)
	{
		nFree = 0;
		for (i = 1; i < kLinks; i++)
			if (nNow - s_br.links[i].nHeard > nNow - s_br.links[nFree].nHeard)
				nFree = i;
		CloseLink(s_br.links[nFree]);
	}
	SOCKET s = OpenSocket(0x7F000000 + 10 + nFree);
	if (s == INVALID_SOCKET)
		return 0;
	if (pNewest)
		pNewest->bReplaced = true;
	SLink &l = s_br.links[nFree];
	l.bUsed = true;
	l.bReplaced = false;
	l.peer = peer;
	l.nConn = nConn;
	l.s = s;
	l.nHeard = nNow;
	InterlockedIncrement(&s_br.nLinks);
	return &l;
}

static bool FromEngine(SOCKET s, unsigned char *pBuf, int &nData, sockaddr_in &from)
{
	int nLen = sizeof(from);
	nData = recvfrom(s, (char *)pBuf + kHead, kMaxPacket - kHead, 0, (sockaddr *)&from, &nLen);
	return nData > 0;
}

static unsigned __stdcall BridgeThread(void *)
{
	static unsigned char buf[kMaxPacket];
	timeBeginPeriod(1);
	DWORD nBusy = GetTickCount();
	while (!s_br.bStop)
	{
		DWORD nNow = GetTickCount();
		int i, n;
		sockaddr_in from;
		// Wait for the engine a moment (Steam has nothing to wait on).
		fd_set fds;
		FD_ZERO(&fds);
		int nSockets = 0;
		if (!s_br.bHost)
		{
			FD_SET(s_br.s, &fds);
			nSockets++;
		}
		for (i = 0; i < kLinks; i++)
			if (s_br.links[i].bUsed)
			{
				FD_SET(s_br.links[i].s, &fds);
				nSockets++;
			}
		int nWait = nNow - nBusy < 5000 ? 1 : 10;
		timeval tv = { 0, nWait * 1000 };
		if (!nSockets)
			Sleep(nWait);
		else if (select(0, &fds, 0, 0, &tv) == SOCKET_ERROR)
			Sleep(nWait);
		nNow = GetTickCount();

		// Engine to Steam.
		if (!s_br.bHost)
		{
			for (int k = 0; k < 256 && FromEngine(s_br.s, buf, n, from); k++)
			{
				if (!s_br.bEngine || from.sin_port != s_br.engine.sin_port)
				{
					s_br.nConn++;            // the engine connects anew
					s_br.bHeard = false;
				}
				s_br.engine = from;
				s_br.bEngine = true;
				ToPipe(s_br.host, buf, n, s_br.nConn, !s_br.bHeard);
				nBusy = nNow;
			}
		}
		else
		{
			for (i = 0; i < kLinks; i++)
			{
				SLink &l = s_br.links[i];
				if (!l.bUsed)
					continue;
				for (int k = 0; k < 256 && FromEngine(l.s, buf, n, from); k++)
				{
					if (!l.bReplaced && ntohs(from.sin_port) == (u_short)s_br.nGamePort)
						ToPipe(l.peer, buf, n, l.nConn, false);
					nBusy = nNow;
				}
				if (nNow - l.nHeard > (l.bReplaced ? kOldLink : kIdleLink))
					CloseLink(l);
			}
		}

		// Steam to engine.
		CoopPeer peer = 0;
		for (int k = 0; k < 512 && (n = s_br.pPipe->Receive(peer, buf, sizeof(buf))) > 0; k++)
		{
			nBusy = nNow;
			if (n <= kHead || buf[0] != kData)
				continue;                    // (a greeting)
			unsigned int nConn;
			memcpy(&nConn, buf + 1, 4);
			InterlockedIncrement(&s_br.nFromPipe);
			InterlockedExchangeAdd(&s_br.nBytesFrom, n);
			if (!s_br.bHost)
			{
				if (peer != s_br.host || !s_br.bEngine || nConn != s_br.nConn)
					continue;
				s_br.bHeard = true;
				sendto(s_br.s, (const char *)buf + kHead, n - kHead, 0, (sockaddr *)&s_br.engine, sizeof(s_br.engine));
				continue;
			}
			SLink *l = LinkOf(peer, nConn, nNow);
			if (!l)
				continue;
			l->nHeard = nNow;
			sockaddr_in to;
			memset(&to, 0, sizeof(to));
			to.sin_family = AF_INET;
			to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			to.sin_port = htons((u_short)s_br.nGamePort);
			sendto(l->s, (const char *)buf + kHead, n - kHead, 0, (sockaddr *)&to, sizeof(to));
		}
	}
	timeEndPeriod(1);
	return 0;
}

static bool Begin(ICoopPipe *pPipe, bool bHost)
{
	CoopBridgeStop();
	memset(&s_br, 0, sizeof(s_br));
	s_br.pPipe = pPipe;
	s_br.bHost = bHost;
	s_br.s = INVALID_SOCKET;
	WSADATA wsa;
	s_br.bWsa = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
	return s_br.bWsa;
}

static bool Go()
{
	unsigned int nId;
	s_br.hThread = (HANDLE)_beginthreadex(0, 0, BridgeThread, 0, 0, &nId);
	if (s_br.hThread)
		SetThreadPriority(s_br.hThread, THREAD_PRIORITY_ABOVE_NORMAL);
	return s_br.hThread != 0;
}

bool CoopBridgeStartHost(ICoopPipe *pPipe, int nGamePort)
{
	if (!Begin(pPipe, true))
		return false;
	s_br.nGamePort = nGamePort;
	if (Go())
		return true;
	CoopBridgeStop();
	return false;
}

int CoopBridgeStartClient(ICoopPipe *pPipe, CoopPeer host)
{
	if (!Begin(pPipe, false))
		return 0;
	s_br.host = host;
	s_br.nConn = (unsigned int)time(0);          // above the numbers of an earlier run
	s_br.s = OpenSocket(0x7F000002);
	sockaddr_in a;
	int nLen = sizeof(a);
	if (s_br.s != INVALID_SOCKET && getsockname(s_br.s, (sockaddr *)&a, &nLen) == 0)
	{
		// The greeting opens the connection while the engine still gets ready.
		unsigned char hello[kHead] = { kHello, 0, 0, 0, 0 };
		pPipe->Send(host, hello, sizeof(hello), true);
		if (Go())
			return ntohs(a.sin_port);
	}
	CoopBridgeStop();
	return 0;
}

void CoopBridgeSetPort(int nGamePort)
{
	InterlockedExchange(&s_br.nGamePort, nGamePort);
}

void CoopBridgeStop()
{
	if (s_br.hThread)
	{
		InterlockedExchange(&s_br.bStop, 1);
		WaitForSingleObject(s_br.hThread, 2000);
		CloseHandle(s_br.hThread);
		s_br.hThread = 0;
	}
	if (!s_br.bWsa)
		return;
	for (int i = 0; i < kLinks; i++)
		CloseLink(s_br.links[i]);
	if (s_br.s != INVALID_SOCKET)
		closesocket(s_br.s);
	s_br.s = INVALID_SOCKET;
	WSACleanup();
	s_br.bWsa = false;
}

bool CoopBridgeRunning()
{
	return s_br.hThread != 0;
}

void CoopBridgeGetStats(SCoopBridgeStats &s)
{
	s.nToPipe = InterlockedExchange(&s_br.nToPipe, 0);
	s.nFromPipe = InterlockedExchange(&s_br.nFromPipe, 0);
	s.nBytesToPipe = InterlockedExchange(&s_br.nBytesTo, 0);
	s.nBytesFromPipe = InterlockedExchange(&s_br.nBytesFrom, 0);
	s.nDropped = InterlockedExchange(&s_br.nDropped, 0);
	s.nLargest = InterlockedExchange(&s_br.nLargest, 0);
	s.nLinks = s_br.nLinks;
}

#endif // FC_LOCAL_COOP
