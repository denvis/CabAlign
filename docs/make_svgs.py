"""Generates the README illustrations in docs/ (geometry as in src/cabinet.h, dimensions from CabAlign.ini)."""
import math, sys, os

OUT = sys.argv[1]
os.makedirs(OUT, exist_ok=True)

# dimensions (cm), as in the shipped CabAlign.ini
W, DEPTH, LH, FH, SB = 56.8, 7, 3, 25, 1
RAIL_LEN, RAIL_ANG, RAIL_W = 30, 15.5, 2
FLIP_BACK, FLIP_DOWN = 12, 8
START_R, START_D, PLUNG_R, PLUNG_D, BTN = -22, 10, 22, 10, 4
CTRL_BACK, CTRL_UP = 10, 4

YEL, BLUE, GREY, GREEN, RED, INK, MUTED, CTRL = "#e0a800", "#2f7fd8", "#8a8f98", "#1f9d55", "#d64545", "#1f2328", "#59636e", "#6b4fbb"
FONT = 'font-family="Segoe UI, Helvetica, Arial, sans-serif"'


def svg(w, h, body, title):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}" role="img" aria-label="{title}">\n'
            f'<title>{title}</title>\n<rect width="{w}" height="{h}" rx="12" fill="#ffffff"/>\n{body}</svg>\n')


def text(x, y, s, size=14, color=INK, anchor="start", weight="normal"):
    return f'<text x="{x:.1f}" y="{y:.1f}" {FONT} font-size="{size}" fill="{color}" text-anchor="{anchor}" font-weight="{weight}">{s}</text>\n'


def line(a, b, color, w=3, dash=None, cap="round"):
    d = f' stroke-dasharray="{dash}"' if dash else ""
    return f'<line x1="{a[0]:.1f}" y1="{a[1]:.1f}" x2="{b[0]:.1f}" y2="{b[1]:.1f}" stroke="{color}" stroke-width="{w}" stroke-linecap="{cap}"{d}/>\n'


def poly(pts, color, w=3, fill="none", dash=None, close=True):
    d = f' stroke-dasharray="{dash}"' if dash else ""
    tag = "polygon" if close else "polyline"
    p = " ".join(f"{x:.1f},{y:.1f}" for x, y in pts)
    return f'<{tag} points="{p}" fill="{fill}" stroke="{color}" stroke-width="{w}" stroke-linejoin="round"{d}/>\n'


# ---------------------------------------------------------------------------------------------------------------------
# 1. Wireframe in an oblique view from the player's side (x right, y up, z towards the player; origin = reference point)

S, CX, CY = 8.5, 620, 330


def P(x, y, z):
    back = -z  # towards the backbox
    return (CX + S * (x + 0.40 * back), CY - S * (y + 0.22 * back))


def circle3(center, r, axis_a, axis_b, color, w=2.5):
    pts = []
    for i in range(40):
        t = 2 * math.pi * i / 40
        p = [center[k] + r * (math.cos(t) * axis_a[k] + math.sin(t) * axis_b[k]) for k in range(3)]
        pts.append(P(*p))
    return poly(pts, color, w)


hw = W / 2
b = ""
# faint cabinet body for orientation
for x in (-hw, hw):
    b += line(P(x, -LH, 0), P(x, -LH - FH - 8, 0), "#c9ced6", 2, "6 6")
    b += line(P(x, 0, -DEPTH), P(x, 0, -95), "#c9ced6", 2, "6 6")
b += line(P(-hw, -LH - FH - 8, 0), P(hw, -LH - FH - 8, 0), "#c9ced6", 2, "6 6")

# front panel (grey)
b += poly([P(-hw, -LH, -SB), P(hw, -LH, -SB), P(hw, -LH - FH, -SB), P(-hw, -LH - FH, -SB)], GREY)
# side rails (blue), two lines each
ra = math.radians(RAIL_ANG)
for side in (-1, 1):
    for x in (side * hw, side * (hw - RAIL_W)):
        b += line(P(x, 0, -DEPTH), P(x, RAIL_LEN * math.sin(ra), -DEPTH - RAIL_LEN * math.cos(ra)), BLUE, 3)
# lockbar (yellow) with middle mark
b += poly([P(-hw, 0, 0), P(hw, 0, 0), P(hw, 0, -DEPTH), P(-hw, 0, -DEPTH)], YEL, 4)
b += line(P(0, 0, 0), P(0, 0, -DEPTH), YEL, 3)
b += line(P(-hw, 0, 0), P(-hw, -LH, 0), YEL, 2, "4 4")
b += line(P(hw, 0, 0), P(hw, -LH, 0), YEL, 2, "4 4")
# buttons (green): start + plunger on the front, flippers on the sides
r = BTN / 2
for (bx, by) in ((START_R, -START_D), (PLUNG_R, -PLUNG_D)):
    b += circle3((bx, by, -SB), r, (1, 0, 0), (0, 1, 0), GREEN)
for x in (-hw, hw):
    b += circle3((x, -FLIP_DOWN, -FLIP_BACK), r, (0, 0, 1), (0, 1, 0), GREEN)
# controller (purple) above the lockbar
c = (0, CTRL_UP, -CTRL_BACK)
cx, cy = P(*c)
b += f'<ellipse cx="{cx:.1f}" cy="{cy:.1f}" rx="30" ry="14" fill="#efeafc" stroke="{CTRL}" stroke-width="3"/>\n'
b += f'<ellipse cx="{cx - 4:.1f}" cy="{cy - 4:.1f}" rx="16" ry="6" fill="none" stroke="{CTRL}" stroke-width="2"/>\n'
b += line(P(0, 0, -CTRL_BACK), (cx, cy), CTRL, 2, "3 4")
# reference point
rx, ry = P(0, 0, 0)
b += f'<circle cx="{rx:.1f}" cy="{ry:.1f}" r="7" fill="{RED}" stroke="#ffffff" stroke-width="2"/>\n'

# labels
b += text(30, 42, "Cabinet wireframe (F7)", 22, INK, weight="bold")
b += text(30, 66, "Drawn by CabAlign on top of your real cabinet. Dimensions from CabAlign.ini.", 14, MUTED)


def label(pt, tx, ty, lines, color, anchor="start"):
    out = line(pt, (tx, ty - 5), color, 1.5)
    for i, s in enumerate(lines):
        out += text(tx + (4 if anchor == "start" else -4), ty + i * 17, s, 14 if i == 0 else 12.5, color if i == 0 else MUTED, anchor,
                    "bold" if i == 0 else "normal")
    return out


b += label(P(-hw + 6, 0, -DEPTH / 2), 330, 200, ["Lockbar (yellow)", "CabWidthCm, CabLockbarDepthCm"], "#a37a00", "end")
b += label((rx, ry), 330, 290, ["Reference point", "middle of the lockbar's front top edge"], RED, "end")
b += label(P(START_R - r, -START_D, -SB), 330, 430, ["Start button", "CabStartRightCm, CabStartDownCm"], GREEN, "end")
b += label((cx + 28, cy - 6), 860, 110, ["Left controller (fixed)", "CabControllerBackCm, CabControllerUpCm"], CTRL)
b += label(P(-hw, RAIL_LEN * 0.6 * math.sin(ra), -DEPTH - RAIL_LEN * 0.6 * math.cos(ra)), 330, 105,
           ["Side rails (blue)", "CabRailLengthCm, CabRailAngleDeg,", "CabRailWidthCm"], BLUE, "end")
b += label(P(hw, -FLIP_DOWN, -FLIP_BACK), 940, 330, ["Flipper buttons (sides)", "CabFlipperBackCm,", "CabFlipperDownCm"], GREEN)
b += label(P(PLUNG_R + r, -PLUNG_D, -SB), 940, 440, ["Plunger", "CabPlungerRightCm,", "CabPlungerDownCm"], GREEN)
b += label(P(hw, -LH - FH * 0.8, -SB), 940, 540, ["Front panel (grey)", "CabFrontHeightCm,", "CabFrontSetbackCm"], "#5b6068")
b += text(30, 650, "Passthrough windows (CabWindowCm) sit around each button and on the lockbar, so the real parts show through.", 13, MUTED)
open(os.path.join(OUT, "wireframe.svg"), "w", encoding="utf-8").write(svg(1200, 680, b, "CabAlign cabinet wireframe"))

# ---------------------------------------------------------------------------------------------------------------------
# 2. Side view with all dimensions (player on the left, backbox on the right), numbered callouts + legend

S2, OX, OY = 14.0, 200, 250


def Q(back, y):  # back = cm behind the lockbar's front edge, y = cm above its top
    return (OX + S2 * back, OY - S2 * y)


def callout(pt, n, color):
    return (f'<circle cx="{pt[0]:.1f}" cy="{pt[1]:.1f}" r="12" fill="#ffffff" stroke="{color}" stroke-width="2.5"/>\n'
            + text(pt[0], pt[1] + 5, str(n), 13, color, "middle", "bold"))


def dim(p1, p2, color):
    o = line(p1, p2, color, 1.6, cap="butt")
    dx, dy = p2[0] - p1[0], p2[1] - p1[1]
    L = math.hypot(dx, dy)
    nx, ny = -dy / L * 6, dx / L * 6
    for p in (p1, p2):
        o += line((p[0] - nx, p[1] - ny), (p[0] + nx, p[1] + ny), color, 1.6)
    return o


b = text(30, 42, "Side view: what the dimensions in CabAlign.ini mean", 22, INK, weight="bold")
b += text(30, 66, "All values in cm, measured from the reference point (red). Numbers refer to the list on the right.", 14, MUTED)
ra = math.radians(RAIL_ANG)
rail_end = (DEPTH + RAIL_LEN * math.cos(ra), RAIL_LEN * math.sin(ra))
# parts
b += poly([Q(0, 0), Q(DEPTH, 0), Q(DEPTH, -LH), Q(0, -LH)], YEL, 4, "#fff6d6")
b += line(Q(SB, -LH), Q(SB, -LH - FH), GREY, 4)
b += line(Q(DEPTH, 0), Q(*rail_end), BLUE, 4)
fx, fy = Q(FLIP_BACK, -FLIP_DOWN)
b += f'<circle cx="{fx:.1f}" cy="{fy:.1f}" r="{S2 * BTN / 2:.1f}" fill="#e3f5ea" stroke="{GREEN}" stroke-width="3"/>\n'
sx, sy = Q(SB, -START_D)
b += f'<rect x="{sx - S2 * 1.0:.1f}" y="{sy - S2 * BTN / 2:.1f}" width="{S2 * 1.0:.1f}" height="{S2 * BTN:.1f}" rx="4" fill="#e3f5ea" stroke="{GREEN}" stroke-width="3"/>\n'
kx, ky = Q(CTRL_BACK, CTRL_UP)
b += f'<ellipse cx="{kx:.1f}" cy="{ky:.1f}" rx="{S2 * 2.4:.1f}" ry="{S2 * 1.1:.1f}" fill="#efeafc" stroke="{CTRL}" stroke-width="3"/>\n'
b += f'<circle cx="{kx:.1f}" cy="{ky:.1f}" r="4" fill="{CTRL}"/>\n'
b += f'<circle cx="{OX}" cy="{OY}" r="7" fill="{RED}" stroke="#ffffff" stroke-width="2"/>\n'
b += f'<path d="M 40 160 q 25 -18 50 0 q -25 18 -50 0 z" fill="none" stroke="{INK}" stroke-width="2.5"/><circle cx="65" cy="160" r="6" fill="{INK}"/>\n'
b += text(65, 195, "player", 13, MUTED, "middle")
b += text(Q(*rail_end)[0] - 10, Q(*rail_end)[1] - 12, "to the backbox", 13, MUTED, "end")
b += text(Q(SB, -LH - FH)[0] + 10, Q(SB, -LH - FH)[1] - 4, "front panel", 13, MUTED)
b += text(kx, ky - S2 * 1.1 - 8, "controller", 13, CTRL, "middle")

AMB = "#a37a00"
items = []  # (number, color, key, description)


def add(n, color, key, desc):
    items.append((n, color, key, desc))


# 1 lockbar depth (above the lockbar)
b += dim(Q(0, 1.4), Q(DEPTH, 1.4), AMB); b += callout(Q(DEPTH / 2, 2.6), 1, AMB)
add(1, AMB, "CabLockbarDepthCm", "lockbar, front edge to back edge")
# 2 lockbar height
b += dim(Q(-1.5, 0), Q(-1.5, -LH), AMB); b += callout(Q(-3.2, -LH / 2), 2, AMB)
add(2, AMB, "CabLockbarHeightCm", "height of the lockbar's front face")
# 3 front panel height
b += dim(Q(-1.5, -LH), Q(-1.5, -LH - FH), "#5b6068"); b += callout(Q(-3.2, -LH - FH / 2), 3, "#5b6068")
add(3, "#5b6068", "CabFrontHeightCm", "front panel below the lockbar")
# 4 front setback
b += dim(Q(0, -LH - FH - 1.5), Q(SB, -LH - FH - 1.5), "#5b6068"); b += callout(Q(SB + 1.6, -LH - FH - 1.5), 4, "#5b6068")
b += line(Q(0, -LH), Q(0, -LH - FH - 2.2), "#5b6068", 1, "3 3")
add(4, "#5b6068", "CabFrontSetbackCm", "front panel behind the lockbar's front edge")
# 5 controller back
b += dim(Q(0, CTRL_UP + 3), Q(CTRL_BACK, CTRL_UP + 3), CTRL); b += callout(Q(CTRL_BACK / 2, CTRL_UP + 4.3), 5, CTRL)
b += line(Q(0, 0), Q(0, CTRL_UP + 3.5), CTRL, 1, "3 3"); b += line(Q(CTRL_BACK, CTRL_UP), Q(CTRL_BACK, CTRL_UP + 3.5), CTRL, 1, "3 3")
add(5, CTRL, "CabControllerBackCm", "controller behind the lockbar's front edge")
# 6 controller up (left of the controller, between lockbar end and controller)
b += line(Q(CTRL_BACK, CTRL_UP), Q(CTRL_BACK + 4.4, CTRL_UP), CTRL, 1, "3 3")
b += line(Q(DEPTH, 0), Q(CTRL_BACK + 4.4, 0), CTRL, 1, "3 3")
b += dim(Q(CTRL_BACK + 3.8, 0), Q(CTRL_BACK + 3.8, CTRL_UP), CTRL); b += callout(Q(CTRL_BACK + 5.4, CTRL_UP + 1.0), 6, CTRL)
add(6, CTRL, "CabControllerUpCm", "controller above the lockbar's top")
# 7 rail angle
ax, ay = Q(DEPTH, 0)
b += line((ax, ay), (ax + 230, ay), BLUE, 1.5, "4 4")
R = 200
b += f'<path d="M {ax + R:.1f} {ay:.1f} A {R} {R} 0 0 0 {ax + R * math.cos(ra):.1f} {ay - R * math.sin(ra):.1f}" fill="none" stroke="{BLUE}" stroke-width="1.6"/>\n'
b += callout((ax + R + 22, ay - 24), 7, BLUE)
add(7, BLUE, "CabRailAngleDeg", "slope of the side rails (degrees)")
# 8 rail length (offset above the rail)
off = 2.2
p1 = Q(DEPTH - off * math.sin(ra), off * math.cos(ra)); p2 = Q(rail_end[0] - off * math.sin(ra), rail_end[1] + off * math.cos(ra))
b += dim(p1, p2, BLUE); b += callout(((p1[0] + p2[0]) / 2 + 60, (p1[1] + p2[1]) / 2 - 26), 8, BLUE)
add(8, BLUE, "CabRailLengthCm", "side rails, measured along the rail")
# 9 flipper back
b += dim(Q(0, -FLIP_DOWN - 4), Q(FLIP_BACK, -FLIP_DOWN - 4), GREEN); b += callout(Q(FLIP_BACK / 2 + 2, -FLIP_DOWN - 5.4), 9, GREEN)
b += line(Q(FLIP_BACK, -FLIP_DOWN), Q(FLIP_BACK, -FLIP_DOWN - 4.6), GREEN, 1, "3 3")
add(9, GREEN, "CabFlipperBackCm", "flipper button center behind the front edge")
# 10 flipper down
b += line(Q(DEPTH, 0), Q(FLIP_BACK + 4.6, 0), GREEN, 1, "3 3"); b += line(Q(FLIP_BACK, -FLIP_DOWN), Q(FLIP_BACK + 4.6, -FLIP_DOWN), GREEN, 1, "3 3")
b += dim(Q(FLIP_BACK + 4, 0), Q(FLIP_BACK + 4, -FLIP_DOWN), GREEN); b += callout(Q(FLIP_BACK + 5.6, -FLIP_DOWN / 2), 10, GREEN)
add(10, GREEN, "CabFlipperDownCm", "flipper button center below the lockbar top")
# 11 start / plunger down
b += line(Q(0, -START_D), Q(-6.6, -START_D), GREEN, 1, "3 3")
b += line(Q(-1.5 - 0.6, 0), Q(-6.6, 0), GREEN, 1, "3 3")
b += dim(Q(-6, 0), Q(-6, -START_D), GREEN); b += callout(Q(-7.7, -START_D / 2), 11, GREEN)
add(11, GREEN, "CabStartDownCm, CabPlungerDownCm", "start button / plunger below the lockbar top")

# legend
LX, LY = 760, 130
b += text(LX, LY - 28, "Dimensions", 15, INK, "start", "bold")
for k, (n, color, key, desc) in enumerate(items):
    y = LY + k * 42
    b += callout((LX + 12, y), n, color)
    b += text(LX + 34, y - 2, key, 13.5, color, "start", "bold")
    b += text(LX + 34, y + 15, desc, 12.5, MUTED)
b += text(30, 710, "Seen from the side. Sideways positions: CabStartRightCm / CabPlungerRightCm from the middle (left = negative), CabWidthCm for the width.", 13, MUTED)
open(os.path.join(OUT, "side-view.svg"), "w", encoding="utf-8").write(svg(1200, 730, b, "CabAlign side view with dimensions"))

# ---------------------------------------------------------------------------------------------------------------------
# 3. Keys for the fine adjustment (check windows on)

b = text(30, 42, "Fine adjustment with the keyboard (F7 on)", 22, INK, weight="bold")
b += text(30, 66, "Ctrl + key moves the wireframe, Ctrl + Alt + key moves only the loaded table. Add Shift for 10× steps.", 14, MUTED)


def key(x, y, cap, desc, w=64, color=INK, fill="#f6f8fa", desc2=""):
    o = f'<rect x="{x}" y="{y}" width="{w}" height="52" rx="8" fill="{fill}" stroke="#afb8c1" stroke-width="2"/>\n'
    o += f'<rect x="{x}" y="{y + 44}" width="{w}" height="8" rx="4" fill="#d0d7de"/>\n'
    o += text(x + w / 2, y + 32, cap, 17, color, "middle", "bold")
    if desc:
        o += text(x + w / 2, y + 74, desc, 12, MUTED, "middle")
    if desc2:
        o += text(x + w / 2, y + 90, desc2, 12, MUTED, "middle")
    return o


# arrow cluster
ax0, ay0 = 70, 300
b += key(ax0 + 74, ay0, "↑", "away")
b += key(ax0, ay0 + 92, "←", "left")
b += key(ax0 + 74, ay0 + 92, "↓", "toward you")
b += key(ax0 + 148, ay0 + 92, "→", "right")
b += text(ax0 + 106, ay0 - 22, "Move sideways / forward-back", 14, INK, "middle", "bold")
# nav cluster
nx, ny = 340, 130
b += text(nx + 110, ny - 22, "Height, turn, width", 14, INK, "middle", "bold")
b += key(nx, ny, "Ins", "wider", 70)
b += key(nx + 78, ny, "Home", "turn left", 70)
b += key(nx + 156, ny, "PgUp", "up", 70)
b += key(nx, ny + 92, "Del", "narrower", 70)
b += key(nx + 78, ny + 92, "End", "turn right", 70)
b += key(nx + 156, ny + 92, "PgDn", "down", 70)
# letters
lx, ly = 640, 130
b += text(lx + 110, ly - 22, "Turn and tilt (letters)", 14, INK, "middle", "bold")
b += key(lx, ly, "U", "turn left")
b += key(lx + 76, ly, "I", "back down")
b += key(lx + 152, ly, "O", "turn right")
b += key(lx + 20, ly + 92, "J", "left down")
b += key(lx + 96, ly + 92, "K", "back up")
b += key(lx + 172, ly + 92, "L", "right down")
# modifiers
mx, my = 340, 360
b += text(mx, my - 14, "Modifiers", 14, INK, "start", "bold")
b += key(mx, my, "Ctrl", "wireframe", 90, "#0b5cad", "#ddf4ff")
b += key(mx + 100, my, "Alt", "+ Ctrl: table only", 90, "#8a4600", "#fff1e5")
b += key(mx + 200, my, "Shift", "10× steps", 100)
b += text(mx, my + 110, "1 step = 1 mm or 0.1°, with Shift 1 cm or 1°. Saved when you let go.", 13, MUTED)
b += text(mx, my + 130, "Table only (Ctrl+Alt): arrows, PgUp/PgDn, Home/End and U/O; saved per table.", 13, MUTED)
# function keys
fx0, fy0 = 700, 360
b += text(fx0, fy0 - 14, "Function keys", 14, INK, "start", "bold")
b += key(fx0, fy0, "F6", "menu", 64, desc2="place")
b += key(fx0 + 80, fy0, "F7", "windows", 64, desc2="hold: reset")
b += key(fx0 + 160, fy0, "F8", "align", 64)
b += key(fx0 + 240, fy0, "F9", "hold:", 64, desc2="save")
open(os.path.join(OUT, "keys.svg"), "w", encoding="utf-8").write(svg(1040, 520, b, "CabAlign keys for fine adjustment"))
print("ok")
