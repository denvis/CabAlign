<p align="center"><img src="docs/logo.png" alt="CabAlign" width="640"></p>

# CabAlign – Cabinet alignment for VPX (Quest 3)

[![CabAlign explainer video on YouTube](docs/thumbnail.png)](https://www.youtube.com/watch?v=6QhDW-kEnEk)

*Click the picture to watch the explainer video on YouTube (38 s).*

By **Dennis Panzner** ([denvis](https://github.com/denvis)) · [MIT License](LICENSE)

CabAlign puts the virtual table of Visual Pinball X exactly onto your real cabinet when you play in VR with a
Quest 3. The **left Touch controller** sits in a stand on the cabinet and serves as the reference: set up once,
every table lines up by itself, also after a break or when the headset goes to the next player. VPX's own
settings are never changed.

[![CabAlign in action: the wireframe snaps onto the real cabinet, then the table is aligned to it](docs/demo.gif)](docs/demo.mp4)

**Everything in detail:** [the manual](docs/manual.md) (all keys and settings, cabinet dimensions, troubleshooting,
building).

## You need
- Meta Quest 3 on Quest Link (cable or Air Link), VPX running in VR via OpenXR.
- A fixed spot for the left controller on the cabinet, e.g. this
  [3D-printed stand](https://www.printables.com/model/614080-quest3-controller-stand).
- A keyboard for the setup. For playing, F8 or a cabinet button is enough.

## Quick start
1. **Install:** unzip the [latest release](https://github.com/denvis/CabAlign/releases) to a permanent folder,
   start `CabAlignConfig.exe` and click **Register and enable**.
2. **Headset:** turn hand tracking off. **Recommended:** in the Meta Quest Link app enable
   *Settings > Beta > Passthrough over Meta Quest Link*. Then you see your real cabinet through windows in the
   VR view while you fit the wireframe onto it, which makes the setup much easier and more exact.
3. **Controller:** put the left controller in its stand in the middle of the cabinet, behind the lockbar, where
   the headset can see it from your playing position. It must not move from now on.
4. **Cabinet:** enter at least the cabinet width in `CabAlignConfig.exe` (Cabinet tab). The rest can wait.
5. **Setup in VR:** load a table, stand in front of the cabinet, look at the controller and **hold F7 for 3 s**.
   The headset guides you. When asked, make the wireframe match the real cabinet in passthrough (see below), then
   press **F7** to save.
6. **Play:** every table aligns itself when it starts. **F8** realigns at any time and never saves anything, so it
   is safe for guests.

## Fine adjustment
While the wireframe is on (F7), grab it with the right controller:

![Right controller buttons for the fine adjustment](docs/controller.png)

Or use the keyboard, 1 mm per press:

![Keys for the fine adjustment](docs/keys.svg)

If a single table sits slightly off, hold the **trigger** (or **Ctrl+Alt** + keys): only that table moves, and the
offset is stored for it.

## If something is off
| Problem | Solution |
|---|---|
| No wireframe on F7 | Layer not registered: check the Setup tab of `CabAlignConfig.exe` and `CabAlign.log`. |
| "Is the left controller in its stand?" | Put it back in the stand. If it was remounted, hold F7 for 3 s and redo the setup. |
| All tables are off by the same amount | Fine-adjust the wireframe (F7 on), then F8. |
| No see-through, only yellow frames | Enable passthrough in the Meta Quest Link app (quick start step 2). |

More in the [troubleshooting table](docs/manual.md#10-troubleshooting) of the manual.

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
- The illustrations use the font [Inter Tight](https://fonts.google.com/specimen/Inter+Tight), © The Inter
  Project Authors, [SIL Open Font License 1.1](docs/fonts/OFL.txt). The SVGs embed a subset of it.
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
