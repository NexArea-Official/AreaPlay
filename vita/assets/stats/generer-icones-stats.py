# Area Play - icones des stats et des trophees (traces 24 x 24 de la maquette validee) -> assets/stats/<nom>.png
# Blanc sur transparent, 64 x 64 (la couleur vient du programme). Usage : python generer-icones-stats.py
import math, os, re
from PIL import Image, ImageDraw

def circ(cx, cy, r): return f"M{cx - r},{cy}a{r},{r} 0 1,0 {2 * r},0a{r},{r} 0 1,0 {-2 * r},0"

# nom : [(trace, plein)]
ICONS = [
    ("horloge", [(circ(12, 12, 9), 0), ("M12 7v5l3 2", 0)]),
    ("manette", [("M7 7h10a5 5 0 0 1 0 11H7a5 5 0 0 1 0-11z", 0), ("M7 10.5v4M5 12.5h4", 0), (circ(16, 11.5, 1), 1), (circ(18, 13.5, 1), 1)]),
    ("flamme", [("M12 2c1 4 6 6 6 12a6 6 0 0 1-12 0c0-3 2-5 3-6 0 2 1 3 2 3 0-4-1-6 1-9z", 1)]),
    ("trophee", [("M7 3h10v3h3v2a4 4 0 0 1-4 4 5 5 0 0 1-3 3v2h3v3H8v-3h3v-2a5 5 0 0 1-3-3 4 4 0 0 1-4-4V6h3z", 1)]),
    ("jouer", [("M7 4l13 8-13 8z", 1)]),
    ("disque", [(circ(12, 12, 9), 0), (circ(12, 12, 2.5), 0)]),
    ("lever", [("M4 18h16M7 18a5 5 0 0 1 10 0M12 4v4M5 9l2 2M19 9l-2 2", 0)]),
    ("soleil", [(circ(12, 12, 4), 0), ("M12 2v2M12 20v2M2 12h2M20 12h2M5 5l1.5 1.5M17.5 17.5L19 19M5 19l1.5-1.5M17.5 6.5L19 5", 0)]),
    ("coucher", [("M3 18h18M7 18a5 5 0 0 1 10 0M12 3v6M9 6l3 3 3-3", 0)]),
    ("lune", [("M20 15A9 9 0 1 1 9 4a7 7 0 0 0 11 11z", 1)]),
    ("etoile", [("M12 2l3 7 7 .6-5.4 4.6L18.2 22 12 18l-6.2 4 1.6-7.8L2 9.6 9 9z", 1)]),
    ("calendrier", [("M5 5h14a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V7a2 2 0 0 1 2-2z", 0), ("M3 10h18M8 3v4M16 3v4", 0)]),
    ("pile", [("M6 9h12a2 2 0 0 1 2 2v7a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2v-7a2 2 0 0 1 2-2z", 0), ("M6 6h12M8 3h8", 0)]),
    ("medaille", [(circ(12, 15, 6), 0), ("M8 3l4 6 4-6", 0)]),
    ("cadeau", [("M5 9h14a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-8a2 2 0 0 1 2-2z", 0), ("M3 13h18M12 9v12", 0)]),
    ("fantome", [("M5 21V10a7 7 0 0 1 14 0v11l-2.5-2-2.3 2-2.2-2-2.2 2-2.3-2z", 0), (circ(9.5, 10, 1), 1), (circ(14.5, 10, 1), 1)]),
    ("coeur", [("M12 21s-8-5-8-11a4.5 4.5 0 0 1 8-3 4.5 4.5 0 0 1 8 3c0 6-8 11-8 11z", 1)]),
    ("eclair", [("M13 2L4 14h7l-1 8 9-12h-7z", 1)]),
    ("grille", [("M4 4h7v7H4zM13 4h7v7h-7zM4 13h7v7H4zM13 13h7v7h-7z", 0)]),
    ("hibou", [(circ(8.5, 11, 3), 0), (circ(15.5, 11, 3), 0), ("M5 6l3 2M19 6l-3 2M12 14v2M7 19c2 2 8 2 10 0", 0)]),
    ("canape", [("M4 11V8a2 2 0 0 1 2-2h12a2 2 0 0 1 2 2v3M3 11a2 2 0 0 1 2 2v3h14v-3a2 2 0 1 1 4 0v5H1v-5a2 2 0 0 1 2-2zM6 18v2M18 18v2", 0)]),
    ("sablier", [("M6 3h12M6 21h12M7 3c0 5 10 6 10 9s-10 4-10 9M17 3c0 5-10 6-10 9s10 4 10 9", 0)]),
]

def arc_pts(x0, y0, rx, ry, phi, fa, fs, x1, y1):
    if rx == 0 or ry == 0: return [(x1, y1)]
    p = math.radians(phi); c, s = math.cos(p), math.sin(p)
    dx, dy = (x0 - x1) / 2, (y0 - y1) / 2
    x_, y_ = c * dx + s * dy, -s * dx + c * dy
    rx, ry = abs(rx), abs(ry)
    lam = x_ * x_ / (rx * rx) + y_ * y_ / (ry * ry)
    if lam > 1: rx *= math.sqrt(lam); ry *= math.sqrt(lam)
    num = rx * rx * ry * ry - rx * rx * y_ * y_ - ry * ry * x_ * x_
    den = rx * rx * y_ * y_ + ry * ry * x_ * x_
    k = math.sqrt(max(0, num / den)) * (-1 if fa == fs else 1)
    cx_, cy_ = k * rx * y_ / ry, -k * ry * x_ / rx
    cx, cy = c * cx_ - s * cy_ + (x0 + x1) / 2, s * cx_ + c * cy_ + (y0 + y1) / 2
    def ang(ux, uy, vx, vy):
        a = math.atan2(ux * vy - uy * vx, ux * vx + uy * vy); return a
    t1 = ang(1, 0, (x_ - cx_) / rx, (y_ - cy_) / ry)
    dt = ang((x_ - cx_) / rx, (y_ - cy_) / ry, (-x_ - cx_) / rx, (-y_ - cy_) / ry)
    if not fs and dt > 0: dt -= 2 * math.pi
    elif fs and dt < 0: dt += 2 * math.pi
    n = max(4, int(abs(dt) * 12))
    out = []
    for i in range(1, n + 1):
        t = t1 + dt * i / n
        out.append((cx + rx * math.cos(t) * c - ry * math.sin(t) * s, cy + rx * math.cos(t) * s + ry * math.sin(t) * c))
    return out

def parse(d):
    toks = re.findall(r"[MmLlHhVvCcSsAaZz]|-?(?:\d+\.?\d*|\.\d+)", d)
    subs, cur = [], []
    x = y = sx = sy = 0; i = 0; cmd = None; lc = None
    def num():
        nonlocal i
        v = float(toks[i]); i += 1; return v
    while i < len(toks):
        if re.match(r"[A-Za-z]", toks[i]): cmd = toks[i]; i += 1
        rel = cmd.islower(); C = cmd.upper()
        if C == "Z":
            cur.append((sx, sy)); subs.append(cur); cur = []; x, y = sx, sy; continue
        if C == "M":
            nx, ny = num(), num()
            if rel: nx += x; ny += y
            if cur: subs.append(cur)
            cur = [(nx, ny)]; x, y = sx, sy = nx, ny; cmd = "l" if rel else "L"; continue
        if C == "L":
            nx, ny = num(), num()
            if rel: nx += x; ny += y
            x, y = nx, ny; cur.append((x, y))
        elif C == "H":
            nx = num(); x = nx + (x if rel else 0); cur.append((x, y))
        elif C == "V":
            ny = num(); y = ny + (y if rel else 0); cur.append((x, y))
        elif C in "CS":
            if C == "C":
                x1, y1 = num(), num()
                if rel: x1 += x; y1 += y
            else:
                x1, y1 = (2 * x - lc[0], 2 * y - lc[1]) if lc else (x, y)
            x2, y2, ex, ey = num(), num(), num(), num()
            if rel: x2 += x; y2 += y; ex += x; ey += y
            for k in range(1, 17):
                t = k / 16; u = 1 - t
                cur.append((u**3 * x + 3*u*u*t * x1 + 3*u*t*t * x2 + t**3 * ex, u**3 * y + 3*u*u*t * y1 + 3*u*t*t * y2 + t**3 * ey))
            lc = (x2, y2); x, y = ex, ey; continue
        elif C == "A":
            rx, ry, phi, fa, fs, ex, ey = num(), num(), num(), num(), num(), num(), num()
            if rel: ex += x; ey += y
            cur += arc_pts(x, y, rx, ry, phi, int(fa), int(fs), ex, ey); x, y = ex, ey
        lc = None
    if cur: subs.append(cur)
    return subs

S = 512; K = S / 24
def render(parts):
    im = Image.new("L", (S, S), 0); d = ImageDraw.Draw(im)
    w = 2.2 * K
    for path, fill in parts:
        for sub in parse(path):
            pts = [(px * K, py * K) for px, py in sub]
            if fill:
                if len(pts) > 2: d.polygon(pts, fill=255)
            else:
                d.line(pts, fill=255, width=int(round(w)))
                for px, py in pts: d.ellipse((px - w / 2, py - w / 2, px + w / 2, py + w / 2), fill=255)
    out = Image.new("RGBA", (S, S), (255, 255, 255, 0)); out.putalpha(im)
    return out.resize((64, 64), Image.LANCZOS)

here = os.path.dirname(os.path.abspath(__file__))
for name, parts in ICONS:
    render(parts).save(os.path.join(here, name + ".png"))
print(len(ICONS), "icones")
