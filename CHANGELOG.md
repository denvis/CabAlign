# Changelog

All notable changes to CabAlign are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow
[Semantic Versioning](https://semver.org/).

## [Unreleased]

## [1.2.0] - 2026-12-21

### Added
- Guided setup: holding F7 for 3 s finds the controller (wakes it, waits until it lies still), measures it and
  stores it as the new base, puts the table onto the wireframe and lets you fine-tune it; F7 or F8 saves. Single
  table positions of the old base are dropped, fine adjustments and per-table offsets are kept.
- Controller rings with the wireframe: a white ring where the stand should hold the controller and a live ring on
  the real controller, green when they match (1 cm, 2°), red when not, gray while it is not tracked.
  `StandRingCm` sets their size.
- The info panel shows whether a stand tilt is stored and the setup step.

### Changed
- Whether the controller is in its stand is decided by its tilt (`StandTiltDeg`, default 5°), stored by the setup,
  F9 or the first successful F8. Its height in the tracking space no longer blocks F8, so a floor or boundary reset
  of the Quest is simply corrected. Without a stored tilt the 15 cm height rule still applies.
- Every alignment logs the controller height (measured, stored, difference) and, with a stored stand tilt, how
  far the tilt differs.

### Fixed
- The lockbar of the wireframe is tilted like the side rails (`CabRailAngleDeg`) instead of lying level; its check
  windows follow. `CabLockbarDepthCm` is measured along the slope.

### Upgrading from 1.1.0
- `CabAlign.dat` keeps its format and gains a `stand` line. Until the stand tilt is stored, F8 still refuses to
  align when the controller is more than 15 cm higher or lower than stored. Put the controller in its stand and
  hold F7 for 3 s once to run the setup; afterwards the tilt decides.

## [1.1.0] - 2026-12-18

### Added
- `CabAlignConfig.exe`, a settings window that ships with CabAlign and needs nothing installed:
  - registers, disables or removes the OpenXR layer and checks that the files are in place,
  - all settings of `CabAlign.ini` on tabs, each with a short explanation; saving writes only the values you
    changed and keeps the comments,
  - joystick selection (Pinscape recognized by name) and a Detect button for the cabinet buttons,
  - the cabinet dimensions with a live side and front view,
  - the end of `CabAlign.log`.
- CabAlign logo in the README and in the config tool (banner, window and file icon).
- `LICENSE` (MIT) and a License section in the README with notes on third-party parts.
- Author, copyright and version in the file properties of `CabAlign.dll` and `CabAlignConfig.exe`.

### Changed
- The log's first line names the version: `---- CabAlign 1.1.0 loaded into ...`.
- README illustrations redone in the logo style and drawn from the real wireframe mesh.
- The release zip contains `CabAlignConfig.exe`, `LICENSE` and `CHANGELOG.md`.

## [1.0.0] - 2026-12-18

First public release. CabAlign is an OpenXR API layer that lines up Visual Pinball X tables in VR with a real
cabinet on Meta Quest 3 (via Link), using the left Touch controller mounted on the cabinet as the reference.

### Added
- Alignment to the fixed left controller: automatic when a table starts, again after the headset was taken off
  and put back on, or on demand with F8. Two measurements must agree before an automatic alignment is applied.
- Cabinet wireframe drawn over the real cabinet (lockbar, front panel, side rails, flipper and start buttons,
  plunger), placed at the controller by holding F7 for 3 seconds. Its dimensions come from `CabAlign.ini`.
- `AlignToLockbar`: every table is moved so that its VPX lockbar sits on the wireframe. Per-table offsets
  (Ctrl+Alt + keys) are saved separately.
- Passthrough check windows on the lockbar and around each button (F7), to compare the real cabinet with the
  model.
- Fine adjustment of the wireframe and the loaded table with the keyboard or by grabbing it with the right
  controller, with undo.
- Launcher and menu (F12) anchored at a fixed place at the cabinet (F6, or fixed to the wireframe).
- Info panel in the headset with status, the next setup step and recent messages (`Debug=1/2`).
- Joystick buttons as alternatives to the keys: `JoystickButton` (F9), `JoystickAlignButton` (F8) and
  `JoystickCheckButton` (F7), e.g. for Pinscape. All buttons of the joystick are polled once per frame.
- Sounds for measurement start, success, saved and error; a sleeping controller is buzzed and a notice is shown.
- README with a step-by-step user guide, illustrations of the wireframe, the dimensions and the keys, and a demo
  video.

### Changed
- All headset messages, the info panel and the comments in `CabAlign.ini` are in English.
- `src/controllertest.h` is now `src/controller.h`.

### Removed
- QR code / ArUco / AprilTag marker tracking, hand tracking, the hand gesture and the hand outline. The
  controller is the only reference. The ini keys `Mode`, `GestureSave`, `MaxWidthDiffCm`, `ShowHands` and all
  `Marker…` keys are no longer read.

### Upgrading from a pre-release build
- `CabAlign.dat` keeps its format. Saved marker or hand positions are dropped on the first start; the wireframe
  is kept (converted to an absolute position if it belonged to a dropped reference). Do the first setup from
  step 3 of the README (F7 3 s, then F8) if CabAlign asks for it.

[1.2.0]: https://github.com/denvis/CabAlign/releases/tag/v1.2.0
[1.1.0]: https://github.com/denvis/CabAlign/releases/tag/v1.1.0
[1.0.0]: https://github.com/denvis/CabAlign/releases/tag/v1.0.0
