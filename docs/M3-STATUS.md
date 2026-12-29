# M3 status: the window

M3 gives Vulcano a window. What it must achieve is in [PLAN.md](../PLAN.md), section 11: *4 of 5 beginners make, change and export a part
without help or the command line.* The steps are in [plan/UI.md](plan/UI.md).

**Status on 2026-12-29: steps U2 (window) and U3 (tools) are written, and their tests pass on Windows and Linux. Nobody except its
developers has used it yet.** Sketches can't be drawn or changed in the window; that is step U4.

| Step | State |
|---|---|
| U0: Experiments | Question 1 is answered, the others are open, see below |
| U1: Test on paper with 5 people | **Not done.** It was meant to come before the code |
| U2: Window | Written and tested |
| U3: Tools | Written and tested: the example bracket is made with the toolbar, mouse and keyboard, and equals the one from the script. **The first round with people is missing** |
| U4: Sketching, U5: Comfort | Not started |

## Try it

```
scripts\build.ps1 -Preset windows-gui          # Windows, then start build\windows-gui\bin\vulcano-gui.exe
scripts/build.sh linux-gui                     # Linux, then start ~/build/linux-gui/bin/vulcano-gui
```

The first build also builds Qt, which takes a while.

## What works

- **Start page** with new, open, recent files and two examples. It asks once which program you know, and sets the mouse to match.
- **3D view:** turn, move, zoom, a cube with the standard views. Faces and edges light up before the click, and the status line shows
  their size.
- **Tools:** hole, fillet, chamfer, combine, basic shapes, parameters and design checks. Extrude and revolve use sketches that already
  exist in the part. The panels come from the command table, so a new command gets one without extra code.
- **Preview** while typing. Matching tools appear next to what is selected.
- **Errors with a solution:** a fillet that is too large offers a button with the largest radius that works.
- **Model tree:** change, delete, and see which features or checks failed.
- **Files:** `.vpart`, STEP and STL. Closing with unsaved work asks first.
- **After a crash,** the next start offers the steps that were not saved. Windows that are still open are left alone.
- **Light and dark,** following the system or chosen in the menu.

| Key | Effect | | Key | Effect |
|---|---|---|---|---|
| Ctrl+N, O, S | New, open, save | | Enter, Esc | Confirm, cancel |
| Ctrl+Z, Ctrl+Y | Undo, redo | | Delete | Delete the selected feature |
| Home | Standard view | | F | Fit the part into the view |

## Speed and memory

Measured in the real window with `python scripts/bench.py window --program <vulcano-gui>`, on Windows with built-in graphics (Intel UHD),
a window of 1280 x 800 and the example bracket:

| | Now | Limit |
|---|---|---|
| Start to usable window | 0.6 to 1.3 s | 1.5 s |
| Memory, empty part | 182 MB | 200 MB |
| Highlight under the mouse, 95% are faster than | 5 ms | 16 ms |
| One picture while turning, 95% are faster than | 6 ms | 17 ms |
| Preview after a change, middle value | 64 to 82 ms, **the slowest 90 to 111 ms** | 100 ms |
| Pictures while nothing happens | 0 | 0 |

- **The first start after a build took 2.6 s.** The virus scanner probably looks at new programs; signing (M4) may help.
- After working for a while, the window needs about 280 to 300 MB, also after 400 opened panels. About 50 MB of this come with the first
  change of the view's size and stay.
- Edges are smoothed with 2 samples per pixel. With 4, an empty part needs 20 MB more and a picture takes half as long again.

## Tests

`tests/gui_test.cpp` drives the real window with mouse and keyboard events. The results are compared with formulas, and what lies under
the mouse with the pictures that our own code draws for AI, in all standard views. The tests are part of the presets `windows-gui` and
`linux-gui`. GitHub's CI doesn't build the window yet.

## Known problems and open questions

- **Not tested:** real Linux desktops (only a virtual screen with drawing by the processor), native Wayland, computers with 4 GB or 2
  cores, screens with 200% scaling, graphics cards of AMD and Nvidia, and computers without OpenGL 3.3. There, a message should appear.
- **The test `s4_recorder` from M0 fails now and then on Windows.** It compares the time with and without the recorder, and allows 1%. On
  the developer's computer, the result swung between -2.6% and +4.0% in five runs on 2026-12-29, and by up to 0.9% with the recorder off on
  both sides. Calculated from the cost of one entry, the recorder takes 0.002%. The test needs a steadier way of measuring.
- **Large models** have not been measured in the window. Skipping details while turning is planned, but not written.
- The examples on the start page have symbols instead of pictures, and narrow windows don't move tools into "More" yet.
- The features in the tree can't be moved with the mouse yet.
- On Linux, Qt is built into the program. What its licence asks for in that case must be settled before the first release.

## Next steps

1. **People:** show the window to at least 3, better 5, and watch where they get stuck. The tasks are in [plan/UI.md](plan/UI.md), section 8.
   The first task needs no sketch. **This waits for M3.1,** see below.
2. **M3.1**, planned in [plan/M3.1.md](plan/M3.1.md) and approved on 2026-12-29: sketching, the missing part tools, the order of features, section
   view, search, a guide for the first part and heatmaps. A first trial by a person showed that a sketch can't be started in the window, so more
   people get the program only after this.
3. Showing live what an AI changes.
