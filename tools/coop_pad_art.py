#!/usr/bin/env python3
"""Draws the controller pictures of the co-op controls page.

Writes docs/coop/data/Textures/Coop/pad_{xbox,ps,switch,glow}.dds (DXT5, white
line art on transparent, 1024x1024 with the picture in the top 1024x688) and
ModSDK/CryGame/Coop/CoopPadLayout.inl (where every button is, in the 700x470
units used here). Run from the repo root:  python3 tools/coop_pad_art.py [preview_dir]
"""
import math, os, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

W, H = 700, 470          # layout units
TEX = 1024
K = TEX / W              # layout unit -> texture pixel
SS = 3                   # supersampling
LINE = 1.8               # line width, layout units
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"

def spline(pts, closed=True, n=14):
    out = []
    m = len(pts)
    rng = range(m) if closed else range(m - 1)
    for i in rng:
        p0 = pts[(i - 1) % m] if closed or i > 0 else pts[0]
        p1 = pts[i]; p2 = pts[(i + 1) % m]
        p3 = pts[(i + 2) % m] if closed or i + 2 < m else pts[-1]
        for s in range(n):
            t = s / n
            t2, t3 = t * t, t * t * t
            out.append(tuple(0.5 * ((2 * p1[j]) + (-p0[j] + p2[j]) * t + (2 * p0[j] - 5 * p1[j] + 4 * p2[j] - p3[j]) * t2 + (-p0[j] + 3 * p1[j] - 3 * p2[j] + p3[j]) * t3) for j in (0, 1)))
    if not closed:
        out.append(pts[-1])
    return out

def mirror(pts):
    return [(W - x, y) for x, y in pts]

class Canvas:
    def __init__(self):
        self.img = Image.new("RGBA", (int(TEX * SS), int(round(H * K * SS))), (0, 0, 0, 0))
        self.d = ImageDraw.Draw(self.img)
    def P(self, p):
        return (p[0] * K * SS, p[1] * K * SS)
    def line(self, pts, w=LINE, a=0.9, closed=False):
        pp = [self.P(p) for p in pts]
        if closed:
            pp.append(pp[0])
        col = (255, 255, 255, int(255 * a))
        self.d.line(pp, fill=col, width=int(w * K * SS), joint="curve")
        r = w * K * SS / 2
        for x, y in pp[::max(1, len(pp) // 400)]:
            self.d.ellipse([x - r, y - r, x + r, y + r], fill=col)
    def fill(self, pts, a=0.4):
        self.d.polygon([self.P(p) for p in pts], fill=(0, 0, 0, int(255 * a)))
    def circle(self, c, r, w=LINE, a=0.9, fillA=0.0):
        x, y = self.P(c); rr = r * K * SS
        if fillA:
            self.d.ellipse([x - rr, y - rr, x + rr, y + rr], fill=(0, 0, 0, int(255 * fillA)))
        self.d.ellipse([x - rr, y - rr, x + rr, y + rr], outline=(255, 255, 255, int(255 * a)), width=int(w * K * SS))
    def text(self, c, s, size, a=0.95):
        f = ImageFont.truetype(FONT, int(size * K * SS))
        self.d.text(self.P(c), s, font=f, fill=(255, 255, 255, int(255 * a)), anchor="mm")
    def rrect(self, box, rad, w=LINE, a=0.9):
        x0, y0, x1, y1 = [v * K * SS for v in box]
        self.d.rounded_rectangle([x0, y0, x1, y1], radius=rad * K * SS, outline=(255, 255, 255, int(255 * a)), width=int(w * K * SS))
    def result(self):
        return self.img.resize((TEX, int(round(H * K))), Image.LANCZOS)

def bumpers(cv):
    left = [(158, 108), (172, 84), (205, 68), (250, 64), (276, 74), (282, 100), (262, 93), (212, 92), (178, 100)]
    for pts in (left, mirror(left)):
        cv.line(spline(pts), closed=True)
    ltrig = [(176, 60), (200, 38), (240, 30), (268, 38), (272, 58), (236, 52), (200, 56)]
    for pts in (ltrig, mirror(ltrig)):
        cv.line(spline(pts), closed=True, a=0.8)

def stick(cv, c):
    cv.circle(c, 54, w=1.0, a=0.28)
    cv.circle(c, 31, w=1.4, a=0.7)
    cv.circle(c, 22, w=LINE, a=0.95, fillA=0.25)

def dpad(cv, c):
    x, y = c; a = 14; l = 28
    pts = [(x - a, y - l), (x + a, y - l), (x + a, y - a), (x + l, y - a), (x + l, y + a), (x + a, y + a),
           (x + a, y + l), (x - a, y + l), (x - a, y + a), (x - l, y + a), (x - l, y - a), (x - a, y - a)]
    cv.line(pts, closed=True)

def small_buttons_xbox(cv):
    cv.circle((312, 166), 12); cv.circle((390, 166), 12)
    # view: two squares, menu: three bars
    cv.rrect((306, 161, 316, 169), 1, w=1.2); cv.rrect((308, 163, 318, 171), 1, w=1.2)
    for yy in (162, 166, 170):
        cv.line([(384, yy), (396, yy)], w=1.4)

# ---------------------------------------------------------------- layouts
# per button: key -> (shape, cx, cy, w, h) for the highlight / click area
# plus the callout: (side 0 left / 1 right, label y, elbow x, anchor x, anchor y)
SWITCH = dict(
    LT=("rect", 225, 46, 96, 22), LB=("rect", 218, 83, 108, 20), RT=("rect", 475, 46, 96, 22), RB=("rect", 482, 83, 108, 20),
    LTHUMB=("circ", 200, 155, 64, 64), RTHUMB=("circ", 420, 245, 64, 64),
    UP=("rect", 262, 240, 28, 28), DOWN=("rect", 262, 296, 28, 28), LEFT=("rect", 234, 268, 28, 28), RIGHT=("rect", 290, 268, 28, 28),
    Y=("circ", 492, 130, 44, 44), X=("circ", 452, 165, 44, 44), B=("circ", 530, 165, 44, 44), A=("circ", 490, 205, 44, 44),
)
SWITCH_CALL = dict(
    LT=(0, 46, 160, 182, 52), LB=(0, 86, 150, 170, 92), LTHUMB=(0, 155, 120, 172, 155),
    RT=(1, 46, 540, 520, 52), RB=(1, 86, 550, 530, 92),
    Y=(1, 130, 520, 512, 130), B=(1, 165, 570, 552, 165), A=(1, 205, 520, 510, 205),
    X=(1, 252, 478, 456, 187), RTHUMB=(1, 306, 500, 440, 258),
)
SWITCH_DPAD = (0, 268, 232)   # side, leader y (to the cross), x the leader ends at

def xbox_drawn(cv, switch=True):
    body = [(168, 104), (230, 90), (350, 86), (470, 90), (532, 104), (566, 150), (596, 230), (618, 320), (626, 390), (612, 424), (580, 436),
            (545, 424), (512, 392), (486, 360), (440, 340), (350, 334), (260, 340), (214, 360), (188, 392), (155, 424), (120, 436), (88, 424), (74, 390), (82, 320), (104, 230), (134, 150)]
    if switch:
        body = [(x, y) for x, y in body]
    cv.fill(spline(body), 0.45)
    cv.line(spline(body), w=LINE + 0.4)
    bumpers(cv)
    inner = [(212, 372), (262, 346), (350, 338), (438, 346), (488, 372)]
    cv.line(spline(inner, closed=False, n=20), w=1.2, a=0.6)
    stick(cv, (200, 155)); stick(cv, (420, 245)); dpad(cv, (262, 268))
    if not switch:
        names = dict(Y="Y", X="X", B="B", A="A")
    else:
        names = dict(Y="X", X="Y", B="A", A="B")
    for k, s in names.items():
        c = SWITCH[k][1:3]
        cv.circle(c, 20, w=LINE, a=0.95, fillA=0.25)
        cv.text((c[0], c[1] + 1), s, 24)
    if switch:
        cv.circle((318, 162), 10); cv.line([(313, 162), (323, 162)], w=1.8)                 # minus
        cv.circle((382, 162), 10); cv.line([(377, 162), (387, 162)], w=1.8); cv.line([(382, 157), (382, 167)], w=1.8)   # plus
        cv.circle((350, 205), 11, a=0.7)   # home
    else:
        small_buttons_xbox(cv)

PS = dict(
    LT=("rect", 225, 46, 96, 22), LB=("rect", 218, 83, 108, 20), RT=("rect", 475, 46, 96, 22), RB=("rect", 482, 83, 108, 20),
    LTHUMB=("circ", 285, 285, 26, 26), RTHUMB=("circ", 415, 285, 26, 26),
    UP=("rect", 200, 150, 28, 28), DOWN=("rect", 200, 206, 28, 28), LEFT=("rect", 172, 178, 28, 28), RIGHT=("rect", 228, 178, 28, 28),
    Y=("circ", 500, 136, 20, 20), X=("circ", 462, 176, 20, 20), B=("circ", 538, 176, 20, 20), A=("circ", 500, 216, 20, 20),
)
PS_CALL = dict(
    LT=(0, 46, 160, 182, 52), LB=(0, 86, 150, 170, 92), LTHUMB=(0, 318, 225, 266, 292),
    RT=(1, 46, 540, 520, 52), RB=(1, 86, 550, 530, 92),
    Y=(1, 136, 540, 522, 136), B=(1, 176, 590, 560, 176), A=(1, 216, 540, 522, 216),
    X=(1, 262, 480, 462, 198), RTHUMB=(1, 330, 480, 437, 292),
)
PS_DPAD = (0, 178, 142)

def ps(cv):
    body = [(190, 110), (260, 96), (350, 92), (440, 96), (510, 110), (560, 150), (600, 230), (630, 320), (636, 392), (614, 432), (576, 444),
            (536, 428), (500, 388), (462, 352), (420, 340), (350, 336), (280, 340), (238, 352), (200, 388), (164, 428), (124, 444), (86, 432), (64, 392), (70, 320), (100, 230), (140, 150)]
    cv.fill(spline(body), 0.45)
    cv.line(spline(body), w=LINE + 0.4)
    bumpers(cv)
    # touch pad and the small buttons
    cv.rrect((282, 112, 418, 192), 14, w=1.6, a=0.8)
    cv.circle((246, 126), 7, w=1.4); cv.circle((454, 126), 7, w=1.4)
    cv.circle((350, 236), 9, w=1.2, a=0.6)
    stick(cv, (285, 285)); stick(cv, (415, 285)); dpad(cv, (200, 178))
    # face buttons: triangle, square, circle, cross
    for k, c in (("Y", XBOX_PS("Y")), ("X", XBOX_PS("X")), ("B", XBOX_PS("B")), ("A", XBOX_PS("A"))):
        cv.circle(c, 20, w=LINE, a=0.95, fillA=0.25)
    cx, cy = PS["Y"][1:3]
    cv.line([(cx, cy - 10), (cx + 9, cy + 6), (cx - 9, cy + 6)], w=1.8, closed=True)
    cx, cy = PS["X"][1:3]
    cv.line([(cx - 8, cy - 8), (cx + 8, cy - 8), (cx + 8, cy + 8), (cx - 8, cy + 8)], w=1.8, closed=True)
    cx, cy = PS["B"][1:3]
    cv.circle((cx, cy), 9, w=1.8)
    cx, cy = PS["A"][1:3]
    cv.line([(cx - 8, cy - 8), (cx + 8, cy + 8)], w=2.0); cv.line([(cx + 8, cy - 8), (cx - 8, cy + 8)], w=2.0)

def XBOX_PS(k):
    return PS[k][1:3]


# ---------------------------------------------------------------- Xbox: the supplied photo
PHOTO = "tools/art/xbox_controller.png"
PW, PH, PY0 = 829, 660, 55          # crop of the photo (x 0..829, y 55..715)
PS_ = W / PW                         # photo px -> layout unit
XH = int(round(PH * PS_))            # layout height of the Xbox picture

def U(x, y):
    return (x * PS_, (y - PY0) * PS_)

def uc(shape, cx, cy, w, h):
    x, y = U(cx, cy)
    return (shape, round(x, 1), round(y, 1), round(w * PS_, 1), round(h * PS_, 1))

XBOX = dict(
    LT=uc("rect", 212, 108, 150, 36), LB=uc("rect", 212, 166, 160, 40), RT=uc("rect", 617, 108, 150, 36), RB=uc("rect", 612, 166, 160, 40),
    LTHUMB=uc("circ", 198, 292, 50, 50), RTHUMB=uc("circ", 519, 418, 50, 50),
    UP=uc("rect", 300, 396, 34, 34), DOWN=uc("rect", 300, 468, 34, 34), LEFT=uc("rect", 264, 432, 34, 34), RIGHT=uc("rect", 336, 432, 34, 34),
    Y=uc("circ", 623, 238, 30, 30), X=uc("circ", 565, 293, 30, 30), B=uc("circ", 680, 296, 30, 30), A=uc("circ", 623, 348, 30, 30),
)
def cc(side, ly, ex, ax, ay):
    return (side, round((ly - PY0) * PS_, 1), round(ex * PS_, 1), round(ax * PS_, 1), round((ay - PY0) * PS_, 1))
XBOX_CALL = dict(
    LT=cc(0, 100, 110, 178, 108), LB=cc(0, 180, 100, 150, 172), LTHUMB=cc(0, 292, 100, 150, 292),
    RT=cc(1, 100, 720, 650, 108), RB=cc(1, 180, 730, 675, 172),
    Y=cc(1, 238, 720, 654, 238), B=cc(1, 296, 760, 712, 296), A=cc(1, 348, 720, 654, 348),
    X=cc(1, 420, 610, 566, 323), RTHUMB=cc(1, 520, 640, 568, 460),
)
XBOX_DPAD = (0, round((432 - PY0) * PS_, 1), round(232 * PS_, 1))

def cutout():
    im = Image.open(PHOTO).convert("RGB")
    a = np.array(im).astype(int)
    m = Image.fromarray(((np.abs(a - 23).max(axis=2) > 2) * 255).astype("uint8"))
    m = m.filter(ImageFilter.MaxFilter(9)).filter(ImageFilter.MinFilter(9))
    f = m.copy()
    ImageDraw.floodfill(f, (2, 2), 128, thresh=0)
    solid = np.array(f) != 128
    sm = Image.fromarray((solid * 255).astype("uint8")).filter(ImageFilter.GaussianBlur(4))
    sm = sm.point(lambda v: 255 if v > 128 else 0).filter(ImageFilter.MinFilter(3))   # smooth the noisy grip edge
    return im, sm

def xbox_photo():
    im, m = cutout()
    box = (0, PY0, PW, PY0 + PH)
    size = (TEX, int(round(XH * K)))
    im = im.crop(box).resize(size, Image.LANCZOS).convert("RGBA")
    m = m.crop(box).resize(size, Image.LANCZOS)
    alpha = m.filter(ImageFilter.GaussianBlur(1.2))
    out = Image.new("RGBA", size, (0, 0, 0, 0))
    # soft light halo and a thin light rim so the dark pad stands out
    halo = m.filter(ImageFilter.MaxFilter(21)).filter(ImageFilter.GaussianBlur(9))
    h = Image.new("RGBA", size, (150, 168, 158, 0)); h.putalpha(halo.point(lambda v: int(v * 0.55)))
    out.alpha_composite(h)
    rim = Image.fromarray(np.clip(np.array(m.filter(ImageFilter.MaxFilter(5))).astype(int) - np.array(m.filter(ImageFilter.MinFilter(3))).astype(int), 0, 255).astype("uint8")).filter(ImageFilter.GaussianBlur(0.8))
    r = Image.new("RGBA", size, (205, 215, 210, 0)); r.putalpha(rim.point(lambda v: int(v * 0.75)))
    out.alpha_composite(r)
    im.putalpha(alpha)
    out.alpha_composite(im)
    # triggers, drawn (the photo shows only the bumpers)
    cv = Canvas()
    cv.img = Image.new("RGBA", (size[0] * SS, size[1] * SS), (0, 0, 0, 0)); cv.d = ImageDraw.Draw(cv.img)
    lt = [(140, 138), (158, 104), (205, 86), (262, 90), (286, 112), (240, 120), (190, 128)]
    for pts in (lt, [(PW - x, y) for x, y in lt]):
        up = [U(x, y) for x, y in pts]
        cv.fill(spline(up), 0.55)
        cv.line(spline(up), closed=True, w=2.0, a=0.85)
    t = cv.img.resize(size, Image.LANCZOS)
    out.alpha_composite(t)
    return out

# ---------------------------------------------------------------- PlayStation: the supplied DualSense picture
DS = "tools/art/dualsense_controller.webp"
DSF = 1920                      # positions below are in a 1920x1080 view of the picture
def ds_prepare():
    im = Image.open(DS).convert("RGBA").resize((DSF, DSF * 9 // 16), Image.LANCZOS)
    a = np.array(im)[..., 3]
    ys, xs = np.where(a > 160)
    box = (int(xs.min()) - 6, int(ys.min()) - 6, int(xs.max()) + 7, int(ys.max()) + 7)   # no floor shadow, no empty margin
    # the shadow under the grips is faint: keep only what is solid
    al = Image.fromarray(np.clip((a.astype(int) - 150) * 255 // 105, 0, 255).astype("uint8"))
    im.putalpha(al)
    return im.crop(box), box

_DS_IM, _DS_BOX = ds_prepare()
DW, DH = _DS_BOX[2] - _DS_BOX[0], _DS_BOX[3] - _DS_BOX[1]
DS_ = W / DW
DSH = int(round(DH * DS_))
def D(x, y):
    return ((x - _DS_BOX[0]) * DS_, (y - _DS_BOX[1]) * DS_)
def dc(shape, cx, cy, w, h):
    x, y = D(cx, cy)
    return (shape, round(x, 1), round(y, 1), round(w * DS_, 1), round(h * DS_, 1))
def dcc(side, ly, ex, ax, ay):
    return (side, round(D(0, ly)[1], 1), round(D(ex, 0)[0], 1), round(D(ax, 0)[0], 1), round(D(0, ay)[1], 1))
PS = dict(
    LT=dc("rect", 604, 186, 150, 34), LB=dc("rect", 625, 226, 150, 36), RT=dc("rect", 1316, 186, 150, 34), RB=dc("rect", 1295, 226, 150, 36),
    LTHUMB=dc("circ", 778, 537, 70, 70), RTHUMB=dc("circ", 1142, 537, 70, 70),
    UP=dc("rect", 604, 322, 62, 62), DOWN=dc("rect", 604, 440, 62, 62), LEFT=dc("rect", 545, 381, 62, 62), RIGHT=dc("rect", 662, 381, 62, 62),
    Y=dc("circ", 1316, 294, 40, 40), X=dc("circ", 1232, 379, 40, 40), B=dc("circ", 1401, 379, 40, 40), A=dc("circ", 1316, 462, 40, 40),
)
PS_CALL = dict(
    LT=dcc(0, 186, 470, 535, 186), LB=dcc(0, 262, 470, 560, 236), LTHUMB=dcc(0, 640, 600, 716, 565),
    RT=dcc(1, 186, 1450, 1394, 186), RB=dcc(1, 262, 1450, 1350, 236),
    Y=dcc(1, 294, 1480, 1356, 294), B=dcc(1, 379, 1560, 1441, 379), A=dcc(1, 462, 1480, 1356, 462),
    X=dcc(1, 120, 1250, 1232, 340), RTHUMB=dcc(1, 640, 1300, 1208, 565),
)
PS_DPAD = (0, round(D(0, 381)[1], 1), round(D(512, 0)[0], 1))

def ps_photo():
    size = (TEX, int(round(DSH * K)))
    return _DS_IM.resize(size, Image.LANCZOS)

def glow():
    S = 256
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    for r in range(120, 60, -1):    # soft ring
        a = int(255 * max(0.0, 1 - abs(r - 96) / 24.0) ** 1.5)
        d.ellipse([128 - r, 128 - r, 128 + r, 128 + r], outline=(255, 255, 255, a))
    for r in range(96, 0, -1):      # faint fill
        d.ellipse([128 - r, 128 - r, 128 + r, 128 + r], fill=(255, 255, 255, 70), outline=None)
    img2 = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    img2.alpha_composite(img)
    return img2

def save_dds(img, path, size):
    # The picture fills the whole texture (stretched in height), so the game draws it
    # with the same full 0..1 texture coordinates as the other menu pictures.
    img.resize(size, Image.LANCZOS).save(path, pixel_format="DXT5")

def emit_layout(path):
    def block(name, tbl, call, dpad):
        s = "// %s\n" % name
        s += "static const SPadBtn s_pad%s[] =\n{\n" % name
        for k in ("A", "B", "X", "Y", "LB", "RB", "LT", "RT", "LTHUMB", "RTHUMB", "UP", "DOWN", "LEFT", "RIGHT"):
            sh, cx, cy, w, h = tbl[k]
            c = call.get(k)
            if c is None:
                c = (dpad[0], 0, 0, 0, 0)
            s += "\t{ COOP_PAD_%s, %d, %.1ff, %.1ff, %.1ff, %.1ff, %d, %.1ff, %.1ff, %.1ff, %.1ff, %d },\n" % (
                k, 1 if sh == "circ" else 0, cx, cy, w, h, c[0], c[1], c[2], c[3], c[4], 1 if k in call else 0)
        s += "};\nstatic const float s_pad%sDpad[3] = { %d.0f, %.1ff, %.1ff };   // side, leader y, leader end x\n\n" % (name, dpad[0], dpad[1], dpad[2])
        return s
    xb = dict(XBOX); 
    # circular ones keep their radius in w,h
    out = "// Generated by tools/coop_pad_art.py: button places on the controller pictures (700x470 units).\n"
    out += "// shape (1 = circle), centre, size, side (0 left, 1 right), label y, elbow x, anchor x, y, own callout line\n"
    out += "struct SPadBtn { unsigned int bit; int circ; float cx, cy, w, h; int side; float ly, ex, ax, ay; int line; };\n\n"
    out += block("Xbox", XBOX, XBOX_CALL, XBOX_DPAD)
    out += block("PS", PS, PS_CALL, PS_DPAD)
    out += block("Switch", SWITCH, SWITCH_CALL, SWITCH_DPAD)
    out += "static const float s_padXboxH = %d.0f, s_padPSH = %d.0f, s_padSwitchH = %d.0f;   // picture heights (width is 700)\n" % (XH, DSH, H)
    open(path, "w").write(out)

def main():
    prev = sys.argv[1] if len(sys.argv) > 1 else None
    tdir = "docs/coop/data/Textures/Coop"
    os.makedirs(tdir, exist_ok=True)
    pics = {}
    for name, fn in (("switch", lambda c: xbox_drawn(c, True)),):
        cv = Canvas(); fn(cv); img = cv.result(); pics[name] = img
        save_dds(img, os.path.join(tdir, "pad_%s.dds" % name), (TEX, TEX))
        if prev:
            os.makedirs(prev, exist_ok=True)
            bg = Image.new("RGBA", img.size, (28, 30, 28, 255)); bg.alpha_composite(img)
            bg.convert("RGB").save(os.path.join(prev, "pad_%s.png" % name))
    img = xbox_photo(); pics["xbox"] = img
    save_dds(img, os.path.join(tdir, "pad_xbox.dds"), (TEX, TEX))
    if prev:
        bg = Image.new("RGBA", img.size, (28, 30, 28, 255)); bg.alpha_composite(img)
        bg.convert("RGB").save(os.path.join(prev, "pad_xbox.png"))
    img = ps_photo(); pics["ps"] = img
    save_dds(img, os.path.join(tdir, "pad_ps.dds"), (TEX, TEX))
    if prev:
        bg = Image.new("RGBA", img.size, (28, 30, 28, 255)); bg.alpha_composite(img)
        bg.convert("RGB").save(os.path.join(prev, "pad_ps.png"))
    g = glow()
    g.save(os.path.join(tdir, "pad_glow.dds"), pixel_format="DXT5")
    emit_layout("ModSDK/CryGame/Coop/CoopPadLayout.inl")

if __name__ == "__main__":
    main()
