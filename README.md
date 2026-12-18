# CabAlign – Cabinet alignment for VPX (Quest 3)

CabAlign is an OpenXR API layer. It sits between VPX and the Meta runtime and shifts/rotates the VR world so
that the virtual table lines up with your real cabinet. VPX's own settings are never changed.

Tracking uses the **left Quest 3 Touch controller**, mounted fixed on the cabinet. It serves as the anchor for
a wireframe of your real cabinet; every table is then placed so that its lockbar sits on that wireframe.

## Requirements
- Quest 3 connected via Quest Link, VPX in OpenXR mode.
- `Mode=controller` in `CabAlign.ini`.
- In the headset: **automatic switching** between hands and controllers **off**, **hand tracking off**.
- The left controller mounted so it always sits in the same spot and the headset can see it while playing.
- For the passthrough check windows: in the Meta Quest Link app, enable Settings > Beta
  "Passthrough over Meta Quest Link". Without it only the yellow frames appear.

## Setup (one time)
1. Start VPX and load any table.
2. Stand centered in front of the cabinet, look at the controller and **hold F7 for 3 s**. The cabinet wireframe
   is placed at the controller, oriented along your view direction (from head to controller). How far the
   controller sits behind and above the front lockbar edge is set by `CabControllerBackCm` and
   `CabControllerUpCm`.
3. With the check windows on (F7), fit the wireframe exactly onto the real cabinet using the **Ctrl** keys
   (see below) or by grabbing it with the right controller.
4. Press **F8**. The table is moved so that its lockbar sits on the wireframe.

From then on CabAlign aligns automatically on every table start, and manually with **F8**.

**Automatic lockbar fit (`AlignToLockbar=1`, default):** On every alignment (startup, table change, F8) each
table is placed so that the lockbar VPX draws for it sits exactly on the wireframe. No moving tables by hand in
VPX, no saving per table. With `AlignToLockbar=0` the position saved with **F9 (hold 3 s)** is used instead:
align the table by hand, look at the controller, hold F9.

**If the controller is moved,** reset the wireframe (F7 3 s) or save again. If it sits more than 15 cm above or
below the saved height, no alignment is performed. A sideways shift is **not** detected.
If the controller is asleep, tap it briefly; CabAlign waits for it.

## Keys
| Key | Effect |
|---|---|
| F8 | align the table (never saves anything, safe for players) |
| F7 short | check windows and wireframe on/off |
| F7 hold 3 s | place the wireframe at the controller |
| F9 hold 3 s | save the current position (only needed with `AlignToLockbar=0`) |
| F6 short / hold 3 s | save / forget the launcher viewpoint (see below) |

All keys can be changed in `CabAlign.ini` (`AlignKey`, `CheckKey`, `Key`, `UiKey`; Windows virtual-key codes).
A joystick button (e.g. Pinscape) can trigger alignment via `JoystickId` / `JoystickButton`.
A long low tone indicates an error; the reason is in `CabAlign.log`.

## Cabinet wireframe
Together with the check windows (F7), colored lines appear that trace your **real** cabinet: yellow the lockbar
(with center mark), blue the side rails, gray the front panel, green the flipper buttons, start button and
plunger. Small passthrough windows with a yellow crosshair sit on the lockbar and around each button, so you can
compare the real cabinet with the model.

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

Saved to `CabAlign.ini` on release (`LockbarAdjust...`). Fine adjustments are kept when the wireframe is reset
with F7 3 s.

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

**Cabinet dimensions** in `CabAlign.ini` (cm, effective on the next VPX start). Reference point is the
**center of the front top edge of the lockbar**.

| Entry | What to measure |
|---|---|
| `CabWidthCm` | width at the lockbar |
| `CabLockbarDepthCm` | lockbar from front to back edge |
| `CabLockbarHeightCm` | height of the lockbar front face |
| `CabFrontHeightCm` | height of the front panel below the lockbar |
| `CabFrontSetbackCm` | how far the panel is set back behind the lockbar front edge |
| `CabRailLengthCm` | length of the side rails from the lockbar back edge |
| `CabRailAngleDeg` | slope of the side rails toward the back (degrees, default 15.5) |
| `CabRailWidthCm` | rail width: two parallel lines, the outer one on the cabinet width (default 2) |
| `CabFlipperBackCm` | flipper button center behind the front edge |
| `CabFlipperDownCm` | flipper button center below the top edge |
| `CabStartRightCm` / `CabStartDownCm` | start button: sideways from center (left negative) / below the top edge |
| `CabPlungerRightCm` / `CabPlungerDownCm` | plunger: likewise |
| `CabButtonCm` | button diameter |
| `CabControllerBackCm` / `CabControllerUpCm` | controller position behind / above the front lockbar edge |

`CabLineCm` is the line thickness, `CabWindowCm` the window size around the buttons (0 = off),
`CabinetModel=0` disables the model.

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
whether alignment has happened this session, the **next step** to finish the setup, and the latest messages
(e.g. "ALIGNED …" or "ERROR …" with the reason). It appears for 12 seconds after each event and stays visible
while no reference exists. `Debug=2` shows it always, `Debug=0` turns it off.

## Files
- `CabAlign.ini` – settings (mode, keys, cabinet dimensions, fine adjustments)
- `CabAlign.dat` – saved reference, wireframe position and per-table offsets (delete = reset everything);
  not under version control
- `CabAlign.log` – log; not under version control. `ControllerTest=1` additionally logs the controller pose.
- `CabAlign.json` – OpenXR API layer manifest
- `build.bat` – rebuild
- `src/` – source code

## Building
`build.bat` expects [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) in `..\llvm-mingw` and the
[OpenXR SDK](https://github.com/KhronosGroup/OpenXR-SDK) headers in `..\openxr-sdk\include`. It produces
`CabAlign.dll` next to `CabAlign.json`.

## Enabling and disabling
The layer is enabled via a registry entry:
`HKCU\SOFTWARE\Khronos\OpenXR\1\ApiLayers\Implicit`, value name = full path to `CabAlign.json`
(e.g. `G:\VPXTools\CabAlign\CabAlign.json`), type DWORD.
Value 0 means active, 1 means disabled. Deleting the entry removes the layer completely.
