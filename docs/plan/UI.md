# User interface plan

Status: **layout and minimum computer decided** on 2026-12-29. Steps U2 and U3 are written, see
[M3-STATUS.md](../M3-STATUS.md). Pictures of the screens: open
[ui-mockup.html](ui-mockup.html) in a browser.

**Goal:** someone who has never used CAD makes their first part without reading a manual, on an old laptop, without waiting.

## 1. Does drawing only what is in view save memory?

**No, it saves time.** Games use two different techniques that are easily confused:

| Technique | What it does | Saves |
|---|---|---|
| Culling | Skips objects outside the view when drawing. They stay in memory | Drawing time |
| Streaming | Removes objects from memory and loads them again when needed | Memory |

Measured with 400 different plates with 24 holes each (1.5 million triangles):

| | Memory above an empty view | Drawing, zoomed to one part |
|---|---|---|
| Everything drawn | 264 MB | 39.6 ms |
| Culling | 264 MB, **nothing saved** | 7.7 ms, **5 times faster** |
| Parts out of view removed from the graphics | 211 MB | |
| Their triangles removed as well | 85 MB, **68% less** | |
| All parts kept, but only 20 different kinds that share their geometry | 44 MB, **83% less** | |

What follows from this:

1. **Culling stays on.** OCCT has it built in and switched on. It works per object, so every part must be its own object.
2. **Repeated parts share one geometry.** This saves the most and loses nothing. Real machines repeat screws, bearings and brackets.
3. **Streaming only for large assemblies,** when a memory limit is reached. Making the triangles of 396 parts again took 8 s on one
   processor core, so they have to be read from disk instead.
4. **Drawing only on change.** A game draws all the time. CAD can stop completely while nothing moves, which saves battery and heat.
5. **Hidden parts inside a housing** are still drawn. OCCT has nothing ready-made for this. Only worth building if M6 measurements show it.

How it was measured: OCCT 8.0.1 on Linux without a graphics card, so graphics memory counts as normal memory. This is close to a laptop
with built-in graphics. With a separate graphics card, part of it moves to the card. It is one scene; M3 repeats it on real computers.

## 2. Rules for the design

| Rule | Why |
|---|---|
| **One toolbar per task, always in the same order** | People find tools by place. In one study, experienced users were faster with a flat, fixed layout than with menus or a ribbon [1] |
| **Every tool has a visible word,** not only an icon | Few icons are understood by everyone, and hover texts are not enough [2] |
| **No workbenches.** Tools never move to another mode with a different name | Reviews call FreeCAD hard for beginners, and say that the purpose of its workbenches is not explained well |
| **Select first, then see what fits.** Up to 5 matching tools appear next to the selection | Shapr3D and Onshape do something similar [3][4]. The toolbar stays as it is, so nothing has to be searched |
| **Rare options are folded away,** one click further | Helps beginners avoid mistakes, and saves time [5] |
| **See the result before confirming** | |
| **Never ask "are you sure?"** if undo can fix it | Everything except closing without saving can be undone |
| **Say what is wrong and offer the solution** as a button | The core already knows, for example, the largest fillet that works |
| **Nothing blocks the window** | Long work runs in the background and can be stopped |

## 3. Layout

```
+-----------------------------------------------------------------------------+
| Menu  Undo Redo | Sketch Extrude Revolve Hole Fillet Chamfer Combine More v |  Search (S)
+--------------+----------------------------------------------+---------------+
| Model        |                                              | Fillet        |
|  Parameters  |                                       [view] | Radius [ 3 mm]|
|  Sketch 1    |                 3D view                      | Edges  1      |
|  Extrude 1   |                                              | > More        |
|  Hole 1      |          [Fillet][Chamfer][Measure]          |               |
|              |             next to the selection            | [OK] [Cancel] |
+--------------+----------------------------------------------+---------------+
| Pick more edges, or press Enter.                     Edge 100 mm   | 180 MB |
+-----------------------------------------------------------------------------+
```

| Area | Behaviour |
|---|---|
| **Toolbar** | At most 8 tools with words. "More" holds the others in groups. In narrow windows, the last ones move into "More", never the first |
| **Model tree** (left) | Parameters, bodies and features. Failed features are red with a symbol. Double-click edits, dragging changes the order. Can be hidden |
| **Tool panel** (right) | Only visible while a tool or feature is open, and the same for creating and editing. The 3D view gets the space at all other times |
| **Search** (S) | Finds every tool, parameter and feature, also by other names ("round" finds Fillet, "boss" finds Extrude), and shows the shortcut |
| **Status line** | Left: the next step in one sentence. Right: size of the selection, then memory. Clicking the memory opens the heatmaps |
| **View buttons** | Home, Fit, and a small cube with the standard views |

It must be usable at 1366 x 768 pixels, where the 3D view keeps at least 60% of the window with both sides open, and stay sharp at 200% scaling.

**One window for all documents,** with tabs. Assemblies and drawings use the same areas with their own toolbar.

### Toolbars

| Where | Tools |
|---|---|
| Part | Sketch, Extrude, Revolve, Hole, Fillet, Chamfer, Combine. More: Box, Cylinder, Cone, Sphere, Torus, Import, Measure |
| Sketch | Line, Rectangle, Circle, Arc, Dimension, Constraint, Trim, and **Finish sketch** in a strong colour |
| Assembly (M6) | Insert, Joint, Move, Check collisions, Measure, Parts list |
| Drawing (M5) | View, Section, Dimension, Tolerance, Note, Check, Export PDF |
| Analysis (M8, M9) | No toolbar. One entry "Test and mesh" in "More", which opens a panel. Nothing of it is made or loaded before that click |

## 4. How people work with it

### The first minutes

1. **Start page:** New part, Open, recent files with pictures, three examples. It asks one question, once: *"Which program do you know?"*
   (Fusion, SOLIDWORKS, FreeCAD, none). The answer sets the mouse controls and can be changed later.
2. **First part:** an optional guide with 6 steps in the status line: sketch a rectangle, give it a size, extrude, drill, round an edge,
   export. It highlights the next button and waits. No pop-ups, and it can be closed at any time.
3. **An empty part** shows one sentence and three planes to click.

### Making something

1. Select an edge. It lights up before the click, so it is clear what will be selected.
2. Choose Fillet next to the selection, in the toolbar, with S, or with its key.
3. Type `3`, `3 mm` or `wall / 2`, or drag the arrow. The preview follows.
4. Enter confirms, Esc cancels. The mouse is never needed for typing or confirming.

### Sketching

- Typing a number while drawing a line sets its length.
- Lines snap to level, upright, ends and middles, with a symbol that shows which rule will be added.
- Shapes that can still move are blue, fixed ones black. The words "3 values can still change" say the same without colour.
- Contradictions name the constraints involved, with a button to remove each.

### When something fails

```
Fillet 1 can't be made
Radius 8 mm is too large here. The largest that works is 5.9 mm.
[Use 5.9 mm]   [Edit]   [Undo]
```

The last good shape stays visible. Later features are marked as affected, and nothing is deleted.

### Mouse, touchpad and keyboard

| Action | Default | Without a middle button |
|---|---|---|
| Turn | Middle button | Right button |
| Move | Shift + middle button | Shift + right button |
| Zoom | Wheel, towards the pointer | Two fingers |
| Tools here | Right click | Right click without moving |

Every action also works with the keyboard alone.

## 5. Look

- **The model is the most colourful thing on the screen.** The rest is neutral, with one accent colour for selection and preview.
- Light and dark, following the system. The system's own font and file windows.
- **Colour never carries meaning alone:** there is always a symbol or a word too. Contrast is checked by a test.
- Clickable areas are at least 28 pixels high, and scale with the system setting.
- Texts are short, say what happens, and use everyday words with the technical term where needed.
- No animations, except a 150 ms turn between standard views. It can be switched off.

Icons are our own drawings. They are turned into code while building, so Qt's SVG library is not needed.

## 6. Fast on old computers

### What it should run on (decided)

| | Minimum | Comfortable |
|---|---|---|
| Memory | 4 GB in the computer | 8 GB |
| Graphics | Built-in, OpenGL 3.3 | Built-in, from the last 8 years |
| Processor | 2 cores, 64-bit | 4 cores |
| Screen | 1366 x 768 | 1920 x 1080 |

- 8 GB computers stay important: because of memory prices, analysts expected more laptops with 8 GB in 2026 [6].
- **OpenGL 3.3 is the real limit.** OCCT 8 states it as a requirement. Intel graphics from 2011 (HD 3000) only offer 3.1 on Windows 10 [7].
- **Without suitable graphics,** the program must still start and say what is missing. Two ways to help are tested in U0: Microsoft's
  free compatibility pack, which offers OpenGL 3.3 [8], and drawing with the processor (Mesa, in Microsoft's registry). Mesa needs the
  large LLVM library, so it would be a separate download, and **needs your approval** as a new package.

### Drawing

| Measure | When |
|---|---|
| Draw only when something changed | Always |
| Skip what is outside the view | Always, built into OCCT |
| Skip parts smaller than 2 pixels | Always in assemblies, built into OCCT but switched off |
| Simplify while turning: no edges, no smoothing, coarse triangles | Only if a picture takes longer than 30 ms. Full quality returns 0.2 s after stopping |
| Highlight under the mouse without redrawing the model | Always |

Drawing all 400 plates without a graphics card took 117 ms, which is only 8 pictures per second. So simplifying is necessary there. The
prototype S2 reached 167 per second with built-in graphics, where it would never switch on.

### Memory

| Step | When |
|---|---|
| Repeated parts share shape, triangles and graphics data | Always |
| Triangles as fine as the zoom needs, not finer | Always. Coarse triangles needed 40% less memory than fine ones in the test |
| Store triangles in single precision for display | If U0 shows a real saving |
| Load panels, heatmaps and import code only when first used | Always |
| Undo limit adapts to the computer's memory | Always |
| Streaming: keep coarse triangles of all parts, load fine ones only for parts in view, forget the longest unused first | Above a limit, by default a quarter of the computer's memory |

**Streaming never shows holes,** because the coarse version always stays.

**Correctness rule:** simplified shapes are only for the screen. Measuring, mass, collisions, drawings and exports always use the exact
shape, and a test compares the results with everything switched on and off.

### Limits

New rows in [PERFORMANCE.md](PERFORMANCE.md), section 2. The existing ones stay: start in 1.5 s, reaction in 100 ms, 60 pictures per second,
200 MB with an empty document. The prototype window needed 155 MB, so about 45 MB are left for the real interface.

## 7. How it is built

- **Qt Widgets,** as decided. The interface is a separate program part in `apps/gui`, and the core never depends on it.
- **The interface has no modelling logic.** It sends the same commands as scripts and AI, so all three always behave alike.
- **Panels are made from the command table.** `definitions.cpp` already has the name, type, choices and help text of every value. A new
  command gets a working panel, search entry and help text without interface code. Only sketching and special tools need their own.
- **One thread for the window.** Calculations run on the document thread, and the window shows finished snapshots.
- **Preview:** the changed feature is calculated in the background. Only the newest request counts; older ones are stopped.
- **The view sits behind our own interface** in `src/render`, shared with the pictures for AI (M2).

```
apps/gui/   main window, tree, panel (generated), search, start page, status line, settings
src/render/ scene (which parts, how fine), quality control, memory limit, OCCT view, selection
```

## 8. Always optimising

Every change to the interface passes two gates:

**1. Measured by the computer** with `scripts/bench.py`, compared with the version before:

- start to usable window; reaction to a click; highlight under the mouse; start of a preview;
- turning 1 part, 400 different parts and 500 repeated parts, with and without a graphics card;
- memory of an empty window, a 50-feature part and both assemblies; processor use while nothing happens;
- on a normal computer and on one limited to 2 cores and 4 GB.

More than 5% slower or larger is reported, more than 10% fails.

**2. Tested with people.** Three rounds with 5 people each find more than one round with 15 [9]. But a single group of 5 can also miss
almost half of the problems [10], so no round is skipped. Per round, a mix of beginners and CAD users gets the same tasks without help:

| Task | Goal |
|---|---|
| Make a plate of 80 x 50 x 10 mm with 4 holes and round corners | 4 of 5 beginners succeed, within 15 minutes |
| Change the thickness afterwards | 5 of 5, within 1 minute |
| Repair a fillet that is too large | 4 of 5, without help |
| Find a tool whose name they don't know | 4 of 5, within 30 seconds |

Every place where two or more people get stuck is fixed before the next step.

## 9. Steps

The interface is milestone M3. U0 and U1 can be done earlier, because they only need drawings and small experiments.

| Step | Contents | Done when |
|---|---|---|
| **U0: Experiments** | See the questions below | Each question has a measured answer |
| **U1: Test on paper** | Show the mockup to 5 people and let them "use" it. The layout is decided, so this only looks for places where people get stuck | Those places are fixed in the mockup, before any code |
| **U2: Window** | View, tree, status line, start page, open and save, light and dark | A part from a script can be opened, looked at and saved. All limits hold |
| **U3: Tools** | Selection, generated panels, preview, undo, errors with solutions | Example bracket made without a script. **First round with people** |
| **U4: Sketching** | Drawing, snapping, dimensions, constraints | Example flange made without a script. **Second round** |
| **U5: Comfort** | Search, suggested tools, first-part guide, shortcuts, heatmaps, AI changes shown live | **Third round** meets all goals above. M3 done |
| **M3.1** (approved) | Replaces U4 and U5, adds the missing part tools and the order of features. See [M3.1.md](M3.1.md) | See there |
| Later | Drawings in M5, assemblies with streaming in M6 | 500 components within the memory limit |

### Questions for U0

| # | Question | Good enough | If not |
|---|---|---|---|
| 1 | **Answered: yes,** on Windows and on Linux with a virtual screen. The view draws into a buffer of Qt, and buttons lie on top without trouble. Question: can tools and number fields float above the 3D view? OCCT draws into its own window, and users report problems with transparent parts on top [11] | No flicker on Windows and Linux | Let OCCT draw them, or keep them at the edge of the view |
| 2 | Does the view work on Wayland without the X11 layer? OCCT has no ready-made support [12] | Same speed | Stay with XWayland, as now |
| 3 | What happens on computers without OpenGL 3.3? | Starts, and works at 20 pictures per second with simplified drawing | Clear message; command line still works |
| 4 | Do 400 different and 500 repeated parts stay within the limits on built-in graphics? | Limits in PERFORMANCE.md | Simplify earlier |
| 5 | How much do single-precision triangles save? | 20% or more | Leave them out |

## 10. Risks

| Risk | Response |
|---|---|
| The interface slowly fills up with buttons | At most 8 tools per toolbar. A new one must replace one or go into "More" |
| Suggested tools get in the way | They appear beside the selection, never over it, disappear while the mouse moves away, and can be switched off |
| Generated panels feel mechanical | The order and the "More" group are set in the command table. U3 shows which tools need their own panel |
| Not enough people to test with | At least 3 per round, and say so in the results |
| First start on Windows is slow (16 s once) | Open item 5 in PLAN.md. An unknown program is the worst case for virus scanners; test signing |

## Sources

Read as search summaries on 2026-12-29, not in full, except where noted.

1. Scarr and others, [Improving Command Selection with CommandMaps](https://hci.cs.umanitoba.ca/publications/details/improving-command-selection-with-commandmaps), CHI 2012. Beginners were equally fast with all layouts
2. Nielsen Norman Group, [Icon Usability](https://www.nngroup.com/articles/icon-usability/)
3. Shapr3D, [Adaptive user interface](https://support.shapr3d.com/hc/en-us/articles/7873882619548)
4. Onshape, [Finding the right tools](https://www.onshape.com/en/resource-center/tech-tips/tech-tip-finding-the-right-tools)
5. Nielsen Norman Group, [Progressive Disclosure](https://nngroup.com/articles/progressive-disclosure/)
6. Notebookcheck, [8 GB laptops because of memory prices](https://www.notebookcheck.net/Dell-and-Lenovo-may-limit-mid-range-laptops-to-8GB-DDR5-RAM-in-response-to-rising-memory-prices.1185957.0.html). A forecast, not a count
7. OCCT 8.0.1 documentation and source code (read directly); Intel, [HD 3000 on Windows 10](https://community.intel.com/t5/Graphics/I-need-openGL-for-HD-Graphics-3000-under-Win10/m-p/1215898)
8. Microsoft, [OpenCL, OpenGL and Vulkan Compatibility Pack](https://apps.microsoft.com/detail/9nqpsl29bfff?hl=en-US)
9. Nielsen Norman Group, [Why You Only Need to Test with 5 Users](https://www.nngroup.com/articles/why-you-only-need-to-test-with-5-users/)
10. Faulkner 2003, [Beyond the five-user assumption](https://pubmed.ncbi.nlm.nih.gov/14587545/): groups of 5 found between 55% and 99% of the problems
11. OCCT forum, [Transparency of Qt widgets](https://dev.opencascade.org/content/occ-disables-transparency-qt-widgets)
12. OCCT forum, [Native support for Wayland](https://dev.opencascade.org/content/it-possible-native-support-wayland)

Also useful: FreeCAD's [design principles](https://freecad.github.io/Website/dev/design/principles/) (read in part), and SOLIDWORKS'
[Large Design Review](https://help.solidworks.com/2025/English/SolidWorks/sldworks/HIDD_DIALOG_LDR_WARNING.htm), which loads only what is
needed for display. Our streaming follows the same idea.
