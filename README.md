<p align="center"><img src="docs/logo.png" alt="CabAlign" width="640"></p>

# CabAlign – Cabinet alignment for VPX (Quest 3)

[![CabAlign explainer video on YouTube](docs/thumbnail.png)](https://www.youtube.com/watch?v=6QhDW-kEnEk)

*Click the picture to watch the explainer video on YouTube (38 s).*

[![CabAlign in action: the wireframe snaps onto the real cabinet, then the table is aligned to it](docs/demo.gif)](docs/demo.mp4)

*Click the animation for the full-quality video (MP4, 17 s).*

By **Dennis Panzner** ([denvis](https://github.com/denvis)) · [MIT License](LICENSE)

CabAlign is an OpenXR API layer. It sits between VPX and the Meta runtime and shifts/rotates the VR world so
that the virtual table lines up with your real cabinet. VPX's own settings are never changed.

Tracking uses the **left Quest 3 Touch controller**, mounted fixed on the cabinet. It serves as the anchor for
a wireframe of your real cabinet; every table is then placed so that its lockbar sits on that wireframe.

## Contents
- [User guide](#user-guide)
  1. [What you need](#1-what-you-need)
  2. [Installing the layer](#2-installing-the-layer)
  3. [Preparing the headset](#3-preparing-the-headset)
  4. [Mounting the controller](#4-mounting-the-controller)
  5. [Measuring the cabinet](#5-measuring-the-cabinet)
  6. [First setup in VR](#6-first-setup-in-vr)
  7. [Playing](#7-playing)
  8. [Tables that don't fit exactly](#8-tables-that-dont-fit-exactly)
  9. [Player change, controller moved, battery](#9-player-change-controller-moved-battery)
  10. [Troubleshooting](#10-troubleshooting)
- [Reference](#reference): config tool, keys, wireframe, launcher, info panel, files, building
- [License](#license)

# User guide

CabAlign is controlled with a keyboard (or a joystick button) connected to the cabinet PC.

## 1. What you need
- Meta Quest 3 with its **left Touch controller**, connected to the PC via Quest Link (cable or Air Link).
- Visual Pinball X running in VR via OpenXR.
- A way to mount the left controller firmly on the cabinet (3D-printed stand, bracket, strong velcro), see
  [Mounting the controller](#4-mounting-the-controller).
- A keyboard within reach for the setup. For daily play, F8 alone is enough (or a joystick button).
- A tape measure.

## 2. Installing the layer
1. Download `CabAlign-<version>.zip` from the [Releases](https://github.com/denvis/CabAlign/releases) page and
   unzip it somewhere permanent, e.g. `G:\VPXTools\CabAlign`. It contains `CabAlign.dll`, `CabAlign.json`,
   `CabAlign.ini`, `CabAlignConfig.exe`, this README, the changelog and the license. The DLL must sit next to
   the JSON file. To build the DLL yourself, see
   [Building](#building).
2. Register the layer: start `CabAlignConfig.exe` (see [Config tool](#config-tool)) and click
   **Register and enable** on the Setup tab. Or in PowerShell (adjust the path):
   ```powershell
   New-Item -Force "HKCU:\SOFTWARE\Khronos\OpenXR\1\ApiLayers\Implicit" | Out-Null
   New-ItemProperty -Force -Path "HKCU:\SOFTWARE\Khronos\OpenXR\1\ApiLayers\Implicit" -Name "G:\VPXTools\CabAlign\CabAlign.json" -PropertyType DWord -Value 0
   ```
   Value `0` = active, `1` = disabled. Deleting the value removes the layer completely.
3. Start VPX once in VR, then quit. `CabAlign.log` must now exist and contain a line like
   `---- CabAlign 1.2.0 loaded into ...VPinballX...`. If not, the layer is not registered correctly.

CabAlign only becomes active in programs whose name starts with `VPinballX` (`Process=` in the ini), other
OpenXR apps are not affected.

## 3. Preparing the headset
In the Quest settings:
- Turn **hand tracking off** and **automatic switching between hands and controllers off**. Otherwise the
  runtime may stop reporting the mounted controller as soon as it lies still.
- In the **Meta Quest Link app** on the PC: Settings > Beta > enable **"Passthrough over Meta Quest Link"**.
  This is only needed for the check windows (see through to the real cabinet), but it makes the setup much easier.

## 4. Mounting the controller
The left controller is the only reference CabAlign uses. Everything depends on it never moving.
- Mount it **in the middle of the cabinet, on top, behind the lockbar**, e.g. on the playfield glass or the
  backbox front. The default offsets assume it sits 10 cm behind and 4 cm above the front top edge of the
  lockbar (`CabControllerBackCm`, `CabControllerUpCm`).
- The headset must **see it from your playing position**: nothing covering it or standing in front of it.
- With a 3D printer, this [Quest 3 controller stand](https://www.printables.com/model/614080-quest3-controller-stand)
  works well as a mount. Otherwise a bracket or strong velcro will do.
- Mount it so it cannot slide, tilt or be knocked. Mark its position (tape) so you can put it back exactly.
- Keep the battery reasonably fresh. A sleeping controller is woken by a short tap; CabAlign also buzzes it.
- The right controller stays free in your hand during setup (for grabbing the wireframe).

## 5. Measuring the cabinet
![Cabinet wireframe with the parts and their CabAlign.ini entries](docs/wireframe.svg)

CabAlign draws a wireframe of your real cabinet. For it to match, enter the dimensions in `CabAlign.ini`
(centimeters, decimal point). **Reference point is the center of the front top edge of the lockbar.**
Measure at least:
- `CabWidthCm` – outer width of the cabinet at the lockbar
- `CabLockbarDepthCm`, `CabLockbarHeightCm` – lockbar depth and height of its front face
- `CabControllerBackCm`, `CabControllerUpCm` – where the controller sits relative to the reference point
- flipper buttons, start button, plunger (`CabFlipper...`, `CabStart...`, `CabPlunger...`)

![Side view: what each dimension measures](docs/side-view.svg)

All entries are listed under [Cabinet dimensions](#cabinet-dimensions). Changes take effect on the next start of
VPX. The values don't have to be perfect: the final fit is done visually in step 6.

## 6. First setup in VR
Do this once, and again whenever the controller or its stand has been moved. **Holding F7 for 3 seconds starts a
guided setup**; the headset tells you each step.

1. **Start VPX and load any table.**
2. **Stand centered in front of the cabinet** in your normal playing position.
3. **Look at the mounted controller and hold F7 for 3 seconds.** One beep: the setup has started, the wireframe
   and the controller rings appear (see [Controller rings](#controller-rings)).
4. **Setup 1/3 – finding the controller.** CabAlign buzzes the controller to wake it and waits until it is
   tracked and lying still, then measures it (hold still for about 3 s). Tap it if it stays asleep. F7 cancels;
   nothing is changed until the measurement has succeeded.
5. **Setup 2/3 – new base.** Three rising tones: the controller as it lies in its stand now is the new base,
   including its height and how the stand tilts it. The table jumps onto the wireframe. A wireframe placed earlier
   stays where it is in the room; without one it is placed in front of the controller, oriented along your view
   direction, so look straight ahead at the cabinet.
6. **Setup 3/3 – fit the wireframe onto the real cabinet.** Look through the passthrough windows: you see the real
   lockbar and buttons, the yellow/green lines should lie exactly on their edges.
   - Coarse: hold the **grip** of the right controller and move the wireframe with your hand. **B** switches
     between fine (1:5) and coarse (1:1), pressing the **stick** locks the movement to one axis, **A** undoes the
     last grab.
   - Fine: **Ctrl + arrow keys / Page Up / Page Down / Home / End** (1 mm or 0.1° per press, with Shift 1 cm or
     1°). See [Fine adjustment](#cabinet-wireframe) for the full key list.
   - Far off? Hold **F7 for 3 s** again: the wireframe is placed anew in front of the controller.
   - Check from several angles: the lockbar first (front edge and height), then rotation (both ends), then the
     buttons for the width.
7. **Press F7 briefly (or F8) to save.** Two rising tones, "Setup saved.", the wireframe disappears.

Setup is done. From now on the controller is the reference for every table. Your fine adjustments and per-table
offsets are kept by a new setup; positions saved for single tables with F9 are dropped, because they belong to the
old base.

## 7. Playing
- **Starting a table:** CabAlign aligns it automatically as soon as it sees the controller (two tones). If the
  controller isn't in view, the headset asks "Please look at the controller on the
  cabinet.": look at it briefly.
- **F8** realigns at any time. It never saves anything, so it is safe to give to guests. Map it to a cabinet button
  with `JoystickAlignButton` if you like (see [Keys](#keys)).
- **Menu and launcher** (F12) appear at a fixed place above the lockbar instead of wherever you happen to look.
  Placement: see [Launcher and menu](#launcher-and-menu-always-in-the-same-place).
- **Don't recenter in VPX** during play. If you did, restart VPX; the room position is compensated on start.
- **Sounds:** one short beep = measurement starts (hold still), two rising tones = aligned, three rising tones = saved,
  one long low tone = error (reason in the headset and in `CabAlign.log`).

## 8. Tables that don't fit exactly
Tables are modelled differently; some sit slightly in front of, behind or above the real lockbar even though they
are aligned correctly. Fix this per table, without touching the wireframe:
1. Load the table, press **F7** briefly to show the wireframe.
2. Either hold **Ctrl+Alt** and use the arrow keys / Page Up / Page Down / Home / End (Shift for 1 cm steps), or
   hold the **trigger** of the right controller and move the table with your hand.
3. Move the table until its lockbar lines up with the wireframe, then press F7 to hide it.

The offset is stored for this table only (`toff` in `CabAlign.dat`) and applied on every alignment. The VPX
table settings ("Table Y/Z Offset") are not needed for this.

## 9. Player change, controller moved, battery
- **Headset taken off and put back on:** CabAlign looks for the controller again and realigns
  (`RealignOnResume=1`). Look at the controller for a moment.
- **Controller asleep:** the headset shows "Controller asleep: tap it briefly."
  Tap it; CabAlign carries on by itself.
- **Controller moved or remounted:** put it back on its marks if possible. Otherwise repeat
  [First setup](#6-first-setup-in-vr) from step 2. Your fine adjustments and per-table offsets are kept.
- **Is the controller in its stand?** The setup stores how the stand tilts the controller. F8 only aligns when the
  controller is tilted the same way (within `StandTiltDeg`, 5°), so a controller in your hand is not taken for the
  cabinet. Its height does not matter: the Quest changes the height of its tracking space whenever the floor or the
  boundary is set again, and F8 simply corrects that. A controller moved within its stand (same tilt) is **not**
  detected; the [controller rings](#controller-rings) show it.
- **Older setups** have no stand tilt yet. Until it is stored (by the setup, F9, or the next
  successful F8), the old rule applies: more than 15 cm higher or lower than stored and CabAlign refuses to align.
- **Batteries changed:** nothing to do, as long as the controller goes back to the same spot.
- **Start over completely:** quit VPX, delete `CabAlign.dat`, do the first setup again.

## 10. Troubleshooting
| Problem | Cause / solution |
|---|---|
| Nothing happens, no wireframe on F7 | Layer not registered or disabled: check the registry value (step 2) and that `CabAlign.log` is written. |
| "Alignment not possible. Is the left controller in its stand?" | It is tilted differently than stored (not in its stand), or, without a stored stand tilt, more than 15 cm higher or lower. `CabAlign.log` shows the tilt and height difference. If it is in its stand: hold F7 for 3 s and run the setup. |
| "No position yet: …" | No controller position saved yet. Do the [first setup](#6-first-setup-in-vr). |
| Old setup with QR codes or hands | Their saved positions are dropped automatically on the next start; the wireframe stays where it was. Do the [first setup](#6-first-setup-in-vr) from step 3. |
| "Setup cancelled - nothing was changed." | The controller was not tracked within 60 s, or F7 was pressed during steps 1/3. Tap it, check the battery, start again. |
| "Reset not possible: look forward at the cabinet." | F7 3 s needs you to look toward the cabinet. Stand in front of it and look at the controller. |
| "Reset cancelled: controller was not tracked." | The controller didn't wake up. Tap it, check the battery, try again. |
| Only yellow frames, no see-through | Passthrough over Link is off: enable it in the Meta Quest Link app (step 3). |
| Table is rotated or shifted after a while | The controller has moved. Check it and redo the setup. |
| Table sits correctly but slightly too high/low/far | Per-table offset, see [step 8](#8-tables-that-dont-fit-exactly). |
| All tables are off by the same amount | Correct the wireframe with Ctrl + keys (F7 on), then F8. |
| Menu appears in a strange place | Adjust `UiModelUpCm` / `UiModelTowardPlayerCm` in `CabAlign.ini`, restart VPX. |
| Need more information | Set `Debug=2` for a permanent info panel in the headset; look at `CabAlign.log`. `ControllerTest=1` logs the controller pose. |

# Reference

## Config tool
`CabAlignConfig.exe` is a small settings window for CabAlign. Start it from the CabAlign folder (it edits the
`CabAlign.ini` next to it); it needs nothing installed besides Windows.

- **Setup:** registers, disables or removes the OpenXR layer for VPX, checks that the files are in place,
  shows whether a calibration is saved and the end of `CabAlign.log`.
- **Controls:** the F-keys and hold times; the joystick (Pinscape is recognized by name) and its buttons. Click
  **Detect** and press the cabinet button to fill in its number.
- **Alignment**, **Display**, **Advanced:** all other settings, each with a short explanation.
- **Cabinet:** the wireframe dimensions with a live side and front view.
- **Fine adjustment:** the wireframe offsets that Ctrl + keys set in VR.

**Save** writes only the values you changed; comments and all other lines of the ini stay as they are. If
CabAlign changed a value meanwhile (e.g. fine adjustment in VR), you are asked before it is overwritten.
Changes take effect on the next VPX start.

![CabAlign Config, Cabinet tab](docs/config-cabinet.png)

To build it: `config\build_config.bat` (uses the C# compiler that ships with Windows, .NET Framework 4).

## Keys
| Key | Effect |
|---|---|
| F8 | align the table (never saves anything, safe for players) |
| F7 short | check windows and wireframe on/off; during the setup: save (step 3/3) or cancel (step 1/3) |
| F7 hold 3 s | start the setup (with `AlignToLockbar=0`: place the wireframe at the controller); during step 3/3: place the wireframe anew |
| F9 hold 3 s | save the current position (only needed with `AlignToLockbar=0`) |
| F6 short / hold 3 s | save / forget the launcher viewpoint (see below) |

All keys can be changed in `CabAlign.ini` (`AlignKey`, `CheckKey`, `Key`, `UiKey`; Windows virtual-key codes).
**Joystick buttons** (e.g. Pinscape or any cabinet button seen by Windows as a game controller) can take over the
keys. Set `JoystickId` (0..15, the number Windows gives the controller) and the 1-based button numbers as shown in
Windows' "Game Controllers" dialog (0 = off):

| Entry | Acts like |
|---|---|
| `JoystickAlignButton` | F8: align |
| `JoystickCheckButton` | F7: short = check windows on/off, hold 3 s = setup |
| `JoystickButton` | F9: short = align, hold 3 s = save the position |

The keyboard keys keep working alongside.
A long low tone indicates an error; the reason is in `CabAlign.log`.

## Cabinet wireframe
Together with the check windows (F7), colored lines appear that trace your **real** cabinet: yellow the lockbar
(with center mark), blue the side rails, gray the front panel, green the flipper buttons, start button and
plunger. Small passthrough windows with a yellow crosshair sit on the lockbar and around each button, so you can
compare the real cabinet with the model.

![Keys for the fine adjustment](docs/keys.svg)

**Fine adjustment with the keyboard:** while the windows are on, move the wireframe with **Ctrl** plus a key until
the lines sit on the real edges. Each press is 1 mm (or 0.1 degrees); with **Shift** added, 1 cm (1 degree).

| Ctrl + | Effect |
|---|---|
| Arrow left / right | sideways |
| Arrow up / down | away from you / toward you |
| Page Up / Page Down | height |
| Home / End | rotate |
| U / O | rotate (same as Home / End) |
| I / K | tilt: back down / back up |
| J / L | roll: left down / right down |
| Insert / Delete | wider / narrower |

Saved to `CabAlign.ini` on release (`LockbarAdjust...`). Fine adjustments are kept by the setup and when the
wireframe is placed anew.

**Per-table offset:** Some tables are built differently and sit slightly off the wireframe. With the windows on,
**Ctrl+Alt** + arrow keys / Page Up/Down / Home/End (or U/O) move only the loaded table relative to the
wireframe, visible immediately; add Shift for 1 cm steps. The offset is saved for this table (`toff` in
`CabAlign.dat`) and applied on every alignment.

**Grabbing with the right controller (F7 on):**
- **Hold grip:** the wireframe follows your hand (move, rotate around the vertical axis).
  While holding, **stick left/right:** width.
- **Hold trigger:** only the loaded table moves relative to the wireframe (per-table offset).
- **B:** fine (1:5, default) / coarse (1:1). **A:** undo last grab.
- **Press stick:** free / sideways only / height only / forward-back only / rotate only (cabinet axes).
Saved on release.

### Controller rings
With the wireframe, two rings lie flat at the measuring point of the left controller (its grip pose, inside the
handle), each with a tick pointing along the controller's heading:
- **White:** where the controller has to be for the current alignment – the stand, as the wireframe sees it.
- **Second ring:** the real controller, live. **Green** when it is within 1 cm and 2° of the white ring,
  **red** when not, **gray** while it is not tracked (last known position).

Before F8 the gap between the rings shows how far the tracking has shifted; after F8 they lie on each other. If
they still don't, the controller is not lying in its stand the way it was during the setup. During setup step 3/3
the headset also shows the distance. `StandRingCm` sets the ring diameter (default 10, 0 = off).

### Cabinet dimensions
All in `CabAlign.ini` (cm, effective on the next VPX start). Reference point is the
**center of the front top edge of the lockbar**.

| Entry | What to measure |
|---|---|
| `CabWidthCm` | width at the lockbar |
| `CabLockbarDepthCm` | lockbar from front to back edge, along its slope |
| `CabLockbarHeightCm` | height of the lockbar front face |
| `CabFrontHeightCm` | height of the front panel below the lockbar |
| `CabFrontSetbackCm` | how far the panel is set back behind the lockbar front edge |
| `CabRailLengthCm` | length of the side rails from the lockbar back edge |
| `CabRailAngleDeg` | slope of the lockbar and the side rails toward the back (degrees, default 15.5) |
| `CabRailWidthCm` | rail width: two parallel lines, the outer one on the cabinet width (default 2) |
| `CabFlipperBackCm` | flipper button center behind the front edge |
| `CabFlipperDownCm` | flipper button center below the top edge |
| `CabStartRightCm` / `CabStartDownCm` | start button: sideways from center (left negative) / below the top edge |
| `CabPlungerRightCm` / `CabPlungerDownCm` | plunger: likewise |
| `CabButtonCm` | button diameter |
| `CabControllerBackCm` / `CabControllerUpCm` | controller position behind / above the front lockbar edge |

`CabLineCm` is the line thickness, `CabWindowCm` the window size around the buttons (0 = off),
`CabinetModel=0` disables the model.

### Editing the wireframe in 3D
Instead of measuring, you can adjust the wireframe in a 3D program (e.g. Blender) and read it back into the ini:

1. `python tools/export_wireframe.py` writes `docs/3d/cabinet-wireframe-lines.glb` / `.obj` from your ini.
2. Import one into Blender (or any 3D tool). **Move and resize the named parts** (Lockbar, FrontPanel,
   StartButton, Plunger, FlipperLeft, FlipperRight, RailLeft, RailRight, Controller). Keep their names; Blender
   suffixes like `.001` are fine. New shapes are not possible, because CabAlign builds the wireframe from the
   ini dimensions.
3. Export again: OBJ, or glTF binary with "+Y Up" (default). For a `-lines` GLB tick
   Include > Data > Mesh > **Loose Edges**, otherwise the edges are left out.
4. Check what would change, then write it:
   ```powershell
   python tools/import_wireframe.py my-cabinet.glb
   ```
   ```powershell
   python tools/import_wireframe.py my-cabinet.glb --write
   ```
   `--write` updates `CabAlign.ini` in place (a backup is saved as `CabAlign.ini.bak`). Restart VPX.

Each part is measured by its bounding box, relative to the lockbar's front top edge: width and depth from the
lockbar, `CabLockbarHeightCm` from the gap to the front panel's top, button positions from their centers, rail
length and slope from the rails' box. Left and right flippers (and rails) share one value; if they differ, the
average is used and a note is printed. Rotations are ignored. Moving the whole wireframe to fit your cabinet is
still done in VR with Ctrl + keys.

## Launcher and menu always in the same place
VPX normally places the launcher and the menu (F12) wherever you are looking when you open them.

**On the wireframe (default, `UiOnModel=1`):** Launcher and menu are attached to the lockbar and move with every
fine adjustment. Change the placement with `UiModelRightCm`, `UiModelUpCm` (higher) and
`UiModelTowardPlayerCm` (smaller = farther away), effective on the next VPX start.

**On the side rails (`UiOnRails=1`):** The menu lies flat in the plane of the rails, centered `UiRailAlongCm`
up the rails. If it floats above the rails, decrease `UiRailDistanceCm`; if it sits below, increase it.

**Fixed viewpoint (`UiOnModel=0`):** Stand at your playing position, look at the cabinet the way the launcher
should appear and press **F6** briefly (three tones). It appears about 80 cm in front of that viewpoint.
Holding F6 for 3 s forgets it. The viewpoint is ignored if you stand more than `UiMaxDistanceM` (1 m) away.

## Info panel in the headset
With `Debug=1` a panel appears at the bottom of the field of view. It shows whether a reference is saved,
whether a stand tilt is stored, whether alignment has happened this session, the setup step while it runs, the
**next step** to finish the setup, and the latest messages
(e.g. "ALIGNED …" or "ERROR …" with the reason). It appears for 12 seconds after each event and stays visible
while no reference exists. `Debug=2` shows it always, `Debug=0` turns it off.

## Files
- `CabAlign.ini` – settings (keys, cabinet dimensions, fine adjustments); edit it with `CabAlignConfig.exe`
- `CabAlignConfig.exe` – settings window, built from `config/` with `config\build_config.bat`
- `CabAlign.dat` – saved reference, stand tilt, wireframe position and per-table offsets (delete = reset everything);
  not under version control
- `CabAlign.log` – log; not under version control. `ControllerTest=1` additionally logs the controller pose.
- `CabAlign.json` – OpenXR API layer manifest
- `build.bat` – rebuild
- `src/` – source code (`cabalign.cpp` layer, `controller.h` controller input, `cabinet.h` wireframe geometry)
- `CHANGELOG.md` – changes per version
- `LICENSE` – MIT License
- `docs/` – the illustrations in this README; `python docs/make_svgs.py` regenerates them from the wireframe mesh
- `tools/` – `export_wireframe.py` / `import_wireframe.py`, see [Editing the wireframe in 3D](#editing-the-wireframe-in-3d)
- `docs/3d/` – the cabinet wireframe as 3D files (GLB and OBJ, one named object per part), for illustrations or
  your own modeling. `-lines` files hold plain edges, `-tubes` files are renderable tubes `CabLineCm` thick.
  Units are meters, origin is the middle of the lockbar's front top edge, x right, y up, z toward the player.
  `python tools/export_wireframe.py` re-exports them from your `CabAlign.ini`. CabAlign itself never reads
  them; see [Editing the wireframe in 3D](#editing-the-wireframe-in-3d) to bring changes back.

## Building
`build.bat` expects [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) in `..\llvm-mingw` and the
[OpenXR SDK](https://github.com/KhronosGroup/OpenXR-SDK) headers in `..\openxr-sdk\include`. It produces
`CabAlign.dll` next to `CabAlign.json`. `config\build_config.bat` builds `CabAlignConfig.exe` with the C#
compiler that ships with Windows.

`python tools/make_release.py` builds both and packs `dist\CabAlign-v<version>.zip` for a GitHub release, with a
neutral `CabAlign.ini`. The version lives in `src/version.h`.

## Enabling and disabling
The layer is enabled via a registry entry:
`HKCU\SOFTWARE\Khronos\OpenXR\1\ApiLayers\Implicit`, value name = full path to `CabAlign.json`
(e.g. `G:\VPXTools\CabAlign\CabAlign.json`), type DWORD.
Value 0 means active, 1 means disabled. Deleting the entry removes the layer completely.

# License
CabAlign is written by **Dennis Panzner** ([denvis](https://github.com/denvis)) and released under the
[MIT License](LICENSE): you may use, change and pass it on, also commercially, as long as the copyright notice
and the license text stay with it. It comes without any warranty.

Third-party parts:
- [OpenXR SDK](https://github.com/KhronosGroup/OpenXR-SDK) headers, © The Khronos Group Inc., Apache-2.0 OR MIT
  (used to build the DLL, not included in this repository).
- The C++ runtime of [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) is linked into `CabAlign.dll`
  (LLVM's Apache-2.0 with LLVM Exception and mingw-w64's runtime licenses; neither asks for anything when it is
  part of a compiled program).
- The explainer video (`docs/cabalign.mp4`, `docs/video.blend`) uses
  ["Oculus Quest 3"](https://sketchfab.com/3d-models/oculus-quest-3-f4b794fc21784cd2a78392af05e0b597) by
  [AVILOV](https://sketchfab.com/avilov), licensed under
  [CC BY 4.0](http://creativecommons.org/licenses/by/4.0/). Changes: scaled, posed and animated; the
  controller next to the headset is hidden.
- The pinball cabinet in the video is built from the
  [PinCab Template Toolkit](https://vpuniverse.com/files/file/6349-pincab-template-toolkit/) by Sixtoe
  (VPUniverse, "Permission to Mod"), based on models by 3rdaxis and Flupper.
- The controller stand in the video is the
  [Quest 3 controller stand](https://www.printables.com/model/614080-quest3-controller-stand) by
  [sugamo](https://www.printables.com/@sugamo_415177) (Printables, public domain).
