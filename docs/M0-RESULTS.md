# M0 results

Prototypes that test the risky parts before the real work starts. What each one must achieve is in [PLAN.md](../PLAN.md), section 11.

**Status on 2026-12-29:** all tests pass on Windows and Linux. Two things are still open: the first start on Windows
(S3), and native Wayland on Linux (S2).

| # | Question | Linux | Windows |
|---|---|---|---|
| S1 | Do stable references work? | **Pass** | **Pass** |
| S2 | OCCT viewport in Qt? | **Pass** on X11 and XWayland; native Wayland not tested | **Pass** |
| S3 | Size and start-up time? | **Pass** | Size: **pass**. Start-up: 0.25 s normally, but 16 s the very first time |
| S4 | Is the recorder cheap enough? | **Pass** | **Pass** |
| S5 | Does PlaneGCS work outside FreeCAD? | **Pass** | **Pass** |
| S6 | Pictures without a graphics card? | **Pass**, but needs a virtual screen | **Pass** with a graphics card; without one not tested |
| S7 | Are drawing views correct and fast? | **Pass** | **Pass** |
| S8 | Does OndselSolver work outside FreeCAD? | **Pass**, with our own checks around it | **Pass**, with the same checks |

Both were measured on the same PC with an Intel i7-13620H, using OCCT 8.0.1, Qt 6.11.2 and Eigen 5.0.1. Linux is Ubuntu 24.04 under
WSL 2 with GCC 13.3; its speed can differ from Linux installed directly on a PC. Windows is Windows 11 with Microsoft's compiler 14.52.

## What was measured

The numbers are from Linux. Windows is compared below.

| # | Result | Limit |
|---|---|---|
| S1 | 28 of 28 hand-checked edits correct. Numbering edges, the simple method: 11 correct and 15 silently wrong. Also 2,069 references in 300 random models: none wrong | 20 cases |
| S2 | 1.28 million triangles with edges: 167 fps on Intel UHD graphics, slowest 1% of pictures 8.7 ms, selecting 3.2 ms at most | 60 fps |
| S3 | Download 21.5 MB, installed 75 MB, cold start 0.17 s | 60 MB, 150 MB, 1.5 s |
| S4 | 0.2% overhead, 0.85 MB memory with 9 threads, 6 MB at most, no damaged events | 1%, 8 MB |
| S5 | 102 constraints: 2.0 ms to solve, 2.3 ms per drag step (3.0 ms for the slowest 5%), error below 1e-9 mm | 16.7 ms |
| S6 | Correct 800 x 600 picture in 0.09 s with software drawing | Correct PNG |
| S7 | 12 of 12 parts correct in 4 views each (8,190 points checked by tracing rays through the model). 202 faces: 0.12 s at most | 10 parts, 2 s |
| S8 | 12 of 12 mechanisms match their formulas within 1e-13. 100 bolted parts: 0.08 s. Chain of 100 hinges: 0.18 s | 10 mechanisms, 100 parts |

S3 uses one program that contains everything version 1.0 needs, including STEP, IGES, STL, drawing views and both solvers. It has no
icons, translations or standards data yet. The cold start empties Linux's disk cache, but Windows may still keep part of the
virtual disk in memory. Qt and OCCT are linked into the program on Linux.

### Windows compared with Linux

| | Linux | Windows |
|---|---|---|
| 1.28 million triangles on Intel UHD graphics | 167 fps | 408 fps |
| Slowest 1% of pictures | 8.7 ms | 3.2 ms |
| Start-up | 0.17 s, cold | 0.25 s, warm; cold not measured |
| Download / installed | 21.5 / 75 MB | 28.3 MB as zip, 20.1 MB as xz / 72 MB |
| Cutting 200 holes together | 89 ms | 100 ms |
| Sketch, 408 constraints in groups: solve / edit | 0.23 / 0.07 ms | 0.44 / 0.12 ms |
| Drawing views, 202 faces, slowest view | 0.12 s | 0.12 s |
| 100 bolted parts | 0.08 s | 0.13 s |
| Dragging one of 25 linkages, solved together | 29 ms | 57 ms |

The example bracket gives **the same file on both systems**, byte for byte, and each opens the other's.

## What we learned

### Windows

- **Only trust timings from the second run on.** A program file the PC has not seen before took 2 to 7 times longer on its first run, with
  the same processor work. An antivirus check is the likely cause. In M1, new
  programs did not start for minutes while Avast's behaviour check used a full core. Every new build is such a file.
- **Users may notice this too.** The very first start of the window program took 16 s; the limit is 1.5 s. Find the cause on a clean PC, and
  test whether signing the program helps.
- **Include `windows.h` before OCCT's headers** when its window functions are needed. OCCT switches parts of it off.
- **Qt needs its plugin `platforms/qwindows.dll` next to the program.** Without it, the program stops at start.
- **The assembly solver is almost 2 times slower than on Linux.** This makes rule 6 below more important.
- **Windows' newer memory manager** (`SegmentHeap`, one line in the program's manifest) saved about 5% in the solvers and less when
  cutting holes. Worth another test with the real program.

### Rules for the assembly solver

OndselSolver calculates well, but **it can return a wrong answer without reporting an error**. Examples: a 100 mm rod held at two
points 150 mm apart, and a part that starts exactly a quarter turn off. Our code must therefore always:

1. **Check every joint itself** after each solve, and never rely on the solver's own success.
2. **Try again from a better start** if a joint is open: line the parts up one joint at a time, then solve again. This fixed all
   correct assemblies in the test.
3. **Report the joint that stays open** and leave the parts where they were if the second attempt fails.
4. **Give every motion its own markers.** Two motions on the same marker overwrite each other.
5. **Drag by the grabbed point:** put the held part's mass there and give the other parts none. Otherwise parts lag behind.
6. **Solve only the mechanism that moves.** One linkage takes 0.5 ms per step, 25 linkages together 29 ms.

Still to do in M6: check gear, screw and rack joints ourselves too. The test compares them with formulas, but the general check
skips them.

### Sketch solver

Solved as a whole, time grows quickly: 408 linked constraints took 80 ms to solve and 90 ms per drag step. **Fixed in the prototype**
(`split_sketch`) without changing FreeCAD's code. The sketch is split into small groups that are solved one after the other:

| 408 constraints | Whole | In groups |
|---|---|---|
| First solve | 79 ms | 0.23 ms |
| Change a dimension | 96 ms | 0.07 ms |
| One drag step | 90 ms | 0.02 ms (0.4 ms at most) |

1,200 constraints take 0.64 ms. In 3,000 random sketches the groups were also more dependable than solving whole. The rules for M3:

1. **Change dimensions in 10 small steps.** One large step sometimes jumps to another shape that also fits (20 of 1,884 edits). Small
   steps did that once, and take 0.33 ms.
2. **Start the first solve exactly where the user drew.** Later solves first move each group along with the geometry it depends on.
3. **Check every equation at the end,** and solve the whole sketch if one is not met.
4. **Keep all values in one block of memory.** PlaneGCS sorts them by address, so otherwise the same sketch can give slightly different
   numbers.

Since M1, the random sketches also contain arcs, tangents and symmetry, and groups of up to 150 values are solved with our own faster
method. Larger groups that can't be split stay as slow as before.

### OCCT

- **Always create the mesh ourselves** before showing a shape. Without one, OCCT quietly draws a wireframe.
- **Always pass the selection mode when displaying a shape.** If it is added later, the shape can't be selected.
- **Use our own light.** The default one makes the three visible sides of a box look the same.
- **OCCT's own pictures on a Linux server need a virtual screen** (`xvfb`), because Microsoft's package builds OCCT for X11 only. Since M2,
  pictures for AI and files are drawn by our own code in `src/render`, which needs neither a screen nor a graphics card.

From M3, where OCCT draws into a buffer of Qt (`src/render/view.cpp`):

- **Hand over Qt's buffer first, then change the size.** OCCT's resize lets go of the buffer, and afterwards it can't be used.
- **Lines thicker than 1 pixel need OpenGL's compatible mode,** and in Qt also the option `DeprecatedFunctions`. Without the option, OCCT
  draws nothing at all and reports no error, so a test must look at the picture.
- **An invisible object needs its own `BoundingBox`,** otherwise clicks never find it.
- **A reach of 1 for selecting means "no limit of its own"** and finds faces several pixels too far away. Use 2.
- **On Linux, give OCCT the program's connection to the screen and a real window.** With its own connection, the program crashes when a
  second view is opened. With only the hidden buffer, OCCT can't read its properties and the view doesn't start.

### Cancelling long operations

| Operation | Stops when asked? |
|---|---|
| Booleans, shell, converting to and from STEP | Yes, almost at once |
| Meshing | Yes, but only after the current step, which can take a while on a large face |
| Fillets, reading a STEP file from disk | No |

Fillets and STEP reading therefore run in the background, and their result is thrown away if the user cancels. Very long ones need the
separate worker process.

### Heatmap

The report (feature PF-02) already works. In the test part, 99% of the time went to boolean operations, so those came first.

### Cutting many holes

Cutting all holes in **one operation** gives the same shape and the same face names as cutting one at a time:

| Holes | One at a time | Together | Together, several threads | Our check |
|---|---|---|---|---|
| 1 | 1.4 ms | 1.3 ms | 2.2 ms | 0.3 ms |
| 10 | 19 ms | 7.6 ms | 6.7 ms | 1.7 ms |
| 50 | 205 ms | 38 ms | 23 ms | 9 ms |
| 200 | 2,655 ms | 161 ms | 89 ms | 44 ms |
| 800 | not measured | 892 ms | 489 ms | 311 ms |

It is also safer. In 1,400 random hole patterns, cutting together never gave a wrong shape. Cutting one at a time did once: it left
5,200 mm3 of material behind, and **OCCT's own validity check called the part valid**. The rules, already followed in M1:

1. **Combine cuts that follow each other,** and all copies in a pattern, into one operation. Use several threads from about 10 tools on.
2. **Check every boolean ourselves** (`src/geometry/check_boolean.cpp`). It shoots lines through each tool and compares
   where there is material with where there should be. It noticed all 1,389 holes that were left out on purpose, with no false alarms.
3. **If the check fails, cut the other way,** and report the feature as failed if that is wrong too.
4. **Always pass an accuracy when calculating volumes.** OCCT's default was off by up to 0.02% where slanted holes meet a face.
5. **Never let names depend on memory order.** If two tools create the same face, the first one in the model names it.

## Still open

- The first start on Windows, and a cold start in general.
- Native Wayland; the prototype uses XWayland.
- A comparison with OCCT 8's new history method (`BRepGraph`). The older one passed S1, so this is optional.
- S9 (permission for tables) and S10 (standards documents) depend on others and don't hold up M1.

## Run it yourself

```
scripts/setup-ubuntu.sh        # once, as root, on Ubuntu 24.04
scripts/build-libs.sh          # once, 15 to 30 minutes
scripts/build.sh linux         # builds and runs the tests
scripts/build.sh linux-gui     # the same, plus the Qt window
```

On Windows, with Visual Studio Build Tools (C++) and vcpkg in `C:\src\vcpkg`:

```
scripts\build.ps1                       # builds the libraries the first time, then builds and runs the tests
scripts\build.ps1 -Preset windows-gui   # the same, plus the Qt window
```
