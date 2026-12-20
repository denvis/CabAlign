"""Export the CabAlign cabinet wireframe as 3D files (GLB and OBJ).

The geometry mirrors src/cabinet.h and uses the dimensions from CabAlign.ini, so the files match what the
layer draws in the headset. No third-party packages needed.

    python tools/export_wireframe.py [CabAlign.ini] [output folder]

Defaults: CabAlign.ini next to this repo's root, output to docs/3d.

Coordinates: meters, origin = middle of the lockbar's front top edge, x = right, y = up, z = toward the player.
That is glTF's own convention (y-up); Blender's glTF and OBJ importers convert it to z-up.

Written files, each with one named object per part (Lockbar, FrontPanel, RailLeft, ...):
- cabinet-wireframe-lines.glb / .obj   plain line segments (edges), best for editing
- cabinet-wireframe-tubes.glb / .obj   lines as thin tubes (CabLineCm thick), renderable for illustrations

Copyright (c) 2026 Dennis Panzner (denvis). MIT License, see LICENSE.
"""
import configparser
import json
import math
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# defaults of cab::Dim in src/cabinet.h (cm / degrees); ini key -> default
DIMS = {
    "CabWidthCm": 60.0, "CabLockbarDepthCm": 7.0, "CabLockbarHeightCm": 3.0, "CabFrontHeightCm": 25.0,
    "CabFrontSetbackCm": 1.0, "CabRailLengthCm": 30.0, "CabRailAngleDeg": 15.5, "CabRailWidthCm": 2.0,
    "CabFlipperBackCm": 12.0, "CabFlipperDownCm": 8.0, "CabStartRightCm": -22.0, "CabStartDownCm": 10.0,
    "CabPlungerRightCm": 22.0, "CabPlungerDownCm": 10.0, "CabButtonCm": 4.0, "CabLineCm": 0.3,
    "CabControllerBackCm": 10.0, "CabControllerUpCm": 4.0,
}

# colors as drawn in the headset (CabUpload in src/cabalign.cpp), plus the controller marker
COLORS = {
    "Lockbar": (255, 225, 40), "Rail": (90, 200, 255), "Body": (190, 190, 190), "Button": (90, 255, 110),
    "Controller": (150, 110, 230),
}


def read_dims(ini_path):
    cp = configparser.ConfigParser(inline_comment_prefixes=(";",), strict=False, interpolation=None)
    cp.optionxform = str
    d = dict(DIMS)
    if os.path.exists(ini_path):
        cp.read(ini_path, encoding="utf-8-sig")
        sec = cp["CabAlign"] if cp.has_section("CabAlign") else {}
        for k in d:
            if k in sec:
                try:
                    d[k] = float(sec[k])
                except ValueError:
                    pass
    if d["CabWidthCm"] <= 0:  # 0 = width saved with the wireframe; not known here, use the initial 60 cm
        d["CabWidthCm"] = 60.0
    return d


def build(d):
    """Returns {part name: (color, [(a, b), ...])} with points in meters, like cab::Build."""
    parts = {}
    hw, depth, lh = d["CabWidthCm"] / 200, d["CabLockbarDepthCm"] / 100, d["CabLockbarHeightCm"] / 100
    fh, sb, r = d["CabFrontHeightCm"] / 100, d["CabFrontSetbackCm"] / 100, d["CabButtonCm"] / 200

    def add(name, color, segs):
        parts.setdefault(name, (color, []))[1].extend(segs)

    def rect(a, b, c, e):
        return [(a, b), (b, c), (c, e), (e, a)]

    def button(c, side):
        def at(a, b):
            return (c[0], c[1] + b, c[2] + a) if side else (c[0] + a, c[1] + b, c[2])
        n, segs = 24, []
        for i in range(n):
            p, q = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
            segs.append((at(r * math.cos(p), r * math.sin(p)), at(r * math.cos(q), r * math.sin(q))))
        segs.append((at(-r / 2, 0), at(r / 2, 0)))
        segs.append((at(0, -r / 2), at(0, r / 2)))
        return segs

    # lockbar and rails lie in one plane through the front top edge, rising toward the back
    ra = math.radians(d["CabRailAngleDeg"])
    by, bz = depth * math.sin(ra), -depth * math.cos(ra)  # the lockbar's back edge
    add("Lockbar", "Lockbar", rect((-hw, 0, 0), (hw, 0, 0), (hw, by, bz), (-hw, by, bz)))
    add("Lockbar", "Lockbar", [((0, 0, 0), (0, by, bz))])  # middle mark
    if d["CabFrontHeightCm"] > 0:
        add("FrontPanel", "Body", rect((-hw, -lh, -sb), (hw, -lh, -sb), (hw, -lh - fh, -sb), (-hw, -lh - fh, -sb)))
    if d["CabStartDownCm"] > 0:
        add("StartButton", "Button", button((d["CabStartRightCm"] / 100, -d["CabStartDownCm"] / 100, -sb), False))
    if d["CabPlungerDownCm"] > 0:
        add("Plunger", "Button", button((d["CabPlungerRightCm"] / 100, -d["CabPlungerDownCm"] / 100, -sb), False))
    if d["CabFlipperDownCm"] > 0:
        for name, x in (("FlipperLeft", -hw), ("FlipperRight", hw)):
            add(name, "Button", button((x, -d["CabFlipperDownCm"] / 100, -d["CabFlipperBackCm"] / 100), True))
    if d["CabRailLengthCm"] > 0:
        ln = d["CabRailLengthCm"] / 100
        rw = min(max(d["CabRailWidthCm"] / 100, 0), hw)
        for name, side in (("RailLeft", -1), ("RailRight", 1)):
            for x in (side * hw, side * (hw - rw)):
                add(name, "Rail", [((x, by, bz), (x, by + ln * math.sin(ra), bz - ln * math.cos(ra)))])
                if rw <= 0:
                    break
    # reference marker where the controller sits (CabControllerBackCm / UpCm): a ring with a cross, lying flat
    cz, cy, cr = -d["CabControllerBackCm"] / 100, d["CabControllerUpCm"] / 100, 0.035
    ring = []
    for i in range(24):
        p, q = 2 * math.pi * i / 24, 2 * math.pi * (i + 1) / 24
        ring.append(((cr * math.cos(p), cy, cz + cr * math.sin(p)), (cr * math.cos(q), cy, cz + cr * math.sin(q))))
    ring += [((-cr / 2, cy, cz), (cr / 2, cy, cz)), ((0, cy, cz - cr / 2), (0, cy, cz + cr / 2))]
    add("Controller", "Controller", ring)
    return parts


# ---------------------------------------------------------------------------------------------------------------
# geometry helpers

def merge_lines(segs):
    """Shared vertices for line segments: returns (positions, index pairs)."""
    pos, idx, lut = [], [], {}
    for a, b in segs:
        for p in (a, b):
            key = tuple(round(c, 6) for c in p)
            if key not in lut:
                lut[key] = len(pos)
                pos.append(key)
            idx.append(lut[key])
    return pos, idx


def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def add3(a, b): return (a[0] + b[0], a[1] + b[1], a[2] + b[2])
def mul(a, s): return (a[0] * s, a[1] * s, a[2] * s)
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def norm(a):
    L = math.sqrt(a[0] ** 2 + a[1] ** 2 + a[2] ** 2)
    return (a[0] / L, a[1] / L, a[2] / L) if L > 0 else (0.0, 0.0, 0.0)


def tubes(segs, radius, sides=8):
    """Triangle mesh: an open cylinder per segment plus a small sphere at each distinct end point (closed joints)."""
    pos, nrm, tri = [], [], []
    for a, b in segs:
        ax = norm(sub(b, a))
        if ax == (0.0, 0.0, 0.0):
            continue
        ref = (0, 1, 0) if abs(ax[1]) < 0.9 else (1, 0, 0)
        u = norm(cross(ax, ref))
        v = cross(ax, u)
        base = len(pos)
        for i in range(sides):
            t = 2 * math.pi * i / sides
            n = add3(mul(u, math.cos(t)), mul(v, math.sin(t)))
            for end in (a, b):
                pos.append(add3(end, mul(n, radius)))
                nrm.append(n)
        for i in range(sides):
            j = (i + 1) % sides
            a0, b0, a1, b1 = base + 2 * i, base + 2 * i + 1, base + 2 * j, base + 2 * j + 1
            tri += [a0, a1, b0, b0, a1, b1]
    ends = {tuple(round(c, 6) for c in p) for s in segs for p in s}
    rings, segs_ = 4, sides
    for c in ends:
        base = len(pos)
        for i in range(rings + 1):
            th = math.pi * i / rings
            for j in range(segs_):
                ph = 2 * math.pi * j / segs_
                n = (math.sin(th) * math.cos(ph), math.cos(th), math.sin(th) * math.sin(ph))
                pos.append(add3(c, mul(n, radius)))
                nrm.append(n)
        for i in range(rings):
            for j in range(segs_):
                k = (j + 1) % segs_
                p00, p01 = base + i * segs_ + j, base + i * segs_ + k
                p10, p11 = base + (i + 1) * segs_ + j, base + (i + 1) * segs_ + k
                tri += [p00, p01, p10, p10, p01, p11]
    return pos, nrm, tri


# ---------------------------------------------------------------------------------------------------------------
# writers

def write_glb(path, parts, as_tubes, radius, extras):
    bin_ = bytearray()
    views, accessors, meshes, nodes = [], [], [], []
    mat_names = list(COLORS)
    materials = []
    for m in mat_names:
        c = [v / 255 for v in COLORS[m]]
        materials.append({"name": m, "pbrMetallicRoughness": {"baseColorFactor": c + [1.0], "metallicFactor": 0.0,
                                                              "roughnessFactor": 0.6},
                          "emissiveFactor": [x * 0.6 for x in c], "extensions": {"KHR_materials_unlit": {}}})

    def blob(data, target):
        while len(bin_) % 4:
            bin_.append(0)
        off = len(bin_)
        bin_.extend(data)
        views.append({"buffer": 0, "byteOffset": off, "byteLength": len(data), "target": target})
        return len(views) - 1

    def acc_vec3(vecs, with_bounds):
        data = b"".join(struct.pack("<3f", *v) for v in vecs)
        a = {"bufferView": blob(data, 34962), "componentType": 5126, "count": len(vecs), "type": "VEC3"}
        if with_bounds:
            a["min"] = [min(v[i] for v in vecs) for i in range(3)]
            a["max"] = [max(v[i] for v in vecs) for i in range(3)]
        accessors.append(a)
        return len(accessors) - 1

    def acc_idx(idx):
        data = struct.pack(f"<{len(idx)}I", *idx)
        accessors.append({"bufferView": blob(data, 34963), "componentType": 5125, "count": len(idx), "type": "SCALAR"})
        return len(accessors) - 1

    for name, (color, segs) in parts.items():
        if as_tubes:
            pos, nrm, tri = tubes(segs, radius)
            prim = {"attributes": {"POSITION": acc_vec3(pos, True), "NORMAL": acc_vec3(nrm, False)},
                    "indices": acc_idx(tri), "mode": 4, "material": mat_names.index(color)}
        else:
            pos, idx = merge_lines(segs)
            prim = {"attributes": {"POSITION": acc_vec3(pos, True)}, "indices": acc_idx(idx), "mode": 1,
                    "material": mat_names.index(color)}
        meshes.append({"name": name, "primitives": [prim]})
        nodes.append({"name": name, "mesh": len(meshes) - 1})
    nodes.append({"name": "CabinetWireframe", "children": list(range(len(nodes))), "extras": extras})
    while len(bin_) % 4:
        bin_.append(0)
    gltf = {"asset": {"version": "2.0", "generator": "CabAlign tools/export_wireframe.py"},
            "extensionsUsed": ["KHR_materials_unlit"], "scene": 0, "scenes": [{"nodes": [len(nodes) - 1]}],
            "nodes": nodes, "meshes": meshes, "materials": materials, "accessors": accessors, "bufferViews": views,
            "buffers": [{"byteLength": len(bin_)}]}
    js = json.dumps(gltf, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    with open(path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(bin_)))
        f.write(struct.pack("<II", len(js), 0x4E4F534A) + js)
        f.write(struct.pack("<II", len(bin_), 0x004E4942) + bytes(bin_))


def write_obj(path, parts, as_tubes, radius, header):
    mtl = os.path.splitext(os.path.basename(path))[0] + ".mtl"
    with open(os.path.join(os.path.dirname(path), mtl), "w", encoding="utf-8", newline="\n") as f:
        for m, c in COLORS.items():
            r, g, b = (v / 255 for v in c)
            f.write(f"newmtl {m}\nKd {r:.4f} {g:.4f} {b:.4f}\nKe {r:.4f} {g:.4f} {b:.4f}\nKa 0 0 0\nKs 0 0 0\nillum 1\n\n")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("".join(f"# {l}\n" for l in header) + f"mtllib {mtl}\n")
        base = 1
        for name, (color, segs) in parts.items():
            f.write(f"\no {name}\nusemtl {color}\n")
            if as_tubes:
                pos, nrm, tri = tubes(segs, radius)
                f.write("".join(f"v {p[0]:.6f} {p[1]:.6f} {p[2]:.6f}\n" for p in pos))
                f.write("".join(f"vn {n[0]:.5f} {n[1]:.5f} {n[2]:.5f}\n" for n in nrm))
                for i in range(0, len(tri), 3):
                    a, b, c = (base + t for t in tri[i:i + 3])
                    f.write(f"f {a}//{a} {b}//{b} {c}//{c}\n")
            else:
                pos, idx = merge_lines(segs)
                f.write("".join(f"v {p[0]:.6f} {p[1]:.6f} {p[2]:.6f}\n" for p in pos))
                for i in range(0, len(idx), 2):
                    f.write(f"l {base + idx[i]} {base + idx[i + 1]}\n")
            base += len(pos)


def main():
    ini = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "CabAlign.ini")
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "docs", "3d")
    os.makedirs(out, exist_ok=True)
    d = read_dims(ini)
    parts = build(d)
    radius = max(d["CabLineCm"], 0.05) / 200
    header = ["CabAlign cabinet wireframe, exported by tools/export_wireframe.py",
              "meters; origin = middle of the lockbar's front top edge; x right, y up, z toward the player",
              "dimensions (cm / deg): " + ", ".join(f"{k}={v:g}" for k, v in d.items())]
    extras = {"units": "meters", "origin": "middle of the lockbar's front top edge",
              "axes": "x right, y up, z toward the player", "dimensions": d}
    for tubes_ in (False, True):
        stem = os.path.join(out, "cabinet-wireframe-" + ("tubes" if tubes_ else "lines"))
        write_glb(stem + ".glb", parts, tubes_, radius, extras)
        write_obj(stem + ".obj", parts, tubes_, radius, header)
    print("wrote", out, "parts:", ", ".join(parts))


if __name__ == "__main__":
    main()
