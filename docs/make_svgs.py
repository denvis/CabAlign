"""Generates the README illustrations in docs/ in the CabAlign logo style (dark, chrome and cyan).

The wireframe and the side view are drawn from the real wireframe mesh: the same geometry the layer draws
(tools/export_wireframe.py mirrors src/cabinet.h), with the default dimensions of src/cabinet.h.

    python docs/make_svgs.py [output folder]      (default: docs)

Copyright (c) 2026 Dennis Panzner (denvis). MIT License, see LICENSE.
"""
import base64
import io
import math
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "tools"))
from export_wireframe import DIMS, build  # noqa: E402

OUT = sys.argv[1] if len(sys.argv) > 1 else HERE
os.makedirs(OUT, exist_ok=True)

D = dict(DIMS)  # generic defaults (cm / degrees), not anyone's own cabinet
MESH = build(D)

# ---- style --------------------------------------------------------------------------------------------------------
BG0, BG1 = "#0d1420", "#1b2636"
INK, MUTED, FAINT = "#e8edf3", "#93a4b8", "#3a4b63"
CYAN = "#33d6e8"
# part colors exactly as the headset draws them (CabUpload in src/cabalign.cpp), controller marker purple
COL = {"Lockbar": "#ffe128", "Rail": "#5ac8ff", "Body": "#bebebe", "Button": "#5aff6e", "Controller": "#a98bff"}
RED = "#ff5a5a"
FONT = 'font-family="Inter Tight, Segoe UI, Helvetica, Arial, sans-serif"'
FONT_FILE = os.path.join(HERE, "fonts", "InterTight[wght].ttf")  # SIL Open Font License, see docs/fonts/OFL.txt


def font_css(chars):
    """Inter Tight 400 and 700, cut down to the characters used, embedded so the SVG looks the same everywhere
    (GitHub shows SVGs as images, which cannot load fonts from outside). Needs fontTools; without it the SVG
    falls back to the system fonts."""
    try:
        from fontTools.ttLib import TTFont
        from fontTools.varLib import instancer
        from fontTools import subset
    except ImportError:
        print("fontTools missing (pip install fonttools brotli): SVGs use system fonts")
        return ""
    try:
        import brotli  # noqa: F401
        flavor, mime = "woff2", "font/woff2"
    except ImportError:
        flavor, mime = "woff", "font/woff"
    css = ""
    for weight in (400, 700):
        f = instancer.instantiateVariableFont(TTFont(FONT_FILE), {"wght": weight})
        opt = subset.Options()
        opt.flavor, opt.name_IDs, opt.layout_features = flavor, ["*"], ["kern", "liga", "calt"]
        sub = subset.Subsetter(opt)
        sub.populate(text="".join(sorted(set(chars))))
        sub.subset(f)
        buf = io.BytesIO()
        f.flavor = flavor
        f.save(buf)
        data = base64.b64encode(buf.getvalue()).decode()
        css += f'@font-face{{font-family:"Inter Tight";font-weight:{weight};src:url(data:{mime};base64,{data})}}\n'
    return f"<style>\n{css}</style>\n"

DEFS = f"""<defs>
<linearGradient id="bg" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{BG1}"/><stop offset="1" stop-color="{BG0}"/></linearGradient>
<linearGradient id="chrome" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#ffffff"/><stop offset="0.45" stop-color="#c9d2dc"/>
<stop offset="0.55" stop-color="#8d99a6"/><stop offset="1" stop-color="#e9eef3"/></linearGradient>
<linearGradient id="body" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#26344a"/><stop offset="1" stop-color="#151f2e"/></linearGradient>
<linearGradient id="key" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#2a384d"/><stop offset="1" stop-color="#1a2433"/></linearGradient>
<filter id="glow" x="-20%" y="-20%" width="140%" height="140%"><feGaussianBlur stdDeviation="2.6" result="b"/>
<feMerge><feMergeNode in="b"/><feMergeNode in="b"/><feMergeNode in="SourceGraphic"/></feMerge></filter>
</defs>
"""


def svg(w, h, body, title):
    style = font_css("".join(re.findall(r">([^<]*)</text>", body)) + " ")
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}" role="img" aria-label="{title}">\n'
            f'<title>{title}</title>\n{style}{DEFS}<rect width="{w}" height="{h}" rx="14" fill="url(#bg)"/>\n{body}</svg>\n')


def text(x, y, s, size=14, color=MUTED, anchor="start", weight="normal"):
    return f'<text x="{x:.1f}" y="{y:.1f}" {FONT} font-size="{size}" fill="{color}" text-anchor="{anchor}" font-weight="{weight}">{s}</text>\n'


def header(title, sub):
    return (text(32, 50, title, 32, "url(#chrome)", weight="bold")
            + f'<rect x="32" y="64" width="72" height="4" rx="2" fill="{CYAN}"/>\n'
            + text(32, 96, sub, 18, MUTED))


def line(a, b, color, w=3, dash=None, cap="round", op=1):
    d = f' stroke-dasharray="{dash}"' if dash else ""
    o = f' stroke-opacity="{op}"' if op != 1 else ""
    return f'<line x1="{a[0]:.1f}" y1="{a[1]:.1f}" x2="{b[0]:.1f}" y2="{b[1]:.1f}" stroke="{color}" stroke-width="{w}" stroke-linecap="{cap}"{d}{o}/>\n'


def poly(pts, stroke="none", w=1.5, fill="none", op=1):
    p = " ".join(f"{x:.1f},{y:.1f}" for x, y in pts)
    return f'<polygon points="{p}" fill="{fill}" fill-opacity="{op}" stroke="{stroke}" stroke-width="{w}" stroke-linejoin="round"/>\n'


def mesh(project, width=2.6, skip=()):
    """All segments of the wireframe mesh, glowing, in the headset colors."""
    o = '<g filter="url(#glow)">\n'
    for name, (color, segs) in MESH.items():
        if name in skip:
            continue
        for a, b in segs:
            o += line(project(a), project(b), COL[color], width)
    return o + "</g>\n"


def label(pt, tx, ty, lines, color, anchor="start"):
    o = line(pt, (tx, ty - 5), color, 1.2, op=0.7)
    o += f'<circle cx="{pt[0]:.1f}" cy="{pt[1]:.1f}" r="3" fill="{color}"/>\n'
    for i, s in enumerate(lines):
        o += text(tx + (6 if anchor == "start" else -6), ty + i * 22, s, 19 if i == 0 else 16,
                  color if i == 0 else MUTED, anchor, "bold" if i == 0 else "normal")
    return o


hw, depth, lh = D["CabWidthCm"] / 200, D["CabLockbarDepthCm"] / 100, D["CabLockbarHeightCm"] / 100
fh, sb, r = D["CabFrontHeightCm"] / 100, D["CabFrontSetbackCm"] / 100, D["CabButtonCm"] / 200
ra = math.radians(D["CabRailAngleDeg"])
by, bz = depth * math.sin(ra), -depth * math.cos(ra)  # back edge of the lockbar, tilted like the rails
rl = D["CabRailLengthCm"] / 100
ctrl = (0.0, D["CabControllerUpCm"] / 100, -D["CabControllerBackCm"] / 100)

# =====================================================================================================================
# 1. Wireframe in perspective, as seen from the player's front right, on a ghost of the real cabinet

EYE, TARGET, FOCAL, CX, CY = (0.80, 0.55, 1.20), (0.0, -0.10, -0.22), 1150, 615, 370


def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def norm(a):
    L = math.sqrt(dot(a, a))
    return (a[0] / L, a[1] / L, a[2] / L)


FWD = norm(sub(TARGET, EYE))
RIGHT = norm(cross(FWD, (0, 1, 0)))
UP = cross(RIGHT, FWD)


def P(p):
    d = sub(p, EYE)
    z = dot(d, FWD)
    return (CX + FOCAL * dot(d, RIGHT) / z, CY - FOCAL * dot(d, UP) / z)


b = header("Cabinet wireframe (F7)", "What CabAlign draws over your real cabinet. Each part is set by entries in CabAlign.ini.")
# ghost of the real cabinet (dark, like the logo): playfield, right side, front
L_BACK, BOTTOM = 0.70, -(lh + fh + 0.06)
top_back = math.tan(ra) * L_BACK
b += poly([P((-hw, by, bz)), P((hw, by, bz)), P((hw, top_back, -L_BACK)), P((-hw, top_back, -L_BACK))], FAINT, 1.2, "#121b28")
b += poly([P((hw, 0, 0)), P((hw, by, bz)), P((hw, top_back, -L_BACK)), P((hw, BOTTOM, -L_BACK)), P((hw, BOTTOM, 0))], FAINT, 1.2, "url(#body)")
b += poly([P((-hw, 0, 0)), P((hw, 0, 0)), P((hw, BOTTOM, 0)), P((-hw, BOTTOM, 0))], FAINT, 1.2, "#1d2a3d")
b += poly([P((-hw, 0, 0)), P((hw, 0, 0)), P((hw, by, bz)), P((-hw, by, bz))], "none", 0, "#2b3a51")
b += mesh(P)
# reference point
rx, ry = P((0, 0, 0))
b += f'<circle cx="{rx:.1f}" cy="{ry:.1f}" r="7" fill="{RED}" stroke="#ffffff" stroke-width="2"/>\n'
b += line(P((0, 0, -0.04)), P(ctrl), COL["Controller"], 1.5, "3 4", op=0.8)

# labels: left column (anchor end) and right column
LXL, LXR = 300, 930
b += label(P((-hw * 0.95, by + rl * 0.6 * math.sin(ra), bz - rl * 0.6 * math.cos(ra))), LXL, 150,
           ["Side rails", "CabRailLengthCm,", "CabRailAngleDeg,", "CabRailWidthCm"], COL["Rail"], "end")
b += label(P((-hw * 0.6, by / 2, bz / 2)), LXL, 290, ["Lockbar", "CabWidthCm,", "CabLockbarDepthCm"], COL["Lockbar"], "end")
b += label((rx, ry), LXL, 380, ["Reference point", "middle of the lockbar's", "front top edge"], RED, "end")
b += label(P((D["CabStartRightCm"] / 100 - r, -D["CabStartDownCm"] / 100, -sb)), LXL, 500,
           ["Start button", "CabStartRightCm, CabStartDownCm"], COL["Button"], "end")
b += label(P((ctrl[0] + 0.035, ctrl[1], ctrl[2])), LXR, 160, ["Left controller (fixed)", "CabControllerBackCm,", "CabControllerUpCm"], COL["Controller"])
b += label(P((hw, -D["CabFlipperDownCm"] / 100 + r, -D["CabFlipperBackCm"] / 100)), LXR, 290,
           ["Flipper buttons (sides)", "CabFlipperBackCm,", "CabFlipperDownCm"], COL["Button"])
b += label(P((D["CabPlungerRightCm"] / 100 + r, -D["CabPlungerDownCm"] / 100, -sb)), LXR, 410,
           ["Plunger", "CabPlungerRightCm,", "CabPlungerDownCm"], COL["Button"])
b += label(P((hw, -lh - fh * 0.75, -sb)), LXR, 530, ["Front panel", "CabFrontHeightCm,", "CabFrontSetbackCm"], COL["Body"])
b += text(32, 668, "Passthrough windows (CabWindowCm) sit around each button and on the lockbar, so the real parts show through.", 17, MUTED)
open(os.path.join(OUT, "wireframe.svg"), "w", encoding="utf-8").write(svg(1200, 700, b, "CabAlign cabinet wireframe"))

# =====================================================================================================================
# 2. Side view with all dimensions: the mesh seen from the right, numbered callouts + legend

S2, OX, OY = 14.0, 220, 270


def Q(back, y):  # back = cm behind the lockbar's front edge, y = cm above its top
    return (OX + S2 * back, OY - S2 * y)


def QM(p):  # mesh point (meters, z toward the player) -> side view
    return Q(-p[2] * 100, p[1] * 100)


def callout(pt, n, color):
    return (f'<circle cx="{pt[0]:.1f}" cy="{pt[1]:.1f}" r="14" fill="{BG0}" stroke="{color}" stroke-width="2"/>\n'
            + text(pt[0], pt[1] + 5.5, str(n), 15, color, "middle", "bold"))


def dim(p1, p2, color):
    o = line(p1, p2, color, 1.4, cap="butt", op=0.9)
    dx, dy = p2[0] - p1[0], p2[1] - p1[1]
    L = math.hypot(dx, dy)
    nx, ny = -dy / L * 6, dx / L * 6
    for p in (p1, p2):
        o += line((p[0] - nx, p[1] - ny), (p[0] + nx, p[1] + ny), color, 1.4)
    return o


DEPTH, LH, FH, SB = D["CabLockbarDepthCm"], D["CabLockbarHeightCm"], D["CabFrontHeightCm"], D["CabFrontSetbackCm"]
RL = D["CabRailLengthCm"]
FB, FD, SD = D["CabFlipperBackCm"], D["CabFlipperDownCm"], D["CabStartDownCm"]
CB, CU = D["CabControllerBackCm"], D["CabControllerUpCm"]
bar_end = (DEPTH * math.cos(ra), DEPTH * math.sin(ra))  # the lockbar's back edge
rail_end = (bar_end[0] + RL * math.cos(ra), bar_end[1] + RL * math.sin(ra))


def above(p, off):  # off cm above the sloped plane of lockbar and rails
    return Q(p[0] - off * math.sin(ra), p[1] + off * math.cos(ra))


b = header("Side view: what the dimensions mean", "All values in cm, measured from the reference point (red). Numbers refer to the list on the right.")
# ghost cabinet side and lockbar body
b += poly([Q(0, 0), Q(*rail_end), Q(rail_end[0], -LH - FH - 4), Q(SB, -LH - FH - 4), Q(SB, -LH), Q(0, -LH)],
          FAINT, 1.2, "url(#body)")
b += poly([Q(0, 0), Q(*bar_end), Q(bar_end[0], bar_end[1] - LH), Q(0, -LH)], "none", 0, "#3b3410")
b += mesh(QM, 3)
b += f'<circle cx="{OX}" cy="{OY}" r="7" fill="{RED}" stroke="#ffffff" stroke-width="2"/>\n'
# player and labels
b += f'<path d="M 46 170 q 25 -18 50 0 q -25 18 -50 0 z" fill="none" stroke="{INK}" stroke-width="2.2"/><circle cx="71" cy="170" r="6" fill="{CYAN}"/>\n'
b += text(71, 208, "player", 16, MUTED, "middle")
b += text(Q(*rail_end)[0] - 6, Q(*rail_end)[1] + 56, "to the backbox", 16, MUTED, "end")
b += text(Q(SB, -LH - FH)[0] + 12, Q(SB, -LH - FH)[1] - 4, "front panel", 16, MUTED)

AMB, GRY, VIO, BLU, GRN = COL["Lockbar"], COL["Body"], COL["Controller"], COL["Rail"], COL["Button"]
items = []


def add(n, color, key, desc):
    items.append((n, color, key, desc))


b += dim(above((0, 0), 1.2), above(bar_end, 1.2), AMB) + callout(above((bar_end[0] / 2, bar_end[1] / 2), 2.5), 1, AMB)
add(1, AMB, "CabLockbarDepthCm", "lockbar, front edge to back edge along the slope")
b += dim(Q(-1.5, 0), Q(-1.5, -LH), AMB) + callout(Q(-3.3, -LH / 2), 2, AMB)
add(2, AMB, "CabLockbarHeightCm", "height of the lockbar's front face")
b += dim(Q(-1.5, -LH), Q(-1.5, -LH - FH), GRY) + callout(Q(-3.3, -LH - FH / 2), 3, GRY)
add(3, GRY, "CabFrontHeightCm", "front panel below the lockbar")
b += dim(Q(0, -LH - FH - 1.5), Q(SB, -LH - FH - 1.5), GRY) + callout(Q(SB + 1.8, -LH - FH - 1.5), 4, GRY)
b += line(Q(0, -LH), Q(0, -LH - FH - 2.2), GRY, 1, "3 3", op=0.7)
add(4, GRY, "CabFrontSetbackCm", "front panel behind the lockbar's front edge")
b += dim(Q(0, CU + 3), Q(CB, CU + 3), VIO) + callout(Q(CB / 2, CU + 4.4), 5, VIO)
b += line(Q(0, 0), Q(0, CU + 3.5), VIO, 1, "3 3", op=0.7) + line(Q(CB, CU), Q(CB, CU + 3.5), VIO, 1, "3 3", op=0.7)
add(5, VIO, "CabControllerBackCm", "controller behind the lockbar's front edge")
b += line(Q(CB + 3.5, CU), Q(CB + 4.4, CU), VIO, 1, "3 3", op=0.7) + line(Q(0, 0), Q(CB + 4.4, 0), VIO, 1, "3 3", op=0.7)
b += dim(Q(CB + 3.8, 0), Q(CB + 3.8, CU), VIO) + callout(Q(CB + 5.5, CU + 1.0), 6, VIO)
add(6, VIO, "CabControllerUpCm", "controller above the lockbar's top")
ax, ay = Q(0, 0)
b += line((ax, ay), (ax + 330, ay), BLU, 1.3, "4 4", op=0.7)
R = 300
b += f'<path d="M {ax + R:.1f} {ay:.1f} A {R} {R} 0 0 0 {ax + R * math.cos(ra):.1f} {ay - R * math.sin(ra):.1f}" fill="none" stroke="{BLU}" stroke-width="1.4"/>\n'
b += callout((ax + R + 22, ay - 24), 7, BLU)
add(7, BLU, "CabRailAngleDeg", "slope of lockbar and side rails (degrees)")
off = 2.2
p1, p2 = above(bar_end, off), above(rail_end, off)
b += dim(p1, p2, BLU) + callout(((p1[0] + p2[0]) / 2 + 60, (p1[1] + p2[1]) / 2 - 26), 8, BLU)
add(8, BLU, "CabRailLengthCm", "side rails, measured along the rail")
b += dim(Q(0, -FD - 4), Q(FB, -FD - 4), GRN) + callout(Q(FB / 2 + 2, -FD - 5.5), 9, GRN)
b += line(Q(FB, -FD), Q(FB, -FD - 4.6), GRN, 1, "3 3", op=0.7)
add(9, GRN, "CabFlipperBackCm", "flipper button center behind the front edge")
b += line(Q(0, 0), Q(FB + 4.6, 0), GRN, 1, "3 3", op=0.7) + line(Q(FB, -FD), Q(FB + 4.6, -FD), GRN, 1, "3 3", op=0.7)
b += dim(Q(FB + 4, 0), Q(FB + 4, -FD), GRN) + callout(Q(FB + 5.7, -FD / 2), 10, GRN)
add(10, GRN, "CabFlipperDownCm", "flipper button center below the lockbar top")
b += line(Q(0, -SD), Q(-6.6, -SD), GRN, 1, "3 3", op=0.7) + line(Q(-2.1, 0), Q(-6.6, 0), GRN, 1, "3 3", op=0.7)
b += dim(Q(-6, 0), Q(-6, -SD), GRN) + callout(Q(-7.8, -SD / 2), 11, GRN)
add(11, GRN, "CabStartDownCm, CabPlungerDownCm", "start button / plunger below the lockbar top")

LX, LY = 770, 172
b += f'<rect x="{LX - 20}" y="{LY - 56}" width="440" height="{len(items) * 50 + 62}" rx="12" fill="#0b111b" fill-opacity="0.55" stroke="{FAINT}"/>\n'
b += text(LX, LY - 26, "Dimensions", 19, INK, "start", "bold")
for k, (n, color, key, desc) in enumerate(items):
    y = LY + k * 50
    b += callout((LX + 14, y), n, color)
    b += text(LX + 38, y - 2, key, 17, color, "start", "bold")
    b += text(LX + 38, y + 18, desc, 15.5, MUTED)
b += text(32, 760, "Seen from the side. Sideways positions: CabStartRightCm / CabPlungerRightCm from the middle (left = negative),", 17, MUTED)
b += text(32, 784, "CabWidthCm for the width.", 17, MUTED)
open(os.path.join(OUT, "side-view.svg"), "w", encoding="utf-8").write(svg(1230, 810, b, "CabAlign side view with dimensions"))

# =====================================================================================================================
# 3. Keys for the fine adjustment (check windows on)

b = header("Fine adjustment with the keyboard (F7 on)", "Ctrl + key moves the wireframe, Ctrl + Alt + key moves only the loaded table. Add Shift for 10× steps.")


def key(x, y, cap, desc, w=64, color=INK, stroke="#41526b", desc2=""):
    o = f'<rect x="{x}" y="{y + 4}" width="{w}" height="52" rx="9" fill="#0a0f17"/>\n'
    o += f'<rect x="{x}" y="{y}" width="{w}" height="52" rx="9" fill="url(#key)" stroke="{stroke}" stroke-width="1.6"/>\n'
    o += f'<rect x="{x + 6}" y="{y + 4}" width="{w - 12}" height="2" rx="1" fill="#ffffff" fill-opacity="0.12"/>\n'
    o += text(x + w / 2, y + 34, cap, 20, color, "middle", "bold")
    if desc:
        o += text(x + w / 2, y + 78, desc, 15, MUTED, "middle")
    if desc2:
        o += text(x + w / 2, y + 96, desc2, 15, MUTED, "middle")
    return o


def group(x, y, s):
    return text(x, y, s, 18, INK, "middle", "bold")


ax0, ay0 = 60, 330
b += group(ax0 + 106, ay0 - 22, "Move sideways / forward-back")
b += key(ax0 + 74, ay0, "↑", "away")
b += key(ax0, ay0 + 94, "←", "left")
b += key(ax0 + 74, ay0 + 94, "↓", "toward you")
b += key(ax0 + 148, ay0 + 94, "→", "right")
nx, ny = 330, 160
b += group(nx + 113, ny - 22, "Height, turn, width")
b += key(nx, ny, "Ins", "wider", 70)
b += key(nx + 78, ny, "Home", "turn left", 70)
b += key(nx + 156, ny, "PgUp", "up", 70)
b += key(nx, ny + 94, "Del", "narrower", 70)
b += key(nx + 78, ny + 94, "End", "turn right", 70)
b += key(nx + 156, ny + 94, "PgDn", "down", 70)
lx, ly = 650, 160
b += group(lx + 126, ly - 22, "Turn and tilt (letters)")
b += key(lx, ly, "U", "turn left")
b += key(lx + 84, ly, "I", "back down")
b += key(lx + 168, ly, "O", "turn right")
b += key(lx + 20, ly + 94, "J", "left down")
b += key(lx + 104, ly + 94, "K", "back up")
b += key(lx + 188, ly + 94, "L", "right down")
mx, my = 330, 392
b += text(mx, my - 14, "Modifiers", 18, INK, "start", "bold")
b += key(mx, my, "Ctrl", "wireframe", 90, CYAN, CYAN)
b += key(mx + 110, my, "Alt", "+ Ctrl: table only", 90, "#ffb454", "#ffb454")
b += key(mx + 220, my, "Shift", "10× steps", 100)
b += text(32, my + 152, "1 step = 1 mm or 0.1°, with Shift 1 cm or 1°. Saved when you let go.", 17, MUTED)
b += text(32, my + 176, "Table only (Ctrl+Alt): arrows, PgUp/PgDn, Home/End and U/O; saved per table.", 17, MUTED)
fx0, fy0 = 700, 392
b += text(fx0, fy0 - 14, "Function keys", 18, INK, "start", "bold")
b += key(fx0, fy0, "F6", "menu", 64, desc2="position")
b += key(fx0 + 86, fy0, "F7", "windows", 64, CYAN, CYAN, desc2="hold: place")
b += key(fx0 + 172, fy0, "F8", "align", 64, CYAN, CYAN)
b += key(fx0 + 258, fy0, "F9", "hold:", 64, desc2="save")
open(os.path.join(OUT, "keys.svg"), "w", encoding="utf-8").write(svg(1060, 600, b, "CabAlign keys for fine adjustment"))
print("wrote", OUT)
