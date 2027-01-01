//////////////////////////////////////////////////////////////////////
// Far Cry co-op: text chat for keyboard players in online games (CoopChat.cpp,
// the settings page is CoopChatMenu.cpp).
//////////////////////////////////////////////////////////////////////
#ifndef COOP_CHAT_H
#define COOP_CHAT_H
#ifdef FC_LOCAL_COOP

#include <vector>

class CStream;

enum EChatMsg
{
	eXChat = 20,     // host -> everybody: colour, name, text (shown as is)
	eXSay            // joined PC -> host: text of one of its players
};

struct SChatShow            // one line as it is drawn
{
	string szName, szText;
	int    nColor;
};

// Where a block is drawn: view units 0..800 x 0..600 of the canvas.
struct SChatCanvas
{
	float ox, oy;           // top left of the canvas in menu units (0 for a real view)
	float sx, sy;           // rectangles: menu units per view unit
	float tx, ty;           // texts: the same, the way the font places them
	float fk;               // text size factor
	float fOpacity;         // 0.2 .. 1
	float fVis;             // 0 .. 1: auto-hide
	int   nPos;             // 0 bottom left (above the radar), 1 bottom right, 2 top left, 3 top right
	int   nMaxRows;
};

void  CoopChatInit();                         // once, with CoopNetExtraInit
void  CoopChatFrame();                        // every frame (online: in a game)
bool  CoopChatEatsEsc();                      // ESC closes the chat line now, it must not open the menu too
bool  CoopChatTyping();                       // the keys belong to the chat line now (also 2 frames after)
void  CoopChatOnNet(int nFrom, int nWhat, CStream &stm);
int   CoopChatLines(SChatShow *pOut, int nMax);   // the newest lines, oldest first
float CoopChatVisible();                      // 0..1 (auto-hide), 0 = nothing to draw
const char *CoopChatTypedText();              // the line being written, 0 = not typing
void  CoopChatTestStart();                    // coop_selftest=chat

// Settings (the page in CoopChatMenu.cpp and the cfg file)
int   CoopChatKey();
int   CoopChatPos();
int   CoopChatOpacity();                      // percent
bool  CoopChatAutoHide();
void  CoopChatSetKey(int nKey);
void  CoopChatSetPos(int nPos);
void  CoopChatSetOpacity(int nPercent);
void  CoopChatSetAutoHide(bool bOn);
bool  CoopChatKeyAllowed(int nKey);
const char *CoopChatKeyName(int nKey);
const char *CoopChatKeyList();                // "Y U I M N O P ..." for the page's message
bool  CoopChatEatsEscVia(const char *szRoute);   // as CoopChatEatsEsc, logs the route while a line is open / just closed
void  CoopChatNote(const char *szName, const char *szText, int nColor);   // puts a line up (no network)

#endif // FC_LOCAL_COOP
#endif
