// Far Cry co-op: where the texts of the teammate markers go in a view (DrawMates).
// No game code in here: tools/coop_marks_test.cpp runs it by itself.
#ifndef COOP_MARKS_H
#define COOP_MARKS_H

struct SCoopMark { char sz[64]; float x, y, w, h, fSize, r, g, b, a; bool bBig, bEdge; };   // x, y = middle
struct SCoopTaken { float x0, y0, x1, y1; };      // something of the HUD is there

// All in the view's own 800x600 units, as the game's HUD (HudCommon.lua): radar and stealth
// meter left (from 474 down), damage of the vehicle and goggles beside it, picked up things in
// the middle (504), weapons (548), health, armor, ammo right (541), flashlight and pickups over
// them (500). The lower edge is kept free as a whole: most of it comes and goes.
static const SCoopTaken s_coopHud[] = { { 0, 472, 135, 600 }, { 135, 498, 800, 600 } };
static const int kCoopHud = 2;

// The lowest place for a marker itself (its bar hangs 11 under it).
inline float CoopMarkLowest(float x)
{
	return (x - 18.0f < s_coopHud[0].x1 ? s_coopHud[0].y0 : s_coopHud[1].y0) - 13.0f;
}

inline bool CoopMarkHits(const SCoopMark &k, float x0, float y0, float x1, float y1)
{
	return k.x - k.w * 0.5f < x1 && k.x + k.w * 0.5f > x0 && k.y - k.h * 0.5f < y1 && k.y + k.h * 0.5f > y0;
}

// Text k: off the HUD, off what stands top left (pTop: name and message of the view) and off
// the texts placed before it (pDone). It moves up; at the top of the view down.
inline void CoopMarkPlace(SCoopMark &k, const SCoopMark *const *pDone, int nDone, const SCoopTaken *pTop, int nTop)
{
	bool bDownwards = false;
	for (int nTry = 0; nTry < 16; nTry++)
	{
		if (k.y < k.h * 0.5f + 2)
		{
			k.y = k.h * 0.5f + 2;
			bDownwards = true;
		}
		bool bMoved = false;
		int i;
		for (i = 0; i < kCoopHud && !bMoved; i++)
			if (CoopMarkHits(k, s_coopHud[i].x0, s_coopHud[i].y0, s_coopHud[i].x1, s_coopHud[i].y1))
			{
				k.y = s_coopHud[i].y0 - k.h * 0.5f - 1.0f;
				bDownwards = false;
				bMoved = true;
			}
		for (i = 0; i < nTop && !bMoved; i++)
			if (CoopMarkHits(k, pTop[i].x0, pTop[i].y0, pTop[i].x1, pTop[i].y1))
			{
				k.y = pTop[i].y1 + k.h * 0.5f + 1.0f;
				bDownwards = true;
				bMoved = true;
			}
		for (i = 0; i < nDone && !bMoved; i++)
		{
			const SCoopMark &o = *pDone[i];
			if (!CoopMarkHits(k, o.x - o.w * 0.5f, o.y - o.h * 0.5f, o.x + o.w * 0.5f, o.y + o.h * 0.5f))
				continue;
			float fStep = (o.h + k.h) * 0.5f + 1.0f;
			k.y = o.y + (bDownwards ? fStep : -fStep);
			bMoved = true;
		}
		if (!bMoved)
			return;
	}
}

#endif
