"""Build CabAlign and pack the release zip: dist/CabAlign-v<version>.zip

    python tools/make_release.py [--no-build]

The version comes from src/version.h. The zip holds one folder "CabAlign" with the layer, the config tool,
the docs and a neutral CabAlign.ini (joystick off, no fine adjustment, width 0), so nobody gets the settings of
the cabinet this was built on.

Copyright (c) 2026 Dennis Panzner (denvis). MIT License, see LICENSE.
"""
import os
import re
import subprocess
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

FILES = ["CabAlign.dll", "CabAlign.json", "CabAlignConfig.exe", "README.md", "CHANGELOG.md", "LICENSE",
         "docs/manual.md",
         "docs/logo.png", "docs/config-cabinet.png", "docs/wireframe.svg", "docs/side-view.svg", "docs/keys.svg",
         "docs/controller.png", "docs/fonts/OFL.txt"]

# values that belong to one cabinet; the release ships the layer's defaults instead
NEUTRAL = {"JoystickId": "-1", "JoystickButton": "0", "JoystickAlignButton": "0", "JoystickCheckButton": "0",
           "LockbarAdjustRightCm": "0", "LockbarAdjustUpCm": "0", "LockbarAdjustTowardPlayerCm": "0",
           "LockbarAdjustYawDeg": "0", "LockbarAdjustPitchDeg": "0", "LockbarAdjustRollDeg": "0", "CabWidthCm": "0"}


def version():
    s = open(os.path.join(ROOT, "src", "version.h"), encoding="utf-8").read()
    return re.search(r'CABALIGN_VERSION_STR\s+"([^"]+)"', s).group(1)


def build():
    for bat in ("build.bat", os.path.join("config", "build_config.bat")):
        r = subprocess.run(["cmd", "/c", os.path.join(ROOT, bat)], capture_output=True, text=True)
        print(bat + ":", r.stdout.strip().splitlines()[-1] if r.stdout.strip() else r.stderr.strip())
        if r.returncode != 0 or "BUILD OK" not in r.stdout:
            sys.exit(f"{bat} failed:\n{r.stdout}\n{r.stderr}")


def neutral_ini():
    raw = open(os.path.join(ROOT, "CabAlign.ini"), "rb").read().decode("utf-8-sig")
    lines = raw.replace("\r\n", "\n").split("\n")
    seen = set()
    for i, l in enumerate(lines):
        k = l.split("=", 1)[0].strip()
        if "=" in l and not l.lstrip().startswith(";") and k in NEUTRAL:
            lines[i] = f"{k}={NEUTRAL[k]}"
            seen.add(k)
    missing = set(NEUTRAL) - seen
    if missing:
        sys.exit("CabAlign.ini lacks " + ", ".join(sorted(missing)))
    return "\r\n".join(lines).encode("ascii")


def main():
    ver = version()
    if "--no-build" not in sys.argv:
        build()
    for f in FILES:
        if not os.path.exists(os.path.join(ROOT, f)):
            sys.exit("missing: " + f)
    out = os.path.join(ROOT, "dist", f"CabAlign-v{ver}.zip")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for f in FILES:
            z.write(os.path.join(ROOT, f), "CabAlign/" + f)
        z.writestr("CabAlign/CabAlign.ini", neutral_ini())
    print(f"{out} ({os.path.getsize(out) // 1024} KB)")
    for i in zipfile.ZipFile(out).infolist():
        print(f"  {i.filename:<36}{i.file_size:>10}")


if __name__ == "__main__":
    main()
