"""Read an edited cabinet wireframe (GLB or OBJ) back into CabAlign.ini.

    python tools/import_wireframe.py <file.glb|file.obj> [CabAlign.ini] [--write]

Without --write it only shows which values would change. With --write it updates the ini in place (comments,
line endings and all other keys are kept) after saving a backup next to it as CabAlign.ini.bak.

Start from a file written by tools/export_wireframe.py. Move and resize the named parts (Lockbar, FrontPanel,
StartButton, Plunger, FlipperLeft, FlipperRight, RailLeft, RailRight, Controller); new shapes are not possible,
because CabAlign builds the wireframe from the ini dimensions. Each part is measured by its bounding box, so:
- Lockbar: width (x) and depth (along its slope; it is tilted like the rails). Its front top edge is the reference point: if you move the whole lockbar,
  every other part is measured relative to its new place.
- FrontPanel: height (y), setback behind the lockbar (z); its top edge sets CabLockbarHeightCm.
- StartButton / Plunger: center -> right of the middle and below the lockbar top; size -> CabButtonCm.
- FlipperLeft / FlipperRight: center -> back and down (the two are averaged).
- RailLeft / RailRight: length and slope from the box, rail width from its x size (both are averaged).
- Controller: center -> CabControllerBackCm / CabControllerUpCm.
Parts that are missing in the file keep their ini values. Rotating a part has no meaning here and is ignored.

Blender: export glTF with "+Y Up" (the default). The -lines files consist of loose edges only; tick
Include > Data > Mesh > "Loose Edges" in the glTF exporter, or use OBJ. Tube files work either way.

Copyright (c) 2026 Dennis Panzner (denvis). MIT License, see LICENSE.
"""
import json
import math
import os
import re
import shutil
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from export_wireframe import read_dims  # noqa: E402

PARTS = ["Lockbar", "FrontPanel", "StartButton", "Plunger", "FlipperLeft", "FlipperRight", "RailLeft", "RailRight",
         "Controller"]


def part_of(name):
    """Map an object name to a part; tolerates Blender suffixes such as 'Lockbar.001' or 'Lockbar_mesh'."""
    n = re.sub(r"[^a-z]", "", name.lower())
    for p in sorted(PARTS, key=len, reverse=True):
        if n.startswith(p.lower()):
            return p
    return None


# ---------------------------------------------------------------------------------------------------------------
# readers: return {part: {"points": [(x, y, z), ...], "faces": bool}}

def mat_mul(a, b):
    """4x4 product of column-major matrices (glTF layout: m[col * 4 + row])."""
    return [sum(a[k * 4 + r] * b[c * 4 + k] for k in range(4)) for c in range(4) for r in range(4)]


def node_matrix(n):
    if "matrix" in n:
        return list(n["matrix"])
    t = n.get("translation", [0, 0, 0])
    x, y, z, w = n.get("rotation", [0, 0, 0, 1])
    s = n.get("scale", [1, 1, 1])
    r = [1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w),
         2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w),
         2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)]
    return [r[0] * s[0], r[1] * s[0], r[2] * s[0], 0, r[3] * s[1], r[4] * s[1], r[5] * s[1], 0,
            r[6] * s[2], r[7] * s[2], r[8] * s[2], 0, t[0], t[1], t[2], 1]


def apply(m, p):
    return (m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12],
            m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13],
            m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14])


def read_glb(path):
    data = open(path, "rb").read()
    if data[:4] != b"glTF":
        raise SystemExit(f"{path}: not a GLB file")
    off, js, binc = 12, None, b""
    while off < len(data):
        ln, typ = struct.unpack_from("<II", data, off)
        chunk = data[off + 8: off + 8 + ln]
        if typ == 0x4E4F534A:
            js = json.loads(chunk)
        elif typ == 0x004E4942:
            binc = chunk
        off += 8 + ln
    for ext in js.get("extensionsRequired", []):
        raise SystemExit(f"{path}: needs glTF extension {ext} (turn off compression/quantization when exporting)")

    def positions(ai):
        a = js["accessors"][ai]
        if a.get("componentType") != 5126 or a.get("type") != "VEC3":
            raise SystemExit(f"{path}: positions are not plain floats")
        v = js["bufferViews"][a["bufferView"]]
        stride = v.get("byteStride", 12)
        base = v.get("byteOffset", 0) + a.get("byteOffset", 0)
        return [struct.unpack_from("<3f", binc, base + i * stride) for i in range(a["count"])]

    out = {}

    def walk(ni, parent):
        n = js["nodes"][ni]
        m = mat_mul(parent, node_matrix(n))
        if "mesh" in n:
            mesh = js["meshes"][n["mesh"]]
            part = part_of(n.get("name", "")) or part_of(mesh.get("name", ""))
            if part:
                e = out.setdefault(part, {"points": [], "faces": False})
                for prim in mesh["primitives"]:
                    e["points"] += [apply(m, p) for p in positions(prim["attributes"]["POSITION"])]
                    e["faces"] |= prim.get("mode", 4) >= 4
        for c in n.get("children", []):
            walk(c, m)

    ident = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    scene = js["scenes"][js.get("scene", 0)]
    for ni in scene["nodes"]:
        walk(ni, ident)
    return out


def read_obj(path):
    verts, out, cur = [], {}, None
    for line in open(path, encoding="utf-8", errors="replace"):
        t = line.split()
        if not t:
            continue
        if t[0] == "v":
            verts.append(tuple(float(c) for c in t[1:4]))
        elif t[0] in ("o", "g") and len(t) > 1:
            cur = part_of(" ".join(t[1:]))
        elif t[0] in ("f", "l") and cur:
            e = out.setdefault(cur, {"idx": set(), "faces": False})
            for tok in t[1:]:
                i = int(tok.split("/")[0])
                e["idx"].add(i - 1 if i > 0 else len(verts) + i)
            e["faces"] |= t[0] == "f"
    return {p: {"points": [verts[i] for i in e["idx"]], "faces": e["faces"]} for p, e in out.items()}


# ---------------------------------------------------------------------------------------------------------------

def box(e, r):
    """Bounding box of a part, shrunk by the tube radius for tube files (their end caps add r on every side)."""
    pts = e["points"]
    lo = [min(p[i] for p in pts) for i in range(3)]
    hi = [max(p[i] for p in pts) for i in range(3)]
    if e["faces"]:
        lo = [v + r for v in lo]
        hi = [v - r for v in hi]
    return lo, hi, [(lo[i] + hi[i]) / 2 for i in range(3)], [hi[i] - lo[i] for i in range(3)]


def measure(parts, old):
    r = max(old["CabLineCm"], 0.05) / 200
    new, notes = {}, []
    cm = lambda m: round(m * 100, 1)  # noqa: E731
    B = {p: box(e, r) for p, e in parts.items() if e["points"]}

    if "Lockbar" in B:
        lo, hi, c, s = B["Lockbar"]
        # tilted like the rails: the front edge is the low one, unless the back half lies lower
        pts = parts["Lockbar"]["points"]
        front = [p[1] for p in pts if p[2] > c[2]]
        back = [p[1] for p in pts if p[2] <= c[2]]
        rises = not front or not back or sum(back) / len(back) >= sum(front) / len(front)
        o = (c[0], lo[1] if rises else hi[1], hi[2])  # middle of the front top edge
        new["CabWidthCm"], new["CabLockbarDepthCm"] = cm(s[0]), cm(math.hypot(s[1], s[2]))
        if math.dist(o, (0, 0, 0)) > 0.002:
            notes.append(f"Lockbar was moved by ({cm(o[0])}, {cm(o[1])}, {cm(o[2])}) cm; the other parts are measured "
                         "from its new place. To move the whole wireframe use Ctrl + keys in VR.")
    else:
        o = (0.0, 0.0, 0.0)
        notes.append("No Lockbar in the file: measuring from the origin.")

    if "FrontPanel" in B:
        lo, hi, c, s = B["FrontPanel"]
        new["CabFrontHeightCm"] = cm(s[1])
        new["CabLockbarHeightCm"] = cm(o[1] - hi[1])
        new["CabFrontSetbackCm"] = cm(o[2] - c[2])
    sizes = []
    for part, kr, kd in (("StartButton", "CabStartRightCm", "CabStartDownCm"),
                         ("Plunger", "CabPlungerRightCm", "CabPlungerDownCm")):
        if part in B:
            lo, hi, c, s = B[part]
            new[kr], new[kd] = cm(c[0] - o[0]), cm(o[1] - c[1])
            sizes += [s[0], s[1]]
    fl = [B[p] for p in ("FlipperLeft", "FlipperRight") if p in B]
    if fl:
        backs = [o[2] - b[2][2] for b in fl]
        downs = [o[1] - b[2][1] for b in fl]
        new["CabFlipperBackCm"], new["CabFlipperDownCm"] = cm(sum(backs) / len(fl)), cm(sum(downs) / len(fl))
        if len(fl) == 2 and (abs(backs[0] - backs[1]) > 0.005 or abs(downs[0] - downs[1]) > 0.005):
            notes.append("FlipperLeft and FlipperRight differ by more than 0.5 cm; CabAlign uses one value for both, "
                         "the average is taken.")
        sizes += [s for b in fl for s in (b[3][1], b[3][2])]
    if sizes:
        new["CabButtonCm"] = cm(sum(sizes) / len(sizes))
    rails = [B[p] for p in ("RailLeft", "RailRight") if p in B]
    if rails:
        lens = [math.hypot(b[3][1], b[3][2]) for b in rails]
        angs = [math.degrees(math.atan2(b[3][1], b[3][2])) for b in rails]
        new["CabRailLengthCm"] = cm(sum(lens) / len(rails))
        new["CabRailAngleDeg"] = round(sum(angs) / len(rails), 1)
        new["CabRailWidthCm"] = cm(sum(b[3][0] for b in rails) / len(rails))
        if len(rails) == 2 and (abs(lens[0] - lens[1]) > 0.005 or abs(angs[0] - angs[1]) > 0.5):
            notes.append("RailLeft and RailRight differ; CabAlign uses one value for both, the average is taken.")
    if "Controller" in B:
        c = B["Controller"][2]
        new["CabControllerBackCm"], new["CabControllerUpCm"] = cm(o[2] - c[2]), cm(c[1] - o[1])
        if abs(c[0] - o[0]) > 0.01:
            notes.append("Controller is not centered sideways; CabAlign assumes it sits in the middle.")
    missing = [p for p in PARTS if p not in B]
    if missing:
        notes.append("Not in the file (ini values kept): " + ", ".join(missing))
    return new, notes


def write_ini(path, changes):
    raw = open(path, "rb").read()
    nl = "\r\n" if b"\r\n" in raw else "\n"
    lines = raw.decode("utf-8-sig").replace("\r\n", "\n").split("\n")
    done = set()
    for i, l in enumerate(lines):
        k = l.split("=", 1)[0].strip()
        if not l.lstrip().startswith(";") and "=" in l and k in changes and k not in done:
            lines[i] = f"{k}={changes[k]:g}"
            done.add(k)
    rest = [k for k in changes if k not in done]
    if rest:  # keys missing in the ini: append them
        if lines and lines[-1] == "":
            lines.pop()
        lines += ["", "; set by tools/import_wireframe.py"] + [f"{k}={changes[k]:g}" for k in rest] + [""]
    shutil.copyfile(path, path + ".bak")
    open(path, "w", encoding="utf-8", newline="").write(nl.join(lines))


def main():
    args = [a for a in sys.argv[1:] if a != "--write"]
    write = "--write" in sys.argv[1:]
    if not args:
        raise SystemExit(__doc__)
    src = args[0]
    ini = args[1] if len(args) > 1 else os.path.join(ROOT, "CabAlign.ini")
    ext = os.path.splitext(src)[1].lower()
    parts = read_glb(src) if ext == ".glb" else read_obj(src) if ext == ".obj" else None
    if parts is None:
        raise SystemExit("Only .glb and .obj files are supported.")
    if not any(e["points"] for e in parts.values()):
        raise SystemExit("No known parts found. Object names must start with Lockbar, FrontPanel, StartButton, ... "
                         "(for a -lines GLB from Blender tick 'Loose Edges' when exporting).")
    old = read_dims(ini)
    new, notes = measure(parts, old)
    changes = {k: v for k, v in new.items() if abs(v - old[k]) >= 0.05}
    print(f"{src}: found {', '.join(p for p in PARTS if p in parts)}")
    for n in notes:
        print("note:", n)
    if not changes:
        print("No changes: the file matches", ini)
        return
    print(f"\n{'key':<22}{'ini':>8}{'file':>8}")
    for k, v in changes.items():
        print(f"{k:<22}{old[k]:>8g}{v:>8g}")
    if write:
        write_ini(ini, changes)
        print(f"\nWritten to {ini} (backup: {ini}.bak). Takes effect on the next VPX start.")
    else:
        print("\nDry run. Add --write to update", ini)


if __name__ == "__main__":
    main()
