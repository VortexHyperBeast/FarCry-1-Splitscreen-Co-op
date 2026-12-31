//////////////////////////////////////////////////////////////////////
// Far Cry co-op: carries the engine's UDP packets over something else (Steam).
// No engine code in here, see CoopSteamBridge.cpp.
//////////////////////////////////////////////////////////////////////
#ifndef COOP_STEAM_BRIDGE_H
#define COOP_STEAM_BRIDGE_H

typedef unsigned __int64 CoopPeer;      // a Steam ID

// What the packets travel over. Called from the bridge's own thread only.
struct ICoopPipe
{
	virtual ~ICoopPipe() {}
	virtual bool Send(CoopPeer to, const void *pData, int nBytes, bool bQueue) = 0;   // bQueue: wait for the connection; else drop rather than wait
	virtual int  Receive(CoopPeer &from, void *pData, int nMax) = 0;                  // bytes, 0 = nothing there
};

struct SCoopBridgeStats
{
	int nToPipe, nFromPipe;             // packets
	int nBytesToPipe, nBytesFromPipe;
	int nDropped;                       // the pipe refused them
	int nLargest;
	int nLinks;                         // host: connections known
};

bool CoopBridgeStartHost(ICoopPipe *pPipe, int nGamePort);         // others reach the game on 127.0.0.1:nGamePort
int  CoopBridgeStartClient(ICoopPipe *pPipe, CoopPeer host);       // the port on 127.0.0.2 to connect to, 0 = failed
void CoopBridgeSetPort(int nGamePort);
void CoopBridgeStop();                                             // waits for the thread
bool CoopBridgeRunning();
void CoopBridgeGetStats(SCoopBridgeStats &s);                      // since the last call

#endif
