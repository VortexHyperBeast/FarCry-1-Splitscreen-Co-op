// g++ -o /tmp/marks tools/coop_marks_test.cpp && /tmp/marks : texts of the teammate markers never
// lie on the HUD, on each other or outside, in any split (view 1/1, 1/2 wide or high, 1/4).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ModSDK/CryGame/Coop/CoopMarks.h"
static float R(float a, float b) { return a + (b - a) * rand() / RAND_MAX; }
int main()
{
	int nBad = 0, nRuns = 0;
	float div[4][2] = { { 1, 1 }, { 1, 0.5f }, { 0.5f, 1 }, { 0.5f, 0.5f } };
	for (int v = 0; v < 4; v++)
		for (int big = 0; big < 2; big++)
			for (int n = 0; n < 100000; n++, nRuns++)
			{
				float kx = div[v][0], ky = div[v][1], t = big ? 1.4f : 1.0f;
				SCoopTaken top[2] = { { 0, 0, (10 + R(12, 110) * t) / kx, (6 + 13 * t) / ky }, { 0, 0, (10 + R(60, 220) * t) / kx, (8 + 27 * t) / ky } };
				int nTop = rand() % 3;
				SCoopMark m[3];
				const SCoopMark *done[3];
				for (int i = 0; i < 3; i++)
				{
					SCoopMark &k = m[i];
					float x = R(24, 776), y = R(24, 700);
					if (rand() % 3 == 0) x = rand() % 2 ? 24.0f : 776.0f;
					if (y > CoopMarkLowest(x)) y = CoopMarkLowest(x);
					if (y + 11 > (x < 135 ? 472 : 498)) nBad++;
					k.bBig = true;
					k.w = R(60, 190) * t / kx; k.h = 16 * t / ky + 4;
					if (k.w > 790) k.w = 790;
					k.x = x;
					if (k.x < k.w * 0.5f + 4) k.x = k.w * 0.5f + 4;
					if (k.x > 796 - k.w * 0.5f) k.x = 796 - k.w * 0.5f;
					k.y = (x < 30 || x > 770) && y + 14 + k.h < CoopMarkLowest(x) ? y + 14 + k.h * 0.5f : y - 6 - k.h * 0.5f;
					CoopMarkPlace(k, done, i, top, nTop);
					bool b = k.y - k.h * 0.5f < 0;
					for (int j = 0; j < 2; j++) b = b || CoopMarkHits(k, s_coopHud[j].x0, s_coopHud[j].y0, s_coopHud[j].x1, s_coopHud[j].y1);
					for (int j = 0; j < nTop; j++) b = b || CoopMarkHits(k, top[j].x0, top[j].y0, top[j].x1, top[j].y1);
					for (int j = 0; j < i; j++) b = b || CoopMarkHits(k, m[j].x - m[j].w / 2, m[j].y - m[j].h / 2, m[j].x + m[j].w / 2, m[j].y + m[j].h / 2);
					if (b && nBad++ < 5) printf("view %d big %d: %.0f %.0f %.0fx%.0f\n", v, big, k.x, k.y, k.w, k.h);
					done[i] = &k;
				}
			}
	printf("%d runs, %d bad\n", nRuns, nBad);
	return nBad != 0;
}
