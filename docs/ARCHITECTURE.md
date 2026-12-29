# How Vulcano works

This document is for people who want to understand or change the code. It explains what the parts are, what happens when you use the program,
and in which file it happens. You don't need to know the geometry library (OCCT) or CAD programs to follow it.

Every folder also has a `README.md` that lists its files. Start here, then open the folder you need.

- [The idea in one minute](#the-idea-in-one-minute)
- [The parts](#the-parts)
- [Six things to know first](#six-things-to-know-first)
- [What happens when...](#what-happens-when)
- [Programs and threads](#programs-and-threads)
- [When something goes wrong](#when-something-goes-wrong)
- [Where results are checked](#where-results-are-checked)
- [Where do I change...](#where-do-i-change)
- [Words](#words)

## The idea in one minute

A part is a list of steps: "make a box", "drill a hole", "round this edge". Vulcano stores the steps, not only the finished shape. When you
change a step, it calculates again what depends on it.

Every change is a **command**, a small piece of JSON:

```json
{ "cmd": "box", "name": "plate", "size": [100, 60, 20] }
```

Scripts, the window and AI programs all send the same commands to the same place, the **session**. So there is one way to change a model, and
undo, crash recovery and checks work the same for everyone.

```mermaid
flowchart TD
    cli["vulcano (command line)<br/>apps/cli"] --> session
    gui["vulcano-gui (window)<br/>apps/gui"] --> session
    ai["AI program"] --> mcp["Server for AI<br/>src/mcp"] --> session
    session["Session: runs commands, undo, journal<br/>src/commands"] --> document["Document: steps, parameters, files<br/>src/document"]
    document --> sketch["Sketches<br/>src/sketch"]
    document --> geometry["Shapes<br/>src/geometry"]
    document --> io["STEP and STL<br/>src/io"]
    document --> render["Pictures<br/>src/render"]
    sketch --> solver["PlaneGCS<br/>third_party"]
    geometry --> occt["OCCT, the geometry kernel"]
    io --> occt
```

## The parts

Each folder in `src` is a library. A library may only use the ones named beside it, and what those use themselves. The build fails if it
uses another. The list is in [src/CMakeLists.txt](../src/CMakeLists.txt).

| Folder | What it does | May use |
|---|---|---|
| [src/base](../src/base/README.md) | Errors, values with units, safe files, starting other programs | nothing |
| [src/perf](../src/perf/README.md) | Records how long things take, and draws the heatmap | nothing |
| [src/sketch](../src/sketch/README.md) | Solves flat drawings and finds their outlines | base, perf, PlaneGCS |
| [src/geometry](../src/geometry/README.md) | Makes, names, measures and checks shapes | base, perf, sketch, OCCT |
| [src/io](../src/io/README.md) | Reads and writes STEP and STL | geometry, OCCT |
| [src/render](../src/render/README.md) | Draws pictures, and the 3D view of the window | geometry; OCCT only in the 3D view |
| [src/document](../src/document/README.md) | The part: steps, parameters, checks, files. Decides what must be calculated again | geometry, io, render |
| [src/commands](../src/commands/README.md) | Runs commands. Undo, journal, descriptions of the model | document |
| [src/mcp](../src/mcp/README.md) | The server for AI programs, with permissions | commands |

The programs are in [apps](../apps/README.md): `vulcano` for the command line, `vulcano-gui` with a window, `vulcano-worker` for reading STEP
files, and `vulcano-bench` for measuring speed.

Two rules keep this simple, and the test `cad_architecture` checks them:

- Only `src/geometry`, `src/io` and `src/render` may include headers from OCCT. All others work with our own types, such as `geometry::Shape`.
- Only `apps/gui` and its test use Qt. Everything in `src` works without a window.

## Six things to know first

**1. Document.** The `Document` in [document.hpp](../src/document/document.hpp) is the whole part: parameters, features, design checks and
part data. It is a plain value. Copying it is cheap, because the shapes in it are shared and never change. Undo is therefore simple: the
session keeps older copies.

**2. Feature.** A `Feature` is one step. It holds what the user entered (`args`, with expressions such as `"width / 2"`) and the result
(`body`, `sketch` or `problem`). A feature that fails stays in the list with its `problem`, and the body passes through it unchanged.

**3. The command table.** [definitions.cpp](../src/document/definitions.cpp) lists every command with its values, their types and help texts.
From this one table come the checks of a script, the output of `vulcano commands`, what AI programs are told, and the forms in the window.

**4. Shapes with names.** A `geometry::Shape` is a solid in which every face has a name, such as `plate/top` or `hole1/side`. An edge is
named by the two faces beside it. Names survive when other steps change, which plain numbers would not.

**5. Fingerprints.** Every feature has a `key`, a fingerprint of everything its result depends on. If the key is the same as before, the
result is still right and is not calculated again. This is how Vulcano knows what to update.

**6. Never trust, check.** The geometry kernel and the solver can give wrong results without saying so
([docs/M0-RESULTS.md](M0-RESULTS.md) has examples). So the code checks their results with a different method. This is why some
functions are longer than you may expect.

## What happens when...

### ...a script runs

`vulcano run examples/bracket.json --step bracket.step`

| Step | Where |
|---|---|
| 1. Reads the file. Comments are allowed | `run_script()` in [apps/cli/main.cpp](../apps/cli/main.cpp) |
| 2. Hands all commands to the session as one undo step | `Session::run_all()` in [session.cpp](../src/commands/session.cpp) |
| 3. Copies the document. Only the copy is changed | `Session::step()` |
| 4. For every command: checks it against the command table | `validate()` in [definitions.cpp](../src/document/definitions.cpp) |
| 5. Adds the feature with a free name such as `hole1`, or changes a parameter, a check or the part data | `Session::apply()` |
| 6. Calculates what is new or changed | `rebuild()` in [document.cpp](../src/document/document.cpp) |
| 7. If a feature from this step failed, everything is refused and the old document stays. Otherwise the copy becomes the document | `Session::step()` |
| 8. Checks the geometry and the design checks | `check_model()` in [describe.cpp](../src/commands/describe.cpp) |
| 9. Prints the result and writes the files | `finish()` in [apps/cli/main.cpp](../apps/cli/main.cpp) |

Cuts and holes that follow each other are made in one operation, which is much faster. If that fails, they are made one by one to find the
one that is wrong.

### ...a parameter changes

`{ "cmd": "set_parameter", "name": "width", "value": "120 mm" }`

1. `Session::apply()` changes the text of the parameter.
2. `rebuild()` first calls `prepare()`. It calculates all parameters (`parameter_values()`), puts numbers in place of expressions
   (`resolve()`), and works out which body every feature reads and changes. Then it makes the fingerprint of every feature.
3. Features whose fingerprint is the same keep their result. The others are calculated again, from first to last.
4. If a **later** feature no longer works, for example because a rounding became too large, the change is still accepted. The feature gets a
   `problem`, and the session reports it as a warning. Only a problem in what you changed yourself refuses the command.

### ...an edge is rounded, and found again later

`{ "cmd": "fillet", "radius": 5, "edges": [{ "between": ["plate/top", "plate/left"] }] }`

1. Before it adds the fillet, the session calculates the features before it, because edges can only be picked on a finished body.
2. `pick_edges()` in [document.cpp](../src/document/document.cpp) finds the edges that lie between the two faces. If there are several, it
   asks for `near` or `all` instead of guessing.
3. It stores an `EdgeRef` for each: the names of the faces beside the edge, the faces at its ends, and its position.
4. `geometry::fillet()` in [geometry.cpp](../src/geometry/geometry.cpp) looks up the edges and rounds them. It names the new face
   `fillet1/round(plate/left|plate/top)`.
5. If the radius is too large, it tries smaller ones and says "About 5.9 mm still works."

When an earlier feature changes, the edges are found again by `resolve()` in [naming.cpp](../src/geometry/naming.cpp):

- It looks for edges between faces with the same names. Usually there is exactly one.
- If there are several, the faces at the two ends decide. If the edge was cut into pieces, all of them are used.
- If that doesn't help, an edge with exactly the same position and length is taken.
- Otherwise the edge is "lost" or "ambiguous", and the feature gets a problem that asks the user to pick again. It never guesses.

### ...a hole is cut

1. `geometry::cut()` in [geometry.cpp](../src/geometry/geometry.cpp) calls OCCT through `run_boolean()`.
2. OCCT makes new faces. `naming::carry_names()` asks it which new face came from which old one, and passes the names on. The wall of the
   hole becomes `hole1/side`, or `hole1.1/side` and `hole1.2/side` if one step makes several. If a face is cut into pieces, all pieces keep
   its name.
3. `check_boolean()` in [check_boolean.cpp](../src/geometry/check_boolean.cpp) sends straight lines through the body before and after the cut.
   Along each line, there must be material exactly where it belongs.
4. If something is wrong, the cuts are made again one at a time, to find the one to blame. A wrong result is never used.

### ...a sketch becomes a solid

1. `solve_sketch()` in [sketches.cpp](../src/document/sketches.cpp) finds the plane (`xy`, `xz`, `yz` or a flat face) and turns the JSON into a
   `sketch::Drawing`.
2. `sketch::solve()` in [sketch.cpp](../src/sketch/sketch.cpp) moves the shapes until all constraints hold.
   [split_solver.cpp](../src/sketch/split_solver.cpp) divides a large sketch into small groups and solves one after the other. Small groups are
   solved directly, the others with PlaneGCS.
3. The result is checked with formulas of our own, not with the solver's word. If the constraints contradict each other, `explain()` names them.
4. `find_profile()` in [profile.cpp](../src/sketch/profile.cpp) joins the lines and arcs into closed outlines and finds the holes in them.
   The formulas for lines and arcs are in [curves.cpp](../src/sketch/curves.cpp).
5. `geometry::extrude()` or `geometry::revolve()` in [sweep.cpp](../src/geometry/sweep.cpp) makes the solid. Its volume must be the area
   of the outline times the length of its path, or it is refused.

### ...a part is saved and opened

`save()` and `load()` are in [document.cpp](../src/document/document.cpp). The format is described in [FILE-FORMAT.md](FILE-FORMAT.md).

- **Saving** writes a zip file: `model.json` with all steps, imported files, the finished bodies and a small picture. `write_safely()` in
  [files.cpp](../src/base/files.cpp) writes a new file first, waits until it is on the disk, and only then puts it in place of the old one.
  The version before stays beside it as `.bak`. So a power cut can't destroy your part.
- **Opening** reads `model.json`, and brings files from older versions up to date (`upgraded()` in
  [linked.cpp](../src/document/linked.cpp)). The finished bodies are used if their fingerprints, volume and program version fit. Otherwise,
  or if anything looks odd, everything is calculated from the steps. The steps are always right; the bodies only save time.

### ...a STEP file is imported

1. `embed_file()` in [importing.cpp](../src/document/importing.cpp) puts the file's content into the command. The part then no longer depends on
   the original file.
2. `read_in_worker()` starts `vulcano-worker` with limits for time and memory. A damaged file can crash the kernel. Then only the
   worker ends, and you get a message.
3. The worker calls `io::read_step()` in [step.cpp](../src/io/step.cpp), repairs small faults, and names faces after their numbers in the
   file, such as `import1/face123`.
4. The result comes back as a file and becomes the body of the feature.

STL files hold only triangles. They are read directly, and can be measured and shown, but not cut.

### ...a file is exported

`io::export_step()` writes to a new file next to the target, reads it back, and compares the number of faces and solids, volume, area, size and
texts. Only if all agree does it get its final name. `io::export_stl()` does the same with triangles. A model that has problems is not
exported.

### ...an AI program changes the model

`vulcano mcp` is a server for the Model Context Protocol. It reads one JSON message per line from the standard input, and answers on the standard
output.

1. `Server::run()` in [server.cpp](../src/mcp/server.cpp) reads the message and finds the tool.
2. If the tool would change the model or touch a file, and the mode is "ask", the server asks the user first. `Tools::question()` in
   [tools.cpp](../src/mcp/tools.cpp) writes the text. An approval counts once, for exactly this request.
3. `Access::check()` in [access.cpp](../src/mcp/access.cpp) looks at every file name. Files outside the allowed folders are refused.
4. The tool `apply_commands` hands the commands to the same `Session` as everyone else. With `dry_run`, it only tries them on a copy.
5. The answer says what was created and what is wrong. The AI program can look at the result with `render_view`, `measure` and `run_checks`.

### ...you click in the window

| Step | Where |
|---|---|
| 1. The mouse moves over the model. The face or edge below it lights up. Nothing is drawn if nothing changed | `Viewport::mouseMoveEvent()` in [viewport.cpp](../apps/gui/viewport.cpp), `View::hover()` in [view.cpp](../src/render/view.cpp) |
| 2. You click an edge. Fitting tools appear beside it | `Window::picked()` and `Window::show_suggestions()` in [window.cpp](../apps/gui/window.cpp) |
| 3. You choose "Fillet". A form opens, made from the command table | `Window::start_tool()`, then `Panel::open()` in [panel.cpp](../apps/gui/panel.cpp) |
| 4. You type a radius. The form becomes a command | `Panel::command()` |
| 5. The command runs on a copy of the model in another thread, and the result is shown as a preview | `Window::preview()`, then `Work::preview()` in [work.cpp](../apps/gui/work.cpp) |
| 6. You press Enter. The same command goes to the session | `Window::confirm()`, then `Work::run()` |
| 7. A `Snapshot` of the new model comes back, and the tree and the 3D view show it | `Window::show_model()` |

The window has no modelling code. If something is wrong with a shape, look in `src`, not in `apps/gui`.

### ...you open the heatmaps

A click on the memory at the bottom right, or "Heatmaps" under "More".

1. `Window::show_heat()` makes the `HeatPanel` the first time. Until then it costs neither time nor memory.
2. `Work::costs()` asks the worker what each feature costs. The times were noted by `rebuild()` in `Feature::took`, the memory is estimated by
   `geometry::own_memory()`. Faces that several features share count once, for the first of them. Holes that were cut together share the
   time and memory of the cut.
3. `HeatPanel::set_model()` adds the triangles, which it counts by the names of the faces: `hole1/side` belongs to `hole1`.
4. Moving over a row lights up its faces with `View::point_out()`. The tab "Model" gives every face a colour with `View::set_heat()`.
5. A part that was only opened has no times. "Measure now" calculates everything again on a copy and keeps only the times
   (`Session::time_features()`).

The tab "Reaction" doesn't come from the recorder. The window counts every answer in `perf::Reactions`, from the event of the mouse or
keyboard to the finished picture.

### ...the program crashes

The session writes every step to a **journal** before it runs it, and marks it as done afterwards
([journal.cpp](../src/commands/journal.cpp)). The window always keeps one in the user's settings folder. At the next start, `Work::find_lost()`
finds journals that no running program uses, and offers to restore them. `Session::recover()` repeats the steps. A step that has no "done"
mark was running when the program ended. It is skipped and reported, so that it can't crash the program again.

## Programs and threads

| What | Why |
|---|---|
| `vulcano-worker` is a separate program | A damaged STEP file must not take your work with it. `run_process()` in [process.cpp](../src/base/process.cpp) stops it if it is stuck or needs too much memory |
| The window has two threads of its own: one for the window and the picture, one for the model | The window stays usable while something is calculated |
| Between them go commands in one direction and finished `Snapshot`s in the other | Nobody changes a snapshot, so no locks are needed for the model |
| OCCT may use several threads inside one operation, from ten tools on | Below that, starting threads costs more than it saves |

A `Session` belongs to one thread. Shapes and documents can be read by many threads, because they never change once they are finished.

## When something goes wrong

- Functions throw `cad::Error` ([error.hpp](../src/base/error.hpp)) with a finished sentence for the user. It says what is wrong and what helps.
- `Session::run()` never throws for a bad command. It returns an `Outcome` with `ok = false` and the message, and the model is unchanged.
- Problems of a single feature are stored in `Feature::problem`, so that the rest of the part can still be shown.
- Wrong names get a suggestion from `did_you_mean()` in [text.cpp](../src/base/text.cpp).
- Calls to OCCT go through `guarded()` ([guarded.hpp](../src/geometry/guarded.hpp)), which turns the kernel's own errors into ours.

## Where results are checked

| Result | How it is checked | Where |
|---|---|---|
| Cut, join, intersect | Lines through the body before and after | `src/geometry/check_boolean.cpp` |
| Fillet, chamfer | Change of volume, number of solids | `plausible()` in `src/geometry/geometry.cpp` |
| Extrude, revolve | Volume against the area of the outline times the length of its path | `src/geometry/sweep.cpp` |
| Solved sketch | Every constraint with our own formula | `src/sketch/sketch.cpp` |
| Triangles | Closed, right volume, measured distance from the real surface | `src/geometry/mesh.cpp` |
| Exported STEP or STL | Read back and compared | `src/io` |
| Opened part | Stored bodies are only used if fingerprint and volume fit the steps | `use_results()` in `src/document/document.cpp` |
| The whole part | Valid, closed, no slivers, gaps or tiny edges | `check()` in `src/geometry/geometry.cpp` |
| What the user wanted | Design checks such as "at most 2 kg" | `src/document/checks.cpp` |

## Where do I change...

| I want to... | Start here |
|---|---|
| Add a command or a value to one | `src/document/definitions.cpp`, then `build()` in `src/document/document.cpp` for features, or `apply()` in `src/commands/session.cpp`. Add examples to `tests/commands_test.cpp` |
| Change how a shape is made | `src/geometry/geometry.cpp`, `src/geometry/sweep.cpp`. Increase `kResultVersion` in `src/document/document.cpp`, so that old stored bodies are not used |
| Add a constraint for sketches | `src/document/definitions.cpp`, `src/document/sketches.cpp`, `src/sketch/sketch.cpp` |
| Add something that can be measured or checked | `src/geometry/inspect.cpp`, `src/document/checks.cpp` |
| Add a unit or a function for expressions | `src/base/expression.cpp` |
| Change the file format | `to_json()` and `document_from_json()` in `src/document/document.cpp`, `upgraded()` in `src/document/linked.cpp`, and [FILE-FORMAT.md](FILE-FORMAT.md) |
| Add a tool for AI programs | `src/mcp/tools.cpp`. File names must go through `Access::check()` |
| Change a button, menu or colour | `apps/gui/window.cpp`, `apps/gui/look.cpp` |
| Change what a form in the window shows | `apps/gui/panel.cpp`. The values themselves come from the command table |
| Find out why something is slow | `vulcano profile script.json report.html`, then [src/perf](../src/perf/README.md) |

The rules for changes, such as which packages are allowed, are in [AGENTS.md](../AGENTS.md). How to send a change is in
[CONTRIBUTING.md](../CONTRIBUTING.md).

## Words

| Word | Meaning here |
|---|---|
| Part | One thing that is made in one piece, or a file with it (`.vpart`) |
| Body | A solid shape in a part, named after the feature that started it. A part can have several |
| Feature | One step in the list: a box, a hole, a sketch |
| Tool | In geometry: the shape that is cut out or added. In `src/mcp`: something an AI program can call |
| Parameter | A named value, such as `width = 100 mm`, that expressions can use |
| Sketch | A flat drawing that becomes a solid |
| Constraint | A rule in a sketch, such as "parallel" or "20 mm apart" |
| Freedom | How many values of a sketch can still change. 0 means fully defined |
| Outline, profile | The closed lines of a sketch, with their holes |
| Boolean | Cutting, joining or intersecting bodies |
| Design check | A rule for the finished part, such as "the mass is at most 2 kg" |
| Mesh | A surface made of triangles, for pictures and 3D printing |
| Kernel | The library that calculates shapes: Open CASCADE Technology (OCCT) |
| Journal | The file with the steps since the last save, for crash recovery |
| Snapshot | A finished state of the model that the window shows |
| MCP | Model Context Protocol, the way AI programs talk to other programs |
