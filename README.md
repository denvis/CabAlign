# CabAlign – Controller-free table alignment for VPX (Quest 3)

CabAlign is an OpenXR API layer. It sits between VPX and the Meta runtime and shifts/rotates the VR world so
that the virtual table lines up with your real cabinet again. VPX's own settings are never changed.

There are two measurement sources. Both use the same key:
- **Markers:** two printed QR codes on the cabinet. Alignment happens automatically, completely hands-free.
- **Hands:** both index fingers on two marked points on the lockbar.

With `Mode=auto` (default) markers are preferred. If the Quest cannot see the markers, hands are used.

## Aligning with a controller (`Mode=controller`)
The **left** Touch controller is mounted fixed on the cabinet and replaces the QR codes.

1. In the headset, turn off **automatic switching** between hands and controllers, and turn off **hand tracking**.
2. Mount the controller so it always sits in the same spot and the headset can see it.
3. Start VPX, align the table precisely by hand, look at the controller, **hold F9 for 3 s** (one time only).
4. From then on CabAlign aligns automatically on startup, manually with **F8**.

**Bring the wireframe back:** **hold F7 for 3 s** while looking at the controller. The model is placed at the
controller, oriented along your view direction (from head to controller), no matter how far off it was before.
Stand centered in front of the cabinet for this. How far the controller sits behind and above the front lockbar
edge is set by `CabControllerBackCm` and `CabControllerUpCm`. Fine adjustments made with Ctrl are kept on reset.

**Automatically align tables to the lockbar (`AlignToLockbar=1`, default):** When aligning (startup, table
change, F8), CabAlign places every table so that the lockbar VPX draws for that table sits exactly on the
wireframe. The wireframe is therefore the reference: bring it to the controller with F7, fit it exactly onto the
real cabinet with the Ctrl keys, press F8. No more moving the table by hand in VPX, and F9 per table is no
longer needed.

**Per-table offset:** Some tables are built differently and therefore sit slightly off the wireframe. With the
check windows enabled (F7), **Ctrl+Alt** + arrow keys / Page Up/Down / Home/End (or U/O) move only the loaded
table relative to the wireframe, visible immediately; add Shift for 1 cm steps. The offset is saved for this
table (`toff` in `CabAlign.dat`) and applied on every alignment. The wireframe itself stays on the real cabinet.

**Grabbing with the right controller (F7 on):**
- **Hold grip:** the wireframe follows your hand (move, rotate around the vertical axis).
  While holding, **stick left/right:** width.
- **Hold trigger:** only the loaded table moves relative to the wireframe (per-table offset).
- **B:** fine (1:5, default) / coarse (1:1). **A:** undo last grab.
- **Press stick:** free / sideways only / height only / forward-back only / rotate only (cabinet axes).
Saved on release.

If the controller is moved, you must save again. If it sits more than 15 cm above or below the saved height, no
alignment is performed. A sideways shift is **not** detected by CabAlign.
On the first save the learned lockbar stays where it is; marker positions saved per table are discarded.
`ControllerTest=1` additionally writes the controller pose to the log.

## Preparing the markers
Over Link the Quest runtime only recognizes **QR codes**, not ArUco markers. The old ArUco sheet is therefore
no longer needed.

1. Open `Marker_QR_links_rechts.pdf` and print it at **100 %**, not "fit to page".
   The check line must be exactly 10.0 cm long. Then measure the width of the black pattern (without the white
   border) and enter it in `MarkerSizeCm`, e.g. `7.2`.
2. Check with a phone camera: the top code must read `HANDALIGN-L`, the bottom one `HANDALIGN-R`.
3. Attach the **LEFT** code on the left and the **RIGHT** code on the right, firmly to the cabinet, keeping the
   white border, where the Quest can see them well while playing — for example the front of the backbox or the
   top of the lockbar ends. The farther apart they are, the more accurate the rotation.
   The codes must be flat, matte and well lit. After that they must not move anymore.

## Saving the reference (one time)
Saving is only done with F9. The hand gesture only aligns; saving by gesture is allowed with `GestureSave=1`.

1. In VPX, align the table perfectly by hand as usual.
2. Look at the markers. Optionally also put both index fingers on the lockbar points; both references are then
   saved at the same time.
3. **Hold** the key (default **F9**) **for 3 seconds**. Three rising tones mean: saved.

## Usage
- **F8:** aligns the table to the saved position. F8 never saves, so players cannot mess anything up.
- **Positions:** holding F9 for 3 s saves the machine position and additionally the one for the loaded table.
  Tables without their own position get the last saved one, and a hint is shown in the headset.
- **VPX room position:** shifts are compensated on the next start. If you recenter in VPX during play, alignment
  is only correct again after restarting VPX.
- **With markers:** on every table start CabAlign aligns automatically as soon as it sees both markers (two
  tones). It keeps trying until it succeeds (`AutoAlignTimeoutSeconds=0`).
- **Headset briefly taken off** (e.g. player change): after putting it back on, CabAlign searches for the codes
  again without a time limit and realigns once two measurements agree (two tones; look at the codes for a few
  seconds). Disable with `RealignOnResume=0`.
- **Trigger manually:** press the key **briefly**. For hand measurement, place your fingers and hold still for
  about 2.5 seconds.
- A long low tone indicates an error. The reason is in `CabAlign.log`.

## Cabinet wireframe
Together with the check windows (F7), colored lines appear that trace your **real** cabinet: yellow the lockbar
(with center mark), blue the side rails, gray the front panel, green the flipper buttons, start button and
plunger. Around each button there is a small passthrough window so you can compare the real button with its
marking.

**Fine adjustment with the keyboard** (more precise than fingers): while the windows are on, move the model and
windows with **Ctrl** plus a key until the lines sit on the real edges. Each press is 1 mm (or 0.1 degrees);
with **Shift** added, 1 cm (1 degree).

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

Saved to `CabAlign.ini` on release. Re-learning (F7 3 s) resets offset and rotation to 0.

First learn the real lockbar (F7 3 s, see above), otherwise the model hangs on VPX's target lockbar.
Then measure and enter the values in `CabAlign.ini` (all dimensions in cm, effective on the next VPX start).
**The reference point is the center of the front top edge of the lockbar.** The defaults are placeholders only.

| Entry | What to measure |
|---|---|
| `CabWidthCm` | width at the lockbar (0 = from learning) |
| `CabLockbarDepthCm` | lockbar from front to back edge |
| `CabLockbarHeightCm` | height of the lockbar front face |
| `CabFrontHeightCm` | height of the front panel below the lockbar |
| `CabFrontSetbackCm` | how far the panel is set back behind the lockbar front edge |
| `CabRailLengthCm` | desired length of the side rails from the lockbar back edge |
| `CabRailAngleDeg` | slope of the side rails toward the back (degrees, default 15.5) |
| `CabRailWidthCm` | rail width: two parallel lines, the outer one on the cabinet width (default 2) |
| `CabFlipperBackCm` | flipper button center behind the front edge |
| `CabFlipperDownCm` | flipper button center below the top edge |
| `CabStartRightCm` / `CabStartDownCm` | start button: sideways from center (left negative) / below the top edge |
| `CabPlungerRightCm` / `CabPlungerDownCm` | plunger: likewise |
| `CabButtonCm` | button diameter |

`CabLineCm` is the line thickness, `CabWindowCm` the window size around the buttons (0 = off),
`CabinetModel=0` disables the model. If everything is uniformly slightly off, the `LockbarAdjust...` values
correct model and windows together.

## Launcher and menu always in the same place
VPX normally places the launcher and the menu (F12) wherever you are looking when you open them.
CabAlign can enforce a fixed viewpoint instead:
1. Align the table (reference present, see above).
2. Stand at your normal playing position and look at the cabinet the way the launcher should appear. It appears
   about 80 cm in front of that viewpoint, with its top edge just at eye level.
3. Press **F6 briefly**. Three tones mean: saved.
4. Close and reopen the launcher or menu once. From now on it always appears there.

**Holding F6 for 3 seconds** forgets the viewpoint; the launcher then follows your gaze again.
The viewpoint is attached to the cabinet: it moves along when CabAlign realigns the table. **So only save it once
alignment works.** Without alignment the Quest shifts its origin between sessions and the viewpoint would end up
elsewhere. If you stand more than `UiMaxDistanceM` (1 m) away from the saved viewpoint, CabAlign ignores it and
the menu appears in front of you as usual.

**On the wireframe (default, `UiOnModel=1`):** Once the real lockbar has been learned you don't need F6.
Launcher and menu are then attached to the lockbar and move with every fine adjustment. Change the placement
with `UiModelRightCm`, `UiModelUpCm` (higher) and `UiModelTowardPlayerCm` (smaller = farther away), effective
on the next VPX start. The viewpoint saved with F6 only applies without a learned lockbar or with
`UiOnModel=0`.

**On the side rails (`UiOnRails=1`):** The menu lies flat in the plane of the rails, centered `UiRailAlongCm`
up the rails. If it floats above the rails, decrease `UiRailDistanceCm`; if it sits below, increase it.
`UiOnRails=0` = upright as before.

## Info panel in the headset
With `Debug=1` a panel appears at the bottom of the field of view that moves with your head. It shows:
- whether references are saved and whether alignment has already happened this session,
- whether the QR codes are currently detected (green = both, yellow = one, red = none) and which size the Quest measures,
- whether your hands are detected,
- **Next step:** what you need to do next to finish the setup,
- the latest messages, e.g. "ALIGNED …" or "ERROR …" with the reason.

The panel stays visible as long as no reference exists. Otherwise it appears for 12 seconds after each event.
`Debug=2` shows it always, `Debug=0` turns it off.

## First test – what the log should show
- `marker tracking ENABLED`: the runtime offers the marker extension.
- `Marker type QR code: SUPPORTED`: the Quest recognizes QR codes over Link.
- `Markers seen: 'HANDALIGN-L'[tracking] at (...)`: the codes are detected.
- `hand diag L/R: ...` (only when hand measurement fails): a high `hand inactive` means the runtime delivers no
  hands. Check hand tracking or the developer runtime features in the Meta app.

## Files
- `CabAlign.ini` – mode, key, joystick button, marker type, tolerances
- `CabAlign.dat` – saved references and current correction (delete = reset everything); not under version control
- `CabAlign.log` – log; not under version control
- `CabAlign.json` – OpenXR API layer manifest
- `Marker_QR_links_rechts.pdf` (and `.svg`) – QR code print template; `tools/make_qr_sheet.py` regenerates it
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

## Hand gesture (without F9)
Extend both index fingers, curl the other fingers, and rest the fingertips steadily on two fixed points of the
lockbar (ideally marked, e.g. with sticky dots). The hands must be in the headset's field of view; put the
controllers aside.
- after 2 s: align (only if a reference exists)
- keep holding up to 6 s: save reference
The info panel counts down. Moving or lifting the fingers cancels. Settings: `Gesture`, `GesturePointing`,
`GestureAlignSeconds`, `GestureReferenceSeconds` in `CabAlign.ini`.

## Hand outline
CabAlign draws the detected hands as a line skeleton into the image (`ShowHands` in `CabAlign.ini`):
- light blue = joint tracked, red = only estimated (finger occluded)
- index finger yellow = pointing pose detected, dot at the index fingertip = measurement point
- everything green = hand gesture in progress

## Check windows (F7)
Pressing F7 briefly turns on small passthrough windows with a yellow crosshair: at both ends and in the middle of
the lockbar (top) and below on the front. The windows are attached to the **real** cabinet. Through them you see
the real lockbar, around them the lockbar of the current table model.
Requirement: in the Meta Quest Link app, enable Settings > Beta "Passthrough over Meta Quest Link". Without it
only the yellow frames appear.

**Learn once:**
1. Align (F9 or hand gesture) so the cabinet is currently recognized correctly.
2. Place both index fingertips on the front top edge of the real lockbar, left and right, each at the very end.
3. Hold F7 (3 s), keep your fingers still. The info panel counts down.
This is saved in `CabAlign.dat`, relative to the marker reference (or hand reference). If you later save a new
reference, the lockbar moves along with it and only needs to be re-learned if the reference was captured at a
different spot on the cabinet.
If no hands are detected while holding, the VPX lockbar of the currently loaded table is used instead. That only
makes sense if this table already fits exactly.

**Per-table matching:** Windows on (F7), then in the VPX menu adjust "Table Y Offset" (forward/back) and
"Table Z Offset" (height) until the table's lockbar lines up flush with the real lockbar in the window.
VPX saves this in the table's ini.

- Fine adjustment of the learned position: `LockbarAdjust...` in `CabAlign.ini`.
- `CheckAnchor=0` restores the old display (windows at the VPX-computed target lockbar).
